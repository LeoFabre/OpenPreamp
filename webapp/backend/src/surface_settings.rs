// SPDX-License-Identifier: PolyForm-Shield-1.0.0
//! Faceplate settings that belong to the DEVICE, not to a preset (2026-11-14).
//!
//! The LED brightness (`ParamId::LED_BRIGHTNESS`), the palette (`LED_COLOR_GREEN`, `_AMBER`, `_RED`,
//! `_GR`, `_CLIP`), the clip mode (`LED_CLIP_MODE`) and the output VU mode (`LED_VU_MODE`, 2026-12-01). The engine always boots at its defaults; the
//! bridge keeps the operator's values in `surface.json`, next to `midi-map.json`, and replays them to the
//! engine at every (re)connection. `LED_RAINBOW` is deliberately NOT here: it is never persisted.
//!
//! Only USER writes are saved (gRPC `SetParameterValue`, MIDI). The engine re-dumps (hydration, the
//! 10 Hz live sync) go through `publish_value` and must never land here, or an engine restarted at its
//! defaults would overwrite the saved values.
//!
//! SD-card rule (CLAUDE.md): one write per gesture. A slider drag sends ~30 writes/s; the file is
//! written once, `SAVE_DEBOUNCE` after the last one, atomically (`<file>.tmp` + rename).
//!
//! Colours are packed `rgb24 / 2^24` on the wire (exact in f32, see `param_conv::ledColorRgb` in
//! `Params.h`); the file stores them as `"#rrggbb"` so a person can read and edit it.

use std::path::{Path, PathBuf};
use std::sync::atomic::{AtomicUsize, Ordering};
use std::sync::{Arc, Mutex};
use std::time::Duration;

use serde::{Deserialize, Serialize};
use tokio::sync::watch;
use tracing::{info, warn};

use crate::graph_model::engine_id as E;

/// = `InputCore::defaultNorm(LED_BRIGHTNESS)`, byte 128 on the faceplate.
pub const DEFAULT_LED_BRIGHTNESS: f32 = 0.70711;
pub const SAVE_DEBOUNCE: Duration = Duration::from_secs(2);
const SCHEMA_VERSION: u32 = 2;

/// Packed colour, `rgb24 / 2^24`: exact both ways in f32.
pub const fn color_norm(rgb: u32) -> f32 {
    (rgb & 0xFF_FFFF) as f32 / 16_777_216.0
}
pub fn color_rgb(n: f32) -> u32 {
    if !n.is_finite() || n <= 0.0 {
        return 0;
    }
    let v = n * 16_777_216.0;
    if v >= 16_777_215.0 { 0xFF_FFFF } else { v as u32 }
}

/// Defaults = `InputCore::defaultNorm`: the colours the firmware had hard-coded, clip white off.
pub const DEFAULT_GREEN: u32 = 0x00FF00;
pub const DEFAULT_AMBER: u32 = 0xFF6000;
pub const DEFAULT_RED: u32 = 0xFF0000;
pub const DEFAULT_GR: u32 = 0xFF6000;
pub const DEFAULT_CLIP: u32 = 0xFFFFFF;

/// The engine ids persisted here, with their defaults (normalized).
pub const PERSISTED: [(u16, f32); 8] = [
    (E::LED_BRIGHTNESS, DEFAULT_LED_BRIGHTNESS),
    (E::LED_COLOR_GREEN, color_norm(DEFAULT_GREEN)),
    (E::LED_COLOR_AMBER, color_norm(DEFAULT_AMBER)),
    (E::LED_COLOR_RED, color_norm(DEFAULT_RED)),
    (E::LED_COLOR_GR, color_norm(DEFAULT_GR)),
    (E::LED_COLOR_CLIP, color_norm(DEFAULT_CLIP)),
    (E::LED_CLIP_MODE, 0.0),
    (E::LED_VU_MODE, 0.0),
];

fn slot(id: u16) -> Option<usize> {
    PERSISTED.iter().position(|&(eid, _)| eid == id)
}

/// One value per `PERSISTED` entry, same order.
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct SurfaceState {
    pub values: [f32; 8],
}

impl Default for SurfaceState {
    fn default() -> Self {
        let mut values = [0.0; 8];
        for (i, &(_, d)) in PERSISTED.iter().enumerate() {
            values[i] = d;
        }
        SurfaceState { values }
    }
}

impl SurfaceState {
    pub fn get(&self, id: u16) -> Option<f32> {
        slot(id).map(|i| self.values[i])
    }
    fn set(&mut self, id: u16, v: f32) -> bool {
        match slot(id) {
            Some(i) if self.values[i] != v => { self.values[i] = v; true }
            _ => false,
        }
    }
}

#[derive(Serialize, Deserialize, Default)]
struct PaletteFile {
    green: Option<String>,
    amber: Option<String>,
    red: Option<String>,
    gr: Option<String>,
    clip: Option<String>,
}

#[derive(Serialize, Deserialize)]
struct FileV2 {
    schema_version: u32,
    led_brightness: Option<f32>,
    #[serde(default)]
    palette: Option<PaletteFile>,
    clip_mode: Option<u8>,
    /// 0 = master stereo (the faceplate as built), 1 = master | booth. Absent in older files.
    #[serde(default)]
    vu_mode: Option<u8>,
}

fn hex(rgb: u32) -> String {
    format!("#{:06x}", rgb & 0xFF_FFFF)
}
fn parse_hex(s: &str) -> Option<u32> {
    let h = s.strip_prefix('#')?;
    if h.len() != 6 {
        return None;
    }
    u32::from_str_radix(h, 16).ok()
}

/// `surface.json` in the config dir: `NEXUS_CONFIG_DIR`, else `/data/nexus/config` (same resolver as
/// `midi-map.json`; an empty variable falls back to the default rather than the CWD).
pub fn config_path() -> PathBuf {
    let dir = std::env::var("NEXUS_CONFIG_DIR")
        .ok()
        .filter(|s| !s.is_empty())
        .unwrap_or_else(|| "/data/nexus/config".to_string());
    Path::new(&dir).join("surface.json")
}

/// Missing, unreadable or malformed → defaults, never an error that stops the bridge. Each field falls
/// back on its own: a bad colour does not lose the brightness. Reads schema v1 (brightness only) too.
pub fn load(path: &Path) -> SurfaceState {
    let mut st = SurfaceState::default();
    let Ok(text) = std::fs::read_to_string(path) else { return st };
    let f = match serde_json::from_str::<serde_json::Value>(&text) {
        Ok(v) => v,
        Err(e) => {
            warn!("surface settings: {} unreadable ({e}), using the defaults", path.display());
            return st;
        }
    };
    if let Some(b) = f.get("led_brightness").and_then(|v| v.as_f64()) {
        let b = b as f32;
        if b.is_finite() {
            st.values[0] = b.clamp(0.0, 1.0);
        }
    }
    if let Some(p) = f.get("palette") {
        for (key, id) in [("green", E::LED_COLOR_GREEN), ("amber", E::LED_COLOR_AMBER), ("red", E::LED_COLOR_RED),
                          ("gr", E::LED_COLOR_GR), ("clip", E::LED_COLOR_CLIP)] {
            if let Some(rgb) = p.get(key).and_then(|v| v.as_str()).and_then(parse_hex) {
                st.set(id, color_norm(rgb));
            }
        }
    }
    if let Some(m) = f.get("clip_mode").and_then(|v| v.as_u64()) {
        if m <= 2 {
            st.set(E::LED_CLIP_MODE, m as f32 * 0.5);
        }
    }
    if let Some(m) = f.get("vu_mode").and_then(|v| v.as_u64()) {
        if m <= 1 {
            st.set(E::LED_VU_MODE, m as f32);
        }
    }
    st
}

/// Creates the directory, writes `<path>.tmp`, fsyncs it, renames it over `path`.
pub fn save_atomic(path: &Path, st: &SurfaceState) -> std::io::Result<()> {
    if let Some(dir) = path.parent() {
        if !dir.as_os_str().is_empty() {
            std::fs::create_dir_all(dir)?;
        }
    }
    let c = |id| hex(color_rgb(st.get(id).unwrap_or(0.0)));
    let clip_mode = (st.get(E::LED_CLIP_MODE).unwrap_or(0.0).clamp(0.0, 1.0) * 2.0 + 0.5) as u8;
    let file = FileV2 {
        schema_version: SCHEMA_VERSION,
        led_brightness: Some(st.values[0]),
        palette: Some(PaletteFile {
            green: Some(c(E::LED_COLOR_GREEN)),
            amber: Some(c(E::LED_COLOR_AMBER)),
            red: Some(c(E::LED_COLOR_RED)),
            gr: Some(c(E::LED_COLOR_GR)),
            clip: Some(c(E::LED_COLOR_CLIP)),
        }),
        clip_mode: Some(clip_mode),
        vu_mode: Some(u8::from(st.get(E::LED_VU_MODE).unwrap_or(0.0) >= 0.5)),
    };
    let body = serde_json::to_string_pretty(&file).map_err(std::io::Error::other)?;
    let mut tmp = path.as_os_str().to_owned();
    tmp.push(".tmp");
    let tmp = PathBuf::from(tmp);
    {
        use std::io::Write;
        let mut f = std::fs::File::create(&tmp)?;
        f.write_all(body.as_bytes())?;
        f.sync_all()?; // power loss right after a save must not leave an empty file (auth.rs does the same)
    }
    std::fs::rename(&tmp, path)
}

pub struct SurfaceSettings {
    /// The operator's latest values (saved or about to be).
    state: Mutex<SurfaceState>,
    /// Wakes the writer task; `None` = in memory only (tests, no config dir).
    tx: Option<watch::Sender<SurfaceState>>,
    writes: Arc<AtomicUsize>,
}

impl SurfaceSettings {
    /// Loads `path` and starts the debounced writer. Must be called inside the tokio runtime.
    pub fn new(path: PathBuf) -> Arc<Self> {
        Self::with_debounce(path, SAVE_DEBOUNCE)
    }

    pub fn with_debounce(path: PathBuf, debounce: Duration) -> Arc<Self> {
        let st = load(&path);
        info!("surface settings: LED brightness {:.4}, palette loaded ({})", st.values[0], path.display());
        let (tx, rx) = watch::channel(st);
        let writes = Arc::new(AtomicUsize::new(0));
        tokio::spawn(writer_task(path, rx, st, debounce, Arc::clone(&writes)));
        Arc::new(SurfaceSettings { state: Mutex::new(st), tx: Some(tx), writes })
    }

    /// Never touches a file.
    pub fn in_memory() -> Arc<Self> {
        Arc::new(SurfaceSettings {
            state: Mutex::new(SurfaceState::default()),
            tx: None,
            writes: Arc::new(AtomicUsize::new(0)),
        })
    }

    /// The saved (or about to be saved) value of a persisted id; `None` for any other id.
    pub fn saved(&self, id: u16) -> Option<f32> {
        self.state.lock().ok().and_then(|g| g.get(id))
    }

    /// Every persisted id with its value, in `PERSISTED` order.
    pub fn saved_all(&self) -> Vec<(u16, f32)> {
        let st = self.state.lock().map(|g| *g).unwrap_or_default();
        PERSISTED.iter().enumerate().map(|(i, &(id, _))| (id, st.values[i])).collect()
    }

    /// A user write: remember it and (re)arm the debounced save if `id` is persisted. Callable from any
    /// thread, no runtime needed. Writing the value already held does nothing.
    pub fn note_user_write(&self, id: u16, v: f32) {
        if !v.is_finite() || slot(id).is_none() {
            return;
        }
        let v = v.clamp(0.0, 1.0);
        let snapshot = {
            let Ok(mut g) = self.state.lock() else { return };
            if !g.set(id, v) {
                return;
            }
            *g
        };
        if let Some(tx) = &self.tx {
            tx.send_replace(snapshot);
        }
    }

    #[cfg(test)]
    fn write_count(&self) -> usize {
        self.writes.load(Ordering::SeqCst)
    }
}

async fn writer_task(path: PathBuf, mut rx: watch::Receiver<SurfaceState>, mut on_disk: SurfaceState,
                     debounce: Duration, writes: Arc<AtomicUsize>) {
    loop {
        if rx.changed().await.is_err() {
            return;
        }
        // Quiet for `debounce` since the last change, or the owner went away (save what we have).
        loop {
            match tokio::time::timeout(debounce, rx.changed()).await {
                Ok(Ok(())) => continue,
                Ok(Err(_)) | Err(_) => break,
            }
        }
        let st = *rx.borrow_and_update();
        if st == on_disk {
            continue;
        }
        let p = path.clone();
        match tokio::task::spawn_blocking(move || save_atomic(&p, &st)).await {
            Ok(Ok(())) => {
                on_disk = st;
                writes.fetch_add(1, Ordering::SeqCst);
                info!("surface settings: saved (LED brightness {:.4})", st.values[0]);
            }
            Ok(Err(e)) => warn!("surface settings: cannot write {} ({e})", path.display()),
            Err(e) => warn!("surface settings: writer task failed ({e})"),
        }
        if rx.has_changed().is_err() {
            return;
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn tmp_path(tag: &str) -> PathBuf {
        let mut p = std::env::temp_dir();
        p.push(format!("nexus-surface-test-{tag}-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&p);
        p.push("surface.json");
        p
    }

    fn brightness(st: &SurfaceState) -> f32 {
        st.get(E::LED_BRIGHTNESS).unwrap()
    }

    #[test]
    fn color_law_is_exact() {
        for c in [0u32, 0xFF_FFFF, 0x0000FF, 0x000001, 0x123456, 0xFF6000, 0x00FF00] {
            assert_eq!(color_rgb(color_norm(c)), c, "{c:06x}");
        }
        assert_eq!(color_rgb(f32::NAN), 0);
        assert_eq!(color_rgb(2.0), 0xFF_FFFF);
    }

    #[test]
    fn defaults_match_the_engine() {
        // InputCore.h static_asserts the same numbers.
        assert_eq!(color_norm(DEFAULT_GREEN), 65280.0 / 16_777_216.0);
        assert_eq!(color_norm(DEFAULT_CLIP), 16_777_215.0 / 16_777_216.0);
        let d = SurfaceState::default();
        assert_eq!(brightness(&d), DEFAULT_LED_BRIGHTNESS);
        assert_eq!(d.get(E::LED_CLIP_MODE), Some(0.0));
        assert_eq!(d.get(E::LED_VU_MODE), Some(0.0));
    }

    #[test]
    fn load_missing_is_default() {
        assert_eq!(load(&tmp_path("missing")), SurfaceState::default());
    }

    #[test]
    fn load_rejects_garbage() {
        let p = tmp_path("garbage");
        std::fs::create_dir_all(p.parent().unwrap()).unwrap();
        let check = |body: &str, want: f32| {
            std::fs::write(&p, body).unwrap();
            assert_eq!(brightness(&load(&p)), want, "{body}");
        };
        check("not json at all", DEFAULT_LED_BRIGHTNESS);
        check(r#"{"schema_version": 1, "led_brightness": "x"}"#, DEFAULT_LED_BRIGHTNESS);
        check(r#"{"schema_version": 1}"#, DEFAULT_LED_BRIGHTNESS);
        check(r#"{"schema_version": 1, "led_brightness": 1e9}"#, 1.0);
        check(r#"{"schema_version": 1, "led_brightness": -2}"#, 0.0);
        check(r#"{"schema_version": 1, "led_brightness": 0.25}"#, 0.25);
        // A bad colour or clip mode falls back alone, the rest is kept.
        std::fs::write(&p, r##"{"schema_version": 2, "led_brightness": 0.4,
            "palette": {"green": "#zzzzzz", "red": "#0000ff", "gr": "12345"}, "clip_mode": 9}"##).unwrap();
        let st = load(&p);
        assert_eq!(brightness(&st), 0.4);
        assert_eq!(st.get(E::LED_COLOR_GREEN), Some(color_norm(DEFAULT_GREEN)));
        assert_eq!(st.get(E::LED_COLOR_RED), Some(color_norm(0x0000FF)));
        assert_eq!(st.get(E::LED_COLOR_GR), Some(color_norm(DEFAULT_GR)));
        assert_eq!(st.get(E::LED_CLIP_MODE), Some(0.0));
    }

    /// The v1 file already on the Bela keeps its brightness after the update.
    #[test]
    fn load_v1_keeps_brightness() {
        let p = tmp_path("v1");
        std::fs::create_dir_all(p.parent().unwrap()).unwrap();
        std::fs::write(&p, r#"{"schema_version": 1, "led_brightness": 0.31}"#).unwrap();
        let st = load(&p);
        assert_eq!(brightness(&st), 0.31);
        assert_eq!(st.get(E::LED_COLOR_AMBER), Some(color_norm(DEFAULT_AMBER)));
    }

    #[test]
    fn save_load_v2_roundtrip() {
        let p = tmp_path("roundtrip");
        let mut st = SurfaceState::default();
        st.set(E::LED_BRIGHTNESS, 0.42);
        st.set(E::LED_COLOR_GREEN, color_norm(0x123456));
        st.set(E::LED_COLOR_CLIP, color_norm(0x0000FE));
        st.set(E::LED_CLIP_MODE, 1.0);
        st.set(E::LED_VU_MODE, 1.0);
        save_atomic(&p, &st).unwrap();
        assert_eq!(load(&p), st);
        let text = std::fs::read_to_string(&p).unwrap();
        assert!(text.contains("\"schema_version\": 2"), "{text}");
        assert!(text.contains("\"#123456\""), "{text}");
        assert!(text.contains("\"clip_mode\": 2"), "{text}");
        assert!(text.contains("\"vu_mode\": 1"), "{text}");
    }

    #[test]
    fn save_is_atomic_no_tmp_left() {
        let p = tmp_path("atomic");
        let mut st = SurfaceState::default();
        save_atomic(&p, &st).unwrap();
        st.set(E::LED_BRIGHTNESS, 0.2);
        save_atomic(&p, &st).unwrap();
        let dir = p.parent().unwrap();
        let names: Vec<_> = std::fs::read_dir(dir).unwrap().map(|e| e.unwrap().file_name()).collect();
        assert_eq!(names, vec![std::ffi::OsString::from("surface.json")]);
        assert_eq!(brightness(&load(&p)), 0.2);
    }

    /// A fast slider drag (a write every 10 ms) produces ONE file write, with the last value, once the
    /// debounce has passed after the last move. The debounce is wide against the 10 ms steps so a loaded
    /// machine does not flake.
    #[tokio::test]
    async fn debounce_writes_once() {
        let p = tmp_path("debounce");
        let s = SurfaceSettings::with_debounce(p.clone(), Duration::from_millis(400));
        for i in 0..40 {
            s.note_user_write(E::LED_BRIGHTNESS, 0.3 + i as f32 * 0.01);
            tokio::time::sleep(Duration::from_millis(10)).await;
        }
        assert_eq!(s.write_count(), 0, "nothing written while the slider moves");
        tokio::time::sleep(Duration::from_millis(900)).await;
        assert_eq!(s.write_count(), 1);
        assert!((brightness(&load(&p)) - 0.69).abs() < 1e-6, "last value saved");
        assert!((s.saved(E::LED_BRIGHTNESS).unwrap() - 0.69).abs() < 1e-6);
    }

    /// Writing the value already saved, or an id that is not persisted, does not touch the file.
    #[tokio::test]
    async fn same_value_or_foreign_id_is_not_written() {
        let p = tmp_path("same");
        let mut st = SurfaceState::default();
        st.set(E::LED_BRIGHTNESS, 0.5);
        save_atomic(&p, &st).unwrap();
        let s = SurfaceSettings::with_debounce(p.clone(), Duration::from_millis(50));
        assert_eq!(s.saved(E::LED_BRIGHTNESS), Some(0.5));
        s.note_user_write(E::LED_BRIGHTNESS, 0.5);
        s.note_user_write(E::LED_RAINBOW, 1.0);
        s.note_user_write(E::STRIP_A_GAIN, 0.2);
        tokio::time::sleep(Duration::from_millis(200)).await;
        assert_eq!(s.write_count(), 0);
        assert_eq!(s.saved(E::LED_RAINBOW), None);
    }

    /// One step of blue (6e-8) is a real change: saved, not swallowed by an epsilon.
    #[tokio::test]
    async fn one_step_of_blue_is_saved() {
        let p = tmp_path("blue");
        let s = SurfaceSettings::with_debounce(p.clone(), Duration::from_millis(50));
        s.note_user_write(E::LED_COLOR_GREEN, color_norm(0x00FF01));
        tokio::time::sleep(Duration::from_millis(300)).await;
        assert_eq!(s.write_count(), 1);
        assert_eq!(load(&p).get(E::LED_COLOR_GREEN), Some(color_norm(0x00FF01)));
    }

    #[test]
    fn in_memory_never_writes_and_ignores_nan() {
        let s = SurfaceSettings::in_memory();
        s.note_user_write(E::LED_BRIGHTNESS, f32::NAN);
        assert_eq!(s.saved(E::LED_BRIGHTNESS), Some(DEFAULT_LED_BRIGHTNESS));
        s.note_user_write(E::LED_BRIGHTNESS, 3.0);
        assert_eq!(s.saved(E::LED_BRIGHTNESS), Some(1.0));
        assert_eq!(s.write_count(), 0);
        assert_eq!(s.saved_all().len(), 8);
    }
}
