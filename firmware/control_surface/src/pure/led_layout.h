// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#pragma once
// Les six lignes WS2812 de la mere : hardware/main_module/pcb/led_chains.json fait foi
// (tests/check_contract.py compare ce fichier au JSON).
#include <stdint.h>

enum { LINE_MOSES1, LINE_MOSES2, LINE_MOSES3, LINE_MOSES4, LINE_MASTER, LINE_BOOTH, LED_LINES };
enum { LED_MAX_PER_LINE = 43, LED_TOTAL = 36 * 4 + 37 + 43 };

typedef struct { uint8_t r, g, b; } led_rgb_t;

static const uint8_t led_line_len[LED_LINES] = {36, 36, 36, 36, 37, 43};
