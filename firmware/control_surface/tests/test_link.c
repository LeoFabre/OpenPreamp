// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#include "tinytest.h"
#include <string.h>
#include "../src/pure/link.h"

static void frame(uint8_t* out, uint8_t master) {
    nxs_meters m;
    memset(&m, 0, sizeof m);
    m.masterLevelL = master;
    nxs_meters_pack(&m, out);
}

int main(void) {
    link_t l;
    uint8_t buf[NXS_METER_FRAME_LEN];
    link_init(&l);
    CHECK(!link_up(&l, 0));

    frame(buf, 100);
    CHECK(link_feed(&l, buf, NXS_METER_FRAME_LEN, 1000));
    CHECK(link_up(&l, 1000));
    CHECK_EQ(l.meters.masterLevelL, 100);
    CHECK(link_up(&l, 1000 + NXS_LINK_TIMEOUT_MS - 1));
    CHECK(!link_up(&l, 1000 + NXS_LINK_TIMEOUT_MS));

    // Trame corrompue : rejetee, l'etat et le timer restent.
    frame(buf, 200); buf[12] ^= 1;
    CHECK(!link_feed(&l, buf, NXS_METER_FRAME_LEN, 1100));
    CHECK_EQ(l.meters.masterLevelL, 100);
    CHECK(!link_up(&l, 1000 + NXS_LINK_TIMEOUT_MS));
    // Mauvaise longueur : rejetee, trop courte comme trop longue.
    frame(buf, 200);
    CHECK(!link_feed(&l, buf, NXS_METER_FRAME_LEN - 1, 1100));
    CHECK(!link_feed(&l, buf, NXS_METER_FRAME_LEN + 1, 1100));
    CHECK_EQ(l.rejected, 3);
    // Version future : rejetee.
    frame(buf, 200); buf[1] = NXS_PROTO_VERSION + 1; buf[NXS_METER_FRAME_LEN - 1] = nxs_crc8(buf, NXS_METER_FRAME_LEN - 1);
    CHECK(!link_feed(&l, buf, NXS_METER_FRAME_LEN, 1100));
    // Le debordement de l'horloge ms (49 jours) ne casse pas le timeout.
    frame(buf, 50);
    CHECK(link_feed(&l, buf, NXS_METER_FRAME_LEN, 0xFFFFFFF0u));
    CHECK(link_up(&l, 0xFFFFFFF0u + 100u));
    CHECK(!link_up(&l, 0xFFFFFFF0u + NXS_LINK_TIMEOUT_MS));

    // Autre version : bien formee (CRC refait) -> "autre version", pas "lien".
    link_init(&l);
    frame(buf, 10); buf[1] = 1; buf[NXS_METER_FRAME_LEN - 1] = nxs_crc8(buf, NXS_METER_FRAME_LEN - 1);
    CHECK(!link_feed(&l, buf, NXS_METER_FRAME_LEN, 5000));
    CHECK(!link_up(&l, 5000));
    CHECK(link_other_version(&l, 5000));
    CHECK_EQ(l.other_version, 1);
    CHECK_EQ(l.rejected, 1);
    CHECK(link_other_version(&l, 5000 + NXS_LINK_TIMEOUT_MS - 1));
    CHECK(!link_other_version(&l, 5000 + NXS_LINK_TIMEOUT_MS));
    // Une trame de notre version ensuite : lien etabli, plus "autre version".
    frame(buf, 20);
    CHECK(link_feed(&l, buf, NXS_METER_FRAME_LEN, 5100));
    CHECK(link_up(&l, 5100));
    CHECK(!link_other_version(&l, 5100));
    // Autre version au CRC casse : ni lien ni autre version.
    link_init(&l);
    frame(buf, 10); buf[1] = 1; buf[NXS_METER_FRAME_LEN - 1] = nxs_crc8(buf, NXS_METER_FRAME_LEN - 1); buf[NXS_METER_FRAME_LEN - 1] ^= 1;
    CHECK(!link_feed(&l, buf, NXS_METER_FRAME_LEN, 7000));
    CHECK(!link_other_version(&l, 7000));

    // Status : pack valide pour le maitre, 137 octets, relu tel quel.
    nxs_status s; memset(&s, 0, sizeof s);
    s.seq = 7; s.flags = NXS_FLAG_5V_OK; s.toggles = 5; s.pots[64] = 4095; s.pots[0] = 1;
    uint8_t st[NXS_STATUS_FRAME_LEN]; nxs_status_pack(&s, st);
    nxs_status r; CHECK(nxs_status_unpack(st, &r));
    CHECK_EQ(r.pots[64], 4095); CHECK_EQ(r.toggles, 5);
    TT_END();
}
