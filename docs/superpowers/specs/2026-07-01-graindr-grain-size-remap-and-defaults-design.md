# Graindr — grain-size potentiometer remap + new defaults

**Date:** 2026-07-01
**Branch:** `feat/graindr-tuning` (main checkout, off origin/master)
**Status:** design approved, pending spec review

## Goal

Make the Graindr grain-size control easier to dial in small values, and ship more
useful Graindr defaults. Two independent-but-related changes:

1. **Grain-size remap** — a piecewise-linear normalized→ms curve so the musically
   important small grains (1–50 ms) get the **first 20 %** of the knob travel, and
   50–1000 ms fills the remaining 80 %.
2. **New defaults** — Tone Type = Digital, Pitch = +5 st, Grain Size = 25 ms,
   Shimmer = 70 %.

No new parameters, no frontend changes — the knob stays linear in 0..1; the backend
curve does the work, and the webapp only displays the bridge-formatted value.

## Grain-size mapping (piecewise linear)

Breakpoint at norm `0.2` = 50 ms (continuous — both segments give 50 ms there):

- `norm ∈ [0, 0.2]`  →  `ms = 1 + norm * 245`        (1 → 50 ms; slope 49/0.2 = 245)
- `norm ∈ (0.2, 1]`  →  `ms = 50 + (norm − 0.2) * 1187.5`  (50 → 1000 ms; slope 950/0.8 = 1187.5)

Inverse (for the 25 ms default, which sits in the first segment):
`norm = (25 − 1) / 245 = 0.097959`.

This mapping MUST be implemented identically in two places (lockstep, like every
other Graindr range):

- **Engine**: `param_conv::toGrainSize(float n)` in `native-preamp/Params.h`
  (currently `lerp(n, 1, 1000)`).
- **Bridge**: `DomainKind::GrainSizeMs` in `webapp/backend/src/sushi_compat.rs`,
  in BOTH `to_domain` (numeric) and `format_domain` (string `{:.1} ms`)
  (both currently `lerp(norm, 1, 1000)`).

Display format stays `{:.1} ms` (25 ms → "25.0 ms", 50 → "50.0 ms", 1000 → "1000.0 ms").

## New defaults

Set in BOTH the engine `InputCore::defaultNorm()` switch AND the bridge
`graph_model.rs` graindr processor `default_norm` (they currently disagree for
Grain Size — engine 0.04905 = 50 ms, bridge 0.0 = 1 ms — this aligns them):

| Param | ParamId | Value | norm | Engine default (was) | Bridge default (was) |
|---|---|---|---|---|---|
| Tone Type | `GRAINDR_TONE_TYPE` | Digital (`ANALOG=0, DIGITAL=1`) | **1.0** | 0.0 | 0.0 |
| Pitch Shift | `GRAINDR_PITCH_SHIFT` | +5 st (range −12..12) | **0.708333** | 0.5 | 0.5 |
| Grain Size | `GRAINDR_GRAIN_SIZE` | 25 ms (new curve) | **0.097959** | 0.04905 | 0.0 |
| Shimmer | `GRAINDR_SHIMMER` | 70 % (range 0..100) | **0.70** | 0.0 | 0.0 |

`GRAINDR_TONE_TYPE` maps via `toInt(norm, 0, 1)`: norm 1.0 → int 1 → `ToneType::DIGITAL`.
Pitch/Shimmer ranges and their conversions are unchanged — only the default norms move.

## Files

- `native-preamp/Params.h` — rewrite `param_conv::toGrainSize` to the piecewise curve.
- `native-preamp/InputCore.h` — `defaultNorm()`: 4 changed cases (values above).
- `webapp/backend/src/sushi_compat.rs` — `GrainSizeMs` piecewise in `to_domain` + `format_domain`.
- `webapp/backend/src/graph_model.rs` — graindr proc `default_norm` for Pitch Shift,
  Grain Size, Shimmer, Tone Type (values above).
- No frontend change.

## Out of scope (YAGNI)

- No change to Tone Type display (stays `DomainKind::Raw`); only its default moves.
- No log/exponential within-segment curve (linear per segment, per decision).
- No new params; no knob/steps changes in the webapp.

## Testing

1. **Engine host unit test** (`param_conv::toGrainSize` is pure) — assert:
   `toGrainSize(0.0)=1`, `toGrainSize(0.2)=50`, `toGrainSize(1.0)=1000`,
   `toGrainSize(0.097959)≈25` (±0.05), and continuity at 0.2 (both formulas → 50).
2. **Bridge unit tests** — `format_domain(GrainSizeMs, …)` at norm 0.0 → "1.0 ms",
   0.2 → "50.0 ms", 1.0 → "1000.0 ms", 0.097959 → "25.0 ms" (rounded). `to_domain`
   likewise. Plus a graindr default-format test if one exists, or extend it.
3. **Device** — deploy engine + bridge (+ SPA rebuild), `GetFullState` shows the
   graindr defaults: Grain Size "25.0 ms", Pitch Shift "+5.0 st", Shimmer "70.0%",
   Tone Type digital (norm 1.0); **0 underruns** at -p16.

## Build & deploy

Same pipeline as the master-dynamics work: engine `make` on-device, bridge cross-built
on the VPS (rust:1 container; needs `CARGO_TARGET_AARCH64_UNKNOWN_LINUX_GNU_LINKER=aarch64-linux-gnu-gcc`
and the binary extracted from the build-cache volume), SPA via `deploy-webapp.sh`
(device currently reachable at `192.168.1.26`, not `bela.local`). Pre-deploy: diff the
device `Params.h` against this branch (ordinals) — though this change adds NO new
ParamIds, so ordinals are unaffected.

## Risks

- **Engine/bridge curve divergence** — both must use identical breakpoint (0.2) and
  slopes (245, 1187.5); enumerated above to keep them in lockstep.
- **Default norm ≠ intended value** if computed wrong — the host + bridge tests pin
  the exact ms each default maps to.
