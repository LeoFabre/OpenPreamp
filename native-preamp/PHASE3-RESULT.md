# Native Preamp — Phase 3 Result (control: bridge sushi_rpc-compat → lean native)

**Date:** 2026-06-17
**Branch:** `tooling/bela-rt-diagnostics`
**Plan:** `docs/superpowers/plans/2026-06-17-native-preamp-phase3.md`
**Architecture chosen:** bridge = sushi_rpc-compat server; native stays gRPC-free / cache-resident.

## What was built (commits)
- **Native engine control surface** — `e7f9e02` (`setParam(ParamId,norm01)` + lock-free SPSC queue, ~165 ParamIds in `Params.h`), `38f4a02` (gain-controllable per-input send fan-out + **0% = -inf dB (linear 0.0) gain law** on sends/inputs/outputs + `fx_bigknob` wired), `c20e91f` (Moses band makeup gains, same 0%-mute law).
- **Native control receiver** — `471bb83` (`ControlServer.h`: localhost `:51099`, 6-byte LE `{u16 id, f32 value}` frames, core-0 thread, single SPSC producer; NO gRPC in the RT process).
- **Bridge** — `db2b279` (proto codegen + static `GraphModel`: 18 tracks / 46 processors / 169 mapped params + `param_to_engine_id` mirroring `Params.h`), `b14fef2` (sushi_rpc-compat services replacing the proxy: ParameterController, AudioGraphController incl. `GetFullState`, NotificationController stream, Transport/System; `control_channel.rs` TCP→native with reconnect backoff). cargo test 33/33, `cargo check --target aarch64` clean.

## Gain law (product-owner requirement) — DONE
Every gain control at **0% applies -inf dB = linear 0.0 (true mute), no floor** — verified for per-input sends, input gains, track-output gains, AND Moses band makeup gains (exact via `setBandMakeupLin`). norm 0.8333 = 0 dB, norm 1.0 = +12 dB.

## End-to-end automated verification (device, no rig needed) — PASS
Cross-built aarch64 bridge deployed (reversibly) to `/opt/nexus/bridge`; native `-p16` + new bridge started:
- **Discovery PASS** — `GetAllProcessors`/`GetAllTracks`/`GetFullState` return the full graph (HTTP 200, grpc-status 0).
- **Param path PASS** — `SetParameterValue(input_strip, Gain=0.5)` via gRPC-Web → bridge logged `control_channel: send id=10 v=0.5` → 6-byte frame to the native engine. 20 rapid calls all 200.
- **Stability PASS** — p16 90s with live control traffic = **0 underruns**; bridge auto-reconnects after a native restart.
- `/ws/meters` live (WS upgrade required, endpoint active).

## Pending — HUMAN rig session (deferred by design)
Open `http://192.168.1.26:8080`, plug audio, and verify: (1) the UI builds from discovery; (2) wiggling a knob audibly changes the sound; (3) the meter bars animate; (4) param-update notifications reflect in the UI; (5) load a sample and verify it plays.

## Known stubs / follow-ups (non-blocking for core control)
- `Create/DeleteProcessorOnTrack` (SampleTower hot-reload) — stubbed SUCCESS.
- `KeyboardController.SendNoteOn/Off` — logged, not forwarded (siren/sampler MIDI path TBD).
- Some NotificationController subscriptions beyond param updates — stubbed empty.
- Formatted value strings are generic `{:.4}` (domain units Hz/dB could be wired later).
- A few sushi-internal send/return/gain processors remain unmapped (no native counterpart) — the controllable ones (incl. the 32 per-input send gains → ids 60-91) are mapped.

## Device state left running
`native-preamp -p 16` + new `/opt/nexus/bridge` (native mode). **Restore sushi prod:** `cp /opt/nexus/bridge.sushi-bak /opt/nexus/bridge` + restart sushi + bridge (SUSHI_ADDR=127.0.0.1:51051).

## Verdict: control plane works end-to-end (plumbing verified). GO to the rig session + Phase 4 (pots, audio-fidelity A/B vs sushi, the stubbed hot-reload/MIDI follow-ups).
