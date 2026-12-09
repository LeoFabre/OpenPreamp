// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#pragma once
// SurfaceProtocol.h: the I2C contract between the Bela engine (master) and the Pico on the
// control board (slave, J2 -> Qwiic). Compiled by BOTH sides, so it stays C99/C++14, freestanding,
// with no engine or SDK include. Frames are explicit byte layouts, never memcpy'd structs.
//
// One exchange = one master READ of a StatusFrame + one master WRITE of a MeterFrame.
// Both frames are fixed length, so they stay valid at 400 kHz (the AD-11 fallback) and at 1 MHz.
// Full frames instead of "only what changed": a lost frame heals itself on the next exchange.
//
// A receiver drops a frame whose magic, version or CRC is wrong, and keeps its previous state.
//
// Bump NXS_PROTO_VERSION on ANY layout change: the engine and the firmware ship separately.

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    NXS_I2C_ADDR      = 0x42,
    NXS_PROTO_VERSION = 5, // v5 (2026-12-01): v4 + flags bit 1, the output VU mode (same 41 bytes, see the MeterFrame).
                           // v4 (2026-11-15): v3 + standby byte [39] (v3: master L/R, palette, clip mode;
                           // v2: brightness, flags). The animations branch's own "v2" (idle in [3]) never shipped.
    NXS_POT_COUNT     = 65, // 0..63 = pot_scan_map.csv index, 64 = POT_BOOTH (direct ADC)
    NXS_TOGGLE_COUNT  = 4,  // SW1 of Moses bands 1..4
    NXS_MOSES_BANDS   = 4,
    NXS_STATUS_LEDS   = 6,  // Input A, B, C, D, FX A, FX B
    NXS_POT_MAX       = 4095
};

// ---- StatusFrame (Pico -> Bela, master read) -----------------------------------------------
//  [0] magic 0x53  [1] version  [2] seq (wraps)  [3] flags  [4] toggles (bit n = band n+1 closed)
//  [5] reserved 0  [6..135] 65 x u16 LE pot position 0..4095, ALREADY filtered with hysteresis
//  [136] CRC-8 over bytes 0..135
//
// The Pico owns the anti-noise filtering: a stable pot MUST keep the exact same value frame after
// frame, because the engine treats any change as an operator gesture and writes the parameter.
enum {
    NXS_STATUS_MAGIC     = 0x53,
    NXS_STATUS_FRAME_LEN = 137,
    NXS_FLAG_CAN_IN_CABLE  = 1u << 0, // TERM_IN high
    NXS_FLAG_CAN_OUT_CABLE = 1u << 1, // TERM_OUT high
    NXS_FLAG_5V_OK         = 1u << 2,
    NXS_FLAG_LED_LIMITING  = 1u << 3  // the 4.5 A limiter is scaling the current frame down
};

// ---- MeterFrame (Bela -> Pico, master write) -----------------------------------------------
//  [0] magic 0x4D  [1] version  [2] seq (wraps)
//  [3] LED brightness 1..255 (ParamId::LED_BRIGHTNESS through param_conv::ledBrightnessByte; 0 = unset,
//      the Pico then uses its own default)
//  [4..11]  Moses band 1..4 : level, gr
//  [12] Master out level L (vu_master top row)   [13] Master out gr (bottom row of BOTH boards)
//  [14] Master out level R (vu_booth top row)    [15] Booth out level, max L/R (D37 of the Booth board)
//  [16..21] status LEDs     : level of Input A, B, C, D, FX A, FX B
//  [22] flags: bit 0 = rainbow (ParamId::LED_RAINBOW), bit 1 = output VU "master | booth" (ParamId::LED_VU_MODE),
//       other bits 0. With bit 1 set, [12] [14] [15] change meaning (v5, 2026-12-01):
//         [12] Master out level, max L/R (vu_master top row)   [13] Master out gr (bottom row of vu_master)
//         [14] Booth out level, max L/R (vu_booth top row)     [15] Booth out gr (bottom row of vu_booth)
//       and D37 of the Booth board stays dark (the Booth level has its own bar).
//  [23] clip mode: NXS_CLIP_OFF / _LAST (top segment) / _FULL (whole bar), ParamId::LED_CLIP_MODE
//  [24..38] palette, 5 x R,G,B in NXS_PAL_* order (ParamId::LED_COLOR_*), scaled by [3] on the Pico
//  [39] standby (idle): 0 = default 30 s, 255 = off, n = n x 10 s (SURFACE_IDLE_*, see NXS_IDLE_*)
//  [40] CRC-8 over bytes 0..39
enum {
    NXS_METER_MAGIC        = 0x4D,
    NXS_METER_FRAME_LEN    = 41,
    NXS_METER_FLAG_RAINBOW = 1u << 0,
    NXS_METER_FLAG_VU_BOOTH = 1u << 1  // output VUs: left = master, right = booth (else master L / R)
};
enum { NXS_PAL_GREEN, NXS_PAL_AMBER, NXS_PAL_RED, NXS_PAL_GR, NXS_PAL_CLIP, NXS_PAL_COUNT };
enum { NXS_CLIP_OFF = 0, NXS_CLIP_LAST = 1, NXS_CLIP_FULL = 2 };

// A silent or dead meter link must read dark on the Pico: if no valid MeterFrame arrives for this
// long it stops showing stale levels. The engine rebaselines its pots after the same silence.
enum { NXS_LINK_TIMEOUT_MS = 500 };

// Faceplate standby delay carried in MeterFrame byte [39].
enum { NXS_IDLE_DEFAULT = 0, NXS_IDLE_OFF = 255, NXS_IDLE_STEP_S = 10, NXS_IDLE_DEFAULT_S = 30 };

// CRC-8, polynomial 0x07, init 0x00. Bitwise on purpose: no table to keep in flash or in sync.
static inline uint8_t nxs_crc8(const uint8_t* data, size_t len) {
    uint8_t crc = 0;
    for (size_t i = 0; i < len; ++i) {
        crc = (uint8_t)(crc ^ data[i]);
        for (int b = 0; b < 8; ++b)
            crc = (uint8_t)((crc & 0x80u) ? (uint8_t)((crc << 1) ^ 0x07u) : (uint8_t)(crc << 1));
    }
    return crc;
}

// Level byte: 0.5 dB steps, 0 = -96 dBFS or below, 255 = +31.5 dBFS. Takes dBFS.
static inline uint8_t nxs_level_encode(float dbfs) {
    if (!(dbfs > -96.0f)) return 0; // also catches NaN
    const float v = (dbfs + 96.0f) * 2.0f + 0.5f;
    return v >= 255.0f ? (uint8_t)255 : (uint8_t)v;
}
static inline float nxs_level_decode(uint8_t b) { return (float)b * 0.5f - 96.0f; }

// Gain-reduction byte: 0.5 dB steps of reduction, always positive (0 = no reduction).
// Takes the reduction as a magnitude in dB, whichever sign the meter slot publishes it with.
static inline uint8_t nxs_gr_encode(float reductionDb) {
    if (!(reductionDb > 0.0f)) return 0; // also catches NaN
    const float v = reductionDb * 2.0f + 0.5f;
    return v >= 255.0f ? (uint8_t)255 : (uint8_t)v;
}
static inline float nxs_gr_decode(uint8_t b) { return (float)b * 0.5f; }

typedef struct {
    uint8_t  seq;
    uint8_t  flags;
    uint8_t  toggles;
    uint16_t pots[NXS_POT_COUNT];
} nxs_status;

typedef struct {
    uint8_t seq;
    uint8_t brightness; // [3]
    uint8_t flags;      // [22], NXS_METER_FLAG_*
    uint8_t mosesLevel[NXS_MOSES_BANDS];
    uint8_t mosesGr[NXS_MOSES_BANDS];
    uint8_t masterLevelL, masterGr, masterLevelR; // [12] [13] [14]  (VU_BOOTH: master max, master gr, booth)
    uint8_t boothLevel;                           // [15]            (VU_BOOTH: booth gr)
    uint8_t statusLevel[NXS_STATUS_LEDS];
    uint8_t clipMode;                             // [23], NXS_CLIP_*
    uint8_t palette[NXS_PAL_COUNT][3];            // [24..38], R G B
    uint8_t idle;                                 // [39], see NXS_IDLE_*
} nxs_meters;

static inline void nxs_status_pack(const nxs_status* s, uint8_t out[NXS_STATUS_FRAME_LEN]) {
    out[0] = NXS_STATUS_MAGIC;
    out[1] = NXS_PROTO_VERSION;
    out[2] = s->seq;
    out[3] = s->flags;
    out[4] = s->toggles;
    out[5] = 0;
    for (int i = 0; i < NXS_POT_COUNT; ++i) {
        const uint16_t v = s->pots[i] > NXS_POT_MAX ? (uint16_t)NXS_POT_MAX : s->pots[i];
        out[6 + 2 * i] = (uint8_t)(v & 0xFFu);
        out[7 + 2 * i] = (uint8_t)(v >> 8);
    }
    out[NXS_STATUS_FRAME_LEN - 1] = nxs_crc8(out, NXS_STATUS_FRAME_LEN - 1);
}

// Returns 1 if the frame is valid (and fills *s), 0 otherwise (*s untouched).
static inline int nxs_status_unpack(const uint8_t in[NXS_STATUS_FRAME_LEN], nxs_status* s) {
    if (in[0] != NXS_STATUS_MAGIC || in[1] != NXS_PROTO_VERSION) return 0;
    if (nxs_crc8(in, NXS_STATUS_FRAME_LEN - 1) != in[NXS_STATUS_FRAME_LEN - 1]) return 0;
    s->seq = in[2];
    s->flags = in[3];
    s->toggles = in[4];
    for (int i = 0; i < NXS_POT_COUNT; ++i) {
        const uint16_t v = (uint16_t)(in[6 + 2 * i] | ((uint16_t)in[7 + 2 * i] << 8));
        s->pots[i] = v > NXS_POT_MAX ? (uint16_t)NXS_POT_MAX : v;
    }
    return 1;
}

static inline void nxs_meters_pack(const nxs_meters* m, uint8_t out[NXS_METER_FRAME_LEN]) {
    out[0] = NXS_METER_MAGIC;
    out[1] = NXS_PROTO_VERSION;
    out[2] = m->seq;
    out[3] = m->brightness;
    for (int i = 0; i < NXS_MOSES_BANDS; ++i) {
        out[4 + 2 * i] = m->mosesLevel[i];
        out[5 + 2 * i] = m->mosesGr[i];
    }
    out[12] = m->masterLevelL;
    out[13] = m->masterGr;
    out[14] = m->masterLevelR;
    out[15] = m->boothLevel;
    for (int i = 0; i < NXS_STATUS_LEDS; ++i) out[16 + i] = m->statusLevel[i];
    out[22] = m->flags;
    out[23] = m->clipMode;
    for (int c = 0; c < NXS_PAL_COUNT; ++c)
        for (int k = 0; k < 3; ++k) out[24 + 3 * c + k] = m->palette[c][k];
    out[39] = m->idle;
    out[NXS_METER_FRAME_LEN - 1] = nxs_crc8(out, NXS_METER_FRAME_LEN - 1);
}

// Returns 1 if the frame is valid (and fills *m), 0 otherwise (*m untouched).
static inline int nxs_meters_unpack(const uint8_t in[NXS_METER_FRAME_LEN], nxs_meters* m) {
    if (in[0] != NXS_METER_MAGIC || in[1] != NXS_PROTO_VERSION) return 0;
    if (nxs_crc8(in, NXS_METER_FRAME_LEN - 1) != in[NXS_METER_FRAME_LEN - 1]) return 0;
    m->seq = in[2];
    m->brightness = in[3];
    for (int i = 0; i < NXS_MOSES_BANDS; ++i) {
        m->mosesLevel[i] = in[4 + 2 * i];
        m->mosesGr[i] = in[5 + 2 * i];
    }
    m->masterLevelL = in[12];
    m->masterGr = in[13];
    m->masterLevelR = in[14];
    m->boothLevel = in[15];
    for (int i = 0; i < NXS_STATUS_LEDS; ++i) m->statusLevel[i] = in[16 + i];
    m->flags = in[22];
    m->clipMode = in[23];
    for (int c = 0; c < NXS_PAL_COUNT; ++c)
        for (int k = 0; k < 3; ++k) m->palette[c][k] = in[24 + 3 * c + k];
    m->idle = in[39];
    return 1;
}

// Idle byte: disabled -> 255; otherwise the delay rounded to the nearest 10 s step (half up),
// clamped to 1..254 so that it never collides with 0 (= default) or 255 (= off).
static inline uint8_t nxs_idle_encode(int enabled, uint32_t delay_s) {
    if (!enabled) return (uint8_t)NXS_IDLE_OFF;
    const uint32_t secs = (delay_s > 5000u ? 5000u : delay_s);
    uint32_t n = (secs + NXS_IDLE_STEP_S / 2) / NXS_IDLE_STEP_S;
    if (n < 1u) n = 1u;
    if (n > 254u) n = 254u;
    return (uint8_t)n;
}

// Delay in ms for an idle byte; 0 is the default (30 s), 255 means never (returns 0).
static inline uint32_t nxs_idle_delay_ms(uint8_t b) {
    if (b == NXS_IDLE_OFF) return 0u;
    if (b == NXS_IDLE_DEFAULT) return (uint32_t)NXS_IDLE_DEFAULT_S * 1000u;
    return (uint32_t)b * (uint32_t)NXS_IDLE_STEP_S * 1000u;
}

// 1 if `in` is a well-formed frame (length, magic, CRC) of ANOTHER protocol version; writes that
// version to *version_out. 0 for anything else, including a corrupted frame (noise, not a mismatch).
static inline int nxs_frame_other_version(const uint8_t* in, size_t len, uint8_t magic,
                                          size_t frame_len, uint8_t* version_out) {
    if (len != frame_len || frame_len < 2) return 0;
    if (in[0] != magic || in[1] == NXS_PROTO_VERSION) return 0;
    if (nxs_crc8(in, frame_len - 1) != in[frame_len - 1]) return 0;
    *version_out = in[1];
    return 1;
}

#ifdef __cplusplus
}
#endif
