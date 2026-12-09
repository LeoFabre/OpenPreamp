# Webapp migration: Python backend → nexus-bridge (gRPC-Web) + NXStrip config adaptation

Date: 2026-06-10
Status: implemented in the same session (autonomous run — decisions recorded here).

## Goal

Replace the Python backend (WS :8082 + HTTP :8081) with the existing Rust
`nexus-bridge` (gRPC-Web proxy + static server, :8080) without losing frontend
functionality: every knob/switch in the webapp must keep linking to a real Sushi
parameter of the current production config (`bela-project/nexus-preamp.json`),
which consolidated gains/EQs/filters into NXStrip instances.

## Architecture

```
before: browser ──WS json──> python backend ──gRPC──> sushi :51051
after:  browser ──gRPC-Web──> nexus-bridge  ──gRPC──> sushi :51051
                 (same origin :8080, SPA also served by the bridge)
```

- The bridge is transparent: the frontend speaks `sushi_rpc` directly.
- Codegen: `sushi_rpc.proto` copied into `webapp/frontend/proto/` (source:
  sushi checkout `rpc_interface/protos/`, matches the deployed sushi build).
  Generated with `@bufbuild/buf` + `protoc-gen-es`; runtime client
  `@connectrpc/connect-web` (`createGrpcWebTransport` — compatible tonic-web,
  supports unary + server-streaming).

### New client lib `src/lib/sushi.ts` (replaces `src/lib/ws.ts`)

Same public surface so components change minimally:
- `initSushi()` (called once in App):
  1. `AudioGraphController.GetAllTracks` → `GetTrackProcessors` per track →
     `ParameterController.GetProcessorParameters` per processor.
     Builds the name⇄id registry: `track name → id`, `processor name → id`,
     `(processorId, parameterName) → parameterId`, and reverse maps for
     notifications. Processor names are globally unique in sushi.
  2. Hydrates the zustand param store (`GetParameterValue` normalized +
     `GetParameterValueAsString` formatted, batched with `Promise.all`).
  3. Opens `NotificationController.SubscribeToParameterUpdates` (empty
     blocklist) and feeds `param store` on each `ParameterUpdate`
     (normalized_value, domain_value, formatted_value).
- `setParam(track, proc, param, v01)` → `SetParameterValue` (normalized 0..1,
  per Sushi convention). Throttling stays in `useParameterControl` (unchanged).
- `sendNoteOn/Off(track, note, velocity, channel)` → `KeyboardController`
  (velocity converted 0..127 → 0..1 float).
- Connection state snapshot keeps the `{readyState 0|1|2|3, url,
  lastMessageAt, lastError, reconnects}` shape (WSStatus reuses it, relabeled
  "Bridge"). Stream end/error → auto-reconnect after 1.5 s.
- `resync()` re-runs hydration (replaces the old `get_state` WS message).

Base URL: `VITE_BRIDGE_URL` override; defaults to `window.location.origin` in
prod (SPA is served by the bridge) and `http://bela.local:8080` in `vite dev`.

### Sample upload moves into the bridge (Rust)

The python backend's only REST feature actually used by the front is
`POST /api/samples/upload` (multipart "files"). The bridge gains a third Steer
branch: `POST /api/samples/upload` parsed with `multer`, files written to
`SAMPLES_DIR` (env, default `/root/SampleTower/samples`; SampleTower reads
`$HOME/SampleTower/samples_config.json` → slot config rewrite stays a future
task, parity with the python backend which also only stored files for the
dummy-data library UI). Filenames sanitized; 200 MB cap per file.

## Parameter remapping (front → new config)

Internal sushi processors expose lowercase ids (`gain`, `wet`, `room_size`,
`damp`); VST3 DPF plugins expose display names (`HP Freq`, `EQ Low`, …) — both
verified against plugin sources and `initial_state` of the prod config.

| Module | Old (track / proc / param) | New |
|---|---|---|
| Inputs A-D | `{t}_gain`/`gain`, `{t}_eq`/`highshelf_gain`,`peak_gain`,`lowshelf_gain` | NXStrip `input_strip[(_b/_c/_d)]` / `Gain`, `EQ High`, `EQ Mid`, `EQ Low` |
| Moses | track `input_a`, proc `Moses` | track `moses`, proc `Moses` (params unchanged: `Band N *`, `Crossover A/B/C`) + new `moses_send_a..d` input row |
| Filter module | track `filter` (gone from config) | **module removed** |
| Echo | proc `StrangeReturns`; `Bit Depth`, `Stereo Type`, `HighCut/LowCut Cutoff`; `echo_gain`/`Gain` | proc `dubwize`; `Bit Crush`, `Ping Pong`, `HighCut Freq`/`LowCut Freq`; level → `echo_strip`/`Gain` |
| SubRoar | `roar_lowpass_filter`/`frequency`; `roar_verb`/`Mix`,`Size`,`Decay`; `roar_highpass_filter`/`frequency`; `roar_out_gain`/`Gain` | `roar_lp_strip`/`LP Freq`; `roar_verb`/`wet`,`room_size`,`damp` (freeverb ids); `roar_strip`/`HP Freq`; `roar_strip`/`Gain`. Duplicate "Low cut" knob dropped. |
| Reverb | `reverb_highpass_filter`/`frequency`; `reverb_processor`/`Decay`,`Predelay`,`Size`; `JuceAutoFilter`/* ; `reverb_lowpass_filter`/`frequency`; `verb_gain`/`Gain` | `verb_in_strip`/`HP Freq`; `reverb_processor`/`damp`,`width`,`room_size` (Predelay → Width, freeverb has no predelay); **JuceAutoFilter knobs removed** (not in config); `verb_out_strip`/`LP Freq`; `verb_out_strip`/`Gain` |
| Grain | `grain_gain`/`Gain`; Graindr `Strech` | `grain_gain`/`gain`; Graindr `Stretch` (DPF port fixed the typo) |
| Sampler | unchanged (`SampleTower` names verified) ; sends unchanged | — |
| Master EQ | unchanged (`master`/`master_eq`, EQ13 band names verified) | — |
| Send rows | `echo/grain/roar/verb_send_[a-d]` / `gain` | unchanged |

## UI chrome

- `WSStatus` → `BridgeStatus` semantics (same component, new lib, label
  "Bridge"). TempNavbar: "Close WS"/"Open WS" → disconnect/connect;
  "Get cached"/"Force resync" → single "Resync" (re-hydrate); Print State kept.

## Deploy

`deploy-webapp.sh` rewritten: no wheels/no python. Builds the SPA, rsyncs
`dist/` to `/opt/nexus/dist`, optionally deploys a cross-built bridge binary to
`/opt/nexus/bridge` when present, restarts via `nexus-utils/start-bridge.sh`.
UI served at `http://bela.local:8080`.

## Error handling

- Unknown name lookups in `setParam` log a console warning (no throw — knob
  stays usable once registry loads).
- Init failures retry with the same 1.5 s backoff as stream drops.
- Bridge upload returns 400 on malformed multipart, 413 over size cap, 500 on IO.

## Testing

- `npm run build` (tsc + vite) must pass.
- `cargo build` for the bridge must pass (upload endpoint compiled in).
- End-to-end against the device requires the Bela (unreachable at design time);
  manual checklist: state hydration, knob → sushi → notification round-trip,
  sampler pads (note on/off), upload.
