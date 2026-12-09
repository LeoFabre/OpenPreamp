// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#pragma once
#include <cmath>
#include <cstdint>
// Params.h — Phase 3, Task 1.
// Flat control surface for InputCore: one ParamId per webapp-controllable value,
// conversion table (normalized 0..1 -> engine units), and SPSC ring queue.
//
// Normalization: Sushi sends normalized 0..1 values. DPF/VST3 normalizes
// linearly as norm = (value - min) / (max - min) — EVEN for params declared
// kParameterIsLogarithmic (DPF ignores that hint for VST3 wrapper mapping).
// So every denorm here is: value = min + norm * (max - min).
//
// Exception: bool params (kParameterIsBoolean) — threshold > 0.5.
//
// Grouping matches nexus-preamp-mc.json initial_state + CLAUDE.md addressing.

#include <cstdint>

// ────────────────────────────────────────────────────────────────────────────
// ParamId enum
// ────────────────────────────────────────────────────────────────────────────
enum class ParamId : uint16_t {
    // ── Input strips (4 × 5 + sat section = 4 × 7) ──────────────────────
    // Each strip exposes: EQ On, EQ Low/Mid/High (dB), Gain (dB), Trim (dB),
    //   HP On, HP Freq, HP Q, LP On, LP Freq, LP Q,
    //   Sat On, Sat Drive, Sat Warmth.
    // Strips _a, _b, _c, _d map to strip_[0..3] in InputCore.
    // NXStrip param ranges (from NxStripPlugin.cpp kParams):
    //   HP Freq: 10..2000 Hz; HP Q: 0.3..4; LP Freq: 20..20000 Hz; LP Q: 0.3..4
    //   EQ Low/Mid/High: -12..+12 dB; Gain: -60..+24 dB; Trim: -60..+12 dB
    //   Sat Drive: 1..32; Sat Warmth: 0..1
    STRIP_A_HP_ON = 0,
    STRIP_A_HP_FREQ,
    STRIP_A_HP_Q,
    STRIP_A_LP_ON,
    STRIP_A_LP_FREQ,
    STRIP_A_LP_Q,
    STRIP_A_EQ_ON,
    STRIP_A_EQ_LOW,   // -12..+12 dB
    STRIP_A_EQ_MID,
    STRIP_A_EQ_HIGH,
    STRIP_A_GAIN,     // -60..+24 dB
    STRIP_A_TRIM,     // -60..+12 dB
    STRIP_A_SAT_ON,
    STRIP_A_SAT_DRIVE,  // 1..32
    STRIP_A_SAT_WARMTH, // 0..1

    STRIP_B_HP_ON,
    STRIP_B_HP_FREQ,
    STRIP_B_HP_Q,
    STRIP_B_LP_ON,
    STRIP_B_LP_FREQ,
    STRIP_B_LP_Q,
    STRIP_B_EQ_ON,
    STRIP_B_EQ_LOW,
    STRIP_B_EQ_MID,
    STRIP_B_EQ_HIGH,
    STRIP_B_GAIN,
    STRIP_B_TRIM,
    STRIP_B_SAT_ON,
    STRIP_B_SAT_DRIVE,
    STRIP_B_SAT_WARMTH,

    STRIP_C_HP_ON,
    STRIP_C_HP_FREQ,
    STRIP_C_HP_Q,
    STRIP_C_LP_ON,
    STRIP_C_LP_FREQ,
    STRIP_C_LP_Q,
    STRIP_C_EQ_ON,
    STRIP_C_EQ_LOW,
    STRIP_C_EQ_MID,
    STRIP_C_EQ_HIGH,
    STRIP_C_GAIN,
    STRIP_C_TRIM,
    STRIP_C_SAT_ON,
    STRIP_C_SAT_DRIVE,
    STRIP_C_SAT_WARMTH,

    STRIP_D_HP_ON,
    STRIP_D_HP_FREQ,
    STRIP_D_HP_Q,
    STRIP_D_LP_ON,
    STRIP_D_LP_FREQ,
    STRIP_D_LP_Q,
    STRIP_D_EQ_ON,
    STRIP_D_EQ_LOW,
    STRIP_D_EQ_MID,
    STRIP_D_EQ_HIGH,
    STRIP_D_GAIN,
    STRIP_D_TRIM,
    STRIP_D_SAT_ON,
    STRIP_D_SAT_DRIVE,
    STRIP_D_SAT_WARMTH,

    // ── Per-input sends (4 × 8 = 32) ─────────────────────────────────────
    // sends_<x> gain_1..8 — normalized 0..1, direct (sushi internal send gain).
    // 0.0=off, 0.8333333=0 dB (unity). Slot map per CLAUDE.md:
    //   1=echo_return, 2=grain_return, 3=roar_return, 4=verb_return,
    //   5=moses_return, 6=fxA_bus_return, 7=fxB_bus_return, 8=filter_return
    SENDS_A_G1, SENDS_A_G2, SENDS_A_G3, SENDS_A_G4,
    SENDS_A_G5, SENDS_A_G6, SENDS_A_G7, SENDS_A_G8,

    SENDS_B_G1, SENDS_B_G2, SENDS_B_G3, SENDS_B_G4,
    SENDS_B_G5, SENDS_B_G6, SENDS_B_G7, SENDS_B_G8,

    SENDS_C_G1, SENDS_C_G2, SENDS_C_G3, SENDS_C_G4,
    SENDS_C_G5, SENDS_C_G6, SENDS_C_G7, SENDS_C_G8,

    SENDS_D_G1, SENDS_D_G2, SENDS_D_G3, SENDS_D_G4,
    SENDS_D_G5, SENDS_D_G6, SENDS_D_G7, SENDS_D_G8,

    // ── Subroar branch ────────────────────────────────────────────────────
    // subroar GRILL distortion (GrillDist, this project's own chain since 2026-10-29), sub-focused.
    // Drive (0..100 soft-clip+fuzz), Emphasis (0..1 low boost), Diode (0..100),
    // Fold (0..100 foldback), LPF Freq (50..250 Hz, at chain start), Level (lin).
    SUBROAR_DRIVE,
    SUBROAR_EMPHASIS,
    SUBROAR_DIODE,
    SUBROAR_FOLD,
    SUBROAR_LPF_FREQ,
    SUBROAR_LEVEL,       // overall output gain (valve), send_gain law
    SUBROAR_MIX,         // dry/wet 0..1: equal-power dry(->master) <-> wet(->common reverb)

    // ── BigKnob — input punch filter (bigknob processor) ─────────────────
    // Vintage-tubby redesign: `Reso Mode` now selects the FILTER MODE; the one
    // physical Frequency knob feeds Vintage steps OR the Combo LP◄►HP sweep.
    //   Mode: DEPRECATED / ignored (mode forces HP+step internally)
    //   Frequency: 0..1 → stepped cutoff (Vintage) / LP◄►HP sweep (Combo)
    //   Free/Step: DEPRECATED / ignored
    //   Resonance: 0..1
    //   Reso Mode: 0..1 bool → Filter Mode (0=Vintage HP, 1=Combo LP/HP)
    //   Color: 0..1
    //   Out Gain: -12..+12 dB
    BIGKNOB_MODE,      // reserved — deprecated, accepted but ignored
    BIGKNOB_FREQ,
    BIGKNOB_QUANTIZE,  // reserved — deprecated, accepted but ignored
    BIGKNOB_RESO,
    BIGKNOB_RESO_MODE,
    BIGKNOB_COLOR,
    BIGKNOB_GAIN,

    // ── BigKnob — FX master filter (fx_bigknob processor) ────────────────
    // reserved/deprecated: fx_bigknob (FX-master filter) removed 2026-06;
    // FX returns sum unfiltered. Entries kept reserved to avoid renumbering
    // the ParamId enum + the bridge mirror.
    FX_BIGKNOB_MODE,
    FX_BIGKNOB_FREQ,
    FX_BIGKNOB_QUANTIZE,
    FX_BIGKNOB_RESO,
    FX_BIGKNOB_RESO_MODE,
    FX_BIGKNOB_COLOR,
    FX_BIGKNOB_GAIN,

    // ── Echo strip (echo_strip, i.e. echoStrip_) ─────────────────────────
    // NXStrip HP section + Gain only (as per prod config).
    ECHO_STRIP_HP_ON,
    ECHO_STRIP_HP_FREQ,
    ECHO_STRIP_HP_Q,
    ECHO_STRIP_GAIN,

    // ── Verb in/out strips (verbInStrip_, verbOutStrip_) ─────────────────
    VERB_IN_HP_ON,
    VERB_IN_HP_FREQ,
    VERB_IN_HP_Q,
    VERB_IN_LP_ON,
    VERB_IN_LP_FREQ,
    VERB_IN_LP_Q,
    VERB_IN_GAIN,

    VERB_OUT_HP_ON,
    VERB_OUT_HP_FREQ,
    VERB_OUT_HP_Q,
    VERB_OUT_LP_ON,
    VERB_OUT_LP_FREQ,
    VERB_OUT_LP_Q,
    VERB_OUT_GAIN,

    // ── FX return strips (fxA_strip, fxB_strip) ──────────────────────────
    // NXStrip Gain only (as per prod config fxA_strip/fxB_strip initial_state).
    FXA_STRIP_GAIN,
    FXB_STRIP_GAIN,

    // ── Freeverb (reverb_processor) ───────────────────────────────────────
    // Sushi internal freeverb params normalized 0..1 (direct pass-through):
    //   wet: 0..1, dry: 0..1, room_size: 0..1, damp: 0..1
    REVERB_WET,
    REVERB_DRY,
    REVERB_ROOM_SIZE,
    REVERB_DAMP,

    // ── Master EQ (master_eq / EQ13.vst3) ────────────────────────────────
    // 13 bands, each dB range: Eq13Plugin has bands declared with
    //   min=-12, max=+12 (from Eq13Plugin source). Normalized: 0.5 = 0 dB.
    //   norm 0..1 → dB = -12 + norm * 24
    MASTER_EQ_B0,   // 31 Hz
    MASTER_EQ_B1,   // 40 Hz
    MASTER_EQ_B2,   // 50 Hz
    MASTER_EQ_B3,   // 63 Hz
    MASTER_EQ_B4,   // 80 Hz
    MASTER_EQ_B5,   // 125 Hz
    MASTER_EQ_B6,   // 250 Hz
    MASTER_EQ_B7,   // 500 Hz
    MASTER_EQ_B8,   // 1000 Hz
    MASTER_EQ_B9,   // 2000 Hz
    MASTER_EQ_B10,  // 4000 Hz
    MASTER_EQ_B11,  // 8000 Hz
    MASTER_EQ_B12,  // 16000 Hz

    // ── Siren (siren_dsp, third_party/dubplex-siren-core) ────────────────
    // All params normalized 0..1 via (value - min) / (max - min).
    SIREN_TONE,       // 0..3 integer (ladder, 4 positions); norm 0..1 → 0..3
    SIREN_MODE,       // 0..3 integer (routing); norm 0..1 → 0..3
    SIREN_SPEED,      // 0..3 integer (lfo rate, 3=OFF); norm 0..1 → 0..3
    SIREN_VOLUME,     // pot position 0..1, direct (linear gain)
    SIREN_TONE_BTN,   // bool
    SIREN_SIREN_BTN,  // bool
    SIREN_TRIGGER,    // bool
    SIREN_HOLD,       // bool
    // DEPRECATED 2026-11-04 (accepted, ignored, ordinals kept): the circuit is solved, these values
    // are components read off the board now, not controls.
    SIREN_CHARGE,
    SIREN_DISCHARGE,
    SIREN_AMOUNT,
    SIREN_DRIVE,

    // ── Graindr (Graindr) ─────────────────────────────────────────────────
    // Key params exposed by webapp (ParameterMetadata.hpp + GraindrPlugin.cpp).
    // Only kParamDryWet is in initial_state; others are the webapp-visible set.
    GRAINDR_DRYWET,         // 0..1 direct
    GRAINDR_PITCH_SHIFT,    // -12..+12 semitones; norm → -12 + norm*24
    GRAINDR_FINE_TUNE,      // -100..+100 cents; norm → -100 + norm*200
    GRAINDR_GRAIN_SIZE,     // 1..1000 ms; norm → 1 + norm*999
    GRAINDR_TEXTURE,        // 0..1
    GRAINDR_STRETCH,        // 1..4; norm → 1 + norm*3
    GRAINDR_FEEDBACK,       // 0..100 %; norm → norm*100
    GRAINDR_SHIMMER,        // 0..100 %; norm → norm*100
    GRAINDR_SHIMMER_HI_CUT, // 20..22000 Hz; norm → 20 + norm*21980
    GRAINDR_PLAYBACK_DIR,   // 0..2 int
    GRAINDR_TONE_TYPE,      // 0..1 int
    GRAINDR_MOD_FREQ,       // 0.02..10 Hz; norm → 0.02 + norm*9.98
    GRAINDR_MOD_DEPTH,      // 0..100 %; norm → norm*100
    GRAINDR_MOD_WAVE,       // 0..5 int
    GRAINDR_LOW_CUT,        // 20..2000 Hz; norm → 20 + norm*1980 (HP before the hi cut)

    // ── Dubwize (dubwize) ─────────────────────────────────────────────────
    // Key params (ParameterMetadata.hpp: kParams[]).
    DUBWIZE_MIX,          // 0..100 %; norm → norm*100
    DUBWIZE_TIME,         // 1..2000 ms; norm → 1 + norm*1999
    DUBWIZE_FEEDBACK,     // 0..100 %; norm → norm*100
    DUBWIZE_TONE_TYPE,    // 0..1 int (Digital/Tape)
    DUBWIZE_TAPE_DRIVE,   // 0..12 dB; norm → norm*12
    DUBWIZE_TAPE_COMP,    // 0..100 %; norm → norm*100
    DUBWIZE_TAPE_AGE,     // 0..100 %; norm → norm*100
    DUBWIZE_MOD_RATE,     // 0.02..10 Hz; norm → 0.02 + norm*9.98
    DUBWIZE_MOD_DEPTH,    // 0..100 %; norm → norm*100
    DUBWIZE_MOD_ENABLED,  // bool
    DUBWIZE_NOISE_LEVEL,  // -60..0 dB; norm → -60 + norm*60
    DUBWIZE_NOISE_ENABLED,// bool

    // ── Dubwize — Echo parity L1 (appended; do NOT renumber above) ────────
    // DSP-backed: drive the cached dubDP_ (DelayParams) or dubEP_ (EffectsParams)
    // and call setDelayParameters / setEffectsParameters.
    // Stored-only: written to paramNorm_ + dubStoredNorm_; no DSP effect yet.
    //
    // DelayParams additions:
    DUBWIZE_TAPE_BIAS,    // -0.5..0.5; norm → -0.5 + norm*1.0    DSP-backed
    DUBWIZE_MOD_WAVE,     // 0..1 int (SIN=0, TRI=1); norm → round(norm) DSP-backed
    DUBWIZE_CROSS_FEED,   // 0..100 %; norm → norm*100             DSP-backed
    DUBWIZE_TIME2,        // 1..2000 ms; norm → 1 + norm*1999      DSP-backed
    DUBWIZE_TIME_LINK,    // bool (TRI→link t2=t1)                 DSP-backed
    DUBWIZE_HOLD,         // bool (freeze feedback loop)           DSP-backed
    // Delay enable/bypass (stored + process()-gated):
    DUBWIZE_DELAY_ENABLED,// bool; norm≥0.5 → process(); <0.5 → bypass (pass-through) DSP-backed
    // Beat Multiply — stored-only (front LED math only; no direct DSP field):
    DUBWIZE_BEAT_MULTIPLY,// 0..8 int (9 choices); norm → round(norm*8)  stored-only
    // Tap tempo — stored-only (front LED math; no tap engine in native DSP):
    DUBWIZE_TAP_TEMPO_ENABLED, // bool                             stored-only
    DUBWIZE_TAP_TEMPO_BUTTON,  // bool (momentary button)         stored-only
    DUBWIZE_TAP_INTERVAL,      // 1..2000 ms; norm → 1 + norm*1999 stored-only
    DUBWIZE_TAP_TIME_SNAPSHOT, // 1..2000 ms; norm → 1 + norm*1999 stored-only
    // EffectsParams additions:
    DUBWIZE_HIGHCUT_FREQ, // 20..20480 Hz; norm → 20 + norm*20460  DSP-backed (lpfCutoff_Hz)
    DUBWIZE_HIGHCUT_Q,    // 0.707..5; norm → 0.707 + norm*4.293   DSP-backed (lpfQ_lin)
    DUBWIZE_LOWCUT_FREQ,  // 20..20480 Hz; norm → 20 + norm*20460  DSP-backed (hpfCutoff_Hz)
    DUBWIZE_LOWCUT_Q,     // 0.707..5; norm → 0.707 + norm*4.293   DSP-backed (hpfQ_lin)
    DUBWIZE_FILTER_ENABLED,// bool (enables HPF+LPF on the delay path) DSP-backed
    DUBWIZE_BIT_CRUSH,    // 0..2.0 lin; norm → norm*2.0            DSP-backed (bcDepth_lin)
    DUBWIZE_STEREO_SPREAD,// 0..0.5; norm → norm*0.5                DSP-backed (decimStereoSpread_lin)
    DUBWIZE_EFFECTS_ROUTING,// 0..2 int (Loop=0, Wet=1, Input=2); norm → round(norm*2) DSP-backed

    // ── Moses multiband compressor — per-band makeup gains ────────────────
    // Bands 0..3 (low → high). Gain law: norm 0 → 0.0 lin (hard mute, -inf dB),
    // norm 0.8333333 → 1.0 lin (0 dB), norm 1.0 → ~3.981 lin (+12 dB).
    // Range: -60..+12 dB (span = 72 dB), exact mute at norm == 0.
    // Uses send_gain::normToLin (same unified law as the send fan-out).
    MOSES_BAND1_MAKEUP,  // band 0 (low,      u16=192)
    MOSES_BAND2_MAKEUP,  // band 1 (low-mid,  u16=193)
    MOSES_BAND3_MAKEUP,  // band 2 (high-mid, u16=194)
    MOSES_BAND4_MAKEUP,  // band 3 (high,     u16=195)

    // ── Moses multiband compressor — band kill toggles ────────────────────
    // bool: norm >= 0.5 → kill (silence) that band.
    MOSES_BAND1_KILL,  // band 0 kill, u16=196
    MOSES_BAND2_KILL,  // band 1 kill, u16=197
    MOSES_BAND3_KILL,  // band 2 kill, u16=198
    MOSES_BAND4_KILL,  // band 3 kill, u16=199

    // ── Moses multiband compressor — crossover frequencies ────────────────
    // Domain: linear 20..15000 Hz over normalized 0..1.
    //   hz = 20 + norm * (15000 - 20) = 20 + norm * 14980
    // Webapp CrossoverGrid: DOMAIN_MIN=20, DOMAIN_MAX=15000, linear.
    // Per-crossover setters clamp against CURRENT stored other two values.
    MOSES_XOVER_A,  // mid crossover (~250 Hz default), u16=200
    MOSES_XOVER_B,  // low crossover (~75 Hz default),  u16=201
    MOSES_XOVER_C,  // high crossover (~5000 Hz default),u16=202

    // ── Moses multiband compressor — per-band threshold ───────────────────
    // Domain: -40..0 dB (from MosesPlugin.cpp initParameter).
    //   dB = -40 + norm * 40    (norm 0 = -40 dB, norm 1 = 0 dB)
    MOSES_BAND1_THRESHOLD,  // band 0, u16=203
    MOSES_BAND2_THRESHOLD,  // band 1, u16=204
    MOSES_BAND3_THRESHOLD,  // band 2, u16=205
    MOSES_BAND4_THRESHOLD,  // band 3, u16=206

    // ── Moses multiband compressor — per-band ratio ───────────────────────
    // Domain: 1..16 :1 (from MosesPlugin.cpp initParameter).
    //   ratio = 1 + norm * 15    (norm 0 = 1:1, norm 1 = 16:1)
    MOSES_BAND1_RATIO,  // band 0, u16=207
    MOSES_BAND2_RATIO,  // band 1, u16=208
    MOSES_BAND3_RATIO,  // band 2, u16=209
    MOSES_BAND4_RATIO,  // band 3, u16=210

    // ── Moses multiband compressor — per-band attack time ─────────────────
    // Domain: 0.5..100 ms (from MosesPlugin.cpp initParameter).
    //   ms = 0.5 + norm * 99.5
    MOSES_BAND1_ATTACK,  // band 0, u16=211
    MOSES_BAND2_ATTACK,  // band 1, u16=212
    MOSES_BAND3_ATTACK,  // band 2, u16=213
    MOSES_BAND4_ATTACK,  // band 3, u16=214

    // ── Moses multiband compressor — per-band release time ────────────────
    // Domain: 1..1100 ms (from MosesPlugin.cpp initParameter).
    //   ms = 1 + norm * 1099
    MOSES_BAND1_RELEASE,  // band 0, u16=215
    MOSES_BAND2_RELEASE,  // band 1, u16=216
    MOSES_BAND3_RELEASE,  // band 2, u16=217
    MOSES_BAND4_RELEASE,  // band 3, u16=218

    // FX master filter (fx_bigknob) bypass: norm>=0.5 → bypassed (pass-through).
    // Driven by the bridge from SetProcessorBypassState(fx_bigknob). Appended at
    // the end so the rest of the enum keeps its ordinals.
    FX_BIGKNOB_BYPASS,

    // SampleTower controls (st::Sampler): Speed (0.1..2x), LowCut HP (20..1000 Hz),
    // output Gain (send_gain law, -inf..0 dB).
    SAMPLER_SPEED,
    SAMPLER_LOWCUT_FREQ,
    SAMPLER_GAIN,

    // FX A/B return strips (NXStrip HP+LP+Gain on the fxA/fxB buses, slots 6/7).
    // HP On / LP On / Q are fixed at init; only Freq + Gain are exposed.
    FXA_STRIP_HP_FREQ,
    FXA_STRIP_LP_FREQ,
    FXB_STRIP_HP_FREQ,
    FXB_STRIP_LP_FREQ,

    // Freeverb stereo width (revmodel::setwidth, 0..1 direct).
    REVERB_WIDTH,
    REVERB_PREDELAY,        // 0..500 ms; norm → norm*500

    // Per-source FX sends (siren / sampler → echo/verb/grain buses) + grain
    // return output gain. All use the capped send_gain law (-inf..0 dB).
    SAMPLER_ECHO_SEND,
    SAMPLER_VERB_SEND,
    SAMPLER_GRAIN_SEND,
    SIREN_ECHO_SEND,
    SIREN_VERB_SEND,
    SIREN_GRAIN_SEND,
    GRAIN_GAIN,

    // DEPRECATED 2026-11-04, same status as SIREN_CHARGE..SIREN_DRIVE above.
    SIREN_OVERSAMPLE,
    SIREN_MODEL,
    SIREN_COLL_TAU,
    SIREN_FALL_TAU,

    // Master safety stage (nx::MasterLimiter), final stage after MasterEq.
    // Both are bool toggles (norm>=0.5 → enabled) and default ON — this is a
    // protective ceiling, not an effect. Webapp navbar dropdown drives them.
    MASTER_LIMITER_ENABLED, // bool; FF peak limiter (sustained-level control)
    MASTER_CLIP_ENABLED,    // bool; soft-clip ceiling (absolute brickwall)

    // Moses multiband bypass: norm>=0.5 → Moses skipped (dry sum passes straight
    // through). A/B tool to confirm the multiband stage is transparent. Appended
    // at the end so every existing ordinal (and the bridge u16 reverse-map) holds.
    MOSES_BYPASS,           // bool; default OFF (Moses active)

    // Global meter tap select for the gain-pot level LEDs (shm slots 1-6):
    // 0 = post-gain (strip output, after EQ+gain), 1 = pre-gain (raw input).
    // Appended at the end so every existing ordinal + the bridge u16 reverse-map
    // (generated from this enum) holds.
    METER_TAP_PRE,          // bool; default OFF (post-gain)

    // Master dynamics continuous controls (mirror of MasterLimiter setters).
    // Appended at the END so existing ordinals (bridge u16 reverse-map) hold.
    MASTER_LIM_THRESHOLD,   // dBFS, limiter threshold  (-12..0, default -1)
    MASTER_LIM_ATTACK_MS,   // ms,   limiter attack     (0.1..10, default 1)
    MASTER_LIM_RELEASE_MS,  // ms,   limiter release    (10..500, default 80)
    MASTER_CLIP_KNEE,       // dBFS, soft-clip knee      (-12..0, default -3)
    MASTER_CLIP_CEILING,    // dBFS, soft-clip ceiling   (-3..0, default 0)

    // Dubwize ping-pong / double stereo echo blend (0..100 %). Appended at the
    // END so every existing ordinal (and the bridge u16 reverse-map generated
    // from this enum via build.rs) holds. See spec
    // 2026-07-04-dubwize-pingpong-native-reintegration-design.md.
    DUBWIZE_PING_PONG,      // 0..100 %; norm → norm*100

    // ── Moses per-band parametric bell EQ — DEPRECATED 2026-11-30, accepted but IGNORED ──
    // The four bells left the Moses bands to become their own module on the master bus
    // (MASTER_PEQ_*, below, full-range). These twelve ids stay only so no ordinal shifts
    // (AD-4), same status as BigKnob's Mode / Free/Step. Do not wire UI to them. What
    // follows documents the law they had.
    //
    // Appended at the end so every existing ordinal (and the bridge's u16
    // reverse-map) holds.
    //
    // FREQ is NORMALIZED (0..1) and log-mapped INSIDE the band's own crossover
    // span — edges: [20, xoB] [xoB, xoA] [xoA, xoC] [xoC, 20k]:
    //     hz = lo * (hi/lo)^norm     → norm 0.5 = geometric centre of the band.
    // So the bell FOLLOWS its band when a crossover moves, and the full knob
    // travel stays useful on the physical faceplate. The engine takes the raw
    // norm (setBandEqFreqNorm); there is deliberately NO toMosesEqFreqHz below,
    // because the law depends on the CURRENT crossovers — it lives in
    // MultibandCompressor, which owns them.
    MOSES_BAND1_EQ_FREQ,
    MOSES_BAND2_EQ_FREQ,
    MOSES_BAND3_EQ_FREQ,
    MOSES_BAND4_EQ_FREQ,

    // GAIN: linear -12..+12 dB. norm 0.5 = 0 dB, which is mathematically
    // transparent for a peaking filter — hence no per-band EQ bypass param.
    MOSES_BAND1_EQ_GAIN,
    MOSES_BAND2_EQ_GAIN,
    MOSES_BAND3_EQ_GAIN,
    MOSES_BAND4_EQ_GAIN,

    // Q: log 0.3..10.  q = 0.3 * (10/0.3)^norm.  norm 0.2445 ≈ 0.707.
    MOSES_BAND1_EQ_Q,
    MOSES_BAND2_EQ_Q,
    MOSES_BAND3_EQ_Q,
    MOSES_BAND4_EQ_Q,

    // ── FX send-bus saturator — DEPRECATED 2026-07-20, accepted but IGNORED ──
    // Added by the story-1.3 code review (2026-07-19) and shipped. It armed
    // param_conv::fxSendSat on the four send channels, because the FX A/B send
    // buses leave the box on OUT 6-9 WITHOUT passing through the master limiter
    // or soft-clip, so a raw sum of 4 inputs at 0 dB send trivially exceeds 1.0
    // and hard-clips at the codec. That problem is REAL and still solved — but
    // by FXA_SEND_* / FXB_SEND_* below (limiter + soft clip) rather than by a
    // static waveshaper.
    //
    // WHY IT WAS REPLACED (Leo, 2026-07-20): fxSendSat has no threshold, so it
    // colours at EVERY level — -0.97 dB at 0.5, -2.58 dB at 0.9 — to buy
    // protection that is only needed near full scale. Its own comment here said
    // as much ("NOT transparent below unity either"), honestly. A knee-gated
    // soft clip is the same tanh family and is BIT-transparent below the knee.
    //
    // ⚠️ NOT REMOVED: this id SHIPPED, so AD-4 freezes the name and the ordinal
    // is part of the wire. Same treatment as `Mode` / `Free/Step` on BigKnob and
    // the FX_BIGKNOB_* ids: kept, accepted, and ignored. Do NOT wire new UI to it
    // and do NOT reuse the name for anything else.
    FX_SEND_SAT_ON,

    // ── Output stage: Master + Booth (Story 1.4, rescoped 2026-07-20) ────
    // What used to be "the master output" is now an internal BUS (post MasterEq,
    // post MasterLimiter). Two output stages tap it read-only, each
    //   bus -> gain -> limiter + soft clip -> hardware
    //   MASTER_* -> OUT 0,1        BOOTH_* -> OUT 2,3
    //
    // GAIN LAW: send_gain::normToLinBoost — -inf..+12 dB, norm 0 = exact hard mute,
    // **norm 0.8333333 = 0 dB** (the default). ⚠️ AD-4 freezes this mapping for the
    // LIFE OF THE NAME — re-curving it later needs a NEW ParamId name + a preset
    // schema_version bump + a migration.
    //
    // WHY PROTECTION LIVES HERE, DOWNSTREAM OF THE GAIN: the bus masterLimiter_ sits
    // UPSTREAM of this gain, which boosts to +12 dB. Pushing an output fader walks
    // straight past it and nothing protects the codec. So each output carries its own
    // nx::MasterLimiter instance — feed-forward peak limiter + soft clip, the same
    // device the bus uses, with the same control set and the same defaults.
    // The bus limiter keeps its own job (program glue) and is unchanged: glue and
    // protection are two different jobs and are deliberately not merged.
    //
    // HISTORY: an earlier revision had MASTER_SAT_ON / BOOTH_SAT_ON here, applying
    // param_conv::fxSendSat. Withdrawn 2026-07-20 before shipping. fxSendSat is a
    // STATIC WAVESHAPER — no knee, no detector — so it could not do what its own
    // comment claimed (act only in the boost region); at its default mix it shaped
    // the program at every level (-2.58 dB at 0.9). The ids had never reached a
    // device, so AD-4 had not frozen them and removing them was free. See
    // _bmad-output/planning-artifacts/sprint-change-proposal-2026-07-20.md.
    //
    // NOTE: appended at the END of the enum on purpose — the bridge mirrors ParamId
    // ordinals (build.rs derives them from enum position), so inserting anywhere
    // else would renumber the wire.
    MASTER_GAIN,
    BOOTH_GAIN,

    // Per-output protection. Defaults mirror the bus stage exactly:
    //   enabled ON, threshold -1 dBFS, attack 1 ms, release 80 ms,
    //   knee -3 dBFS, ceiling 0 dBFS.
    // ⚠️ Every one of these needs a defaultNorm() case. A missing case ships a
    // silently DISABLED protection stage, and under AD-12 replace semantics
    // (defaults first, then overlay) it stays disabled on every preset recall.
    MASTER_OUT_LIM_ENABLED,
    MASTER_OUT_LIM_THRESHOLD,
    MASTER_OUT_LIM_ATTACK_MS,
    MASTER_OUT_LIM_RELEASE_MS,
    MASTER_OUT_CLIP_ENABLED,
    MASTER_OUT_CLIP_KNEE,
    MASTER_OUT_CLIP_CEILING,

    BOOTH_OUT_LIM_ENABLED,
    BOOTH_OUT_LIM_THRESHOLD,
    BOOTH_OUT_LIM_ATTACK_MS,
    BOOTH_OUT_LIM_RELEASE_MS,
    BOOTH_OUT_CLIP_ENABLED,
    BOOTH_OUT_CLIP_KNEE,
    BOOTH_OUT_CLIP_CEILING,

    // ── FX send protection (replaces FX_SEND_SAT_ON, 2026-07-20) ─────────
    // The FX A/B send buses leave on OUT 6-9 and pass through NOTHING else —
    // not the master limiter, not the bus soft clip. They are the only outputs
    // of the box with no protection of their own, which is why story 1.3 put a
    // saturator here. Same device as every other protection point now:
    // nx::MasterLimiter, same control set, same defaults, transparent below the
    // knee. A and B are independent because they feed different outboard gear.
    //
    // There is no gain stage here — the send LEVEL is already set per input by
    // sendNorm_[input][6] / [7]. This is purely a ceiling.
    FXA_SEND_LIM_ENABLED,
    FXA_SEND_LIM_THRESHOLD,
    FXA_SEND_LIM_ATTACK_MS,
    FXA_SEND_LIM_RELEASE_MS,
    FXA_SEND_CLIP_ENABLED,
    FXA_SEND_CLIP_KNEE,
    FXA_SEND_CLIP_CEILING,

    FXB_SEND_LIM_ENABLED,
    FXB_SEND_LIM_THRESHOLD,
    FXB_SEND_LIM_ATTACK_MS,
    FXB_SEND_LIM_RELEASE_MS,
    FXB_SEND_CLIP_ENABLED,
    FXB_SEND_CLIP_KNEE,
    FXB_SEND_CLIP_CEILING,

    // ── Larsen feedback killer on C/D (story 2.2, FR-16) ────────────────────
    // Appended per AD-4: no existing ordinal moves. Enable is PER CHANNEL;
    // tuning is SHARED between C and D. That sharing is a deliberate YAGNI
    // (spec §Parameters) — per-channel tuning ids can be appended later without
    // renumbering, it is merely inelegant to have LARSEN_SENSITIVITY and
    // LARSEN_C_SENSITIVITY coexist.
    //
    // There is NO per-notch veto id: the veto feature was cut before it shipped
    // (a frequency blacklist dragged in analysis-band masking and an unsolved
    // detection dead zone). The operator's controls are on/off and CLEAR.
    LARSEN_C_ENABLED,
    LARSEN_D_ENABLED,
    LARSEN_SENSITIVITY,
    LARSEN_MAX_DEPTH_DB,
    LARSEN_NOTCH_Q,
    LARSEN_AUTO_RELEASE,
    LARSEN_CLEAR,

    // Larsen on inputs A/B (2026-07-24 follow-up to story 2.2). APPENDED here, not placed next to
    // LARSEN_C/D_ENABLED, so no existing ordinal shifts (AD-4). A/B are stereo: one killer per input,
    // detecting on the mono sum, notching both L and R (see LarsenKiller::processStereo). The tuning
    // ids above are SHARED across all four inputs; these two enables are the only additions.
    LARSEN_A_ENABLED,
    LARSEN_B_ENABLED,

    // Dubwize Decimation on/off (2026-09-24). APPENDED per AD-4. Drives
    // EffectsParams::decimEnabled, which gates the bit crusher (Erosion) AND the
    // decimator (Stereo). Before this id existed nothing ever set decimEnabled, so
    // dubEP_'s `false` initialiser left the whole block dead: Erosion and Stereo
    // were accepted on the wire and did nothing. Default OFF keeps the boot sound
    // unchanged; ON with Erosion at 0 is bit-exact too (the decimator ratio is
    // fixed at 1.0, so it holds every sample).
    DUBWIZE_DECIM_ENABLED,

    // Faceplate LEDs (2026-11-14). APPENDED per AD-4. NOT DSP: the engine only stores them (paramNorm_)
    // and SurfaceLink reads them into the I2C MeterFrame (byte 3 / flags byte 22).
    // LED_BRIGHTNESS: one global level for all 224 LEDs, param_conv::ledBrightnessByte (1..255). A DEVICE
    //   setting: the bridge persists it in surface.json and replays it at every connection.
    // LED_RAINBOW: bool, the Pico renders a rainbow instead of the meters; SurfaceLink clears it at the
    //   first gesture on the faceplate. NEVER persisted, the engine always boots with it off.
    // ⚠️ A PRESET FORMAT MUST STORE NEITHER: a recall must never change the faceplate in the middle of a set.
    LED_BRIGHTNESS,
    LED_RAINBOW,

    // Faceplate palette (2026-11-14). APPENDED per AD-4. Device settings like LED_BRIGHTNESS (persisted by
    // the bridge in surface.json, NOT DSP, ⚠️ NEVER stored in a preset). Each colour packs RGB as
    // norm = rgb24 / 2^24, exact in float (param_conv::ledColorRgb / ledColorNorm). Defaults = the colours
    // the firmware had hard-coded, so an untouched faceplate looks the same. LED_CLIP_MODE: 0 off,
    // 0.5 top segment white, 1 whole bar white (param_conv::ledClipMode).
    LED_COLOR_GREEN,
    LED_COLOR_AMBER,
    LED_COLOR_RED,
    LED_COLOR_GR,
    LED_COLOR_CLIP,
    LED_CLIP_MODE,

    // Faceplate standby (2026-11-15). APPENDED per AD-4. A DEVICE setting, not a sound
    // setting: persisted by the bridge, pushed to the engine at boot, and carried to the
    // Pico in byte [39] of the MeterFrame (nxs_idle_encode). A preset format MUST NOT
    // store these two ids (same rule as LARSEN_CLEAR): recalling a preset must never
    // change how long the faceplate waits before its standby animation.
    // SURFACE_IDLE_ENABLED: bool, default ON. SURFACE_IDLE_DELAY: 10..2540 s linear,
    // default 30 s (see param_conv::toSurfaceIdleDelaySec).
    SURFACE_IDLE_ENABLED,
    SURFACE_IDLE_DELAY,

    // Faceplate send-pot targets (2026-11-19). APPENDED per AD-4. DEVICE settings, same rules as
    // SURFACE_IDLE_*: persisted by the bridge (device-settings.json), re-pushed at every engine
    // (re)connection, and a preset format MUST NOT store them. Which of its eight send slots
    // (SENDS_<x>_G<slot>: 1 echo, 2 grain, 3 roar, 4 verb, 5 moses, 6 fxA bus, 7 fxB bus, 8 punch
    // filter) the Send A / Send B pot of every input drives, so a show without the external FX loop
    // can play the faceplate sends into an onboard effect. norm = (slot - 1) / 7, see
    // param_conv::toSurfaceSendSlot; defaults are slots 6 and 7, the faceplate as printed.
    SURFACE_SEND_A_SLOT,
    SURFACE_SEND_B_SLOT,

    // Faceplate Booth-pot target (2026-11-19). APPENDED per AD-4, device settings like the two above
    // (bridge-persisted as booth_input / booth_slot, never in a preset). SURFACE_BOOTH_INPUT: 0 = the
    // Booth pot drives BOOTH_GAIN as printed, 1..4 = it drives a send of input A..D instead, norm = i / 4
    // (param_conv::toSurfaceBoothInput). SURFACE_BOOTH_SLOT: which send slot, same law as the send
    // slots; default 3 (roar). A slot already driven by the Send A / Send B pots falls back to BOOTH_GAIN.
    SURFACE_BOOTH_INPUT,
    SURFACE_BOOTH_SLOT,

    // 4-band parametric EQ on the master bus (2026-11-30, Leo). APPENDED per AD-4. Full-range
    // peaking bells after Moses (they colour the whole mix, before the bus limiter), in place
    // of the old per-band Moses bells (MOSES_BAND*_EQ_*, now ignored). A physical module of
    // its own on the faceplate later; not in SurfaceMap.h yet.
    //   FREQ: log 20..20000 Hz, hz = 20 * 1000^norm (param_conv::toPeqFreqHz).
    //         Defaults 100 / 400 / 1600 / 6400 Hz.
    //   GAIN: linear -12..+12 dB, norm 0.5 = 0 dB = out of the chain (no bypass param).
    //   Q:    log 0.3..10, the old Moses bell law (norm 0.2445 = 0.707).
    MASTER_PEQ_B1_FREQ,
    MASTER_PEQ_B2_FREQ,
    MASTER_PEQ_B3_FREQ,
    MASTER_PEQ_B4_FREQ,
    MASTER_PEQ_B1_GAIN,
    MASTER_PEQ_B2_GAIN,
    MASTER_PEQ_B3_GAIN,
    MASTER_PEQ_B4_GAIN,
    MASTER_PEQ_B1_Q,
    MASTER_PEQ_B2_Q,
    MASTER_PEQ_B3_Q,
    MASTER_PEQ_B4_Q,

    // Input noise gates A-D (story 2.4, FR-33, 2026-11-30). APPENDED per AD-4. One per input,
    // BEFORE the strip (raw input: the threshold does not follow the gain/fader), stereo-linked
    // on A/B, OFF by default (bit-exact and free when off). dsp/NoiseGate.hpp.
    //   ENABLED:   bool, default off.
    //   THRESHOLD: linear -80..0 dBFS (param_conv::toGateThresholdDb), default -50 dB.
    //   RANGE:     linear 0..80 dB of attenuation when closed (toGateRangeDb), default 80 dB.
    //   ATTACK:    log 0.1..50 ms (toGateAttackMs), default 1 ms.
    //   HOLD:      linear 0..500 ms (toGateHoldMs), default 50 ms.
    //   RELEASE:   log 5..2000 ms (toGateReleaseMs), default 150 ms.
    GATE_A_ENABLED,
    GATE_A_THRESHOLD,
    GATE_A_RANGE,
    GATE_A_ATTACK,
    GATE_A_HOLD,
    GATE_A_RELEASE,
    GATE_B_ENABLED,
    GATE_B_THRESHOLD,
    GATE_B_RANGE,
    GATE_B_ATTACK,
    GATE_B_HOLD,
    GATE_B_RELEASE,
    GATE_C_ENABLED,
    GATE_C_THRESHOLD,
    GATE_C_RANGE,
    GATE_C_ATTACK,
    GATE_C_HOLD,
    GATE_C_RELEASE,
    GATE_D_ENABLED,
    GATE_D_THRESHOLD,
    GATE_D_RANGE,
    GATE_D_ATTACK,
    GATE_D_HOLD,
    GATE_D_RELEASE,

    // Reverb LFO filter (2026-11-30, Leo). APPENDED per AD-4. A bell on the reverb return, right
    // after Freeverb, its centre swept by a sine LFO in octaves. dsp/LfoBell.hpp. OFF by default
    // (bit-exact and free when off; on/off glides, no click).
    //   ENABLED: bool, default off.
    //   FREQ:    log 50..8000 Hz centre (param_conv::toVerbLfoFreqHz), default 1 kHz.
    //   RES:     log Q 0.5..10 (toVerbLfoQ), default 2.
    //   GAIN:    linear -15..+15 dB bell gain (toVerbLfoGainDb), default +9 dB.
    //   DEPTH:   linear 0..4 octaves each side of the centre (toVerbLfoDepthOct), default 1.
    //   RATE:    log 0.05..20 Hz (toVerbLfoRateHz), default 0.5 Hz.
    VERB_LFO_ENABLED,
    VERB_LFO_FREQ,
    VERB_LFO_RES,
    VERB_LFO_GAIN,
    VERB_LFO_DEPTH,
    VERB_LFO_RATE,

    // Punch All (2026-11-30, Leo). APPENDED per AD-4. An OVERRIDE, not a macro: while ON, every
    // input goes through the BigKnob punch filter whatever its own punch switch says; OFF, each
    // input is back on its own switch, untouched. Bool, default off. (The old FX_BIGKNOB_BYPASS
    // stays reserved/ignored: this is a new id on purpose.)
    PUNCH_ALL,

    // Output VU mode (2026-12-01, Leo). APPENDED per AD-4. A DEVICE setting like LED_CLIP_MODE (persisted
    // by the bridge in surface.json, ⚠️ NEVER stored in a preset), read by the web UI and sent to the Pico
    // (MeterFrame flags bit 1, NXS_METER_FLAG_VU_BOOTH). Bool: 0 = master stereo, L on the Master board,
    // R on the Booth board, the booth level on D37 (the faceplate as built); 1 = master on the Master
    // board, booth on the Booth board, each with its own limiter GR. Default 0.
    LED_VU_MODE,

    _COUNT};

// ────────────────────────────────────────────────────────────────────────────
// ParamMsg — single control message (queue element)
// ────────────────────────────────────────────────────────────────────────────
struct ParamMsg {
    uint16_t id;   // cast of ParamId
    float    v;    // normalized 0..1 (Sushi convention)
};

// ────────────────────────────────────────────────────────────────────────────
// Conversion helpers: normalized 0..1 → engine units
// Follows DPF ParameterRanges: denorm = min + norm * (max - min).
// ────────────────────────────────────────────────────────────────────────────

namespace param_conv {

// bool: threshold at 0.5
inline bool toBool(float norm) { return norm > 0.5f; }

// linear lerp: value = min + norm * (max - min)
inline float lerp(float norm, float lo, float hi) {
    return lo + norm * (hi - lo);
}

// Faceplate standby delay: 10..2540 s, rounded to whole seconds (the wire encodes 10 s steps).
inline uint32_t toSurfaceIdleDelaySec(float n) { return (uint32_t)(lerp(n, 10.f, 2540.f) + 0.5f); }

// SURFACE_SEND_A_SLOT / _B_SLOT: send slot 1..8 <-> norm (slot - 1) / 7. Out-of-range and NaN clamp.
inline int toSurfaceSendSlot(float n) {
    if (!(n > 0.f)) return 1;            // also NaN
    if (n >= 1.f) return 8;
    return 1 + (int)(n * 7.f + 0.5f);
}
inline float surfaceSendSlotNorm(int slot) {
    return (float)((slot < 1 ? 1 : slot > 8 ? 8 : slot) - 1) / 7.f;
}

// SURFACE_BOOTH_INPUT: 0 (Booth level) or input 1..4 <-> norm i / 4. Out-of-range and NaN clamp.
inline int toSurfaceBoothInput(float n) {
    if (!(n > 0.f)) return 0;            // also NaN
    if (n >= 1.f) return 4;
    return (int)(n * 4.f + 0.5f);
}
inline float surfaceBoothInputNorm(int input) {
    return (float)(input < 0 ? 0 : input > 4 ? 4 : input) / 4.f;
}

// integer from lerp-then-round
inline int toInt(float norm, float lo, float hi) {
    float v = lerp(norm, lo, hi);
    return (int)(v + 0.5f);
}

// NXStrip ranges (from NxStripPlugin.cpp kParams):
inline float toHpFreq(float n)  { return lerp(n, 10.f, 2000.f);  }  // Hz
inline float toHpQ(float n)     { return lerp(n, 0.3f, 4.f);     }
inline float toLpFreq(float n)  { return lerp(n, 20.f, 20000.f); }  // Hz
inline float toLpQ(float n)     { return lerp(n, 0.3f, 4.f);     }
inline float toEqGain(float n)  { return lerp(n, -12.f, 12.f);   }  // dB
inline float toStripGain(float n){ return lerp(n, -60.f, 24.f);  }  // dB
inline float toStripTrim(float n){ return lerp(n, -60.f, 12.f);  }  // dB

// Larsen killer (story 2.2). Ranges frozen by AD-4 once shipped.
inline float toLarsenDepthDb(float n) { return lerp(n, -6.f, -36.f); }   // norm 0 = -6 dB
inline float toLarsenQ(float n)       { return lerp(n, 5.f, 120.f);  }
// Four discrete positions: off / 30 s / 2 min / 10 min. 0 = never release,
// which is the DEFAULT: a notch that releases on its own re-opens the howl.
inline float toLarsenAutoReleaseSec(float n) {
    const int pos = toInt(n, 0.f, 3.f);
    switch (pos) {
    case 1:  return 30.f;
    case 2:  return 120.f;
    case 3:  return 600.f;
    default: return 0.f;
    }
}

// Strip gain as linear multiplier with exact mute at norm == 0.
// norm 0   → 0.0f          (hard mute, -inf dB)
// norm 0.7142857 → 1.0f    (0 dB, the default — (0 dB + 60)/84 = 60/84 ≈ 0.71429)
// norm 1.0 → 10^(24/20) ≈ 15.85f
// This bypasses the -60 dB floor that setGainDb(-60) would leave.
inline float toStripGainLin(float n) {
    if (n <= 0.f) return 0.f;
    return std::pow(10.f, lerp(n, -60.f, 24.f) / 20.f);
}
// Soft saturator for the FX send buses (story-1.3 review).
//
//   y = x / sqrt(1 + x^2)
//
// Odd-symmetric, monotonic, C-infinity, and STRICTLY BOUNDED: |y| < 1 for every
// finite x, which is the whole point — these four channels go straight to the
// codec on OUT 6-9 without passing through the master limiter, so the shaper has
// to guarantee the bound, not merely soften the slope.
//
// NB: an earlier revision used the Padé approximation x*(27+x^2)/(27+9x^2). It is
// a good tanh fit for |x| < 3 but is NOT bounded — it grows as x/9, so a 3.6 send
// sum (4 inputs at 0 dB, measured) still came out at 1.0015 and clipped. The
// regression test caught it. Do not "optimise" back to a polynomial ratio without
// checking the asymptote.
//
// Cost: one multiply-add, one sqrt, one divide. `fsqrt` is a hardware instruction
// on the Cortex-A53, so this is cheaper than libm tanh (~50-100 cycles) at the
// 4 channels x frames per block this runs at. No branch, no table, no allocation.
// Denormal-safe (FTZ armed in render.cpp); the 1.f + x*x term never underflows.
inline float fxSendSat(float x) {
    return x / std::sqrt(1.f + x * x);
}
inline float toSatDrive(float n) { return lerp(n, 1.f, 32.f);    }  // 1..32
// Sat Warmth: 0..1 direct
inline float toSatWarmth(float n){ return n; }

// Subroar GRILL distortion ranges (the chain is GrillDist.hpp, rewritten 2026-10-29).
//   Drive/Diode/Fold: 0..100 (grill sub-component scaling).
//   LPF Freq: 50..250 Hz (sub-focused band limit, at chain start).
//   Emphasis is 0..1 direct (GrillDist scales to dB internally).
inline float toGrillPct(float n)     { return n * 100.f; }
inline float toSubroarLpf(float n)   { return lerp(n, 50.f, 250.f); }

// SampleTower: Speed 0.1..2.0x (linear), LowCut HP 20..1000 Hz (HighPassChain range).
inline float toSamplerSpeed(float n)    { return lerp(n, 0.1f, 2.0f); }
inline float toSamplerLowCutHz(float n) { return lerp(n, 20.f, 1000.f); }

// BigKnob ranges (bigknob-dpf/plugin/ParamInfo.h):
//   Frequency: 40..10000 Hz (linear normalization despite audible log)
inline float toBigKnobFreq(float n) { return lerp(n, 40.f, 10000.f); }
inline float toBigKnobGain(float n) { return lerp(n, -12.f, 12.f);   }  // dB

// Freeverb params: all 0..1 direct pass-through in sushi
// (reverb_processor normalized values ARE the raw values the revmodel accepts)
inline float toFreeverb(float n) { return n; }
inline float toReverbPredelayMs(float n) { return lerp(n, 0.f, 500.f); }  // ms

// Master EQ: each band -12..+12 dB
// Eq13Plugin uses ParameterRanges min=-12, max=+12
inline float toEq13GainDb(float n) { return lerp(n, -12.f, 12.f); }

// Master dynamics (MUST stay in lockstep with the bridge DomainKind ranges in
// sushi_compat.rs to_domain/format_domain).
inline float toMasterLimThreshLin(float n) { return std::pow(10.f, lerp(n, -12.f, 0.f) / 20.f); }
inline float toMasterLimAttackMs(float n)  { return lerp(n, 0.1f, 10.f);  }  // ms
inline float toMasterLimReleaseMs(float n) { return lerp(n, 10.f, 500.f); }  // ms
inline float toMasterClipKneeLin(float n)  { return std::pow(10.f, lerp(n, -12.f, 0.f) / 20.f); }
inline float toMasterClipCeilLin(float n)  { return std::pow(10.f, lerp(n, -3.f, 0.f) / 20.f);  }

// Graindr
inline float toGrainPitch(float n)   { return lerp(n, -12.f, 12.f);  }  // semitones
inline float toGrainFine(float n)    { return lerp(n, -100.f, 100.f);}  // cents
// Grain size: piecewise-linear so the small grains (1–50 ms) get the first 20%
// of the knob and 50–1000 ms the rest. Continuous at n=0.2 (= 50 ms). MUST stay
// in lockstep with DomainKind::GrainSizeMs in the bridge (sushi_compat.rs).
inline float toGrainSize(float n)    {
    return (n <= 0.2f) ? (1.f  + n          * 245.f)      // 1..50 ms   (49/0.2)
                       : (50.f + (n - 0.2f) * 1187.5f);   // 50..1000 ms (950/0.8)
}  // ms
inline float toGrainStretch(float n) { return lerp(n, 1.f, 4.f);     }
inline float toGrainFeedback(float n){ return lerp(n, 0.f, 100.f);   }  // %
inline float toGrainShimmer(float n) { return lerp(n, 0.f, 100.f);   }  // %
inline float toGrainHiCut(float n)   { return lerp(n, 20.f, 22000.f);}  // Hz
inline float toGrainLowCut(float n)  { return lerp(n, 20.f, 2000.f); }  // Hz
inline float toGrainModFreq(float n) { return lerp(n, 0.02f, 10.f);  }  // Hz
inline float toGrainModDepth(float n){ return lerp(n, 0.f, 100.f);   }  // %

// Moses crossover: linear 20..15000 Hz over 0..1
//   (CrossoverGrid: DOMAIN_MIN=20, DOMAIN_MAX=15000, linear normalization)
inline float toMosesXoverHz(float n) { return lerp(n, 20.f, 15000.f); }  // Hz

// Moses per-band params (ranges from MosesPlugin.cpp initParameter):
//   Threshold: -40..0 dB
//   Ratio: 1..16 :1
//   Attack: 0.5..100 ms
//   Release: 1..1100 ms
inline float toMosesThreshDb(float n) { return lerp(n, -40.f, 0.f);    }  // dB
inline float toMosesRatio(float n)    { return lerp(n, 1.f,   16.f);   }  // :1
inline float toMosesAttackMs(float n) { return lerp(n, 0.5f,  100.f);  }  // ms
inline float toMosesReleaseMs(float n){ return lerp(n, 1.f,   1100.f); }  // ms

// Moses per-band bell EQ.
//   Gain: linear -12..+12 dB (norm 0.5 → 0 dB → transparent)
//   Q:    log    0.3..10     (norm 0.2445 → 0.707)
// NOTE: there is deliberately no toMosesEqFreqHz — the freq law depends on the
// CURRENT crossovers, so it lives in MultibandCompressor (which owns them) and
// the engine takes the raw norm. See ParamId::MOSES_BAND1_EQ_FREQ.
inline float toMosesEqGainDb(float n) { return lerp(n, -12.f, 12.f); }              // dB
inline float toMosesEqQ(float n)      { return 0.3f * std::pow(10.f / 0.3f, n); }   // Q

// Master-bus 4-band parametric EQ (MASTER_PEQ_*).
//   Freq: log 20..20000 Hz (norm 0.5 = 632 Hz)
//   Gain: linear -12..+12 dB (norm 0.5 = 0 dB)
//   Q:    log 0.3..10, same law as the old Moses bells
inline float toPeqFreqHz(float n) { return 20.f * std::pow(1000.f, n); }             // Hz
inline float toPeqGainDb(float n) { return lerp(n, -12.f, 12.f); }                   // dB
inline float toPeqQ(float n)      { return 0.3f * std::pow(10.f / 0.3f, n); }        // Q

// Input noise gates (GATE_*_*).
inline float toGateThresholdDb(float n) { return lerp(n, -80.f, 0.f); }                  // dBFS
inline float toGateRangeDb(float n)     { return lerp(n, 0.f, 80.f); }                   // dB
inline float toGateAttackMs(float n)    { return 0.1f * std::pow(500.f, n); }            // 0.1..50 ms
inline float toGateHoldMs(float n)      { return lerp(n, 0.f, 500.f); }                  // ms
inline float toGateReleaseMs(float n)   { return 5.f * std::pow(400.f, n); }             // 5..2000 ms

// Reverb LFO filter (VERB_LFO_*).
inline float toVerbLfoFreqHz(float n)   { return 50.f * std::pow(160.f, n); }            // 50..8000 Hz
inline float toVerbLfoQ(float n)        { return 0.5f * std::pow(20.f, n); }             // 0.5..10
inline float toVerbLfoGainDb(float n)   { return lerp(n, -15.f, 15.f); }                 // dB
inline float toVerbLfoDepthOct(float n) { return lerp(n, 0.f, 4.f); }                    // octaves
inline float toVerbLfoRateHz(float n)   { return 0.05f * std::pow(400.f, n); }           // 0.05..20 Hz

// Dubwize — existing
inline float toDubwizeTime(float n)   { return lerp(n, 1.f, 2000.f); }  // ms
inline float toDubwizeFeedback(float n){ return lerp(n, 0.f, 100.f); }  // %
inline float toDubwizeTapeDrive(float n){ return lerp(n, 0.f, 12.f); }  // dB (log param, linear norm)
inline float toDubwizeTapeComp(float n){ return lerp(n, 0.f, 100.f); }  // %
inline float toDubwizeTapeAge(float n){ return lerp(n, 0.f, 100.f);  }  // %
inline float toDubwizeModRate(float n){ return lerp(n, 0.02f, 10.f); }  // Hz
inline float toDubwizeModDepth(float n){ return lerp(n, 0.f, 100.f); }  // %
inline float toDubwizeNoiseLevel(float n){ return lerp(n, -60.f, 0.f);} // dB

// Dubwize — Echo parity L1 additions
// DubwizeConstants: MIN_TAPE_BIAS=-0.5, MAX_TAPE_BIAS=0.5
inline float toDubwizeTapeBias(float n)  { return lerp(n, -0.5f, 0.5f); }  // -0.5..0.5
// Tape Bias default (DEFAULT_TAPE_BIAS=0.0): norm = (0 - (-0.5)) / 1.0 = 0.5
// ModWave: SIN=0, TRI=1 — integer choice
inline int   toDubwizeModWave(float n)   { return toInt(n, 0.f, 1.f); }    // 0 or 1
// Cross Feed: 0..100 %
inline float toDubwizeCrossFeed(float n) { return lerp(n, 0.f, 100.f); }   // %
// Filter cutoff: DubwizeConstants MIN_FILTER_CUTOFF_FREQ=20, MAX_FILTER_CUTOFF_FREQ=20480
inline float toDubwizeLpfHz(float n)    { return lerp(n, 20.f, 20480.f); } // Hz (lpfCutoff / HighCut)
inline float toDubwizeHpfHz(float n)    { return lerp(n, 20.f, 20480.f); } // Hz (hpfCutoff / LowCut)
// Filter Q: DubwizeConstants MIN_FILTER_Q=0.707, MAX_FILTER_Q=5.0
inline float toDubwizeFilterQ(float n)  { return lerp(n, 0.707f, 5.f); }   // 0.707..5
// Bit Crush: 0..MAX_BITCRUSHER_Q (=2.0) — bcDepth_lin, linear 0..2
inline float toDubwizeBitCrush(float n) { return lerp(n, 0.f, 2.f); }      // 0..2.0 linear
// Stereo Spread: decimStereoSpread_lin, 0..0.5
inline float toDubwizeStereoSpread(float n){ return lerp(n, 0.f, 0.5f); }  // 0..0.5
// Effects Routing: Loop=0, Wet=1, Input=2 — integer choice (3 options)
inline int   toDubwizeRouting(float n)  { return toInt(n, 0.f, 2.f); }     // 0/1/2
// Beat Multiply: 9 choices (0..8 index), stored-only
inline int   toDubwizeBeatMul(float n)  { return toInt(n, 0.f, 8.f); }     // 0..8
// (Ping-pong blend has no engine-units helper: setParam stores norm01 directly as
//  the 0..1 blend weight; the bridge does the 0..100 % display conversion Rust-side.)

// Faceplate LED brightness byte (MeterFrame [3]): 1 + round(254 n^2). The square gives resolution at the
// bottom of the travel (dark club); the floor of 1 keeps the faceplate from ever going black (validated
// by Leo, 2026-11-14). Default n = 0.70711 -> 128, the firmware's former fixed level. Non-finite -> 128.
inline uint8_t ledBrightnessByte(float n) {
    if (!(n == n) || n - n != 0.f) return 128; // NaN or +-inf
    if (n < 0.f) n = 0.f;
    if (n > 1.f) n = 1.f;
    return (uint8_t)(1 + (int)(254.f * n * n + 0.5f));
}

// Faceplate palette colour: norm = rgb24 / 2^24. 2^24 is a power of two and rgb24 < 2^24 fits the float
// mantissa, so both directions are exact. Non-finite -> fallback; clamped to 0..0xFFFFFF.
constexpr uint32_t kLedGreen = 0x00FF00u, kLedAmber = 0xFF6000u, kLedRed = 0xFF0000u,
                   kLedGr = 0xFF6000u, kLedClip = 0xFFFFFFu;
inline constexpr float ledColorNorm(uint32_t rgb) { return (float)(rgb & 0xFFFFFFu) / 16777216.f; }
inline uint32_t ledColorRgb(float n, uint32_t fallback) {
    if (!(n == n) || n - n != 0.f) return fallback & 0xFFFFFFu; // NaN or +-inf
    if (n <= 0.f) return 0u;
    const float v = n * 16777216.f;
    return v >= 16777215.f ? 0xFFFFFFu : (uint32_t)v;
}
// Clip mode: 0 / 0.5 / 1 -> 0 off, 1 top segment, 2 whole bar (= NXS_CLIP_*). Non-finite -> off.
inline uint8_t ledClipMode(float n) {
    if (!(n == n) || n - n != 0.f) return 0;
    return (uint8_t)toInt(n < 0.f ? 0.f : (n > 1.f ? 1.f : n), 0.f, 2.f);
}

} // namespace param_conv
