// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// Formules de la maquette (t en s) :
//   ease(x) = 1/2 - 1/2 cos(pi x) ; trail(d, h, q) = d < 0 ? exp(-d^2/h) : exp(-d/q) ; dir = signe(sin(pi u)).
//   boot Moses   : u = t/0,9 + 0,34 col, pos = 17 ease(u), k = trail((pos - seg) dir, 1,2, 2,2)
//   boot Out     : u = t/0,9, r = 10 + 80 ease(u) mm, k = trail((r - dist) dir, 30, 10)
//   boot temoins : k = 0,1 + 0,9 exp(-1,2 ((3t - rang) mod 7))
//   veille       : teinte h = dist/260 - t/10 tours, roue saturee, intensite 0,55
//   incompat.    : rouge, intensite 0,1 + 0,9 ease(t) (periode 2 s)
// Virgule fixe : phase u en Q16 (modulo 2 = 1 << 17), intensite k en Q15, argument de exp en Q8.
// Le temps est reduit modulo la periode une fois par trame (quelques divisions) ; par LED, que des
// multiplications et des decalages : pas de division ni de flottant (Cortex-M0+ sans FPU).
#include "anim.h"
#include "face.h"
#include "led_geo.h"

enum { U_ONE = 1 << 16, U_TWO = 1 << 17, X_ONE = 1 << 8 };

static const led_rgb_t kBlack = {0, 0, 0};

// exp(-x) en Q15, x = i/8 pour i = 0..96 (0..12) ; au dela, 0 (sous le 1/255 de toute facon).
static const uint16_t kExp[97] = {
    32768, 28918, 25520, 22521, 19875, 17539, 15479, 13660, 12055, 10638, 9388, 8285, 7312, 6452,
    5694, 5025, 4435, 3914, 3454, 3048, 2690, 2374, 2095, 1849, 1631, 1440, 1271, 1121, 990, 873,
    771, 680, 600, 530, 467, 412, 364, 321, 283, 250, 221, 195, 172, 152, 134, 118, 104, 92, 81, 72,
    63, 56, 49, 43, 38, 34, 30, 26, 23, 21, 18, 16, 14, 12, 11, 10, 9, 8, 7, 6, 5, 5, 4, 4, 3, 3, 2,
    2, 2, 2, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0,
};
enum { EXP_X_MAX_Q8 = 96 << 5 };

// ease(x) en Q15, x = i/64 pour i = 0..64.
static const uint16_t kEase[65] = {
    0, 20, 79, 177, 315, 491, 705, 958, 1247, 1573, 1935, 2331, 2761, 3224, 3719, 4244, 4799, 5381,
    5990, 6624, 7282, 7961, 8661, 9379, 10114, 10864, 11628, 12403, 13188, 13980, 14778, 15580,
    16384, 17188, 17990, 18788, 19580, 20365, 21140, 21904, 22654, 23389, 24107, 24807, 25486,
    26144, 26778, 27387, 27969, 28524, 29049, 29544, 30007, 30437, 30833, 31195, 31521, 31810,
    32063, 32277, 32453, 32591, 32689, 32748, 32768,
};

// x en Q8 (>= 0) -> exp(-x) en Q15, interpolation lineaire.
static uint32_t exp_neg(uint32_t x_q8) {
    if (x_q8 >= EXP_X_MAX_Q8) return 0;
    const uint32_t i = x_q8 >> 5, f = x_q8 & 31u;
    return kExp[i] - (((uint32_t)(kExp[i] - kExp[i + 1]) * f) >> 5);
}

// u en Q16, 0 <= u < 2 -> ease(u) en Q15. ease(2 - u) = ease(u).
static uint32_t ease_q15(uint32_t u) {
    if (u > U_ONE) u = U_TWO - u;
    const uint32_t i = u >> 10, f = u & 1023u;
    if (i >= 64) return kEase[64];
    return kEase[i] + (((uint32_t)(kEase[i + 1] - kEase[i]) * f) >> 10);
}

// trail() avec d en Q8 de l'unite de la formule : x(Q8) = (d^2 >> head_shift) * head_mul >> 16 cote tete,
// d * tail_mul >> 16 cote traine (tail_mul = 65536 / q) ; d_head_max borne d avant le carre (exp < 1/255).
// head_shift : decalage applique a d^2 avant head_mul, pour que le produit tienne sur 32 bits.
static uint32_t trail_q15(int32_t d, uint32_t head_mul, uint32_t head_shift, int32_t d_head_max,
                          uint32_t tail_mul) {
    if (d < 0) {
        if (d <= -d_head_max) return 0;
        return exp_neg((((uint32_t)(d * d) >> head_shift) * head_mul) >> 16);
    }
    return exp_neg(((uint32_t)d * tail_mul) >> 16);
}

// Couleur c ponderee par la luminosite, en Q8 : w = c * b / 255 * 256. Puis w * k(Q15) >> 23 <= b.
typedef struct { uint32_t r, g, b; } wcolor_t;
static wcolor_t weigh(uint8_t r, uint8_t g, uint8_t b, uint8_t brightness) {
    wcolor_t w = {(r * brightness * 257u) >> 8, (g * brightness * 257u) >> 8, (b * brightness * 257u) >> 8};
    return w;
}
static led_rgb_t shade(const wcolor_t* w, uint32_t k_q15) {
    led_rgb_t c = {(uint8_t)((w->r * k_q15) >> 23), (uint8_t)((w->g * k_q15) >> 23),
                   (uint8_t)((w->b * k_q15) >> 23)};
    return c;
}

// Phase u = t / period, modulo 2, en Q16 : deux divisions par trame. period_ms <= 32767.
static uint32_t phase_q16(uint32_t t_ms, uint32_t period_ms) {
    return ((t_ms % (2u * period_ms)) << 16) / period_ms;
}

// --- boot -----------------------------------------------------------------------------------------

enum {
    BOOT_PERIOD_MS = 900,
    BOOT_MOSES_COL_U = 22282,          // 2 * 0,17 tour par colonne, Q16
    BOOT_MOSES_HEAD_MUL = 213,         // 65536 / (1,2 * 256) : d en Q8 segment
    BOOT_MOSES_HEAD_MAX = 972,         // sqrt(12 * 256 * 1,2 * 256) : au dela, exp < 1/255
    BOOT_MOSES_TAIL_MUL = 29789,       // 65536 / 2,2
    BOOT_OUT_HEAD_MUL = 2185,          // d en mm Q8 : x(Q8) = d^2 / 256 / 30 ; 65536 / 30, apres d^2 >> 8
    BOOT_OUT_HEAD_MAX = 4864,          // sqrt(12 * 256 * 30) * 16
    BOOT_OUT_TAIL_MUL = 6554,          // x(Q8) = d / 10 ; 65536 / 10
    BOOT_STATUS_PERIOD_MS = 7000,      // 3t mod 7 : periode 7/3 s, 7 s = 3 periodes entieres
    BOOT_STATUS_X_MUL = 78643          // 1,2 en Q16
};

static uint32_t boot_bar_k(uint32_t u, int32_t pos, int32_t at, uint32_t head_mul, uint32_t head_shift,
                           int32_t head_max, uint32_t tail_mul) {
    const int32_t d = pos - at;
    return trail_q15(u < U_ONE ? d : -d, head_mul, head_shift, head_max, tail_mul); // dir = signe(sin(pi u))
}

void anim_boot(uint32_t t_ms, led_frame_t lines[LED_LINES], uint8_t brightness) {
    const wcolor_t violet = weigh(161, 70, 255, brightness);
    const uint32_t u0 = phase_q16(t_ms, BOOT_PERIOD_MS);
    const int32_t r_q8 = 2560 + (int32_t)((80u * 256u * ease_q15(u0)) >> 15); // 10 + 80 ease(u) mm, Q8
    // 3t en Q8 de tour de 7 : t reduit modulo 7 s puis 3 * 256 / 1000.
    const int32_t t3_q8 = (int32_t)(((t_ms % BOOT_STATUS_PERIOD_MS) * 768u) / 1000u);
    for (int l = 0; l < LED_LINES; ++l)
        for (int i = 0; i < LED_MAX_PER_LINE; ++i) {
            const led_geo_t* g = &led_geo[l][i];
            uint32_t k = 0;
            switch (g->kind) {
            case GEO_MOSES: {
                const uint32_t u = (u0 + g->col * (uint32_t)BOOT_MOSES_COL_U) & (U_TWO - 1u);
                const int32_t pos = (int32_t)((17u * ease_q15(u)) >> 7);           // Q8 segment
                k = boot_bar_k(u, pos, g->seg * X_ONE, BOOT_MOSES_HEAD_MUL, 0, BOOT_MOSES_HEAD_MAX,
                               BOOT_MOSES_TAIL_MUL);
                break;
            }
            case GEO_OUT:
                k = boot_bar_k(u0, r_q8, g->dist_q4 * 16, BOOT_OUT_HEAD_MUL, 8, BOOT_OUT_HEAD_MAX,
                               BOOT_OUT_TAIL_MUL);
                break;
            case GEO_STATUS: {
                int32_t m = t3_q8 - g->col * X_ONE;                                // mod 7
                while (m < 0) m += 7 * X_ONE;
                while (m >= 7 * X_ONE) m -= 7 * X_ONE;
                const uint32_t x = ((uint32_t)m * BOOT_STATUS_X_MUL) >> 16;
                k = 3277u + ((exp_neg(x) * 29491u) >> 15);                         // 0,1 + 0,9 e
                break;
            }
            default: break;
            }
            lines[l][i] = k ? shade(&violet, k) : kBlack;
        }
}

// --- sortie ---------------------------------------------------------------------------------------

void anim_exit(const vu_state_t* vu, uint32_t since_ms, led_frame_t lines[LED_LINES], uint8_t brightness,
               const vu_palette_t* pal) {
    if (since_ms >= FACE_EXIT_RISE_MS) {
        // Chute de 18 segments a 40 seg/s ; une barre montre max(chute, reel). Segment partiel = allume.
        const uint32_t full = VU_SEGMENTS * 1000u;
        const uint32_t fallen = since_ms >= FACE_EXIT_MS ? full
                              : (since_ms - FACE_EXIT_RISE_MS) * FACE_EXIT_FALL_SEG_PER_S;
        const int fall = fallen >= full ? 0 : (int)((full - fallen + 999u) / 1000u);
        render_linked_min(vu, fall, lines, brightness, pal);
        return;
    }
    // Montee : toute la facade, du bas (cote potard pour Master/Booth), temoins allumes.
    const uint32_t reach = since_ms * VU_SEGMENTS;          // seg allume si seg * 350 < dt * 18
    const led_rgb_t on = vu_pal_level_color(pal, 0, brightness); // vert, comme un temoin avec signal
    const led_rgb_t gr = vu_pal_gr_color(pal, brightness);
    for (int l = 0; l < LED_LINES; ++l)
        for (int i = 0; i < LED_MAX_PER_LINE; ++i) {
            const led_geo_t* g = &led_geo[l][i];
            led_rgb_t c = kBlack;
            if (g->kind == GEO_STATUS) c = on;
            else if (g->kind != GEO_DARK && g->seg * (uint32_t)FACE_EXIT_RISE_MS < reach)
                c = i < VU_SEGMENTS ? vu_pal_level_color(pal, g->seg, brightness) : gr;   // 0..17 LEVEL, 18..35 GR
            lines[l][i] = c;
        }
}

// --- veille ---------------------------------------------------------------------------------------

enum {
    STANDBY_PERIOD_MS = 10000,
    STANDBY_DIST_MUL = 64528,          // tours Q16 = dist_q4 / (16 * 260) * 65536 = dist_q4 * 64528 >> 12
    STANDBY_GAIN_Q8 = 141              // 0,55
};

// Roue saturee de la maquette : canal n -> 1 - clamp(min(k, 4 - k), 0, 1), k = (n + 6h) mod 6.
static uint32_t wheel_q16(uint32_t h6, uint32_t n) {
    uint32_t k = h6 + n * U_ONE;
    if (k >= 6u * U_ONE) k -= 6u * U_ONE;
    const uint32_t m = k >= 4u * U_ONE ? 0 : k < 4u * U_ONE - k ? k : 4u * U_ONE - k;
    return U_ONE - (m > U_ONE ? U_ONE : m);
}

void anim_standby(uint32_t t_ms, led_frame_t lines[LED_LINES], uint8_t brightness) {
    const uint32_t t_turn = ((t_ms % STANDBY_PERIOD_MS) << 16) / STANDBY_PERIOD_MS;
    const uint32_t gain = brightness * (uint32_t)STANDBY_GAIN_Q8;   // Q8 ; v(Q16) * gain >> 24
    for (int l = 0; l < LED_LINES; ++l)
        for (int i = 0; i < LED_MAX_PER_LINE; ++i) {
            const led_geo_t* g = &led_geo[l][i];
            if (g->kind == GEO_DARK) { lines[l][i] = kBlack; continue; }
            const uint32_t h = (((uint32_t)g->dist_q4 * STANDBY_DIST_MUL >> 12) - t_turn) & (U_ONE - 1u);
            const uint32_t h6 = h * 6u;
            led_rgb_t c = {(uint8_t)((wheel_q16(h6, 5) * gain + (1u << 23)) >> 24),
                           (uint8_t)((wheel_q16(h6, 3) * gain + (1u << 23)) >> 24),
                           (uint8_t)((wheel_q16(h6, 1) * gain + (1u << 23)) >> 24)};
            lines[l][i] = c;
        }
}

// --- incompatibilite ------------------------------------------------------------------------------

void anim_mismatch(uint32_t t_ms, led_frame_t lines[LED_LINES], uint8_t brightness) {
    // 1/2 - 1/2 cos(2 pi t / 2) = ease(t) : phase u = t / 1 s.
    const uint32_t k = 3277u + ((ease_q15(phase_q16(t_ms, 1000u)) * 29491u) >> 15);
    const led_rgb_t red = {(uint8_t)((brightness * k + (1u << 14)) >> 15), 0, 0};
    for (int l = 0; l < LED_LINES; ++l)
        for (int i = 0; i < LED_MAX_PER_LINE; ++i)
            lines[l][i] = led_geo[l][i].kind == GEO_DARK ? kBlack : red;
}
