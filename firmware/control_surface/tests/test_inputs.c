// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#include "tinytest.h"
#include "../src/pure/inputs.h"

int main(void) {
    toggles_t t;
    toggles_init(&t, 0);
    CHECK_EQ(toggles_state(&t), 0);
    // Un rebond : un seul echantillon ferme ne compte pas.
    toggles_update(&t, 0x1); toggles_update(&t, 0x0);
    CHECK_EQ(toggles_state(&t), 0);
    for (int i = 0; i < TOGGLE_STABLE_SAMPLES - 1; ++i) { toggles_update(&t, 0x1); CHECK_EQ(toggles_state(&t), 0); }
    toggles_update(&t, 0x1);
    CHECK_EQ(toggles_state(&t), 1);
    // Bits independants : le bit 3 bascule sans toucher au bit 0.
    for (int i = 0; i < TOGGLE_STABLE_SAMPLES; ++i) toggles_update(&t, 0x9);
    CHECK_EQ(toggles_state(&t), 0x9);
    // Ouverture aussi debouncee.
    toggles_update(&t, 0x8);
    CHECK_EQ(toggles_state(&t), 0x9);
    for (int i = 0; i < TOGGLE_STABLE_SAMPLES; ++i) toggles_update(&t, 0x8);
    CHECK_EQ(toggles_state(&t), 0x8);
    // Bits hors des 4 toggles ignores.
    for (int i = 0; i < TOGGLE_STABLE_SAMPLES; ++i) toggles_update(&t, 0xF8);
    CHECK_EQ(toggles_state(&t), 0x8);
    // Pullup : GPIO bas = ferme.
    CHECK_EQ(toggles_from_gpio(0, 1, 1, 0), 0x9);
    TT_END();
}
