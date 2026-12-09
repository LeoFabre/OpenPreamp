// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#pragma once
// Etat du lien avec le Bela : derniere MeterFrame valide + timeout du contrat.
#include <stddef.h>
#include "../../../../native-preamp/surface/SurfaceProtocol.h"

typedef struct {
    nxs_meters meters;
    uint32_t last_ms;
    uint8_t seen;
    uint32_t accepted, rejected;
    // Derniere trame bien formee d'une AUTRE version de protocole (le Bela parle, mais pas notre langue).
    uint32_t other_ms;
    uint8_t other_seen, other_version;
} link_t;

void link_init(link_t* l);
int link_feed(link_t* l, const uint8_t* frame, size_t len, uint32_t now_ms);
int link_up(const link_t* l, uint32_t now_ms);
// Vrai si une trame d'une autre version est arrivee depuis moins de NXS_LINK_TIMEOUT_MS et que le lien n'est pas etabli.
int link_other_version(const link_t* l, uint32_t now_ms);
