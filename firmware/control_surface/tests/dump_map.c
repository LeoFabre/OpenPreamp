// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// Ecrit le mapping reel du rendu, pour que check_contract.py le compare aux channel_map.csv,
// puis la table de geometrie (lignes geo,...), qu'il compare au generateur de facade.
#include <stdio.h>
#include "../src/pure/render.h"
#include "../src/pure/led_geo.h"
int main(void) {
    for (int s = 0; s < VU_SEGMENTS; ++s) printf("%d,level,%d\n", vu_index(0, BAR_LEVEL, s), s);
    for (int s = 0; s < VU_SEGMENTS; ++s) printf("%d,gr,%d\n", vu_index(0, BAR_GR, s), s);
    for (int l = 0; l < LED_LINES; ++l)
        for (int i = 0; i < LED_MAX_PER_LINE; ++i) {
            const led_geo_t* g = &led_geo[l][i];
            printf("geo,%d,%d,%d,%d,%d,%d\n", l, i, g->kind, g->col, g->seg, g->dist_q4);
        }
    return 0;
}
