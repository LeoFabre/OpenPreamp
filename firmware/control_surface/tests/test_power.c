// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#include "tinytest.h"
#include "../src/pure/power.h"

int main(void) {
    power_t p;
    power_init(&p);
    CHECK(!power_ok(&p));                               // lignes basses au demarrage
    CHECK_EQ(power_update(&p, 0), POWER_NONE);
    CHECK_EQ(power_update(&p, 483), POWER_NONE);
    CHECK(!power_ok(&p));
    CHECK_EQ(power_update(&p, 484), POWER_SEND_BLACK);  // seuil franchi : trame noire immediate
    CHECK(power_ok(&p));
    CHECK_EQ(power_update(&p, 2000), POWER_NONE);       // une seule trame noire
    CHECK_EQ(power_update(&p, 483), POWER_LINES_LOW);   // perte : lignes basses tout de suite
    CHECK(!power_ok(&p));
    CHECK_EQ(power_update(&p, 100), POWER_NONE);
    CHECK_EQ(power_update(&p, 600), POWER_SEND_BLACK);  // retour : de nouveau une trame noire
    // Contrat : 4,3 V sur le pont 100 k / 10 k, 3,3 V de reference.
    CHECK_EQ(POWER_SENSE_THRESHOLD, 484);
    TT_END();
}
