// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#pragma once
// Machine d'etat de la facade : choisit le mode d'affichage (boot, sortie, VU, veille, incompatibilite).
// Pure : entrees simples, aucun SDK. Le rendu consulte le mode (et `test`), il ne decide rien.
#include <stdint.h>
#include "../../../../native-preamp/surface/SurfaceProtocol.h"

typedef enum { FACE_BOOT, FACE_EXIT, FACE_VU, FACE_STANDBY, FACE_MISMATCH } face_mode_t;

enum {
    FACE_EXIT_RISE_MS = 350,
    FACE_EXIT_FALL_SEG_PER_S = 40,
    FACE_EXIT_MS = 350 + 18 * 1000 / 40,   // 800 : montee + chute complete
    FACE_SOUND_LEVEL_BYTE = 72,            // -60 dBFS, encodage (dB+96)*2
    FACE_BRIGHT_ANIM = 32                  // luminosite boot / veille / incompatibilite. Provisoire.
};

typedef struct {
    uint8_t link_up, other_version, gesture, master_level, booth_level, idle;
} face_inputs_t;

typedef struct {
    face_mode_t mode;
    uint32_t since_ms, activity_ms;
    uint8_t test;                          // bascule par la console ; ne change pas le mode
} face_t;

void        face_init(face_t* f, uint32_t now_ms);                  // -> FACE_BOOT
face_mode_t face_update(face_t* f, const face_inputs_t* in, uint32_t now_ms);
void        face_toggle_test(face_t* f);                            // commande console 't'
// Vrai si une valeur FILTREE (NXS_POT_COUNT) ou un KILL a change. Le prev est mis a jour par l'appelant.
int         face_gesture(const uint16_t* prev, const uint16_t* now, uint8_t prev_toggles, uint8_t now_toggles);
