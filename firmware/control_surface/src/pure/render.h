// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#pragma once
// Du niveau a la couleur de chaque LED. Echelle et ballistique reprises de la webapp
// (lib/meterColor.ts, BandMeters.tsx), pour que le VU et l'ecran disent la meme chose :
//   niveau : -48..0 dBFS, 48 dB/s de chute ; GR : 0..12 dB, 20 dB/s de chute ; attaque immediate.
//   couleur : vert sous 0,7 du ratio, ambre jusqu'a 0,9, rouge au dela. La webapp fait un degrade
//   continu de memes bornes ; ici trois teintes franches, l'ambre etant le seul a 2 canaux.
#include <stddef.h>
#include "led_layout.h"
#include "../../../../native-preamp/surface/SurfaceProtocol.h"

enum {
    VU_SEGMENTS = 18,
    VU_FLOOR_MDB = -48000,
    VU_LEVEL_DECAY_MDB_PER_MS = 48,
    VU_GR_MAX_MDB = 12000,
    VU_GR_DECAY_MDB_PER_MS = 20,
    STATUS_RED_MDB = -4800,        // meme borne que le rouge du VU. Provisoire.
    VU_D37_INDEX = 36,
    STATUS_FIRST_INDEX = 37        // Input A, B, C, D, FX A, FX B sur la ligne Booth
};

// Index de scan (pot_scan_map.csv) des pots de niveau : ce sont eux que le mode autonome affiche.
enum {
    POT_INDEX_MOSES_LEVEL_0 = 47,  // POT_MOS1_5 = RV5, Level de la bande
    POT_MOSES_STRIDE = 5,
    POT_INDEX_MASTER = 63,
    POT_INDEX_BOOTH = 64
};

// Luminosites, sur 255. RENDER_BRIGHT_NORMAL est provisoire : a regler sur la facade finie.
// Depuis le protocole v2 (2026-11-14), la luminosite du mode lie vient du Bela (MeterFrame [3], reglee
// dans la web UI) : RENDER_BRIGHT_NORMAL n'est plus que la valeur de repli si l'octet recu vaut 0.
enum { RENDER_BRIGHT_NORMAL = 128, RENDER_BRIGHT_STANDALONE = 16 };

typedef enum { BAR_LEVEL, BAR_GR } vu_bar_t;

// Clip (protocole v3) : octet de niveau >= 0 dBFS, tenu 1 s apres le dernier bloc qui clippe.
enum { VU_CLIP_HOLD_MS = 1000 };

// Barres qui peuvent clipper : 4 Moses, master L, master R. Les temoins ont les leurs.
enum { VU_CLIP_MOSES0 = 0, VU_CLIP_MASTER_L = NXS_MOSES_BANDS, VU_CLIP_MASTER_R, VU_CLIP_BARS };

typedef struct {
    int32_t mosesLevel[NXS_MOSES_BANDS], mosesGr[NXS_MOSES_BANDS];
    int32_t masterL, masterR, masterGr; // L : vu_master, R : vu_booth (rangees du haut) ; GR : rangees du bas
    int32_t boothLevel;                 // D37 de la carte Booth
    int32_t boothGr;                    // mode VU_BOOTH (v5) : rangee du bas de vu_booth
    uint8_t vuBooth;                    // MeterFrame flags bit 1 : gauche = master, droite = booth
    int32_t status[NXS_STATUS_LEDS];
    uint32_t clipUntil[VU_CLIP_BARS], statusClipUntil[NXS_STATUS_LEDS], boothClipUntil;
    uint8_t clip[VU_CLIP_BARS], statusClip[NXS_STATUS_LEDS], boothClip; // tenus a l'instant du dernier vu_update
} vu_state_t;

// Palette de la facade (MeterFrame [23..38], reglee dans la web UI), en pleine luminosite.
typedef struct {
    led_rgb_t green, amber, red, gr, clip;
    uint8_t clipMode; // NXS_CLIP_OFF / _LAST / _FULL
} vu_palette_t;

typedef led_rgb_t led_frame_t[LED_MAX_PER_LINE];

// visual : 0 = bas de la barre sur la facade. inverted = 1 pour la carte Booth, montee retournee.
int vu_index(int inverted, vu_bar_t bar, int visual);
int vu_level_segments(int32_t mdb);
int vu_gr_segments(int32_t mdb);
led_rgb_t vu_level_color(int visual, uint8_t brightness); // palette par defaut
led_rgb_t vu_gr_color(uint8_t brightness);                // palette par defaut : ambre, toute la barre GR

// Les couleurs d'avant la palette (vert, ambre 255/96/0, rouge, ambre, blanc), clip eteint.
vu_palette_t vu_palette_default(void);
vu_palette_t vu_palette_from_meters(const nxs_meters* m);
// Couleur d'un segment LEVEL (zone vert/ambre/rouge) et de la GR dans une palette. pal NULL = defaut.
led_rgb_t vu_pal_level_color(const vu_palette_t* pal, int visual, uint8_t brightness);
led_rgb_t vu_pal_gr_color(const vu_palette_t* pal, uint8_t brightness);

void vu_init(vu_state_t* s);
// now_ms : horloge du Pico (boucle a 2^32), pour la tenue du clip ; dt_ms : pour la ballistique.
void vu_update(vu_state_t* s, const nxs_meters* m, uint32_t now_ms, uint32_t dt_ms);

// Lien vivant : les vrais niveaux. Master L sur vu_master, R sur vu_booth, GR master en bas des deux,
// D37 de Booth = niveau booth. pal NULL = palette par defaut.
void render_linked(const vu_state_t* s, led_frame_t lines[LED_LINES], uint8_t brightness, const vu_palette_t* pal);
// Idem, chaque barre (LEVEL et GR) montrant au moins min_segments : la chute de l'animation de sortie.
void render_linked_min(const vu_state_t* s, int min_segments, led_frame_t lines[LED_LINES], uint8_t brightness,
                       const vu_palette_t* pal);
// Lien absent : chaque barre LEVEL recopie son pot de niveau, statuts allumes faiblement.
// Permet de valider une facade montee sans Bela. pots peut etre NULL (tout a zero).
void render_standalone(const uint16_t* pots, led_frame_t lines[LED_LINES], uint8_t brightness);

// Mot FIFO PIO : G R B, poids fort d'abord, cale a gauche (autopull 24 bits).
static inline uint32_t led_encode(led_rgb_t c) {
    return ((uint32_t)c.g << 24) | ((uint32_t)c.r << 16) | ((uint32_t)c.b << 8);
}
