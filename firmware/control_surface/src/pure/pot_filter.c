// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#include "pot_filter.h"

static int absdiff(int a, int b) { return a > b ? a - b : b - a; }

void pot_filter_init(pot_filter_t* f, uint16_t raw) {
    f->pos = raw;
    f->last_raw = raw;
    f->last_dir = 0;
    f->moving = 0;
    f->quiet = 0;
    f->flap = 0;
    f->frozen = 0;
}

uint16_t pot_filter_output(const pot_filter_t* f) {
    const int lo = POT_END_MARGIN, hi = 4095 - POT_END_MARGIN;
    if (f->pos <= lo) return 0;
    if (f->pos >= hi) return 4095;
    return (uint16_t)(((uint32_t)(f->pos - lo) * 4095u) / (uint32_t)(hi - lo));
}

int pot_filter_flapping(const pot_filter_t* f) { return f->frozen; }

// Un pot en l'air saute d'un bout a l'autre a chaque scan ; une main, non.
static void track_flap(pot_filter_t* f, int raw) {
    const int delta = raw - (int)f->last_raw;
    int reversal = 0;
    if (delta > POT_WAKE || delta < -POT_WAKE) {
        const int dir = delta > 0 ? 1 : -1;
        reversal = f->last_dir != 0 && dir != f->last_dir;
        f->last_dir = (int8_t)dir;
    }
    if (reversal) {
        const int v = f->flap + POT_FLAP_ADD;
        f->flap = (uint8_t)(v > 2 * POT_FLAP_LIMIT ? 2 * POT_FLAP_LIMIT : v);
    } else if (f->flap > 0) {
        --f->flap;
    }
    if (f->flap >= POT_FLAP_LIMIT) f->frozen = 1;
    else if (f->flap == 0) f->frozen = 0;
    f->last_raw = (uint16_t)raw;
}

uint16_t pot_filter_update(pot_filter_t* f, uint16_t raw16) {
    const int raw = raw16 > 4095 ? 4095 : raw16;
    track_flap(f, raw);
    if (f->frozen) {
        f->moving = 0;
        f->quiet = 0;
        return pot_filter_output(f);
    }
    const int d = absdiff(raw, f->pos);
    if (!f->moving) {
        if (d > POT_WAKE) {
            f->pos = (uint16_t)raw;
            f->moving = 1;
            f->quiet = 0;
        }
    } else if (d > POT_TRACK) {
        f->pos = (uint16_t)raw;
        f->quiet = 0;
    } else if (++f->quiet >= POT_QUIET_SCANS) {
        f->moving = 0;
    }
    return pot_filter_output(f);
}
