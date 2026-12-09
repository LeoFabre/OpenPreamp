// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#pragma once
#include <cstdint>

// Gem Multi I/O map. Single-sourced here — the old Sushi channel-map source
// (nexus-preamp-mc.json) is gone.
//
// ⚠️ ONLY THE 8-IN/8-OUT CODECS ARE USED (Leo, 2026-11-10). Device channels 0/1 are the
// TLV320AIC3106, the Gem's weaker 2-in/2-out codec; 2..9 are the two TLV320ADC3140
// (inputs) and the ES9080Q (outputs). Every engine role now lives on 2..9; IN 0/1 are
// not read, OUT 0/1 only MIRROR the master so the Gem's headphone jack (also fed by the
// AIC3106) stays a monitoring point.
//
// ⚠️ TWO NUMBERING CONVENTIONS, BOTH DELIBERATE:
//   * ENGINE / DEVICE indices are 0-based. Everything in this file, render.cpp, meters.ts
//     and CLAUDE.md speaks 0-based, because that is what indexes the buffers.
//   * The hub's ROLE table (Leo, 2026-11-10) numbers the 8 used channels 1..8:
//     hub channel N = device channel N+1.
//
//   hub  device | IN                     | OUT
//   1-2  2,3    | input_a stereo         | booth L/R
//   3-4  4,5    | input_b stereo         | master L/R
//   5-6  6,7    | input_c, input_d mono  | FX A send L/R
//   7    8      | FX A return (MONO)     | FX B send, MONO fold (L+R)/2
//   8    9      | FX B return (MONO)     | sub — not built yet, ZEROED every block
//   —    0,1    | not read (AIC3106)     | master L/R MIRROR (AIC3106 → Gem headphones)
//
// A mono FX return feeds BOTH sides of the engine's stereo return (same device channel
// twice). The FX B send bus stays stereo inside the engine; render.cpp folds it.

namespace cfg {

constexpr unsigned int kInA[2] = {2, 3};   // input_a stereo
constexpr unsigned int kInB[2] = {4, 5};   // input_b stereo
constexpr unsigned int kInC    = 6;         // input_c mono
constexpr unsigned int kInD    = 7;         // input_d mono

constexpr unsigned int kOutL   = 4;         // master output L (ES9080)
constexpr unsigned int kOutR   = 5;         // master output R (ES9080)
// Copy of the master on the AIC3106, i.e. the Gem's headphone jack. Monitoring only.
constexpr unsigned int kMasterMirrorOut[2] = {0, 1};

// Booth stereo output (Story 1.4). Program-derived from the SAME post-limiter bus
// as Master, at its own gain and behind its own limiter + soft clip — not a clone.
constexpr unsigned int kBoothOut[2] = {2, 3};   // booth → OUT L/R (ES9080)

// Sub output: reserved, nothing feeds it yet. It must still be WRITTEN (with zeros)
// every block: "reserved" in a comment does not silence a DAC channel — left unwritten
// it emits whatever the Bela output buffer last held. Story 1.4 AC8.
constexpr unsigned int kSubOut = 9;

// FX A/B external loops (Story 1.2). Send buses leave the box on these OUT channels;
// the hardware returns re-enter on these IN channels.
constexpr unsigned int kFxaSendOut[2]  = {6, 7};   // FX A send  → OUT L/R
constexpr unsigned int kFxbSendMono    = 8;        // FX B send  → OUT, (L+R)/2
constexpr unsigned int kFxaReturnIn[2] = {8, 8};   // FX A return ← IN 8, mono → L and R
constexpr unsigned int kFxbReturnIn[2] = {9, 9};   // FX B return ← IN 9, mono → L and R

constexpr float kEqGainFlatDb  = 0.f;      // flat EQ gain (dB)

} // namespace cfg
