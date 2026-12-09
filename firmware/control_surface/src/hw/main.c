// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// Firmware de la control surface : coeur 0 seulement, boucle sans attente bloquante. Le coeur 1
// reste libre pour can2040. La logique est dans src/pure, testee sur l'hote ; ici, le cablage.
#include <stdio.h>
#include <string.h>
#include "hardware/adc.h"
#include "hardware/gpio.h"
#include "pico/stdlib.h"
#include "../pure/anim.h"
#include "../pure/face.h"
#include "../pure/inputs.h"
#include "../pure/limiter.h"
#include "../pure/link.h"
#include "../pure/pot_filter.h"
#include "../pure/pot_names.h"
#include "../pure/power.h"
#include "../pure/render.h"
#include "i2c_hw.h"
#include "leds_hw.h"
#include "pins.h"

// Stabilisation apres changement de voie. Le 1 nF du noeud de mux partage sa charge avec le 100 nF
// du curseur (saut de 1 % de l'ecart avec le pot precedent), qui se recharge via le pot : tau jusqu'a
// 250 us a mi-course. 300 us laissent 12 counts de diaphonie au pire, sous POT_WAKE. Voir README.
enum { SETTLE_US = 300, SENSE_PERIOD_US = 2000, TOGGLE_PERIOD_US = 5000, FRAME_PERIOD_US = 16667 };
enum { ADC_POTS = 0, ADC_BOOTH = 1, ADC_SENSE = 2 };

static const uint kSel[3] = {GP_MUX_SEL_A, GP_MUX_SEL_B, GP_MUX_SEL_C};
static const uint kSel2[3] = {GP_MUX2_SEL_A, GP_MUX2_SEL_B, GP_MUX2_SEL_C};

static pot_filter_t s_filter[NXS_POT_COUNT];
static uint16_t s_pots[NXS_POT_COUNT];
static uint16_t s_raw_min[NXS_POT_COUNT], s_raw_max[NXS_POT_COUNT];
static bool s_filter_ready = false;

static toggles_t s_toggles;
static power_t s_power;
static link_t s_link;
static vu_state_t s_vu;
static face_t s_face;
static bool s_gesture = false;      // geste vu depuis la derniere trame, consomme par frame_step
static uint32_t s_render_max_us = 0; // max glissant, remis a zero a chaque 's'
static led_rgb_t s_frame[LED_LINES][LED_MAX_PER_LINE];
static uint8_t s_seq = 0;
static bool s_limiting = false;
static uint32_t s_scans = 0, s_scan_us = 0;
static int s_noise_left = 0;

static void select_pot(int index) {
    const int bank = index / 8, channel = index % 8;
    for (int i = 0; i < 3; ++i) {
        gpio_put(kSel[i], (channel >> i) & 1);
        gpio_put(kSel2[i], (bank >> i) & 1);
    }
}

static uint16_t read_adc(uint input) {
    adc_select_input(input);
    (void)adc_read(); // premiere lecture jetee, comme test_mere.py
    uint32_t sum = 0;
    for (int i = 0; i < 4; ++i) sum += adc_read();
    return (uint16_t)(sum / 4);
}

static void publish_status(void) {
    nxs_status st;
    st.seq = s_seq++;
    st.flags = (uint8_t)((gpio_get(GP_TERM_IN) ? NXS_FLAG_CAN_IN_CABLE : 0) |
                         (gpio_get(GP_TERM_OUT) ? NXS_FLAG_CAN_OUT_CABLE : 0) |
                         (power_ok(&s_power) ? NXS_FLAG_5V_OK : 0) |
                         (s_limiting ? NXS_FLAG_LED_LIMITING : 0));
    st.toggles = toggles_state(&s_toggles);
    memcpy(st.pots, s_pots, sizeof s_pots);
    nxs_status_pack(&st, i2c_hw_status_buffer());
    i2c_hw_publish_status();
}

static void on_raw(int index, uint16_t raw) {
    // Le premier scan voit encore monter le 3V3 et les 100 nF des curseurs : il ne sert pas de
    // reference, sinon le deuxieme ressemblerait a 65 gestes pour le moteur.
    if (s_scans == 0) return;
    if (!s_filter_ready) pot_filter_init(&s_filter[index], raw);
    s_pots[index] = pot_filter_update(&s_filter[index], raw);
    if (raw < s_raw_min[index]) s_raw_min[index] = raw;
    if (raw > s_raw_max[index]) s_raw_max[index] = raw;
}

static void noise_reset(void) {
    for (int i = 0; i < NXS_POT_COUNT; ++i) { s_raw_min[i] = 0xFFFF; s_raw_max[i] = 0; }
}

static void noise_report(void) {
    int worst = 0;
    for (int i = 0; i < NXS_POT_COUNT; ++i) {
        const int spread = s_raw_max[i] - s_raw_min[i];
        if (spread > worst) worst = spread;
        printf("%-22s brut %4u..%4u ecart %4d\n", pot_names[i], s_raw_min[i], s_raw_max[i], spread);
    }
    printf("pire ecart %d counts, POT_WAKE +/-%d (doit rester > ecart/2)\n", worst, POT_WAKE);
}

static void scan_step(uint64_t now) {
    static int index = 0;
    static uint64_t due = 0, scan_start = 0;
    if (now < due) return;
    on_raw(index, read_adc(ADC_POTS));
    if (++index == 64) {
        on_raw(64, read_adc(ADC_BOOTH)); // pot direct, sans mux
        const bool was_ready = s_filter_ready;
        s_filter_ready = s_scans >= 1;
        index = 0;
        ++s_scans;
        s_scan_us = (uint32_t)(time_us_64() - scan_start);
        scan_start = time_us_64();
        if (s_filter_ready) {
            // Geste = une valeur FILTREE (celle du StatusFrame) ou un KILL a change depuis le scan precedent.
            static uint16_t prev_pots[NXS_POT_COUNT];
            static uint8_t prev_toggles = 0;
            static bool have_prev = false;
            const uint8_t t = toggles_state(&s_toggles);
            if (have_prev && face_gesture(prev_pots, s_pots, prev_toggles, t)) s_gesture = true;
            memcpy(prev_pots, s_pots, sizeof prev_pots);
            prev_toggles = t;
            have_prev = true;
        }
        if (was_ready) publish_status();
        if (s_noise_left > 0 && --s_noise_left == 0) noise_report();
    }
    select_pot(index);
    due = time_us_64() + SETTLE_US;
}

static void frame_step(uint64_t now) {
    static uint64_t next = 0, last = 0;
    if (now < next || !power_ok(&s_power) || !leds_hw_idle()) return;
    next = now + FRAME_PERIOD_US;
    const uint32_t ms = to_ms_since_boot(get_absolute_time());
    const uint32_t dt_ms = (uint32_t)((now - last) / 1000u);
    last = now;
    const uint64_t t0 = time_us_64();
    const bool up = link_up(&s_link, ms);
    const nxs_meters* mt = &s_link.meters;
    // v3 : master stereo, booth sur D37. v5 VU_BOOTH : [12] = master, [14] = booth, [15] = GR booth.
    const int vu_booth = (mt->flags & NXS_METER_FLAG_VU_BOOTH) != 0;
    const uint8_t master = vu_booth ? mt->masterLevelL
                         : (mt->masterLevelL > mt->masterLevelR ? mt->masterLevelL : mt->masterLevelR);
    const uint8_t booth = vu_booth ? mt->masterLevelR : mt->boothLevel;
    face_inputs_t in = {(uint8_t)up, (uint8_t)link_other_version(&s_link, ms), (uint8_t)s_gesture,
                        master, booth, mt->idle};
    s_gesture = false;
    const face_mode_t mode = face_update(&s_face, &in, ms);
    const uint32_t since = ms - s_face.since_ms; // depuis l'entree dans le mode : chaque boot repart du debut
    if (!up) vu_init(&s_vu); // lien mort : rien de perime, et le retour repart du noir
    if (s_face.test) {
        render_standalone(s_filter_ready ? s_pots : NULL, s_frame, RENDER_BRIGHT_STANDALONE);
    } else {
        // Luminosite et palette de la web UI (MeterFrame [3], [23..38]) ; 0 = jamais recue, defaut.
        const uint8_t b = mt->brightness ? mt->brightness : (uint8_t)RENDER_BRIGHT_NORMAL;
        // Les animations gardent leur rapport a la luminosite des VU (FACE_BRIGHT_ANIM pour le defaut 128).
        uint32_t ab = (uint32_t)FACE_BRIGHT_ANIM * b / (uint32_t)RENDER_BRIGHT_NORMAL;
        if (ab < 1u) ab = 1u;
        const vu_palette_t pal = vu_palette_from_meters(mt);
        const vu_palette_t* pp = up ? &pal : NULL;
        switch (mode) {
        case FACE_BOOT:     anim_boot(since, s_frame, (uint8_t)ab); break;
        case FACE_MISMATCH: anim_mismatch(since, s_frame, (uint8_t)ab); break;
        case FACE_EXIT:
            vu_update(&s_vu, mt, ms, dt_ms);
            anim_exit(&s_vu, since, s_frame, b, pp);
            break;
        case FACE_STANDBY:
            vu_update(&s_vu, mt, ms, dt_ms); // garde les ballistiques a jour pour le retour
            anim_standby(since, s_frame, (uint8_t)ab);
            break;
        case FACE_VU:
            vu_update(&s_vu, mt, ms, dt_ms); // meme en arc-en-ciel : le retour aux VU se fait sans saut
            // Arc-en-ciel de la navbar : la meme roue que la veille (2026-11-16, Leo), sur l'horloge de boot
            // pour ne pas repartir du debut a chaque trame.
            if (mt->flags & NXS_METER_FLAG_RAINBOW) anim_standby(ms, s_frame, (uint8_t)ab);
            else render_linked(&s_vu, s_frame, b, pp);
            break;
        }
    }
    const uint32_t render_us = (uint32_t)(time_us_64() - t0);
    if (render_us > s_render_max_us) s_render_max_us = render_us;
    uint32_t sum = 0;
    for (int l = 0; l < LED_LINES; ++l) sum += limiter_sum(s_frame[l], led_line_len[l]);
    const uint32_t q16 = limiter_scale_q16(sum);
    s_limiting = q16 < 65536u;
    leds_hw_start(s_frame, q16);
}

static void debug_step(uint64_t now) {
    static uint64_t next = 0;
    static uint16_t shown[NXS_POT_COUNT];
    static uint8_t shown_toggles = 0;
    static int cursor = 0;
    static bool baseline = false;
    const int c = getchar_timeout_us(0);
    if (c == 'n') { noise_reset(); s_noise_left = 250; printf("mesure du bruit sur 250 scans : ne touche a rien\n"); }
    if (c == 't') {
        face_toggle_test(&s_face);
        printf("test facade %s\n", s_face.test ? "actif (pots recopies)" : "inactif");
    }
    if (c == 's') {
        static const char* const names[] = {"BOOT", "SORTIE", "VU", "VEILLE", "INCOMPATIBLE"};
        printf("scan %lu us (%lu scans) 5V=%d lien=%d acceptees=%lu rejetees=%lu limiteur=%d\n",
               (unsigned long)s_scan_us, (unsigned long)s_scans, power_ok(&s_power),
               link_up(&s_link, to_ms_since_boot(get_absolute_time())),
               (unsigned long)s_link.accepted, (unsigned long)s_link.rejected, s_limiting);
        char other[8] = "-";
        if (link_other_version(&s_link, to_ms_since_boot(get_absolute_time()))) snprintf(other, sizeof other, "%u", (unsigned)s_link.other_version);
        printf("facade %s test=%d autre version recue=%s rendu max %lu us\n", names[s_face.mode], s_face.test, other,
               (unsigned long)s_render_max_us);
        s_render_max_us = 0;
    }
    if (now < next || !s_filter_ready) return;
    if (!baseline) {
        memcpy(shown, s_pots, sizeof shown); // pas de deballage des 65 pots au demarrage
        baseline = true;
    }
    next = now + 50000; // 20 lignes/s au plus : le port USB ne doit pas ralentir la boucle
    const uint8_t t = toggles_state(&s_toggles);
    if (t != shown_toggles) {
        printf("KILL 1..4 : %d %d %d %d\n", t & 1, (t >> 1) & 1, (t >> 2) & 1, (t >> 3) & 1);
        shown_toggles = t;
        return;
    }
    for (int n = 0; n < NXS_POT_COUNT; ++n) {
        const int i = cursor;
        cursor = (cursor + 1) % NXS_POT_COUNT;
        const int d = (int)s_pots[i] - (int)shown[i];
        if (d >= 41 || d <= -41) { // 1 %
            printf("%-22s %4u\n", pot_names[i], s_pots[i]);
            shown[i] = s_pots[i];
            return;
        }
    }
}

static void init_gpio(void) {
    gpio_init(GPIO_SMPS_PS);
    gpio_set_dir(GPIO_SMPS_PS, GPIO_OUT);
    gpio_put(GPIO_SMPS_PS, 1);
    for (int i = 0; i < 3; ++i) {
        gpio_init(kSel[i]);
        gpio_set_dir(kSel[i], GPIO_OUT);
        gpio_init(kSel2[i]);
        gpio_set_dir(kSel2[i], GPIO_OUT);
    }
    const uint toggles[TOGGLE_COUNT] = {GP_TOGGLE_1, GP_TOGGLE_2, GP_TOGGLE_3, GP_TOGGLE_4};
    for (int i = 0; i < TOGGLE_COUNT; ++i) {
        gpio_init(toggles[i]);
        gpio_set_dir(toggles[i], GPIO_IN);
        gpio_pull_up(toggles[i]);
    }
    // Pull-ups materiels de 10 k : les pull-downs par defaut du RP2040 sont retires.
    gpio_init(GP_TERM_IN);
    gpio_set_dir(GP_TERM_IN, GPIO_IN);
    gpio_disable_pulls(GP_TERM_IN);
    gpio_init(GP_TERM_OUT);
    gpio_set_dir(GP_TERM_OUT, GPIO_IN);
    gpio_disable_pulls(GP_TERM_OUT);
    // Pas de CAN pour l'instant, mais la broche laissee a son etat de reset (pull-down, donc bas) met
    // TXD du SN65HVD230 a l'etat dominant et bloquerait le bus : tenue recessive jusqu'a can2040.
    gpio_init(GP_CAN_TX);
    gpio_set_dir(GP_CAN_TX, GPIO_OUT);
    gpio_put(GP_CAN_TX, 1);
    adc_init();
    adc_gpio_init(GP_POT_ADC0);
    adc_gpio_init(GP_POT_BOOTH);
    adc_gpio_init(GP_SENSE_5V);
}

int main(void) {
    leds_hw_init(); // d'abord : lignes basses le plus tot possible
    init_gpio();
    stdio_init_all();
    power_init(&s_power);
    link_init(&s_link);
    vu_init(&s_vu);
    face_init(&s_face, to_ms_since_boot(get_absolute_time()));
    toggles_init(&s_toggles, toggles_from_gpio(gpio_get(GP_TOGGLE_1), gpio_get(GP_TOGGLE_2),
                                               gpio_get(GP_TOGGLE_3), gpio_get(GP_TOGGLE_4)));
    noise_reset();
    select_pot(0);
    i2c_hw_init(); // rien de publie avant le premier scan retenu : le maitre lit un magic faux, et rejette

    uint64_t next_sense = 0, next_toggle = 0;
    for (;;) {
        const uint64_t now = time_us_64();
        if (now >= next_sense) {
            next_sense = now + SENSE_PERIOD_US;
            const power_action_t a = power_update(&s_power, read_adc(ADC_SENSE));
            if (a == POWER_LINES_LOW) {
                leds_hw_lines_low();
            } else if (a == POWER_SEND_BLACK) {
                leds_hw_lines_on();
                leds_hw_start_black();
            }
        }
        if (now >= next_toggle) {
            next_toggle = now + TOGGLE_PERIOD_US;
            toggles_update(&s_toggles, toggles_from_gpio(gpio_get(GP_TOGGLE_1), gpio_get(GP_TOGGLE_2),
                                                         gpio_get(GP_TOGGLE_3), gpio_get(GP_TOGGLE_4)));
        }
        const uint8_t* data;
        size_t len;
        if (i2c_hw_take_rx(&data, &len)) link_feed(&s_link, data, len, to_ms_since_boot(get_absolute_time()));
        scan_step(now);
        leds_hw_poll();
        frame_step(now);
        debug_step(now);
    }
}
