// SPDX-License-Identifier: PolyForm-Shield-1.0.0
//! Device settings persisted by the bridge and pushed to the engine: faceplate standby animation, and
//! which send slot the faceplate Send A / Send B pots drive (2026-11-19).
//!
//! The engine forgets params on restart (no preset persistence yet), and these two never enter a
//! preset, so the bridge owns them: stored in `device-settings.json` under the config dir and
//! re-pushed on every engine (re)connection. Fields added later default when absent, so an older
//! file (or an older SPA posting only the standby pair) keeps working.

use serde::{Deserialize, Serialize};
use std::path::{Path, PathBuf};

use crate::graph_model::engine_id;

pub const DELAY_MIN_S: u32 = 10;
pub const DELAY_MAX_S: u32 = 2540;
const DELAY_STEP_S: u32 = 10;
/// Same law as `param_conv` in `native-preamp/Params.h`: `delay_s = 10 + n * 2530`.
const DELAY_SPAN_S: f32 = 2530.0;

/// Per-input send slots (`SENDS_<x>_G<slot>`): 1 echo, 2 grain, 3 roar, 4 verb, 5 moses, 6 fxA bus,
/// 7 fxB bus, 8 punch filter. Same law as `param_conv::surfaceSendSlotNorm`: `norm = (slot - 1) / 7`.
pub const SEND_SLOT_MIN: u8 = 1;
pub const SEND_SLOT_MAX: u8 = 8;
fn default_send_a() -> u8 {
    6
}
fn default_send_b() -> u8 {
    7
}
/// Booth pot: 0 = Booth level as printed, 1..=4 = drives a send of input A..D.
pub const BOOTH_INPUT_MAX: u8 = 4;
fn default_booth_slot() -> u8 {
    3 // roar
}

#[derive(Serialize, Deserialize, Clone, Copy, PartialEq, Debug)]
pub struct DeviceSettings {
    pub standby_enabled: bool,
    pub standby_delay_s: u32,
    /// Send slot the Send A pot of every input drives (default 6, the external FX A loop).
    #[serde(default = "default_send_a")]
    pub send_a_slot: u8,
    /// Send slot the Send B pot of every input drives (default 7, the external FX B loop).
    #[serde(default = "default_send_b")]
    pub send_b_slot: u8,
    /// What the Booth pot drives: 0 = the booth level (default), 1..=4 = a send of input A..D.
    #[serde(default)]
    pub booth_input: u8,
    /// Which send slot of `booth_input` the Booth pot drives (default 3, roar).
    #[serde(default = "default_booth_slot")]
    pub booth_slot: u8,
}

impl Default for DeviceSettings {
    fn default() -> Self {
        Self {
            standby_enabled: true,
            standby_delay_s: 30,
            send_a_slot: default_send_a(),
            send_b_slot: default_send_b(),
            booth_input: 0,
            booth_slot: default_booth_slot(),
        }
    }
}

impl DeviceSettings {
    pub fn path() -> PathBuf {
        crate::midi::config_dir().join("device-settings.json")
    }

    /// Absent, unreadable or out-of-range file -> defaults (warned, never fatal).
    pub fn load(path: &Path) -> Self {
        let text = match std::fs::read_to_string(path) {
            Ok(t) => t,
            Err(e) => {
                if e.kind() != std::io::ErrorKind::NotFound {
                    tracing::warn!("device-settings: {path:?} unreadable ({e}), using defaults");
                }
                return Self::default();
            }
        };
        match serde_json::from_str::<Self>(&text).map_err(|e| e.to_string()).and_then(Self::validate) {
            Ok(s) => s,
            Err(e) => {
                tracing::warn!("device-settings: {path:?} invalid ({e}), using defaults");
                Self::default()
            }
        }
    }

    /// Delay must be 10..=2540 s and a multiple of 10 (the faceplate wire step). Send slots must be
    /// 1..=8 and differ: two pots on one parameter would fight in the engine's takeover.
    pub fn validate(self) -> Result<Self, String> {
        let d = self.standby_delay_s;
        if !(DELAY_MIN_S..=DELAY_MAX_S).contains(&d) || !d.is_multiple_of(DELAY_STEP_S) {
            return Err(format!(
                "standby_delay_s must be a multiple of 10 between {DELAY_MIN_S} and {DELAY_MAX_S}"
            ));
        }
        for (name, v) in [
            ("send_a_slot", self.send_a_slot),
            ("send_b_slot", self.send_b_slot),
            ("booth_slot", self.booth_slot),
        ] {
            if !(SEND_SLOT_MIN..=SEND_SLOT_MAX).contains(&v) {
                return Err(format!("{name} must be between {SEND_SLOT_MIN} and {SEND_SLOT_MAX}"));
            }
        }
        if self.send_a_slot == self.send_b_slot {
            return Err("send_a_slot and send_b_slot must differ".to_string());
        }
        if self.booth_input > BOOTH_INPUT_MAX {
            return Err(format!("booth_input must be between 0 and {BOOTH_INPUT_MAX}"));
        }
        if self.booth_input > 0 && (self.booth_slot == self.send_a_slot || self.booth_slot == self.send_b_slot) {
            return Err("booth_slot is already driven by the Send A or Send B pots".to_string());
        }
        Ok(self)
    }

    /// Temp file + rename, so a torn write never corrupts the sole copy.
    pub fn save_atomic(&self, path: &Path) -> std::io::Result<()> {
        if let Some(parent) = path.parent() {
            std::fs::create_dir_all(parent)?;
        }
        let tmp = path.with_extension("json.tmp");
        let text = serde_json::to_string_pretty(self).map_err(std::io::Error::other)?;
        let res = std::fs::write(&tmp, text).and_then(|_| std::fs::rename(&tmp, path));
        if res.is_err() {
            let _ = std::fs::remove_file(&tmp);
        }
        res
    }

    /// Engine ids with normalized 0..1 values.
    pub fn engine_writes(&self) -> [(u16, f32); 6] {
        [
            (engine_id::SURFACE_IDLE_ENABLED, if self.standby_enabled { 1.0 } else { 0.0 }),
            (
                engine_id::SURFACE_IDLE_DELAY,
                (self.standby_delay_s as f32 - DELAY_MIN_S as f32) / DELAY_SPAN_S,
            ),
            (engine_id::SURFACE_SEND_A_SLOT, send_slot_norm(self.send_a_slot)),
            (engine_id::SURFACE_SEND_B_SLOT, send_slot_norm(self.send_b_slot)),
            (engine_id::SURFACE_BOOTH_INPUT, self.booth_input.min(BOOTH_INPUT_MAX) as f32 / 4.0),
            (engine_id::SURFACE_BOOTH_SLOT, send_slot_norm(self.booth_slot)),
        ]
    }
}

fn send_slot_norm(slot: u8) -> f32 {
    (slot.clamp(SEND_SLOT_MIN, SEND_SLOT_MAX) - 1) as f32 / 7.0
}

#[cfg(test)]
mod tests {
    use super::*;

    fn tmpdir(tag: &str) -> PathBuf {
        let d = std::env::temp_dir().join(format!("devset-{tag}-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&d);
        std::fs::create_dir_all(&d).unwrap();
        d
    }
    fn st(enabled: bool, d: u32) -> DeviceSettings {
        DeviceSettings { standby_enabled: enabled, standby_delay_s: d, ..DeviceSettings::default() }
    }

    #[test]
    fn load_missing_gives_defaults() {
        let d = tmpdir("missing");
        assert_eq!(DeviceSettings::load(&d.join("nope.json")), st(true, 30));
    }

    #[test]
    fn load_corrupt_gives_defaults() {
        let d = tmpdir("corrupt");
        let p = d.join("s.json");
        std::fs::write(&p, "{not json").unwrap();
        assert_eq!(DeviceSettings::load(&p), st(true, 30));
    }

    #[test]
    fn load_out_of_range_gives_defaults() {
        let d = tmpdir("range");
        let p = d.join("s.json");
        std::fs::write(&p, r#"{"standby_enabled":false,"standby_delay_s":5}"#).unwrap();
        assert_eq!(DeviceSettings::load(&p), st(true, 30));
    }

    #[test]
    fn validate_rejects_5_and_2550_and_35() {
        for d in [5, 2550, 35] {
            assert!(st(true, d).validate().is_err(), "{d}");
        }
    }

    #[test]
    fn validate_accepts_10_30_2540() {
        for d in [10, 30, 2540] {
            assert!(st(true, d).validate().is_ok(), "{d}");
        }
    }

    #[test]
    fn roundtrip_save_load() {
        let d = tmpdir("rt");
        let p = d.join("sub").join("s.json");
        let s = st(false, 120);
        s.save_atomic(&p).unwrap();
        assert_eq!(DeviceSettings::load(&p), s);
        assert!(!p.with_extension("json.tmp").exists());
    }

    #[test]
    fn old_file_without_send_slots_loads_with_defaults() {
        let d = tmpdir("old");
        let p = d.join("s.json");
        std::fs::write(&p, r#"{"standby_enabled":false,"standby_delay_s":120}"#).unwrap();
        let s = DeviceSettings::load(&p);
        assert_eq!(s, st(false, 120));
        assert_eq!((s.send_a_slot, s.send_b_slot), (6, 7));
    }

    #[test]
    fn validate_send_slots() {
        let ok = |a, b| DeviceSettings { send_a_slot: a, send_b_slot: b, ..DeviceSettings::default() }.validate();
        assert!(ok(1, 4).is_ok());
        assert!(ok(8, 1).is_ok());
        assert!(ok(0, 7).is_err());
        assert!(ok(6, 9).is_err());
        assert!(ok(4, 4).is_err());
    }

    #[test]
    fn booth_target() {
        let b = |input, slot| DeviceSettings { booth_input: input, booth_slot: slot, ..DeviceSettings::default() };
        assert!(b(0, 6).validate().is_ok(), "booth level: the slot does not matter");
        assert!(b(1, 3).validate().is_ok());
        assert!(b(4, 8).validate().is_ok());
        assert!(b(5, 3).validate().is_err());
        assert!(b(1, 6).validate().is_err(), "Send A already drives slot 6");
        assert!(b(1, 7).validate().is_err(), "Send B already drives slot 7");
        assert!(b(1, 0).validate().is_err());
        let w = b(1, 3).engine_writes();
        assert_eq!(w[4], (engine_id::SURFACE_BOOTH_INPUT, 0.25));
        assert_eq!(w[5], (engine_id::SURFACE_BOOTH_SLOT, 2.0 / 7.0));
        let d = DeviceSettings::default();
        assert_eq!((d.booth_input, d.booth_slot), (0, 3));
    }

    #[test]
    fn engine_writes_send_slots() {
        let w = DeviceSettings::default().engine_writes();
        assert_eq!(w[2], (engine_id::SURFACE_SEND_A_SLOT, 5.0 / 7.0));
        assert_eq!(w[3], (engine_id::SURFACE_SEND_B_SLOT, 6.0 / 7.0));
        let w = DeviceSettings { send_a_slot: 1, send_b_slot: 8, ..DeviceSettings::default() }.engine_writes();
        assert_eq!(w[2].1, 0.0);
        assert_eq!(w[3].1, 1.0);
    }

    #[test]
    fn engine_writes_30s_is_20_over_2530() {
        let w = st(true, 30).engine_writes();
        assert_eq!(w[0], (engine_id::SURFACE_IDLE_ENABLED, 1.0));
        assert_eq!(w[1].0, engine_id::SURFACE_IDLE_DELAY);
        assert!((w[1].1 - 20.0 / 2530.0).abs() < 1e-7);
        assert_eq!(st(false, 10).engine_writes()[0].1, 0.0);
    }
}
