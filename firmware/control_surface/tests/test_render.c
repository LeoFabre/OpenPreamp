// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#include "tinytest.h"
#include <stdlib.h>
#include <string.h>
#include "../src/pure/render.h"

static led_rgb_t L[LED_LINES][LED_MAX_PER_LINE];

static int lit(const led_rgb_t* c) { return c->r || c->g || c->b; }
static int count_lit(int line) {
    int n = 0;
    for (int i = 0; i < led_line_len[line]; ++i) n += lit(&L[line][i]);
    return n;
}
static uint8_t lvl(float db) { return nxs_level_encode(db); }

static void silent(nxs_meters* m) { memset(m, 0, sizeof *m); }

static void mapping_matches_channel_map(void) {
    // moses_band_rgb/channel_map.csv : index 0-17 LEVEL 0->17, 18-35 GR 17->0.
    CHECK_EQ(vu_index(0, BAR_LEVEL, 0), 0);
    CHECK_EQ(vu_index(0, BAR_LEVEL, 17), 17);
    CHECK_EQ(vu_index(0, BAR_GR, 17), 18);
    CHECK_EQ(vu_index(0, BAR_GR, 0), 35);
    // Booth : visuel = 17 - segment (assembly_variants.json). Bas de la barre = segment 17.
    CHECK_EQ(vu_index(1, BAR_LEVEL, 0), 17);
    CHECK_EQ(vu_index(1, BAR_LEVEL, 17), 0);
    CHECK_EQ(vu_index(1, BAR_GR, 0), 18);
    CHECK_EQ(vu_index(1, BAR_GR, 17), 35);
}

static void scale_matches_webapp(void) {
    // meterColor.ts : FLOOR_DB -48, CEIL_DB 0, decay 48 dB/s ; BandMeters.tsx : GR_MAX_DB 12.
    CHECK_EQ(vu_level_segments(-48000), 0);
    CHECK_EQ(vu_level_segments(-96000), 0);
    CHECK_EQ(vu_level_segments(0), 18);
    CHECK_EQ(vu_level_segments(+6000), 18);
    CHECK_EQ(vu_level_segments(-24000), 9);      // milieu de l'echelle
    CHECK_EQ(vu_gr_segments(0), 0);
    CHECK_EQ(vu_gr_segments(12000), 18);
    CHECK_EQ(vu_gr_segments(40000), 18);
    CHECK_EQ(vu_gr_segments(6000), 9);
    CHECK_EQ(vu_gr_segments(300), 1);            // 0,3 dB de GR se voit
    // Couleurs : vert sous 0,7, ambre au dessus, rouge a partir de 0,9 du ratio.
    led_rgb_t c;
    c = vu_level_color(0, 255);  CHECK(c.g && !c.r && !c.b);
    c = vu_level_color(12, 255); CHECK(c.g && !c.r && !c.b);
    c = vu_level_color(13, 255); CHECK(c.g && c.r && !c.b);
    c = vu_level_color(15, 255); CHECK(c.g && c.r && !c.b);
    c = vu_level_color(16, 255); CHECK(c.r && !c.g && !c.b);
    c = vu_level_color(17, 255); CHECK(c.r && !c.g && !c.b);
    c = vu_level_color(17, 16);  CHECK_EQ(c.r, 16);
}

static void attack_and_decay(void) {
    vu_state_t s;
    nxs_meters m; silent(&m);
    vu_init(&s);
    m.masterLevelL = lvl(-6.0f);
    vu_update(&s, &m, 0, 16);
    CHECK_EQ(s.masterL, -6000);        // attaque immediate
    silent(&m);
    vu_update(&s, &m, 100, 100);
    CHECK_EQ(s.masterL, -6000 - 4800); // 48 dB/s
    vu_update(&s, &m, 10100, 10000);
    CHECK_EQ(s.masterL, VU_FLOOR_MDB);
    // GR : 20 dB/s, attaque immediate.
    m.masterGr = nxs_gr_encode(10.0f);
    vu_update(&s, &m, 20000, 16);
    CHECK_EQ(s.masterGr, 10000);
    silent(&m);
    vu_update(&s, &m, 20100, 100);
    CHECK_EQ(s.masterGr, 8000);
    vu_update(&s, &m, 30100, 10000);
    CHECK_EQ(s.masterGr, 0);
}

static void linked_render(void) {
    vu_state_t s;
    nxs_meters m; silent(&m);
    vu_init(&s);
    m.mosesLevel[0] = lvl(0.0f);     // bande 1 pleine
    m.mosesGr[1] = nxs_gr_encode(6.0f);
    m.masterLevelR = lvl(-24.0f);    // R : la rangee du haut de vu_booth
    m.boothLevel = lvl(-24.0f);      // booth : seulement D37
    m.statusLevel[0] = lvl(-20.0f);  // Input A : signal
    m.statusLevel[5] = lvl(-1.0f);   // FX B : presque clip
    vu_update(&s, &m, 0, 16);
    render_linked(&s, L, 255, NULL);

    CHECK_EQ(count_lit(LINE_MOSES1), 18);
    for (int i = 0; i < 18; ++i) CHECK(lit(&L[LINE_MOSES1][i]));
    // GR se remplit du HAUT vers le bas : index 18 (segment 17) en premier.
    CHECK_EQ(count_lit(LINE_MOSES2), 9);
    for (int i = 18; i < 27; ++i) CHECK(lit(&L[LINE_MOSES2][i]));
    // Master muet : D37 noire aussi.
    CHECK_EQ(count_lit(LINE_MASTER), 0);
    CHECK(!lit(&L[LINE_MASTER][36]));
    // Booth inversee : -24 dB = 9 segments visuels, soit les segments 17..9 = index 17..9.
    for (int i = 9; i < 18; ++i) CHECK(lit(&L[LINE_BOOTH][i]));
    for (int i = 0; i < 9; ++i) CHECK(!lit(&L[LINE_BOOTH][i]));
    // Statuts en queue de ligne Booth, index 37..42.
    CHECK_EQ(led_line_len[LINE_BOOTH], 43);
    CHECK(L[LINE_BOOTH][37].g && !L[LINE_BOOTH][37].r);
    CHECK(!lit(&L[LINE_BOOTH][38]));
    CHECK(L[LINE_BOOTH][42].r && !L[LINE_BOOTH][42].g);
    // Statut Booth (D37) : suit le niveau Booth, ici du signal.
    CHECK(L[LINE_BOOTH][36].g && !L[LINE_BOOTH][36].r);
}

static void master_d37_always_dark(void) {
    vu_state_t s;
    nxs_meters m; silent(&m);
    vu_init(&s);
    m.masterLevelL = lvl(-0.5f);
    vu_update(&s, &m, 0, 16);
    render_linked(&s, L, 255, NULL);
    CHECK_EQ(count_lit(LINE_MASTER), 18);
    CHECK(!lit(&L[LINE_MASTER][36]));
    render_standalone(NULL, L, 16);
    CHECK(!lit(&L[LINE_MASTER][36]));
}

static void standalone_mirrors_level_pots(void) {
    uint16_t p[NXS_POT_COUNT];
    memset(p, 0, sizeof p);
    p[POT_INDEX_MOSES_LEVEL_0] = 4095;                                // Moses 1 RV5 : plein
    p[POT_INDEX_MOSES_LEVEL_0 + POT_MOSES_STRIDE * 3] = 2048;         // Moses 4 RV5 : milieu
    p[POT_INDEX_MASTER] = 4095;
    p[POT_INDEX_BOOTH] = 1;
    render_standalone(p, L, RENDER_BRIGHT_STANDALONE);
    CHECK_EQ(count_lit(LINE_MOSES1) , 18);
    CHECK_EQ(count_lit(LINE_MOSES2), 0);
    CHECK_EQ(count_lit(LINE_MOSES4), 9);
    CHECK_EQ(count_lit(LINE_MASTER), 18);
    // Booth : pot quasi nul = barre noire, restent D37 + les 6 statuts allumes faiblement.
    CHECK_EQ(count_lit(LINE_BOOTH), 7);
    for (int i = 36; i < 43; ++i) {
        const led_rgb_t* c = &L[LINE_BOOTH][i];
        CHECK(lit(c));
        CHECK(c->r <= RENDER_BRIGHT_STANDALONE && c->g <= RENDER_BRIGHT_STANDALONE && c->b <= RENDER_BRIGHT_STANDALONE);
    }
    // Les barres GR restent noires et rien ne depasse la luminosite basse.
    for (int i = 18; i < 36; ++i) CHECK(!lit(&L[LINE_MOSES1][i]));
    for (int l = 0; l < LED_LINES; ++l)
        for (int i = 0; i < led_line_len[l]; ++i)
            CHECK(L[l][i].r <= RENDER_BRIGHT_STANDALONE && L[l][i].g <= RENDER_BRIGHT_STANDALONE && L[l][i].b <= RENDER_BRIGHT_STANDALONE);
    // Booth inverse : barre pleine = meme nombre, l'inversion est testee via vu_index.
    p[POT_INDEX_BOOTH] = 4095;
    render_standalone(p, L, RENDER_BRIGHT_STANDALONE);
    CHECK_EQ(count_lit(LINE_BOOTH), 18 + 7);
}

static void standalone_is_safe_for_the_rail(void) {
    // Tout au max en autonome : loin du limiteur (et du 33 ohms du banc).
    uint16_t p[NXS_POT_COUNT];
    for (int i = 0; i < NXS_POT_COUNT; ++i) p[i] = 4095;
    render_standalone(p, L, RENDER_BRIGHT_STANDALONE);
    uint32_t sum = 0;
    for (int l = 0; l < LED_LINES; ++l)
        for (int i = 0; i < led_line_len[l]; ++i) sum += L[l][i].r + L[l][i].g + L[l][i].b;
    const uint32_t ma = sum * 12u / 255u;
    printf("  autonome tout au max : %u mA\n", (unsigned)ma);
    CHECK(ma < 200);
}

static void encode_is_grb_msb_first(void) {
    led_rgb_t c = {0x11, 0x22, 0x33}; // r g b
    CHECK_EQ(led_encode(c), 0x22113300u); // G R B, cale a gauche pour un shift MSB d'abord sur 24 bits
}

// ---- Master stereo + palette + clip (protocole v3, 2026-11-14) ----
static int same_c(led_rgb_t a, led_rgb_t b) { return a.r == b.r && a.g == b.g && a.b == b.b; }
static led_rgb_t rgb(uint8_t r, uint8_t g, uint8_t b) { led_rgb_t c = {r, g, b}; return c; }
static int count_bar(int line, int inv, vu_bar_t bar) {
    int n = 0;
    for (int v = 0; v < VU_SEGMENTS; ++v) n += lit(&L[line][vu_index(inv, bar, v)]);
    return n;
}

static void master_left_right_routing(void) {
    vu_state_t s; nxs_meters m; silent(&m); vu_init(&s);
    m.masterLevelL = lvl(-0.5f);              // L plein
    m.masterGr = nxs_gr_encode(12.0f);        // GR pleine
    m.boothLevel = lvl(-20.0f);
    vu_update(&s, &m, 0, 16);
    render_linked(&s, L, 255, NULL);
    CHECK_EQ(count_bar(LINE_MASTER, 0, BAR_LEVEL), 18); // L : vu_master, rangee du haut
    CHECK_EQ(count_bar(LINE_BOOTH, 1, BAR_LEVEL), 0);   // R muet : vu_booth, rangee du haut eteinte
    CHECK_EQ(count_bar(LINE_MASTER, 0, BAR_GR), 18);    // GR master en bas des deux cartes
    CHECK_EQ(count_bar(LINE_BOOTH, 1, BAR_GR), 18);
    CHECK(L[LINE_BOOTH][VU_D37_INDEX].g);               // D37 = niveau booth (signal : vert)
    silent(&m); vu_init(&s);
    m.masterLevelR = lvl(-24.0f);
    vu_update(&s, &m, 0, 16);
    render_linked(&s, L, 255, NULL);
    CHECK_EQ(count_bar(LINE_MASTER, 0, BAR_LEVEL), 0);
    CHECK_EQ(count_bar(LINE_BOOTH, 1, BAR_LEVEL), 9);
    CHECK(!lit(&L[LINE_BOOTH][VU_D37_INDEX]));          // booth muet : D37 eteinte
}

// v5 (2026-12-01) : flags bit 1 = gauche master, droite booth, chacun sa GR, D37 eteinte.
static void master_booth_mode(void) {
    vu_state_t s; nxs_meters m; silent(&m); vu_init(&s);
    m.flags = NXS_METER_FLAG_VU_BOOTH;
    m.masterLevelL = lvl(-0.5f);              // master (max L/R) : vu_master plein
    m.masterGr = nxs_gr_encode(6.0f);         // GR master : 9 segments, carte Master seulement
    m.masterLevelR = lvl(-24.0f);             // booth : vu_booth a moitie
    m.boothLevel = nxs_gr_encode(12.0f);      // [15] = GR booth : pleine
    vu_update(&s, &m, 0, 16);
    render_linked(&s, L, 255, NULL);
    CHECK_EQ(count_bar(LINE_MASTER, 0, BAR_LEVEL), 18);
    CHECK_EQ(count_bar(LINE_MASTER, 0, BAR_GR), 9);
    CHECK_EQ(count_bar(LINE_BOOTH, 1, BAR_LEVEL), 9);
    CHECK_EQ(count_bar(LINE_BOOTH, 1, BAR_GR), 18);
    CHECK(!lit(&L[LINE_BOOTH][VU_D37_INDEX]));          // D37 eteinte : le booth a sa barre
    // Retour au mode stereo : la GR booth retombe, D37 reprend le niveau booth.
    silent(&m); m.masterGr = nxs_gr_encode(6.0f); m.boothLevel = lvl(-20.0f);
    vu_update(&s, &m, 16, 1000);
    render_linked(&s, L, 255, NULL);
    CHECK_EQ(count_bar(LINE_BOOTH, 1, BAR_GR), 9);      // GR master sur les deux cartes
    CHECK(L[LINE_BOOTH][VU_D37_INDEX].g);
}

static vu_palette_t custom_palette(uint8_t clip_mode) {
    nxs_meters m; silent(&m);
    const uint8_t pal[NXS_PAL_COUNT][3] = {{10, 20, 30}, {40, 50, 60}, {70, 80, 90}, {100, 110, 120}, {200, 210, 220}};
    memcpy(m.palette, pal, sizeof pal);
    m.clipMode = clip_mode;
    return vu_palette_from_meters(&m);
}

static void palette_applied_and_scaled(void) {
    vu_state_t s; nxs_meters m; silent(&m); vu_init(&s);
    m.mosesLevel[0] = lvl(-0.5f); m.mosesGr[0] = nxs_gr_encode(12.0f);
    m.statusLevel[0] = lvl(-20.0f); m.statusLevel[1] = lvl(-1.0f);
    vu_update(&s, &m, 0, 16);
    vu_palette_t p = custom_palette(NXS_CLIP_OFF);
    render_linked(&s, L, 255, &p);
    CHECK(same_c(L[LINE_MOSES1][vu_index(0, BAR_LEVEL, 0)], rgb(10, 20, 30)));   // zone verte
    CHECK(same_c(L[LINE_MOSES1][vu_index(0, BAR_LEVEL, 14)], rgb(40, 50, 60)));  // zone orange
    CHECK(same_c(L[LINE_MOSES1][vu_index(0, BAR_LEVEL, 17)], rgb(70, 80, 90)));  // zone rouge
    CHECK(same_c(L[LINE_MOSES1][vu_index(0, BAR_GR, 5)], rgb(100, 110, 120)));   // GR
    CHECK(same_c(L[LINE_BOOTH][STATUS_FIRST_INDEX], rgb(10, 20, 30)));           // temoin signal : vert palette
    CHECK(same_c(L[LINE_BOOTH][STATUS_FIRST_INDEX + 1], rgb(70, 80, 90)));       // temoin presque clip : rouge
    render_linked(&s, L, 51, &p);                                                // luminosite 20 %
    CHECK(same_c(L[LINE_MOSES1][vu_index(0, BAR_LEVEL, 0)], rgb(2, 4, 6)));
    int mx = 0;
    for (int l = 0; l < LED_LINES; ++l)
        for (int i = 0; i < led_line_len[l]; ++i) {
            if (L[l][i].r > mx) mx = L[l][i].r;
            if (L[l][i].g > mx) mx = L[l][i].g;
            if (L[l][i].b > mx) mx = L[l][i].b;
        }
    CHECK(mx <= 51);
}

static void default_palette_is_the_old_look(void) {
    vu_palette_t d = vu_palette_default();
    CHECK(same_c(d.green, rgb(0, 255, 0))); CHECK(same_c(d.amber, rgb(255, 96, 0)));
    CHECK(same_c(d.red, rgb(255, 0, 0)));   CHECK(same_c(d.gr, rgb(255, 96, 0)));
    CHECK(same_c(d.clip, rgb(255, 255, 255))); CHECK_EQ(d.clipMode, NXS_CLIP_OFF);
}

static void clip_modes(void) {
    vu_state_t s; nxs_meters m; silent(&m); vu_init(&s);
    m.masterLevelL = lvl(0.0f);                                 // 0 dBFS : clip
    m.statusLevel[2] = lvl(0.5f);                               // Input C clippe
    vu_update(&s, &m, 1000, 16);
    vu_palette_t off = custom_palette(NXS_CLIP_OFF), last = custom_palette(NXS_CLIP_LAST), full = custom_palette(NXS_CLIP_FULL);
    const led_rgb_t W = rgb(200, 210, 220);
    render_linked(&s, L, 255, &off);
    CHECK(same_c(L[LINE_MASTER][vu_index(0, BAR_LEVEL, 17)], rgb(70, 80, 90)));  // off : rouge normal
    render_linked(&s, L, 255, &last);
    CHECK(same_c(L[LINE_MASTER][vu_index(0, BAR_LEVEL, 17)], W));                // dernier segment blanc
    CHECK(same_c(L[LINE_MASTER][vu_index(0, BAR_LEVEL, 16)], rgb(70, 80, 90)));
    CHECK(same_c(L[LINE_MASTER][vu_index(0, BAR_LEVEL, 0)], rgb(10, 20, 30)));
    CHECK(same_c(L[LINE_BOOTH][STATUS_FIRST_INDEX + 2], W));                     // temoin clippe : blanc
    CHECK(!same_c(L[LINE_MASTER][vu_index(0, BAR_GR, 17)], W));                  // la GR ne clippe jamais
    render_linked(&s, L, 255, &full);
    for (int v = 0; v < VU_SEGMENTS; ++v) CHECK(same_c(L[LINE_MASTER][vu_index(0, BAR_LEVEL, v)], W));
    CHECK(!same_c(L[LINE_BOOTH][vu_index(1, BAR_LEVEL, 0)], W));                 // R n'a pas clippe
}

static void clip_holds_one_second(void) {
    vu_state_t s; nxs_meters m; silent(&m); vu_init(&s);
    vu_palette_t last = custom_palette(NXS_CLIP_LAST);
    const led_rgb_t W = rgb(200, 210, 220);
    m.masterLevelL = lvl(0.0f);
    vu_update(&s, &m, 5000, 16);                    // un seul bloc de clip
    silent(&m);
    vu_update(&s, &m, 5016, 16);
    render_linked(&s, L, 255, &last);
    CHECK(same_c(L[LINE_MASTER][vu_index(0, BAR_LEVEL, 17)], W));   // tenu alors que le niveau retombe
    vu_update(&s, &m, 5990, 974);
    render_linked(&s, L, 255, &last);
    CHECK(same_c(L[LINE_MASTER][vu_index(0, BAR_LEVEL, 17)], W));
    vu_update(&s, &m, 6001, 11);
    render_linked(&s, L, 255, &last);
    CHECK(!lit(&L[LINE_MASTER][vu_index(0, BAR_LEVEL, 17)]));        // 1 s apres : retombe
    m.masterLevelL = lvl(-0.5f);                                     // juste sous 0 dBFS : pas de clip
    vu_update(&s, &m, 9000, 16);
    render_linked(&s, L, 255, &last);
    CHECK(!same_c(L[LINE_MASTER][vu_index(0, BAR_LEVEL, 17)], W));
    m.masterLevelL = lvl(0.0f);                                      // l'horloge du Pico boucle a 2^32 ms
    vu_update(&s, &m, 0xFFFFFF00u, 16);
    silent(&m);
    vu_update(&s, &m, 0x00000100u, 16);
    render_linked(&s, L, 255, &last);
    CHECK(same_c(L[LINE_MASTER][vu_index(0, BAR_LEVEL, 17)], W));
}

int main(void) {
    master_booth_mode();
    mapping_matches_channel_map();
    scale_matches_webapp();
    attack_and_decay();
    linked_render();
    master_d37_always_dark();
    standalone_mirrors_level_pots();
    standalone_is_safe_for_the_rail();
    encode_is_grb_msb_first();
    master_left_right_routing();
    palette_applied_and_scaled();
    default_palette_is_the_old_look();
    clip_modes();
    clip_holds_one_second();
    TT_END();
}
