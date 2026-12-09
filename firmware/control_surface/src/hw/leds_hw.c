// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// Une seule state machine (PIO0 SM0) pour les six lignes, l'une apres l'autre, en deplacant sa
// broche side-set. Le contrat prevoyait une SM par ligne, mais can2040 prend les 4 SM d'un bloc
// PIO : avec 6 SM LED il n'en resterait pas de libre. 224 LED x 30 us = 6,7 ms par trame, dans les
// 16,7 ms du 60 Hz. PIO1 reste entier pour can2040, PIO0 garde 3 SM.
//
// L'horloge a 20 MHz depuis 125 MHz est un diviseur fractionnaire (6,25) : gigue de +/- 8 ns, loin
// des tolerances de la fiche.
#include "leds_hw.h"
#include "hardware/clocks.h"
#include "hardware/dma.h"
#include "hardware/gpio.h"
#include "hardware/pio.h"
#include "pico/time.h"
#include "../pure/limiter.h"
#include "../pure/render.h"
#include "pins.h"
#include "ws2812.pio.h"

static const uint kLineGpio[LED_LINES] = {GP_VU0_DATA, GP_VU1_DATA, GP_VU2_DATA, GP_VU3_DATA, GP_VU4_DATA, GP_VU5_DATA};

enum { kDrainUs = 40 }; // FIFO vide : le dernier mot sort encore du registre a decalage (30 us)

static PIO const kPio = pio0;
static const uint kSm = 0;
static int s_dma = -1;
static uint32_t s_words[LED_LINES][LED_MAX_PER_LINE];
static int s_next_line = LED_LINES; // LED_LINES = rien en cours
static bool s_busy = false;
static bool s_draining = false;
static absolute_time_t s_drain_since;
static uint s_program_offset;
static bool s_on = false;

void leds_hw_lines_low(void) {
    pio_sm_set_enabled(kPio, kSm, false);
    if (s_dma >= 0) dma_channel_abort((uint)s_dma);
    pio_sm_clear_fifos(kPio, kSm);
    pio_sm_restart(kPio, kSm);
    pio_sm_exec(kPio, kSm, pio_encode_jmp(s_program_offset));
    for (int l = 0; l < LED_LINES; ++l) {
        gpio_init(kLineGpio[l]);
        gpio_set_dir(kLineGpio[l], GPIO_OUT);
        gpio_put(kLineGpio[l], 0);
    }
    s_busy = false;
    s_draining = false;
    s_next_line = LED_LINES;
    s_on = false;
}

void leds_hw_lines_on(void) {
    // Une coupure en plein bit laisse le latch de sortie du PIO a 1 sur cette broche : a remettre a
    // 0 AVANT de lui rendre la broche, sinon elle remonterait et n'en redescendrait plus.
    uint32_t mask = 0;
    for (int l = 0; l < LED_LINES; ++l) mask |= 1u << kLineGpio[l];
    pio_sm_set_pins_with_mask(kPio, kSm, 0, mask);
    for (int l = 0; l < LED_LINES; ++l) {
        pio_gpio_init(kPio, kLineGpio[l]);
        pio_sm_set_consecutive_pindirs(kPio, kSm, kLineGpio[l], 1, true);
    }
    pio_sm_set_sideset_pins(kPio, kSm, kLineGpio[0]);
    pio_sm_set_enabled(kPio, kSm, true);
    s_on = true;
}

void leds_hw_init(void) {
    for (int l = 0; l < LED_LINES; ++l) {
        gpio_init(kLineGpio[l]);
        gpio_set_dir(kLineGpio[l], GPIO_OUT);
        gpio_put(kLineGpio[l], 0);
    }
    s_program_offset = pio_add_program(kPio, &ws2812_program);
    pio_sm_claim(kPio, kSm);
    pio_sm_config c = ws2812_program_get_default_config(s_program_offset);
    sm_config_set_sideset_pins(&c, kLineGpio[0]);
    sm_config_set_out_shift(&c, false, true, 24); // poids fort d'abord, autopull a 24 bits
    sm_config_set_fifo_join(&c, PIO_FIFO_JOIN_TX);
    sm_config_set_clkdiv(&c, (float)clock_get_hz(clk_sys) / 20000000.0f);
    pio_sm_init(kPio, kSm, s_program_offset, &c);

    s_dma = dma_claim_unused_channel(true);
    dma_channel_config d = dma_channel_get_default_config((uint)s_dma);
    channel_config_set_transfer_data_size(&d, DMA_SIZE_32);
    channel_config_set_read_increment(&d, true);
    channel_config_set_write_increment(&d, false);
    channel_config_set_dreq(&d, pio_get_dreq(kPio, kSm, true));
    dma_channel_configure((uint)s_dma, &d, &kPio->txf[kSm], NULL, 0, false);
}

bool leds_hw_idle(void) { return !s_busy; }

static void start_line(int l) {
    // La SM attend sur `out`, side 0 : changer de broche ne produit aucune impulsion, et l'ancienne
    // broche garde son dernier etat, bas.
    pio_sm_set_sideset_pins(kPio, kSm, kLineGpio[l]);
    dma_channel_set_trans_count((uint)s_dma, led_line_len[l], false);
    dma_channel_set_read_addr((uint)s_dma, s_words[l], true);
    s_next_line = l + 1;
    s_draining = false;
}

void leds_hw_start(const led_rgb_t lines[LED_LINES][LED_MAX_PER_LINE], uint32_t scale_q16) {
    if (!s_on || s_busy) return;
    for (int l = 0; l < LED_LINES; ++l) {
        for (int i = 0; i < led_line_len[l]; ++i) {
            led_rgb_t c = lines[l][i];
            if (scale_q16 < 65536u) limiter_scale(&c, 1, scale_q16);
            s_words[l][i] = led_encode(c);
        }
    }
    s_busy = true;
    start_line(0);
}

void leds_hw_start_black(void) {
    if (!s_on || s_busy) return;
    for (int l = 0; l < LED_LINES; ++l)
        for (int i = 0; i < LED_MAX_PER_LINE; ++i) s_words[l][i] = 0;
    s_busy = true;
    start_line(0);
}

void leds_hw_poll(void) {
    if (!s_busy || dma_channel_is_busy((uint)s_dma) || !pio_sm_is_tx_fifo_empty(kPio, kSm)) return;
    if (!s_draining) {
        s_draining = true;
        s_drain_since = get_absolute_time();
        return;
    }
    if (absolute_time_diff_us(s_drain_since, get_absolute_time()) < kDrainUs) return;
    if (s_next_line < LED_LINES) start_line(s_next_line);
    else s_busy = false;
}
