// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#include "tinytest.h"
#include "../src/pure/tribuf.h"

// Invariant : jamais deux roles sur le meme buffer.
static void invariant(const tribuf_t* t) {
    CHECK(t->writer != t->reader);
    CHECK(t->writer != t->latest);
    CHECK(t->reader != t->latest);
}

int main(void) {
    tribuf_t t;
    tribuf_init(&t);
    invariant(&t);
    CHECK_EQ(tribuf_reader_acquire(&t), 0); // rien de publie

    // Le lecteur tient un buffer pendant que l'ecrivain publie plusieurs fois : pas de dechirure.
    int content[3] = {0, 0, 0};
    content[t.writer] = 1; tribuf_writer_publish(&t); invariant(&t);
    CHECK_EQ(tribuf_reader_acquire(&t), 1);
    const int held = t.reader;
    CHECK_EQ(content[held], 1);
    for (int v = 2; v < 20; ++v) {
        CHECK(t.writer != held);
        content[t.writer] = v;
        tribuf_writer_publish(&t);
        invariant(&t);
        CHECK_EQ(t.reader, held);
        CHECK_EQ(content[held], 1);
    }
    // Le lecteur recupere la DERNIERE publication.
    CHECK_EQ(tribuf_reader_acquire(&t), 1);
    CHECK_EQ(content[t.reader], 19);
    invariant(&t);
    // Sans nouvelle publication, il garde son buffer et sait qu'il n'y a rien de neuf.
    const int again = t.reader;
    CHECK_EQ(tribuf_reader_acquire(&t), 0);
    CHECK_EQ(t.reader, again);
    TT_END();
}
