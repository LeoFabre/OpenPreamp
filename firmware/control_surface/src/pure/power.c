// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#include "power.h"

void power_init(power_t* p) { p->ok = 0; }

power_action_t power_update(power_t* p, uint16_t adc12) {
    const int above = adc12 >= POWER_SENSE_THRESHOLD;
    if (above == (int)p->ok) return POWER_NONE;
    p->ok = (uint8_t)above;
    return above ? POWER_SEND_BLACK : POWER_LINES_LOW;
}

int power_ok(const power_t* p) { return p->ok; }
