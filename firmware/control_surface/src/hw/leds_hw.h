// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "../pure/led_layout.h"

void leds_hw_init(void);             // lignes basses, SM prete
void leds_hw_lines_low(void);        // coupe tout de suite, meme en pleine trame
void leds_hw_lines_on(void);         // rend les lignes au PIO, toujours basses
bool leds_hw_idle(void);
// Copie la trame et lance la premiere ligne ; a n'appeler que si leds_hw_idle().
void leds_hw_start(const led_rgb_t lines[LED_LINES][LED_MAX_PER_LINE], uint32_t scale_q16);
void leds_hw_start_black(void);
void leds_hw_poll(void);             // enchaine les lignes, sans jamais bloquer
