// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#pragma once
// How THIS engine builds the siren. One place, because two translation units can instantiate it:
// InputCore.h when it renders inline, siren/SirenWorkerImpl.inl when it renders on its own core.
// The siren is the dubplex-siren-core submodule (the circuit solved at every sample, shared with
// Dubplex Audio Siren-1). Only its engine: the echo, spring and limiter next to it stay out, this
// engine has its own.
//
// SIREN_TIME_SHARE = 3 looks absurd (three times the block) and is deliberate, PROVISIONALLY, until the
// soak on the A53 (docs/RELEASE-CHECKLIST.md). The library's guard counts per block, and at -p16 a
// switching burst alone (~1970 assemblies, measured) is more than its default 0.85 allows (1541).
// Clipped, the astable freezes and catches up: pitch goes wrong (half the crossings at TONE 4, MODE 4,
// SPEED OFF) and the block costs MORE, not less (607 us against 146 us on an A76). So today the guard
// only stops a runaway, and the real cost is what the soak has to measure.
// MSVC keeps __cplusplus at 199711L unless /Zc:__cplusplus is passed: it reports the real level in _MSVC_LANG.
#if defined(_MSVC_LANG) ? (_MSVC_LANG < 201703L) : (__cplusplus < 201703L)
#error "dubplex-siren-core needs C++17: build the engine with -std=c++17 (Bela: make CPPFLAGS=-std=c++17)"
#endif
#define SIREN_TIME_SHARE 3.0f
// The LFO spreads its switching over several blocks, at most 3 assemblies per frame. At 1, Leo heard it, and
// measured: at power-on the lagging LFO leaves the astable near 1 kHz for 40 ms in Mode 4 (bursts also of the
// Siren-1 VST run at 16 frames); from 3 every power-on matches the VST. The siren's ring pays for it.
#define SIREN_LFO_WORK_PER_FRAME 3
// Relaxed solver tolerances: A/B-listened and accepted by Leo, 2026-11-05 ("tout est pareil").
#define SIREN_RELTOL_I 1e-2
#define SIREN_RELTOL_V 1e-4
#define SIREN_DIODE_TOL 1e-4
#define SIREN_DV_MAX 1.0
// x2 oversampling (kSirenOversample), cheaper exp and single-division pivots, A/B-listened and accepted by
// Leo, 2026-11-05. x2 alone lowered the Mode 4 whistle by 75 cents, heard at once, because its pitch depends
// on the solver step: Mode 4 keeps the step of x4 at 44.1 kHz. The reference is the Siren-1 VST at its default
// x4 (same core): 2632.8 Hz at 44.1 kHz, Tone 3, and this build lands on it. The VST itself moves with the host
// rate (2640 Hz at 48 kHz, 2704 Hz at 96 kHz). The fast exp only pays with g++ (clang: slower, measured).
#define SIREN_FAST_EXP
#define SIREN_PIVOT_INV
#define SIREN_MODE4_STEP_MAX 5.67e-6
// Diode solution extended by its tangent under 100 mV (10 mV until 2026-11-11): the diode sits in series with
// 220k, so its I(V) is nearly straight once it conducts. A53, fast Mode 3 after the whistle: 81 -> 74 % of a core;
// pitch within 2.7 cents. To be A/B-listened by Leo.
#define SIREN_DIODE_REUSE_DV 1e-1
// Table exp (2^(j/64) + cubic, 4e-11 relative error) and Newton started inside the junctions' conduction range
// (2026-11-11). A53: whistle 295 -> 258 us per 16 frames, Mode 4 Tone 3 OFF 267 -> 241. To be A/B-listened by Leo.
#define SIREN_FAST_EXP_TABLE
#define SIREN_PREDICT_CLAMP 0.75
// Long LFO step at rest: Speed OFF, no button, LFO nodes moved < 0.1 mV last block (2026-11-11). At 10 mV the
// Mode 4 Tone 1 rise dipped 19 %, at 0.1 mV it stays at 14 % like without. A53: whistle 258 -> 245 us.
#define SIREN_LFO_REST_HMAX 1.5e-3
#define SIREN_LFO_REST_DV 1e-4
#define SIREN_SOLVE_SCHUR
#define SIREN_LINE_SEARCH_MAX 2
#define SIREN_MODE3_STEP_MAX 5.67e-6
#include "../../third_party/dubplex-siren-core/dsp/SirenEngine.hpp"

namespace nxsiren { static constexpr int kOversample = 2; }
