// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#pragma once
// Filtre d'un pot. Contrat de SurfaceProtocol.h : un pot immobile rend EXACTEMENT la meme valeur
// d'une trame a l'autre, parce que le moteur traite tout changement comme un geste.
//
// Une simple hysteresis ne suffit pas : apres un geste, la valeur reste collee au bord de sa bande,
// du cote du dernier mouvement, et la moindre derive la refait bouger. D'ou deux etats :
//   STILL  : fige tant que |brut - position| <= POT_WAKE, bande centree, dans les deux sens ;
//   MOVING : suit le brut au pas de POT_TRACK, puis revient a STILL apres POT_QUIET_SCANS calmes.
//
// POT_WAKE doit couvrir bruit ADC + diaphonie du mux : voir README (12 counts de diaphonie calcules).
#include <stdint.h>

enum {
    POT_WAKE = 16,        // 0,39 %
    POT_TRACK = 4,        // 0,1 %, seulement en mouvement
    POT_QUIET_SCANS = 5,  // ~100 ms a 50 scans/s
    POT_END_MARGIN = 24,  // l'ADC et la piste n'atteignent pas forcement les rails : 0 et 4095
                          // doivent rester atteignables (un Gain coupe, un Master plein)
    POT_FLAP_ADD = 2,     // inversion franche d'un scan a l'autre : +2, sinon -1 (equilibre a 8 Hz a 50 scans/s)
    POT_FLAP_LIMIT = 12   // ~500 ms de bruit plein ~ echelle : gel. Un geste a 8 Hz ne monte pas
};

typedef struct {
    uint16_t pos;      // position retenue, en unites brutes
    uint16_t last_raw;
    int8_t last_dir;
    uint8_t moving;
    uint8_t quiet;
    uint8_t flap;
    uint8_t frozen;
} pot_filter_t;

void pot_filter_init(pot_filter_t* f, uint16_t raw);
uint16_t pot_filter_update(pot_filter_t* f, uint16_t raw);
uint16_t pot_filter_output(const pot_filter_t* f);
int pot_filter_flapping(const pot_filter_t* f);
