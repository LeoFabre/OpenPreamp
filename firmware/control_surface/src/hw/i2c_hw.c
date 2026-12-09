// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// Esclave I2C : tout se passe dans l'IRQ sur des tampons deja prets, donc le scan ne fait jamais
// attendre le maitre. Le contrat est tenu par les deux triple buffers : une lecture du maitre voit
// toujours une trame entiere, meme si le scan en publie d'autres pendant le transfert.
//
// Le SCL est retenu seulement le temps de servir l'IRQ (par octet lu), pas pour du travail de scan.
// Pull-ups : R306/R307, 4,7 k vers +3V3 sur la mere ; ceux internes du RP2040 restent coupes.
#include "i2c_hw.h"
#include <string.h>
#include "hardware/gpio.h"
#include "hardware/i2c.h"
#include "hardware/irq.h"
#include "hardware/sync.h"
#include "pico/i2c_slave.h"
#include "../pure/tribuf.h"
#include "pins.h"

static uint8_t s_tx[3][NXS_STATUS_FRAME_LEN];
static tribuf_t s_tx_buf;
static int s_tx_pos = -1; // -1 = pas de lecture en cours

// Une ecriture plus longue qu'une MeterFrame est gardee en longueur, donc rejetee par link_feed.
static uint8_t s_rx[3][NXS_METER_FRAME_LEN];
static size_t s_rx_len_of[3];
static tribuf_t s_rx_buf;
static size_t s_rx_len;

static void __not_in_flash_func(on_i2c)(i2c_inst_t* i2c, i2c_slave_event_t ev) {
    switch (ev) {
    case I2C_SLAVE_RECEIVE:
        while (i2c_get_read_available(i2c)) {
            const uint8_t b = i2c_read_byte_raw(i2c);
            if (s_rx_len < NXS_METER_FRAME_LEN) s_rx[s_rx_buf.writer][s_rx_len] = b;
            if (s_rx_len <= NXS_METER_FRAME_LEN) ++s_rx_len;
        }
        break;
    case I2C_SLAVE_REQUEST:
        if (s_tx_pos < 0) {
            tribuf_reader_acquire(&s_tx_buf);
            s_tx_pos = 0;
        }
        // Au dela de la trame, 0xFF : le maitre qui lit trop verra une CRC ou un magic faux.
        i2c_write_byte_raw(i2c, s_tx_pos < NXS_STATUS_FRAME_LEN ? s_tx[s_tx_buf.reader][s_tx_pos] : 0xFF);
        if (s_tx_pos <= NXS_STATUS_FRAME_LEN) ++s_tx_pos;
        break;
    case I2C_SLAVE_FINISH:
        if (s_rx_len > 0) {
            s_rx_len_of[s_rx_buf.writer] = s_rx_len;
            tribuf_writer_publish(&s_rx_buf);
            s_rx_len = 0;
        }
        s_tx_pos = -1;
        break;
    default:
        break;
    }
}

void i2c_hw_init(void) {
    tribuf_init(&s_tx_buf);
    tribuf_init(&s_rx_buf);
    gpio_init(GP_I2C_SDA);
    gpio_init(GP_I2C_SCL);
    gpio_set_function(GP_I2C_SDA, GPIO_FUNC_I2C);
    gpio_set_function(GP_I2C_SCL, GPIO_FUNC_I2C);
    gpio_disable_pulls(GP_I2C_SDA);
    gpio_disable_pulls(GP_I2C_SCL);
    i2c_init(i2c0, 1000000); // cote esclave, ne fixe que les temps de maintien : suit aussi 400 kHz
    i2c_slave_init(i2c0, NXS_I2C_ADDR, on_i2c);
    irq_set_priority(I2C0_IRQ, PICO_HIGHEST_IRQ_PRIORITY);
}

uint8_t* i2c_hw_status_buffer(void) { return s_tx[s_tx_buf.writer]; }

void i2c_hw_publish_status(void) {
    const uint32_t irq = save_and_disable_interrupts();
    tribuf_writer_publish(&s_tx_buf);
    restore_interrupts(irq);
}

int i2c_hw_take_rx(const uint8_t** data, size_t* len) {
    const uint32_t irq = save_and_disable_interrupts();
    const int fresh = tribuf_reader_acquire(&s_rx_buf);
    const int r = s_rx_buf.reader;
    restore_interrupts(irq);
    if (!fresh) return 0;
    *data = s_rx[r];
    *len = s_rx_len_of[r];
    return 1;
}
