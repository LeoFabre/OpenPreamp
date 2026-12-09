// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#pragma once
// Role physique de chaque position de chaque chaine WS2812, pour les animations de boot et de veille.
// Indexe comme les trames (ligne, index de chaine). Coordonnees du generateur de facade
// (hardware/main_module/faceplate/.../main_module_faceplate.py), qui fait foi : tests/check_contract.py
// recalcule toute la table depuis lui, channel_map.csv et assembly_variants.json.
#include <stdint.h>
#include "led_layout.h"

typedef enum { GEO_MOSES, GEO_OUT, GEO_STATUS, GEO_DARK } geo_kind_t;

enum { GEO_STATUS_D37 = 6 };   // rang de la D37 Booth ; 0..5 = Input A, B, C, D, FX A, FX B

typedef struct {
    uint8_t kind;      // geo_kind_t
    uint8_t col;       // GEO_MOSES : colonne physique 0..7 de gauche a droite ; GEO_STATUS : rang 0..6 ; sinon 0
    uint8_t seg;       // 0 = bas (Moses) ou cote potard Master (Master/Booth, segment visuel de vu_index) .. 17
    uint16_t dist_q4;  // distance au centre du potard Master, mm x 16 ; 0 pour GEO_DARK
} led_geo_t;

extern const led_geo_t led_geo[LED_LINES][LED_MAX_PER_LINE];
