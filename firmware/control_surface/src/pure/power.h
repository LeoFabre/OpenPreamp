// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#pragma once
// Sequence d'alimentation des LED (FIRMWARE_LED_CHAINS.md) : une DIN a 3,3 V sur une LED dont le
// VDD est a 0 V viole son maximum absolu. Lignes basses tant que +5 V < 4,3 V, trame noire
// immediate au franchissement, retour aux lignes basses a la perte. Ne s'arrete jamais : le Pico
// peut rester alimente par l'USB a travers D1 alors que les LED ne le sont plus.
#include <stdint.h>

enum { POWER_SENSE_THRESHOLD = 484 }; // 0,39 V sur 4095 a 3,3 V

typedef enum { POWER_NONE, POWER_SEND_BLACK, POWER_LINES_LOW } power_action_t;

typedef struct { uint8_t ok; } power_t;

void power_init(power_t* p);
power_action_t power_update(power_t* p, uint16_t adc12);
int power_ok(const power_t* p);
