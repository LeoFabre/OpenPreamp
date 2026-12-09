// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#include "limiter.h"

// 95 625 = consigne totale correspondant a 4,5 A (4500 x 255 / 12).
#define LIMIT_SUM ((uint32_t)(LED_LIMIT_MA * 255u / LED_MA_PER_CHANNEL))

uint32_t limiter_sum(const led_rgb_t* leds, size_t n) {
    uint32_t s = 0;
    for (size_t i = 0; i < n; ++i) s += (uint32_t)leds[i].r + leds[i].g + leds[i].b;
    return s;
}

uint32_t limiter_current_ma(const led_rgb_t* leds, size_t n) {
    return limiter_sum(leds, n) * LED_MA_PER_CHANNEL / 255u;
}

uint32_t limiter_scale_q16(uint32_t sum) {
    if (sum <= LIMIT_SUM) return 65536u;
    return (uint32_t)(((uint64_t)LIMIT_SUM << 16) / sum); // tronque : on reste sous la limite
}

void limiter_scale(led_rgb_t* leds, size_t n, uint32_t q16) {
    for (size_t i = 0; i < n; ++i) {
        leds[i].r = (uint8_t)((leds[i].r * q16) >> 16);
        leds[i].g = (uint8_t)((leds[i].g * q16) >> 16);
        leds[i].b = (uint8_t)((leds[i].b * q16) >> 16);
    }
}

int limiter_apply(led_rgb_t* leds, size_t n) {
    const uint32_t q = limiter_scale_q16(limiter_sum(leds, n));
    if (q >= 65536u) return 0;
    limiter_scale(leds, n, q);
    return 1;
}
