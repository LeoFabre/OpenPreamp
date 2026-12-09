// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#include "tinytest.h"
#include <string.h>
#include "../src/pure/limiter.h"

static led_rgb_t a[LED_TOTAL];

static void fill(uint8_t r, uint8_t g, uint8_t b, int n) {
    memset(a, 0, sizeof a);
    for (int i = 0; i < n; ++i) { a[i].r = r; a[i].g = g; a[i].b = b; }
}

int main(void) {
    CHECK_EQ(LED_TOTAL, 224);
    // Tout blanc : les 8,06 A du contrat.
    fill(255, 255, 255, LED_TOTAL);
    CHECK_EQ(limiter_current_ma(a, LED_TOTAL), 8064);
    CHECK(limiter_apply(a, LED_TOTAL));
    const uint32_t after = limiter_current_ma(a, LED_TOTAL);
    CHECK(after <= LED_LIMIT_MA);
    CHECK(after > LED_LIMIT_MA - LED_TOTAL * 3 * 12 / 255 - 1); // pas plus bas que l'arrondi
    // Sous la limite : intouche, drapeau bas.
    fill(255, 0, 0, 100); // 1,2 A
    CHECK(!limiter_apply(a, LED_TOTAL));
    CHECK_EQ(a[0].r, 255);
    CHECK_EQ(a[99].r, 255);
    // Pile a la limite : 375 canaux pleins = 4,5 A, pas de reduction.
    memset(a, 0, sizeof a);
    for (int i = 0; i < 125; ++i) { a[i].r = 255; a[i].g = 255; a[i].b = 255; }
    CHECK_EQ(limiter_current_ma(a, LED_TOTAL), 4500);
    CHECK(!limiter_apply(a, LED_TOTAL));
    CHECK_EQ(a[0].r, 255);
    // Un canal de plus : reduction, et la teinte reste proportionnelle.
    a[125].r = 255;
    CHECK(limiter_apply(a, LED_TOTAL));
    CHECK(limiter_current_ma(a, LED_TOTAL) <= LED_LIMIT_MA);
    CHECK(a[0].r >= 250 && a[0].r < 255);
    CHECK_EQ(a[0].g, a[0].r);
    // Toute la plage de consignes reste sous la limite (arrondi inclus).
    for (int v = 0; v < 256; v += 5) {
        fill((uint8_t)v, (uint8_t)v, (uint8_t)v, LED_TOTAL);
        limiter_apply(a, LED_TOTAL);
        CHECK(limiter_current_ma(a, LED_TOTAL) <= LED_LIMIT_MA);
    }
    TT_END();
}
