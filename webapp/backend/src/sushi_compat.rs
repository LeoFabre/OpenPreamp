// SPDX-License-Identifier: PolyForm-Shield-1.0.0
//! sushi_compat.rs — sushi_rpc gRPC service implementations backed by GraphModel.
//!
//! This module implements the service traits generated from sushi_rpc.proto so that
//! nexus-bridge can answer the webapp's gRPC-Web calls without a running Sushi
//! instance.
//!
//! Architecture:
//!   - `SharedState`: `Arc`-wrapped state shared by all service instances.
//!   - `ValueStore`: per-parameter current values (seeded from `default_norm`).
//!   - `NotifyBus`: `tokio::sync::broadcast` channel fanned to all
//!     `SubscribeToParameterUpdates` streams.
//!   - `ControlChannel`: sends 6-byte frames to the native engine via TCP.
//!
//! Services implemented:
//!   AudioGraphController  — GetFullState (primary), GetAllProcessors, GetAllTracks,
//!                           GetProcessorId, GetProcessorBypassState,
//!                           SetProcessorBypassState, DeleteProcessorFromTrack,
//!                           CreateProcessorOnTrack + all unimplemented stubs.
//!   ParameterController   — SetParameterValue, GetParameterValue,
//!                           GetParameterValueInDomain, GetParameterValueAsString,
//!                           GetProcessorParameters + stubs.
//!   NotificationController — SubscribeToParameterUpdates (server-streaming) +
//!                            all other subscribe stubs (never emit).
//!   KeyboardController    — SendNoteOn, SendNoteOff (no-ops, log only).
//!   SystemController      — GetSushiVersion, GetBuildInfo (static constants).
//!   TransportController   — GetSamplerate, GetTempo stubs.

use std::collections::HashMap;
use std::pin::Pin;
use std::sync::{Arc, Mutex, RwLock};
use std::time::{Duration, Instant};

use tokio::sync::{broadcast, watch};
use tokio_stream::wrappers::BroadcastStream;
use tokio_stream::StreamExt;
use tonic::{Request, Response, Status};
use tracing::{debug, info};

use crate::control_channel::{ControlChannel, Snapshot};
use crate::graph_model::{DomainKind, GraphModel, ProcInfo};
use crate::sushi_proto::sushi_rpc as pb;
use crate::surface_settings::SurfaceSettings;

// ── Shared state ─────────────────────────────────────────────────────────────

/// A live dump older than our own write would put the old value back on screen: an id this bridge wrote
/// less than this long ago is left alone (a dragged slider must not flicker) and looked at again after.
const ENGINE_SYNC_GUARD: Duration = Duration::from_millis(200);
/// Below this the value in the engine and in the store are the same value.
const ENGINE_SYNC_EPSILON: f32 = 1e-6;

/// What one live dump did to the value store.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct EngineDumpOutcome {
    pub published: usize,
    pub deferred: usize,
}

/// Per-parameter mutable state.
#[derive(Clone)]
struct ParamState {
    /// Current normalized value (0..1).
    value: f32,
}

/// Per-processor bypass state.
#[derive(Clone)]
struct ProcState {
    bypassed: bool,
}

/// All shared mutable state.
pub struct SharedState {
    graph: Arc<GraphModel>,
    /// (processor_id, parameter_id) → current state.
    values: RwLock<HashMap<(i32, i32), ParamState>>,
    /// processor_id → bypass state.
    bypass: RwLock<HashMap<i32, ProcState>>,
    /// engine_id → canonical default normalized value (from 0xFFFE dump).
    /// Populated after the first defaults dump; empty until then (callers fall
    /// back to GraphModel default_norm before the dump arrives).
    engine_defaults: RwLock<HashMap<u16, f32>>,
    /// Broadcast channel for parameter update notifications.
    notify_tx: broadcast::Sender<pb::ParameterUpdate>,
    /// Control channel to the native engine.
    ctrl: ControlChannel,
    /// engine_id -> when this bridge last wrote it (see ENGINE_SYNC_GUARD). Bounded by the id space.
    local_writes: Mutex<HashMap<u16, Instant>>,
    /// Device settings persisted by the bridge (faceplate LED brightness, surface.json).
    surface: Arc<SurfaceSettings>,
}

impl SharedState {
    /// In-memory surface settings (nothing persisted): tests and callers without a config dir.
    pub fn new(graph: Arc<GraphModel>, ctrl: ControlChannel) -> Arc<Self> {
        Self::with_surface(graph, ctrl, SurfaceSettings::in_memory())
    }

    pub fn with_surface(graph: Arc<GraphModel>, ctrl: ControlChannel, surface: Arc<SurfaceSettings>) -> Arc<Self> {
        // Seed the value store from default_norm.
        let mut values = HashMap::new();
        for proc in &graph.processors {
            for param in &proc.params {
                values.insert(
                    (proc.id, param.id),
                    ParamState { value: param.default_norm },
                );
            }
        }
        // Default all processors to not-bypassed.
        let bypass = graph.processors
            .iter()
            .map(|p| (p.id, ProcState { bypassed: false }))
            .collect();

        let (notify_tx, _) = broadcast::channel(512);

        Arc::new(SharedState {
            graph,
            values: RwLock::new(values),
            bypass: RwLock::new(bypass),
            engine_defaults: RwLock::new(HashMap::new()),
            notify_tx,
            ctrl,
            local_writes: Mutex::new(HashMap::new()),
            surface,
        })
    }

    /// A USER write (gRPC SetParameterValue, MIDI) — never an engine re-dump. Persists the device
    /// settings it concerns; everything else is not the bridge's to keep.
    fn note_user_write(&self, engine_id: u16, norm: f32) {
        self.surface.note_user_write(engine_id, norm); // ignores every id that is not persisted
    }

    /// After a (re)connection: the engine always boots at its defaults, so bring it back to the saved
    /// faceplate settings (brightness, palette, clip mode). Returns what was sent: nothing for an id the
    /// engine already holds (bridge restarted alone) or absent from the dump. The comparison is EXACT: one
    /// step of blue is 6e-8, under ENGINE_SYNC_EPSILON. Goes through the MIDI-style write path, so the
    /// store and the web UIs follow; the values equal the saved ones, so nothing is rewritten on disk.
    pub fn replay_surface(&self, snapshot: &[(u16, f32)]) -> Vec<(u16, f32)> {
        use crate::midi::ParamSink;
        let mut sent = Vec::new();
        for (id, saved) in self.surface.saved_all() {
            let Some(&(_, engine_v)) = snapshot.iter().find(|&&(eid, _)| eid == id) else { continue };
            if engine_v == saved {
                continue;
            }
            info!("surface settings: replaying engine id {id} = {saved} (engine held {engine_v})");
            self.set_engine_value(id, saved);
            sent.push((id, saved));
        }
        sent
    }

    fn get_value(&self, proc_id: i32, param_id: i32) -> Option<f32> {
        self.values.read().ok()?.get(&(proc_id, param_id)).map(|s| s.value)
    }

    fn set_value(&self, proc_id: i32, param_id: i32, v: f32) {
        if let Ok(mut map) = self.values.write() {
            if let Some(state) = map.get_mut(&(proc_id, param_id)) {
                state.value = v;
            }
        }
    }

    /// Store a new normalized value and broadcast it to all
    /// SubscribeToParameterUpdates streams — the one path every writer (gRPC
    /// SetParameterValue, MIDI mapping) must go through so readers and the webapp
    /// never see a value the engine no longer holds.
    fn publish_value(&self, proc_id: i32, param_id: i32, value: f32) {
        self.set_value(proc_id, param_id, value);
        let kind = self.graph.domain_kind(proc_id, param_id);
        let update = pb::ParameterUpdate {
            parameter: Some(pb::ParameterIdentifier { processor_id: proc_id, parameter_id: param_id }),
            normalized_value: value,
            domain_value: to_domain(kind, value),
            formatted_value: format_domain(kind, value),
        };
        let _ = self.notify_tx.send(update);
    }

    /// Call BEFORE the store and the engine change, so no live dump can slip in between unguarded.
    fn note_local_write(&self, engine_id: u16) {
        if let Ok(mut map) = self.local_writes.lock() {
            map.insert(engine_id, Instant::now());
        }
    }

    fn written_recently(&self, engine_id: u16, now: Instant) -> bool {
        self.local_writes.lock().ok()
            .and_then(|m| m.get(&engine_id).copied())
            .is_some_and(|t| now.saturating_duration_since(t) < ENGINE_SYNC_GUARD)
    }

    /// Bring the store in line with a live engine dump and notify the subscribers of what changed, a pot
    /// move in practice. Never writes to the engine: it reports what the engine already holds, so there
    /// is no echo loop.
    pub fn apply_engine_dump(&self, dump: &[(u16, f32)], now: Instant) -> EngineDumpOutcome {
        let mut outcome = EngineDumpOutcome { published: 0, deferred: 0 };
        for &(engine_id, value) in dump {
            if !value.is_finite() {
                continue;
            }
            let Some((proc_id, param_id)) = self.graph.engine_id_to_param(engine_id) else { continue };
            let Some(current) = self.get_value(proc_id, param_id) else { continue };
            if (current - value).abs() <= ENGINE_SYNC_EPSILON {
                continue;
            }
            if self.written_recently(engine_id, now) {
                outcome.deferred += 1;
                continue;
            }
            self.publish_value(proc_id, param_id, value);
            outcome.published += 1;
        }
        outcome
    }

    fn get_bypass(&self, proc_id: i32) -> bool {
        self.bypass.read().ok()
            .and_then(|m| m.get(&proc_id).map(|s| s.bypassed))
            .unwrap_or(false)
    }

    fn set_bypass(&self, proc_id: i32, bypassed: bool) {
        if let Ok(mut map) = self.bypass.write() {
            map.insert(proc_id, ProcState { bypassed });
        }
    }

    /// Apply an engine snapshot to the value store.
    ///
    /// For each (engine_id, value) pair, the reverse map is used to resolve
    /// the (proc_id, param_id).  Only params that are present in the ValueStore
    /// and have a known engine_id mapping are updated; sushi-internal params
    /// (no engine_id) are left at their GraphModel defaults.
    pub fn hydrate_from_snapshot(&self, snapshot: &[(u16, f32)]) {
        let mut count = 0usize;
        for &(engine_id, value) in snapshot {
            if let Some((proc_id, param_id)) = self.graph.engine_id_to_param(engine_id) {
                self.set_value(proc_id, param_id, value);
                count += 1;
            }
        }
        info!("SharedState: hydrated {} params from engine snapshot ({} entries in dump)",
            count, snapshot.len());
    }

    /// Store engine canonical defaults from a 0xFFFE dump.
    ///
    /// Replaces the full engine_defaults map; called once per (re)connect.
    pub fn hydrate_defaults_from_snapshot(&self, snapshot: &[(u16, f32)]) {
        let map: HashMap<u16, f32> = snapshot.iter().copied().collect();
        if let Ok(mut guard) = self.engine_defaults.write() {
            *guard = map;
        }
        info!("SharedState: stored {} engine defaults from 0xFFFE dump", snapshot.len());
    }

    /// Return the canonical default normalized value for a parameter.
    ///
    /// Priority:
    ///   1. Engine-reported default (from 0xFFFE dump) if engine_id is known.
    ///   2. GraphModel `default_norm` (from the config initial_state) as fallback.
    pub fn param_default(&self, param: &crate::graph_model::ParamInfo) -> f32 {
        if let Some(eid) = param.engine_id {
            if let Ok(guard) = self.engine_defaults.read() {
                if let Some(&v) = guard.get(&eid) {
                    return v;
                }
            }
        }
        param.default_norm
    }
}

/// Spawn a background task that watches the control channel's current-state snapshot
/// stream and hydrates `state` each time a new snapshot arrives (initial connect or
/// reconnect).
///
/// This keeps the bridge's value store in sync with the engine without
/// blocking the startup path.  Until the first snapshot arrives, `state`
/// retains its GraphModel defaults (safe fallback).
pub fn spawn_hydration_watcher(state: Arc<SharedState>, mut snapshot_rx: watch::Receiver<Snapshot>) {
    tokio::spawn(async move {
        loop {
            // Wait until the value changes (next snapshot from engine).
            if snapshot_rx.changed().await.is_err() {
                // Sender dropped — bridge is shutting down.
                break;
            }
            let snap = snapshot_rx.borrow().clone();
            if let Some(pairs) = snap {
                state.hydrate_from_snapshot(&pairs);
                state.replay_surface(&pairs);
            }
        }
    });
}

/// Spawn a background task applying the live re-dumps to the value store (see
/// `SharedState::apply_engine_dump`). A dump with deferred ids is looked at again once the guard has
/// passed, because an unchanged engine produces no further dump to do it. By then any write that came
/// after this dump has produced a newer one, and `borrow()` returns the newest.
pub fn spawn_live_sync_watcher(state: Arc<SharedState>, mut live_rx: watch::Receiver<Snapshot>) {
    tokio::spawn(async move {
        let mut retry = false;
        loop {
            if retry {
                if let Ok(Err(_)) = tokio::time::timeout(ENGINE_SYNC_GUARD, live_rx.changed()).await {
                    break;
                }
            } else if live_rx.changed().await.is_err() {
                break;
            }
            let snap = live_rx.borrow().clone();
            retry = match snap {
                Some(pairs) => {
                    let out = state.apply_engine_dump(&pairs, Instant::now());
                    debug!("live sync: {} published, {} deferred", out.published, out.deferred);
                    out.deferred > 0
                }
                None => false,
            };
        }
    });
}

/// Spawn a background task that watches the control channel's 0xFFFE defaults stream
/// and populates `state.engine_defaults` each time a new defaults dump arrives.
///
/// Defaults only change on firmware update; re-fetching on reconnect is harmless.
pub fn spawn_defaults_watcher(state: Arc<SharedState>, mut defaults_rx: watch::Receiver<Snapshot>) {
    tokio::spawn(async move {
        loop {
            if defaults_rx.changed().await.is_err() {
                break;
            }
            let snap = defaults_rx.borrow().clone();
            if let Some(pairs) = snap {
                state.hydrate_defaults_from_snapshot(&pairs);
            }
        }
    });
}

// ── Helpers ────────────────────────────────────────────────────────────────

/// Success CommandStatus.
fn ok_status() -> pb::CommandStatus {
    pb::CommandStatus { status: pb::command_status::Status::Success as i32 }
}

/// Not-found CommandStatus.
fn not_found_status() -> pb::CommandStatus {
    pb::CommandStatus { status: pb::command_status::Status::NotFound as i32 }
}

// ── Per-parameter domain conversion ──────────────────────────────────────────
//
// These functions mirror the engine's normalized→domain conversions in
// `native-preamp/Params.h` (param_conv::* namespace) and
// `native-preamp/InputCore.h` (send_gain::normToLin).
//
// IMPORTANT: if the engine's parameter ranges change (Params.h is updated),
// update these functions to match.  They are display-only; the control path
// sends raw normalized values to the engine unchanged.

/// Linear interpolation: lo + norm * (hi - lo).
#[inline]
fn lerp(norm: f32, lo: f32, hi: f32) -> f32 {
    lo + norm * (hi - lo)
}

/// Graindr grain size, piecewise-linear: 1–50 ms over the first 20% of travel,
/// 50–1000 ms over the rest (continuous at norm=0.2 → 50 ms). MUST match
/// `param_conv::toGrainSize` in native-preamp/Params.h.
fn grain_size_ms(norm: f32) -> f32 {
    if norm <= 0.2 {
        1.0 + norm * 245.0            // 49 / 0.2
    } else {
        50.0 + (norm - 0.2) * 1187.5  // 950 / 0.8
    }
}

/// Send-gain law: norm=0 → -inf dB (hard mute); else dB = -60 + norm*72.
/// Mirrors send_gain::normToLin (Params.h / InputCore.h).
#[inline]
fn send_gain_db(norm: f32) -> Option<f32> {
    // sends/levels capped at 0 dB: -60 + norm*60 (norm 1.0 = 0 dB).
    if norm <= 0.0 { None } else { Some(-60.0 + norm * 60.0) }
}

#[inline]
fn makeup_gain_db(norm: f32) -> Option<f32> {
    // makeup keeps +12 dB boost: -60 + norm*72 (norm 0.8333 = 0 dB, 1.0 = +12 dB).
    if norm <= 0.0 { None } else { Some(-60.0 + norm * 72.0) }
}

/// Format a dB value with sign: "+X.X dB", "0.0 dB", "-X.X dB".
/// Rounds to 1 decimal place first to avoid "-0.0 dB" from float rounding.
fn fmt_db(db: f32) -> String {
    // Round to nearest 0.1 dB to avoid -0.0 artifacts.
    let db_r = (db * 10.0).round() / 10.0;
    if db_r > 0.0 {
        format!("+{:.1} dB", db_r)
    } else if db_r == 0.0 {
        "0.0 dB".to_string()
    } else {
        format!("{:.1} dB", db_r)
    }
}

/// Format a frequency in Hz, switching to kHz above 1000 Hz.
fn fmt_hz(hz: f32) -> String {
    if hz >= 1000.0 {
        format!("{:.2} kHz", hz / 1000.0)
    } else {
        format!("{:.0} Hz", hz)
    }
}

/// Compute the domain (real-unit) value from a normalized 0..1 value and a
/// DomainKind.  Returns `norm` unchanged for kinds without a float domain
/// (Bool, Raw) — callers should use `format_domain` for display.
///
/// Mirrors `native-preamp/Params.h` param_conv::* exactly.
pub fn to_domain(kind: DomainKind, norm: f32) -> f32 {
    match kind {
        DomainKind::Raw         => norm,
        DomainKind::Bool        => norm,
        DomainKind::SendGainLaw => {
            // sends/levels: norm=0 → -inf; else CAPPED dB = -60 + norm*60 (norm 1.0 = 0 dB)
            if norm <= 0.0 { f32::NEG_INFINITY } else { -60.0 + norm * 60.0 }
        }
        DomainKind::MakeupGainLaw => {
            // makeup: norm=0 → -inf; else dB = -60 + norm*72 (norm 0.8333 = 0 dB, 1.0 = +12 dB)
            if norm <= 0.0 { f32::NEG_INFINITY } else { -60.0 + norm * 72.0 }
        }
        DomainKind::StripGainDb  => {
            // norm=0 → -inf (exact mute); else linear dB = -60 + norm*84
            if norm <= 0.0 { f32::NEG_INFINITY } else { lerp(norm, -60.0, 24.0) }
        }
        DomainKind::StripTrimDb  => lerp(norm, -60.0, 12.0),
        DomainKind::EqPm12Db     => lerp(norm, -12.0, 12.0),
        DomainKind::HpFreqHz     => lerp(norm, 10.0, 2000.0),
        DomainKind::HpQ          => lerp(norm, 0.3, 4.0),
        DomainKind::LpFreqHz     => lerp(norm, 20.0, 20000.0),
        DomainKind::LpQ          => lerp(norm, 0.3, 4.0),
        DomainKind::BigKnobFreqHz => lerp(norm, 40.0, 10000.0),
        DomainKind::MosesXoverHz  => lerp(norm, 20.0, 15000.0),
        DomainKind::MosesThreshDb => lerp(norm, -40.0, 0.0),
        DomainKind::MosesRatio    => lerp(norm, 1.0, 16.0),
        DomainKind::MosesAttackMs => lerp(norm, 0.5, 100.0),
        DomainKind::MosesReleaseMs => lerp(norm, 1.0, 1100.0),
        DomainKind::GateThresholdDb => lerp(norm, -80.0, 0.0),
        DomainKind::GateRangeDb     => lerp(norm, 0.0, 80.0),
        DomainKind::GateAttackMs    => 0.1 * 500.0f32.powf(norm),
        DomainKind::GateHoldMs      => lerp(norm, 0.0, 500.0),
        DomainKind::GateReleaseMs   => 5.0 * 400.0f32.powf(norm),
        DomainKind::VerbLfoFreqHz   => 50.0 * 160.0f32.powf(norm),
        DomainKind::VerbLfoQ        => 0.5 * 20.0f32.powf(norm),
        DomainKind::VerbLfoGainDb   => lerp(norm, -15.0, 15.0),
        DomainKind::VerbLfoDepthOct => lerp(norm, 0.0, 4.0),
        DomainKind::VerbLfoRateHz   => 0.05 * 400.0f32.powf(norm),
        DomainKind::PeqFreqHz     => 20.0 * 1000.0f32.powf(norm),
        DomainKind::PeqQ          => 0.3 * (10.0f32 / 0.3).powf(norm),
        DomainKind::SatDrive      => lerp(norm, 1.0, 32.0),
        DomainKind::SatWarmth     => norm,
        DomainKind::Pct100        => norm * 100.0,
        DomainKind::GrainPitchSt  => lerp(norm, -12.0, 12.0),
        DomainKind::GrainFineCt   => lerp(norm, -100.0, 100.0),
        DomainKind::GrainSizeMs   => grain_size_ms(norm),
        DomainKind::GrainStretch  => lerp(norm, 1.0, 4.0),
        DomainKind::FreqHz20_22k  => lerp(norm, 20.0, 22000.0),
        DomainKind::ModFreqHz     => lerp(norm, 0.02, 10.0),
        DomainKind::DubwizeTimeMs       => lerp(norm, 1.0, 2000.0),
        DomainKind::DubwizeTapeDriveDb  => lerp(norm, 0.0, 12.0),
        DomainKind::DubwizeNoiseLevelDb => lerp(norm, -60.0, 0.0),
        DomainKind::FreeverbDirect      => norm,
        // Layer-2 echo parity
        DomainKind::DubwizeFilterFreqHz => lerp(norm, 20.0, 20480.0),
        DomainKind::DubwizeFilterQ      => lerp(norm, 0.707, 5.0),
        DomainKind::DubwizeTapeBias     => norm - 0.5,   // bipolar −0.5..+0.5
        DomainKind::SubroarLpfHz        => lerp(norm, 50.0, 250.0),
        DomainKind::SamplerSpeedX       => lerp(norm, 0.1, 2.0),
        DomainKind::SamplerLowCutHz     => lerp(norm, 20.0, 1000.0),
        DomainKind::DubwizeRouting      => norm,   // enum index; no float domain
        DomainKind::DubwizeModWave      => norm,   // enum index; no float domain
        DomainKind::GrainLowCutHz       => lerp(norm, 20.0, 2000.0),
        DomainKind::ReverbPredelayMs    => lerp(norm, 0.0, 500.0),
        DomainKind::BeatMultiply        => BEAT_MULTIPLY_FACTORS[beat_multiply_index(norm)],
        DomainKind::MasterLimThreshDb  => lerp(norm, -12.0, 0.0),
        DomainKind::MasterLimAttackMs  => lerp(norm, 0.1, 10.0),
        DomainKind::MasterLimReleaseMs => lerp(norm, 10.0, 500.0),
        DomainKind::MasterClipKneeDb   => lerp(norm, -12.0, 0.0),
        DomainKind::MasterClipCeilDb   => lerp(norm, -3.0, 0.0),
        // Larsen killer (story 2.2). Mirrors param_conv::toLarsen* in Params.h.
        DomainKind::LarsenDepthDb      => lerp(norm, -6.0, -36.0),
        DomainKind::LarsenNotchQ       => lerp(norm, 5.0, 120.0),
        DomainKind::LarsenAutoRelease  => LARSEN_AUTO_RELEASE_SECS[larsen_auto_release_index(norm)],
    }
}

/// Larsen auto-release choice table, in SECONDS, index = round(norm*3).
/// Mirrors `param_conv::toLarsenAutoReleaseSec`. Index 0 = 0 s = never release,
/// which is the DEFAULT: a notch that lets go on its own re-opens the howl.
const LARSEN_AUTO_RELEASE_SECS: [f32; 4] = [0.0, 30.0, 120.0, 600.0];
/// Display labels for the same 4 indices.
const LARSEN_AUTO_RELEASE_LABELS: [&str; 4] = ["Off", "30 s", "2 min", "10 min"];
fn larsen_auto_release_index(norm: f32) -> usize {
    ((norm * 3.0).round() as i32).clamp(0, 3) as usize
}

/// Dubwize Beat Multiply choice table (delay-time multiplier per index),
/// mirroring the JUCE `kChoicesBeatMultiply` order. Index = round(norm*8).
const BEAT_MULTIPLY_FACTORS: [f32; 9] =
    [0.25, 1.0/3.0, 0.5, 2.0/3.0, 0.75, 1.0, 1.25, 4.0/3.0, 1.5];
/// Display labels for the same 9 indices — musical fraction notation.
const BEAT_MULTIPLY_LABELS: [&str; 9] =
    ["×1/4", "×1/3", "×1/2", "×2/3", "×3/4", "×1", "×5/4", "×4/3", "×3/2"];
fn beat_multiply_index(norm: f32) -> usize {
    ((norm * 8.0).round() as i32).clamp(0, 8) as usize
}

/// Format a normalized value as a human-readable domain string, given the kind.
/// Mirrors the engine conversions; display-only.
pub fn format_domain(kind: DomainKind, norm: f32) -> String {
    match kind {
        DomainKind::Raw => {
            // Show 4 sig figs, strip trailing zeros.
            let s = format!("{:.4}", norm);
            let s = s.trim_end_matches('0');
            let s = s.trim_end_matches('.');
            s.to_string()
        }
        DomainKind::Bool => {
            if norm > 0.5 { "ON".to_string() } else { "off".to_string() }
        }
        DomainKind::SendGainLaw => {
            match send_gain_db(norm) {
                None     => "-inf dB".to_string(),
                Some(db) => fmt_db(db),
            }
        }
        DomainKind::MakeupGainLaw => {
            match makeup_gain_db(norm) {
                None     => "-inf dB".to_string(),
                Some(db) => fmt_db(db),
            }
        }
        DomainKind::StripGainDb  => {
            // norm=0 → "-inf dB" (exact mute); else linear dB = -60 + norm*84
            if norm <= 0.0 { "-inf dB".to_string() } else { fmt_db(lerp(norm, -60.0, 24.0)) }
        }
        DomainKind::StripTrimDb  => fmt_db(lerp(norm, -60.0, 12.0)),
        DomainKind::EqPm12Db     => fmt_db(lerp(norm, -12.0, 12.0)),
        DomainKind::HpFreqHz     => fmt_hz(lerp(norm, 10.0, 2000.0)),
        DomainKind::HpQ          => format!("{:.2}", lerp(norm, 0.3, 4.0)),
        DomainKind::LpFreqHz     => fmt_hz(lerp(norm, 20.0, 20000.0)),
        DomainKind::LpQ          => format!("{:.2}", lerp(norm, 0.3, 4.0)),
        DomainKind::BigKnobFreqHz => fmt_hz(lerp(norm, 40.0, 10000.0)),
        DomainKind::MosesXoverHz  => fmt_hz(lerp(norm, 20.0, 15000.0)),
        DomainKind::MosesThreshDb => fmt_db(lerp(norm, -40.0, 0.0)),
        DomainKind::MosesRatio    => format!("{:.1}:1", lerp(norm, 1.0, 16.0)),
        DomainKind::MosesAttackMs => {
            let ms = lerp(norm, 0.5, 100.0);
            format!("{:.1} ms", ms)
        }
        DomainKind::MosesReleaseMs => {
            let ms = lerp(norm, 1.0, 1100.0);
            format!("{:.0} ms", ms)
        }
        DomainKind::GateThresholdDb => fmt_db(lerp(norm, -80.0, 0.0)),
        DomainKind::GateRangeDb     => format!("{:.0} dB", lerp(norm, 0.0, 80.0)),   // an amount, no sign
        DomainKind::GateAttackMs    => {
            let ms = 0.1 * 500.0f32.powf(norm);
            if ms < 10.0 { format!("{:.1} ms", ms) } else { format!("{:.0} ms", ms) }
        }
        DomainKind::GateHoldMs      => format!("{:.0} ms", lerp(norm, 0.0, 500.0)),
        DomainKind::GateReleaseMs   => format!("{:.0} ms", 5.0 * 400.0f32.powf(norm)),
        DomainKind::VerbLfoFreqHz   => fmt_hz(50.0 * 160.0f32.powf(norm)),
        DomainKind::VerbLfoQ        => format!("{:.2}", 0.5 * 20.0f32.powf(norm)),
        DomainKind::VerbLfoGainDb   => fmt_db(lerp(norm, -15.0, 15.0)),
        DomainKind::VerbLfoDepthOct => format!("{:.2} oct", lerp(norm, 0.0, 4.0)),
        DomainKind::VerbLfoRateHz   => {
            let hz = 0.05 * 400.0f32.powf(norm);
            if hz < 1.0 { format!("{:.2} Hz", hz) } else { format!("{:.1} Hz", hz) }
        }
        DomainKind::PeqFreqHz     => fmt_hz(20.0 * 1000.0f32.powf(norm)),
        DomainKind::PeqQ          => format!("{:.2}", 0.3 * (10.0f32 / 0.3).powf(norm)),
        DomainKind::SatDrive      => format!("{:.1}", lerp(norm, 1.0, 32.0)),
        DomainKind::SatWarmth     => format!("{:.2}", norm),
        DomainKind::Pct100        => format!("{:.1}%", norm * 100.0),
        DomainKind::GrainPitchSt  => {
            let st = lerp(norm, -12.0, 12.0);
            if st >= 0.0 { format!("+{:.1} st", st) } else { format!("{:.1} st", st) }
        }
        DomainKind::GrainFineCt   => {
            let ct = lerp(norm, -100.0, 100.0);
            if ct >= 0.0 { format!("+{:.1} ct", ct) } else { format!("{:.1} ct", ct) }
        }
        DomainKind::GrainSizeMs   => format!("{:.1} ms", grain_size_ms(norm)),
        DomainKind::GrainStretch  => format!("{:.2}x", lerp(norm, 1.0, 4.0)),
        DomainKind::FreqHz20_22k  => fmt_hz(lerp(norm, 20.0, 22000.0)),
        DomainKind::ModFreqHz     => format!("{:.2} Hz", lerp(norm, 0.02, 10.0)),
        DomainKind::DubwizeTimeMs       => format!("{:.0} ms", lerp(norm, 1.0, 2000.0)),
        DomainKind::DubwizeTapeDriveDb  => fmt_db(lerp(norm, 0.0, 12.0)),
        DomainKind::DubwizeNoiseLevelDb => fmt_db(lerp(norm, -60.0, 0.0)),
        DomainKind::FreeverbDirect      => format!("{:.0}%", norm * 100.0),
        // Layer-2 echo parity
        DomainKind::DubwizeFilterFreqHz => fmt_hz(lerp(norm, 20.0, 20480.0)),
        DomainKind::DubwizeFilterQ      => format!("{:.3}", lerp(norm, 0.707, 5.0)),
        DomainKind::DubwizeTapeBias     => {
            let v = norm - 0.5;
            if v >= 0.0 { format!("+{:.3}", v) } else { format!("{:.3}", v) }
        }
        DomainKind::SubroarLpfHz        => fmt_hz(lerp(norm, 50.0, 250.0)),
        DomainKind::SamplerSpeedX       => format!("{:.2}x", lerp(norm, 0.1, 2.0)),
        DomainKind::SamplerLowCutHz     => fmt_hz(lerp(norm, 20.0, 1000.0)),
        DomainKind::DubwizeRouting => {
            // index = round(norm*2): 0→Feedback, 1→Wet, 2→Input.
            // "Feedback" is the UI display name for the engine's EffectsRouting::Loop (index 0).
            match (norm * 2.0).round() as i32 {
                0 => "Feedback".to_string(),
                2 => "Input".to_string(),
                _ => "Wet".to_string(),
            }
        }
        DomainKind::DubwizeModWave => {
            // index 0→Sine, 1→Triangle (round(norm))
            if norm >= 0.5 { "Triangle".to_string() } else { "Sine".to_string() }
        }
        DomainKind::GrainLowCutHz       => fmt_hz(lerp(norm, 20.0, 2000.0)),
        DomainKind::ReverbPredelayMs    => format!("{:.0} ms", lerp(norm, 0.0, 500.0)),
        DomainKind::BeatMultiply        => BEAT_MULTIPLY_LABELS[beat_multiply_index(norm)].to_string(),
        DomainKind::MasterLimThreshDb  => fmt_db(lerp(norm, -12.0, 0.0)),
        DomainKind::MasterLimAttackMs  => format!("{:.2} ms", lerp(norm, 0.1, 10.0)),
        DomainKind::MasterLimReleaseMs => format!("{:.0} ms", lerp(norm, 10.0, 500.0)),
        DomainKind::MasterClipKneeDb   => fmt_db(lerp(norm, -12.0, 0.0)),
        DomainKind::MasterClipCeilDb   => fmt_db(lerp(norm, -3.0, 0.0)),
        // Larsen killer (story 2.2).
        DomainKind::LarsenDepthDb      => fmt_db(lerp(norm, -6.0, -36.0)),
        DomainKind::LarsenNotchQ       => format!("{:.1}", lerp(norm, 5.0, 120.0)),
        DomainKind::LarsenAutoRelease  =>
            LARSEN_AUTO_RELEASE_LABELS[larsen_auto_release_index(norm)].to_string(),
    }
}

/// Build a `ProcessorInfo` proto from our model.
fn proc_to_proto(p: &ProcInfo) -> pb::ProcessorInfo {
    pb::ProcessorInfo {
        id: p.id,
        label: p.label.clone(),
        name: p.name.clone(),
        parameter_count: p.params.len() as i32,
        program_count: 0,
    }
}

/// Build a `ParameterInfo` proto from our model.
///
/// `default_value` is the canonical normalized default to expose to the webapp
/// (used for double-click reset).  Pass `param.default_norm` as a fallback when
/// engine defaults are not yet available.
fn param_to_proto(param: &crate::graph_model::ParamInfo, default_value: f32) -> pb::ParameterInfo {
    pb::ParameterInfo {
        id: param.id,
        r#type: Some(pb::ParameterType {
            r#type: pb::parameter_type::Type::Float as i32,
        }),
        label: param.label.clone(),
        name: param.name.clone(),
        unit: param.unit.clone(),
        automatable: true,
        min_domain_value: 0.0,
        max_domain_value: 1.0,
        default_value,
    }
}

/// Build the full `FullGraphState` from GraphModel + SharedState.
fn build_full_state(state: &SharedState) -> pb::FullGraphState {
    let graph = &state.graph;
    let mut track_states = Vec::with_capacity(graph.tracks.len());

    for track in &graph.tracks {
        // Build processor full-states for each proc on this track.
        let mut proc_states = Vec::with_capacity(track.processor_ids.len());
        for &proc_id in &track.processor_ids {
            let proc = match graph.processors.iter().find(|p| p.id == proc_id) {
                Some(p) => p,
                None => continue,
            };

            let bypassed = state.get_bypass(proc_id);

            let parameters: Vec<pb::ParameterValueState> = proc.params.iter().map(|param| {
                let v = state.get_value(proc_id, param.id).unwrap_or(param.default_norm);
                let kind = param.domain_kind;
                let default_value = state.param_default(param);
                pb::ParameterValueState {
                    info: Some(param_to_proto(param, default_value)),
                    normalized_value: v,
                    domain_value: to_domain(kind, v),
                    formatted_value: format_domain(kind, v),
                }
            }).collect();

            proc_states.push(pb::ProcessorFullState {
                info: Some(proc_to_proto(proc)),
                bypassed,
                parameters,
                properties: vec![],
            });
        }

        // Build TrackInfo.
        let processors: Vec<pb::ProcessorIdentifier> = track.processor_ids.iter()
            .map(|&id| pb::ProcessorIdentifier { id })
            .collect();

        let track_info = pb::TrackInfo {
            id: track.id,
            label: track.name.clone(),
            name: track.name.clone(),
            channels: 2,
            buses: 1,
            thread: 0,
            r#type: Some(pb::TrackType {
                r#type: pb::track_type::Type::Regular as i32,
            }),
            processors,
        };

        track_states.push(pb::TrackFullState {
            info: Some(track_info),
            processors: proc_states,
        });
    }

    pb::FullGraphState { tracks: track_states }
}

// ── AudioGraphController ──────────────────────────────────────────────────────

pub struct AudioGraphService {
    state: Arc<SharedState>,
}

impl AudioGraphService {
    pub fn new(state: Arc<SharedState>) -> Self {
        AudioGraphService { state }
    }
}

#[tonic::async_trait]
impl pb::audio_graph_controller_server::AudioGraphController for AudioGraphService {
    // ---- Primary RPC (called at hydration) ----

    async fn get_full_state(
        &self,
        _req: Request<pb::GenericVoidValue>,
    ) -> Result<Response<pb::FullGraphState>, Status> {
        debug!("AudioGraph::GetFullState");
        Ok(Response::new(build_full_state(&self.state)))
    }

    // ---- Discovery ----

    async fn get_all_processors(
        &self,
        _req: Request<pb::GenericVoidValue>,
    ) -> Result<Response<pb::ProcessorInfoList>, Status> {
        let processors = self.state.graph.processors.iter()
            .map(proc_to_proto)
            .collect();
        Ok(Response::new(pb::ProcessorInfoList { processors }))
    }

    async fn get_all_tracks(
        &self,
        _req: Request<pb::GenericVoidValue>,
    ) -> Result<Response<pb::TrackInfoList>, Status> {
        let tracks = self.state.graph.tracks.iter().map(|t| {
            let processors = t.processor_ids.iter()
                .map(|&id| pb::ProcessorIdentifier { id })
                .collect();
            pb::TrackInfo {
                id: t.id,
                label: t.name.clone(),
                name: t.name.clone(),
                channels: 2,
                buses: 1,
                thread: 0,
                r#type: Some(pb::TrackType {
                    r#type: pb::track_type::Type::Regular as i32,
                }),
                processors,
            }
        }).collect();
        Ok(Response::new(pb::TrackInfoList { tracks }))
    }

    async fn get_track_id(
        &self,
        req: Request<pb::GenericStringValue>,
    ) -> Result<Response<pb::TrackIdentifierResponse>, Status> {
        let name = req.into_inner().value;
        match self.state.graph.tracks.iter().find(|t| t.name == name) {
            Some(t) => Ok(Response::new(pb::TrackIdentifierResponse {
                status: Some(ok_status()),
                id: t.id,
            })),
            None => Ok(Response::new(pb::TrackIdentifierResponse {
                status: Some(not_found_status()),
                id: 0,
            })),
        }
    }

    async fn get_track_info(
        &self,
        req: Request<pb::TrackIdentifier>,
    ) -> Result<Response<pb::TrackInfoResponse>, Status> {
        let id = req.into_inner().id;
        match self.state.graph.tracks.iter().find(|t| t.id == id) {
            Some(t) => {
                let processors = t.processor_ids.iter()
                    .map(|&pid| pb::ProcessorIdentifier { id: pid })
                    .collect();
                Ok(Response::new(pb::TrackInfoResponse {
                    status: Some(ok_status()),
                    info: Some(pb::TrackInfo {
                        id: t.id,
                        label: t.name.clone(),
                        name: t.name.clone(),
                        channels: 2,
                        buses: 1,
                        thread: 0,
                        r#type: Some(pb::TrackType {
                            r#type: pb::track_type::Type::Regular as i32,
                        }),
                        processors,
                    }),
                }))
            }
            None => Ok(Response::new(pb::TrackInfoResponse {
                status: Some(not_found_status()),
                info: None,
            })),
        }
    }

    async fn get_track_processors(
        &self,
        req: Request<pb::TrackIdentifier>,
    ) -> Result<Response<pb::ProcessorInfoListResponse>, Status> {
        let id = req.into_inner().id;
        match self.state.graph.tracks.iter().find(|t| t.id == id) {
            Some(t) => {
                let processors = t.processor_ids.iter().filter_map(|&pid| {
                    self.state.graph.processors.iter().find(|p| p.id == pid).map(proc_to_proto)
                }).collect();
                Ok(Response::new(pb::ProcessorInfoListResponse {
                    status: Some(ok_status()),
                    processors,
                }))
            }
            None => Ok(Response::new(pb::ProcessorInfoListResponse {
                status: Some(not_found_status()),
                processors: vec![],
            })),
        }
    }

    async fn get_processor_id(
        &self,
        req: Request<pb::GenericStringValue>,
    ) -> Result<Response<pb::ProcessorIdentifierResponse>, Status> {
        let name = req.into_inner().value;
        match self.state.graph.proc_id_by_name(&name) {
            Some(id) => Ok(Response::new(pb::ProcessorIdentifierResponse {
                status: Some(ok_status()),
                id,
            })),
            None => Ok(Response::new(pb::ProcessorIdentifierResponse {
                status: Some(not_found_status()),
                id: 0,
            })),
        }
    }

    async fn get_processor_info(
        &self,
        req: Request<pb::ProcessorIdentifier>,
    ) -> Result<Response<pb::ProcessorInfoResponse>, Status> {
        let id = req.into_inner().id;
        match self.state.graph.processors.iter().find(|p| p.id == id) {
            Some(p) => Ok(Response::new(pb::ProcessorInfoResponse {
                status: Some(ok_status()),
                processor: Some(proc_to_proto(p)),
            })),
            None => Ok(Response::new(pb::ProcessorInfoResponse {
                status: Some(not_found_status()),
                processor: None,
            })),
        }
    }

    // ---- Bypass ----

    async fn get_processor_bypass_state(
        &self,
        req: Request<pb::ProcessorIdentifier>,
    ) -> Result<Response<pb::BoolResponse>, Status> {
        let id = req.into_inner().id;
        let bypassed = self.state.get_bypass(id);
        Ok(Response::new(pb::BoolResponse {
            status: Some(ok_status()),
            value: bypassed,
        }))
    }

    async fn set_processor_bypass_state(
        &self,
        req: Request<pb::ProcessorBypassStateSetRequest>,
    ) -> Result<Response<pb::CommandResponse>, Status> {
        let inner = req.into_inner();
        let proc_id = inner.processor.map(|p| p.id).unwrap_or(0);
        let bypassed = inner.value;
        info!("AudioGraph::SetProcessorBypassState proc={proc_id} bypassed={bypassed}");
        self.state.set_bypass(proc_id, bypassed);
        Ok(Response::new(pb::CommandResponse {
            status: Some(ok_status()),
            id: proc_id,
        }))
    }

    // ---- ProcessorState ----

    async fn get_processor_state(
        &self,
        req: Request<pb::ProcessorIdentifier>,
    ) -> Result<Response<pb::ProcessorStateResponse>, Status> {
        let id = req.into_inner().id;
        let bypassed = self.state.get_bypass(id);
        // Return an empty state (no binary data, no properties) with the bypass flag.
        let state = pb::ProcessorState {
            program_id: None,
            bypassed: Some(pb::OptionalBoolValue { has_value: true, value: bypassed }),
            properties: vec![],
            parameters: vec![],
            binary_data: vec![],
        };
        Ok(Response::new(pb::ProcessorStateResponse {
            status: Some(ok_status()),
            state: Some(state),
        }))
    }

    async fn set_processor_state(
        &self,
        _req: Request<pb::ProcessorStateSetRequest>,
    ) -> Result<Response<pb::CommandResponse>, Status> {
        Ok(Response::new(pb::CommandResponse { status: Some(ok_status()), id: 0 }))
    }

    // ---- SampleTower hot-reload (create/delete processor) ----
    // These are stubbed: we return success but don't actually modify the graph.
    // GetProcessorId is the test the caller polls on — after create, we return
    // the known id of "SampleTower" so the reload loop terminates.

    async fn delete_processor_from_track(
        &self,
        req: Request<pb::DeleteProcessorRequest>,
    ) -> Result<Response<pb::CommandResponse>, Status> {
        let inner = req.into_inner();
        let proc_id = inner.processor.map(|p| p.id).unwrap_or(0);
        info!("AudioGraph::DeleteProcessorFromTrack proc={proc_id} (no-op)");
        Ok(Response::new(pb::CommandResponse { status: Some(ok_status()), id: proc_id }))
    }

    async fn create_processor_on_track(
        &self,
        req: Request<pb::CreateProcessorRequest>,
    ) -> Result<Response<pb::CommandResponse>, Status> {
        let name = req.into_inner().name;
        info!("AudioGraph::CreateProcessorOnTrack name={name} (no-op)");
        Ok(Response::new(pb::CommandResponse { status: Some(ok_status()), id: 0 }))
    }

    // ---- Stubs for track/graph mutation (not needed in prod) ----

    async fn create_track(
        &self,
        _req: Request<pb::CreateTrackRequest>,
    ) -> Result<Response<pb::CommandResponse>, Status> {
        Err(Status::unimplemented("CreateTrack not supported"))
    }

    async fn create_multibus_track(
        &self,
        _req: Request<pb::CreateMultibusTrackRequest>,
    ) -> Result<Response<pb::CommandResponse>, Status> {
        Err(Status::unimplemented("CreateMultibusTrack not supported"))
    }

    async fn create_pre_track(
        &self,
        _req: Request<pb::CreatePreTrackRequest>,
    ) -> Result<Response<pb::CommandResponse>, Status> {
        Err(Status::unimplemented("CreatePreTrack not supported"))
    }

    async fn create_post_track(
        &self,
        _req: Request<pb::CreatePostTrackRequest>,
    ) -> Result<Response<pb::CommandResponse>, Status> {
        Err(Status::unimplemented("CreatePostTrack not supported"))
    }

    async fn move_processor_on_track(
        &self,
        _req: Request<pb::MoveProcessorRequest>,
    ) -> Result<Response<pb::CommandResponse>, Status> {
        Err(Status::unimplemented("MoveProcessorOnTrack not supported"))
    }

    async fn delete_track(
        &self,
        _req: Request<pb::TrackIdentifier>,
    ) -> Result<Response<pb::CommandResponse>, Status> {
        Err(Status::unimplemented("DeleteTrack not supported"))
    }
}

// ── ParameterController ────────────────────────────────────────────────────────

pub struct ParameterService {
    state: Arc<SharedState>,
}

impl ParameterService {
    pub fn new(state: Arc<SharedState>) -> Self {
        ParameterService { state }
    }
}

#[tonic::async_trait]
impl pb::parameter_controller_server::ParameterController for ParameterService {
    // ---- Core set/get ----

    async fn set_parameter_value(
        &self,
        req: Request<pb::ParameterValue>,
    ) -> Result<Response<pb::CommandResponse>, Status> {
        let inner = req.into_inner();
        let ident = inner.parameter.unwrap_or_default();
        let proc_id = ident.processor_id;
        let param_id = ident.parameter_id;
        let value = inner.value.clamp(0.0, 1.0);

        debug!("Param::SetParameterValue proc={proc_id} param={param_id} v={value:.4}");

        let engine_id = self.state.graph.param_to_engine_id(proc_id, param_id);
        if let Some(engine_id) = engine_id {
            self.state.note_local_write(engine_id);
            self.state.note_user_write(engine_id, value);
        }

        // Update in-bridge store + notify every SubscribeToParameterUpdates stream.
        self.state.publish_value(proc_id, param_id, value);

        // Forward to native engine if mapped.
        if let Some(engine_id) = engine_id {
            self.state.ctrl.send(engine_id, value);
        }

        Ok(Response::new(pb::CommandResponse {
            status: Some(ok_status()),
            id: 0,
        }))
    }

    async fn get_parameter_value(
        &self,
        req: Request<pb::ParameterIdentifier>,
    ) -> Result<Response<pb::FloatResponse>, Status> {
        let ident = req.into_inner();
        let v = self.state.get_value(ident.processor_id, ident.parameter_id).unwrap_or(0.0);
        Ok(Response::new(pb::FloatResponse { status: Some(ok_status()), value: v }))
    }

    async fn get_parameter_value_in_domain(
        &self,
        req: Request<pb::ParameterIdentifier>,
    ) -> Result<Response<pb::FloatResponse>, Status> {
        let ident = req.into_inner();
        let v = self.state.get_value(ident.processor_id, ident.parameter_id).unwrap_or(0.0);
        let kind = self.state.graph.domain_kind(ident.processor_id, ident.parameter_id);
        Ok(Response::new(pb::FloatResponse { status: Some(ok_status()), value: to_domain(kind, v) }))
    }

    async fn get_parameter_value_as_string(
        &self,
        req: Request<pb::ParameterIdentifier>,
    ) -> Result<Response<pb::StringResponse>, Status> {
        let ident = req.into_inner();
        let v = self.state.get_value(ident.processor_id, ident.parameter_id).unwrap_or(0.0);
        let kind = self.state.graph.domain_kind(ident.processor_id, ident.parameter_id);
        Ok(Response::new(pb::StringResponse {
            status: Some(ok_status()),
            value: format_domain(kind, v),
        }))
    }

    // ---- Discovery ----

    async fn get_track_parameters(
        &self,
        req: Request<pb::TrackIdentifier>,
    ) -> Result<Response<pb::ParameterInfoListResponse>, Status> {
        let track_id = req.into_inner().id;
        let track = match self.state.graph.tracks.iter().find(|t| t.id == track_id) {
            Some(t) => t,
            None => return Ok(Response::new(pb::ParameterInfoListResponse {
                status: Some(not_found_status()),
                parameters: vec![],
            })),
        };
        // Collect params from all processors on this track.
        let mut parameters = vec![];
        for &pid in &track.processor_ids {
            if let Some(proc) = self.state.graph.processors.iter().find(|p| p.id == pid) {
                parameters.extend(proc.params.iter().map(|param| {
                    param_to_proto(param, self.state.param_default(param))
                }));
            }
        }
        Ok(Response::new(pb::ParameterInfoListResponse {
            status: Some(ok_status()),
            parameters,
        }))
    }

    async fn get_processor_parameters(
        &self,
        req: Request<pb::ProcessorIdentifier>,
    ) -> Result<Response<pb::ParameterInfoListResponse>, Status> {
        let proc_id = req.into_inner().id;
        match self.state.graph.processors.iter().find(|p| p.id == proc_id) {
            Some(proc) => {
                let parameters = proc.params.iter()
                    .map(|param| param_to_proto(param, self.state.param_default(param)))
                    .collect();
                Ok(Response::new(pb::ParameterInfoListResponse {
                    status: Some(ok_status()),
                    parameters,
                }))
            }
            None => Ok(Response::new(pb::ParameterInfoListResponse {
                status: Some(not_found_status()),
                parameters: vec![],
            })),
        }
    }

    async fn get_parameter_id(
        &self,
        req: Request<pb::ParameterIdRequest>,
    ) -> Result<Response<pb::ParameterIdentifierResponse>, Status> {
        let inner = req.into_inner();
        let proc_id = inner.processor.map(|p| p.id).unwrap_or(0);
        let name = inner.parameter_name;
        match self.state.graph.processors.iter().find(|p| p.id == proc_id) {
            Some(proc) => {
                match proc.params.iter().find(|p| p.name == name) {
                    Some(param) => Ok(Response::new(pb::ParameterIdentifierResponse {
                        status: Some(ok_status()),
                        id: Some(pb::ParameterIdentifier {
                            processor_id: proc_id,
                            parameter_id: param.id,
                        }),
                    })),
                    None => Ok(Response::new(pb::ParameterIdentifierResponse {
                        status: Some(not_found_status()),
                        id: None,
                    })),
                }
            }
            None => Ok(Response::new(pb::ParameterIdentifierResponse {
                status: Some(not_found_status()),
                id: None,
            })),
        }
    }

    async fn get_parameter_info(
        &self,
        req: Request<pb::ParameterIdentifier>,
    ) -> Result<Response<pb::ParameterInfoResponse>, Status> {
        let ident = req.into_inner();
        let proc_id = ident.processor_id;
        let param_id = ident.parameter_id;
        match self.state.graph.processors.iter().find(|p| p.id == proc_id) {
            Some(proc) => {
                match proc.params.iter().find(|p| p.id == param_id) {
                    Some(param) => Ok(Response::new(pb::ParameterInfoResponse {
                        status: Some(ok_status()),
                        info: Some(param_to_proto(param, self.state.param_default(param))),
                    })),
                    None => Ok(Response::new(pb::ParameterInfoResponse {
                        status: Some(not_found_status()),
                        info: None,
                    })),
                }
            }
            None => Ok(Response::new(pb::ParameterInfoResponse {
                status: Some(not_found_status()),
                info: None,
            })),
        }
    }

    // ---- Properties (not used by webapp, stubs) ----

    async fn get_track_properties(
        &self,
        _req: Request<pb::TrackIdentifier>,
    ) -> Result<Response<pb::PropertyInfoListResponse>, Status> {
        Ok(Response::new(pb::PropertyInfoListResponse { status: Some(ok_status()), properties: vec![] }))
    }

    async fn get_processor_properties(
        &self,
        _req: Request<pb::ProcessorIdentifier>,
    ) -> Result<Response<pb::PropertyInfoListResponse>, Status> {
        Ok(Response::new(pb::PropertyInfoListResponse { status: Some(ok_status()), properties: vec![] }))
    }

    async fn get_property_id(
        &self,
        _req: Request<pb::PropertyIdRequest>,
    ) -> Result<Response<pb::PropertyIdentifierResponse>, Status> {
        Ok(Response::new(pb::PropertyIdentifierResponse {
            status: Some(not_found_status()),
            id: None,
        }))
    }

    async fn get_property_info(
        &self,
        _req: Request<pb::PropertyIdentifier>,
    ) -> Result<Response<pb::PropertyInfoResponse>, Status> {
        Ok(Response::new(pb::PropertyInfoResponse { status: Some(not_found_status()), info: None }))
    }

    async fn get_property_value(
        &self,
        _req: Request<pb::PropertyIdentifier>,
    ) -> Result<Response<pb::StringResponse>, Status> {
        Ok(Response::new(pb::StringResponse { status: Some(ok_status()), value: String::new() }))
    }

    async fn set_property_value(
        &self,
        _req: Request<pb::PropertyValue>,
    ) -> Result<Response<pb::CommandResponse>, Status> {
        Ok(Response::new(pb::CommandResponse { status: Some(ok_status()), id: 0 }))
    }
}

// ── NotificationController ─────────────────────────────────────────────────────

pub struct NotificationService {
    state: Arc<SharedState>,
    /// Story 7.5 (second review): the parameter stream is the longest-lived surface the SPA holds,
    /// and it kept delivering engine state to a revoked session. Each stream now ends with its
    /// session (password change, logout, TTL).
    auth: Arc<crate::auth::Auth>,
}

impl NotificationService {
    pub fn new(state: Arc<SharedState>, auth: Arc<crate::auth::Auth>) -> Self {
        NotificationService { state, auth }
    }
}

type BoxedStream<T> = Pin<Box<dyn tokio_stream::Stream<Item = Result<T, Status>> + Send + 'static>>;

#[tonic::async_trait]
impl pb::notification_controller_server::NotificationController for NotificationService {
    type SubscribeToParameterUpdatesStream = BoxedStream<pb::ParameterUpdate>;
    type SubscribeToTransportChangesStream = BoxedStream<pb::TransportUpdate>;
    type SubscribeToEngineCpuTimingUpdatesStream = BoxedStream<pb::CpuTimings>;
    type SubscribeToTrackChangesStream = BoxedStream<pb::TrackUpdate>;
    type SubscribeToProcessorChangesStream = BoxedStream<pb::ProcessorUpdate>;
    type SubscribeToPropertyUpdatesStream = BoxedStream<pb::PropertyValue>;
    type SubscribeToAsyncCommandUpdatesStream = BoxedStream<pb::AsyncCommandResponse>;

    async fn subscribe_to_parameter_updates(
        &self,
        req: Request<pb::ParameterNotificationBlocklist>,
    ) -> Result<Response<Self::SubscribeToParameterUpdatesStream>, Status> {
        info!("Notification::SubscribeToParameterUpdates: new subscriber");
        // The session cookie rode the gRPC-Web POST as ordinary metadata; the lease ends the stream
        // when that session ends (story 7.5 AC5, second review).
        let headers = req.metadata().clone().into_headers();
        let mut lease = self.auth.stream_lease(&headers);
        let rx = self.state.notify_tx.subscribe();
        let stream = BroadcastStream::new(rx).filter_map(|res| {
            match res {
                Ok(update) => Some(Ok(update)),
                Err(_) => None, // lagged — skip silently
            }
        });
        // `take_until` is futures-util's (tokio-stream has none): the stream ends when the lease does.
        let stream = futures_util::StreamExt::take_until(stream, async move { lease.ended().await });
        Ok(Response::new(Box::pin(stream)))
    }

    async fn subscribe_to_transport_changes(
        &self,
        _req: Request<pb::GenericVoidValue>,
    ) -> Result<Response<Self::SubscribeToTransportChangesStream>, Status> {
        // Never emit — return a stream that immediately ends.
        let stream = tokio_stream::empty::<Result<pb::TransportUpdate, Status>>();
        Ok(Response::new(Box::pin(stream)))
    }

    async fn subscribe_to_engine_cpu_timing_updates(
        &self,
        _req: Request<pb::GenericVoidValue>,
    ) -> Result<Response<Self::SubscribeToEngineCpuTimingUpdatesStream>, Status> {
        let stream = tokio_stream::empty::<Result<pb::CpuTimings, Status>>();
        Ok(Response::new(Box::pin(stream)))
    }

    async fn subscribe_to_track_changes(
        &self,
        _req: Request<pb::GenericVoidValue>,
    ) -> Result<Response<Self::SubscribeToTrackChangesStream>, Status> {
        let stream = tokio_stream::empty::<Result<pb::TrackUpdate, Status>>();
        Ok(Response::new(Box::pin(stream)))
    }

    async fn subscribe_to_processor_changes(
        &self,
        _req: Request<pb::GenericVoidValue>,
    ) -> Result<Response<Self::SubscribeToProcessorChangesStream>, Status> {
        let stream = tokio_stream::empty::<Result<pb::ProcessorUpdate, Status>>();
        Ok(Response::new(Box::pin(stream)))
    }

    async fn subscribe_to_property_updates(
        &self,
        _req: Request<pb::PropertyNotificationBlocklist>,
    ) -> Result<Response<Self::SubscribeToPropertyUpdatesStream>, Status> {
        let stream = tokio_stream::empty::<Result<pb::PropertyValue, Status>>();
        Ok(Response::new(Box::pin(stream)))
    }

    async fn subscribe_to_async_command_updates(
        &self,
        _req: Request<pb::GenericVoidValue>,
    ) -> Result<Response<Self::SubscribeToAsyncCommandUpdatesStream>, Status> {
        let stream = tokio_stream::empty::<Result<pb::AsyncCommandResponse, Status>>();
        Ok(Response::new(Box::pin(stream)))
    }
}

// ── KeyboardController ─────────────────────────────────────────────────────────

pub struct KeyboardService {
    ctrl: crate::control_channel::ControlChannel,
}

impl KeyboardService {
    pub fn new(ctrl: crate::control_channel::ControlChannel) -> Self {
        Self { ctrl }
    }
}

#[tonic::async_trait]
impl pb::keyboard_controller_server::KeyboardController for KeyboardService {
    async fn send_note_on(
        &self,
        req: Request<pb::NoteOnRequest>,
    ) -> Result<Response<pb::CommandResponse>, Status> {
        let inner = req.into_inner();
        info!("Keyboard::SendNoteOn track={} note={} vel={}",
            inner.track.map(|t| t.id).unwrap_or(0), inner.note, inner.velocity);
        self.ctrl.note_on(inner.note as u8);
        Ok(Response::new(pb::CommandResponse { status: Some(ok_status()), id: 0 }))
    }

    async fn send_note_off(
        &self,
        req: Request<pb::NoteOffRequest>,
    ) -> Result<Response<pb::CommandResponse>, Status> {
        let inner = req.into_inner();
        info!("Keyboard::SendNoteOff track={} note={}",
            inner.track.map(|t| t.id).unwrap_or(0), inner.note);
        self.ctrl.note_off(inner.note as u8);
        Ok(Response::new(pb::CommandResponse { status: Some(ok_status()), id: 0 }))
    }

    async fn send_note_aftertouch(
        &self,
        _req: Request<pb::NoteAftertouchRequest>,
    ) -> Result<Response<pb::CommandResponse>, Status> {
        Ok(Response::new(pb::CommandResponse { status: Some(ok_status()), id: 0 }))
    }

    async fn send_aftertouch(
        &self,
        _req: Request<pb::NoteModulationRequest>,
    ) -> Result<Response<pb::CommandResponse>, Status> {
        Ok(Response::new(pb::CommandResponse { status: Some(ok_status()), id: 0 }))
    }

    async fn send_pitch_bend(
        &self,
        _req: Request<pb::NoteModulationRequest>,
    ) -> Result<Response<pb::CommandResponse>, Status> {
        Ok(Response::new(pb::CommandResponse { status: Some(ok_status()), id: 0 }))
    }

    async fn send_modulation(
        &self,
        _req: Request<pb::NoteModulationRequest>,
    ) -> Result<Response<pb::CommandResponse>, Status> {
        Ok(Response::new(pb::CommandResponse { status: Some(ok_status()), id: 0 }))
    }
}

// ── SystemController ───────────────────────────────────────────────────────────

pub struct SystemService;

#[tonic::async_trait]
impl pb::system_controller_server::SystemController for SystemService {
    async fn get_sushi_version(
        &self,
        _req: Request<pb::GenericVoidValue>,
    ) -> Result<Response<pb::GenericStringValue>, Status> {
        Ok(Response::new(pb::GenericStringValue { value: "nexus-bridge/1.0".into() }))
    }

    async fn get_sushi_api_version(
        &self,
        _req: Request<pb::GenericVoidValue>,
    ) -> Result<Response<pb::GenericStringValue>, Status> {
        Ok(Response::new(pb::GenericStringValue { value: "1.0".into() }))
    }

    async fn get_build_info(
        &self,
        _req: Request<pb::GenericVoidValue>,
    ) -> Result<Response<pb::SushiBuildInfo>, Status> {
        Ok(Response::new(pb::SushiBuildInfo {
            version: "nexus-bridge/1.0".into(),
            build_options: vec![],
            audio_buffer_size: 32,
            commit_hash: env!("CARGO_PKG_VERSION").into(),
            build_date: "2026-06-17".into(),
        }))
    }

    async fn get_input_audio_channel_count(
        &self,
        _req: Request<pb::GenericVoidValue>,
    ) -> Result<Response<pb::GenericIntValue>, Status> {
        Ok(Response::new(pb::GenericIntValue { value: 4 }))
    }

    async fn get_output_audio_channel_count(
        &self,
        _req: Request<pb::GenericVoidValue>,
    ) -> Result<Response<pb::GenericIntValue>, Status> {
        Ok(Response::new(pb::GenericIntValue { value: 2 }))
    }
}

// ── TransportController ────────────────────────────────────────────────────────

pub struct TransportService;

#[tonic::async_trait]
impl pb::transport_controller_server::TransportController for TransportService {
    async fn get_samplerate(
        &self,
        _req: Request<pb::GenericVoidValue>,
    ) -> Result<Response<pb::GenericFloatValue>, Status> {
        Ok(Response::new(pb::GenericFloatValue { value: 48000.0 }))
    }

    async fn get_playing_mode(
        &self,
        _req: Request<pb::GenericVoidValue>,
    ) -> Result<Response<pb::PlayingMode>, Status> {
        Ok(Response::new(pb::PlayingMode {
            mode: pb::playing_mode::Mode::Playing as i32,
        }))
    }

    async fn get_sync_mode(
        &self,
        _req: Request<pb::GenericVoidValue>,
    ) -> Result<Response<pb::SyncMode>, Status> {
        Ok(Response::new(pb::SyncMode {
            mode: pb::sync_mode::Mode::Internal as i32,
        }))
    }

    async fn get_time_signature(
        &self,
        _req: Request<pb::GenericVoidValue>,
    ) -> Result<Response<pb::TimeSignature>, Status> {
        Ok(Response::new(pb::TimeSignature { numerator: 4, denominator: 4 }))
    }

    async fn get_tempo(
        &self,
        _req: Request<pb::GenericVoidValue>,
    ) -> Result<Response<pb::GenericFloatValue>, Status> {
        Ok(Response::new(pb::GenericFloatValue { value: 120.0 }))
    }

    async fn set_tempo(
        &self,
        req: Request<pb::GenericFloatValue>,
    ) -> Result<Response<pb::CommandResponse>, Status> {
        info!("Transport::SetTempo {}", req.into_inner().value);
        Ok(Response::new(pb::CommandResponse { status: Some(ok_status()), id: 0 }))
    }

    async fn set_playing_mode(
        &self,
        _req: Request<pb::PlayingMode>,
    ) -> Result<Response<pb::CommandResponse>, Status> {
        Ok(Response::new(pb::CommandResponse { status: Some(ok_status()), id: 0 }))
    }

    async fn set_sync_mode(
        &self,
        _req: Request<pb::SyncMode>,
    ) -> Result<Response<pb::CommandResponse>, Status> {
        Ok(Response::new(pb::CommandResponse { status: Some(ok_status()), id: 0 }))
    }

    async fn set_time_signature(
        &self,
        _req: Request<pb::TimeSignature>,
    ) -> Result<Response<pb::CommandResponse>, Status> {
        Ok(Response::new(pb::CommandResponse { status: Some(ok_status()), id: 0 }))
    }
}

/// MIDI mapping → engine, through the bridge store (story 6.1 fix, 2026-10-29).
/// The engine always gets the value; the store + notification follow whenever the
/// engine id has a (processor, parameter) behind it in the graph (an id the graph
/// does not expose is still forwarded, as the raw send always was).
impl crate::midi::ParamSink for SharedState {
    fn set_engine_value(&self, engine_id: u16, norm: f32) {
        let norm = if norm.is_finite() { norm.clamp(0.0, 1.0) } else { return };
        self.note_local_write(engine_id);
        self.note_user_write(engine_id, norm);
        self.ctrl.send(engine_id, norm);
        if let Some((proc_id, param_id)) = self.graph.engine_id_to_param(engine_id) {
            self.publish_value(proc_id, param_id, norm);
        }
    }
}

// ── Tests ──────────────────────────────────────────────────────────────────────

#[cfg(test)]
mod tests {
    use super::*;
    use crate::control_channel::ControlChannel;
    use crate::graph_model::GraphModel;
    use crate::graph_model::engine_id as E;

    async fn make_state() -> Arc<SharedState> {
        let graph = Arc::new(GraphModel::build());
        let ctrl = ControlChannel::start("127.0.0.1:19999"); // port that won't be open
        SharedState::new(graph, ctrl)
    }

    // ── Before first snapshot: GraphModel defaults are served ─────────────────

    #[tokio::test]
    async fn before_snapshot_defaults_are_served() {
        let state = make_state().await;
        // Moses Band 1 Threshold default is 0.5 (from graph_model).
        let graph = &state.graph;
        let prc = graph.processors.iter().find(|p| p.name == "Moses").unwrap();
        let par = prc.params.iter().find(|p| p.name == "Band 1 Threshold").unwrap();
        let v = state.get_value(prc.id, par.id).unwrap();
        assert!((v - 0.5).abs() < 1e-5,
            "default threshold should be 0.5, got {v}");
    }

    // ── hydrate_from_snapshot: engine_id 203 → Moses Band 1 Threshold ─────────

    #[tokio::test]
    async fn hydrate_moses_threshold_203_to_1_0() {
        let state = make_state().await;
        // Construct a minimal snapshot with only engine_id=203 set to 1.0.
        let snapshot: Vec<(u16, f32)> = vec![(E::MOSES_BAND1_THRESHOLD, 1.0f32)];
        state.hydrate_from_snapshot(&snapshot);

        let graph = &state.graph;
        let prc = graph.processors.iter().find(|p| p.name == "Moses").unwrap();
        let par = prc.params.iter().find(|p| p.name == "Band 1 Threshold").unwrap();
        let v = state.get_value(prc.id, par.id).unwrap();
        assert!(
            (v - 1.0).abs() < 1e-6,
            "after hydrate, Moses/Band 1 Threshold should be 1.0, got {v}"
        );
    }

    #[tokio::test]
    async fn hydrate_full_snapshot_updates_all_mapped_params() {
        let state = make_state().await;
        // Build a snapshot where every entry has value = engine_id / (COUNT-1).
        let snapshot: Vec<(u16, f32)> = (0u16..E::COUNT)
            .map(|i| (i, (i as f32) / ((E::COUNT - 1) as f32)))
            .collect();
        state.hydrate_from_snapshot(&snapshot);

        let graph = &state.graph;
        // Spot-check a few known mappings.
        let cases: &[(&str, &str, u16)] = &[
            ("Moses",     "Band 1 Threshold", E::MOSES_BAND1_THRESHOLD),
            ("Moses",     "Band 4 Release",   E::MOSES_BAND4_RELEASE),
            ("input_strip", "EQ Low",           7),
            ("sends_a",   "gain_5",            E::SENDS_A_G5),
            ("dubwize",   "Mix",              E::DUBWIZE_MIX),
        ];
        for (proc_name, param_name, eid) in cases {
            let prc = graph.processors.iter().find(|p| p.name == *proc_name).unwrap();
            let par = prc.params.iter().find(|p| p.name == *param_name).unwrap();
            let v = state.get_value(prc.id, par.id).unwrap();
            let expected = (*eid as f32) / ((E::COUNT - 1) as f32);
            assert!(
                (v - expected).abs() < 1e-5,
                "{proc_name}/{param_name} (eid {eid}): expected {expected}, got {v}"
            );
        }
    }

    #[tokio::test]
    async fn hydrate_unknown_engine_ids_are_ignored() {
        let state = make_state().await;
        // A snapshot with only unknown ids should leave everything at defaults.
        let snapshot: Vec<(u16, f32)> = vec![(9000u16, 0.99f32), (0xFFFFu16, 0.5f32)];
        state.hydrate_from_snapshot(&snapshot); // must not panic

        let graph = &state.graph;
        let prc = graph.processors.iter().find(|p| p.name == "Moses").unwrap();
        let par = prc.params.iter().find(|p| p.name == "Band 1 Threshold").unwrap();
        let v = state.get_value(prc.id, par.id).unwrap();
        assert!((v - 0.5).abs() < 1e-5, "unknown ids should leave defaults intact");
    }

    // ── Fix C: master_eq param names must match frontend ──────────────────────

    #[test]
    fn master_eq_31hz_band_resolves() {
        let graph = GraphModel::build();
        let prc = graph.processors.iter().find(|p| p.name == "master_eq").unwrap();
        let par = prc.params.iter().find(|p| p.name == "31 Hz");
        assert!(par.is_some(), "master_eq param '31 Hz' must exist (Fix C)");
        let par = par.unwrap();
        assert_eq!(par.id, 0);
    }

    #[test]
    fn master_eq_all_13_names_exact() {
        let graph = GraphModel::build();
        let prc = graph.processors.iter().find(|p| p.name == "master_eq").unwrap();
        let expected = &[
            "31 Hz", "40 Hz", "50 Hz", "63 Hz", "80 Hz", "125 Hz", "250 Hz",
            "500 Hz", "1 kHz", "2 kHz", "4 kHz", "8 kHz", "16 kHz",
        ];
        assert_eq!(prc.params.len(), 13, "master_eq must have exactly 13 params");
        for (i, &name) in expected.iter().enumerate() {
            assert_eq!(prc.params[i].name, name,
                "master_eq band {} should be '{}', got '{}'", i, name, prc.params[i].name);
        }
    }

    #[test]
    fn master_dynamics_has_eight_params_in_order() {
        let graph = GraphModel::build();
        let prc = graph.processors.iter().find(|p| p.name == "master_dynamics").unwrap();
        // "Meter Tap" (METER_TAP_PRE) is the concurrently-merged gain-LED meter
        // tap toggle; the master-dynamics knobs follow it (ids 3..7).
        let expected = ["Limiter", "Soft Clip", "Meter Tap", "Threshold", "Attack", "Release", "Knee", "Ceiling"];
        assert_eq!(prc.params.len(), 8, "master_dynamics must have 8 params");
        for (i, &name) in expected.iter().enumerate() {
            assert_eq!(prc.params[i].name, name,
                "master_dynamics param {} should be '{}', got '{}'", i, name, prc.params[i].name);
        }
    }

    // ── Larsen feedback killer domains (story 2.2) ─────────────────────────────

    // The depth law DESCENDS: norm 0 is the SHALLOWEST notch (-6 dB), norm 1 the
    // deepest (-36 dB). Mirrors param_conv::toLarsenDepthDb.
    #[test]
    fn larsen_depth_law_descends_from_minus_6_to_minus_36() {
        assert_eq!(format_domain(DomainKind::LarsenDepthDb, 0.0), "-6.0 dB");
        assert_eq!(format_domain(DomainKind::LarsenDepthDb, 1.0), "-36.0 dB");
        // the documented default: norm 0.4 = -18 dB
        assert_eq!(format_domain(DomainKind::LarsenDepthDb, 0.4), "-18.0 dB");
    }

    #[test]
    fn larsen_notch_q_spans_5_to_120() {
        assert_eq!(to_domain(DomainKind::LarsenNotchQ, 0.0), 5.0);
        assert_eq!(to_domain(DomainKind::LarsenNotchQ, 1.0), 120.0);
        // the documented default: norm 0.30434783 = Q 40 (the engine's defaultNorm())
        let q = to_domain(DomainKind::LarsenNotchQ, 0.30434783);
        assert!((q - 40.0).abs() < 1e-5, "norm 0.30434783 should be Q 40, got {q}");
    }

    // 4 discrete positions, index = round(norm*3). Index 0 = off is the DEFAULT.
    #[test]
    fn larsen_auto_release_has_four_positions() {
        for (norm, label, secs) in [
            (0.0,     "Off",    0.0),
            (1.0/3.0, "30 s",   30.0),
            (2.0/3.0, "2 min",  120.0),
            (1.0,     "10 min", 600.0),
        ] {
            assert_eq!(format_domain(DomainKind::LarsenAutoRelease, norm), label);
            assert_eq!(to_domain(DomainKind::LarsenAutoRelease, norm), secs);
        }
    }

    // Out-of-range norms must clamp, not panic on the index.
    #[test]
    fn larsen_auto_release_index_clamps() {
        assert_eq!(format_domain(DomainKind::LarsenAutoRelease, -1.0), "Off");
        assert_eq!(format_domain(DomainKind::LarsenAutoRelease, 2.0), "10 min");
    }

    // The killer's defaults, as an operator would read them off the webapp.
    #[test]
    fn larsen_defaults_format() {
        let graph = GraphModel::build();
        let prc = graph.processors.iter().find(|p| p.name == "larsen").unwrap();
        let fmt = |name: &str| {
            let p = prc.params.iter().find(|p| p.name == name).unwrap();
            format_domain(p.domain_kind, p.default_norm)
        };
        assert_eq!(fmt("Killer C"), "off");
        assert_eq!(fmt("Killer D"), "off");
        assert_eq!(fmt("Max Depth"), "-18.0 dB");
        assert_eq!(fmt("Auto Release"), "Off");
        assert_eq!(fmt("Clear"), "off", "the trigger must rest un-fired");
    }

    // ── Fix B: domain formatting ───────────────────────────────────────────────

    #[test]
    fn send_gain_norm_0_formats_minus_inf_db() {
        assert_eq!(format_domain(DomainKind::SendGainLaw, 0.0), "-inf dB");
    }

    #[test]
    fn send_gain_norm_1_formats_0_db() {
        // sends are now CAPPED at 0 dB: -60 + 1.0 * 60 = 0.0 dB (no +12 boost).
        let s = format_domain(DomainKind::SendGainLaw, 1.0);
        assert_eq!(s, "0.0 dB", "capped send_gain norm 1.0 should format as '0.0 dB', got '{s}'");
    }

    #[test]
    fn makeup_gain_norm_0_8333_formats_0_db_and_1_plus_12() {
        // makeup keeps the +12 boost law: 0.8333 = 0 dB, 1.0 = +12 dB.
        assert_eq!(format_domain(DomainKind::MakeupGainLaw, 0.8333333), "0.0 dB");
        assert_eq!(format_domain(DomainKind::MakeupGainLaw, 1.0), "+12.0 dB");
    }

    #[test]
    fn eq_pm12_norm_0_5_formats_0_db() {
        let s = format_domain(DomainKind::EqPm12Db, 0.5);
        assert_eq!(s, "0.0 dB");
    }

    #[test]
    fn eq_pm12_norm_1_0_formats_plus_12_db() {
        let s = format_domain(DomainKind::EqPm12Db, 1.0);
        assert_eq!(s, "+12.0 dB");
    }

    #[test]
    fn eq_pm12_norm_0_0_formats_minus_12_db() {
        let s = format_domain(DomainKind::EqPm12Db, 0.0);
        assert_eq!(s, "-12.0 dB");
    }

    #[test]
    fn moses_xover_250hz_norm_formats_correctly() {
        // 250 Hz → norm = (250 - 20) / 14980 ≈ 0.015354
        let norm = (250.0f32 - 20.0) / 14980.0;
        let s = format_domain(DomainKind::MosesXoverHz, norm);
        // fmt_hz: 250 < 1000 → "250 Hz"
        assert_eq!(s, "250 Hz");
    }

    #[test]
    fn moses_ratio_0_2_formats_4_to_1() {
        // norm=0.2 → ratio = 1 + 0.2*15 = 4.0 :1
        let s = format_domain(DomainKind::MosesRatio, 0.2);
        assert_eq!(s, "4.0:1");
    }

    #[test]
    fn bool_on_off() {
        assert_eq!(format_domain(DomainKind::Bool, 1.0), "ON");
        assert_eq!(format_domain(DomainKind::Bool, 0.0), "off");
        assert_eq!(format_domain(DomainKind::Bool, 0.5), "off"); // boundary: > 0.5
        assert_eq!(format_domain(DomainKind::Bool, 0.51), "ON");
    }

    #[test]
    fn master_dynamics_defaults_format() {
        // Default norms map to the current DSP constants.
        assert_eq!(format_domain(DomainKind::MasterLimThreshDb, 0.916667), "-1.0 dB");
        assert_eq!(format_domain(DomainKind::MasterLimAttackMs, 0.090909), "1.00 ms");
        assert_eq!(format_domain(DomainKind::MasterLimReleaseMs, 0.142857), "80 ms");
        assert_eq!(format_domain(DomainKind::MasterClipKneeDb, 0.75), "-3.0 dB");
        assert_eq!(format_domain(DomainKind::MasterClipCeilDb, 1.0), "0.0 dB");
    }

    #[test]
    fn grain_size_piecewise_format() {
        // 1–50 ms over the first 20%, 50–1000 ms over the rest (must match
        // param_conv::toGrainSize in the engine).
        assert_eq!(format_domain(DomainKind::GrainSizeMs, 0.0), "1.0 ms");
        assert_eq!(format_domain(DomainKind::GrainSizeMs, 0.2), "50.0 ms");   // breakpoint
        assert_eq!(format_domain(DomainKind::GrainSizeMs, 1.0), "1000.0 ms");
        assert_eq!(format_domain(DomainKind::GrainSizeMs, 0.097959), "25.0 ms"); // default
    }

    #[tokio::test]
    async fn hydrate_sushi_internal_params_keep_defaults() {
        // sends_a/gain_1 has engine_id=60.  After hydration with value=0.0, it
        // should be 0.0.  But fxA_bus_return/gain (no engine_id) must stay at
        // its default 1.0 (0 dB, capped send law).
        let state = make_state().await;
        let snapshot: Vec<(u16, f32)> = vec![(E::SENDS_A_G1, 0.0f32)]; // sends_a/gain_1
        state.hydrate_from_snapshot(&snapshot);

        let graph = &state.graph;

        // Hydrated param (has engine_id).
        let sends_a = graph.processors.iter().find(|p| p.name == "sends_a").unwrap();
        let g1 = sends_a.params.iter().find(|p| p.name == "gain_1").unwrap();
        let v = state.get_value(sends_a.id, g1.id).unwrap();
        assert!((v - 0.0).abs() < 1e-6, "sends_a/gain_1 should be 0.0 after hydration");

        // Internal-only param (no engine_id) — must keep default.
        let fxa = graph.processors.iter().find(|p| p.name == "fxA_bus_return").unwrap();
        let g = fxa.params.iter().find(|p| p.name == "gain").unwrap();
        let v2 = state.get_value(fxa.id, g.id).unwrap();
        assert!(
            (v2 - 1.0).abs() < 1e-5,
            "fxA_bus_return/gain should stay at default 1.0 (0 dB), got {v2}"
        );
    }

    // ── StripGainDb: 0% = -inf dB (exact mute) ────────────────────────────────

    #[test]
    fn strip_gain_norm_0_to_domain_is_neg_infinity() {
        let v = to_domain(DomainKind::StripGainDb, 0.0);
        assert!(v.is_infinite() && v < 0.0,
            "StripGainDb to_domain(0.0) must be -inf, got {v}");
    }

    #[test]
    fn strip_gain_norm_0_formats_minus_inf_db() {
        let s = format_domain(DomainKind::StripGainDb, 0.0);
        assert_eq!(s, "-inf dB",
            "StripGainDb format_domain(0.0) must be '-inf dB', got '{s}'");
    }

    #[test]
    fn strip_gain_norm_0_7142857_formats_0_db() {
        // norm for 0 dB: (0 - (-60)) / (24 - (-60)) = 60/84 ≈ 0.7142857
        let norm = 60.0f32 / 84.0f32;
        let s = format_domain(DomainKind::StripGainDb, norm);
        assert_eq!(s, "0.0 dB",
            "StripGainDb format_domain(0.7142857) must be '0.0 dB', got '{s}'");
    }

    #[test]
    fn strip_gain_norm_1_formats_plus_24_db() {
        let s = format_domain(DomainKind::StripGainDb, 1.0);
        assert_eq!(s, "+24.0 dB",
            "StripGainDb format_domain(1.0) must be '+24.0 dB', got '{s}'");
    }

    #[test]
    fn strip_gain_small_positive_norm_is_not_muted() {
        // Any norm > 0 must NOT produce -inf dB (only exact 0 is muted).
        let v = to_domain(DomainKind::StripGainDb, 1e-4);
        assert!(v.is_finite(),
            "StripGainDb to_domain(1e-4) must be finite, got {v}");
    }

    // ── default_value in ParameterInfo ───────────────────────────────────────

    /// Before any 0xFFFE dump, param_default falls back to GraphModel default_norm.
    #[tokio::test]
    async fn param_default_before_dump_uses_graph_model_default() {
        let state = make_state().await;
        let graph = &state.graph;
        let prc = graph.processors.iter().find(|p| p.name == "Moses").unwrap();
        let par = prc.params.iter().find(|p| p.name == "Band 1 Threshold").unwrap();
        // No 0xFFFE dump yet — should return GraphModel default_norm.
        let d = state.param_default(par);
        assert!(
            (d - par.default_norm).abs() < 1e-6,
            "before dump, param_default should equal default_norm ({:.4}), got {d:.4}",
            par.default_norm,
        );
    }

    /// After a 0xFFFE dump, param_default returns the engine value for mapped params.
    #[tokio::test]
    async fn param_default_after_dump_uses_engine_value_for_mapped_param() {
        let state = make_state().await;
        // Moses Band 1 Threshold = engine_id 203.  Feed engine default = 1.0.
        let defaults_snap: Vec<(u16, f32)> = vec![(E::MOSES_BAND1_THRESHOLD, 1.0f32)];
        state.hydrate_defaults_from_snapshot(&defaults_snap);

        let graph = &state.graph;
        let prc = graph.processors.iter().find(|p| p.name == "Moses").unwrap();
        let par = prc.params.iter().find(|p| p.name == "Band 1 Threshold").unwrap();
        let d = state.param_default(par);
        assert!(
            (d - 1.0).abs() < 1e-6,
            "after 0xFFFE dump, Moses/Band1Threshold default should be 1.0, got {d}"
        );
    }

    /// param_to_proto carries default_value = 1.0 for Moses Band 1 Threshold after dump.
    #[tokio::test]
    async fn param_to_proto_carries_engine_default_value() {
        let state = make_state().await;
        // Feed engine default 1.0 for engine_id 203 (Moses Band 1 Threshold).
        state.hydrate_defaults_from_snapshot(&[(E::MOSES_BAND1_THRESHOLD, 1.0f32)]);

        let graph = &state.graph;
        let prc = graph.processors.iter().find(|p| p.name == "Moses").unwrap();
        let par = prc.params.iter().find(|p| p.name == "Band 1 Threshold").unwrap();
        let info = param_to_proto(par, state.param_default(par));
        assert!(
            (info.default_value - 1.0).abs() < 1e-6,
            "ParameterInfo.default_value should be 1.0 after dump, got {}", info.default_value
        );
    }

    #[test]
    fn dubwize_routing_labels() {
        assert_eq!(format_domain(DomainKind::DubwizeRouting, 0.0), "Feedback");
        assert_eq!(format_domain(DomainKind::DubwizeRouting, 0.5), "Wet");
        assert_eq!(format_domain(DomainKind::DubwizeRouting, 1.0), "Input");
    }

    #[test]
    fn dubwize_mod_wave_labels() {
        assert_eq!(format_domain(DomainKind::DubwizeModWave, 0.0), "Sine");
        assert_eq!(format_domain(DomainKind::DubwizeModWave, 1.0), "Triangle");
    }

    /// Sushi-internal params (no engine_id) keep GraphModel default_norm as default_value.
    #[tokio::test]
    async fn param_default_for_unmapped_param_stays_at_graph_model_default() {
        let state = make_state().await;
        // Feed a full defaults dump (won't affect unmapped params).
        let defaults: Vec<(u16, f32)> = (0u16..E::COUNT).map(|i| (i, 0.99f32)).collect();
        state.hydrate_defaults_from_snapshot(&defaults);

        // fxA_bus_return/gain has no engine_id.
        let graph = &state.graph;
        let fxa = graph.processors.iter().find(|p| p.name == "fxA_bus_return").unwrap();
        let g = fxa.params.iter().find(|p| p.name == "gain").unwrap();
        assert!(g.engine_id.is_none(), "fxA_bus_return/gain must have no engine_id");
        let d = state.param_default(g);
        assert!(
            (d - g.default_norm).abs() < 1e-5,
            "unmapped param default should stay at default_norm {:.4}, got {d:.4}",
            g.default_norm,
        );
    }

    /// Input EQ param (e.g. input_strip/EQ Low = engine_id 7) gets 0.5 default from engine.
    #[tokio::test]
    async fn param_default_input_eq_low_from_engine() {
        let state = make_state().await;
        // Feed engine default 0.5 for engine_id 7 (input_strip/EQ Low).
        state.hydrate_defaults_from_snapshot(&[(7u16, 0.5f32)]);

        let graph = &state.graph;
        let prc = graph.processors.iter().find(|p| p.name == "input_strip").unwrap();
        let par = prc.params.iter().find(|p| p.name == "EQ Low").unwrap();
        let info = param_to_proto(par, state.param_default(par));
        assert!(
            (info.default_value - 0.5).abs() < 1e-6,
            "input_strip/EQ Low default_value should be 0.5, got {}", info.default_value
        );
    }

    // ── Live engine dump (pots write straight into the engine) ──────────────

    #[tokio::test]
    async fn engine_dump_publishes_what_changed_and_only_that() {
        let state = make_state().await;
        let mut rx = state.notify_tx.subscribe();
        let (proc_id, param_id) = state.graph.engine_id_to_param(E::STRIP_A_GAIN).unwrap();
        let same = state.get_value(proc_id, param_id).unwrap();
        let out = state.apply_engine_dump(&[(E::STRIP_A_GAIN, same)], Instant::now());
        assert_eq!(out, EngineDumpOutcome { published: 0, deferred: 0 });
        assert!(rx.try_recv().is_err(), "an unchanged value is not news");

        let out = state.apply_engine_dump(&[(E::STRIP_A_GAIN, 0.42), (9999, 0.5)], Instant::now());
        assert_eq!(out, EngineDumpOutcome { published: 1, deferred: 0 });
        assert!((state.get_value(proc_id, param_id).unwrap() - 0.42).abs() < 1e-6);
        let upd = rx.try_recv().expect("a ParameterUpdate must be broadcast");
        assert!((upd.normalized_value - 0.42).abs() < 1e-6);
        assert!(!upd.formatted_value.is_empty(), "formatted like a webapp set");
    }

    #[tokio::test]
    async fn engine_dump_leaves_a_fresh_local_write_alone_then_catches_up() {
        let state = make_state().await;
        let (proc_id, param_id) = state.graph.engine_id_to_param(E::STRIP_A_GAIN).unwrap();
        let before = state.get_value(proc_id, param_id).unwrap();
        state.note_local_write(E::STRIP_A_GAIN);
        let now = Instant::now();
        let out = state.apply_engine_dump(&[(E::STRIP_A_GAIN, 0.9)], now);
        assert_eq!(out, EngineDumpOutcome { published: 0, deferred: 1 });
        assert_eq!(state.get_value(proc_id, param_id).unwrap(), before);
        let later = now + ENGINE_SYNC_GUARD + Duration::from_millis(1);
        let out = state.apply_engine_dump(&[(E::STRIP_A_GAIN, 0.9)], later);
        assert_eq!(out, EngineDumpOutcome { published: 1, deferred: 0 });
    }

    #[tokio::test]
    async fn engine_dump_ignores_non_finite_values() {
        let state = make_state().await;
        let out = state.apply_engine_dump(&[(E::STRIP_A_GAIN, f32::NAN)], Instant::now());
        assert_eq!(out, EngineDumpOutcome { published: 0, deferred: 0 });
    }

    // End to end against a fake engine on a real socket: a value changing in the engine reaches the
    // subscribers, and the bridge never writes a parameter back (no echo loop).
    #[tokio::test]
    async fn a_pot_move_in_the_engine_reaches_subscribers_without_any_write_back() {
        use std::sync::atomic::{AtomicUsize, Ordering};
        use tokio::io::{AsyncReadExt, AsyncWriteExt};

        let listener = tokio::net::TcpListener::bind("127.0.0.1:0").await.unwrap();
        let addr = listener.local_addr().unwrap().to_string();
        let engine: Arc<Mutex<f32>> = Arc::new(Mutex::new(0.25));
        let param_writes = Arc::new(AtomicUsize::new(0));
        let dumps = Arc::new(AtomicUsize::new(0));
        {
            let (engine, param_writes, dumps) = (engine.clone(), param_writes.clone(), dumps.clone());
            tokio::spawn(async move {
                let (mut sock, _) = listener.accept().await.unwrap();
                let mut frame = [0u8; 6];
                while sock.read_exact(&mut frame).await.is_ok() {
                    let id = u16::from_le_bytes([frame[0], frame[1]]);
                    if id == 0xFFFF || id == 0xFFFE {
                        dumps.fetch_add(1, Ordering::SeqCst);
                        let value = *engine.lock().unwrap();
                        let mut reply = 1u16.to_le_bytes().to_vec();
                        reply.extend_from_slice(&E::STRIP_A_GAIN.to_le_bytes());
                        reply.extend_from_slice(&value.to_le_bytes());
                        sock.write_all(&reply).await.unwrap();
                    } else {
                        param_writes.fetch_add(1, Ordering::SeqCst);
                    }
                }
            });
        }

        let ctrl = ControlChannel::start(&addr);
        let live = ctrl.live_rx();
        let state = SharedState::new(Arc::new(GraphModel::build()), ctrl);
        let mut rx = state.notify_tx.subscribe();
        spawn_live_sync_watcher(Arc::clone(&state), live);

        // The first live dump brings the store to 0.25 (no hydration watcher in this test).
        tokio::time::timeout(Duration::from_secs(3), async {
            loop {
                let upd = rx.recv().await.unwrap();
                if (upd.normalized_value - 0.25).abs() < 1e-6 { break; }
            }
        }).await.expect("first dump applied");

        // The pot moves: the engine holds a new value, nobody asked the bridge.
        *engine.lock().unwrap() = 0.75;
        let upd = tokio::time::timeout(Duration::from_secs(3), rx.recv()).await
            .expect("update in time").unwrap();
        assert!((upd.normalized_value - 0.75).abs() < 1e-6);

        // Quiet from here on: it keeps polling, publishes nothing, and has never written anything.
        let polled = dumps.load(Ordering::SeqCst);
        tokio::time::sleep(Duration::from_millis(350)).await;
        assert!(dumps.load(Ordering::SeqCst) > polled, "still polling");
        assert!(rx.try_recv().is_err(), "an unchanged dump publishes nothing");
        assert_eq!(param_writes.load(Ordering::SeqCst), 0, "no echo into the engine");
    }

    // ── ParamSink (MIDI-driven values) ─────────────────────────────────────────
    // A value the MIDI mapping pushes to the engine must be visible to gRPC readers
    // (GetParameterValue) and broadcast to SubscribeToParameterUpdates, exactly like
    // a SetParameterValue from the webapp. Measured stale before the fix (2026-10-29):
    // the engine held 0.5039 while the bridge still answered 0.25.

    #[tokio::test]
    async fn engine_value_set_from_midi_is_visible_and_notified() {
        use crate::midi::ParamSink;
        let state = make_state().await;
        let mut rx = state.notify_tx.subscribe();
        let (proc_id, param_id) = state.graph.engine_id_to_param(E::STRIP_A_GAIN).unwrap();
        state.set_engine_value(E::STRIP_A_GAIN, 0.75);
        let v = state.get_value(proc_id, param_id).unwrap();
        assert!((v - 0.75).abs() < 1e-6, "cache must follow the MIDI move, got {v}");
        let upd = rx.try_recv().expect("a ParameterUpdate must be broadcast");
        let id = upd.parameter.expect("identifier");
        assert_eq!((id.processor_id, id.parameter_id), (proc_id, param_id));
        assert!((upd.normalized_value - 0.75).abs() < 1e-6);
        assert!(!upd.formatted_value.is_empty(), "formatted like a webapp set");
    }

    #[tokio::test]
    async fn engine_value_for_an_id_outside_the_graph_is_forwarded_but_not_notified() {
        use crate::midi::ParamSink;
        let state = make_state().await;
        let mut rx = state.notify_tx.subscribe();
        state.set_engine_value(u16::MAX - 1, 0.5); // no (proc, param) behind it
        assert!(rx.try_recv().is_err(), "nothing to notify for an unmapped id");
    }

    // ── Faceplate LED brightness: a device setting (surface.json), 2026-11-14 ──────────────

    async fn make_state_with_surface(saved: f32) -> (Arc<SharedState>, Arc<SurfaceSettings>) {
        let surface = SurfaceSettings::in_memory();
        surface.note_user_write(E::LED_BRIGHTNESS, saved);
        let graph = Arc::new(GraphModel::build());
        let ctrl = ControlChannel::start("127.0.0.1:19999");
        (SharedState::with_surface(graph, ctrl, Arc::clone(&surface)), surface)
    }

    /// The engine restarted on its own: it dumps its default. The bridge replays the saved value, and
    /// neither the hydration nor a live re-dump ever overwrites what the operator saved.
    #[tokio::test]
    async fn replay_does_not_overwrite_saved() {
        let (state, surface) = make_state_with_surface(0.3).await;
        let snap = vec![(E::LED_BRIGHTNESS, 0.70711f32)];
        state.hydrate_from_snapshot(&snap);
        assert_eq!(state.replay_surface(&snap), vec![(E::LED_BRIGHTNESS, 0.3)]);
        assert_eq!(surface.saved(E::LED_BRIGHTNESS).unwrap(), 0.3);
        state.apply_engine_dump(&snap, Instant::now() + Duration::from_secs(60));
        assert_eq!(surface.saved(E::LED_BRIGHTNESS).unwrap(), 0.3, "an engine re-dump is not a user write");
    }

    /// Engine already at the saved value (bridge restarted alone): nothing to replay.
    #[tokio::test]
    async fn replay_skips_when_engine_already_holds_it() {
        let (state, _surface) = make_state_with_surface(0.3).await;
        assert!(state.replay_surface(&[(E::LED_BRIGHTNESS, 0.3)]).is_empty());
        assert!(state.replay_surface(&[(E::STRIP_A_GAIN, 0.1)]).is_empty(), "no LED id in the dump");
    }

    /// A MIDI move on the brightness is a user write and is saved; any other id is not.
    #[tokio::test]
    async fn midi_write_of_brightness_is_saved() {
        use crate::midi::ParamSink;
        let (state, surface) = make_state_with_surface(0.3).await;
        state.set_engine_value(E::LED_BRIGHTNESS, 0.9);
        assert_eq!(surface.saved(E::LED_BRIGHTNESS).unwrap(), 0.9);
        state.set_engine_value(E::LED_RAINBOW, 1.0);
        state.set_engine_value(E::STRIP_A_GAIN, 0.2);
        assert_eq!(surface.saved(E::LED_BRIGHTNESS).unwrap(), 0.9);
    }

    /// A web UI write (SetParameterValue) of the brightness is saved; the rainbow never is.
    #[tokio::test]
    async fn grpc_write_of_brightness_is_saved_rainbow_is_not() {
        use pb::parameter_controller_server::ParameterController;
        let (state, surface) = make_state_with_surface(0.3).await;
        let svc = ParameterService::new(Arc::clone(&state));
        let set = |eid: u16, v: f32| {
            let (proc_id, param_id) = state.graph.engine_id_to_param(eid).unwrap();
            Request::new(pb::ParameterValue {
                parameter: Some(pb::ParameterIdentifier { processor_id: proc_id, parameter_id: param_id }),
                value: v,
            })
        };
        svc.set_parameter_value(set(E::LED_BRIGHTNESS, 0.8)).await.unwrap();
        assert_eq!(surface.saved(E::LED_BRIGHTNESS).unwrap(), 0.8);
        svc.set_parameter_value(set(E::LED_RAINBOW, 1.0)).await.unwrap();
        assert_eq!(surface.saved(E::LED_BRIGHTNESS).unwrap(), 0.8);
        // The replay brings the store (and so every web UI) back to the saved value.
        assert_eq!(state.replay_surface(&[(E::LED_BRIGHTNESS, 0.70711)]), vec![(E::LED_BRIGHTNESS, 0.8)]);
        let (p, q) = state.graph.engine_id_to_param(E::LED_BRIGHTNESS).unwrap();
        assert_eq!(state.get_value(p, q), Some(0.8));
    }

    /// Palette colours are replayed exactly: a change of one step of blue (6e-8) is not swallowed by
    /// ENGINE_SYNC_EPSILON, and a colour the engine already holds is not resent.
    #[tokio::test]
    async fn replay_is_exact_for_colours() {
        use crate::surface_settings::color_norm;
        let (state, surface) = make_state_with_surface(0.3).await;
        surface.note_user_write(E::LED_COLOR_GREEN, color_norm(0x00FF01));
        surface.note_user_write(E::LED_CLIP_MODE, 0.5);
        let snap = vec![
            (E::LED_BRIGHTNESS, 0.3f32),
            (E::LED_COLOR_GREEN, color_norm(0x00FF00)),
            (E::LED_COLOR_RED, color_norm(0xFF0000)),
            (E::LED_CLIP_MODE, 0.0),
        ];
        let sent = state.replay_surface(&snap);
        assert_eq!(sent, vec![(E::LED_COLOR_GREEN, color_norm(0x00FF01)), (E::LED_CLIP_MODE, 0.5)]);
    }

    /// A web UI write of a colour or the clip mode is saved like the brightness.
    #[tokio::test]
    async fn grpc_write_of_palette_is_saved() {
        use crate::surface_settings::color_norm;
        use pb::parameter_controller_server::ParameterController;
        let (state, surface) = make_state_with_surface(0.3).await;
        let svc = ParameterService::new(Arc::clone(&state));
        for (eid, v) in [(E::LED_COLOR_RED, color_norm(0x0000FF)), (E::LED_CLIP_MODE, 1.0)] {
            let (proc_id, param_id) = state.graph.engine_id_to_param(eid).unwrap();
            svc.set_parameter_value(Request::new(pb::ParameterValue {
                parameter: Some(pb::ParameterIdentifier { processor_id: proc_id, parameter_id: param_id }),
                value: v,
            })).await.unwrap();
        }
        assert_eq!(surface.saved(E::LED_COLOR_RED), Some(color_norm(0x0000FF)));
        assert_eq!(surface.saved(E::LED_CLIP_MODE), Some(1.0));
    }
}
