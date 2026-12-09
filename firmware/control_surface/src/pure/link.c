// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#include "link.h"

void link_init(link_t* l) {
    for (size_t i = 0; i < sizeof l->meters; ++i) ((uint8_t*)&l->meters)[i] = 0;
    l->last_ms = 0;
    l->seen = 0;
    l->accepted = 0;
    l->rejected = 0;
    l->other_ms = 0;
    l->other_seen = 0;
    l->other_version = 0;
}

int link_feed(link_t* l, const uint8_t* frame, size_t len, uint32_t now_ms) {
    if (len != NXS_METER_FRAME_LEN || !nxs_meters_unpack(frame, &l->meters)) {
        uint8_t v;
        if (nxs_frame_other_version(frame, len, NXS_METER_MAGIC, NXS_METER_FRAME_LEN, &v)) {
            l->other_ms = now_ms;
            l->other_seen = 1;
            l->other_version = v;
        }
        ++l->rejected;
        return 0;
    }
    l->last_ms = now_ms;
    l->seen = 1;
    ++l->accepted;
    return 1;
}

int link_up(const link_t* l, uint32_t now_ms) {
    return l->seen && (uint32_t)(now_ms - l->last_ms) < NXS_LINK_TIMEOUT_MS;
}

int link_other_version(const link_t* l, uint32_t now_ms) {
    return l->other_seen && (uint32_t)(now_ms - l->other_ms) < NXS_LINK_TIMEOUT_MS && !link_up(l, now_ms);
}
