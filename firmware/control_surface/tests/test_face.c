// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#include "tinytest.h"
#include <stdint.h>
#include "../src/pure/face.h"

static face_inputs_t up(void) { face_inputs_t i = {1, 0, 0, 0, 0, 0}; return i; }

// Amene la machine en VU a partir de t0 ; retourne l'instant d'entree en VU.
static uint32_t to_vu(face_t* f, uint32_t t0) {
    face_inputs_t in = up();
    face_update(f, &in, t0);
    face_update(f, &in, t0 + FACE_EXIT_MS);
    return t0 + FACE_EXIT_MS;
}

static void boot_until_link(void) {
    face_t f; face_init(&f, 0);
    face_inputs_t in = {0, 0, 0, 0, 0, 0};
    CHECK_EQ(f.mode, FACE_BOOT);
    CHECK_EQ(face_update(&f, &in, 5000), FACE_BOOT);
    in.link_up = 1;
    CHECK_EQ(face_update(&f, &in, 6000), FACE_EXIT);
}

static void exit_then_vu_at_800ms(void) {
    CHECK_EQ(FACE_EXIT_MS, 800);
    face_t f; face_init(&f, 0);
    face_inputs_t in = up();
    CHECK_EQ(face_update(&f, &in, 1000), FACE_EXIT);
    CHECK_EQ(face_update(&f, &in, 1799), FACE_EXIT);
    CHECK_EQ(face_update(&f, &in, 1800), FACE_VU);
    CHECK_EQ(f.activity_ms, 1800u);
}

static void standby_after_30s_default(void) {
    face_t f; face_init(&f, 0);
    uint32_t t = to_vu(&f, 0);
    face_inputs_t in = up();
    CHECK_EQ(face_update(&f, &in, t + 29999), FACE_VU);
    CHECK_EQ(face_update(&f, &in, t + 30000), FACE_STANDBY);
}

static void standby_after_custom_delay(void) {
    face_t f; face_init(&f, 0);
    uint32_t t = to_vu(&f, 0);
    face_inputs_t in = up(); in.idle = 6;
    CHECK_EQ(face_update(&f, &in, t + 59999), FACE_VU);
    CHECK_EQ(face_update(&f, &in, t + 60000), FACE_STANDBY);
}

static void never_standby_when_off(void) {
    face_t f; face_init(&f, 0);
    uint32_t t = to_vu(&f, 0);
    face_inputs_t in = up(); in.idle = 255;
    CHECK_EQ(face_update(&f, &in, t + 3600000u), FACE_VU);
}

static void gesture_wakes(void) {
    face_t f; face_init(&f, 0);
    uint32_t t = to_vu(&f, 0);
    face_inputs_t in = up();
    CHECK_EQ(face_update(&f, &in, t + 30000), FACE_STANDBY);
    in.gesture = 1;
    CHECK_EQ(face_update(&f, &in, t + 31000), FACE_VU);
    CHECK_EQ(f.activity_ms, t + 31000);
    in.gesture = 0;
    CHECK_EQ(face_update(&f, &in, t + 31000 + 29999), FACE_VU);
    CHECK_EQ(face_update(&f, &in, t + 31000 + 30000), FACE_STANDBY);
}

static void sound_wakes(void) {
    face_t f; face_init(&f, 0);
    uint32_t t = to_vu(&f, 0);
    face_inputs_t in = up();
    CHECK_EQ(face_update(&f, &in, t + 30000), FACE_STANDBY);
    in.master_level = 72;
    CHECK_EQ(face_update(&f, &in, t + 30010), FACE_STANDBY);
    in.master_level = 73;
    CHECK_EQ(face_update(&f, &in, t + 30020), FACE_VU);
    in.master_level = 0;
    CHECK_EQ(face_update(&f, &in, t + 30020 + 30000), FACE_STANDBY);
    in.booth_level = 72;
    CHECK_EQ(face_update(&f, &in, t + 60030), FACE_STANDBY);
    in.booth_level = 73;
    CHECK_EQ(face_update(&f, &in, t + 60040), FACE_VU);
}

static void link_loss_from_every_mode(void) {
    for (int m = 0; m < 4; ++m) {
        face_t f; face_init(&f, 0);
        face_inputs_t in = up();
        uint32_t t = 100;
        face_update(&f, &in, t);
        if (m >= 1) { t += FACE_EXIT_MS; face_update(&f, &in, t); }
        if (m >= 2) { t += 30000; face_update(&f, &in, t); }
        if (m == 0) CHECK_EQ(f.mode, FACE_EXIT);
        if (m == 1) CHECK_EQ(f.mode, FACE_VU);
        if (m == 2) CHECK_EQ(f.mode, FACE_STANDBY);
        if (m == 3) { in.idle = 255; face_update(&f, &in, t); CHECK_EQ(f.mode, FACE_VU); }
        in.link_up = 0;
        t += 10;
        CHECK_EQ(face_update(&f, &in, t), FACE_BOOT);
        in.link_up = 1;
        t += 10;
        CHECK_EQ(face_update(&f, &in, t), FACE_EXIT);
        CHECK_EQ(face_update(&f, &in, t + FACE_EXIT_MS - 1), FACE_EXIT);
        CHECK_EQ(face_update(&f, &in, t + FACE_EXIT_MS), FACE_VU);
    }
    // depuis BOOT
    face_t f; face_init(&f, 0);
    face_inputs_t in = {0, 0, 0, 0, 0, 0};
    CHECK_EQ(face_update(&f, &in, 10), FACE_BOOT);
}

static void mismatch_when_other_version(void) {
    face_t f; face_init(&f, 0);
    face_inputs_t in = {0, 1, 0, 0, 0, 0};
    CHECK_EQ(face_update(&f, &in, 100), FACE_MISMATCH);
    CHECK_EQ(face_update(&f, &in, 200), FACE_MISMATCH);
    in.other_version = 0;
    CHECK_EQ(face_update(&f, &in, 300), FACE_BOOT);
    in.other_version = 1;
    CHECK_EQ(face_update(&f, &in, 400), FACE_MISMATCH);
    in.other_version = 0; in.link_up = 1;
    CHECK_EQ(face_update(&f, &in, 500), FACE_EXIT);
    // depuis VU
    CHECK_EQ(face_update(&f, &in, 500 + FACE_EXIT_MS), FACE_VU);
    in.link_up = 0; in.other_version = 1;
    CHECK_EQ(face_update(&f, &in, 2000), FACE_MISMATCH);
}

static void standby_across_ms_wrap(void) {
    face_t f; face_init(&f, 0);
    face_inputs_t in = up();
    uint32_t t0 = UINT32_MAX - 1000 - FACE_EXIT_MS;
    face_update(&f, &in, t0);
    face_update(&f, &in, t0 + FACE_EXIT_MS);
    CHECK_EQ(f.mode, FACE_VU);
    CHECK_EQ(f.activity_ms, UINT32_MAX - 1000);
    CHECK_EQ(face_update(&f, &in, (uint32_t)(UINT32_MAX - 1000 + 29999)), FACE_VU);
    CHECK_EQ(face_update(&f, &in, (uint32_t)(UINT32_MAX - 1000 + 30000)), FACE_STANDBY);
}

static void disable_while_standby(void) {
    face_t f; face_init(&f, 0);
    uint32_t t = to_vu(&f, 0);
    face_inputs_t in = up();
    CHECK_EQ(face_update(&f, &in, t + 30000), FACE_STANDBY);
    in.idle = 255;
    CHECK_EQ(face_update(&f, &in, t + 30001), FACE_VU);
}

static void test_toggle_keeps_mode(void) {
    face_t f; face_init(&f, 0);
    CHECK_EQ(f.test, 0);
    face_toggle_test(&f);
    CHECK_EQ(f.test, 1);
    CHECK_EQ(f.mode, FACE_BOOT);
    uint32_t t = to_vu(&f, 0);
    face_inputs_t in = up();
    CHECK_EQ(face_update(&f, &in, t + 30000), FACE_STANDBY);
    CHECK_EQ(f.test, 1);
    face_toggle_test(&f);
    CHECK_EQ(f.test, 0);
    CHECK_EQ(f.mode, FACE_STANDBY);
}

static void gesture_uses_filtered_values(void) {
    uint16_t a[NXS_POT_COUNT], b[NXS_POT_COUNT];
    for (int i = 0; i < NXS_POT_COUNT; ++i) a[i] = b[i] = (uint16_t)(i * 50);
    CHECK_EQ(face_gesture(a, b, 0x5, 0x5), 0);
    b[64] += 1;
    CHECK_EQ(face_gesture(a, b, 0x5, 0x5), 1);
    b[64] = a[64];
    b[0] += 1;
    CHECK_EQ(face_gesture(a, b, 0x5, 0x5), 1);
    b[0] = a[0];
    CHECK_EQ(face_gesture(a, b, 0x5, 0x4), 1);
}

int main(void) {
    boot_until_link();
    exit_then_vu_at_800ms();
    standby_after_30s_default();
    standby_after_custom_delay();
    never_standby_when_off();
    gesture_wakes();
    sound_wakes();
    link_loss_from_every_mode();
    mismatch_when_other_version();
    standby_across_ms_wrap();
    disable_while_standby();
    test_toggle_keeps_mode();
    gesture_uses_filtered_values();
    TT_END();
}
