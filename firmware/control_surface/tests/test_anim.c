// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#include "tinytest.h"
#include <math.h>
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif
#include <stdlib.h>
#include <string.h>
#include "../src/pure/anim.h"
#include "../src/pure/face.h"
#include "../src/pure/led_geo.h"

static led_frame_t L[LED_LINES], R[LED_LINES];

static int lit(const led_rgb_t* c) { return c->r || c->g || c->b; }

static vu_state_t busy_vu(void) {
    vu_state_t v;
    vu_init(&v);
    for (int b = 0; b < NXS_MOSES_BANDS; ++b) { v.mosesLevel[b] = -6000 * b; v.mosesGr[b] = 3000 * b; }
    v.masterL = -3000; v.masterR = -9000; v.masterGr = 9000; v.boothLevel = -20000;
    for (int i = 0; i < NXS_STATUS_LEDS; ++i) v.status[i] = i & 1 ? -1000 : -30000;
    return v;
}

typedef enum { R_BOOT, R_EXIT, R_STANDBY, R_MISMATCH, R_COUNT } which_t;

static void render(which_t w, uint32_t t, uint8_t b) {
    vu_state_t v = busy_vu();
    switch (w) {
    case R_BOOT:     anim_boot(t, L, b); break;
    case R_EXIT:     anim_exit(&v, t % 1000u, L, b, NULL); break;
    case R_STANDBY:  anim_standby(t, L, b); break;
    case R_MISMATCH: anim_mismatch(t, L, b); break;
    default: break;
    }
}

// (a) et (g) : rien d'allume hors des LED montees, rien au dessus de la luminosite demandee.
static void dark_stays_dark_and_brightness_caps(void) {
    static const uint8_t bright[] = {FACE_BRIGHT_ANIM, RENDER_BRIGHT_NORMAL, 255};
    int dark_lit = 0, over = 0;
    for (int w = 0; w < R_COUNT; ++w)
        for (unsigned bi = 0; bi < sizeof bright; ++bi)
            for (uint32_t k = 0; k < 50; ++k) {
                const uint32_t t = k * 97u + (k > 40 ? 3600000u * k : 0u); // aussi apres des heures
                memset(L, 0x5a, sizeof L);                                  // tout doit etre ecrit
                render((which_t)w, t, bright[bi]);
                for (int l = 0; l < LED_LINES; ++l)
                    for (int i = 0; i < LED_MAX_PER_LINE; ++i) {
                        const led_rgb_t c = L[l][i];
                        if (led_geo[l][i].kind == GEO_DARK && lit(&c)) ++dark_lit;
                        if (c.r > bright[bi] || c.g > bright[bi] || c.b > bright[bi]) ++over;
                    }
            }
    CHECK_EQ(dark_lit, 0);
    CHECK_EQ(over, 0);
}

static int brightest_out(void) {
    int best = -1, bl = -1, bi = -1;
    for (int l = 0; l < LED_LINES; ++l)
        for (int i = 0; i < LED_MAX_PER_LINE; ++i) {
            if (led_geo[l][i].kind != GEO_OUT) continue;
            const int s = L[l][i].r + L[l][i].g + L[l][i].b;
            if (s > best) { best = s; bl = l; bi = i; }
        }
    return led_geo[bl][bi].dist_q4;
}

// (b) l'onde du Master part du potard et va jusqu'au bout de la barre.
static void boot_master_wave_leaves_the_knob(void) {
    anim_boot(0, L, 255);
    CHECK(brightest_out() <= 20 * 16);
    anim_boot(900, L, 255);
    CHECK(brightest_out() >= 80 * 16);
}

// (c) violet : jamais plus de vert que de rouge, et du bleu partout ou c'est allume.
static void boot_is_violet(void) {
    int bad = 0;
    for (uint32_t k = 0; k < 50; ++k) {
        anim_boot(k * 61u, L, FACE_BRIGHT_ANIM);
        for (int l = 0; l < LED_LINES; ++l)
            for (int i = 0; i < LED_MAX_PER_LINE; ++i) {
                const led_rgb_t c = L[l][i];
                if (c.g > c.r || (lit(&c) && c.b < c.r)) ++bad;
            }
    }
    CHECK_EQ(bad, 0);
}

static int bar_count(int line, int gr) {
    int n = 0;
    for (int i = gr ? VU_SEGMENTS : 0; i < (gr ? 2 * VU_SEGMENTS : VU_SEGMENTS); ++i) n += lit(&L[line][i]);
    return n;
}

// (d) la sortie monte, puis redescend jusqu'au VU reel.
static void exit_rises_then_falls_to_vu(void) {
    vu_state_t v;
    vu_init(&v);
    anim_exit(&v, 0, L, RENDER_BRIGHT_NORMAL, NULL);
    for (int l = 0; l < LED_LINES; ++l) { CHECK_EQ(bar_count(l, 0), 0); CHECK_EQ(bar_count(l, 1), 0); }
    anim_exit(&v, 349, L, RENDER_BRIGHT_NORMAL, NULL);
    int unlit = 0;
    for (int l = 0; l < LED_LINES; ++l)
        for (int i = 0; i < LED_MAX_PER_LINE; ++i)
            if (led_geo[l][i].kind != GEO_DARK && !lit(&L[l][i])) ++unlit;
    CHECK_EQ(unlit, 0);
    // Couleurs du VU pendant la montee : haut du LEVEL rouge, GR ambre, temoins verts.
    CHECK(L[LINE_MOSES1][17].r && !L[LINE_MOSES1][17].g);
    CHECK(L[LINE_MOSES1][0].g && !L[LINE_MOSES1][0].r);
    CHECK(L[LINE_MOSES1][20].r && L[LINE_MOSES1][20].g && !L[LINE_MOSES1][20].b);
    CHECK(L[LINE_BOOTH][STATUS_FIRST_INDEX].g);
    // Avec la palette de la web UI, la montee prend ses couleurs (ici un vert bleu, une GR violette).
    {
        vu_palette_t p = vu_palette_default();
        p.green = (led_rgb_t){0, 0, 255}; p.gr = (led_rgb_t){255, 0, 255};
        anim_exit(&v, 349, L, 255, &p);
        CHECK(L[LINE_MOSES1][0].b == 255 && !L[LINE_MOSES1][0].g);
        CHECK(L[LINE_MOSES1][20].r == 255 && L[LINE_MOSES1][20].b == 255 && !L[LINE_MOSES1][20].g);
    }

    // A mi-chute (500 ms : 18 - 6 = 12 segments), chaque barre montre le max de la chute et du reel.
    v.mosesLevel[0] = 0;            // 18 segments
    v.mosesLevel[1] = -40000;       // 3
    v.masterGr = VU_GR_MAX_MDB;     // 18
    anim_exit(&v, 500, L, RENDER_BRIGHT_NORMAL, NULL);
    CHECK_EQ(bar_count(LINE_MOSES1, 0), 18);
    CHECK_EQ(bar_count(LINE_MOSES2, 0), 12);
    CHECK_EQ(bar_count(LINE_MOSES2, 1), 12);
    CHECK_EQ(bar_count(LINE_MASTER, 1), 18);
    CHECK_EQ(bar_count(LINE_BOOTH, 1), 18);            // GR master en bas des deux cartes (v3)
    CHECK(lit(&L[LINE_MOSES2][VU_SEGMENTS]));          // la GR pend du haut, comme render_linked
    CHECK(!lit(&L[LINE_MOSES2][2 * VU_SEGMENTS - 1]));

    // Au bout (800 ms) avec le VU au plancher : exactement render_linked, temoins compris.
    vu_init(&v);
    v.status[0] = -1000; v.status[3] = -30000;
    anim_exit(&v, FACE_EXIT_MS, L, RENDER_BRIGHT_NORMAL, NULL);
    render_linked(&v, R, RENDER_BRIGHT_NORMAL, NULL);
    CHECK(memcmp(L, R, sizeof L) == 0);
    anim_exit(&v, 0xFFFFFFF0u, L, RENDER_BRIGHT_NORMAL, NULL);   // appele trop tard : toujours le VU
    CHECK(memcmp(L, R, sizeof L) == 0);
    for (int l = 0; l < LED_LINES; ++l) { CHECK_EQ(bar_count(l, 0), 0); CHECK_EQ(bar_count(l, 1), 0); }
    CHECK(lit(&L[LINE_BOOTH][STATUS_FIRST_INDEX]));
    CHECK(lit(&L[LINE_BOOTH][STATUS_FIRST_INDEX + 3]));
    CHECK(!lit(&L[LINE_BOOTH][STATUS_FIRST_INDEX + 1]));
}

// (e) veille : la teinte ne depend que de la distance au Master ; 130 mm = un demi-tour.
static void standby_hue_follows_distance(void) {
    int same_bad = 0, half_pairs = 0, half_bad = 0;
    for (uint32_t k = 0; k < 10; ++k) {
        anim_standby(k * 1234u, L, 255);
        for (int l1 = 0; l1 < LED_LINES; ++l1)
            for (int i1 = 0; i1 < LED_MAX_PER_LINE; ++i1)
                for (int l2 = 0; l2 < LED_LINES; ++l2)
                    for (int i2 = 0; i2 < LED_MAX_PER_LINE; ++i2) {
                        const led_geo_t *a = &led_geo[l1][i1], *b = &led_geo[l2][i2];
                        if (a->kind == GEO_DARK || b->kind == GEO_DARK) continue;
                        const led_rgb_t ca = L[l1][i1], cb = L[l2][i2];
                        if (a->dist_q4 == b->dist_q4 && memcmp(&ca, &cb, sizeof ca)) ++same_bad;
                        if (abs((int)b->dist_q4 - (int)a->dist_q4 - 130 * 16) <= 8) {
                            // Roue saturee : la teinte opposee est le complement, canal par canal.
                            ++half_pairs;
                            const int full = (int)(0.55 * 255);
                            if (abs(ca.r + cb.r - full) > 3 || abs(ca.g + cb.g - full) > 3 ||
                                abs(ca.b + cb.b - full) > 3) ++half_bad;
                        }
                    }
    }
    CHECK_EQ(same_bad, 0);
    CHECK(half_pairs > 0);
    CHECK_EQ(half_bad, 0);
}

// (f) incompatibilite : rouge seul, partout, pulse de 0,1 a 1 en 2 s.
static void mismatch_is_red_pulse(void) {
    int bad = 0;
    for (uint32_t k = 0; k < 50; ++k) {
        anim_mismatch(k * 83u, L, 200);
        for (int l = 0; l < LED_LINES; ++l)
            for (int i = 0; i < LED_MAX_PER_LINE; ++i) {
                const led_rgb_t c = L[l][i];
                if (c.g || c.b) ++bad;
                if (led_geo[l][i].kind != GEO_DARK && c.r != L[LINE_BOOTH][STATUS_FIRST_INDEX].r) ++bad;
            }
    }
    CHECK_EQ(bad, 0);
    anim_mismatch(0, L, 200);    CHECK_EQ(L[LINE_MASTER][0].r, 20);
    anim_mismatch(1000, L, 200); CHECK_EQ(L[LINE_MASTER][0].r, 200);
    anim_mismatch(2000, L, 200); CHECK_EQ(L[LINE_MASTER][0].r, 20);
}

// Reference flottante des formules de la maquette (hote seulement) : les tables restent fideles.
static double ease(double x) { return 0.5 - 0.5 * cos(M_PI * x); }
static double trail(double d, double h, double q) { return d < 0 ? exp(-d * d / h) : exp(-d / q); }
static double near_turn(double u) { return fabs(u - floor(u + 0.5)) < 0.003; } // demi-tour : la traine bascule

static double boot_ref(const led_geo_t* g, double t, int* skip) {
    *skip = 0;
    if (g->kind == GEO_STATUS) {
        const double m = fmod(fmod(3 * t - g->col, 7) + 7, 7);
        return 0.1 + 0.9 * exp(-1.2 * m);
    }
    const double u = g->kind == GEO_MOSES ? t / 0.9 + 2 * (0.17 * g->col) : t / 0.9;
    *skip = near_turn(u);
    const double dir = sin(M_PI * u) < 0 ? -1 : 1;
    if (g->kind == GEO_MOSES) return trail((17 * ease(u) - g->seg) * dir, 1.2, 2.2);
    return trail((10 + 80 * ease(u) - g->dist_q4 / 16.0) * dir, 30, 10);
}

static void hsv_ref(double h, double out[3]) {
    h = fmod(fmod(h, 1) + 1, 1);
    static const int n[3] = {5, 3, 1};
    for (int c = 0; c < 3; ++c) {
        const double k = fmod(n[c] + h * 6, 6);
        out[c] = 255 * (1 - fmax(0, fmin(fmin(k, 4 - k), 1)));
    }
}

static void renders_match_the_mockup_formulas(void) {
    static const double violet[3] = {161, 70, 255};
    int boot_bad = 0, boot_n = 0, sb_bad = 0, mm_bad = 0;
    for (uint32_t k = 0; k < 60; ++k) {
        const uint32_t ms = k * 37u + 11u + (k > 50 ? 86400000u : 0u);
        const double t = ms / 1000.0;
        anim_boot(ms, L, 255);
        for (int l = 0; l < LED_LINES; ++l)
            for (int i = 0; i < LED_MAX_PER_LINE; ++i) {
                const led_geo_t* g = &led_geo[l][i];
                if (g->kind == GEO_DARK) continue;
                int skip;
                const double kk = boot_ref(g, t, &skip);
                if (skip) continue;
                ++boot_n;
                const uint8_t* c = &L[l][i].r;
                for (int ch = 0; ch < 3; ++ch)
                    if (fabs(c[ch] - violet[ch] * kk) > 2) ++boot_bad;
            }
        anim_standby(ms, L, 255);
        for (int l = 0; l < LED_LINES; ++l)
            for (int i = 0; i < LED_MAX_PER_LINE; ++i) {
                const led_geo_t* g = &led_geo[l][i];
                if (g->kind == GEO_DARK) continue;
                double rgb[3];
                hsv_ref(g->dist_q4 / 16.0 / 260 - t / 10, rgb);
                const uint8_t* c = &L[l][i].r;
                for (int ch = 0; ch < 3; ++ch)
                    if (fabs(c[ch] - 0.55 * rgb[ch]) > 2) ++sb_bad;
            }
        anim_mismatch(ms, L, 255);
        const double km = 0.1 + 0.9 * (0.5 - 0.5 * cos(2 * M_PI * t / 2));
        if (fabs(L[LINE_MOSES1][0].r - 255 * km) > 2) ++mm_bad;
    }
    CHECK(boot_n > 5000);
    CHECK_EQ(boot_bad, 0);
    CHECK_EQ(sb_bad, 0);
    CHECK_EQ(mm_bad, 0);
}

int main(void) {
    dark_stays_dark_and_brightness_caps();
    boot_master_wave_leaves_the_knob();
    boot_is_violet();
    exit_rises_then_falls_to_vu();
    standby_hue_follows_distance();
    mismatch_is_red_pulse();
    renders_match_the_mockup_formulas();
    TT_END();
}
