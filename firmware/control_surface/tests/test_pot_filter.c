// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#include "tinytest.h"
#include <stdlib.h>
#include "../src/pure/pot_filter.h"

// Bruit uniforme [-a, +a].
static int noise(int a) { return (rand() % (2 * a + 1)) - a; }
static int clamp12(int v) { return v < 0 ? 0 : v > 4095 ? 4095 : v; }

static void stable_pot_never_changes(void) {
    // Le coeur du contrat : un pot immobile rend EXACTEMENT la meme valeur, trame apres trame.
    for (int centre = 100; centre < 4000; centre += 400) {
        pot_filter_t f;
        pot_filter_init(&f, (uint16_t)centre);
        const uint16_t first = pot_filter_output(&f);
        int changes = 0;
        for (int i = 0; i < 100000; ++i)
            if (pot_filter_update(&f, (uint16_t)(centre + noise(14))) != first) ++changes;
        CHECK_EQ(changes, 0);
    }
}

static void neighbour_crosstalk_does_not_move(void) {
    // Le voisin balaye de rail a rail : 12 counts de diaphonie calcules (settle 300 us).
    pot_filter_t f;
    pot_filter_init(&f, 2048);
    const uint16_t first = pot_filter_output(&f);
    for (int i = 0; i < 1000; ++i) {
        const int xtalk = (i * 24 / 1000) - 12;
        CHECK_EQ(pot_filter_update(&f, (uint16_t)(2048 + xtalk + noise(2))), first);
    }
}

static void stopped_after_move_is_stable(void) {
    // Apres un geste, le pot s'immobilise : plus aucune trame ne doit bouger, y compris juste
    // apres le retour a l'etat STILL, avec du bruit dans les deux sens.
    pot_filter_t f;
    pot_filter_init(&f, 500);
    for (int v = 500; v < 3000; v += 20) pot_filter_update(&f, (uint16_t)v);
    for (int i = 0; i < POT_QUIET_SCANS + 2; ++i) pot_filter_update(&f, 3000);
    const uint16_t stopped = pot_filter_output(&f);
    int changes = 0;
    for (int i = 0; i < 100000; ++i)
        if (pot_filter_update(&f, (uint16_t)(3000 + noise(10))) != stopped) ++changes;
    CHECK_EQ(changes, 0);
}

static void small_gesture_is_seen_immediately(void) {
    pot_filter_t f;
    pot_filter_init(&f, 2000);
    const uint16_t before = pot_filter_output(&f);
    CHECK_EQ(pot_filter_update(&f, 2000 + POT_WAKE), before);   // dans la bande : rien
    CHECK(pot_filter_update(&f, 2000 + POT_WAKE + 1) > before); // au dela : suivi au meme scan
}

static void tracks_fine_while_moving(void) {
    // En mouvement, la resolution n'est plus la bande de reveil : pas de POT_TRACK + 1 counts.
    pot_filter_t f;
    pot_filter_init(&f, 1000);
    pot_filter_update(&f, 1100);
    const uint16_t a = pot_filter_output(&f);
    pot_filter_update(&f, 1100 + POT_TRACK + 1);
    const uint16_t b = pot_filter_output(&f);
    CHECK(b > a);
    CHECK(b - a <= POT_TRACK + 2);
}

static void rails_are_reachable_exactly(void) {
    // Un Gain doit pouvoir atteindre 0 et un Master 4095, meme si l'ADC n'atteint pas les rails.
    pot_filter_t f;
    pot_filter_init(&f, 2048);
    for (int v = 2048; v >= POT_END_MARGIN - 8; v -= 7) pot_filter_update(&f, (uint16_t)v);
    CHECK_EQ(pot_filter_output(&f), 0);
    for (int v = 0; v <= 4095 - POT_END_MARGIN + 8; v += 7) pot_filter_update(&f, (uint16_t)v);
    CHECK_EQ(pot_filter_output(&f), 4095);
    // Tres lentement : 1 count tous les 2 scans, le filtre retombe en STILL entre deux pas.
    pot_filter_init(&f, 3900);
    for (int v = 3900; v <= 4095; ++v) { pot_filter_update(&f, (uint16_t)v); pot_filter_update(&f, (uint16_t)v); }
    for (int i = 0; i < 20; ++i) pot_filter_update(&f, 4095);
    CHECK_EQ(pot_filter_output(&f), 4095);
}

static void output_is_monotonic_on_sweep(void) {
    pot_filter_t f;
    pot_filter_init(&f, 0);
    uint16_t prev = pot_filter_output(&f);
    for (int v = 0; v <= 4095; v += 3) {
        const uint16_t o = pot_filter_update(&f, (uint16_t)v);
        CHECK(o >= prev);
        prev = o;
    }
    CHECK_EQ(prev, 4095);
}

static void output_in_range_on_garbage(void) {
    pot_filter_t f;
    pot_filter_init(&f, 2000);
    for (int i = 0; i < 20000; ++i) CHECK(pot_filter_update(&f, (uint16_t)(rand() & 0xFFF)) <= 4095);
}

static void floating_pot_is_contained(void) {
    // Pot en l'air, bruit plein ~ echelle a chaque scan : le filtre ne peut pas le distinguer d'un
    // geste au premier scan, mais il le gele vite. Borne : moins de 2 % des scans changent.
    pot_filter_t f;
    pot_filter_init(&f, 2000);
    uint16_t prev = pot_filter_output(&f);
    int changes = 0;
    for (int i = 0; i < 50000; ++i) {
        const uint16_t o = pot_filter_update(&f, (uint16_t)(rand() & 0xFFF));
        if (o != prev) ++changes;
        prev = o;
    }
    CHECK(changes * 50 < 50000);
    CHECK(pot_filter_flapping(&f));
}

static void floating_pot_releases_when_it_settles(void) {
    pot_filter_t f;
    pot_filter_init(&f, 2000);
    for (int i = 0; i < 2000; ++i) pot_filter_update(&f, (uint16_t)(rand() & 0xFFF));
    CHECK(pot_filter_flapping(&f));
    for (int i = 0; i < 200; ++i) pot_filter_update(&f, 1000);
    CHECK(!pot_filter_flapping(&f));
    pot_filter_update(&f, 1100);
    CHECK(pot_filter_update(&f, 1200) != 0);
}

static void fast_human_wiggle_is_never_frozen(void) {
    // Triangle 8 Hz a 50 scans/s (une inversion tous les 3 scans), plein geste : ne doit pas geler.
    pot_filter_t f;
    pot_filter_init(&f, 2000);
    int v = 2000, dir = 1, changes = 0;
    uint16_t prev = pot_filter_output(&f);
    for (int i = 0; i < 30000; ++i) {
        if (i % 3 == 0) dir = -dir;
        v = clamp12(v + dir * 300);
        const uint16_t o = pot_filter_update(&f, (uint16_t)v);
        if (o != prev) ++changes;
        prev = o;
        CHECK(!pot_filter_flapping(&f));
    }
    CHECK(changes > 25000);
}

int main(void) {
    srand(1234);
    stable_pot_never_changes();
    neighbour_crosstalk_does_not_move();
    stopped_after_move_is_stable();
    small_gesture_is_seen_immediately();
    tracks_fine_while_moving();
    rails_are_reachable_exactly();
    output_is_monotonic_on_sweep();
    output_in_range_on_garbage();
    floating_pot_is_contained();
    floating_pot_releases_when_it_settles();
    fast_human_wiggle_is_never_frozen();
    TT_END();
}
