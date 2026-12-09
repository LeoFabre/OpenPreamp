// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#pragma once
// Limiteur global : somme des consignes (Sigma R+G+B / 255 x 12 mA), luminosite reduite pour rester
// sous 4,5 A. F1 et la protection de l'alimentation protegent le materiel si ce code se trompe.
#include <stddef.h>
#include "led_layout.h"

enum { LED_MA_PER_CHANNEL = 12, LED_LIMIT_MA = 4500 };

uint32_t limiter_sum(const led_rgb_t* leds, size_t n);
uint32_t limiter_current_ma(const led_rgb_t* leds, size_t n);
// Facteur Q16 pour la somme des consignes de TOUTE la trame. 65536 = pas de reduction.
uint32_t limiter_scale_q16(uint32_t sum);
void limiter_scale(led_rgb_t* leds, size_t n, uint32_t q16);
// Raccourci sur un seul tableau. Rend 1 si la trame a ete reduite.
int limiter_apply(led_rgb_t* leds, size_t n);
