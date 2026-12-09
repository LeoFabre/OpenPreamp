// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#pragma once
// Les 4 toggles KILL (pull-up, ferme sur GND) : anti-rebond par bit, N echantillons identiques.
#include <stdint.h>

enum { TOGGLE_COUNT = 4, TOGGLE_STABLE_SAMPLES = 4 }; // echantillon toutes les 5 ms : 20 ms

typedef struct {
    uint8_t state;
    uint8_t count[TOGGLE_COUNT];
} toggles_t;

void toggles_init(toggles_t* t, uint8_t initial);
void toggles_update(toggles_t* t, uint8_t sample);
uint8_t toggles_state(const toggles_t* t);
// Niveaux GPIO des SW1 des bandes 1..4 -> bit n = bande n+1 fermee (contrat StatusFrame).
uint8_t toggles_from_gpio(int g1, int g2, int g3, int g4);
