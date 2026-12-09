// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#include "inputs.h"

void toggles_init(toggles_t* t, uint8_t initial) {
    t->state = (uint8_t)(initial & 0xFu);
    for (int i = 0; i < TOGGLE_COUNT; ++i) t->count[i] = 0;
}

void toggles_update(toggles_t* t, uint8_t sample) {
    for (int i = 0; i < TOGGLE_COUNT; ++i) {
        const uint8_t bit = (uint8_t)(1u << i);
        if (((sample ^ t->state) & bit) == 0) {
            t->count[i] = 0;
        } else if (++t->count[i] >= TOGGLE_STABLE_SAMPLES) {
            t->state ^= bit;
            t->count[i] = 0;
        }
    }
}

uint8_t toggles_state(const toggles_t* t) { return t->state; }

uint8_t toggles_from_gpio(int g1, int g2, int g3, int g4) {
    return (uint8_t)((g1 ? 0u : 1u) | (g2 ? 0u : 2u) | (g3 ? 0u : 4u) | (g4 ? 0u : 8u));
}
