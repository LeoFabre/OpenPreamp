// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#pragma once
// Rendus de la facade hors VU : boot (cometes violettes), sortie vers le VU, veille (roue de teintes
// en ondes depuis le potard Master), incompatibilite de protocole (rouge qui pulse).
// Maquette de reference : docs/superpowers/specs/assets/2026-11-15-faceplate-animations-mockup.html
// (cometesPotAR, readyFrame, rbOndes). Pur, sans flottant : tables + virgule fixe (RP2040 sans FPU).
// Chaque rendu ecrit toutes les positions de toutes les lignes ; les GEO_DARK restent noires.
#include <stdint.h>
#include "render.h"

void anim_boot(uint32_t t_ms, led_frame_t lines[LED_LINES], uint8_t brightness);
// since_ms : temps depuis l'entree en FACE_EXIT. Au dela de FACE_EXIT_MS, c'est render_linked.
// pal : palette de la web UI (protocole v3+), NULL = defaut.
void anim_exit(const vu_state_t* vu, uint32_t since_ms, led_frame_t lines[LED_LINES], uint8_t brightness,
               const vu_palette_t* pal);
void anim_standby(uint32_t t_ms, led_frame_t lines[LED_LINES], uint8_t brightness);
void anim_mismatch(uint32_t t_ms, led_frame_t lines[LED_LINES], uint8_t brightness);
