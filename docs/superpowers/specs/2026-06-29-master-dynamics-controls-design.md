# Master dynamics controls — limiter + soft-clip parameter exposure

**Date:** 2026-06-29
**Branch:** `feat/master-dynamics-controls` (superproject + frontend submodule)
**Status:** design approved, pending spec review

## Goal

Expose the master safety stage (`nx::MasterLimiter`, final stage after `master_eq`)
as user-controllable parameters in the webapp. Today the stage offers only two
on/off toggles (`Limiter`, `Soft Clip`); the five DSP constants that shape it are
hardcoded. This work turns those constants into normalized 0..1 parameters and
surfaces them as continuous controls in a new **Master dynamics** panel inside the
Main module, alongside the (relocated) on/off toggles.

## Guiding invariant

**Defaults equal the current constants** — so with every new control left at its
default, the engine output is bit-identical to today. This is the regression gate:
the host A/B harness (`tools/`) must show no change at default settings.

| Param | Range | Default (= current constant) | Default norm |
|---|---|---|---|
| Limiter **Threshold** | −12..0 dBFS | −1 dB (`thr_ = 0.8912509`) | 0.916667 |
| Limiter **Attack** | 0.1..10 ms | 1 ms | 0.090909 |
| Limiter **Release** | 10..500 ms | 80 ms | 0.142857 |
| Soft-clip **Knee** | −12..0 dBFS | −3 dB (`knee_ = 0.7079458`) | 0.75 |
| Soft-clip **Ceiling** | −3..0 dBFS | 0 dB (`ceil_ = 1.0`) | 1.0 |

dB ranges are linear-in-dB (`lin = 10^(dB/20)`); time ranges are linear-in-ms.
All normalizations are plain linear lerps over the range, matching the codebase
convention (even audibly-log params like crossover/BigKnob freq use linear norm).

## Architecture — three layers

The param flow is unchanged from every existing param: webapp normalized 0..1 →
gRPC `setParameterValue` → bridge `ControlChannel::send(engine_id, v01)` →
6-byte LE frame on :51099 → engine `InputCore::pushParam` → `drainParams()` →
`setParam()` → DSP setter. Display values (formatted string + unit) come from the
bridge (`to_domain` / `format_domain`), never computed client-side.

### Layer 1 — Native engine (C++)

**`native-preamp/Params.h`**
- Add 5 `ParamId`s **at the end of the enum**, after `MOSES_BYPASS` and before
  `_COUNT`. This is mandatory: the bridge's `u16` reverse-map keys on enum
  ordinals, so existing ordinals must not shift (same rule the `MOSES_BYPASS`
  comment documents).
  ```
  MASTER_LIM_THRESHOLD,   // dBFS, limiter threshold
  MASTER_LIM_ATTACK_MS,   // ms, limiter attack
  MASTER_LIM_RELEASE_MS,  // ms, limiter release
  MASTER_CLIP_KNEE,       // dBFS, soft-clip knee
  MASTER_CLIP_CEILING,    // dBFS, soft-clip ceiling
  ```
- Add 5 `param_conv` helpers mirroring the bridge ranges exactly:
  ```
  toMasterLimThreshLin(n) = pow(10, lerp(n,-12,0)/20)
  toMasterLimAttackMs(n)  = lerp(n, 0.1, 10)
  toMasterLimReleaseMs(n) = lerp(n, 10, 500)
  toMasterClipKneeLin(n)  = pow(10, lerp(n,-12,0)/20)
  toMasterClipCeilLin(n)  = pow(10, lerp(n,-3,0)/20)
  ```

**`native-preamp/dsp/MasterLimiter.hpp`**
- Replace the hardcoded `thr_`, `knee_`, `ceil_` and the `prepare()`-set attack/
  release with values driven by 5 new setters:
  `setThresholdLin(float)`, `setAttackMs(float)`, `setReleaseMs(float)`,
  `setKneeLin(float)`, `setCeilingLin(float)`. Members keep their current values
  as in-class defaults so a `MasterLimiter` constructed but never `setParam`'d
  still sounds identical.
- **Edge-case guard in `softClip()`**: knee can reach 0 dB (lin 1.0) while ceiling
  can drop to −3 dB (lin ~0.707), so `ceil_ <= knee_` is reachable and would make
  `(ceil_ - knee_)` zero/negative. Guard: if `ceil_ <= knee_`, hard-clamp
  `|out|` to `ceil_` (no tanh). Keep the existing transparent path for `a <= knee_`.
  Cheapest correct form: compute `denom = ceil_ - knee_`; if `denom <= 1e-6f`,
  return `copysign(min(a, ceil_), x)`.

**`native-preamp/InputCore.h`**
- `defaultNorm()` switch: add the 5 cases with the default norms from the table
  (protected by `-Wswitch`, per the `native-preamp-kdefaultnorm` memory).
- `setParam()` switch: add 5 cases routing each ParamId through its `param_conv`
  helper into the matching `masterLimiter_` setter.

### Layer 2 — Bridge (Rust)

**`webapp/backend/src/graph_model.rs`** — extend the `master_dynamics` processor
(currently ids 0/1 = `Limiter`/`Soft Clip` bools) with ids 2..6:
```
p_dk(2, "Threshold", "dB", 0.916667, E::MASTER_LIM_THRESHOLD,  DomainKind::MasterLimThreshDb),
p_dk(3, "Attack",    "ms", 0.090909, E::MASTER_LIM_ATTACK_MS,  DomainKind::MasterLimAttackMs),
p_dk(4, "Release",   "ms", 0.142857, E::MASTER_LIM_RELEASE_MS, DomainKind::MasterLimReleaseMs),
p_dk(5, "Knee",      "dB", 0.75,     E::MASTER_CLIP_KNEE,      DomainKind::MasterClipKneeDb),
p_dk(6, "Ceiling",   "dB", 1.0,      E::MASTER_CLIP_CEILING,   DomainKind::MasterClipCeilDb),
```
- Add the 5 `DomainKind` variants to the enum (graph_model.rs:39+).
- `build.rs` regenerates `E::*` engine-id constants from the Params.h enum
  automatically; no manual id wiring. Requires the VPS build to see the updated
  Params.h (workdir is rsync'd — see `vps-nexus-preamp-not-a-clone` memory).

**`webapp/backend/src/sushi_compat.rs`** — add the 5 variants to BOTH `to_domain`
(numeric domain) and `format_domain` (display string), with lerp ranges identical
to the engine helpers:
```
MasterLimThreshDb  => lerp(-12,0),  fmt_db          // "-1.0 dB"
MasterLimAttackMs  => lerp(0.1,10), "{:.2} ms"      // "1.00 ms"
MasterLimReleaseMs => lerp(10,500), "{:.0} ms"      // "80 ms"
MasterClipKneeDb   => lerp(-12,0),  fmt_db          // "-3.0 dB"
MasterClipCeilDb   => lerp(-3,0),   fmt_db          // "0.0 dB"
```

### Layer 3 — Webapp (React, frontend submodule)

**New `MasterDynamicsSettings.tsx`** (under `src/components/PreampModules/MainModule/`):
- Track resolved via `useProcessorTrack('master_dynamics', 'master')`; processor
  `'master_dynamics'`.
- Two `Section`s (reuse `EchoShared` `Section`/`SectionHeader`):
  - **Limiter**: an enable Switch (`Limiter` bool) + `ParameterKnob` Threshold /
    Attack / Release.
  - **Soft Clip**: an enable Switch (`Soft Clip` bool) + `ParameterKnob` Knee /
    Ceiling.
- Knobs: continuous (no `steps`), `theme='stone'`, `size='small'`, matching the
  Moses/Reverb knob style. Value text comes from `entry.formatted`/`entry.unit`.
- The enable toggles use the same discrete pattern as the current
  `MasterToggleItem` (`externalLerpMs: 0`, jump on change).

**`MainModule.tsx`** — add a second `DrawerDialog` button in the title bar next to
the existing Crossover one (icon e.g. `Activity`/`Gauge`), title "Master dynamics",
rendering `MasterDynamicsSettings`.

**`SettingsMenu.tsx`** — **remove** the two `MasterToggleItem` entries (`Limiter`,
`Soft Clip`); they move into the new panel per the design decision. Remove the now-
unused `MasterToggleItem` helper if nothing else references it.

## Out of scope (YAGNI)

- No new makeup/output gain stage (the user confirmed "soft gain" = existing
  soft-clip, not a separate gain).
- No `Drive` for the soft-clip (declined).
- No changes to metering (slot 7 readout stays as-is).
- No autostart/appliance work.

## Build & deploy

- **Engine**: edit the 3 C++ files → on-device `make -C /root/Bela PROJECT=native-preamp`
  → restart via `~/nexus-utils/start-native.sh`. Stop first with
  `~/nexus-utils/stop-native.sh` (never `pkill -x`).
- **Bridge**: edit the 2 Rust files → cross-build on the VPS (rust:1 container) →
  deploy the binary **from the build-cache volume** (not host `target/`; see
  `vps-bridge-binary-in-volume` memory) → restart via `start-bridge-native.sh`.
- **SPA**: build + deploy via `./deploy-webapp.sh`. The SPA **must** be redeployed
  after frontend changes (stale bundle breaks param hydration — see
  `spa-redeploy-after-frontend-changes` memory).
- Pre-deploy: **diff the device's `Params.h` against this branch** before deploying
  (the device may run a feature branch ahead of master — `device-may-run-feature-branch`
  memory — and any ordinal drift corrupts the bridge u16 map).

## Testing & verification

1. **Host A/B regression gate** (`tools/`): with all 5 params at default norms, the
   master stage output is bit-identical to pre-change. This is the primary correctness
   gate for the DSP edit.
2. **Range/format check**: confirm bridge `format_domain` renders the expected
   strings at defaults (Threshold "-1.0 dB", Attack "1.00 ms", Release "80 ms",
   Knee "-3.0 dB", Ceiling "0.0 dB") and at extremes; confirm engine denorm matches.
3. **softClip guard unit check**: knee 0 dB + ceiling −3 dB produces bounded,
   non-NaN output (`|out| <= ceil_`).
4. **On-device**: sweep each knob, confirm audible behavior + meter (slot 7) response
   and **0 underruns** at `-p16` (non-negotiable — `never-accept-live-glitch` memory).
5. **Webapp**: knobs hydrate with formatted values on load; toggles moved to the
   panel work and are gone from the navbar Settings menu.

## Risks

- **Enum ordinal drift** vs the device build — mitigated by appending at end + the
  pre-deploy Params.h diff.
- **knee ≥ ceiling** division — mitigated by the `softClip()` guard.
- **Engine/bridge range divergence** — both sides must use identical lerp endpoints;
  enumerated explicitly above to keep them in lockstep.
