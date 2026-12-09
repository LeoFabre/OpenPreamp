// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#include "face.h"

void face_init(face_t* f, uint32_t now_ms) {
    f->mode = FACE_BOOT;
    f->since_ms = now_ms;
    f->activity_ms = now_ms;
    f->test = 0;
}

static void enter(face_t* f, face_mode_t m, uint32_t now_ms) {
    f->mode = m;
    f->since_ms = now_ms;
}

face_mode_t face_update(face_t* f, const face_inputs_t* in, uint32_t now_ms) {
    if (!in->link_up) {
        face_mode_t target = in->other_version ? FACE_MISMATCH : FACE_BOOT;
        if (f->mode != target) enter(f, target, now_ms);
        return f->mode;
    }
    switch (f->mode) {
    case FACE_BOOT:
    case FACE_MISMATCH:
        enter(f, FACE_EXIT, now_ms);
        break;
    case FACE_EXIT:
        // differences en uint32_t non signe : sans risque au retournement de l'horloge
        if ((uint32_t)(now_ms - f->since_ms) >= (uint32_t)FACE_EXIT_MS) {
            enter(f, FACE_VU, now_ms);
            f->activity_ms = now_ms;
        }
        break;
    case FACE_VU:
    case FACE_STANDBY: {
        if (in->gesture || in->master_level > FACE_SOUND_LEVEL_BYTE || in->booth_level > FACE_SOUND_LEVEL_BYTE) {
            f->activity_ms = now_ms;
            if (f->mode == FACE_STANDBY) enter(f, FACE_VU, now_ms);
        }
        uint32_t d = nxs_idle_delay_ms(in->idle);
        uint32_t idle_for = (uint32_t)(now_ms - f->activity_ms);
        if (f->mode == FACE_VU && d != 0 && idle_for >= d) enter(f, FACE_STANDBY, now_ms);
        else if (f->mode == FACE_STANDBY && (d == 0 || idle_for < d)) enter(f, FACE_VU, now_ms);
        break;
    }
    }
    return f->mode;
}

void face_toggle_test(face_t* f) { f->test = !f->test; }

int face_gesture(const uint16_t* prev, const uint16_t* now, uint8_t prev_toggles, uint8_t now_toggles) {
    if (prev_toggles != now_toggles) return 1;
    for (int i = 0; i < NXS_POT_COUNT; ++i)
        if (prev[i] != now[i]) return 1;
    return 0;
}
