// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#pragma once
// SurfaceMap.h: which engine parameter each physical control drives. Fixed at compile time in v1.
// Index = pot_scan_map.csv (0..63), then 64 = POT_BOOTH. Order on each board = its RV1..RVn.
//
// Sources: rows from the faceplate generator (input_rows, returns_rows, moses_pots), parameters from
// the webapp's own bindings (InputControls.tsx, FxReturnsColumn.tsx, SEND_SLOTS: fxA = 6, fxB = 7).
// The schematic values on input_strip_rgb (HP/Low/Mid/High/Level) are old names, the README says so.
//
// Every target is a continuous parameter, so every pot goes through the takeover. Center-detent pots
// (input high/mid/low, the EQ row, all -12..+12 dB) get a dead zone of +-0.2 dB around the center
// (2026-11-14, Leo): resting in the detent gives exactly 0 dB whatever the pot's tolerance.

#include "../Params.h"
#include "SurfaceProtocol.h"

namespace nxsurface {

struct PotBinding {
    ParamId id;
    bool    invert;
    bool    detent = false; // center detent: dead zone around 0.5, see detentNorm()
};

// PROVISIONAL, from the schematics and the usual Alps numbering (pin 1 = counter-clockwise end):
// Input, FX, Moses and VU wire pin 1 to +3V3 and pin 3 to GND, so clockwise LOWERS the voltage; the EQ
// blocks wire it the other way round. To confirm on the assembled panel with test_mere.py's pots():
// turn clockwise, read the percentage. One constant per wiring family if this turns out wrong.
constexpr bool kInvertRgb = true;
constexpr bool kInvertEq  = false;

#define NXS_I(L) \
    {ParamId::STRIP_##L##_GAIN, kInvertRgb}, {ParamId::STRIP_##L##_EQ_HIGH, kInvertRgb, true}, \
    {ParamId::STRIP_##L##_EQ_MID, kInvertRgb, true}, {ParamId::STRIP_##L##_EQ_LOW, kInvertRgb, true}, \
    {ParamId::SENDS_##L##_G6, kInvertRgb}, {ParamId::SENDS_##L##_G7, kInvertRgb}
#define NXS_F(L) \
    {ParamId::FX##L##_STRIP_GAIN, kInvertRgb}, {ParamId::FX##L##_STRIP_HP_FREQ, kInvertRgb}, \
    {ParamId::FX##L##_STRIP_LP_FREQ, kInvertRgb}
#define NXS_E(B) {ParamId::MASTER_EQ_B##B, kInvertEq, true}
#define NXS_M(N) \
    {ParamId::MOSES_BAND##N##_RELEASE, kInvertRgb}, {ParamId::MOSES_BAND##N##_ATTACK, kInvertRgb}, \
    {ParamId::MOSES_BAND##N##_RATIO, kInvertRgb}, {ParamId::MOSES_BAND##N##_THRESHOLD, kInvertRgb}, \
    {ParamId::MOSES_BAND##N##_MAKEUP, kInvertRgb}

constexpr PotBinding kPots[NXS_POT_COUNT] = {
    NXS_I(A), NXS_I(B), NXS_I(C), NXS_I(D),       //  0..23  gain, high, mid, low, send a, send b
    NXS_F(A), NXS_F(B),                           // 24..29  return, low cut, high cut
    NXS_E(0), NXS_E(1), NXS_E(2), NXS_E(3), NXS_E(4), NXS_E(5), NXS_E(6),   // 30..42  31 Hz .. 16 kHz
    NXS_E(7), NXS_E(8), NXS_E(9), NXS_E(10), NXS_E(11), NXS_E(12),
    NXS_M(1), NXS_M(2), NXS_M(3), NXS_M(4),       // 43..62  release, attack, ratio, threshold, level
    {ParamId::MASTER_GAIN, kInvertRgb},           // 63
    {ParamId::BOOTH_GAIN, kInvertRgb},            // 64
};
#undef NXS_I
#undef NXS_F
#undef NXS_E
#undef NXS_M

// ---- send-pot targets (2026-11-19) ----------------------------------------------------------
// kPots holds the faceplate as printed: Send A / Send B of each input drive send slots 6 and 7 (the
// external FX loops). The device settings SURFACE_SEND_A_SLOT / _B_SLOT can point both pots of every
// input at another of its eight send slots (an onboard effect); resolveTargets() is the map the
// takeover actually drives. Same invert, never detented.
constexpr int kInputs = 4;
constexpr int kPotsPerInput = 6;
constexpr int kSendAPot = 4;   // offset within an input's six pots
constexpr int kSendBPot = 5;
constexpr int kSendSlots = 8;
static_assert((int)ParamId::SENDS_B_G1 - (int)ParamId::SENDS_A_G1 == kSendSlots
              && (int)ParamId::SENDS_D_G8 - (int)ParamId::SENDS_A_G1 == kInputs * kSendSlots - 1,
              "per-input sends must stay 4 contiguous blocks of 8");

// input 0..3 (A..D), slot 1..8 (clamped)
inline ParamId sendSlotId(int input, int slot) {
    const int s = slot < 1 ? 1 : slot > kSendSlots ? kSendSlots : slot;
    return (ParamId)((int)ParamId::SENDS_A_G1 + input * kSendSlots + (s - 1));
}

constexpr int kBoothPot = NXS_POT_COUNT - 1;   // 64, POT_BOOTH
static_assert(kPots[kBoothPot].id == ParamId::BOOTH_GAIN, "pot 64 is the Booth level");

// Two pots on one parameter would fight (each reads the other's writes as foreign), so when both
// settings name the same slot Send B keeps a default one, and a Booth target on a slot the send pots
// already drive leaves the Booth pot on BOOTH_GAIN (the bridge refuses both cases too).
// boothInput: 0 = Booth level as printed, 1..4 = input A..D; boothSlot: 1..8.
inline void resolveTargets(int slotA, int slotB, ParamId out[NXS_POT_COUNT],
                           int boothInput = 0, int boothSlot = 3) {
    if (slotB == slotA) slotB = slotA == 7 ? 6 : 7;
    for (int i = 0; i < NXS_POT_COUNT; ++i) out[i] = kPots[i].id;
    for (int in = 0; in < kInputs; ++in) {
        out[in * kPotsPerInput + kSendAPot] = sendSlotId(in, slotA);
        out[in * kPotsPerInput + kSendBPot] = sendSlotId(in, slotB);
    }
    if (boothInput >= 1 && boothInput <= kInputs && boothSlot != slotA && boothSlot != slotB)
        out[kBoothPot] = sendSlotId(boothInput - 1, boothSlot);
}

// Bit n of StatusFrame.toggles = SW1 of Moses band n+1 closed to GND. Closed = killed (PROVISIONAL, the
// lever's sense is a mounting matter); it has the right failure mode: an unplugged band reads open,
// so it plays rather than going silent.
constexpr ParamId kToggles[NXS_TOGGLE_COUNT] = {
    ParamId::MOSES_BAND1_KILL, ParamId::MOSES_BAND2_KILL,
    ParamId::MOSES_BAND3_KILL, ParamId::MOSES_BAND4_KILL,
};

// Half-width of the center-detent dead zone, in normalized travel: 0.2 dB on the 24 dB span of the
// detented pots' laws (param_conv::toEqGain and toEq13GainDb, both -12..+12 dB). ~34 ADC counts, twice
// the Pico's hysteresis (POT_WAKE = 16), so a pot resting in its detent always lands inside.
constexpr float kDetentHalfWidth = 0.2f / 24.f;

// Exactly 0.5 inside the dead zone; outside it the remaining travel is stretched so 0 and 1 stay the
// stops and leaving the detent starts from 0.5 (no 0.2 dB jump at the edge).
inline float detentNorm(float p) {
    const float d = p - 0.5f;
    const float a = d < 0.f ? -d : d;
    if (a <= kDetentHalfWidth) return 0.5f;
    const float s = (a - kDetentHalfWidth) / (0.5f - kDetentHalfWidth) * 0.5f;
    return d < 0.f ? 0.5f - s : 0.5f + s;
}

// Normalized position of pot i AFTER invert and the detent dead zone: the only position the takeover
// and the ghost needle ever see.
inline float potNorm(int i, uint16_t raw) {
    const float p = (float)(raw > (uint16_t)NXS_POT_MAX ? (uint16_t)NXS_POT_MAX : raw) / (float)NXS_POT_MAX;
    const float q = kPots[i].invert ? 1.f - p : p;
    return kPots[i].detent ? detentNorm(q) : q;
}

} // namespace nxsurface
