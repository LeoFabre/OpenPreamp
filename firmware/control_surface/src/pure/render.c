// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#include "render.h"

static const led_rgb_t kBlack = {0, 0, 0};

int vu_index(int inverted, vu_bar_t bar, int visual) {
    const int segment = inverted ? VU_SEGMENTS - 1 - visual : visual; // assembly_variants.json
    return bar == BAR_LEVEL ? segment : VU_SEGMENTS + (VU_SEGMENTS - 1 - segment); // channel_map.csv
}

int vu_level_segments(int32_t mdb) {
    if (mdb <= VU_FLOOR_MDB) return 0;
    if (mdb >= 0) return VU_SEGMENTS;
    // Un segment s'allume au milieu de sa plage de 2,67 dB.
    const int32_t range = -VU_FLOOR_MDB;
    return (int)(((mdb - VU_FLOOR_MDB) * VU_SEGMENTS + range / 2) / range);
}

int vu_gr_segments(int32_t mdb) {
    if (mdb <= 0) return 0;
    if (mdb >= VU_GR_MAX_MDB) return VU_SEGMENTS;
    return (int)((mdb * VU_SEGMENTS + VU_GR_MAX_MDB - 1) / VU_GR_MAX_MDB); // la moindre GR se voit
}

static led_rgb_t green(uint8_t b) { led_rgb_t c = {0, b, 0}; return c; }

static led_rgb_t scale(led_rgb_t c, uint8_t b) {
    led_rgb_t o = {(uint8_t)(c.r * b / 255u), (uint8_t)(c.g * b / 255u), (uint8_t)(c.b * b / 255u)};
    return o;
}
static led_rgb_t rgb3(const uint8_t* p) { led_rgb_t c = {p[0], p[1], p[2]}; return c; }

vu_palette_t vu_palette_default(void) {
    vu_palette_t p = {{0, 255, 0}, {255, 96, 0}, {255, 0, 0}, {255, 96, 0}, {255, 255, 255}, NXS_CLIP_OFF};
    return p;
}

vu_palette_t vu_palette_from_meters(const nxs_meters* m) {
    vu_palette_t p;
    p.green = rgb3(m->palette[NXS_PAL_GREEN]);
    p.amber = rgb3(m->palette[NXS_PAL_AMBER]);
    p.red = rgb3(m->palette[NXS_PAL_RED]);
    p.gr = rgb3(m->palette[NXS_PAL_GR]);
    p.clip = rgb3(m->palette[NXS_PAL_CLIP]);
    p.clipMode = m->clipMode <= NXS_CLIP_FULL ? m->clipMode : (uint8_t)NXS_CLIP_OFF;
    return p;
}

// Ratio au milieu du segment : (s + 0,5) / 18. 0,7 tombe sur s = 13, 0,9 sur s = 16.
static led_rgb_t zone_color(const vu_palette_t* p, int visual) {
    if (visual < 13) return p->green;
    if (visual < 16) return p->amber;
    return p->red;
}

led_rgb_t vu_pal_level_color(const vu_palette_t* pal, int visual, uint8_t brightness) {
    const vu_palette_t d = vu_palette_default();
    return scale(zone_color(pal ? pal : &d, visual), brightness);
}

led_rgb_t vu_pal_gr_color(const vu_palette_t* pal, uint8_t brightness) {
    const vu_palette_t d = vu_palette_default();
    return scale((pal ? pal : &d)->gr, brightness);
}

led_rgb_t vu_level_color(int visual, uint8_t brightness) { return vu_pal_level_color(NULL, visual, brightness); }
led_rgb_t vu_gr_color(uint8_t brightness) { return vu_pal_gr_color(NULL, brightness); }

void vu_init(vu_state_t* s) {
    for (int i = 0; i < NXS_MOSES_BANDS; ++i) { s->mosesLevel[i] = VU_FLOOR_MDB; s->mosesGr[i] = 0; }
    s->masterL = s->masterR = s->boothLevel = VU_FLOOR_MDB;
    s->masterGr = s->boothGr = 0;
    s->vuBooth = 0;
    for (int i = 0; i < NXS_STATUS_LEDS; ++i) { s->status[i] = VU_FLOOR_MDB; s->statusClip[i] = 0; s->statusClipUntil[i] = 0; }
    for (int i = 0; i < VU_CLIP_BARS; ++i) { s->clip[i] = 0; s->clipUntil[i] = 0; }
    s->boothClip = 0;
    s->boothClipUntil = 0;
}

static void ballistic_level(int32_t* disp, uint8_t byte, uint32_t dt_ms) {
    int32_t target = (int32_t)byte * 500 - 96000;
    if (target < VU_FLOOR_MDB) target = VU_FLOOR_MDB;
    const int32_t fallen = *disp - (int32_t)(dt_ms * VU_LEVEL_DECAY_MDB_PER_MS);
    *disp = target >= fallen ? target : fallen;
}

static void ballistic_gr(int32_t* disp, uint8_t byte, uint32_t dt_ms) {
    int32_t target = (int32_t)byte * 500;
    if (target > VU_GR_MAX_MDB) target = VU_GR_MAX_MDB;
    const int32_t fallen = *disp - (int32_t)(dt_ms * VU_GR_DECAY_MDB_PER_MS);
    *disp = target >= fallen ? target : fallen;
}

// 0 dBFS = octet 192 (0,5 dB par pas depuis -96 dBFS). Tenue en arithmetique modulo 2^32.
static void clip_track(uint32_t* until, uint8_t* active, uint8_t byte, uint32_t now) {
    if (byte >= (uint8_t)192) { *until = now + VU_CLIP_HOLD_MS; *active = 1; }
    else if (*active && (int32_t)(*until - now) <= 0) *active = 0;
}

void vu_update(vu_state_t* s, const nxs_meters* m, uint32_t now_ms, uint32_t dt_ms) {
    if (dt_ms > 100000u) dt_ms = 100000u; // pas de debordement apres une longue absence
    for (int i = 0; i < NXS_MOSES_BANDS; ++i) {
        ballistic_level(&s->mosesLevel[i], m->mosesLevel[i], dt_ms);
        ballistic_gr(&s->mosesGr[i], m->mosesGr[i], dt_ms);
        clip_track(&s->clipUntil[VU_CLIP_MOSES0 + i], &s->clip[VU_CLIP_MOSES0 + i], m->mosesLevel[i], now_ms);
    }
    ballistic_level(&s->masterL, m->masterLevelL, dt_ms);
    ballistic_level(&s->masterR, m->masterLevelR, dt_ms);
    ballistic_gr(&s->masterGr, m->masterGr, dt_ms);
    // v5 : en mode VU_BOOTH, [12] = master (max L/R), [14] = booth, [15] = GR booth, D37 eteinte.
    s->vuBooth = (m->flags & NXS_METER_FLAG_VU_BOOTH) ? 1 : 0;
    ballistic_gr(&s->boothGr, s->vuBooth ? m->boothLevel : 0, dt_ms);
    ballistic_level(&s->boothLevel, s->vuBooth ? 0 : m->boothLevel, dt_ms);
    clip_track(&s->clipUntil[VU_CLIP_MASTER_L], &s->clip[VU_CLIP_MASTER_L], m->masterLevelL, now_ms);
    clip_track(&s->clipUntil[VU_CLIP_MASTER_R], &s->clip[VU_CLIP_MASTER_R], m->masterLevelR, now_ms);
    clip_track(&s->boothClipUntil, &s->boothClip, s->vuBooth ? 0 : m->boothLevel, now_ms);
    for (int i = 0; i < NXS_STATUS_LEDS; ++i) {
        ballistic_level(&s->status[i], m->statusLevel[i], dt_ms);
        clip_track(&s->statusClipUntil[i], &s->statusClip[i], m->statusLevel[i], now_ms);
    }
}

static void clear(led_frame_t lines[LED_LINES]) {
    for (int l = 0; l < LED_LINES; ++l)
        for (int i = 0; i < LED_MAX_PER_LINE; ++i) lines[l][i] = kBlack;
}

// Barre de niveau : zones de la palette ; clip tenu = dernier segment ou barre entiere en blanc clip.
static void draw_level(led_rgb_t* line, int inverted, int count, uint8_t clip, const vu_palette_t* p,
                       uint8_t brightness) {
    if (clip && p->clipMode == NXS_CLIP_FULL) {
        for (int v = 0; v < VU_SEGMENTS; ++v) line[vu_index(inverted, BAR_LEVEL, v)] = scale(p->clip, brightness);
        return;
    }
    for (int v = 0; v < count; ++v)
        line[vu_index(inverted, BAR_LEVEL, v)] = scale(zone_color(p, v), brightness);
    if (clip && p->clipMode == NXS_CLIP_LAST)
        line[vu_index(inverted, BAR_LEVEL, VU_SEGMENTS - 1)] = scale(p->clip, brightness);
}

// La barre GR se remplit du haut vers le bas, comme dans la webapp. Elle ne clippe jamais.
static void draw_gr(led_rgb_t* line, int inverted, int count, const vu_palette_t* p, uint8_t brightness) {
    for (int n = 0; n < count; ++n)
        line[vu_index(inverted, BAR_GR, VU_SEGMENTS - 1 - n)] = scale(p->gr, brightness);
}

// Temoins : noir = silence, vert = signal, rouge = pres du clip, blanc clip si le clip est actif.
static led_rgb_t status_color(int32_t mdb, uint8_t clip, const vu_palette_t* p, uint8_t brightness) {
    if (clip && p->clipMode != NXS_CLIP_OFF) return scale(p->clip, brightness);
    if (mdb <= VU_FLOOR_MDB) return kBlack;
    return scale(mdb >= STATUS_RED_MDB ? p->red : p->green, brightness);
}

static int at_least(int n, int min) { return n > min ? n : min; }

void render_linked_min(const vu_state_t* s, int min_segments, led_frame_t lines[LED_LINES], uint8_t brightness,
                       const vu_palette_t* pal) {
    const vu_palette_t d = vu_palette_default();
    const vu_palette_t* p = pal ? pal : &d;
    const int m = min_segments > VU_SEGMENTS ? VU_SEGMENTS : min_segments;
    clear(lines);
    for (int b = 0; b < NXS_MOSES_BANDS; ++b) {
        led_rgb_t* line = lines[LINE_MOSES1 + b];
        draw_level(line, 0, at_least(vu_level_segments(s->mosesLevel[b]), m), s->clip[VU_CLIP_MOSES0 + b], p,
                   brightness);
        draw_gr(line, 0, at_least(vu_gr_segments(s->mosesGr[b]), m), p, brightness);
    }
    // Master en stereo (2026-11-14) : L sur vu_master, R sur vu_booth (remplissage inverse, les deux
    // niveaux partent du bouton master vers l exterieur), GR du limiteur master en bas des deux cartes.
    // Mode VU_BOOTH (v5, 2026-12-01) : masterL = master (max L/R), masterR = booth, chacun sa GR, D37 noire.
    const int gr = at_least(vu_gr_segments(s->masterGr), m);
    const int grB = s->vuBooth ? at_least(vu_gr_segments(s->boothGr), m) : gr;
    draw_level(lines[LINE_MASTER], 0, at_least(vu_level_segments(s->masterL), m), s->clip[VU_CLIP_MASTER_L], p,
               brightness);
    draw_gr(lines[LINE_MASTER], 0, gr, p, brightness);
    draw_level(lines[LINE_BOOTH], 1, at_least(vu_level_segments(s->masterR), m), s->clip[VU_CLIP_MASTER_R], p,
               brightness);
    draw_gr(lines[LINE_BOOTH], 1, grB, p, brightness);
    // D37 de Booth = niveau booth (mode stereo seulement). Celle du Master reste noire (clear).
    if (!s->vuBooth) lines[LINE_BOOTH][VU_D37_INDEX] = status_color(s->boothLevel, s->boothClip, p, brightness);
    for (int i = 0; i < NXS_STATUS_LEDS; ++i)
        lines[LINE_BOOTH][STATUS_FIRST_INDEX + i] = status_color(s->status[i], s->statusClip[i], p, brightness);
}

void render_linked(const vu_state_t* s, led_frame_t lines[LED_LINES], uint8_t brightness, const vu_palette_t* pal) {
    render_linked_min(s, 0, lines, brightness, pal);
}

static int pot_segments(uint16_t pot) {
    const int n = ((int)pot * VU_SEGMENTS) / NXS_POT_MAX;
    return n > VU_SEGMENTS ? VU_SEGMENTS : n;
}

void render_standalone(const uint16_t* pots, led_frame_t lines[LED_LINES], uint8_t brightness) {
    const vu_palette_t d = vu_palette_default(); // sans Bela : pas de palette recue
    clear(lines);
    if (pots) {
        for (int b = 0; b < NXS_MOSES_BANDS; ++b)
            draw_level(lines[LINE_MOSES1 + b], 0,
                       pot_segments(pots[POT_INDEX_MOSES_LEVEL_0 + b * POT_MOSES_STRIDE]), 0, &d, brightness);
        draw_level(lines[LINE_MASTER], 0, pot_segments(pots[POT_INDEX_MASTER]), 0, &d, brightness);
        draw_level(lines[LINE_BOOTH], 1, pot_segments(pots[POT_INDEX_BOOTH]), 0, &d, brightness);
    }
    for (int i = VU_D37_INDEX; i < LED_MAX_PER_LINE; ++i) lines[LINE_BOOTH][i] = green(brightness);
}

