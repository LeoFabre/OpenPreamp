// SPDX-License-Identifier: PolyForm-Shield-1.0.0
//! USB-MIDI-in mapping engine — bridge side (story 6.1, AD-9 / AD-10).
//!
//! The bridge (not the engine) owns USB-MIDI-in: it reads ALSA events, applies a
//! device-global `midi-map.json`, and emits `ParamId` sets through the bridge's
//! [`ParamSink`] (`SharedState`: value store + `ParameterUpdate` broadcast + engine). This module is the pure, host-testable core of
//! that feature — the schema, the loader (with graceful degradation), and the
//! resolver that turns a raw MIDI event into `(engine_id, normalized value)`.
//!
//! The pure core (schema/loader/resolver, `MappingEngine`) plus the streaming
//! [`MidiParser`] are host-testable with no ALSA. The ALSA ingest ([`spawn_ingest`])
//! is the rawmidi path — Task 1 resolved the EVL kernel to **rawmidi, not snd-seq**
//! (`snd_rawmidi`/`snd_usbmidi_lib` loaded, no active `snd_seq`; see the story's
//! Debug Log). It links `libasound`, so a build now needs the ALSA dev lib (native
//! for the host test, arm64 for the cross-build — `build-bridge-aarch64.sh`).
//!
//! Contract notes:
//! * `target` binds a `ParamId` **name, lowercased** (`"strip_a_gain"`), validated
//!   against the build-generated [`engine_id::NAMES`] table — the drift-proof surface.
//! * `source.device` is the ALSA client **name**, never its id (ids are reassigned
//!   on replug). Bindings survive replug/reboot because of this.
//! * Every resolved value is clamped finite in `[0,1]` before it can be sent — the
//!   engine's `ControlServer` guard is not relied on alone (NaN-latch regression,
//!   deferred-work.md).
//! * Schema shape is the AD-10 pinned schema; unknown JSON keys are ignored
//!   (forward-compat, AD-12 pattern) rather than rejected.

use std::collections::HashMap;
use std::path::{Path, PathBuf};
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::{Arc, Mutex};
#[cfg(target_os = "linux")]
use std::time::Duration;

use serde::{Deserialize, Serialize};
use tokio::sync::broadcast;
use tracing::{info, warn};

use crate::graph_model::engine_id;

/// A CC or note event. `signbit`/`twos`/`signbit2` only matter for relative CCs.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Deserialize, Serialize)]
#[serde(rename_all = "lowercase")]
pub enum EventKind {
    Cc,
    Note,
}

/// Absolute (position) vs relative (endless-encoder delta) interpretation.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Deserialize, Default)]
#[serde(rename_all = "lowercase")]
pub enum Mode {
    #[default]
    Absolute,
    Relative,
}

/// The three incompatible endless-encoder conventions. No controller declares its
/// own, so a relative binding MUST name one (story 6.2 detects it during learn).
#[derive(Debug, Clone, Copy, PartialEq, Eq, Deserialize)]
#[serde(rename_all = "lowercase")]
pub enum Encoding {
    Signbit,
    Twos,
    Signbit2,
}

/// One event source: an ALSA client (by name) + a specific MIDI address.
#[derive(Debug, Clone, Deserialize)]
pub struct Source {
    /// ALSA client NAME, e.g. `"APC40 mkII"`.
    pub device: String,
    #[serde(rename = "type")]
    pub kind: EventKind,
    pub channel: u8,
    pub number: u8,
}

fn default_range() -> [f32; 2] {
    [0.0, 1.0]
}

/// One binding as written in `midi-map.json` (AD-10 pinned schema). `range` maps
/// the source into normalized param space; a reversed range (`lo > hi`) inverts —
/// there is deliberately no separate `invert` field (keeps the pinned schema minimal).
#[derive(Debug, Clone, Deserialize)]
pub struct Binding {
    pub source: Source,
    /// `ParamId` name, lowercased.
    pub target: String,
    #[serde(default)]
    pub mode: Mode,
    #[serde(default)]
    pub encoding: Option<Encoding>,
    #[serde(default = "default_range")]
    pub range: [f32; 2],
}

/// Highest `schema_version` this build knows how to interpret. A higher value in
/// the file is loaded best-effort (unknown keys are ignored for forward-compat)
/// but warned about — a bump signals a reshape this build may misread.
const MAX_SCHEMA_VERSION: u32 = 1;

/// Top-level `midi-map.json` document.
#[derive(Debug, Clone, Deserialize)]
pub struct MidiMap {
    pub schema_version: u32,
    #[serde(default)]
    pub mappings: Vec<Binding>,
}

/// A decoded MIDI event handed to the resolver. `value` is the CC value or the note
/// velocity (0 for note-off). The device name is passed alongside (per ALSA port).
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct MidiEvent {
    pub kind: EventKind,
    pub channel: u8,
    pub number: u8,
    pub value: u8,
}

/// A validated binding with its `ParamId` already resolved to a u16 and its
/// relative accumulator. Only bindings that pass validation become one of these.
#[derive(Debug, Clone)]
struct ResolvedBinding {
    source: Source,
    engine_id: u16,
    mode: Mode,
    encoding: Option<Encoding>,
    range: [f32; 2],
    /// Endless-encoder position in `[0,1]`, advanced by relative deltas.
    accum: f32,
}

/// Decode a relative-encoder CC value into a signed tick delta.
///
/// The three families a controller might use (none self-describing):
/// * `signbit`   — bit 6 is direction (set = clockwise/+); low 6 bits = magnitude.
///                 `0x41 -> +1`, `0x01 -> -1`.
/// * `twos`      — two's complement: `0x01..0x3F -> +1..+63`, `0x7F..0x41 -> -1..-63`.
/// * `signbit2`  — binary offset around `0x40`: delta = value − 0x40. `0x41 -> +1`.
pub fn decode_relative(enc: Encoding, value: u8) -> i32 {
    let v = value as i32;
    match enc {
        Encoding::Signbit => {
            let mag = v & 0x3F;
            if v & 0x40 != 0 {
                mag
            } else {
                -mag
            }
        }
        Encoding::Twos => {
            if v < 0x40 {
                v
            } else {
                v - 0x80
            }
        }
        Encoding::Signbit2 => v - 0x40,
    }
}

#[inline]
fn lerp(a: f32, b: f32, t: f32) -> f32 {
    a + (b - a) * t
}

/// Map a 7-bit absolute value into the binding's normalized range. A reversed range
/// (`lo > hi`) inverts the control.
pub fn map_absolute(value: u8, range: [f32; 2]) -> f32 {
    lerp(range[0], range[1], value as f32 / 127.0)
}

/// The relative accumulator step: one tick = 1/128 of the full range. Endless
/// encoders are feel, not calibration; this is a reasonable default resolution.
const REL_STEP: f32 = 1.0 / 128.0;

/// Holds the active map (as validated/resolved bindings) plus the name→id table,
/// and applies incoming events. On a bad reload it keeps the previous bindings.
pub struct MappingEngine {
    names: HashMap<String, u16>,
    bindings: Vec<ResolvedBinding>,
    schema_version: u32,
    /// Per-binding validation notes from the last successful load (surfaced to 6.2).
    warnings: Vec<String>,
    /// Parse error from the last FAILED reload (previous bindings kept). `None` when
    /// the current bindings are from a clean load.
    last_error: Option<String>,
}

impl Default for MappingEngine {
    fn default() -> Self {
        Self::new()
    }
}

/// Device config directory. `NEXUS_CONFIG_DIR` overrides it (default `/data/nexus/config`, the
/// Epic-5 partition). On today's device `/data` does not exist yet — dev sets
/// `NEXUS_CONFIG_DIR=$HOME/.nexus/config`.
pub fn config_dir() -> PathBuf {
    // `ok().filter(non-empty)` so `NEXUS_CONFIG_DIR=""` falls back to the
    // default instead of resolving files against the CWD.
    let dir = std::env::var("NEXUS_CONFIG_DIR")
        .ok()
        .filter(|s| !s.is_empty())
        .unwrap_or_else(|| "/data/nexus/config".to_string());
    PathBuf::from(dir)
}

impl MappingEngine {
    /// Empty engine: no bindings, feature idle. Never fails.
    pub fn new() -> Self {
        let names = engine_id::NAMES
            .iter()
            .map(|(n, id)| ((*n).to_string(), *id))
            .collect();
        Self {
            names,
            bindings: Vec::new(),
            schema_version: 0,
            warnings: Vec::new(),
            last_error: None,
        }
    }

    /// Canonical `midi-map.json` path (see [`config_dir`] for the directory).
    pub fn config_path() -> PathBuf {
        config_dir().join("midi-map.json")
    }

    /// Load from a file. A **missing/unreadable** file → empty ruleset (feature idle).
    /// A **present but malformed** file keeps the previous in-memory bindings (see
    /// [`load_from_str`](Self::load_from_str)).
    pub fn load_file(&mut self, path: &Path) {
        match std::fs::read_to_string(path) {
            Ok(text) => {
                let _ = self.load_from_str(&text);
            }
            // Absent/unreadable: idle, not an error to keep-previous over.
            Err(_) => self.go_idle(),
        }
    }

    /// Drop to the idle ruleset (no bindings, no error) — the missing/absent-file
    /// state. Used by `load_file` and by callers that read the file themselves
    /// (e.g. the async `/api/midi/reload` handler reads off the lock, then applies
    /// the result under it).
    pub fn go_idle(&mut self) {
        self.bindings.clear();
        self.schema_version = 0;
        self.warnings.clear();
        self.last_error = None;
    }

    /// Parse + validate a map document. On **parse failure** the previous bindings
    /// are kept untouched, `last_error` is set, and `Err` is returned — never a wipe,
    /// never a panic. On success, each binding is validated:
    /// * `mode: relative` without `encoding` → skipped (undecodable).
    /// * unknown `target` name → skipped.
    /// Skips are recorded in `warnings`; surviving bindings replace the active set.
    pub fn load_from_str(&mut self, json: &str) -> Result<(), String> {
        let raw: MidiMap = match serde_json::from_str(json) {
            Ok(m) => m,
            Err(e) => {
                let msg = format!("midi-map.json parse error: {e}");
                self.last_error = Some(msg.clone());
                return Err(msg);
            }
        };

        let mut warnings = Vec::new();
        if raw.schema_version > MAX_SCHEMA_VERSION {
            warnings.push(format!(
                "schema_version {} is newer than this build supports ({}) — loading best-effort; some bindings may be misread",
                raw.schema_version, MAX_SCHEMA_VERSION
            ));
        }

        let mut resolved = Vec::with_capacity(raw.mappings.len());
        for (i, b) in raw.mappings.into_iter().enumerate() {
            if b.mode == Mode::Relative && b.encoding.is_none() {
                warnings.push(format!(
                    "binding {i} (target '{}'): mode 'relative' requires 'encoding' — skipped",
                    b.target
                ));
                continue;
            }
            // MIDI channels are 0..15 and CC/note numbers 0..127; a binding outside
            // that can never match a parsed event, so flag it instead of silently
            // carrying a dead rule.
            if b.source.channel > 15 || b.source.number > 127 {
                warnings.push(format!(
                    "binding {i} (target '{}'): channel {} / number {} out of MIDI range (0..15 / 0..127) — skipped",
                    b.target, b.source.channel, b.source.number
                ));
                continue;
            }
            match self.names.get(&b.target) {
                Some(&id) => {
                    // Carry the endless-encoder position across a reload for a binding
                    // whose source+target+mode are unchanged, so 6.2's save→reload
                    // does not snap every relative control back to range-low.
                    let accum = self
                        .bindings
                        .iter()
                        .find(|o| {
                            o.engine_id == id
                                && o.mode == b.mode
                                && o.encoding == b.encoding
                                && o.source.kind == b.source.kind
                                && o.source.channel == b.source.channel
                                && o.source.number == b.source.number
                                && o.source.device == b.source.device
                        })
                        .map(|o| o.accum)
                        .unwrap_or(0.0);
                    resolved.push(ResolvedBinding {
                        source: b.source,
                        engine_id: id,
                        mode: b.mode,
                        encoding: b.encoding,
                        range: b.range,
                        accum,
                    });
                }
                None => warnings.push(format!(
                    "binding {i}: unknown target '{}' — skipped",
                    b.target
                )),
            }
        }

        self.bindings = resolved;
        self.schema_version = raw.schema_version;
        self.warnings = warnings;
        self.last_error = None;
        Ok(())
    }

    /// Resolve an event from `device` into every matching `(engine_id, norm)`, advancing relative
    /// accumulators. One source may drive several targets (the learn UI's many-to-many option).
    /// A binding whose result is not finite is skipped; every `norm` is clamped finite `[0,1]`.
    pub fn resolve(&mut self, device: &str, ev: MidiEvent) -> Vec<(u16, f32)> {
        let mut out = Vec::new();
        for b in self.bindings.iter_mut() {
            if b.source.device == device
                && b.source.kind == ev.kind
                && b.source.channel == ev.channel
                && b.source.number == ev.number
            {
                let norm = match b.mode {
                    Mode::Absolute => map_absolute(ev.value, b.range),
                    Mode::Relative => {
                        // `encoding` guaranteed present by load-time validation.
                        let enc = b.encoding.expect("relative binding without encoding");
                        let delta = decode_relative(enc, ev.value);
                        b.accum = (b.accum + delta as f32 * REL_STEP).clamp(0.0, 1.0);
                        lerp(b.range[0], b.range[1], b.accum)
                    }
                };
                if norm.is_finite() {
                    out.push((b.engine_id, norm.clamp(0.0, 1.0)));
                }
            }
        }
        out
    }

    pub fn binding_count(&self) -> usize {
        self.bindings.len()
    }

    pub fn warnings(&self) -> &[String] {
        &self.warnings
    }

    pub fn last_error(&self) -> Option<&str> {
        self.last_error.as_deref()
    }
}

// ── Streaming MIDI byte parser ───────────────────────────────────────────────

/// Turns a raw rawmidi byte stream into the CC / note events the resolver wants.
///
/// Rawmidi hands us bytes, not messages: running status (a data byte with no fresh
/// status reuses the last channel-voice status), interleaved single-byte system
/// real-time messages (`0xF8..=0xFF`, which must NOT disturb running status), and
/// system-common messages (`0xF0..=0xF7`, which clear it). This is a tiny state
/// machine that handles those and emits only CC (`0xB0`) and note-on/off
/// (`0x90`/`0x80`); everything else (pitch-bend, aftertouch, program-change,
/// SysEx) is consumed and dropped. Pure + host-testable — no ALSA.
#[derive(Debug, Default)]
pub struct MidiParser {
    /// Last channel-voice status byte (running status); 0 = none held.
    status: u8,
    /// Data bytes collected for the in-flight message.
    data: [u8; 2],
    /// How many data bytes collected so far.
    have: u8,
    /// How many data bytes the current status needs (1 or 2).
    need: u8,
}

impl MidiParser {
    pub fn new() -> Self {
        Self::default()
    }

    /// Feed one byte; returns a decoded event when one completes.
    pub fn push(&mut self, byte: u8) -> Option<MidiEvent> {
        if byte >= 0xF8 {
            // System real-time: single byte, interleaves anywhere, leaves running
            // status untouched.
            return None;
        }
        if byte >= 0x80 {
            if (0xF0..=0xF7).contains(&byte) {
                // System common: clears running status, no channel message.
                self.status = 0;
                self.have = 0;
                self.need = 0;
                return None;
            }
            // Channel-voice status byte.
            self.status = byte;
            self.have = 0;
            self.need = match byte & 0xF0 {
                0xC0 | 0xD0 => 1, // program-change / channel-pressure
                _ => 2,           // note off/on, poly-AT, CC, pitch-bend
            };
            return None;
        }
        // Data byte.
        if self.status == 0 {
            return None; // no status held (garbage / mid-SysEx) — ignore
        }
        self.data[self.have as usize] = byte;
        self.have += 1;
        if self.have < self.need {
            return None;
        }
        self.have = 0; // message complete; running status stays for the next one
        let channel = self.status & 0x0F;
        match self.status & 0xF0 {
            0xB0 => Some(MidiEvent {
                kind: EventKind::Cc,
                channel,
                number: self.data[0],
                value: self.data[1],
            }),
            0x90 => Some(MidiEvent {
                kind: EventKind::Note,
                channel,
                number: self.data[0],
                value: self.data[1], // note-on velocity (0 = release, per convention)
            }),
            0x80 => Some(MidiEvent {
                kind: EventKind::Note,
                channel,
                number: self.data[0],
                value: 0, // note-off → range low (Task 5)
            }),
            _ => None, // pitch-bend / aftertouch / program-change: consumed, ignored
        }
    }
}

/// Where a resolved MIDI value goes. In the bridge this is `SharedState` (which updates
/// the gRPC-visible value store, broadcasts a `ParameterUpdate` AND forwards to the
/// engine) — never the raw `ControlChannel` on its own: sending straight to the engine
/// left `GetParameterValue` and the webapp with the pre-MIDI value until the next
/// re-hydration (measured 2026-10-29: engine at 0.5039, bridge still answering 0.25).
pub trait ParamSink: Send + Sync {
    fn set_engine_value(&self, engine_id: u16, norm: f32);
}

/// The per-event pipeline, shared by every reader thread and host-testable without
/// ALSA: publish to the learn bus (always), then — unless the learn gate is armed —
/// resolve against the live map and hand the normalized value to the sink.
pub fn handle_event(
    map: &Mutex<MappingEngine>,
    device_name: &str,
    ev: MidiEvent,
    learn_tx: &broadcast::Sender<LearnEvent>,
    learn_gate: &AtomicBool,
    sink: &dyn ParamSink,
) {
    // Always publish to the learn bus — 6.2's MIDI monitor. Free even with
    // zero subscribers; drops (Lagged) are the consumer's problem.
    let _ = learn_tx.send(LearnEvent {
        device: device_name.to_string(),
        kind: ev.kind,
        channel: ev.channel,
        number: ev.number,
        value: ev.value,
    });

    // Learn-mode gate (6.2): when armed, a moved control must feed the learn
    // UI but NOT drive audio (Ableton behavior). 6.1 leaves it off.
    if learn_gate.load(Ordering::Relaxed) {
        return;
    }

    // panic="abort" ⇒ the Mutex can never be poisoned (no unwinding), so
    // this lock never errors.
    for (id, norm) in map.lock().unwrap().resolve(device_name, ev) {
        sink.set_engine_value(id, norm); // normalized 0..1, guarded path
    }
}

// ── ALSA rawmidi ingest (Task 6/7) ───────────────────────────────────────────

/// A decoded event published on the learn bus. Built for story 6.2's MIDI-learn
/// UI (the `/ws/midi-learn` handler + learn-mode toggle); serialized to JSON per
/// event on that WS. `kind` serializes as `"cc"`/`"note"` (EventKind's lowercase).
#[derive(Debug, Clone, Serialize)]
pub struct LearnEvent {
    pub device: String,
    pub kind: EventKind,
    pub channel: u8,
    pub number: u8,
    pub value: u8,
}

/// How often the supervisor re-scans for attach/detach. Not latency-critical:
/// controllers are plugged by hand, and a freshly-plugged controller is idle for
/// far longer than this while the operator reaches for it.
#[cfg(target_os = "linux")]
const SCAN_INTERVAL: Duration = Duration::from_secs(2);

/// Spawn the USB-MIDI-in ingest supervisor (story 6.1).
///
/// One dedicated OS thread supervises attachment: it enumerates the rawmidi capture
/// devices that already exist at startup (AC1 boot case) and re-scans every
/// [`SCAN_INTERVAL`] to catch hot-plug (AC1 mid-session) and hot-unplug (AC2). Each
/// attached port gets its own blocking reader thread. No CPU affinity is set, so
/// every thread stays on core 0 like the rest of the bridge — never the isolated
/// audio cores (AC9) — and the only path to the engine is the bounded control
/// channel (AC7).
///
/// `panic="abort"` means any escaping panic kills the whole bridge, so every
/// fallible step logs and degrades instead: ALSA absent → the supervisor idles
/// finding nothing (AC10 / failure "ALSA unavailable"); a device I/O error → the
/// reader logs and exits, the port is dropped, and the next scan re-attaches it
/// (failure rows 1, 5, 6).
///
/// `map` is a `Mutex`, not an `RwLock`: `MappingEngine::resolve` advances per-binding
/// relative-encoder accumulators, so every lookup is a writer and a read/write split
/// would buy nothing.
#[cfg(target_os = "linux")]
pub fn spawn_ingest(
    map: Arc<Mutex<MappingEngine>>,
    sink: Arc<dyn ParamSink>,
    learn_tx: broadcast::Sender<LearnEvent>,
    learn_gate: Arc<AtomicBool>,
) {
    if let Err(e) = std::thread::Builder::new()
        .name("nexus-midi".into())
        .spawn(move || supervisor(map, sink, learn_tx, learn_gate))
    {
        // Degrade, don't abort: under panic="abort" an `.expect` here would take
        // the whole bridge down over a (near-impossible) thread-spawn failure.
        warn!("midi: could not spawn ingest supervisor ({e}) — USB-MIDI-in disabled this run");
    }
}

/// Non-Linux stub (story 7.4). ALSA rawmidi is Linux-only, so USB-MIDI-in ingest is unavailable on
/// the Windows/macOS desktop bridge. The portable surface (map load, `/api/midi/*`, learn bus) still
/// exists — a desktop could gain CoreMIDI/WinMM ingest later — but there is no ALSA reader to spawn.
/// Signature-identical to the Linux version so `main.rs` compiles unchanged (AC3).
#[cfg(not(target_os = "linux"))]
pub fn spawn_ingest(
    _map: Arc<Mutex<MappingEngine>>,
    _sink: Arc<dyn ParamSink>,
    _learn_tx: broadcast::Sender<LearnEvent>,
    _learn_gate: Arc<AtomicBool>,
) {
    info!("midi: USB-MIDI-in ingest is ALSA/Linux-only — disabled on this platform");
}

#[cfg(target_os = "linux")]
fn supervisor(
    map: Arc<Mutex<MappingEngine>>,
    sink: Arc<dyn ParamSink>,
    learn_tx: broadcast::Sender<LearnEvent>,
    learn_gate: Arc<AtomicBool>,
) {
    use std::collections::HashSet;

    // hw device strings ("hw:1,0") we currently have a live reader for.
    let mut open: HashSet<String> = HashSet::new();
    // Ports that FAILED to open (busy / not really a capture node). Suppressed from
    // respawn until the device disappears from enumeration, so a permanently-busy
    // device does not respawn a reader + log a warning on every scan. Pruned below
    // when the device is no longer present, so a real replug retries.
    let mut failed_open: HashSet<String> = HashSet::new();
    // A reader reports `(hw, opened_ok)` when it exits: `opened_ok=false` means the
    // open failed (→ failed_open); `true` means it ran then detached (→ re-attach).
    let (closed_tx, closed_rx) = std::sync::mpsc::channel::<(String, bool)>();

    info!("midi: ingest supervisor started (rawmidi)");
    loop {
        // Reap exited readers first so their ports become re-attachable.
        while let Ok((hw, opened_ok)) = closed_rx.try_recv() {
            open.remove(&hw);
            if !opened_ok {
                failed_open.insert(hw);
            }
        }

        let ports = enumerate_capture_ports();
        // A device that failed to open but is no longer present may reappear fresh;
        // drop it from the suppression set so a replug is retried.
        let present: HashSet<String> = ports.iter().map(|(hw, _)| hw.clone()).collect();
        failed_open.retain(|hw| present.contains(hw));

        for (hw, device_name) in ports {
            if open.contains(&hw) || failed_open.contains(&hw) {
                continue;
            }
            let hw_thread = hw.clone();
            let map = Arc::clone(&map);
            let sink = Arc::clone(&sink);
            let learn_tx = learn_tx.clone();
            let learn_gate = Arc::clone(&learn_gate);
            let closed_tx = closed_tx.clone();
            let name = device_name.clone();
            let spawned = std::thread::Builder::new()
                .name(format!("nexus-midi:{hw}"))
                .spawn(move || {
                    let opened_ok = reader(&hw_thread, &name, map, sink, learn_tx, learn_gate);
                    // Reader returned (open-fail / unplug / error): tell the supervisor.
                    let _ = closed_tx.send((hw_thread, opened_ok));
                });
            match spawned {
                Ok(_) => {
                    info!("midi: attached '{device_name}' ({hw})");
                    open.insert(hw);
                }
                Err(e) => warn!("midi: could not spawn reader for {hw}: {e}"),
            }
        }

        std::thread::sleep(SCAN_INTERVAL);
    }
}

/// Enumerate every rawmidi **capture** device on the system as
/// `(hw string, card name)`. The card name is the binding identity (AC6): for a
/// class-compliant USB controller it is the product string ("APC40 mkII"), stable
/// across replug/reboot even as the numeric card index churns. Any error on a card
/// is swallowed so one bad card never blinds the scan.
#[cfg(target_os = "linux")]
fn enumerate_capture_ports() -> Vec<(String, String)> {
    use alsa::rawmidi;
    use alsa::{card, Ctl, Direction};

    let mut ports = Vec::new();
    for card in card::Iter::new() {
        let card = match card {
            Ok(c) => c,
            Err(_) => continue,
        };
        let idx = card.get_index();
        let device_name = card.get_name().unwrap_or_else(|_| format!("card{idx}"));
        let ctl = match Ctl::new(&format!("hw:{idx}"), false) {
            Ok(c) => c,
            Err(_) => continue,
        };
        // `rawmidi::Iter` borrows the Ctl and yields `Result<rawmidi::Info>`.
        for entry in rawmidi::Iter::new(&ctl) {
            let info = match entry {
                Ok(info) => info,
                Err(_) => continue,
            };
            // Capture stream only — a controller's MIDI-out is our input.
            if !matches!(info.get_stream(), Direction::Capture) {
                continue;
            }
            ports.push((format!("hw:{idx},{}", info.get_device()), device_name.clone()));
        }
    }
    ports
}

/// Blocking reader for one rawmidi capture port. Runs until the device errors
/// (unplug) or the open fails. Never panics. Returns `true` if it opened the device
/// (ran, then detached), `false` if the open itself failed — the supervisor uses
/// this to suppress respawning a permanently-unopenable port.
#[cfg(target_os = "linux")]
fn reader(
    hw: &str,
    device_name: &str,
    map: Arc<Mutex<MappingEngine>>,
    sink: Arc<dyn ParamSink>,
    learn_tx: broadcast::Sender<LearnEvent>,
    learn_gate: Arc<AtomicBool>,
) -> bool {
    use alsa::rawmidi::Rawmidi;
    use alsa::Direction;
    use std::io::Read;

    let midi = match Rawmidi::new(hw, Direction::Capture, false) {
        Ok(m) => m,
        Err(e) => {
            // e.g. device grabbed by something else, or a non-capture node that
            // slipped through enumeration. Logged once; the supervisor won't respawn
            // until the device disappears and returns.
            warn!("midi: open {hw} ('{device_name}') failed: {e}");
            return false;
        }
    };

    // `Rawmidi::io()` is a `std::io::Read` handle over the capture stream (blocking).
    let mut io = midi.io();
    let mut parser = MidiParser::new();
    let mut buf = [0u8; 256];
    // Blocking `read` should never return Ok(0); if a stream ever does, back off and
    // bail after a short run so we neither busy-spin core 0 nor hang forever.
    let mut zeros = 0u32;
    loop {
        let n = match io.read(&mut buf) {
            Ok(0) => {
                zeros += 1;
                if zeros >= 64 {
                    warn!("midi: '{device_name}' ({hw}) read returned 0 bytes repeatedly — treating as detached");
                    return true;
                }
                std::thread::sleep(Duration::from_millis(2));
                continue;
            }
            Ok(n) => {
                zeros = 0;
                n
            }
            Err(e) => {
                // Unplug or I/O error: exit cleanly. Bindings are name-keyed and
                // kept; a replug re-attaches on the next scan (AC2, failure row 1).
                info!("midi: '{device_name}' ({hw}) detached: {e}");
                return true;
            }
        };
        for &b in &buf[..n] {
            let Some(ev) = parser.push(b) else { continue };
            handle_event(&map, device_name, ev, &learn_tx, &learn_gate, sink.as_ref());
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    // A ParamId name known to exist on every build (Params.h:32/42).
    const KNOWN: &str = "strip_a_gain";

    fn known_id() -> u16 {
        engine_id::STRIP_A_GAIN
    }

    // ---- Task 3: generated NAMES table --------------------------------------

    #[test]
    fn names_table_is_lowercased_and_complete() {
        assert_eq!(engine_id::NAMES.len(), engine_id::COUNT as usize);
        // enum order preserved: NAMES[i].1 == i
        for (i, (_n, id)) in engine_id::NAMES.iter().enumerate() {
            assert_eq!(*id as usize, i);
        }
        // a known name maps to its const, lowercased
        let found = engine_id::NAMES.iter().find(|(n, _)| *n == KNOWN);
        assert_eq!(found.map(|(_, id)| *id), Some(known_id()));
        // no uppercase leaked in
        assert!(engine_id::NAMES.iter().all(|(n, _)| *n == n.to_lowercase()));
    }

    // ---- Task 5: relative decoders ------------------------------------------

    #[test]
    fn decode_signbit() {
        assert_eq!(decode_relative(Encoding::Signbit, 0x41), 1); // bit6 set, mag 1
        assert_eq!(decode_relative(Encoding::Signbit, 0x47), 7);
        assert_eq!(decode_relative(Encoding::Signbit, 0x01), -1); // bit6 clear
        assert_eq!(decode_relative(Encoding::Signbit, 0x07), -7);
        assert_eq!(decode_relative(Encoding::Signbit, 0x40), 0);
        assert_eq!(decode_relative(Encoding::Signbit, 0x00), 0);
    }

    #[test]
    fn decode_twos() {
        assert_eq!(decode_relative(Encoding::Twos, 0x01), 1);
        assert_eq!(decode_relative(Encoding::Twos, 0x3F), 63);
        assert_eq!(decode_relative(Encoding::Twos, 0x7F), -1);
        assert_eq!(decode_relative(Encoding::Twos, 0x41), -63);
        assert_eq!(decode_relative(Encoding::Twos, 0x00), 0);
    }

    #[test]
    fn decode_signbit2() {
        assert_eq!(decode_relative(Encoding::Signbit2, 0x41), 1);
        assert_eq!(decode_relative(Encoding::Signbit2, 0x3F), -1);
        assert_eq!(decode_relative(Encoding::Signbit2, 0x40), 0);
        assert_eq!(decode_relative(Encoding::Signbit2, 0x7F), 63);
    }

    // ---- Task 5: absolute mapping + inversion -------------------------------

    #[test]
    fn absolute_full_and_partial_range() {
        assert!((map_absolute(0, [0.0, 1.0]) - 0.0).abs() < 1e-6);
        assert!((map_absolute(127, [0.0, 1.0]) - 1.0).abs() < 1e-6);
        // partial range: 127 -> 0.8 (a gain fader capped below +full)
        assert!((map_absolute(127, [0.0, 0.8]) - 0.8).abs() < 1e-6);
    }

    #[test]
    fn absolute_reversed_range_inverts() {
        // range [1,0]: value 0 -> 1.0, value 127 -> 0.0 (a fader mounted upside down)
        assert!((map_absolute(0, [1.0, 0.0]) - 1.0).abs() < 1e-6);
        assert!((map_absolute(127, [1.0, 0.0]) - 0.0).abs() < 1e-6);
    }

    // ---- Task 5: resolver end-to-end ----------------------------------------

    fn engine_with(json: &str) -> MappingEngine {
        let mut e = MappingEngine::new();
        e.load_from_str(json).unwrap();
        e
    }

    #[test]
    fn resolve_absolute_cc() {
        let mut e = engine_with(&format!(
            r#"{{"schema_version":1,"mappings":[
                {{"source":{{"device":"APC40 mkII","type":"cc","channel":0,"number":7}},
                  "target":"{KNOWN}","mode":"absolute","range":[0.0,1.0]}}
            ]}}"#
        ));
        let ev = MidiEvent { kind: EventKind::Cc, channel: 0, number: 7, value: 127 };
        assert_eq!(e.resolve("APC40 mkII", ev), vec![(known_id(), 1.0)]);
        // wrong device / channel / number => no match
        assert!(e.resolve("LPD8", ev).is_empty());
        assert!(e.resolve("APC40 mkII", MidiEvent { channel: 1, ..ev }).is_empty());
    }

    #[test]
    fn resolve_one_source_drives_every_bound_target() {
        let mut e = engine_with(&format!(
            r#"{{"schema_version":1,"mappings":[
                {{"source":{{"device":"D","type":"cc","channel":0,"number":3}},"target":"{KNOWN}"}},
                {{"source":{{"device":"D","type":"cc","channel":0,"number":3}},"target":"strip_b_gain","range":[1.0,0.0]}}
            ]}}"#
        ));
        let ev = MidiEvent { kind: EventKind::Cc, channel: 0, number: 3, value: 127 };
        assert_eq!(e.resolve("D", ev), vec![(known_id(), 1.0), (engine_id::STRIP_B_GAIN, 0.0)]);
    }

    #[test]
    fn resolve_relative_accumulates_up_and_down() {
        let mut e = engine_with(&format!(
            r#"{{"schema_version":1,"mappings":[
                {{"source":{{"device":"X-TOUCH mini","type":"cc","channel":0,"number":1}},
                  "target":"{KNOWN}","mode":"relative","encoding":"signbit"}}
            ]}}"#
        ));
        let up = MidiEvent { kind: EventKind::Cc, channel: 0, number: 1, value: 0x41 }; // +1
        // start at 0; 10 ticks up -> 10/128
        let mut last = 0.0;
        for _ in 0..10 {
            last = e.resolve("X-TOUCH mini", up)[0].1;
        }
        assert!((last - 10.0 / 128.0).abs() < 1e-6, "got {last}");
        // now down below zero clamps at 0
        let down = MidiEvent { value: 0x01, ..up }; // -1
        for _ in 0..20 {
            last = e.resolve("X-TOUCH mini", down)[0].1;
        }
        assert_eq!(last, 0.0);
    }

    #[test]
    fn resolve_output_is_always_finite_and_clamped() {
        // range beyond [0,1] is clamped by resolve() even though map_absolute overshoots
        let mut e = engine_with(&format!(
            r#"{{"schema_version":1,"mappings":[
                {{"source":{{"device":"D","type":"cc","channel":0,"number":0}},
                  "target":"{KNOWN}","range":[0.0,2.0]}}
            ]}}"#
        ));
        let ev = MidiEvent { kind: EventKind::Cc, channel: 0, number: 0, value: 127 };
        let (_, norm) = e.resolve("D", ev)[0];
        assert!(norm.is_finite() && (0.0..=1.0).contains(&norm));
        assert_eq!(norm, 1.0);
    }

    // ---- Task 4: loader graceful degradation --------------------------------

    #[test]
    fn missing_target_skips_only_that_binding() {
        let e = engine_with(&format!(
            r#"{{"schema_version":1,"mappings":[
                {{"source":{{"device":"D","type":"cc","channel":0,"number":1}},
                  "target":"this_param_does_not_exist"}},
                {{"source":{{"device":"D","type":"cc","channel":0,"number":2}},
                  "target":"{KNOWN}"}}
            ]}}"#
        ));
        assert_eq!(e.binding_count(), 1); // sibling survives
        assert_eq!(e.warnings().len(), 1);
        assert!(e.warnings()[0].contains("unknown target"));
    }

    #[test]
    fn relative_without_encoding_is_skipped() {
        let e = engine_with(&format!(
            r#"{{"schema_version":1,"mappings":[
                {{"source":{{"device":"D","type":"cc","channel":0,"number":1}},
                  "target":"{KNOWN}","mode":"relative"}}
            ]}}"#
        ));
        assert_eq!(e.binding_count(), 0);
        assert!(e.warnings()[0].contains("requires 'encoding'"));
    }

    #[test]
    fn malformed_json_keeps_previous_map() {
        let mut e = engine_with(&format!(
            r#"{{"schema_version":1,"mappings":[
                {{"source":{{"device":"D","type":"cc","channel":0,"number":1}},
                  "target":"{KNOWN}"}}
            ]}}"#
        ));
        assert_eq!(e.binding_count(), 1);
        let err = e.load_from_str("{ this is not json ]");
        assert!(err.is_err());
        assert_eq!(e.binding_count(), 1, "previous map must survive a bad reload");
        assert!(e.last_error().unwrap().contains("parse error"));
    }

    #[test]
    fn empty_and_absent_are_idle_not_errors() {
        let e = engine_with(r#"{"schema_version":1,"mappings":[]}"#);
        assert_eq!(e.binding_count(), 0);
        assert!(e.last_error().is_none());

        let mut e2 = MappingEngine::new();
        e2.load_file(Path::new("/nonexistent/dir/midi-map.json"));
        assert_eq!(e2.binding_count(), 0);
        assert!(e2.last_error().is_none());
    }

    #[test]
    fn unknown_json_keys_are_ignored_forward_compat() {
        // a future field the current bridge doesn't know must not break parsing
        let e = engine_with(&format!(
            r#"{{"schema_version":2,"future_top":true,"mappings":[
                {{"source":{{"device":"D","type":"cc","channel":0,"number":1}},
                  "target":"{KNOWN}","future_field":42}}
            ]}}"#
        ));
        assert_eq!(e.binding_count(), 1);
    }

    // ---- Task 6: streaming MIDI byte parser ---------------------------------

    /// Feed a byte slice, collect every event the parser emits.
    fn parse_all(bytes: &[u8]) -> Vec<MidiEvent> {
        let mut p = MidiParser::new();
        bytes.iter().filter_map(|&b| p.push(b)).collect()
    }

    #[test]
    fn parser_decodes_cc_and_notes() {
        // CC ch0 #7 = 100; note-on ch0 60 vel 90; note-off ch0 60.
        let evs = parse_all(&[0xB0, 7, 100, 0x90, 60, 90, 0x80, 60, 0]);
        assert_eq!(evs.len(), 3);
        assert_eq!(evs[0], MidiEvent { kind: EventKind::Cc, channel: 0, number: 7, value: 100 });
        assert_eq!(evs[1], MidiEvent { kind: EventKind::Note, channel: 0, number: 60, value: 90 });
        assert_eq!(evs[2], MidiEvent { kind: EventKind::Note, channel: 0, number: 60, value: 0 });
    }

    #[test]
    fn parser_note_on_velocity_zero_is_a_release() {
        // note-on with velocity 0 == note-off → value 0 (feeds range low).
        let evs = parse_all(&[0x90, 60, 0]);
        assert_eq!(evs, vec![MidiEvent { kind: EventKind::Note, channel: 0, number: 60, value: 0 }]);
    }

    #[test]
    fn parser_honors_running_status() {
        // One 0xB0 status, then three (num,val) pairs with no repeated status byte.
        let evs = parse_all(&[0xB0, 1, 10, 2, 20, 3, 30]);
        assert_eq!(evs.len(), 3);
        assert_eq!(evs[0].number, 1);
        assert_eq!(evs[1].number, 2);
        assert_eq!(evs[2].value, 30);
        assert!(evs.iter().all(|e| e.kind == EventKind::Cc && e.channel == 0));
    }

    #[test]
    fn parser_ignores_realtime_bytes_without_breaking_running_status() {
        // A clock byte (0xF8) injected mid-message must not corrupt the CC.
        let evs = parse_all(&[0xB0, 7, 0xF8, 64]);
        assert_eq!(evs, vec![MidiEvent { kind: EventKind::Cc, channel: 0, number: 7, value: 64 }]);
    }

    #[test]
    fn parser_channel_is_preserved() {
        let evs = parse_all(&[0xB3, 10, 20]); // CC on channel 3
        assert_eq!(evs[0].channel, 3);
    }

    #[test]
    fn parser_drops_pitchbend_and_program_change() {
        // pitch-bend (0xE0, 2 data), program-change (0xC0, 1 data): consumed, no event.
        // A following CC must still decode — proves the byte counts were right.
        let evs = parse_all(&[0xE0, 0, 64, 0xC0, 5, 0xB0, 7, 99]);
        assert_eq!(evs, vec![MidiEvent { kind: EventKind::Cc, channel: 0, number: 7, value: 99 }]);
    }

    #[test]
    fn parser_system_common_clears_running_status() {
        // After a system-common byte, a bare data byte has no status and is ignored.
        let mut p = MidiParser::new();
        assert!(p.push(0xB0).is_none());
        assert!(p.push(7).is_none());
        assert_eq!(p.push(50).map(|e| e.value), Some(50)); // completes one CC
        assert!(p.push(0xF6).is_none()); // tune-request (system common) clears status
        assert!(p.push(60).is_none()); // orphan data byte → dropped
    }

    // ---- Review patches (2026-07-24) ----------------------------------------

    #[test]
    fn out_of_range_channel_or_number_skipped_with_warning() {
        // channel 16 and number 128 are valid u8/JSON but can never match a parsed
        // event → skip+warn instead of a silently-dead binding (review F6).
        let e = engine_with(&format!(
            r#"{{"schema_version":1,"mappings":[
                {{"source":{{"device":"D","type":"cc","channel":16,"number":7}},"target":"{KNOWN}"}},
                {{"source":{{"device":"D","type":"cc","channel":0,"number":200}},"target":"{KNOWN}"}},
                {{"source":{{"device":"D","type":"cc","channel":0,"number":7}},"target":"{KNOWN}"}}
            ]}}"#
        ));
        assert_eq!(e.binding_count(), 1, "only the in-range binding survives");
        assert_eq!(e.warnings().iter().filter(|w| w.contains("out of MIDI range")).count(), 2);
    }

    #[test]
    fn schema_version_newer_than_supported_warns_but_still_loads() {
        // A future schema bump loads best-effort (forward-compat) but is flagged (F7).
        let e = engine_with(&format!(
            r#"{{"schema_version":99,"mappings":[
                {{"source":{{"device":"D","type":"cc","channel":0,"number":7}},"target":"{KNOWN}"}}
            ]}}"#
        ));
        assert_eq!(e.binding_count(), 1);
        assert!(e.warnings().iter().any(|w| w.contains("newer than this build supports")));
    }

    #[test]
    fn relative_accum_carried_across_reload() {
        // Advance an endless-encoder, then reload the SAME map: the accumulator must
        // survive so 6.2's save→reload doesn't snap the control back to range-low (F2).
        let map = format!(
            r#"{{"schema_version":1,"mappings":[
                {{"source":{{"device":"X","type":"cc","channel":0,"number":1}},
                  "target":"{KNOWN}","mode":"relative","encoding":"signbit"}}
            ]}}"#
        );
        let mut e = engine_with(&map);
        let up = MidiEvent { kind: EventKind::Cc, channel: 0, number: 1, value: 0x41 }; // +1
        let mut last = 0.0;
        for _ in 0..10 {
            last = e.resolve("X", up)[0].1;
        }
        assert!((last - 10.0 / 128.0).abs() < 1e-6);
        // Reload the identical map — position must be preserved, not reset to 0.
        e.load_from_str(&map).unwrap();
        let after = e.resolve("X", up)[0].1; // one more tick from the carried position
        assert!((after - 11.0 / 128.0).abs() < 1e-6, "accum reset on reload: got {after}");
    }

    // ---- Story 6.2: LearnEvent wire shape (the /ws/midi-learn JSON contract) -------------

    #[test]
    fn learn_event_serializes_to_expected_json() {
        let cc = LearnEvent { device: "APC40 mkII".into(), kind: EventKind::Cc, channel: 0, number: 7, value: 100 };
        let j = serde_json::to_string(&cc).unwrap();
        assert!(j.contains(r#""device":"APC40 mkII""#), "{j}");
        assert!(j.contains(r#""kind":"cc""#), "{j}");
        assert!(j.contains(r#""channel":0"#) && j.contains(r#""number":7"#) && j.contains(r#""value":100"#), "{j}");
        // note kind lowercases too
        let note = LearnEvent { device: "X".into(), kind: EventKind::Note, channel: 3, number: 60, value: 0 };
        assert!(serde_json::to_string(&note).unwrap().contains(r#""kind":"note""#));
    }

    // ---- handle_event: the per-event pipeline, host-testable ---------------------
    // A resolved value must go through ONE sink (the bridge's SharedState in main),
    // never straight to the control channel — that bypass is what left gRPC readers
    // and the webapp with a stale value after every MIDI move (e2e, 2026-10-29).

    struct Recorder(Mutex<Vec<(u16, f32)>>);
    impl ParamSink for Recorder {
        fn set_engine_value(&self, engine_id: u16, norm: f32) {
            self.0.lock().unwrap().push((engine_id, norm));
        }
    }

    fn cc7_map() -> Mutex<MappingEngine> {
        Mutex::new(engine_with(&format!(
            r#"{{"schema_version":1,"mappings":[
                {{"source":{{"device":"APC40 mkII","type":"cc","channel":0,"number":7}},
                  "target":"{KNOWN}"}}
            ]}}"#
        )))
    }

    #[test]
    fn resolved_event_reaches_the_param_sink_with_the_normalized_value() {
        let map = cc7_map();
        let (learn_tx, _keep) = broadcast::channel(8);
        let gate = AtomicBool::new(false);
        let sink = Recorder(Mutex::new(Vec::new()));
        let ev = MidiEvent { kind: EventKind::Cc, channel: 0, number: 7, value: 127 };
        handle_event(&map, "APC40 mkII", ev, &learn_tx, &gate, &sink);
        assert_eq!(*sink.0.lock().unwrap(), vec![(known_id(), 1.0)]);
    }

    #[test]
    fn armed_learn_gate_feeds_the_learn_bus_but_not_the_sink() {
        let map = cc7_map();
        let (learn_tx, mut rx) = broadcast::channel(8);
        let gate = AtomicBool::new(true);
        let sink = Recorder(Mutex::new(Vec::new()));
        let ev = MidiEvent { kind: EventKind::Cc, channel: 0, number: 7, value: 127 };
        handle_event(&map, "APC40 mkII", ev, &learn_tx, &gate, &sink);
        let seen = rx.try_recv().expect("the learn bus must still see the control");
        assert_eq!((seen.device.as_str(), seen.number, seen.value), ("APC40 mkII", 7, 127));
        assert!(sink.0.lock().unwrap().is_empty(), "armed gate must not drive audio");
    }

    #[test]
    fn unmapped_event_is_published_to_the_learn_bus_but_not_sent() {
        let map = cc7_map();
        let (learn_tx, mut rx) = broadcast::channel(8);
        let gate = AtomicBool::new(false);
        let sink = Recorder(Mutex::new(Vec::new()));
        let ev = MidiEvent { kind: EventKind::Cc, channel: 0, number: 7, value: 64 };
        handle_event(&map, "LPD8", ev, &learn_tx, &gate, &sink); // other device
        assert_eq!(rx.try_recv().expect("learn bus").device, "LPD8");
        assert!(sink.0.lock().unwrap().is_empty());
    }
}
