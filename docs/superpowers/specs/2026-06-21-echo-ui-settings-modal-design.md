# Echo module UI refinement + Settings modal

**Date:** 2026-06-21
**Status:** Approved design — ready for implementation plan
**Worktree:** superproject `worktree-echo-ui-settings-modal`; frontend submodule (`nexus-web-ui`) branch `echo-ui-settings-modal`

## Goal

Declutter the Echo (`dubwize`) module panel by keeping only the frequently-used
controls on the face, and moving rarely-touched controls into a Settings modal
opened from a gear icon in the module title bar. Remove dead controls (Noise),
and hardwire Filtering on (no switch).

## Background

- Engine: native C++ `dubwize` processor on track `echo`, proc name `dubwize`;
  return level on `echo_strip` "Gain". All params addressed by display name,
  normalized 0..1.
- The webapp knob (`ParameterKnob`) renders `entry.formatted`, a string computed
  **by the bridge** via `DomainKind` (single source of truth for every scaled /
  named param). `Effects Routing` and `Mod Wave` are currently `DomainKind::Raw`,
  so they display a bare `0.5` instead of a choice name.
- `webapp/frontend` is a **git submodule** (own repo `nexus-web-ui`), so frontend
  edits land on the submodule branch and the superproject pointer is bumped at the
  end. Bridge (`webapp/backend`) and engine (`native-preamp`) edits land on the
  superproject worktree branch.

## Enum label approach (decided)

Add named choices via **bridge formatting** (consistent with every other param):
two new `DomainKind` variants emitting the choice string, so the existing knob
displays the name with zero frontend label logic.

- `DubwizeRouting`: index 0/1/2 → `Feedback` / `Wet` / `Input`
- `DubwizeModWave`: index 0/1 → `Sine` / `Triangle`

The knob keeps its `steps` prop (3 and 2 respectively) for snapping; only the
display string changes. Index derivation must match the engine
(`toDubwizeRouting` = `round(norm*2)`, `toDubwizeModWave` = `round(norm)`).

Rejected alternative: a frontend `stepLabels` prop on `ParameterKnob` — lighter
(no bridge rebuild) but duplicates choice knowledge in the UI and breaks the
"bridge formats everything" convention. Not used.

## Panel layout (after)

**Top row — Tape · Echo · Modulation**

- **Tape**: only the `Digital`/`Tape` switch (`Tone Type`). The four knobs
  (Drive/Comp/Age/Bias) move to Settings.
- **Echo** (center, unchanged): Delay Time, Link, Time 2, Beat Multiply, Feedback,
  Cross Feed, Hold, Tap Tempo.
- **Modulation**: `On` switch (`Mod Enabled`), Rate, Depth. `Wave` moves to Settings.

**Bottom row — Filtering · Decimation · Output**

- **Filtering**: **no `On` switch** (hardwired on — see below). Low cut, Low res,
  High cut, High res.
- **Decimation**: Erosion (`Bit Crush`), Stereo (`Stereo Spread`) — unchanged.
- **Noise**: **removed entirely** (section, switch, and Level knob deleted).
- **Output**: only `Level` (`echo_strip` "Gain"). `Routing` moves to Settings.

## Settings modal

A new `EchoModule.tsx` wrapper mirrors `SamplerModule.tsx`: `NexusModule` with a
`titleBarChildren` `DrawerDialog` (gear `Settings` icon from lucide,
tooltip "Echo settings", `forceDialog`) wrapping a new `EchoSettingsContents`.
Sections inside the modal:

- **Tape**: Drive (`Tape Drive`), Comp (`Tape Comp`), Age (`Tape Age`),
  Bias (`Tape Bias`)
- **Modulation**: Wave (`Mod Wave`, `steps=2`, now labeled Sine/Triangle)
- **Routing**: Effects Routing (`Effects Routing`, `steps=3`, now labeled
  Feedback/Wet/Input)

Reuse the existing `Section` / `EchoKnob` building blocks. The simplest path is to
export `Section` and `EchoKnob` (and the `ECHO_TRACK_NAME` / `ECHO_PROC_NAME`
constants) from `EchoContents.tsx`, or lift them into a small shared file in the
`EchoModule/` folder, so `EchoSettingsContents` can reuse them without duplication.

## Defaults source-of-truth (correction after code inspection)

The **engine** owns the defaults: on connect the bridge requests a defaults dump
(`0xFFFE` frame, `control_channel.rs`) and the engine's `DEFAULT_*` constants
drive both the live boot values and the dumped defaults. The `default_norm` in
`graph_model.rs` is only a **fallback** used before the dump arrives. So runtime
behavior is governed by `native-preamp/dsp/dubwize/DubwizeConstants.h`, not the
bridge table.

### The authoritative engine default is `defaultNorm()`, not the struct constant

Correction found during code review: the engine's boot default is NOT the
`DEFAULT_*` struct initializer in `DubwizeConstants.h`. `applyDefaults()`
(`InputCore.h:484`) iterates every `ParamId` and calls
`setParam(id, defaultNorm(id))`, immediately overwriting the struct initializers.
So the real per-param default — and what the bridge reads via the `0xFFFE`
defaults snapshot — is the value returned by the `defaultNorm()` switch in
`InputCore.h` (see the `native-preamp-kdefaultnorm-positional` memory).

### Filtering — hardwire on

`defaultNorm(DUBWIZE_FILTER_ENABLED)` returned `0.f` (`InputCore.h:419`), so
filtering booted OFF despite `DEFAULT_FILTER_ENABLED = true` (DubwizeConstants.h:98,
which is overwritten). Since the UI switch is removed, set
`InputCore.h:419` `return 0.f → return 1.f`. The default cut freqs are transparent
(LowCut 20 Hz pass-through, HighCut 20480 Hz wide open), so on-by-default adds no
coloration. The bridge fallback `Filtering Enabled` `0.0 → 1.0` is a consistency
tidy (the engine snapshot is authoritative once connected).

### Noise — remove completely

`defaultNorm(DUBWIZE_NOISE_ENABLED)` already returns `0.f` (`InputCore.h:402`), so
noise already booted off (the `−60 dB` level made it silent regardless). The UI
controls are removed. Flipping `DEFAULT_NOISE_ENABLED true → false`
(DubwizeConstants.h:79) is a cosmetic consistency tidy of the (overwritten) struct
initializer — it does not change boot behavior, which `defaultNorm()` already
governs.

## Routing default fix (in scope, opportunistic)

Pre-existing fallback mismatch: bridge `graph_model.rs` defaults `Effects Routing`
to `0.0` (= Feedback/Loop) while the engine defaults to index 1 (= Wet, norm 0.5).
The engine dump already makes runtime default Wet; align the bridge **fallback** to
Wet (norm `0.5`) so the pre-dump fallback and reset default match the engine and the
now-visible label is correct.

## Files touched

Bridge (superproject worktree):
- `webapp/backend/src/graph_model.rs` — add `DubwizeRouting` + `DubwizeModWave`
  to `DomainKind`; set those two params' `DomainKind`; `Filtering Enabled`
  default → 1.0; `Effects Routing` default → 0.5 (Wet).
- `webapp/backend/src/sushi_compat.rs` — `format_domain` arms for the two new
  variants.

Engine (superproject worktree):
- `native-preamp/dsp/dubwize/DubwizeConstants.h:79` — `DEFAULT_NOISE_ENABLED`
  `true → false` (remove the noise path; filtering already defaults true at :98,
  no change there).

Frontend (submodule branch):
- `src/components/PreampModules/EchoModule/EchoContents.tsx` — restructure: drop
  Noise section, drop Filtering `On` + Tape knobs + Mod Wave + Routing; export the
  shared `Section`/`EchoKnob`/constants.
- `src/components/PreampModules/EchoModule/EchoSettingsContents.tsx` — **new**.
- `src/components/PreampModules/EchoModule/EchoModule.tsx` — **new** wrapper.
- `src/App.tsx` — replace inline `<NexusModule moduleName="Echo Module">
  <EchoContents/></NexusModule>` with `<EchoModule/>`.

## Build / deploy

- Bridge: cross-build on the VPS (rust:1 container), extract binary from the
  build-cache volume (not host `target/`), deploy via `deploy-webapp.sh`.
- Frontend: built into the SPA by `deploy-webapp.sh`. **Must redeploy the SPA**
  after frontend changes (a stale bundle silently breaks behaviors).
- Engine: `make` on-device, restart via `start-native.sh`.

## Testing / verification

- Frontend: `npm run build` (type-check + bundle) in the submodule must pass.
- Manual: verify the panel shows the reduced control set, the gear opens the modal
  with Tape/Wave/Routing, the Routing/Wave knobs display named choices, and
  Filtering is audibly active by default with no switch.
- Bridge: `grpcurl` GetFullState shows `Filtering Enabled` default 1.0 and the new
  formatted strings for Routing / Mod Wave.

## Out of scope

- Decimation, Cross Feed, and filter resonances stay on the panel (explicitly kept
  on the face).
- No changes to tap-tempo logic, metering, or routing DSP.
