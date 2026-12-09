// SPDX-License-Identifier: PolyForm-Shield-1.0.0
//! graph_model.rs — Static graph model for the nexus-preamp engine.
//!
//! Originally synthesized from the frozen sushi production config
//! (`bela-project/nexus-preamp-mc.json`, removed from the tree — see git
//! history). `native-preamp/Params.h` is now the authoritative ParamId enum.
//!
//! Provides:
//!   - `GraphModel::build()` — one-time construction at startup.
//!   - `GraphModel::track_infos()` / `processor_infos()` — discovery responses.
//!   - `GraphModel::param_to_engine_id(proc_id, param_id) -> Option<u16>` —
//!     mapping from sushi_rpc (processor_id, parameter_id) pairs to the
//!     `ParamId` u16 used in the native TCP control channel.
//!
//! ## Stable ID scheme
//!
//! Processor ids are assigned in config order starting at 1 (0 is reserved as
//! "not set" in sushi_rpc).  Parameter ids are assigned per-processor starting
//! at 0 in the order they appear in the param table below.
//!
//! ## Sync contract with native-preamp/Params.h
//!
//! The `ENGINE_ID_TABLE` constant at the bottom of this file is a verbatim
//! mirror of `enum class ParamId : uint16_t` in `Params.h`.  Every u16 value
//! MUST match the C++ enum value exactly (sequential from 0).  When Params.h
//! changes, update `ENGINE_ID_TABLE` and the per-processor mappings here.

use std::collections::HashMap;

// ────────────────────────────────────────────────────────────────────────────
// Public data structures
// ────────────────────────────────────────────────────────────────────────────

/// Domain-conversion kind for a parameter.
///
/// Each variant identifies the normalized→domain law mirrored from
/// `native-preamp/Params.h` `param_conv::*` + `send_gain::normToLin`.
/// Display-only: the engine math is authoritative; update this if Params.h
/// changes.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum DomainKind {
    /// Raw normalized 0..1 (no mapping known or not applicable).
    Raw,
    /// Bool: norm > 0.5 → true/ON.  format "ON"/"off".
    Bool,
    /// Send/level gain law: norm=0 → -inf dB (hard mute); otherwise CAPPED
    /// dB = -60 + norm*60.  Range -inf..-60..0 dB (norm 1.0 = 0 dB, no boost).
    /// Mirrors `send_gain::normToLin` (span 60, capped). For the boosting
    /// makeup variant (span 72, +12 dB) see `MakeupGainLaw`. The actual
    /// conversion lives in sushi_compat::{to_domain,send_gain_db}.
    SendGainLaw,
    /// NXStrip Gain: norm=0 → -inf dB (exact mute); else linear -60..+24 dB (span 84).
    /// Mirrors `toStripGainLin` in Params.h (engine uses setGainLin, not setGainDb).
    StripGainDb,
    /// NXStrip Trim: linear -60..+12 dB (span 72).
    /// Mirrors `param_conv::toStripTrim`.
    StripTrimDb,
    /// EQ ±12 dB bands (NXStrip EQ Low/Mid/High + master_eq bands + BigKnob Out Gain):
    /// dB = -12 + norm*24.  Mirrors `param_conv::toEqGain` / `toEq13GainDb` / `toBigKnobGain`.
    EqPm12Db,
    /// HP filter frequency: linear 10..2000 Hz.
    /// Mirrors `param_conv::toHpFreq`.
    HpFreqHz,
    /// HP filter Q: linear 0.3..4.
    /// Mirrors `param_conv::toHpQ`.
    HpQ,
    /// LP filter frequency: linear 20..20000 Hz.
    /// Mirrors `param_conv::toLpFreq`.
    LpFreqHz,
    /// LP filter Q: linear 0.3..4.
    /// Mirrors `param_conv::toLpQ`.
    LpQ,
    /// BigKnob filter frequency: linear 40..10000 Hz.
    /// Mirrors `param_conv::toBigKnobFreq`.
    BigKnobFreqHz,
    /// Moses crossover frequency: linear 20..15000 Hz.
    /// Mirrors `param_conv::toMosesXoverHz`.
    MosesXoverHz,
    /// Moses threshold: linear -40..0 dB.
    /// Mirrors `param_conv::toMosesThreshDb`.
    MosesThreshDb,
    /// Moses ratio: linear 1..16 :1.
    /// Mirrors `param_conv::toMosesRatio`.  format "X.X:1".
    MosesRatio,
    /// Moses attack: linear 0.5..100 ms.
    /// Mirrors `param_conv::toMosesAttackMs`.
    MosesAttackMs,
    /// Moses release: linear 1..1100 ms.
    /// Mirrors `param_conv::toMosesReleaseMs`.
    MosesReleaseMs,
    /// Noise gate threshold: linear -80..0 dBFS.  Mirrors `param_conv::toGateThresholdDb`.
    GateThresholdDb,
    /// Noise gate range (attenuation when closed): linear 0..80 dB.  Mirrors `toGateRangeDb`.
    GateRangeDb,
    /// Noise gate attack: log 0.1..50 ms.  Mirrors `toGateAttackMs`.
    GateAttackMs,
    /// Noise gate hold: linear 0..500 ms.  Mirrors `toGateHoldMs`.
    GateHoldMs,
    /// Noise gate release: log 5..2000 ms.  Mirrors `toGateReleaseMs`.
    GateReleaseMs,
    /// Reverb LFO filter centre: log 50..8000 Hz.  Mirrors `toVerbLfoFreqHz`.
    VerbLfoFreqHz,
    /// Reverb LFO filter Q: log 0.5..10.  Mirrors `toVerbLfoQ`.
    VerbLfoQ,
    /// Reverb LFO filter bell gain: linear -15..+15 dB.  Mirrors `toVerbLfoGainDb`.
    VerbLfoGainDb,
    /// Reverb LFO filter sweep depth: linear 0..4 octaves.  Mirrors `toVerbLfoDepthOct`.
    VerbLfoDepthOct,
    /// Reverb LFO rate: log 0.05..20 Hz.  Mirrors `toVerbLfoRateHz`.
    VerbLfoRateHz,
    /// Parametric EQ centre: log 20..20000 Hz.  hz = 20 * 1000^norm.
    /// Mirrors `param_conv::toPeqFreqHz`.
    PeqFreqHz,
    /// Parametric EQ Q: log 0.3..10.  q = 0.3 * (10/0.3)^norm.
    /// Mirrors `param_conv::toPeqQ` (the old Moses bell law).
    PeqQ,
    /// Sat drive: linear 1..32.
    SatDrive,
    /// Sat warmth: 0..1 direct (Raw but with unit display).
    SatWarmth,
    /// Siren/Graindr/Dubwize percentage: 0..100 % direct (norm*100).
    Pct100,
    /// Graindr pitch shift: linear -12..+12 semitones.
    GrainPitchSt,
    /// Graindr fine tune: linear -100..+100 cents.
    GrainFineCt,
    /// Graindr grain size: linear 1..1000 ms.
    GrainSizeMs,
    /// Graindr stretch: linear 1..4.
    GrainStretch,
    /// Graindr/Dubwize shimmer hi-cut / generic Hz range 20..22000.
    FreqHz20_22k,
    /// Graindr mod freq / Dubwize mod rate: linear 0.02..10 Hz.
    ModFreqHz,
    /// Dubwize time: linear 1..2000 ms.
    DubwizeTimeMs,
    /// Dubwize tape drive: linear 0..12 dB.
    DubwizeTapeDriveDb,
    /// Dubwize noise level: linear -60..0 dB.
    DubwizeNoiseLevelDb,
    /// Freeverb params: 0..1 direct (display as 0..100 %).
    FreeverbDirect,
    /// Dubwize echo filter frequency: linear 20..20480 Hz.
    /// Mirrors `param_conv::toDubwizeFilterFreq` (20 + v01 * 20460).
    DubwizeFilterFreqHz,
    /// Dubwize echo filter Q: linear 0.707..5.
    /// Mirrors `param_conv::toDubwizeFilterQ` (0.707 + v01 * 4.293).
    DubwizeFilterQ,
    /// Dubwize tape bias: bipolar linear −0.5..+0.5 (v01 * 1 − 0.5).
    DubwizeTapeBias,
    /// Subroar valve LPF frequency: linear 50..250 Hz.
    /// Mirrors `param_conv::toSubroarLpf`.
    SubroarLpfHz,
    /// Moses makeup gain law: norm=0 → -inf; else dB = -60 + norm*72
    /// (norm 0.8333 = 0 dB, norm 1.0 = +12 dB boost). Separate from SendGainLaw
    /// which is capped at 0 dB — makeup legitimately boosts.
    MakeupGainLaw,
    /// SampleTower speed: linear 0.1..2.0x. Mirrors `param_conv::toSamplerSpeed`.
    SamplerSpeedX,
    /// SampleTower LowCut HP: linear 20..1000 Hz. Mirrors `toSamplerLowCutHz`.
    SamplerLowCutHz,
    /// Dubwize Effects Routing: enum index 0/1/2 → "Feedback"/"Wet"/"Input".
    /// Index = round(norm*2), matching engine `toDubwizeRouting`.
    DubwizeRouting,
    /// Dubwize Mod Wave: enum index 0/1 → "Sine"/"Triangle".
    /// Index = round(norm), matching engine `toDubwizeModWave`.
    DubwizeModWave,
    /// Graindr output low cut: linear 20..2000 Hz.
    GrainLowCutHz,
    /// Reverb predelay: linear 0..500 ms.
    ReverbPredelayMs,
    /// Dubwize Beat Multiply: 9-choice index → delay-time multiplier (matches the
    /// JUCE `kChoicesBeatMultiply` display). Index = round(norm*8).
    BeatMultiply,
    /// Master limiter threshold: linear -12..0 dBFS. Mirrors `toMasterLimThreshLin`.
    MasterLimThreshDb,
    /// Master limiter attack: linear 0.1..10 ms. Mirrors `toMasterLimAttackMs`.
    MasterLimAttackMs,
    /// Master limiter release: linear 10..500 ms. Mirrors `toMasterLimReleaseMs`.
    MasterLimReleaseMs,
    /// Master soft-clip knee: linear -12..0 dBFS. Mirrors `toMasterClipKneeLin`.
    MasterClipKneeDb,
    /// Master soft-clip ceiling: linear -3..0 dBFS. Mirrors `toMasterClipCeilLin`.
    MasterClipCeilDb,
    /// Larsen killer max notch depth: linear -6..-36 dB. Mirrors
    /// `param_conv::toLarsenDepthDb`. Note the law DESCENDS (norm 0 = -6 dB, the
    /// shallowest notch; norm 1 = -36 dB, the deepest) — `lerp` handles lo > hi,
    /// but do not "fix" the argument order to look ascending.
    LarsenDepthDb,
    /// Larsen killer notch Q: linear 5..120. Mirrors `param_conv::toLarsenQ`.
    LarsenNotchQ,
    /// Larsen killer auto-release: 4 discrete positions → off / 30 s / 2 min / 10 min.
    /// Index = round(norm*3), matching engine `toLarsenAutoReleaseSec`.
    /// A per-param enum variant, the same shape as DubwizeRouting / DubwizeModWave /
    /// BeatMultiply — this codebase carries one variant per enumerated law because
    /// each owns its own label table.
    LarsenAutoRelease,
}

/// A single controllable parameter within a processor.
#[derive(Debug, Clone)]
pub struct ParamInfo {
    /// Stable sushi_rpc parameter_id (per-processor, starts at 0).
    pub id: i32,
    /// Display name as the webapp addresses it (matches sushi initial_state key).
    pub name: String,
    /// Human-readable label (same as name for now; can diverge).
    pub label: String,
    /// Unit string (empty for dimensionless / normalized params).
    pub unit: String,
    /// Default normalized value (0..1) from the config initial_state.
    pub default_norm: f32,
    /// Engine ParamId u16 from native-preamp/Params.h; None for params that
    /// are sushi-internal only (sends gain, freeverb, etc.) and have no native
    /// engine counterpart yet.
    pub engine_id: Option<u16>,
    /// Domain-conversion kind: drives `to_domain()` and `format_domain()` in
    /// `sushi_compat.rs`.  Mirrors the engine's normalized→unit conversion.
    pub domain_kind: DomainKind,
}

/// A processor (plugin instance) in the graph.
#[derive(Debug, Clone)]
pub struct ProcInfo {
    /// Stable sushi_rpc processor id (global, starts at 1).
    pub id: i32,
    /// Processor instance name (matches the `name` key in the sushi config).
    pub name: String,
    /// Display label (same as name for now).
    pub label: String,
    /// Parameters exposed to the webapp.
    pub params: Vec<ParamInfo>,
}

/// A track (parallel signal path) containing ordered processor instances.
#[derive(Debug, Clone)]
pub struct TrackInfo {
    /// Stable sushi_rpc track id (starts at 1, distinct namespace from procs).
    pub id: i32,
    /// Track name from the sushi config.
    pub name: String,
    /// Ordered list of processor ids on this track.
    pub processor_ids: Vec<i32>,
}

/// Top-level singleton built once at startup.
pub struct GraphModel {
    pub tracks: Vec<TrackInfo>,
    /// All processors, keyed in id order.
    pub processors: Vec<ProcInfo>,
    /// Fast lookup: (processor_id, parameter_id) → engine ParamId u16.
    lookup: HashMap<(i32, i32), u16>,
    /// Reverse lookup: engine ParamId u16 → (processor_id, parameter_id).
    reverse_lookup: HashMap<u16, (i32, i32)>,
    /// Fast lookup: processor name → processor id.
    proc_by_name: HashMap<String, i32>,
    /// Fast lookup: (processor_id, parameter_id) → DomainKind.
    domain_lookup: HashMap<(i32, i32), DomainKind>,
}

impl GraphModel {
    /// Build the static model.  Called once at startup; never fails.
    pub fn build() -> Self {
        let (tracks, processors) = build_graph();
        let mut lookup = HashMap::new();
        let mut reverse_lookup = HashMap::new();
        let mut domain_lookup = HashMap::new();
        for proc in &processors {
            for param in &proc.params {
                if let Some(eid) = param.engine_id {
                    lookup.insert((proc.id, param.id), eid);
                    reverse_lookup.insert(eid, (proc.id, param.id));
                }
                domain_lookup.insert((proc.id, param.id), param.domain_kind);
            }
        }
        let proc_by_name = processors
            .iter()
            .map(|p| (p.name.clone(), p.id))
            .collect();
        GraphModel { tracks, processors, lookup, reverse_lookup, proc_by_name, domain_lookup }
    }

    /// Map (processor_id, parameter_id) → native-preamp ParamId u16.
    /// Returns None for sushi-internal-only params or unknown ids.
    pub fn param_to_engine_id(&self, processor_id: i32, parameter_id: i32) -> Option<u16> {
        self.lookup.get(&(processor_id, parameter_id)).copied()
    }

    /// Reverse map: native-preamp ParamId u16 → (processor_id, parameter_id).
    /// Returns None for engine ids that are not represented in the GraphModel
    /// (e.g., params that were added to Params.h but not yet wired into the
    /// bridge graph, or out-of-range ids sent by an old engine build).
    pub fn engine_id_to_param(&self, engine_id: u16) -> Option<(i32, i32)> {
        self.reverse_lookup.get(&engine_id).copied()
    }

    /// Processor id by instance name (useful for Test 4 service impls).
    pub fn proc_id_by_name(&self, name: &str) -> Option<i32> {
        self.proc_by_name.get(name).copied()
    }

    /// `GET /api/midi/params` body: one `{name, processor, parameter}` per graph param that has an engine
    /// id (`name` = the lowercased ParamId, the `midi-map.json` target; `processor`/`parameter` = the
    /// names the webapp addresses it by, so a control on screen finds its MIDI target), then one
    /// `{name, processor: null, parameter: null}` per ParamId with no control in the graph. A ParamId
    /// shown by two graph params appears twice, once per control.
    pub fn midi_targets_json(&self) -> String {
        let name_of = |id: u16| engine_id::NAMES.get(id as usize).map(|(n, _)| *n);
        let mut out = Vec::new();
        for proc in &self.processors {
            for param in &proc.params {
                if let Some(name) = param.engine_id.and_then(name_of) {
                    out.push(serde_json::json!({
                        "name": name, "processor": proc.name, "parameter": param.name,
                    }));
                }
            }
        }
        for (name, id) in engine_id::NAMES.iter() {
            if !self.reverse_lookup.contains_key(id) {
                out.push(serde_json::json!({"name": name, "processor": null, "parameter": null}));
            }
        }
        serde_json::Value::Array(out).to_string()
    }

    /// DomainKind for (processor_id, parameter_id).  Returns Raw for unknown ids.
    pub fn domain_kind(&self, processor_id: i32, parameter_id: i32) -> DomainKind {
        self.domain_lookup
            .get(&(processor_id, parameter_id))
            .copied()
            .unwrap_or(DomainKind::Raw)
    }
}

// ────────────────────────────────────────────────────────────────────────────
// engine_id — raw u16 ParamId discriminants, GENERATED at compile time by
// build.rs from native-preamp/Params.h (-> OUT_DIR/engine_param_ids.rs).
//
// *** SINGLE SOURCE OF TRUTH: the C++ `enum class ParamId` IS the contract. ***
// This module is regenerated whenever Params.h changes (cargo:rerun-if-changed),
// so it can never drift from the engine — the desync that swapped the
// Moses / Dubwize-echo id blocks (and muted/mis-routed params) cannot recur.
// ────────────────────────────────────────────────────────────────────────────
#[allow(dead_code)]
pub mod engine_id {
    include!(concat!(env!("OUT_DIR"), "/engine_param_ids.rs"));
}

// ────────────────────────────────────────────────────────────────────────────
// Graph construction
// ────────────────────────────────────────────────────────────────────────────

/// Convenience: build a ParamInfo for a param that maps to an engine id.
fn p(id: i32, name: &str, unit: &str, default_norm: f32, engine_id: u16) -> ParamInfo {
    p_dk(id, name, unit, default_norm, engine_id, DomainKind::Raw)
}

/// Convenience: build a ParamInfo for a param that maps to an engine id, with a domain kind.
fn p_dk(id: i32, name: &str, unit: &str, default_norm: f32, engine_id: u16, domain_kind: DomainKind) -> ParamInfo {
    ParamInfo {
        id,
        name: name.to_string(),
        label: name.to_string(),
        unit: unit.to_string(),
        default_norm,
        engine_id: Some(engine_id),
        domain_kind,
    }
}

/// Convenience: build a ParamInfo for a sushi-internal param (no engine id).
fn p_internal(id: i32, name: &str, unit: &str, default_norm: f32) -> ParamInfo {
    p_internal_dk(id, name, unit, default_norm, DomainKind::Raw)
}

/// Convenience: build a ParamInfo for a sushi-internal param with a domain kind.
fn p_internal_dk(id: i32, name: &str, unit: &str, default_norm: f32, domain_kind: DomainKind) -> ParamInfo {
    ParamInfo {
        id,
        name: name.to_string(),
        label: name.to_string(),
        unit: unit.to_string(),
        default_norm,
        engine_id: None,
        domain_kind,
    }
}

/// NXStrip full param set (all sections).  Strip letter selects engine id base.
/// `offset` = first ParamId for this strip (0, 15, 30, 45 for A/B/C/D).
fn nxstrip_params_full(offset: u16, initial: &[(&str, f32)]) -> Vec<ParamInfo> {
    // Default table: param name → (unit, default_norm, domain_kind)
    let defs: &[(&str, &str, f32, DomainKind)] = &[
        ("HP On",      "",   0.0,       DomainKind::Bool),
        ("HP Freq",    "Hz", 0.0,       DomainKind::HpFreqHz),
        ("HP Q",       "",   0.0,       DomainKind::HpQ),
        ("LP On",      "",   0.0,       DomainKind::Bool),
        ("LP Freq",    "Hz", 1.0,       DomainKind::LpFreqHz),
        ("LP Q",       "",   0.0,       DomainKind::LpQ),
        ("EQ On",      "",   0.0,       DomainKind::Bool),
        ("EQ Low",     "dB", 0.5,       DomainKind::EqPm12Db),
        ("EQ Mid",     "dB", 0.5,       DomainKind::EqPm12Db),
        ("EQ High",    "dB", 0.5,       DomainKind::EqPm12Db),
        ("Gain",       "dB", 0.7142857, DomainKind::StripGainDb), // 0 dB normalized for -60..+24
        ("Trim",       "dB", 0.8333333, DomainKind::StripTrimDb), // 0 dB normalized for -60..+12
        ("Sat On",     "",   0.0,       DomainKind::Bool),
        ("Sat Drive",  "",   0.0,       DomainKind::SatDrive),
        ("Sat Warmth", "",   0.0,       DomainKind::SatWarmth),
    ];
    let init_map: std::collections::HashMap<&str, f32> = initial.iter().copied().collect();
    defs.iter().enumerate().map(|(i, (name, unit, default, kind))| {
        let default_norm = init_map.get(name).copied().unwrap_or(*default);
        ParamInfo {
            id: i as i32,
            name: name.to_string(),
            label: name.to_string(),
            unit: unit.to_string(),
            default_norm,
            engine_id: Some(offset + i as u16),
            domain_kind: *kind,
        }
    }).collect()
}

/// NXStrip minimal: only the params actually used (saves param_count bloat
/// for processors where only a subset is in initial_state / controlled).
/// Params are listed in the order they appear in Params.h for this processor.
fn build_graph() -> (Vec<TrackInfo>, Vec<ProcInfo>) {
    use engine_id as E;

    // ── Processor id counter (starts at 1) ──────────────────────────────────
    let mut next_proc_id = 1i32;
    let mut procs: Vec<ProcInfo> = Vec::new();

    // Macro-like helper: push a processor and return its id.
    macro_rules! proc {
        ($name:expr, $params:expr) => {{
            let id = next_proc_id;
            next_proc_id += 1;
            procs.push(ProcInfo {
                id,
                name: $name.to_string(),
                label: $name.to_string(),
                params: $params,
            });
            id
        }};
    }

    // ── Track: input_a ───────────────────────────────────────────────────────
    // input_strip: NXStrip full (EQ On/Low/Mid/High + Gain active; HP/LP/Sat off by default)
    let input_strip_id = proc!("input_strip", nxstrip_params_full(0, &[
        ("EQ On", 1.0), ("EQ Low", 0.5), ("EQ Mid", 0.5), ("EQ High", 0.5),
        ("Gain", 0.0),  // norm 0 = -60 dB  (config says 0.0 for Gain)
    ]));

    // sends_a: gain_1..8
    let sends_a_id = proc!("sends_a", vec![
        p_dk(0, "gain_1", "dB", 0.0,       E::SENDS_A_G1, DomainKind::SendGainLaw),
        p_dk(1, "gain_2", "dB", 0.0,       E::SENDS_A_G2, DomainKind::SendGainLaw),
        p_dk(2, "gain_3", "dB", 0.0,       E::SENDS_A_G3, DomainKind::SendGainLaw),
        p_dk(3, "gain_4", "dB", 0.0,       E::SENDS_A_G4, DomainKind::SendGainLaw),
        p_dk(4, "gain_5", "dB", 1.0, E::SENDS_A_G5, DomainKind::SendGainLaw),
        p_dk(5, "gain_6", "dB", 0.0,       E::SENDS_A_G6, DomainKind::SendGainLaw),
        p_dk(6, "gain_7", "dB", 0.0,       E::SENDS_A_G7, DomainKind::SendGainLaw),
        p_dk(7, "gain_8", "dB", 0.0,       E::SENDS_A_G8, DomainKind::SendGainLaw),
    ]);

    // ── Track: input_b ───────────────────────────────────────────────────────
    let input_strip_b_id = proc!("input_strip_b", nxstrip_params_full(E::STRIP_B_HP_ON, &[
        ("EQ On", 1.0), ("EQ Low", 0.5), ("EQ Mid", 0.5), ("EQ High", 0.5),
        ("Gain", 0.0),
    ]));
    let sends_b_id = proc!("sends_b", vec![
        p_dk(0, "gain_1", "dB", 0.0,       E::SENDS_B_G1, DomainKind::SendGainLaw),
        p_dk(1, "gain_2", "dB", 0.0,       E::SENDS_B_G2, DomainKind::SendGainLaw),
        p_dk(2, "gain_3", "dB", 0.0,       E::SENDS_B_G3, DomainKind::SendGainLaw),
        p_dk(3, "gain_4", "dB", 0.0,       E::SENDS_B_G4, DomainKind::SendGainLaw),
        p_dk(4, "gain_5", "dB", 1.0, E::SENDS_B_G5, DomainKind::SendGainLaw),
        p_dk(5, "gain_6", "dB", 0.0,       E::SENDS_B_G6, DomainKind::SendGainLaw),
        p_dk(6, "gain_7", "dB", 0.0,       E::SENDS_B_G7, DomainKind::SendGainLaw),
        p_dk(7, "gain_8", "dB", 0.0,       E::SENDS_B_G8, DomainKind::SendGainLaw),
    ]);

    // ── Track: input_c ───────────────────────────────────────────────────────
    let input_strip_c_id = proc!("input_strip_c", nxstrip_params_full(E::STRIP_C_HP_ON, &[
        ("EQ On", 1.0), ("EQ Low", 0.5), ("EQ Mid", 0.5), ("EQ High", 0.5),
        ("Gain", 0.0),
    ]));
    let sends_c_id = proc!("sends_c", vec![
        p_dk(0, "gain_1", "dB", 0.0,       E::SENDS_C_G1, DomainKind::SendGainLaw),
        p_dk(1, "gain_2", "dB", 0.0,       E::SENDS_C_G2, DomainKind::SendGainLaw),
        p_dk(2, "gain_3", "dB", 0.0,       E::SENDS_C_G3, DomainKind::SendGainLaw),
        p_dk(3, "gain_4", "dB", 0.0,       E::SENDS_C_G4, DomainKind::SendGainLaw),
        p_dk(4, "gain_5", "dB", 1.0, E::SENDS_C_G5, DomainKind::SendGainLaw),
        p_dk(5, "gain_6", "dB", 0.0,       E::SENDS_C_G6, DomainKind::SendGainLaw),
        p_dk(6, "gain_7", "dB", 0.0,       E::SENDS_C_G7, DomainKind::SendGainLaw),
        p_dk(7, "gain_8", "dB", 0.0,       E::SENDS_C_G8, DomainKind::SendGainLaw),
    ]);

    // ── Track: input_d ───────────────────────────────────────────────────────
    let input_strip_d_id = proc!("input_strip_d", nxstrip_params_full(E::STRIP_D_HP_ON, &[
        ("EQ On", 1.0), ("EQ Low", 0.5), ("EQ Mid", 0.5), ("EQ High", 0.5),
        ("Gain", 0.0),
    ]));
    let sends_d_id = proc!("sends_d", vec![
        p_dk(0, "gain_1", "dB", 0.0,       E::SENDS_D_G1, DomainKind::SendGainLaw),
        p_dk(1, "gain_2", "dB", 0.0,       E::SENDS_D_G2, DomainKind::SendGainLaw),
        p_dk(2, "gain_3", "dB", 0.0,       E::SENDS_D_G3, DomainKind::SendGainLaw),
        p_dk(3, "gain_4", "dB", 0.0,       E::SENDS_D_G4, DomainKind::SendGainLaw),
        p_dk(4, "gain_5", "dB", 1.0, E::SENDS_D_G5, DomainKind::SendGainLaw),
        p_dk(5, "gain_6", "dB", 0.0,       E::SENDS_D_G6, DomainKind::SendGainLaw),
        p_dk(6, "gain_7", "dB", 0.0,       E::SENDS_D_G7, DomainKind::SendGainLaw),
        p_dk(7, "gain_8", "dB", 0.0,       E::SENDS_D_G8, DomainKind::SendGainLaw),
    ]);

    // ── Track: fxA_bus (sushi-internal return, no params exposed) ────────────
    let fxa_bus_return_id = proc!("fxA_bus_return", vec![
        p_internal_dk(0, "gain", "dB", 1.0, DomainKind::SendGainLaw),
    ]);

    // ── Track: fxB_bus ───────────────────────────────────────────────────────
    let fxb_bus_return_id = proc!("fxB_bus_return", vec![
        p_internal_dk(0, "gain", "dB", 1.0, DomainKind::SendGainLaw),
    ]);

    // ── Track: filter ────────────────────────────────────────────────────────
    let filter_return_id = proc!("filter_return", vec![
        p_internal_dk(0, "gain", "dB", 1.0, DomainKind::SendGainLaw),
    ]);
    let bigknob_id = proc!("bigknob", vec![
        p_dk(0, "Frequency",   "Hz", 0.0, E::BIGKNOB_FREQ,      DomainKind::BigKnobFreqHz),
        p_dk(1, "Resonance",   "",   0.0, E::BIGKNOB_RESO,      DomainKind::Raw),
        p_dk(2, "Filter Mode", "",   0.0, E::BIGKNOB_RESO_MODE, DomainKind::Bool),
        p_dk(3, "Color",       "",   0.0, E::BIGKNOB_COLOR,     DomainKind::Raw),
        p_dk(4, "Out Gain",    "dB", 0.5, E::BIGKNOB_GAIN,      DomainKind::EqPm12Db),
        // Punch All: an engine-side OVERRIDE of the four per-input punch switches (2026-11-30).
        p_dk(5, "Punch All",   "",   0.0, E::PUNCH_ALL,         DomainKind::Bool),
    ]);
    let filter_send_id = proc!("filter_send", vec![
        p_internal_dk(0, "gain", "dB", 1.0, DomainKind::SendGainLaw),
    ]);

    // ── Track: moses ─────────────────────────────────────────────────────────
    let moses_return_id = proc!("moses_return", vec![
        p_internal_dk(0, "gain", "dB", 1.0, DomainKind::SendGainLaw),
    ]);
    let moses_id = proc!("Moses", vec![
        // ── Makeup gains (parameter_ids 0..3) — engine ids 212..215 ──────────
        p_dk(0, "Band 1 Makeup", "dB", 0.8333333, E::MOSES_BAND1_MAKEUP, DomainKind::MakeupGainLaw),
        p_dk(1, "Band 2 Makeup", "dB", 0.8333333, E::MOSES_BAND2_MAKEUP, DomainKind::MakeupGainLaw),
        p_dk(2, "Band 3 Makeup", "dB", 0.8333333, E::MOSES_BAND3_MAKEUP, DomainKind::MakeupGainLaw),
        p_dk(3, "Band 4 Makeup", "dB", 0.8333333, E::MOSES_BAND4_MAKEUP, DomainKind::MakeupGainLaw),
        // ── Kill toggles (parameter_ids 4..7) — engine ids 216..219 ──────────
        // bool: 0.0 = pass-through, 1.0 = kill (mute) that band.
        p_dk(4, "Band 1 Kill", "", 0.0, E::MOSES_BAND1_KILL, DomainKind::Bool),
        p_dk(5, "Band 2 Kill", "", 0.0, E::MOSES_BAND2_KILL, DomainKind::Bool),
        p_dk(6, "Band 3 Kill", "", 0.0, E::MOSES_BAND3_KILL, DomainKind::Bool),
        p_dk(7, "Band 4 Kill", "", 0.0, E::MOSES_BAND4_KILL, DomainKind::Bool),
        // ── Crossover frequencies (parameter_ids 8..10) — engine ids 220..222 ─
        // Linear 20..15000 Hz; norm = (hz - 20) / 14980.
        // Defaults: A=250 Hz → 0.015354, B=75 Hz → 0.003672, C=5000 Hz → 0.332443
        p_dk( 8, "Crossover A", "Hz", 0.015354, E::MOSES_XOVER_A, DomainKind::MosesXoverHz),
        p_dk( 9, "Crossover B", "Hz", 0.003672, E::MOSES_XOVER_B, DomainKind::MosesXoverHz),
        p_dk(10, "Crossover C", "Hz", 0.332443, E::MOSES_XOVER_C, DomainKind::MosesXoverHz),
        // ── Threshold (parameter_ids 11..14) — engine ids 223..226 ───────────
        // Range: -40..0 dB; norm 0 = -40 dB, norm 1 = 0 dB.
        // Default: -20 dB → norm = 0.5
        p_dk(11, "Band 1 Threshold", "dB", 0.5, E::MOSES_BAND1_THRESHOLD, DomainKind::MosesThreshDb),
        p_dk(12, "Band 2 Threshold", "dB", 0.5, E::MOSES_BAND2_THRESHOLD, DomainKind::MosesThreshDb),
        p_dk(13, "Band 3 Threshold", "dB", 0.5, E::MOSES_BAND3_THRESHOLD, DomainKind::MosesThreshDb),
        p_dk(14, "Band 4 Threshold", "dB", 0.5, E::MOSES_BAND4_THRESHOLD, DomainKind::MosesThreshDb),
        // ── Ratio (parameter_ids 15..18) — engine ids 227..230 ───────────────
        // Range: 1..16 :1; norm 0 = 1:1, norm 1 = 16:1.
        // Default: 4:1 → norm = (4-1)/(16-1) = 3/15 = 0.2
        p_dk(15, "Band 1 Ratio", ":1", 0.2, E::MOSES_BAND1_RATIO, DomainKind::MosesRatio),
        p_dk(16, "Band 2 Ratio", ":1", 0.2, E::MOSES_BAND2_RATIO, DomainKind::MosesRatio),
        p_dk(17, "Band 3 Ratio", ":1", 0.2, E::MOSES_BAND3_RATIO, DomainKind::MosesRatio),
        p_dk(18, "Band 4 Ratio", ":1", 0.2, E::MOSES_BAND4_RATIO, DomainKind::MosesRatio),
        // ── Attack (parameter_ids 19..22) — engine ids 231..234 ──────────────
        // Range: 0.5..100 ms; norm = (ms - 0.5) / 99.5.
        // Default: 10 ms → norm = 9.5/99.5 ≈ 0.09548
        p_dk(19, "Band 1 Attack", "ms", 0.09548, E::MOSES_BAND1_ATTACK, DomainKind::MosesAttackMs),
        p_dk(20, "Band 2 Attack", "ms", 0.09548, E::MOSES_BAND2_ATTACK, DomainKind::MosesAttackMs),
        p_dk(21, "Band 3 Attack", "ms", 0.09548, E::MOSES_BAND3_ATTACK, DomainKind::MosesAttackMs),
        p_dk(22, "Band 4 Attack", "ms", 0.09548, E::MOSES_BAND4_ATTACK, DomainKind::MosesAttackMs),
        // ── Release (parameter_ids 23..26) — engine ids 235..238 ─────────────
        // Range: 1..1100 ms; norm = (ms - 1) / 1099.
        // Default: 100 ms → norm = 99/1099 ≈ 0.09008
        p_dk(23, "Band 1 Release", "ms", 0.09008, E::MOSES_BAND1_RELEASE, DomainKind::MosesReleaseMs),
        p_dk(24, "Band 2 Release", "ms", 0.09008, E::MOSES_BAND2_RELEASE, DomainKind::MosesReleaseMs),
        p_dk(25, "Band 3 Release", "ms", 0.09008, E::MOSES_BAND3_RELEASE, DomainKind::MosesReleaseMs),
        p_dk(26, "Band 4 Release", "ms", 0.09008, E::MOSES_BAND4_RELEASE, DomainKind::MosesReleaseMs),
        // ── Bypass (parameter_id 27) — engine id MOSES_BYPASS ────────────────
        // bool: 0.0 = Moses active, 1.0 = multiband stage skipped (dry passes
        // straight through). A/B tool — Moses is transparent at default settings.
        p_dk(27, "Bypass", "", 0.0, E::MOSES_BYPASS, DomainKind::Bool),
        // parameter_ids 28..39 were the per-band bell EQ: it left the bands on 2026-11-30 to
        // become the master-bus "parametric_eq" processor (MOSES_BAND*_EQ_* are ignored by the
        // engine now). Do not reuse those ids here.
    ]);

    // ── Track: sampler ───────────────────────────────────────────────────────
    // SampleTower params are not in Params.h (managed via file API, not engine).
    let sampletower_id = proc!("SampleTower", vec![
        p_dk(0, "Speed",       "x",  0.47368, E::SAMPLER_SPEED,       DomainKind::SamplerSpeedX),
        p_dk(1, "LowCut Freq", "Hz", 0.010204, E::SAMPLER_LOWCUT_FREQ, DomainKind::SamplerLowCutHz),
        p_dk(2, "Gain",        "dB", 1.0,     E::SAMPLER_GAIN,        DomainKind::SendGainLaw),
    ]);
    let sampler_gain_id = proc!("sampler_gain", vec![
        p_internal_dk(0, "gain", "dB", 1.0, DomainKind::SendGainLaw),
    ]);
    let sampler_echo_send_id = proc!("sampler_echo_send", vec![
        p_dk(0, "gain", "dB", 0.0, E::SAMPLER_ECHO_SEND, DomainKind::SendGainLaw),
    ]);
    let sampler_verb_send_id = proc!("sampler_verb_send", vec![
        p_dk(0, "gain", "dB", 0.0, E::SAMPLER_VERB_SEND, DomainKind::SendGainLaw),
    ]);
    let sampler_grain_send_id = proc!("sampler_grain_send", vec![
        p_dk(0, "gain", "dB", 0.0, E::SAMPLER_GRAIN_SEND, DomainKind::SendGainLaw),
    ]);

    // ── Track: siren ─────────────────────────────────────────────────────────
    let siren_dsp_id = proc!("siren_dsp", vec![
        p_dk(0,  "Tone",         "",   0.0, E::SIREN_TONE,      DomainKind::Raw),
        p_dk(1,  "Mode",         "",   0.0, E::SIREN_MODE,      DomainKind::Raw),
        p_dk(2,  "Speed",        "",   0.0, E::SIREN_SPEED,     DomainKind::Raw),
        p_dk(3,  "Volume",       "%",  0.5, E::SIREN_VOLUME,    DomainKind::Pct100),
        p_dk(4,  "Tone Button",  "",   0.0, E::SIREN_TONE_BTN,  DomainKind::Bool),
        p_dk(5,  "Siren Button", "",   0.0, E::SIREN_SIREN_BTN, DomainKind::Bool),
        p_dk(6,  "Trigger",      "",   0.0, E::SIREN_TRIGGER,   DomainKind::Bool),
        p_dk(7,  "Hold",         "",   0.0, E::SIREN_HOLD,      DomainKind::Bool),
    ]);
    let siren_echo_send_id = proc!("siren_echo_send", vec![
        p_dk(0, "gain", "dB", 0.0, E::SIREN_ECHO_SEND, DomainKind::SendGainLaw),
    ]);
    let siren_verb_send_id = proc!("siren_verb_send", vec![
        p_dk(0, "gain", "dB", 0.0, E::SIREN_VERB_SEND, DomainKind::SendGainLaw),
    ]);
    let siren_grain_send_id = proc!("siren_grain_send", vec![
        p_dk(0, "gain", "dB", 0.0, E::SIREN_GRAIN_SEND, DomainKind::SendGainLaw),
    ]);

    // ── Track: echo ──────────────────────────────────────────────────────────
    let echo_return_id = proc!("echo_return", vec![
        p_internal_dk(0, "gain", "dB", 1.0, DomainKind::SendGainLaw),
    ]);
    let dubwize_id = proc!("dubwize", vec![
        // ── Original 12 params (parameter_ids 0..11, engine ids 180..191) ────────
        p_dk(0,  "Mix",           "%",  0.0,       E::DUBWIZE_MIX,          DomainKind::Pct100),
        p_dk(1,  "Time",          "ms", 0.0,       E::DUBWIZE_TIME,         DomainKind::DubwizeTimeMs),
        p_dk(2,  "Feedback",      "%",  0.0,       E::DUBWIZE_FEEDBACK,     DomainKind::Pct100),
        p_dk(3,  "Tone Type",     "",   0.0,       E::DUBWIZE_TONE_TYPE,    DomainKind::Raw),
        p_dk(4,  "Tape Drive",    "dB", 0.0,       E::DUBWIZE_TAPE_DRIVE,   DomainKind::DubwizeTapeDriveDb),
        p_dk(5,  "Tape Comp",     "%",  0.0,       E::DUBWIZE_TAPE_COMP,    DomainKind::Pct100),
        p_dk(6,  "Tape Age",      "%",  0.0,       E::DUBWIZE_TAPE_AGE,     DomainKind::Pct100),
        p_dk(7,  "Mod Rate",      "Hz", 0.0,       E::DUBWIZE_MOD_RATE,     DomainKind::ModFreqHz),
        p_dk(8,  "Mod Depth",     "%",  0.0,       E::DUBWIZE_MOD_DEPTH,    DomainKind::Pct100),
        p_dk(9,  "Mod Enabled",   "",   0.0,       E::DUBWIZE_MOD_ENABLED,  DomainKind::Bool),
        p_dk(10, "Noise Level",   "dB", 0.0,       E::DUBWIZE_NOISE_LEVEL,  DomainKind::DubwizeNoiseLevelDb),
        p_dk(11, "Noise Enabled", "",   0.0,       E::DUBWIZE_NOISE_ENABLED,DomainKind::Bool),
        // ── Layer-2 echo parity params (parameter_ids 12..31, engine ids 192..211) ─
        // Names MUST match webapp/frontend EchoContents.tsx + EchoDelayLed.tsx exactly.
        // 192 – Tape Bias: bipolar −0.5..+0.5; default neutral = 0.5 (midpoint)
        p_dk(12, "Tape Bias",         "",   0.5, E::DUBWIZE_TAPE_BIAS,        DomainKind::DubwizeTapeBias),
        // 193 – Mod Wave: enum Sine=0 / Triangle=1; default Sin
        p_dk(13, "Mod Wave",          "",   0.0, E::DUBWIZE_MOD_WAVE,         DomainKind::DubwizeModWave),
        // 194 – Cross Feed: 0..100%; default 0 (off)
        p_dk(14, "Cross Feed",        "%",  0.0, E::DUBWIZE_CROSS_FEED,       DomainKind::Pct100),
        // 195 – Time 2: linear 1..2000 ms; default 0 (= 1 ms minimum)
        p_dk(15, "Time 2",            "ms", 0.0, E::DUBWIZE_TIME2,            DomainKind::DubwizeTimeMs),
        // 196 – Time Link: bool; default 0 (unlinked — each line independent)
        p_dk(16, "Time Link",         "",   0.0, E::DUBWIZE_TIME_LINK,        DomainKind::Bool),
        // 197 – Hold: bool/trigger; default 0 (off)
        p_dk(17, "Hold",              "",   0.0, E::DUBWIZE_HOLD,             DomainKind::Bool),
        // 198 – Delay Enabled: bool; default 1.0 (ON — delay is active by default)
        p_dk(18, "Delay Enabled",     "",   1.0, E::DUBWIZE_DELAY_ENABLED,    DomainKind::Bool),
        // 199 – Beat Multiply: enum 0..8 (9 choices); default index 5 (×1) → norm = 5/8
        p_dk(19, "Beat Multiply",     "",   0.625, E::DUBWIZE_BEAT_MULTIPLY,  DomainKind::BeatMultiply),
        // 200 – Tap Tempo Enabled: bool; default 0 (off)
        p_dk(20, "Tap Tempo Enabled", "",   0.0, E::DUBWIZE_TAP_TEMPO_ENABLED,      DomainKind::Bool),
        // 201 – Tap Tempo Button: bool/trigger (momentary); default 0
        p_dk(21, "Tap Tempo Button",  "",   0.0, E::DUBWIZE_TAP_TEMPO_BUTTON,       DomainKind::Bool),
        // 202 – Tap Interval: linear 1..2000 ms; default 0 (= 1 ms — not yet tapped)
        p_dk(22, "Tap Interval",      "ms", 0.0, E::DUBWIZE_TAP_INTERVAL,     DomainKind::DubwizeTimeMs),
        // 203 – Tap Time Snapshot: linear 1..2000 ms; default 0
        p_dk(23, "Tap Time Snapshot", "ms", 0.0, E::DUBWIZE_TAP_TIME_SNAPSHOT,     DomainKind::DubwizeTimeMs),
        // 204 – HighCut Freq: linear 20..20480 Hz; default 1.0 (wide open = 20480 Hz)
        p_dk(24, "HighCut Freq",      "Hz", 1.0, E::DUBWIZE_HIGHCUT_FREQ,     DomainKind::DubwizeFilterFreqHz),
        // 205 – HighCut Res: linear 0.707..5; default 0 (= Q 0.707 = Butterworth)
        p_dk(25, "HighCut Res",       "",   0.0, E::DUBWIZE_HIGHCUT_Q,      DomainKind::DubwizeFilterQ),
        // 206 – LowCut Freq: linear 20..20480 Hz; default 0 (= 20 Hz = off / pass-through)
        p_dk(26, "LowCut Freq",       "Hz", 0.0, E::DUBWIZE_LOWCUT_FREQ,      DomainKind::DubwizeFilterFreqHz),
        // 207 – LowCut Res: linear 0.707..5; default 0
        p_dk(27, "LowCut Res",        "",   0.0, E::DUBWIZE_LOWCUT_Q,       DomainKind::DubwizeFilterQ),
        // 208 – Filtering Enabled: bool; hardwired on (engine default true). Fallback 1.0.
        p_dk(28, "Filtering Enabled", "",   1.0, E::DUBWIZE_FILTER_ENABLED, DomainKind::Bool),
        // 209 – Bit Crush: linear 0..2; default 0 (no crush)
        p_dk(29, "Bit Crush",         "",   0.0, E::DUBWIZE_BIT_CRUSH,        DomainKind::Raw),
        // 210 – Stereo Spread: 0..0.5; default 0 (mono)
        p_dk(30, "Stereo Spread",     "",   0.0, E::DUBWIZE_STEREO_SPREAD,    DomainKind::Raw),
        // 211 – Effects Routing: enum Feedback=0/Wet=1/Input=2; default Wet (norm 0.5)
        p_dk(31, "Effects Routing",   "",   0.5, E::DUBWIZE_EFFECTS_ROUTING,  DomainKind::DubwizeRouting),
        p_dk(32, "Ping Pong",         "%",  0.0, E::DUBWIZE_PING_PONG,        DomainKind::Pct100),
        // Decimation Enabled: bool; default 0 (off). Gates Bit Crush AND Stereo Spread —
        // without it (engine default off) both knobs are inert. Added 2026-09-24.
        p_dk(33, "Decimation Enabled", "",  0.0, E::DUBWIZE_DECIM_ENABLED,    DomainKind::Bool),
    ]);
    let echo_strip_id = proc!("echo_strip", vec![
        // config initial_state: HP On=1.0, HP Freq=0.0150653, HP Q=0.1891892, Gain=0.7142857
        p_dk(0, "HP On",   "",   1.0,       E::ECHO_STRIP_HP_ON,   DomainKind::Bool),
        p_dk(1, "HP Freq", "Hz", 0.0150653, E::ECHO_STRIP_HP_FREQ, DomainKind::HpFreqHz),
        p_dk(2, "HP Q",    "",   0.1891892, E::ECHO_STRIP_HP_Q,    DomainKind::HpQ),
        p_dk(3, "Gain",    "dB", 0.7142857, E::ECHO_STRIP_GAIN,    DomainKind::StripGainDb),
    ]);
    let echo_master_send_id = proc!("echo_master_send", vec![
        p_internal_dk(0, "gain", "dB", 1.0, DomainKind::SendGainLaw),
    ]);

    // ── Track: grain ─────────────────────────────────────────────────────────
    let grain_return_id = proc!("grain_return", vec![
        p_internal_dk(0, "gain", "dB", 1.0, DomainKind::SendGainLaw),
    ]);
    let graindr_id = proc!("Graindr", vec![
        p_dk(0,  "Dry/Wet",       "",   1.0, E::GRAINDR_DRYWET,        DomainKind::Pct100),
        p_dk(1,  "Pitch Shift",   "st", 0.708333, E::GRAINDR_PITCH_SHIFT, DomainKind::GrainPitchSt), // +5 st
        p_dk(2,  "Fine Tune",     "ct", 0.5, E::GRAINDR_FINE_TUNE,     DomainKind::GrainFineCt),
        p_dk(3,  "Grain Size",    "ms", 0.097959, E::GRAINDR_GRAIN_SIZE, DomainKind::GrainSizeMs), // 25 ms (piecewise)
        p_dk(4,  "Texture",       "",   0.5, E::GRAINDR_TEXTURE,       DomainKind::Raw),
        p_dk(5,  "Stretch",       "",   0.0, E::GRAINDR_STRETCH,       DomainKind::GrainStretch),
        p_dk(6,  "Feedback",      "%",  0.0, E::GRAINDR_FEEDBACK,      DomainKind::Pct100),
        p_dk(7,  "Shimmer",       "%",  0.70, E::GRAINDR_SHIMMER,      DomainKind::Pct100), // 70%
        p_dk(8,  "Shimmer Hi Cut","Hz", 1.0, E::GRAINDR_SHIMMER_HI_CUT,DomainKind::FreqHz20_22k),
        p_dk(9,  "Playback Dir",  "",   0.0, E::GRAINDR_PLAYBACK_DIR,  DomainKind::Raw),
        p_dk(10, "Tone Type",     "",   1.0, E::GRAINDR_TONE_TYPE,     DomainKind::Raw), // Digital (ANALOG=0, DIGITAL=1)
        p_dk(11, "Mod Freq",      "Hz", 0.0, E::GRAINDR_MOD_FREQ,      DomainKind::ModFreqHz),
        p_dk(12, "Mod Depth",     "%",  0.0, E::GRAINDR_MOD_DEPTH,     DomainKind::Pct100),
        p_dk(13, "Mod Wave",      "",   0.0, E::GRAINDR_MOD_WAVE,      DomainKind::Raw),
        p_dk(14, "Grain Lo Cut", "Hz", 0.0, E::GRAINDR_LOW_CUT,       DomainKind::GrainLowCutHz),
    ]);
    let grain_gain_id = proc!("grain_gain", vec![
        p_dk(0, "gain", "dB", 1.0, E::GRAIN_GAIN, DomainKind::SendGainLaw),
    ]);
    let grain_master_send_id = proc!("grain_master_send", vec![
        p_internal_dk(0, "gain", "dB", 1.0, DomainKind::SendGainLaw),
    ]);

    // ── Track: subroar ───────────────────────────────────────────────────────
    let roar_return_id = proc!("roar_return", vec![
        p_internal_dk(0, "gain", "dB", 1.0, DomainKind::SendGainLaw),
    ]);
    // Subroar valve tube distortion (old-school amp pushed hard, sub-focused).
    // Replaces the old roar_lp_strip (LP+Sat) + roar_strip (HP) pair.
    let valve_id = proc!("Valve", vec![
        p_dk(0, "Drive",    "%",  0.4,       E::SUBROAR_DRIVE,    DomainKind::Pct100),
        p_dk(1, "Emphasis", "%",  0.5,       E::SUBROAR_EMPHASIS, DomainKind::Pct100),
        p_dk(2, "Diode",    "%",  0.3,       E::SUBROAR_DIODE,    DomainKind::Pct100),
        p_dk(3, "Fold",     "%",  0.0,       E::SUBROAR_FOLD,     DomainKind::Pct100),
        p_dk(4, "LPF Freq", "Hz", 0.5,       E::SUBROAR_LPF_FREQ, DomainKind::SubroarLpfHz),
        p_dk(5, "Level",    "dB", 1.0, E::SUBROAR_LEVEL,    DomainKind::SendGainLaw),
        p_dk(6, "Dry/Wet",  "%",  0.0,       E::SUBROAR_MIX,      DomainKind::Pct100),
    ]);
    let roar_verb_send_id = proc!("roar_verb_send", vec![
        // Vestigial sushi send — the verb routing is now done inside the engine
        // via SUBROAR_MIX (dry/wet); this stays internal so nothing addresses it.
        p_internal_dk(0, "gain", "dB", 0.0, DomainKind::SendGainLaw),
    ]);

    // ── Track: reverb ────────────────────────────────────────────────────────
    let verb_return_id = proc!("verb_return", vec![
        p_internal_dk(0, "gain", "dB", 1.0, DomainKind::SendGainLaw),
    ]);
    let verb_in_strip_id = proc!("verb_in_strip", vec![
        // config: HP On=1.0, HP Freq=0.0050251, HP Q=0.1891892, LP On=1.0, LP Freq=1.0, LP Q=0.1891892
        p_dk(0, "HP On",   "",   1.0,       E::VERB_IN_HP_ON,   DomainKind::Bool),
        p_dk(1, "HP Freq", "Hz", 0.0050251, E::VERB_IN_HP_FREQ, DomainKind::HpFreqHz),
        p_dk(2, "HP Q",    "",   0.1891892, E::VERB_IN_HP_Q,    DomainKind::HpQ),
        p_dk(3, "LP On",   "",   1.0,       E::VERB_IN_LP_ON,   DomainKind::Bool),
        p_dk(4, "LP Freq", "Hz", 1.0,       E::VERB_IN_LP_FREQ, DomainKind::LpFreqHz),
        p_dk(5, "LP Q",    "",   0.1891892, E::VERB_IN_LP_Q,    DomainKind::LpQ),
        p_dk(6, "Gain",    "dB", 0.7142857, E::VERB_IN_GAIN,    DomainKind::StripGainDb),
    ]);
    let reverb_processor_id = proc!("reverb_processor", vec![
        p_dk(0, "wet",       "",  1.0, E::REVERB_WET,       DomainKind::FreeverbDirect),
        p_dk(1, "dry",       "",  0.0, E::REVERB_DRY,       DomainKind::FreeverbDirect),
        p_dk(2, "room_size", "",  0.7, E::REVERB_ROOM_SIZE, DomainKind::FreeverbDirect),
        p_dk(3, "damp",      "",  0.5, E::REVERB_DAMP,      DomainKind::FreeverbDirect),
        p_dk(4, "width",     "",  1.0, E::REVERB_WIDTH,     DomainKind::FreeverbDirect),
        p_dk(5, "predelay",  "ms", 0.0, E::REVERB_PREDELAY,  DomainKind::ReverbPredelayMs),
    ]);
    let verb_out_strip_id = proc!("verb_out_strip", vec![
        // LP on at 20 kHz (2026-11-30, engine defaults): it was off, so the High Cut knob was dead.
        p_dk(0, "HP On",   "",   0.0,       E::VERB_OUT_HP_ON,   DomainKind::Bool),
        p_dk(1, "HP Freq", "Hz", 0.0,       E::VERB_OUT_HP_FREQ, DomainKind::HpFreqHz),
        p_dk(2, "HP Q",    "",   0.0,       E::VERB_OUT_HP_Q,    DomainKind::HpQ),
        p_dk(3, "LP On",   "",   1.0,       E::VERB_OUT_LP_ON,   DomainKind::Bool),
        p_dk(4, "LP Freq", "Hz", 1.0,       E::VERB_OUT_LP_FREQ, DomainKind::LpFreqHz),
        p_dk(5, "LP Q",    "",   0.1891892, E::VERB_OUT_LP_Q,    DomainKind::LpQ),
        p_dk(6, "Gain",    "dB", 0.7142857, E::VERB_OUT_GAIN,    DomainKind::StripGainDb),
    ]);
    let reverb_master_send_id = proc!("reverb_master_send", vec![
        p_internal_dk(0, "gain", "dB", 1.0, DomainKind::SendGainLaw),
    ]);

    // ── Track: fxmaster ──────────────────────────────────────────────────────
    let fxmaster_return_id = proc!("fxmaster_return", vec![
        p_internal_dk(0, "gain", "dB", 1.0, DomainKind::SendGainLaw),
    ]);
    // fx_bigknob (FX-master filter) removed: the engine no longer has this
    // instance. fxmaster stays as a return-only track (summed FX returns →
    // fxmaster_return → engine bus).

    // ── Track: fxA_return ────────────────────────────────────────────────────
    let fxa_strip_id = proc!("fxA_strip", vec![
        p_dk(0, "Gain",    "dB", 0.7142857, E::FXA_STRIP_GAIN,    DomainKind::StripGainDb),
        p_dk(1, "HP Freq", "Hz", 0.03518,   E::FXA_STRIP_HP_FREQ, DomainKind::HpFreqHz),
        // 1.0 = 20 kHz, wide open. An external FX loop is transparent by default
        // (was 0.39940 = ~8 kHz, which dulled every hardware unit patched into it —
        // story-1.3 code review 2026-07-19). MUST stay in sync with defaultNorm()
        // in native-preamp/InputCore.h.
        p_dk(2, "LP Freq", "Hz", 1.0,       E::FXA_STRIP_LP_FREQ, DomainKind::LpFreqHz),
    ]);

    // ── Track: fxB_return ────────────────────────────────────────────────────
    let fxb_strip_id = proc!("fxB_strip", vec![
        p_dk(0, "Gain",    "dB", 0.7142857, E::FXB_STRIP_GAIN,    DomainKind::StripGainDb),
        p_dk(1, "HP Freq", "Hz", 0.03518,   E::FXB_STRIP_HP_FREQ, DomainKind::HpFreqHz),
        p_dk(2, "LP Freq", "Hz", 1.0,       E::FXB_STRIP_LP_FREQ, DomainKind::LpFreqHz),
    ]);

    // ── Track: fx_sends (Main Module settings) ───────────────────────────────
    // The FX A/B send buses leave the box on OUT 6-9 WITHOUT passing through the
    // master limiter or soft-clip, so a hot send sum hard-clips at the codec. This
    // arms a soft saturator on all four send channels. Deliberately its OWN
    // processor rather than a 4th param on fxA_strip/fxB_strip: it is a single
    // global engine param, and hanging it off one loop would misrepresent it while
    // duplicating it on both would let the two UI toggles drift out of sync (they
    // would be distinct param-store keys writing the same ParamId).
    // Added by the story-1.3 code review (2026-07-19).
    // Rescoped 2026-07-20: the single "Send Sat" toggle (E::FX_SEND_SAT_ON) is gone
    // from the UI. That engine id shipped, so it still exists and is still accepted
    // on the wire — but it is now a NO-OP in the engine, and CLAUDE.md's rule for
    // deprecated ids is explicit: do not wire new UI to them. It is therefore not
    // exposed here at all.
    //
    // The sends are the only outputs of the box with nothing downstream — no master
    // limiter, no bus soft clip — so each now carries its own limiter + soft clip,
    // the same device and defaults as the bus and the two output stages. A and B are
    // independent because they feed different outboard gear. There is no gain param:
    // send LEVEL is already set per input by the per-input send knobs.
    let fxa_send_id = proc!("fxA_send", vec![
        p_dk(0, "Limiter",   "",   1.0,      E::FXA_SEND_LIM_ENABLED,    DomainKind::Bool),
        p_dk(1, "Soft Clip", "",   1.0,      E::FXA_SEND_CLIP_ENABLED,   DomainKind::Bool),
        p_dk(2, "Threshold", "dB", 0.916667, E::FXA_SEND_LIM_THRESHOLD,  DomainKind::MasterLimThreshDb),
        p_dk(3, "Attack",    "ms", 0.090909, E::FXA_SEND_LIM_ATTACK_MS,  DomainKind::MasterLimAttackMs),
        p_dk(4, "Release",   "ms", 0.142857, E::FXA_SEND_LIM_RELEASE_MS, DomainKind::MasterLimReleaseMs),
        p_dk(5, "Knee",      "dB", 0.75,     E::FXA_SEND_CLIP_KNEE,      DomainKind::MasterClipKneeDb),
        p_dk(6, "Ceiling",   "dB", 1.0,      E::FXA_SEND_CLIP_CEILING,   DomainKind::MasterClipCeilDb),
    ]);
    let fxb_send_id = proc!("fxB_send", vec![
        p_dk(0, "Limiter",   "",   1.0,      E::FXB_SEND_LIM_ENABLED,    DomainKind::Bool),
        p_dk(1, "Soft Clip", "",   1.0,      E::FXB_SEND_CLIP_ENABLED,   DomainKind::Bool),
        p_dk(2, "Threshold", "dB", 0.916667, E::FXB_SEND_LIM_THRESHOLD,  DomainKind::MasterLimThreshDb),
        p_dk(3, "Attack",    "ms", 0.090909, E::FXB_SEND_LIM_ATTACK_MS,  DomainKind::MasterLimAttackMs),
        p_dk(4, "Release",   "ms", 0.142857, E::FXB_SEND_LIM_RELEASE_MS, DomainKind::MasterLimReleaseMs),
        p_dk(5, "Knee",      "dB", 0.75,     E::FXB_SEND_CLIP_KNEE,      DomainKind::MasterClipKneeDb),
        p_dk(6, "Ceiling",   "dB", 1.0,      E::FXB_SEND_CLIP_CEILING,   DomainKind::MasterClipCeilDb),
    ]);

    // ── Post-track: master ────────────────────────────────────────────────────
    // Names MUST match the frontend EqualizerContents.tsx band address list exactly.
    let master_eq_id = proc!("master_eq", vec![
        p_dk(0,  "31 Hz",   "dB", 0.5, E::MASTER_EQ_B0,  DomainKind::EqPm12Db),
        p_dk(1,  "40 Hz",   "dB", 0.5, E::MASTER_EQ_B1,  DomainKind::EqPm12Db),
        p_dk(2,  "50 Hz",   "dB", 0.5, E::MASTER_EQ_B2,  DomainKind::EqPm12Db),
        p_dk(3,  "63 Hz",   "dB", 0.5, E::MASTER_EQ_B3,  DomainKind::EqPm12Db),
        p_dk(4,  "80 Hz",   "dB", 0.5, E::MASTER_EQ_B4,  DomainKind::EqPm12Db),
        p_dk(5,  "125 Hz",  "dB", 0.5, E::MASTER_EQ_B5,  DomainKind::EqPm12Db),
        p_dk(6,  "250 Hz",  "dB", 0.5, E::MASTER_EQ_B6,  DomainKind::EqPm12Db),
        p_dk(7,  "500 Hz",  "dB", 0.5, E::MASTER_EQ_B7,  DomainKind::EqPm12Db),
        p_dk(8,  "1 kHz",   "dB", 0.5, E::MASTER_EQ_B8,  DomainKind::EqPm12Db),
        p_dk(9,  "2 kHz",   "dB", 0.5, E::MASTER_EQ_B9,  DomainKind::EqPm12Db),
        p_dk(10, "4 kHz",   "dB", 0.5, E::MASTER_EQ_B10, DomainKind::EqPm12Db),
        p_dk(11, "8 kHz",   "dB", 0.5, E::MASTER_EQ_B11, DomainKind::EqPm12Db),
        p_dk(12, "16 kHz",  "dB", 0.5, E::MASTER_EQ_B12, DomainKind::EqPm12Db),
    ]);

    // 4-band parametric EQ (2026-11-30): full-range bells on the master bus, after Moses and
    // every return, before the bus limiter. Its own module in the web app (and, later, on the
    // faceplate). Defaults: 100 / 400 / 1600 / 6400 Hz, 0 dB (out of the chain), Q 0.707.
    let parametric_eq_id = proc!("parametric_eq", vec![
        p_dk(0,  "Band 1 Freq", "Hz", 0.232990, E::MASTER_PEQ_B1_FREQ, DomainKind::PeqFreqHz),
        p_dk(1,  "Band 2 Freq", "Hz", 0.433677, E::MASTER_PEQ_B2_FREQ, DomainKind::PeqFreqHz),
        p_dk(2,  "Band 3 Freq", "Hz", 0.634363, E::MASTER_PEQ_B3_FREQ, DomainKind::PeqFreqHz),
        p_dk(3,  "Band 4 Freq", "Hz", 0.835050, E::MASTER_PEQ_B4_FREQ, DomainKind::PeqFreqHz),
        p_dk(4,  "Band 1 Gain", "dB", 0.5,      E::MASTER_PEQ_B1_GAIN, DomainKind::EqPm12Db),
        p_dk(5,  "Band 2 Gain", "dB", 0.5,      E::MASTER_PEQ_B2_GAIN, DomainKind::EqPm12Db),
        p_dk(6,  "Band 3 Gain", "dB", 0.5,      E::MASTER_PEQ_B3_GAIN, DomainKind::EqPm12Db),
        p_dk(7,  "Band 4 Gain", "dB", 0.5,      E::MASTER_PEQ_B4_GAIN, DomainKind::EqPm12Db),
        p_dk(8,  "Band 1 Q",    "",   0.2445,   E::MASTER_PEQ_B1_Q,    DomainKind::PeqQ),
        p_dk(9,  "Band 2 Q",    "",   0.2445,   E::MASTER_PEQ_B2_Q,    DomainKind::PeqQ),
        p_dk(10, "Band 3 Q",    "",   0.2445,   E::MASTER_PEQ_B3_Q,    DomainKind::PeqQ),
        p_dk(11, "Band 4 Q",    "",   0.2445,   E::MASTER_PEQ_B4_Q,    DomainKind::PeqQ),
    ]);

    // Master safety stage (nx::MasterLimiter) — final stage after master_eq.
    // Two bool toggles, default ON (it is a protective ceiling, not an effect).
    // Names MUST match the frontend navbar settings dropdown address list.
    let master_dynamics_id = proc!("master_dynamics", vec![
        p_dk(0, "Limiter",   "",   1.0,      E::MASTER_LIMITER_ENABLED, DomainKind::Bool),
        p_dk(1, "Soft Clip", "",   1.0,      E::MASTER_CLIP_ENABLED,    DomainKind::Bool),
        p_dk(2, "Meter Tap", "",   0.0,      E::METER_TAP_PRE,          DomainKind::Bool),
        p_dk(3, "Threshold", "dB", 0.916667, E::MASTER_LIM_THRESHOLD,   DomainKind::MasterLimThreshDb),
        p_dk(4, "Attack",    "ms", 0.090909, E::MASTER_LIM_ATTACK_MS,   DomainKind::MasterLimAttackMs),
        p_dk(5, "Release",   "ms", 0.142857, E::MASTER_LIM_RELEASE_MS,  DomainKind::MasterLimReleaseMs),
        p_dk(6, "Knee",      "dB", 0.75,     E::MASTER_CLIP_KNEE,       DomainKind::MasterClipKneeDb),
        p_dk(7, "Ceiling",   "dB", 1.0,      E::MASTER_CLIP_CEILING,    DomainKind::MasterClipCeilDb),
    ]);

    // ── Tracks: master_out / booth_out (the output stage, Story 1.4) ─────────
    // What used to be "the master output" is now an internal BUS (post master_eq,
    // post master_dynamics). Two stages tap it, each
    //   bus -> gain -> limiter + soft clip -> hardware
    // master_out -> OUT 0/1, booth_out -> OUT 2/3.
    //
    // Deliberately their OWN tracks rather than extra processors on `master`: that
    // track is the bus stage (EQ + dynamics), and conflating the bus with the two
    // outputs is exactly the confusion that made meter slots 5/6 ambiguous.
    //
    // Declared after master_eq / master_dynamics for readability (chain order), NOT
    // for id stability.
    //
    // ⚠️ Do not confuse two different things — an earlier version of this comment did,
    // and the story-1.4 second review chased it (2026-07-20):
    //   * ParamId ORDINALS are the wire protocol (ControlServer.h's 6-byte frame) and
    //     are frozen for life by AD-4. Never insert mid-enum. This is real.
    //   * Processor and track ids are allocated positionally here, but every consumer
    //     resolves them BY NAME at runtime (frontend `resolveParam(procName, paramName)`
    //     against the graph it refetches from the bridge each session), and presets key
    //     on ParamId names (AD-12). Nothing persists a processor id, so reordering
    //     declarations here is invisible. Splitting `fx_sends` into `fxA_send` +
    //     `fxB_send` shifts later ids by one and that is fine.
    // Do not reorder declarations in this function to "preserve" ids — it buys nothing,
    // and no arrangement can preserve them anyway once one processor becomes two.
    //
    // Gain law is MakeupGainLaw (-inf..+12 dB, 0 dB at norm 0.8333333) — it MUST
    // match send_gain::outStageGain in native-preamp/InputCore.h.
    //
    // The limiter + soft clip are the SAME device and the SAME control set as
    // master_dynamics above, with the same defaults — but placed DOWNSTREAM of the
    // output gain. That is the point: the bus limiter is upstream of a +12 dB
    // boost, so an operator pushing an output fader walks straight past it.
    let master_out_id = proc!("master_out", vec![
        p_dk(0, "Gain",      "dB", 0.8333333, E::MASTER_GAIN,                DomainKind::MakeupGainLaw),
        p_dk(1, "Limiter",   "",   1.0,       E::MASTER_OUT_LIM_ENABLED,     DomainKind::Bool),
        p_dk(2, "Soft Clip", "",   1.0,       E::MASTER_OUT_CLIP_ENABLED,    DomainKind::Bool),
        p_dk(3, "Threshold", "dB", 0.916667,  E::MASTER_OUT_LIM_THRESHOLD,   DomainKind::MasterLimThreshDb),
        p_dk(4, "Attack",    "ms", 0.090909,  E::MASTER_OUT_LIM_ATTACK_MS,   DomainKind::MasterLimAttackMs),
        p_dk(5, "Release",   "ms", 0.142857,  E::MASTER_OUT_LIM_RELEASE_MS,  DomainKind::MasterLimReleaseMs),
        p_dk(6, "Knee",      "dB", 0.75,      E::MASTER_OUT_CLIP_KNEE,       DomainKind::MasterClipKneeDb),
        p_dk(7, "Ceiling",   "dB", 1.0,       E::MASTER_OUT_CLIP_CEILING,    DomainKind::MasterClipCeilDb),
    ]);
    let booth_out_id = proc!("booth_out", vec![
        p_dk(0, "Gain",      "dB", 0.8333333, E::BOOTH_GAIN,                 DomainKind::MakeupGainLaw),
        p_dk(1, "Limiter",   "",   1.0,       E::BOOTH_OUT_LIM_ENABLED,      DomainKind::Bool),
        p_dk(2, "Soft Clip", "",   1.0,       E::BOOTH_OUT_CLIP_ENABLED,     DomainKind::Bool),
        p_dk(3, "Threshold", "dB", 0.916667,  E::BOOTH_OUT_LIM_THRESHOLD,    DomainKind::MasterLimThreshDb),
        p_dk(4, "Attack",    "ms", 0.090909,  E::BOOTH_OUT_LIM_ATTACK_MS,    DomainKind::MasterLimAttackMs),
        p_dk(5, "Release",   "ms", 0.142857,  E::BOOTH_OUT_LIM_RELEASE_MS,   DomainKind::MasterLimReleaseMs),
        p_dk(6, "Knee",      "dB", 0.75,      E::BOOTH_OUT_CLIP_KNEE,        DomainKind::MasterClipKneeDb),
        p_dk(7, "Ceiling",   "dB", 1.0,       E::BOOTH_OUT_CLIP_CEILING,     DomainKind::MasterClipCeilDb),
    ]);

    // ── Larsen feedback killer (story 2.2, FR-16) ────────────────────────────
    // ONE processor with per-input enables, not one processor per channel: the
    // ENABLE is per A/B/C/D but every tuning control is SHARED between them.
    // That sharing is a deliberate design choice recorded in the spec — do not
    // "symmetrise" it into per-input Larsen processors.
    //
    // Both enables default OFF: the killer only earns its place when an operator
    // asks for it, and a notch pool that arms itself on a channel nobody is
    // feeding back on is a surprise, not a safety net.
    //
    // Defaults MUST match the engine table in native-preamp/Params.h; the laws
    // are param_conv::toLarsen* there, mirrored by the LarsenDepthDb /
    // LarsenNotchQ / LarsenAutoRelease domain kinds.
    let larsen_id = proc!("larsen", vec![
        p_dk(0, "Killer C",     "",   0.0,    E::LARSEN_C_ENABLED,    DomainKind::Bool),
        p_dk(1, "Killer D",     "",   0.0,    E::LARSEN_D_ENABLED,    DomainKind::Bool),
        // Raw 0..1 by design — one control trading false positives against
        // reaction time. There is no engine-unit law to mirror.
        p_dk(2, "Sensitivity",  "",   0.5,    E::LARSEN_SENSITIVITY,  DomainKind::Raw),
        // norm 0.4 = -18 dB on the descending -6..-36 dB law.
        p_dk(3, "Max Depth",    "dB", 0.4,    E::LARSEN_MAX_DEPTH_DB, DomainKind::LarsenDepthDb),
        // norm 0.30434783 = Q 40 on the 5..120 law (5 + n*115). MUST be the engine's
        // defaultNorm() to the digit: 0.3043 alone is Q 39.994, not Q 40.
        p_dk(4, "Notch Q",      "",   0.30434783, E::LARSEN_NOTCH_Q,      DomainKind::LarsenNotchQ),
        // 4 positions: off / 30 s / 2 min / 10 min; default index 0 = off.
        p_dk(5, "Auto Release", "",   0.0,    E::LARSEN_AUTO_RELEASE, DomainKind::LarsenAutoRelease),
        // ⚠️ WRITE-ONLY MOMENTARY TRIGGER — drops every notch in the pool on the
        // rising edge. Modelled as Bool/default-0, the same shape the Dubwize
        // "Tap Tempo Button" trigger already uses; the bridge has no "do not
        // persist" mechanism today and this task does not invent one.
        //
        // A FUTURE PRESET FORMAT MUST NOT STORE THIS PARAM. Its resting value is
        // 0.0, so a preset that captured a 1.0 mid-press would replay as a real
        // rising edge on recall and silently wipe the whole notch pool — the
        // operator would lose every notch the killer had learned, at load time,
        // with no visible cause. Skip the id on save, or force it to 0.0.
        p_dk(6, "Clear",        "",   0.0,    E::LARSEN_CLEAR,        DomainKind::Bool),
        // A/B added 2026-07-24. A/B are the STEREO inputs: one killer per input,
        // detecting on the mono sum and notching both L and R (engine side). Enables
        // only — the tuning above (Sensitivity..Auto Release) is SHARED across all
        // four inputs. Appended at positions 7/8 so the C/D/tuning/Clear positional
        // ids stay put; both default OFF, like C/D.
        p_dk(7, "Killer A",     "",   0.0,    E::LARSEN_A_ENABLED,    DomainKind::Bool),
        p_dk(8, "Killer B",     "",   0.0,    E::LARSEN_B_ENABLED,    DomainKind::Bool),
    ]);

    // ── Faceplate LEDs (2026-11-14) ──────────────────────────────────────────
    // Device settings, not DSP: the engine stores them and SurfaceLink sends them to the Pico.
    // "LED Brightness": Raw 0..1, the Pico byte is 1 + round(254 n^2) (param_conv::ledBrightnessByte);
    //   0.70711 MUST be InputCore::defaultNorm to the digit (byte 128). The bridge persists it in
    //   surface.json (surface_settings.rs) and replays it at every connection.
    // "LED Rainbow": Bool, the faceplate turns rainbow; the engine clears it at the first gesture on the
    //   faceplate. Never persisted.
    //
    // ⚠️ A PRESET FORMAT MUST STORE NEITHER. A recall must never change the faceplate in the middle of a
    // set: the brightness is set for the room at soundcheck, and a stored rainbow would replay a light
    // show on load. Skip both ids on save.
    let surface_id = proc!("surface", vec![
        p_dk(0, "LED Brightness", "", 0.70711, E::LED_BRIGHTNESS, DomainKind::Raw),
        p_dk(1, "LED Rainbow",    "", 0.0,     E::LED_RAINBOW,    DomainKind::Bool),
        // Palette (2026-11-14): each colour packed rgb24 / 2^24 (exact in f32, param_conv::ledColorRgb).
        // Defaults MUST be InputCore::defaultNorm to the digit (the old hard-coded colours). Same preset
        // rule as above: never stored in a preset; persisted in surface.json by surface_settings.rs.
        p_dk(2, "LED Color Green", "", crate::surface_settings::color_norm(0x00FF00), E::LED_COLOR_GREEN, DomainKind::Raw),
        p_dk(3, "LED Color Amber", "", crate::surface_settings::color_norm(0xFF6000), E::LED_COLOR_AMBER, DomainKind::Raw),
        p_dk(4, "LED Color Red",   "", crate::surface_settings::color_norm(0xFF0000), E::LED_COLOR_RED,   DomainKind::Raw),
        p_dk(5, "LED Color GR",    "", crate::surface_settings::color_norm(0xFF6000), E::LED_COLOR_GR,    DomainKind::Raw),
        p_dk(6, "LED Color Clip",  "", crate::surface_settings::color_norm(0xFFFFFF), E::LED_COLOR_CLIP,  DomainKind::Raw),
        // 0 = clip white off, 0.5 = top segment, 1 = whole bar (param_conv::ledClipMode).
        p_dk(7, "LED Clip Mode",   "", 0.0,                                           E::LED_CLIP_MODE,   DomainKind::Raw),
        // Output VUs (2026-12-01): 0 = master stereo + booth on D37, 1 = master | booth. Web UI and Pico.
        p_dk(8, "LED VU Mode",     "", 0.0,                                           E::LED_VU_MODE,     DomainKind::Bool),
    ]);

    // ── Track list (config order) ────────────────────────────────────────────
    // Track ids are assigned in the same order as the config to match sushi's
    // own ordering.  Track ids are in the same namespace as processor ids
    // according to the sushi_rpc proto (both are i32; the webapp may use either
    // for GetTrackInfo / GetProcessorInfo).  We use a separate counter to make
    // them distinct.
    let mut next_track_id = 1001i32; // offset from proc ids to avoid collisions
    let mut tracks = Vec::new();
    macro_rules! track {
        ($name:expr, $proc_ids:expr) => {{
            let id = next_track_id;
            next_track_id += 1;
            tracks.push(TrackInfo {
                id,
                name: $name.to_string(),
                processor_ids: $proc_ids,
            });
        }};
    }

    // Input noise gates (story 2.4): before each input's strip, off by default. Declared LAST so
    // every processor id that existed before them keeps its value.
    let noise_gate_a_id = proc!("noise_gate_a", vec![
        p_dk(0, "Enabled",   "",   0.0,      E::GATE_A_ENABLED,   DomainKind::Bool),
        p_dk(1, "Threshold", "dB", 0.375,    E::GATE_A_THRESHOLD, DomainKind::GateThresholdDb),
        p_dk(2, "Range",     "dB", 1.0,      E::GATE_A_RANGE,     DomainKind::GateRangeDb),
        p_dk(3, "Attack",    "ms", 0.370512, E::GATE_A_ATTACK,    DomainKind::GateAttackMs),
        p_dk(4, "Hold",      "ms", 0.1,      E::GATE_A_HOLD,      DomainKind::GateHoldMs),
        p_dk(5, "Release",   "ms", 0.567690, E::GATE_A_RELEASE,   DomainKind::GateReleaseMs),
    ]);
    let noise_gate_b_id = proc!("noise_gate_b", vec![
        p_dk(0, "Enabled",   "",   0.0,      E::GATE_B_ENABLED,   DomainKind::Bool),
        p_dk(1, "Threshold", "dB", 0.375,    E::GATE_B_THRESHOLD, DomainKind::GateThresholdDb),
        p_dk(2, "Range",     "dB", 1.0,      E::GATE_B_RANGE,     DomainKind::GateRangeDb),
        p_dk(3, "Attack",    "ms", 0.370512, E::GATE_B_ATTACK,    DomainKind::GateAttackMs),
        p_dk(4, "Hold",      "ms", 0.1,      E::GATE_B_HOLD,      DomainKind::GateHoldMs),
        p_dk(5, "Release",   "ms", 0.567690, E::GATE_B_RELEASE,   DomainKind::GateReleaseMs),
    ]);
    let noise_gate_c_id = proc!("noise_gate_c", vec![
        p_dk(0, "Enabled",   "",   0.0,      E::GATE_C_ENABLED,   DomainKind::Bool),
        p_dk(1, "Threshold", "dB", 0.375,    E::GATE_C_THRESHOLD, DomainKind::GateThresholdDb),
        p_dk(2, "Range",     "dB", 1.0,      E::GATE_C_RANGE,     DomainKind::GateRangeDb),
        p_dk(3, "Attack",    "ms", 0.370512, E::GATE_C_ATTACK,    DomainKind::GateAttackMs),
        p_dk(4, "Hold",      "ms", 0.1,      E::GATE_C_HOLD,      DomainKind::GateHoldMs),
        p_dk(5, "Release",   "ms", 0.567690, E::GATE_C_RELEASE,   DomainKind::GateReleaseMs),
    ]);
    let noise_gate_d_id = proc!("noise_gate_d", vec![
        p_dk(0, "Enabled",   "",   0.0,      E::GATE_D_ENABLED,   DomainKind::Bool),
        p_dk(1, "Threshold", "dB", 0.375,    E::GATE_D_THRESHOLD, DomainKind::GateThresholdDb),
        p_dk(2, "Range",     "dB", 1.0,      E::GATE_D_RANGE,     DomainKind::GateRangeDb),
        p_dk(3, "Attack",    "ms", 0.370512, E::GATE_D_ATTACK,    DomainKind::GateAttackMs),
        p_dk(4, "Hold",      "ms", 0.1,      E::GATE_D_HOLD,      DomainKind::GateHoldMs),
        p_dk(5, "Release",   "ms", 0.567690, E::GATE_D_RELEASE,   DomainKind::GateReleaseMs),
    ]);

    // Reverb LFO filter (2026-11-30): a swept bell on the reverb return, after Freeverb. Declared
    // LAST for the same reason as the gates.
    let reverb_lfo_id = proc!("reverb_lfo", vec![
        p_dk(0, "Enabled", "",    0.0,      E::VERB_LFO_ENABLED, DomainKind::Bool),
        p_dk(1, "Freq",    "Hz",  0.590272, E::VERB_LFO_FREQ,    DomainKind::VerbLfoFreqHz),
        p_dk(2, "Res",     "",    0.462756, E::VERB_LFO_RES,     DomainKind::VerbLfoQ),
        p_dk(3, "Gain",    "dB",  0.8,      E::VERB_LFO_GAIN,    DomainKind::VerbLfoGainDb),
        p_dk(4, "Depth",   "oct", 0.25,     E::VERB_LFO_DEPTH,   DomainKind::VerbLfoDepthOct),
        p_dk(5, "Rate",    "Hz",  0.384311, E::VERB_LFO_RATE,    DomainKind::VerbLfoRateHz),
    ]);

    track!("input_a",    vec![noise_gate_a_id, input_strip_id, sends_a_id]);
    track!("input_b",    vec![noise_gate_b_id, input_strip_b_id, sends_b_id]);
    track!("input_c",    vec![noise_gate_c_id, input_strip_c_id, sends_c_id]);
    track!("input_d",    vec![noise_gate_d_id, input_strip_d_id, sends_d_id]);
    track!("fxA_bus",    vec![fxa_bus_return_id]);
    track!("fxB_bus",    vec![fxb_bus_return_id]);
    track!("filter",     vec![filter_return_id, bigknob_id, filter_send_id]);
    track!("moses",      vec![moses_return_id, moses_id]);
    track!("sampler",    vec![sampletower_id, sampler_gain_id, sampler_echo_send_id, sampler_verb_send_id, sampler_grain_send_id]);
    track!("siren",      vec![siren_dsp_id, siren_echo_send_id, siren_verb_send_id, siren_grain_send_id]);
    track!("echo",       vec![echo_return_id, dubwize_id, echo_strip_id, echo_master_send_id]);
    track!("grain",      vec![grain_return_id, graindr_id, grain_gain_id, grain_master_send_id]);
    track!("subroar",    vec![roar_return_id, valve_id, roar_verb_send_id]);
    track!("reverb",     vec![verb_return_id, verb_in_strip_id, reverb_processor_id, reverb_lfo_id, verb_out_strip_id, reverb_master_send_id]);
    track!("fxmaster",   vec![fxmaster_return_id]);
    track!("fxA_return", vec![fxa_strip_id]);
    track!("fxB_return", vec![fxb_strip_id]);
    track!("fx_sends",   vec![fxa_send_id, fxb_send_id]);
    track!("master",     vec![parametric_eq_id, master_eq_id, master_dynamics_id]); // post-track
    // Output stage LAST — `track!` allocates ids positionally, so inserting these
    // before `master` shifted the `master` track id (story-1.4 review).
    track!("master_out", vec![master_out_id]);
    track!("booth_out",  vec![booth_out_id]);
    // Its own track: the killer spans inputs C and D, so it belongs to neither
    // input_c nor input_d, and it is not part of the master bus either.
    track!("larsen",     vec![larsen_id]);
    // The faceplate, appended last so no existing track id moves.
    track!("surface",    vec![surface_id]);

    (tracks, procs)
}

// ────────────────────────────────────────────────────────────────────────────
// Tests
// ────────────────────────────────────────────────────────────────────────────
#[cfg(test)]
mod tests {
    use super::*;
    use super::engine_id as E;
    use crate::sushi_compat::to_domain;

    fn model() -> GraphModel {
        GraphModel::build()
    }

    #[test]
    fn midi_targets_cover_every_param_id_and_point_at_real_controls() {
        let m = model();
        let v: Vec<serde_json::Value> = serde_json::from_str(&m.midi_targets_json()).unwrap();
        for (name, _) in E::NAMES.iter() {
            assert!(v.iter().any(|t| t["name"] == *name), "{name} missing");
        }
        for t in v.iter().filter(|t| !t["processor"].is_null()) {
            let pid = m.proc_id_by_name(t["processor"].as_str().unwrap()).expect("unknown processor");
            let proc = m.processors.iter().find(|p| p.id == pid).unwrap();
            assert!(proc.params.iter().any(|p| t["parameter"] == p.name.as_str()), "{t}");
        }
        // strip A gain is a knob on screen
        assert!(v.iter().any(|t| t["name"] == "strip_a_gain" && !t["processor"].is_null()));
    }

    // ── Structural sanity ────────────────────────────────────────────────────

    #[test]
    fn processor_ids_are_unique() {
        let m = model();
        let mut seen = std::collections::HashSet::new();
        for proc in &m.processors {
            assert!(seen.insert(proc.id), "duplicate proc id {}", proc.id);
        }
    }

    #[test]
    fn param_ids_unique_within_processor() {
        let m = model();
        for proc in &m.processors {
            let mut seen = std::collections::HashSet::new();
            for param in &proc.params {
                assert!(
                    seen.insert(param.id),
                    "duplicate param id {} in processor '{}'",
                    param.id, proc.name
                );
            }
        }
    }

    #[test]
    fn track_ids_are_unique() {
        let m = model();
        let mut seen = std::collections::HashSet::new();
        for t in &m.tracks {
            assert!(seen.insert(t.id), "duplicate track id {}", t.id);
        }
    }

    // ── All addressed processors present ────────────────────────────────────

    fn proc<'a>(m: &'a GraphModel, name: &str) -> &'a ProcInfo {
        m.processors.iter().find(|p| p.name == name)
            .unwrap_or_else(|| panic!("processor '{}' not found", name))
    }

    fn param<'a>(proc: &'a ProcInfo, name: &str) -> &'a ParamInfo {
        proc.params.iter().find(|p| p.name == name)
            .unwrap_or_else(|| panic!("param '{}' not found in '{}'", name, proc.name))
    }

    #[test]
    fn all_input_strips_present() {
        let m = model();
        for name in &["input_strip", "input_strip_b", "input_strip_c", "input_strip_d"] {
            proc(&m, name);
        }
    }

    #[test]
    fn all_sends_present() {
        let m = model();
        for name in &["sends_a", "sends_b", "sends_c", "sends_d"] {
            let p = proc(&m, name);
            // Each sends_x must have 8 gain params
            assert_eq!(p.params.len(), 8, "sends '{}' should have 8 params", name);
        }
    }

    #[test]
    fn key_processors_present() {
        let m = model();
        for name in &[
            "bigknob", "Moses", "dubwize", "Graindr",
            "reverb_processor", "master_eq", "parametric_eq", "Valve",
            "echo_strip", "siren_dsp", "fxA_strip", "fxB_strip",
            "verb_in_strip", "verb_out_strip",
        ] {
            proc(&m, name);
        }
    }

    #[test]
    fn all_tracks_present() {
        let m = model();
        let expected = &[
            "input_a", "input_b", "input_c", "input_d",
            "fxA_bus", "fxB_bus", "filter", "moses", "sampler", "siren",
            "echo", "grain", "subroar", "reverb", "fxmaster",
            "fxA_return", "fxB_return", "fx_sends",
            "master", "master_out", "booth_out",
        ];
        for name in expected {
            m.tracks.iter().find(|t| t.name == *name)
                .unwrap_or_else(|| panic!("track '{}' not found", name));
        }
    }

    // Story-1.3 code review: the FX return loops must be TRANSPARENT by default
    // (the old 0.39940 default put a ~8 kHz brickwall on every hardware unit
    // patched into the loop), and the send-bus saturator must default to ON —
    // it is the only thing protecting the codec on OUT 6-9, which bypass the
    // master limiter. Both values MUST match defaultNorm() in InputCore.h.
    #[test]
    fn fx_loop_defaults_are_transparent_and_protected() {
        let m = model();
        for name in &["fxA_strip", "fxB_strip"] {
            let prc = proc(&m, name);
            assert_eq!(
                param(prc, "LP Freq").default_norm, 1.0,
                "{name} High cut must default wide open (20 kHz), not ~8 kHz"
            );
        }
    }

    // Rescoped 2026-07-20: the sends carry a limiter + soft clip instead of the
    // withdrawn "Send Sat" waveshaper. They are the only outputs of the box with
    // nothing downstream, so their protection must default ON — and it must mirror
    // the bus stage, exactly like the two output stages do.
    #[test]
    fn fx_send_protection_defaults_on_and_mirrors_the_bus_stage() {
        let m = model();
        let bus = proc(&m, "master_dynamics");
        for proc_name in ["fxA_send", "fxB_send"] {
            let prc = proc(&m, proc_name);
            assert_eq!(param(prc, "Limiter").default_norm, 1.0,
                       "{proc_name} limiter must default ON — nothing else protects OUT 6-9");
            assert_eq!(param(prc, "Soft Clip").default_norm, 1.0,
                       "{proc_name} soft clip must default ON");
            for name in ["Limiter", "Soft Clip", "Threshold", "Attack", "Release", "Knee", "Ceiling"] {
                let b = param(bus, name);
                let o = param(prc, name);
                assert_eq!(o.default_norm, b.default_norm,
                           "{proc_name} '{name}' default must match the bus stage");
                assert!(std::mem::discriminant(&o.domain_kind) == std::mem::discriminant(&b.domain_kind),
                        "{proc_name} '{name}' domain kind must match the bus stage");
            }
        }
    }

    // FX_SEND_SAT_ON shipped, so AD-4 freezes the name and the ordinal stays on the
    // wire — but the engine ignores it now. CLAUDE.md's rule for deprecated ids is
    // "do not wire new UI to them", so it must NOT appear in the graph the webapp
    // builds itself from. This test is the guard against it creeping back.
    #[test]
    fn deprecated_send_sat_is_not_exposed_to_the_ui() {
        let m = model();
        for p in m.processors.iter().flat_map(|pr| pr.params.iter()) {
            assert_ne!(p.engine_id, Some(E::FX_SEND_SAT_ON),
                       "FX_SEND_SAT_ON is deprecated and ignored by the engine — do not expose it");
        }
    }

    // Story 1.4 (rescoped 2026-07-20): the two output stages. 0.8333333 is 0 dB on
    // the MakeupGainLaw — NOT 1.0, which is the top of that law (+12 dB). Limiter
    // and soft clip default ON: these taps sit downstream of a +12 dB gain that the
    // BUS limiter cannot see, so nothing else protects the codec there.
    // Every value here MUST match defaultNorm() in InputCore.h.
    #[test]
    fn output_stage_defaults_are_unity_and_protected() {
        let m = model();
        for (track, gain_id, lim_id, clip_id) in [
            ("master_out", E::MASTER_GAIN, E::MASTER_OUT_LIM_ENABLED, E::MASTER_OUT_CLIP_ENABLED),
            ("booth_out",  E::BOOTH_GAIN,  E::BOOTH_OUT_LIM_ENABLED,  E::BOOTH_OUT_CLIP_ENABLED),
        ] {
            let prc = proc(&m, track);
            let g = param(prc, "Gain");
            assert_eq!(g.engine_id, Some(gain_id), "{track} Gain engine id");
            assert_eq!(g.default_norm, 0.8333333, "{track} Gain must default to 0 dB");
            assert!(matches!(g.domain_kind, DomainKind::MakeupGainLaw),
                    "{track} Gain must use the -inf..+12 dB law");
            let l = param(prc, "Limiter");
            assert_eq!(l.engine_id, Some(lim_id), "{track} Limiter engine id");
            assert_eq!(l.default_norm, 1.0, "{track} limiter must default ON");
            let c = param(prc, "Soft Clip");
            assert_eq!(c.engine_id, Some(clip_id), "{track} Soft Clip engine id");
            assert_eq!(c.default_norm, 1.0, "{track} soft clip must default ON");
        }
    }

    // The per-output protection must mirror the BUS stage exactly: same param
    // names, same laws, same defaults. If they ever diverge, an operator's mental
    // model of "the same limiter, further downstream" silently stops being true.
    #[test]
    fn output_stage_protection_mirrors_the_bus_stage() {
        let m = model();
        let bus = proc(&m, "master_dynamics");
        for track in ["master_out", "booth_out"] {
            let prc = proc(&m, track);
            for name in ["Limiter", "Soft Clip", "Threshold", "Attack", "Release", "Knee", "Ceiling"] {
                let b = param(bus, name);
                let o = param(prc, name);
                assert_eq!(o.default_norm, b.default_norm,
                           "{track} '{name}' default must match the bus stage");
                assert_eq!(o.unit, b.unit, "{track} '{name}' unit must match the bus stage");
                assert!(std::mem::discriminant(&o.domain_kind) == std::mem::discriminant(&b.domain_kind),
                        "{track} '{name}' domain kind must match the bus stage");
            }
        }
    }

    // ── Larsen feedback killer (story 2.2, FR-16) ───────────────────────────

    // ONE processor, 9 params, in ordinal order. The per-processor param ids are
    // positional, so this pins the order as well as the count.
    #[test]
    fn larsen_has_nine_params_in_order() {
        let m = model();
        let prc = proc(&m, "larsen");
        // A/B enables appended at positions 7/8 (2026-07-24) — C/D/tuning/Clear positions unchanged.
        let expected = [
            ("Killer C",     E::LARSEN_C_ENABLED),
            ("Killer D",     E::LARSEN_D_ENABLED),
            ("Sensitivity",  E::LARSEN_SENSITIVITY),
            ("Max Depth",    E::LARSEN_MAX_DEPTH_DB),
            ("Notch Q",      E::LARSEN_NOTCH_Q),
            ("Auto Release", E::LARSEN_AUTO_RELEASE),
            ("Clear",        E::LARSEN_CLEAR),
            ("Killer A",     E::LARSEN_A_ENABLED),
            ("Killer B",     E::LARSEN_B_ENABLED),
        ];
        assert_eq!(prc.params.len(), 9, "larsen must have exactly 9 params (C/D/tuning/Clear + A/B)");
        for (i, (name, eid)) in expected.iter().enumerate() {
            assert_eq!(prc.params[i].name, *name,
                "larsen param {i} should be '{name}', got '{}'", prc.params[i].name);
            assert_eq!(prc.params[i].id, i as i32, "larsen param '{name}' id must be positional");
            assert_eq!(prc.params[i].engine_id, Some(*eid), "larsen param '{name}' engine id");
        }
    }

    // Defaults MUST match the engine table in native-preamp/Params.h. Both enables
    // default OFF, and auto-release defaults to index 0 = "never release" — a notch
    // that lets go on its own re-opens the howl.
    #[test]
    fn larsen_defaults_match_the_engine() {
        let m = model();
        let prc = proc(&m, "larsen");
        assert_eq!(param(prc, "Killer C").default_norm, 0.0, "killer on C must default OFF");
        assert_eq!(param(prc, "Killer D").default_norm, 0.0, "killer on D must default OFF");
        assert_eq!(param(prc, "Killer A").default_norm, 0.0, "killer on A must default OFF");
        assert_eq!(param(prc, "Killer B").default_norm, 0.0, "killer on B must default OFF");
        assert_eq!(param(prc, "Sensitivity").default_norm, 0.5);
        assert_eq!(param(prc, "Max Depth").default_norm, 0.4, "= -18 dB on the -6..-36 law");
        assert_eq!(param(prc, "Notch Q").default_norm, 0.30434783, "= Q 40 on the 5..120 law");
        assert_eq!(param(prc, "Auto Release").default_norm, 0.0, "must default to 'off'");
        assert_eq!(param(prc, "Clear").default_norm, 0.0, "a momentary trigger rests at 0");
    }

    // Faceplate LEDs (2026-11-14): device settings, not DSP. Defaults = InputCore::defaultNorm.
    #[test]
    fn surface_has_nine_params_in_order() {
        use crate::surface_settings::color_norm;
        let m = model();
        let prc = proc(&m, "surface");
        assert_eq!(prc.params.len(), 9);
        let expected = [
            ("LED Brightness",  E::LED_BRIGHTNESS,  0.70711f32,           DomainKind::Raw),
            ("LED Rainbow",     E::LED_RAINBOW,     0.0,                  DomainKind::Bool),
            ("LED Color Green", E::LED_COLOR_GREEN, color_norm(0x00FF00), DomainKind::Raw),
            ("LED Color Amber", E::LED_COLOR_AMBER, color_norm(0xFF6000), DomainKind::Raw),
            ("LED Color Red",   E::LED_COLOR_RED,   color_norm(0xFF0000), DomainKind::Raw),
            ("LED Color GR",    E::LED_COLOR_GR,    color_norm(0xFF6000), DomainKind::Raw),
            ("LED Color Clip",  E::LED_COLOR_CLIP,  color_norm(0xFFFFFF), DomainKind::Raw),
            ("LED Clip Mode",   E::LED_CLIP_MODE,   0.0,                  DomainKind::Raw),
            ("LED VU Mode",     E::LED_VU_MODE,     0.0,                  DomainKind::Bool),
        ];
        for (i, (name, eid, def, kind)) in expected.iter().enumerate() {
            assert_eq!(prc.params[i].name, *name);
            assert_eq!(prc.params[i].id, i as i32, "'{name}' id must be positional");
            assert_eq!(prc.params[i].engine_id, Some(*eid), "'{name}' engine id");
            assert_eq!(prc.params[i].default_norm, *def, "'{name}' default");
            assert_eq!(prc.params[i].domain_kind, *kind, "'{name}' domain kind");
        }
        let t = m.tracks.iter().find(|t| t.name == "surface").expect("a 'surface' track");
        assert_eq!(t.processor_ids, vec![prc.id]);
        assert_eq!(m.engine_id_to_param(E::LED_BRIGHTNESS), Some((prc.id, 0)));
    }

    #[test]
    fn larsen_domain_kinds() {
        let m = model();
        let prc = proc(&m, "larsen");
        for name in ["Killer C", "Killer D", "Killer A", "Killer B", "Clear"] {
            assert!(matches!(param(prc, name).domain_kind, DomainKind::Bool),
                    "larsen '{name}' must be a Bool");
        }
        assert!(matches!(param(prc, "Sensitivity").domain_kind, DomainKind::Raw));
        assert!(matches!(param(prc, "Max Depth").domain_kind, DomainKind::LarsenDepthDb));
        assert!(matches!(param(prc, "Notch Q").domain_kind, DomainKind::LarsenNotchQ));
        assert!(matches!(param(prc, "Auto Release").domain_kind, DomainKind::LarsenAutoRelease));
    }

    // The tuning controls are SHARED between C and D by design (spec §Parameters).
    // If someone ever splits the killer into larsen_c / larsen_d this test fails
    // FIRST — read the spec before deleting it.
    #[test]
    fn larsen_is_one_processor_with_shared_tuning() {
        let m = model();
        assert!(m.processors.iter().filter(|p| p.name.starts_with("larsen")).count() == 1,
                "the killer is ONE processor; tuning is shared between C and D");
        let prc = proc(&m, "larsen");
        for shared in ["Sensitivity", "Max Depth", "Notch Q", "Auto Release"] {
            assert_eq!(prc.params.iter().filter(|p| p.name == shared).count(), 1,
                       "'{shared}' is shared — there must be exactly one of it");
        }
    }

    // ── Engine id correctness (spot checks + Params.h-documented values) ─────

    #[test]
    fn subroar_valve_engine_ids() {
        let m = model();
        let prc = proc(&m, "Valve");
        assert_eq!(param(prc, "Drive").engine_id,    Some(E::SUBROAR_DRIVE));
        assert_eq!(param(prc, "Emphasis").engine_id, Some(E::SUBROAR_EMPHASIS));
        assert_eq!(param(prc, "Diode").engine_id,    Some(E::SUBROAR_DIODE));
        assert_eq!(param(prc, "Fold").engine_id,     Some(E::SUBROAR_FOLD));
        assert_eq!(param(prc, "Dry/Wet").engine_id,  Some(E::SUBROAR_MIX));
        assert_eq!(param(prc, "LPF Freq").engine_id, Some(E::SUBROAR_LPF_FREQ));
        assert_eq!(param(prc, "Level").engine_id,    Some(E::SUBROAR_LEVEL));
    }

    #[test]
    fn sends_a_gain5_engine_id() {
        let m = model();
        let prc = proc(&m, "sends_a");
        let par = param(prc, "gain_5");
        assert_eq!(par.engine_id, Some(E::SENDS_A_G5));
    }

    #[test]
    fn bigknob_frequency_engine_id() {
        let m = model();
        let prc = proc(&m, "bigknob");
        let par = param(prc, "Frequency");
        assert_eq!(par.engine_id, Some(E::BIGKNOB_FREQ));
    }

    #[test]
    fn bigknob_filter_mode_replaces_reso_mode() {
        let m = model();
        let prc = proc(&m, "bigknob");
        assert!(prc.params.iter().any(|p| p.name == "Filter Mode"));
        assert!(!prc.params.iter().any(|p| p.name == "Reso Mode"));
        assert!(!prc.params.iter().any(|p| p.name == "Mode"));
        assert!(!prc.params.iter().any(|p| p.name == "Free/Step"));
    }

    #[test]
    fn fx_bigknob_processor_removed() {
        // The FX-master filter (fx_bigknob) was removed from the engine graph;
        // the bridge must no longer advertise it as a processor.
        let m = model();
        assert!(
            !m.processors.iter().any(|p| p.name == "fx_bigknob"),
            "fx_bigknob processor should be gone from the graph model"
        );
    }

    #[test]
    fn moses_band1_makeup_engine_id() {
        // Params.h sequential: after Dubwize (ends at 191), Moses starts at 192.
        let m = model();
        let prc = proc(&m, "Moses");
        let par = param(prc, "Band 1 Makeup");
        assert_eq!(par.engine_id, Some(E::MOSES_BAND1_MAKEUP));
    }

    #[test]
    fn moses_band4_makeup_engine_id() {
        let m = model();
        let prc = proc(&m, "Moses");
        let par = param(prc, "Band 4 Makeup");
        assert_eq!(par.engine_id, Some(E::MOSES_BAND4_MAKEUP));
    }

    // ── Moses full control set (kill / crossover / threshold / ratio / atk / rel) ─

    #[test]
    fn moses_has_all_28_params() {
        let m = model();
        let prc = proc(&m, "Moses");
        assert_eq!(
            prc.params.len(), 28,
            "Moses should have 28 params (4 makeup + 4 kill + 3 xover + 4 thresh + 4 ratio + 4 atk + 4 rel + 1 bypass; the band EQ moved to parametric_eq), got {}",
            prc.params.len()
        );
    }

    #[test]
    fn parametric_eq_params_are_registered() {
        let m = model();
        let prc = proc(&m, "parametric_eq");
        assert_eq!(prc.params.len(), 12);
        for b in 1..=4 {
            for (suffix, kind) in [
                ("Freq", DomainKind::PeqFreqHz),
                ("Gain", DomainKind::EqPm12Db),
                ("Q",    DomainKind::PeqQ),
            ] {
                let name = format!("Band {b} {suffix}");
                let p = param(prc, &name);
                assert_eq!(p.domain_kind, kind, "{name} has the wrong domain kind");
            }
        }
        // The old per-band bells are gone from Moses (the engine ignores their ids).
        assert!(proc(&m, "Moses").params.iter().all(|p| !p.name.contains("EQ")));
    }

    #[test]
    fn reverb_lfo_sits_after_freeverb_with_engine_defaults() {
        let m = model();
        let t = m.tracks.iter().find(|t| t.name == "reverb").expect("a 'reverb' track");
        let names: Vec<&str> = t.processor_ids.iter()
            .map(|id| m.processors.iter().find(|p| p.id == *id).unwrap().name.as_str()).collect();
        let at = |n: &str| names.iter().position(|x| *x == n).unwrap();
        assert_eq!(at("reverb_lfo"), at("reverb_processor") + 1, "the LFO filter must follow Freeverb");
        let prc = proc(&m, "reverb_lfo");
        let d = |n: &str| param(prc, n).default_norm;
        assert_eq!(d("Enabled"), 0.0);
        assert!((to_domain(DomainKind::VerbLfoFreqHz, d("Freq")) - 1000.0).abs() < 1.0);
        assert!((to_domain(DomainKind::VerbLfoQ, d("Res")) - 2.0).abs() < 0.01);
        assert!((to_domain(DomainKind::VerbLfoGainDb, d("Gain")) - 9.0).abs() < 0.01);
        assert!((to_domain(DomainKind::VerbLfoDepthOct, d("Depth")) - 1.0).abs() < 1e-4);
        assert!((to_domain(DomainKind::VerbLfoRateHz, d("Rate")) - 0.5).abs() < 0.005);
    }

    #[test]
    fn noise_gates_are_registered_with_engine_defaults() {
        let m = model();
        for l in ["a", "b", "c", "d"] {
            let prc = proc(&m, &format!("noise_gate_{l}"));
            assert_eq!(prc.params.len(), 6);
            // Defaults mirror InputCore::defaultNorm: off, -50 dB, 80 dB, 1 ms, 50 ms, 150 ms.
            let d = |n: &str| param(prc, n).default_norm;
            assert_eq!(d("Enabled"), 0.0);
            assert!((to_domain(DomainKind::GateThresholdDb, d("Threshold")) + 50.0).abs() < 1e-3);
            assert!((to_domain(DomainKind::GateRangeDb, d("Range")) - 80.0).abs() < 1e-3);
            assert!((to_domain(DomainKind::GateAttackMs, d("Attack")) - 1.0).abs() < 1e-3);
            assert!((to_domain(DomainKind::GateHoldMs, d("Hold")) - 50.0).abs() < 1e-3);
            assert!((to_domain(DomainKind::GateReleaseMs, d("Release")) - 150.0).abs() < 0.05);
        }
    }

    #[test]
    fn parametric_eq_domains_and_defaults() {
        // hz = 20 * 1000^norm ; defaults 100 / 400 / 1600 / 6400 Hz (mirror InputCore::defaultNorm)
        assert!((to_domain(DomainKind::PeqFreqHz, 0.0) - 20.0).abs() < 1e-3);
        assert!((to_domain(DomainKind::PeqFreqHz, 1.0) - 20000.0).abs() < 0.5);
        let m = model();
        let prc = proc(&m, "parametric_eq");
        for (b, hz) in [(1, 100.0f32), (2, 400.0), (3, 1600.0), (4, 6400.0)] {
            let p = param(prc, &format!("Band {b} Freq"));
            let got = to_domain(DomainKind::PeqFreqHz, p.default_norm);
            assert!((got / hz - 1.0).abs() < 1e-3, "band {b} default {got} Hz, want {hz}");
        }
        // q = 0.3 * (10/0.3)^norm ; norm 0.2445 -> ~0.707 (mirrors param_conv::toPeqQ)
        let q = to_domain(DomainKind::PeqQ, 0.2445);
        assert!((q - 0.707).abs() < 0.005, "expected ~0.707, got {q}");
        assert!((to_domain(DomainKind::PeqQ, 0.0) - 0.3).abs() < 1e-4);
        assert!((to_domain(DomainKind::PeqQ, 1.0) - 10.0).abs() < 1e-3);
    }

    #[test]
    fn moses_param_ids_unique() {
        let m = model();
        let prc = proc(&m, "Moses");
        let mut seen = std::collections::HashSet::new();
        for par in &prc.params {
            assert!(seen.insert(par.id), "duplicate param id {} in Moses", par.id);
        }
    }

    #[test]
    fn moses_engine_ids_unique() {
        let m = model();
        let prc = proc(&m, "Moses");
        let mut seen = std::collections::HashSet::new();
        for par in &prc.params {
            if let Some(eid) = par.engine_id {
                assert!(seen.insert(eid), "duplicate engine_id {} in Moses (param '{}')", eid, par.name);
            }
        }
    }

    #[test]
    fn moses_band1_kill_engine_id() {
        let m = model();
        let prc = proc(&m, "Moses");
        let par = param(prc, "Band 1 Kill");
        assert_eq!(par.engine_id, Some(E::MOSES_BAND1_KILL));
    }

    #[test]
    fn moses_band4_kill_engine_id() {
        let m = model();
        let prc = proc(&m, "Moses");
        let par = param(prc, "Band 4 Kill");
        assert_eq!(par.engine_id, Some(E::MOSES_BAND4_KILL));
    }

    #[test]
    fn moses_crossover_a_engine_id() {
        let m = model();
        let prc = proc(&m, "Moses");
        let par = param(prc, "Crossover A");
        assert_eq!(par.engine_id, Some(E::MOSES_XOVER_A));
    }

    #[test]
    fn moses_crossover_b_engine_id() {
        let m = model();
        let prc = proc(&m, "Moses");
        let par = param(prc, "Crossover B");
        assert_eq!(par.engine_id, Some(E::MOSES_XOVER_B));
    }

    #[test]
    fn moses_crossover_c_engine_id() {
        let m = model();
        let prc = proc(&m, "Moses");
        let par = param(prc, "Crossover C");
        assert_eq!(par.engine_id, Some(E::MOSES_XOVER_C));
    }

    #[test]
    fn moses_band1_threshold_engine_id() {
        let m = model();
        let prc = proc(&m, "Moses");
        let par = param(prc, "Band 1 Threshold");
        assert_eq!(par.engine_id, Some(E::MOSES_BAND1_THRESHOLD));
    }

    #[test]
    fn moses_band4_threshold_engine_id() {
        let m = model();
        let prc = proc(&m, "Moses");
        let par = param(prc, "Band 4 Threshold");
        assert_eq!(par.engine_id, Some(E::MOSES_BAND4_THRESHOLD));
    }

    #[test]
    fn moses_band1_ratio_engine_id() {
        let m = model();
        let prc = proc(&m, "Moses");
        let par = param(prc, "Band 1 Ratio");
        assert_eq!(par.engine_id, Some(E::MOSES_BAND1_RATIO));
    }

    #[test]
    fn moses_band4_ratio_engine_id() {
        let m = model();
        let prc = proc(&m, "Moses");
        let par = param(prc, "Band 4 Ratio");
        assert_eq!(par.engine_id, Some(E::MOSES_BAND4_RATIO));
    }

    #[test]
    fn moses_band1_attack_engine_id() {
        let m = model();
        let prc = proc(&m, "Moses");
        let par = param(prc, "Band 1 Attack");
        assert_eq!(par.engine_id, Some(E::MOSES_BAND1_ATTACK));
    }

    #[test]
    fn moses_band4_attack_engine_id() {
        let m = model();
        let prc = proc(&m, "Moses");
        let par = param(prc, "Band 4 Attack");
        assert_eq!(par.engine_id, Some(E::MOSES_BAND4_ATTACK));
    }

    #[test]
    fn moses_band1_release_engine_id() {
        let m = model();
        let prc = proc(&m, "Moses");
        let par = param(prc, "Band 1 Release");
        assert_eq!(par.engine_id, Some(E::MOSES_BAND1_RELEASE));
    }

    #[test]
    fn moses_band4_release_engine_id() {
        let m = model();
        let prc = proc(&m, "Moses");
        let par = param(prc, "Band 4 Release");
        assert_eq!(par.engine_id, Some(E::MOSES_BAND4_RELEASE));
    }

    #[test]
    fn moses_all_engine_ids_match_authoritative_list() {
        // Spot-check the full authoritative table from the task spec.
        let m = model();
        let prc = proc(&m, "Moses");
        let cases: &[(&str, u16)] = &[
            ("Band 1 Makeup",    E::MOSES_BAND1_MAKEUP),
            ("Band 2 Makeup",    E::MOSES_BAND2_MAKEUP),
            ("Band 3 Makeup",    E::MOSES_BAND3_MAKEUP),
            ("Band 4 Makeup",    E::MOSES_BAND4_MAKEUP),
            ("Band 1 Kill",      E::MOSES_BAND1_KILL),
            ("Band 2 Kill",      E::MOSES_BAND2_KILL),
            ("Band 3 Kill",      E::MOSES_BAND3_KILL),
            ("Band 4 Kill",      E::MOSES_BAND4_KILL),
            ("Crossover A",      E::MOSES_XOVER_A),
            ("Crossover B",      E::MOSES_XOVER_B),
            ("Crossover C",      E::MOSES_XOVER_C),
            ("Band 1 Threshold", E::MOSES_BAND1_THRESHOLD),
            ("Band 2 Threshold", E::MOSES_BAND2_THRESHOLD),
            ("Band 3 Threshold", E::MOSES_BAND3_THRESHOLD),
            ("Band 4 Threshold", E::MOSES_BAND4_THRESHOLD),
            ("Band 1 Ratio",     E::MOSES_BAND1_RATIO),
            ("Band 2 Ratio",     E::MOSES_BAND2_RATIO),
            ("Band 3 Ratio",     E::MOSES_BAND3_RATIO),
            ("Band 4 Ratio",     E::MOSES_BAND4_RATIO),
            ("Band 1 Attack",    E::MOSES_BAND1_ATTACK),
            ("Band 2 Attack",    E::MOSES_BAND2_ATTACK),
            ("Band 3 Attack",    E::MOSES_BAND3_ATTACK),
            ("Band 4 Attack",    E::MOSES_BAND4_ATTACK),
            ("Band 1 Release",   E::MOSES_BAND1_RELEASE),
            ("Band 2 Release",   E::MOSES_BAND2_RELEASE),
            ("Band 3 Release",   E::MOSES_BAND3_RELEASE),
            ("Band 4 Release",   E::MOSES_BAND4_RELEASE),
        ];
        for (name, expected_eid) in cases {
            let par = param(prc, name);
            assert_eq!(
                par.engine_id, Some(*expected_eid),
                "Moses/'{}' engine_id should be {}, got {:?}",
                name, expected_eid, par.engine_id
            );
        }
    }

    #[test]
    fn moses_param_to_engine_id_roundtrip() {
        // Verify param_to_engine_id lookup table for a selection of Moses params.
        let m = model();
        let prc = proc(&m, "Moses");
        let spot_checks: &[(&str, u16)] = &[
            ("Band 1 Kill",    E::MOSES_BAND1_KILL),
            ("Crossover A",    E::MOSES_XOVER_A),
            ("Crossover C",    E::MOSES_XOVER_C),
            ("Band 4 Release", E::MOSES_BAND4_RELEASE),
        ];
        for (name, expected_eid) in spot_checks {
            let par = param(prc, name);
            assert_eq!(
                m.param_to_engine_id(prc.id, par.id), Some(*expected_eid),
                "param_to_engine_id(Moses, '{}') should be {}", name, expected_eid
            );
        }
    }

    #[test]
    fn reverb_processor_room_size_engine_id() {
        let m = model();
        let prc = proc(&m, "reverb_processor");
        let par = param(prc, "room_size");
        assert_eq!(par.engine_id, Some(E::REVERB_ROOM_SIZE));
    }

    #[test]
    fn graindr_low_cut_engine_id_and_domain() {
        let m = model();
        let prc = proc(&m, "Graindr");
        let par = param(prc, "Grain Lo Cut");
        assert_eq!(par.engine_id, Some(E::GRAINDR_LOW_CUT));
        assert_eq!(par.domain_kind, DomainKind::GrainLowCutHz);
        assert!((par.default_norm - 0.0).abs() < 1e-6);
    }

    #[test]
    fn reverb_predelay_engine_id_and_domain() {
        let m = model();
        let prc = proc(&m, "reverb_processor");
        let par = param(prc, "predelay");
        assert_eq!(par.engine_id, Some(E::REVERB_PREDELAY));
        assert_eq!(par.domain_kind, DomainKind::ReverbPredelayMs);
        assert!((par.default_norm - 0.0).abs() < 1e-6);
    }

    #[test]
    fn master_eq_first_and_last_band_engine_ids() {
        // Names MUST match EqualizerContents.tsx band address list exactly (Fix C).
        let m = model();
        let prc = proc(&m, "master_eq");
        let b0 = param(prc, "31 Hz");
        let b12 = param(prc, "16 kHz");
        assert_eq!(b0.engine_id, Some(E::MASTER_EQ_B0));
        assert_eq!(b12.engine_id, Some(E::MASTER_EQ_B12));
    }

    #[test]
    fn master_eq_all_band_names_match_frontend() {
        // All 13 names must match EqualizerContents.tsx exactly (Fix C).
        let m = model();
        let prc = proc(&m, "master_eq");
        let expected = &[
            "31 Hz", "40 Hz", "50 Hz", "63 Hz", "80 Hz", "125 Hz", "250 Hz",
            "500 Hz", "1 kHz", "2 kHz", "4 kHz", "8 kHz", "16 kHz",
        ];
        assert_eq!(prc.params.len(), 13);
        for (i, name) in expected.iter().enumerate() {
            assert_eq!(prc.params[i].name, *name, "band {} name mismatch", i);
        }
    }

    #[test]
    fn input_strip_eq_low_engine_id() {
        let m = model();
        let prc = proc(&m, "input_strip");
        let par = param(prc, "EQ Low");
        assert_eq!(par.engine_id, Some(E::STRIP_A_EQ_LOW));
    }

    #[test]
    fn input_strip_d_eq_low_engine_id() {
        let m = model();
        let prc = proc(&m, "input_strip_d");
        let par = param(prc, "EQ Low");
        assert_eq!(par.engine_id, Some(E::STRIP_D_EQ_LOW));
    }

    // ── param_to_engine_id round-trip ────────────────────────────────────────

    #[test]
    fn param_to_engine_id_subroar_drive() {
        let m = model();
        let prc = proc(&m, "Valve");
        let par = param(prc, "Drive");
        let engine_id = m.param_to_engine_id(prc.id, par.id);
        assert_eq!(engine_id, Some(E::SUBROAR_DRIVE));
    }

    #[test]
    fn param_to_engine_id_unknown_returns_none() {
        let m = model();
        assert_eq!(m.param_to_engine_id(9999, 9999), None);
    }

    #[test]
    fn param_to_engine_id_sends_a_gain5() {
        let m = model();
        let prc = proc(&m, "sends_a");
        let par = param(prc, "gain_5");
        assert_eq!(m.param_to_engine_id(prc.id, par.id), Some(E::SENDS_A_G5));
    }

    // ── Default values from config ────────────────────────────────────────────

    #[test]
    fn reverb_defaults_match_config() {
        let m = model();
        let prc = proc(&m, "reverb_processor");
        assert_eq!(param(prc, "wet").default_norm, 1.0);
        assert_eq!(param(prc, "dry").default_norm, 0.0);
        assert!((param(prc, "room_size").default_norm - 0.7).abs() < 1e-5);
        assert!((param(prc, "damp").default_norm - 0.5).abs() < 1e-5);
    }

    #[test]
    fn sends_a_gain5_default_is_unity() {
        let m = model();
        let prc = proc(&m, "sends_a");
        let par = param(prc, "gain_5");
        assert!((par.default_norm - 1.0).abs() < 1e-5);
    }

    // ── Proc lookup by name ───────────────────────────────────────────────────

    #[test]
    fn proc_id_by_name_roundtrips() {
        let m = model();
        for prc in &m.processors {
            let id = m.proc_id_by_name(&prc.name);
            assert_eq!(id, Some(prc.id));
        }
    }

    // ── Sends mapping: all 4×8 = 32 entries verified against Params.h ──────────
    // Mirrors the frontend's sendsProcName(input) = `sends_${input}` and
    // sendGainParam(slot) = `gain_${slot}` (ModuleInputs.tsx).

    #[test]
    fn sends_all_four_inputs_eight_slots_engine_ids() {
        let m = model();
        // Expected engine ids from Params.h (SENDS_A_G1=60 .. SENDS_D_G8=91).
        let expected: &[(&str, &[(&str, u16)])] = &[
            ("sends_a", &[
                ("gain_1", E::SENDS_A_G1), ("gain_2", E::SENDS_A_G2), ("gain_3", E::SENDS_A_G3), ("gain_4", E::SENDS_A_G4),
                ("gain_5", E::SENDS_A_G5), ("gain_6", E::SENDS_A_G6), ("gain_7", E::SENDS_A_G7), ("gain_8", E::SENDS_A_G8),
            ]),
            ("sends_b", &[
                ("gain_1", E::SENDS_B_G1), ("gain_2", E::SENDS_B_G2), ("gain_3", E::SENDS_B_G3), ("gain_4", E::SENDS_B_G4),
                ("gain_5", E::SENDS_B_G5), ("gain_6", E::SENDS_B_G6), ("gain_7", E::SENDS_B_G7), ("gain_8", E::SENDS_B_G8),
            ]),
            ("sends_c", &[
                ("gain_1", E::SENDS_C_G1), ("gain_2", E::SENDS_C_G2), ("gain_3", E::SENDS_C_G3), ("gain_4", E::SENDS_C_G4),
                ("gain_5", E::SENDS_C_G5), ("gain_6", E::SENDS_C_G6), ("gain_7", E::SENDS_C_G7), ("gain_8", E::SENDS_C_G8),
            ]),
            ("sends_d", &[
                ("gain_1", E::SENDS_D_G1), ("gain_2", E::SENDS_D_G2), ("gain_3", E::SENDS_D_G3), ("gain_4", E::SENDS_D_G4),
                ("gain_5", E::SENDS_D_G5), ("gain_6", E::SENDS_D_G6), ("gain_7", E::SENDS_D_G7), ("gain_8", E::SENDS_D_G8),
            ]),
        ];
        for (proc_name, slots) in expected {
            let prc = proc(&m, proc_name);
            for (param_name, expected_eid) in *slots {
                let par = param(prc, param_name);
                assert_eq!(
                    par.engine_id, Some(*expected_eid),
                    "{}/{} should map to engine_id {}, got {:?}",
                    proc_name, param_name, expected_eid, par.engine_id
                );
                // Also verify via the lookup table.
                assert_eq!(
                    m.param_to_engine_id(prc.id, par.id), Some(*expected_eid),
                    "param_to_engine_id({}, {}) should be {}",
                    prc.id, par.id, expected_eid
                );
            }
        }
    }

    #[test]
    fn sends_dry_path_slot5_is_0dB_norm() {
        // Slot 5 = moses_return (dry path). Default is 0 dB normalized (1.0, capped send law).
        let m = model();
        for name in &["sends_a", "sends_b", "sends_c", "sends_d"] {
            let prc = proc(&m, name);
            let par = param(prc, "gain_5");
            assert!(
                (par.default_norm - 1.0).abs() < 1e-5,
                "{}/gain_5 default should be 1.0 (0 dB), got {}", name, par.default_norm
            );
        }
    }

    // ── engine_id_to_param reverse map ───────────────────────────────────────

    #[test]
    fn engine_id_to_param_moses_threshold() {
        // Moses Band 1 Threshold.
        let m = model();
        let prc = proc(&m, "Moses");
        let par = param(prc, "Band 1 Threshold");
        let result = m.engine_id_to_param(E::MOSES_BAND1_THRESHOLD);
        assert_eq!(result, Some((prc.id, par.id)));
    }

    #[test]
    fn engine_id_to_param_roundtrip_all_mapped() {
        // For every param that has an engine_id, engine_id_to_param must map back.
        let m = model();
        for prc in &m.processors {
            for par in &prc.params {
                if let Some(eid) = par.engine_id {
                    let back = m.engine_id_to_param(eid);
                    assert_eq!(
                        back,
                        Some((prc.id, par.id)),
                        "engine_id {} should round-trip to ({}, {}); got {:?}",
                        eid, prc.id, par.id, back
                    );
                }
            }
        }
    }

    #[test]
    fn engine_id_to_param_unknown_returns_none() {
        let m = model();
        assert_eq!(m.engine_id_to_param(9999), None);
        assert_eq!(m.engine_id_to_param(0xFFFF), None);
    }

    // ── Dubwize layer-2 echo parity (ids 219-238) ────────────────────────────

    #[test]
    fn dubwize_has_34_params() {
        let m = model();
        let prc = proc(&m, "dubwize");
        assert_eq!(
            prc.params.len(), 34,
            "dubwize should have 34 params (12 original + 20 layer-2 + 1 ping-pong + 1 decimation enable), got {}",
            prc.params.len()
        );
    }

    #[test]
    fn dubwize_cross_feed_engine_id() {
        let m = model();
        let prc = proc(&m, "dubwize");
        let par = param(prc, "Cross Feed");
        assert_eq!(par.engine_id, Some(E::DUBWIZE_CROSS_FEED));
    }

    #[test]
    fn dubwize_delay_enabled_engine_id_and_default() {
        let m = model();
        let prc = proc(&m, "dubwize");
        let par = param(prc, "Delay Enabled");
        assert_eq!(par.engine_id, Some(E::DUBWIZE_DELAY_ENABLED));
        // Default must be 1.0 (ON) — delay active from startup.
        assert!((par.default_norm - 1.0).abs() < 1e-6,
            "Delay Enabled default should be 1.0, got {}", par.default_norm);
    }

    #[test]
    fn dubwize_highcut_freq_engine_id() {
        let m = model();
        let prc = proc(&m, "dubwize");
        let par = param(prc, "HighCut Freq");
        assert_eq!(par.engine_id, Some(E::DUBWIZE_HIGHCUT_FREQ));
    }

    #[test]
    fn dubwize_effects_routing_engine_id() {
        let m = model();
        let prc = proc(&m, "dubwize");
        let par = param(prc, "Effects Routing");
        assert_eq!(par.engine_id, Some(E::DUBWIZE_EFFECTS_ROUTING));
    }

    #[test]
    fn dubwize_layer2_all_engine_ids_match_authoritative_table() {
        let m = model();
        let prc = proc(&m, "dubwize");
        let cases: &[(&str, u16)] = &[
            ("Tape Bias",         E::DUBWIZE_TAPE_BIAS),
            ("Mod Wave",          E::DUBWIZE_MOD_WAVE),
            ("Cross Feed",        E::DUBWIZE_CROSS_FEED),
            ("Time 2",            E::DUBWIZE_TIME2),
            ("Time Link",         E::DUBWIZE_TIME_LINK),
            ("Hold",              E::DUBWIZE_HOLD),
            ("Delay Enabled",     E::DUBWIZE_DELAY_ENABLED),
            ("Beat Multiply",     E::DUBWIZE_BEAT_MULTIPLY),
            ("Tap Tempo Enabled", E::DUBWIZE_TAP_TEMPO_ENABLED),
            ("Tap Tempo Button",  E::DUBWIZE_TAP_TEMPO_BUTTON),
            ("Tap Interval",      E::DUBWIZE_TAP_INTERVAL),
            ("Tap Time Snapshot", E::DUBWIZE_TAP_TIME_SNAPSHOT),
            ("HighCut Freq",      E::DUBWIZE_HIGHCUT_FREQ),
            ("HighCut Res",       E::DUBWIZE_HIGHCUT_Q),
            ("LowCut Freq",       E::DUBWIZE_LOWCUT_FREQ),
            ("LowCut Res",        E::DUBWIZE_LOWCUT_Q),
            ("Filtering Enabled", E::DUBWIZE_FILTER_ENABLED),
            ("Bit Crush",         E::DUBWIZE_BIT_CRUSH),
            ("Stereo Spread",     E::DUBWIZE_STEREO_SPREAD),
            ("Effects Routing",   E::DUBWIZE_EFFECTS_ROUTING),
            ("Decimation Enabled", E::DUBWIZE_DECIM_ENABLED),
        ];
        for (name, expected_eid) in cases {
            let par = param(prc, name);
            assert_eq!(
                par.engine_id, Some(*expected_eid),
                "dubwize/'{}' engine_id should be {}, got {:?}",
                name, expected_eid, par.engine_id
            );
        }
    }

    #[test]
    fn dubwize_layer2_param_to_engine_id_roundtrip() {
        let m = model();
        let prc = proc(&m, "dubwize");
        // Spot-check four params via the lookup table.
        let spot_checks: &[(&str, u16)] = &[
            ("Cross Feed",    E::DUBWIZE_CROSS_FEED),
            ("Delay Enabled", E::DUBWIZE_DELAY_ENABLED),
            ("HighCut Freq",  E::DUBWIZE_HIGHCUT_FREQ),
            ("Effects Routing", E::DUBWIZE_EFFECTS_ROUTING),
        ];
        for (name, expected_eid) in spot_checks {
            let par = param(prc, name);
            assert_eq!(
                m.param_to_engine_id(prc.id, par.id), Some(*expected_eid),
                "param_to_engine_id(dubwize, '{}') should be {}", name, expected_eid
            );
        }
    }

    #[test]
    fn dubwize_layer2_engine_ids_globally_unique() {
        // No two params in the entire model may share an engine_id.
        let m = model();
        let mut seen: std::collections::HashMap<u16, String> = std::collections::HashMap::new();
        for prc in &m.processors {
            for par in &prc.params {
                if let Some(eid) = par.engine_id {
                    if let Some(prev) = seen.insert(eid, format!("{}/{}", prc.name, par.name)) {
                        panic!(
                            "engine_id {} appears in both '{}' and '{}/{}'",
                            eid, prev, prc.name, par.name
                        );
                    }
                }
            }
        }
    }

    // ── Mapped vs total param count ───────────────────────────────────────────

    #[test]
    fn mapped_param_count_is_substantial() {
        let m = model();
        let total: usize = m.processors.iter().map(|p| p.params.len()).sum();
        let mapped: usize = m.processors.iter()
            .flat_map(|p| p.params.iter())
            .filter(|param| param.engine_id.is_some())
            .count();
        // Expect at least 100 mapped params out of all params.
        assert!(mapped >= 100,
            "only {} / {} params have engine ids — check mapping table", mapped, total);
        println!("Graph: {} processors, {} total params, {} engine-mapped",
            m.processors.len(), total, mapped);
    }
}
