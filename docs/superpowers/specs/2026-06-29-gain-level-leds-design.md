# RGB gain-level LEDs + pre/post-gain meter tap

**Date:** 2026-06-29
**Status:** Design approved, spec under review
**Branch:** `worktree-gain-level-leds`

## Goal

Add a small RGB level-indicator LED next to each of the **6 gain pots** in the Main
module (4 input gains A–D + 2 FX-return gains A/B). Each LED's colour encodes the
signal level at that point (green → amber → red), driven by new native peak meters
through the existing shm meter pipeline. A **single global pre/post-gain toggle** in
the Main module selects what the meters measure. The data model is kept
forward-compatible so the same meter data can later drive the **physical faceplate
RGB LEDs** (the 6 single-colour red `Gain_LED` domes already drilled into the plate)
once a pot/LED acquisition layer (MCU vs. I2C) is chosen.

## Background / current state

- The 6 gain pots are all `nxstrip::Strip` instances:
  `input_strip{,_b,_c,_d}` (param `Gain`) and `fxA_strip` / `fxB_strip` (param `Gain`).
  Strip chain: `input trim → HP → LP → tube sat → 3-band EQ → gain`.
- **Meter pipeline** (CLAUDE.md "Meters (shm pipeline)"): metering writers publish into
  POSIX shm `/dev/shm/nexus-meters` (32 slots × {frame_counter, flags, 8×f32}); the
  bridge exposes binary frames at `GET /ws/meters`; the webapp reads them in a rAF loop
  via `webapp/frontend/src/lib/meters.ts` (`acquireMeters`, `getSlotValues`,
  `isSlotFresh`). **gRPC is control-only — never used for metering.**
- The slot contract already **reserves** slots **1–4 = `input_strip{,_b,_c,_d}`**,
  **5 = `fxA_strip`**, **6 = `fxB_strip`** (NXStrip peak L/R), but the **native engine
  does not write them** today — `InputCore` only claims slots **0** (Moses), **7**
  (master limiter), **8** (siren LED). This spec populates slots 1–6.

  > Note: CLAUDE.md's prose currently lists "1-4 = input_strip…, 5 = fxA_strip,
  > 6 = fxB_strip". The reader-side constants in `meters.ts` only define
  > `METER_SLOT_MOSES`/`_MASTER`/`_SIREN`. This spec adds the input/return slot
  > constants and starts writing those slots.

- Reference for the navbar widget that already works this way:
  `webapp/frontend/src/components/MasterLimiterMeter.tsx` (slot 7) — green→amber→red
  output bar with fast-attack / slow-decay ballistics and quantized setState. The
  new LED reuses its colour map and ballistics.

## Definitions: pre-gain vs post-gain

Confirmed with the user:

- **pre-gain** = **raw input level** — peak of the buffer **before** `Strip::process`
  (before trim/HP/LP/sat/EQ/gain).
- **post-gain** = level **after gain and EQ** — peak of the buffer **after**
  `Strip::process` (the strip output: HP/LP/sat/EQ + gain all applied).

Both tap points are buffers `InputCore` already owns, so **`Strip` does not change**.
Because the toggle is global, `InputCore` computes only the selected peak each block:
scan the input buffer *before* the strip call (pre) or the output buffer *after* (post).

## Architecture

Three layers, plus a documentation-only fourth for the hardware path.

### 1. Native engine — peak metering (`native-preamp/`)

- **`Params.h`**: add one global bool param `METER_TAP_PRE` (0 = post [default],
  1 = pre). Add its `defaultNorm()` `case P::METER_TAP_PRE: return 0.f;` — per the
  `native-preamp-kdefaultnorm-positional` lesson, every new `ParamId` needs an explicit
  `case` or the `-Wswitch` guard fires / defaults desync.
- **`ControlServer.h`**: expose the param so the bridge/webapp can read+set it like the
  other global bools (`MASTER_LIMITER_ENABLED` / `MASTER_CLIP_ENABLED`). Internal id
  lowercase (e.g. `meter_tap_pre`).
- **`InputCore.h`**:
  - At setup (non-RT, in the existing constructor block alongside the slot-0/7/8
    `claim`s), add **6 `MeterShmWriter`s** claiming slots **1, 2, 3, 4** (inputs A–D),
    **5** (fxA), **6** (fxB).
  - Each processed block, read the `METER_TAP_PRE` flag once. For each of the 6 strips:
    - **pre** → compute `max|x|` over the **input** buffer (L and R) *before* the strip
      processes it;
    - **post** → compute `max|x|` over the **output** buffer (L and R) *after*.
    - Write `values[0] = peakL`, `values[1] = peakR` to that strip's slot (matching the
      "NXStrip peak L/R" contract). Other values left 0.
  - The peak scan is a cheap `max` over the block (RT-safe: no alloc/lock/syscall,
    relaxed atomic stores via `MeterShmWriter`, exactly like slots 0/7/8). Audio output
    is unchanged (bit-identical) — we only read the buffers.
- **`render.cpp`** ordering: capture pre-peak before, post-peak after each strip — must
  not be defeated by in-place processing (`in == out`). Compute the pre-peak *before*
  the strip call so the input buffer isn't yet overwritten.

### 2. Webapp — the RGB level LED (`webapp/frontend/`)

- **`src/lib/meters.ts`**: add slot constants
  `METER_SLOT_INPUT_A=1, _INPUT_B=2, _INPUT_C=3, _INPUT_D=4, METER_SLOT_FXA=5,
  METER_SLOT_FXB=6`, with the same contract doc-comment as the existing constants.
- **New component `src/components/controls/GainLevelLed.tsx`**: a small dot
  (~7–9 px) rendered at the **bottom-right of the gain knob** (mirroring the faceplate
  LED placement). Props: `slot: number` (+ optional `title`/size). Behaviour mirrors
  `MasterLimiterMeter`:
  - owns its meter subscription (`useEffect(() => acquireMeters(), [])`);
  - rAF loop reads `getSlotValues(slot)`, takes `level = max(peakL, peakR)` → dB,
    applies the master meter's **green→amber→red** colour map and ballistics
    (instant attack, ~48 dB/s decay), with **glow + brightness scaling by level**;
  - dim grey when the slot is stale (`!isSlotFresh`) or meters are disabled
    (`useSettingsStore`);
  - quantized `setState` so frames don't churn React (same discipline as the others).
  - Reuse the colour-map / dB-ratio helpers from `MasterLimiterMeter` by extracting
    them into a tiny shared module (e.g. `src/lib/meterColor.ts`) so the LED and the
    navbar widget can't drift apart. (Targeted, in-scope refactor.)
- **Wiring**:
  - `InputControls.tsx`: render `<GainLevelLed slot={…}>` adjacent to the `Gain` knob,
    mapping input letter a/b/c/d → slot 1/2/3/4.
  - `FxReturnsColumn.tsx`: render it adjacent to each group's `Gain` knob,
    FX A → slot 5, FX B → slot 6.
  - Placement is a small absolutely-positioned dot on the knob cell so the grid layout
    is unchanged.

### 3. Webapp — the global pre/post toggle (`webapp/frontend/`)

- A single labelled toggle in `MainModuleContents.tsx` (near the inputs/returns row),
  using the existing `ParameterToggleSwitch`, bound to the new global `METER_TAP_PRE`
  param. Addressed the same way `SettingsMenu.tsx`'s `MasterToggleItem` binds
  `master_dynamics` global bools (`useProcessorTrack` + `makeKey` + `useParameterControl`),
  on whichever processor `METER_TAP_PRE` is hung from in `ControlServer.h`.
- Labels: **POST** (default) / **PRE**. One control governs all 6 LEDs.

### 4. Forward-compatible physical wiring (documentation only — no firmware now)

- The 6 gain pots map **1:1 to shm slots 1–6**. The future LED driver (MCU or I2C, per
  the open pot-takeover/acquisition TODO) reads the **same `nexus-meters` shm** (or the
  bridge `/ws/meters` frame) and applies the **same colour map** as `meterColor.ts`, so
  the physical RGB LEDs match the webapp exactly. Same pre/post-gain `METER_TAP_PRE`
  flag governs both.
- **Faceplate follow-up (not built now)**: the current 6 single-colour red `Gain_LED`
  domes (5 mm, `hardware/faceplate/main_module_faceplate.py`, toggle `build_gain_leds`)
  are upgraded to RGB (e.g. WS2812B addressable or common-anode RGB). Captured as a
  hardware task; out of scope for this implementation.

## Data flow

```
audio block ──▶ InputCore (per strip):
                  read METER_TAP_PRE
                  pre?  peak = max|input buffer|   (before Strip::process)
                  post? peak = max|output buffer|  (after  Strip::process)
                  MeterShmWriter[slot 1..6].write(peakL, peakR)
                          │
                  /dev/shm/nexus-meters  (relaxed atomic, RT-safe)
                          │
                  bridge  GET /ws/meters  (binary frame, ~30 Hz)
                          │
   meters.ts (rAF, zero-copy view)  ──▶  GainLevelLed (per slot)
                                          max(L,R) → dB → colour+glow
   [future] LED driver (MCU/I2C) ── same shm/frame, same colour map ──▶ faceplate RGB
```

## Error handling / edge cases

- **Stale slot / meters off**: LED goes dim grey (reuses `isSlotFresh` + the
  `metersEnabled` gate), exactly like `MasterLimiterMeter`.
- **In-place strip processing** (`in == out`): pre-peak is captured *before* the strip
  call so it isn't lost. (render.cpp ordering requirement above.)
- **Default safety**: `METER_TAP_PRE` defaults to **post** (0). With a flat default
  strip (trim unity, HP/LP/sat/EQ off) pre and post differ only by the gain multiply.
- **RT discipline** (CLAUDE.md): no logging from the RT path; shm writes only; no gRPC
  for meters. Peak scan is O(block) `max`, negligible vs. the DSP already running.
- **Bit-identical audio**: metering only reads buffers; the audio output is unchanged.

## Testing / verification

- **Native**: build on-device (`make -C /root/Bela PROJECT=native-preamp`), restart via
  `~/nexus-utils/start-native.sh`. Verify **0 underruns** at `-p16` (per
  `never-accept-live-glitch`) using `nexus-utils/bench-native.sh` — non-negotiable.
  Confirm slots 1–6 advance in the WS frame (e.g. transient signal moves the right LED).
- **Pre/post**: flip the toggle, confirm the engine value round-trips (GetFullState) and
  that a gain change moves the LED only in **post** mode (pre is gain-independent).
- **Webapp**: redeploy the SPA (`./deploy-webapp.sh`) — per
  `spa-redeploy-after-frontend-changes`, deploying only the bridge binary is not enough.
  Visually confirm each LED tracks its channel and dims when meters are disabled.

## Out of scope (YAGNI)

- Per-channel pre/post toggles (one global toggle only).
- Physical LED firmware / acquisition layer (MCU vs. I2C still undecided).
- Numeric dB readouts, peak-hold markers, or a bar meter (single hue-encoded LED only).
- Metering any non-gain pots.

## Multi-agent / integration notes

- Implemented on an isolated worktree (`worktree-gain-level-leds`) per the
  `multi-agent-safe-merge-and-isolated-build` lesson; another agent is active in the
  shared workdir.
- Frontend changes land on a dedicated submodule branch; merge by **pushing the
  submodule branch first**, then FF the superproject pointer
  (`git push origin <feat>:master`). Do **not** scp-patch a stale tree.
- The frontend submodule must be initialised in the worktree to the current working
  state (`479cfe6`, which has the components referenced here), not the recorded
  `261a866`, before implementing — confirm with the user if the two diverge in the
  files we touch (`InputControls`, `FxReturnsColumn`, `meters.ts`, `MasterLimiterMeter`).
