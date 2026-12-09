// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#include "tribuf.h"

void tribuf_init(tribuf_t* t) {
    t->writer = 0;
    t->latest = 1;
    t->reader = 2;
    t->fresh = 0;
}

void tribuf_writer_publish(tribuf_t* t) {
    const int w = t->writer;
    t->writer = t->latest;
    t->latest = w;
    t->fresh = 1;
}

int tribuf_reader_acquire(tribuf_t* t) {
    if (!t->fresh) return 0;
    const int r = t->reader;
    t->reader = t->latest;
    t->latest = r;
    t->fresh = 0;
    return 1;
}
