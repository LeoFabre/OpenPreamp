// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#include "tinytest.h"
#include <string.h>
#include "../../../native-preamp/surface/SurfaceProtocol.h"

int main(void) {
    CHECK_EQ(nxs_idle_encode(0, 30), 255);
    CHECK_EQ(nxs_idle_encode(1, 30), 3);
    CHECK_EQ(nxs_idle_encode(1, 0), 1);
    CHECK_EQ(nxs_idle_encode(1, 5000), 254);
    CHECK_EQ(nxs_idle_encode(1, 34), 3);
    CHECK_EQ(nxs_idle_encode(1, 35), 4);
    CHECK_EQ(nxs_idle_delay_ms(0), 30000u);
    CHECK_EQ(nxs_idle_delay_ms(255), 0u);
    CHECK_EQ(nxs_idle_delay_ms(3), 30000u);
    CHECK_EQ(nxs_idle_delay_ms(254), 2540000u);

    nxs_meters m, r;
    uint8_t buf[NXS_METER_FRAME_LEN];
    memset(&m, 0, sizeof m);
    memset(&r, 0, sizeof r);
    m.idle = 7;
    nxs_meters_pack(&m, buf);
    CHECK_EQ(buf[1], NXS_PROTO_VERSION);
    CHECK_EQ(buf[39], 7);          // v4 : la veille en [39]
    CHECK(nxs_meters_unpack(buf, &r));
    CHECK_EQ(r.idle, 7);

    uint8_t v = 99;
    CHECK_EQ(nxs_frame_other_version(buf, NXS_METER_FRAME_LEN, NXS_METER_MAGIC, NXS_METER_FRAME_LEN, &v), 0);
    buf[1] = 1; buf[NXS_METER_FRAME_LEN - 1] = nxs_crc8(buf, NXS_METER_FRAME_LEN - 1);
    CHECK_EQ(nxs_frame_other_version(buf, NXS_METER_FRAME_LEN, NXS_METER_MAGIC, NXS_METER_FRAME_LEN, &v), 1);
    CHECK_EQ(v, 1);
    buf[NXS_METER_FRAME_LEN - 1] ^= 1; // CRC now wrong: noise
    CHECK_EQ(nxs_frame_other_version(buf, NXS_METER_FRAME_LEN, NXS_METER_MAGIC, NXS_METER_FRAME_LEN, &v), 0);
    buf[NXS_METER_FRAME_LEN - 1] ^= 1;
    CHECK_EQ(nxs_frame_other_version(buf, NXS_METER_FRAME_LEN, NXS_STATUS_MAGIC, NXS_METER_FRAME_LEN, &v), 0);
    CHECK_EQ(nxs_frame_other_version(buf, NXS_METER_FRAME_LEN - 1, NXS_METER_MAGIC, NXS_METER_FRAME_LEN, &v), 0);
    TT_END();
}
