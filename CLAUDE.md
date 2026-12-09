# nexus-preamp

Preamp/effects system running on Bela PocketBeagle2 (aarch64, 442MB RAM, Debian Bookworm).
**The stack is the native C++ engine** (`native-preamp/`, built on-device) + `nexus-bridge`
(Rust, `webapp/backend/`, :8080 — gRPC-Web / sushi_rpc-compat, also serves the SPA and
`POST /api/samples/upload`) + the React webapp. **Sushi is no longer in the stack.** Its prod configs
(`bela-project/`) and the DPF VST3 plugins (`plugins/`) were removed from the tree once the native
equivalents landed; recover them from git history if a fidelity A/B is ever needed. The wire protocol
stays sushi_rpc-compatible, so `sushi` still legitimately appears in bridge/engine identifiers.

## Build & Deploy

- **Native engine**: built on-device (g++ present, no Docker) — `make -C /root/Bela PROJECT=native-preamp CPPFLAGS=-std=c++17`
  (project at `/root/Bela/projects/native-preamp/`). Header-only DSP under `native-preamp/dsp/`, params in
  `native-preamp/Params.h`. Iterate: `scp` the changed source, `make`, then `~/nexus-utils/start-native.sh`
  (robust stop + start `-p16`).
- **Bridge + SPA**: `./deploy-webapp.sh` (builds the SPA → `/opt/nexus/dist`, deploys the cross-built
  bridge → `/opt/nexus/bridge`, restarts via `start-bridge-native.sh`). Bridge cross-built on the VPS
  (rust:1 container) — see `webapp/backend/README.md`.
- **The Bela runs the OpenPreamp-BRANDED stack, this repo is still nexus-named** (since 2026-07-30):
  `/opt/openpreamp/{bridge,dist}`, `~/openpreamp-utils/` (`start-engine.sh` = bridge FIRST then engine,
  `stop-engine.sh`, `bench-engine.sh`, `e2e-rpc-smoke.sh`; generated from `nexus-utils/`, see Device ops), engine project `/root/Bela/projects/audio-engine`
  (log `/dev/shm/audio-engine.log`), shm `/dev/shm/openpreamp-meters`, env `OPENPREAMP_*`, gRPC package
  **`openpreamp_rpc`** (beyond the rebrand spec's D4 — bridge and SPA must agree, it is in every method
  path). **The pipeline is `tools/rebrand/deploy-openpreamp.sh`** (`make-openpreamp-tree.sh` = the rename
  table, recovered 2026-10-29; phases tree/spa/bridge/engine/deploy/verify, backups `.pre-<stamp>`).
  `deploy-webapp.sh` and `nexus-utils/start-native.sh` target the OLD layout and do NOT work on the device.
- **Desktop host** (Epic 7 — `desktop/`, **iPlug2** since story 7-10, 2026-10-27; macOS + Windows only in
  v1, no Linux). Design: `docs/superpowers/specs/2026-10-27-desktop-host-iplug2-design.md`. Runs the SAME
  engine on a PC's audio device, spawns `nexus-bridge` and serves the SPA. **Since story 7-11 (2026-12-03) the
  window IS the web app** (iPlug2 `UI WEBVIEW`: WKWebView / WebView2; the IGraphics launcher, tray icon and native
  password sheet are gone). Spec: `docs/superpowers/specs/2026-12-01-desktop-single-window-webview-design.md`.
  The SPA talks to the window through `desktop/src/HostBridgeProtocol.h` (v1) ↔ `webapp/frontend/src/lib/desktopHost.ts`
  (audio device, network, quit confirmation); those settings show only in the app's own window (Settings › Audio,
  Access, Display › Window, About). Closing the window QUITS, after a confirmation. macOS dev builds are signed by
  CMake with the keychain's "Apple Development" certificate, so the system-audio permission survives rebuilds; the
  capture is closed when that permission is not granted. Windows: WebView2 runtime checked at launch, Evergreen
  bootstrapper in the Inno installer. iPlug2 vendored as a git submodule (`desktop/iplug2`, upstream `d54f690`,
  retouches 0007-0009 applied at configure time from `desktop/patches/iplug2/` — never commit inside `iplug2/`):
  `git submodule update --init desktop/iplug2 && cmake -S desktop -B desktop/build -G Ninja
  -DCMAKE_BUILD_TYPE=Release -DIPLUG_DEPLOY_PLUGINS=OFF && cmake --build desktop/build && ctest
  --test-dir desktop/build`. It compiles the engine from the same non-Bela source set as the host tests
  (header-only `InputCore.h` + the freeverb/sampletower TUs, **excluding** `render.cpp` and `tests/`);
  `desktop/src/EngineHost.cpp` is the only desktop TU that includes the engine (Windows: its NOGDI/NOMINMAX). Both hosts (Bela `render.cpp` + desktop) drive the engine through the ONE seam
  `native-preamp/host/AudioCallbackContract.h` (`nxhost::processEngineBlock`) — `render.cpp` stays the
  only `<Bela.h>` file. OpenPreamp opens its OWN RtAudio stream (iPlug2's APP host is switched off by
  patch 0007). See `desktop/README.md`. **CI green on both OSes since 2026-10-28**: `desktop-windows.yml`
  runs on pushes to `master` touching `desktop/`, `webapp/`, `native-preamp/`, on PRs, or by manual dispatch
  (`gh workflow run desktop-windows.yml --ref <branch>`) (MSVC, Inno `setup.exe`);
  `desktop-macos.yml` only on `v*` tags or manual dispatch (signed + notarized `.pkg`, macOS runners cost
  10×). Windows rules learnt there: engine header BEFORE `RtAudio.h` in any TU that has both (NOGDI), the
  iPlug2 patches are `-text` (CRLF), cargo needs the MSVC linker named explicitly under `bash`. Offers 44.1/48 kHz only (96 kHz deferred). ASIO on Windows only
  with `-DOPENPREAMP_ASIO=ON`, once Steinberg countersigns (D8).
- Always `export MSYS_NO_PATHCONV=1` before scp/ssh commands on Windows.
- Kill the engine before redeploy: `ssh root@bela.local '~/nexus-utils/stop-native.sh'` (never
  `pkill -x native-preamp` — EVL renames the thread; see `nexus-utils/README.md`).
- Internal bridge/engine param ids are lowercase (`gain`, `wet`, `room_size`). Param values on the
  wire stay **normalized 0..1** (not in engine scale) — the sushi_rpc-compat convention the bridge
  and webapp still follow. Conversion to engine units lives in `native-preamp/Params.h`.

## Device ops

- **Engine capture and injection, through /dev/shm, for soaks and listening without cables** (render.cpp only,
  off unless requested, a non-RT thread polls a request file every 200 ms): `echo 20 > /dev/shm/engine-capture-request`
  records the master out to `/dev/shm/engine-capture-<t>.wav` (`AudioCapture.h`); `echo "/dev/shm/x.wav 15 0" >
  /dev/shm/engine-inject-request` loops a mono float32 WAV into inputs A-D (mask 1=A 2=B 4=C 8=D, gain dB), `echo off`
  stops (`AudioInject.h`). Send the request BEFORE a soak window, not during it (an ssh launches a process).
  **Copying a capture off the device disturbs the engine**: `scp` of two 5 MB WAVs from /dev/shm = 34 underruns in 1.7 s
  (2026-12-09, injection already off; the captures themselves were clean). Fetch captures after a measurement, never during.
- `nexus-utils/` holds the Bela operational scripts (mirrored to `~/nexus-utils/` on the device):
  start/stop the native engine & bridge, daemon, `status.sh`, `bench-native.sh`, `provision-bela.sh`,
  `bela-rt-tuning.sh`. See `nexus-utils/README.md`.
- **RT is live**: kernel boots `isolcpus=1-3 irqaffinity=0 nohz_full=1-3 rcu_nocbs=1-3`; the native
  engine runs **44.1 kHz / `-p16` (0.33 ms) / 0 underruns**, bridge pinned to core 0, Bela audio thread
  on an isolated core. **The engine runs in Bela's high-performance mode, set IN the engine** (2026-12-07,
  `Bela_userSettings()` in `render.cpp`, Bela's weak hook: every way of launching it gets it, no flag needed): on EVL, Bela does not take
  the PRU interrupt, it POLLS (`BELA_USE_POLL`, `core/PRU.cpp` `PRU::loop`) every period/4 = 90.7 us at `-p16`, so a
  ready block could wait up to 90 us before `render()`, and the engine's real worst-case budget was ~210 us, not 363.
  The flag polls every period/16 (22.7 us) on the dedicated audio core (core 3): worst gap between two `render()`
  calls 450 -> 386 us; all features on with signal injected (gates A-D + reverb LFO + larsen C/D, worst block ~230 us),
  7-13 underruns per 10 min -> 0. `latmus` on the cores: EVL wakeup worst 12.5 us idle, 15 us engine running, so the
  scheduler was never the cause. The stats line logs `winRenderUs` (whole `render()`) and `winGapUs` (worst interval
  between two calls); an `UNDERRUN` line logs both for its block and the previous one. The launch scripts also pass
  `--high-performance-mode` (redundant, harmless). **`~/openpreamp-utils/` is generated from `nexus-utils/`** by the tree
  (renamed `start-native` -> `start-engine`, `bench-native` -> `bench-engine`, `start-bridge-native` -> `start-bridge`) and
  shipped by the `deploy` phase since 2026-12-09 (previous set kept as `~/openpreamp-utils.pre-<stamp>`). Edit them in
  `nexus-utils/`, never on the device. Note: the bridge reads `NATIVE_CTRL_ADDR`, not `ENGINE_CTRL_ADDR`.
  Engine logs to tmpfs (`/dev/shm/native-preamp.log`) — never log RT processes to
  the SD.
- Cross-builds (the Rust bridge) run on the VPS (`ubuntu@<your-build-host>`, rust:1 container), logs in
  `~/nexus-builds/` there.
- **RAM is borderline** on the 442 MB device (the native engine is far leaner than the old sushi path,
  which ran ~280 MB RSS). Keep the Bela IDE daemon (node, ~73 MB) stopped in prod
  (`nexus-utils/stop-daemon.sh`); **`bela_daemon.service` is `systemctl disable`d** (it resurrected at
  every boot) — re-enable only when using the Bela IDE.
- **SD-card logging — scoped rule (revised 2026-07-20, Leo).** The original blanket ban came from a
  sushi-era incident: logging to `/tmp` (SD) at `warning` caused a self-sustaining underrun loop —
  each underrun → transport warning → ~1/s SD flush → memory-bus stall → more underruns (diagnosed
  2026-06-13). Two separable ingredients, and only one of them left with sushi:
  - **Gone:** the feedback loop (the write was triggered *by* the failure) and sushi's verbose
    transport logging.
  - **Still true:** on this SoC an SD write stalls the memory bus and can perturb an RT thread on a
    0.33 ms budget. That is hardware, not sushi.

  So the rule is now scoped rather than absolute:
  - **The engine NEVER logs to SD, in any environment** — `/dev/shm/native-preamp.log`, always.
    Not for safety alone: dev is where soaks are measured, and an engine perturbed by its own
    logging invalidates its own numbers (underruns must already be attributed by timestamp, never
    by counter delta — see the soak notes).
  - **Ancillary, non-RT, low-rate observability MAY write to SD on a dev box.** Separate process,
    off the isolated cores, periodic not event-driven, ~1 write/min. `nexus-utils/health-logger.sh`
    is the reference case: evidence has to outlive a hang, and tmpfs does not.
  - **The appliance keeps the strict rule.** Piece 1/2 of the shippable-appliance effort has a
    read-only root and a writable `/data`; persistent logs belong in `/data/nexus/logs`, and nothing
    RT-adjacent writes to the card.

### BigKnob dub filter (control addressing)

- **`bigknob`** is the input punch filter, implemented natively (`native-preamp/dsp/BigKnobDsp.hpp`),
  params under the `BIGKNOB_*` ids in `native-preamp/Params.h`.
- **Vintage-tubby redesign**: `Reso Mode` selects the FILTER MODE (0 = Vintage HP+step, 1 = Combo
  LP◄►HP); the single `Frequency` knob (0..1) feeds either the Vintage steps or the Combo sweep.
  `Mode` and `Free/Step` are **deprecated — accepted but ignored** (kept so the ParamId enum and the
  bridge mirror keep their ordinals). Live knobs: `Frequency`, `Resonance`, `Reso Mode`, `Color`,
  `Out Gain` (−12..+12 dB, 0.5 = 0 dB).
- **Punch All is an engine OVERRIDE, not a macro** (`PUNCH_ALL`, appended, bridge `bigknob` 'Punch All',
  2026-11-30, Leo): while on, every input's dry (send slot 5) level is moved onto the punch bus (slot 8) in the
  send-gain smoother, whatever its own punch switch says; off, each input is back on its own switch. It never writes
  the per-input sends (the web app greys them out instead). `native_punch_all_test` is the proof.
- **The per-input punch switches write 0 dB as norm 1.0** (the engine send law, `send_gain::normToLin`). They wrote
  120/144 (the old sushi law) until 2026-11-30, which is -10 dB here: punching dropped the input 10 dB and
  un-punching left its dry at -10 dB.
- **`fx_bigknob` (FX-master filter) was removed 2026-06** — FX returns now sum unfiltered. The
  `FX_BIGKNOB_*` ids (incl. `FX_BIGKNOB_BYPASS`) are reserved/ignored, kept only to avoid renumbering
  the enum. Do not wire new UI to them.

### Siren (`third_party/dubplex-siren-core`)

- **The siren DSP is the public submodule `third_party/dubplex-siren-core`** (2026-11-04, replaces
  `native-preamp/dsp/SirenEngine.hpp`): the circuit solved at every sample, shared with Dubplex Audio
  Siren-1. Only its engine is used, not its echo, spring or limiter. Fix it in that repo, never here.
- **It sits OUTSIDE `native-preamp/`, on purpose**: the Bela Makefile globs `*.cpp`, and the core's
  `examples/render.cpp` + `test/*.cpp` would collide. `InputCore.h` includes it by relative path, so
  no `-I` changes anywhere, and the device needs `/root/Bela/projects/third_party/dubplex-siren-core/`
  next to the project (the rebrand pipeline ships `dsp/` + the licences). It needs **C++17**
  (`std::clamp`) where the device defaults to C++14.
- **Controls**: `Tone` (4 positions), `Mode`, `Speed`, `Volume` (linear pot position, 0 is a true zero;
  sends are post-volume), `Tone Button`, `Siren Button`, `Trigger`, `Hold`. `SIREN_CHARGE`, `_DISCHARGE`,
  `_AMOUNT`, `_DRIVE`, `_OVERSAMPLE`, `_MODEL`, `_COLL_TAU`, `_FALL_TAU` are **deprecated: accepted,
  ignored, ordinals kept**. Do not wire UI to them.
- **The shipping siren is version G** (2026-11-12, A/B-listened and approved by Leo: "l'ecoute est tres bonne"):
  version E plus a table exp, Newton's start clamped to the junctions' conduction range (`SIREN_PREDICT_CLAMP`), the
  Tone diode's tangent reused up to 0.1 V, and a long LFO step at rest. **Long soak, 2 h 20, full engine, `-p16`, control
  surface online:** 0 siren underrun and 0 engine underrun in every window; core 2 load whistle 71 %, whistle then
  `Mode` 3 74 % (20 min each, twice), `Mode` 4 `Tone` 3 OFF 67 %, `Mode` 3 `Tone` 4 `Speed` 3 62 %; SoC 60-64 degC, cores 2
  and 3 at 1.4 GHz throughout (no throttling, measured on the bench, NOT in a closed enclosure). Audio core worst
  window ~203 us of 363. Measured and rejected (no gain or audible cost): front dating, anticipation factor, step
  regrowth, SPICE pnjlim, 2nd-order predictor, one division in `solve4` (dug the `Mode` 4 `Tone` 1 rise), relaxed
  tolerances, multithreading (the solver is a sequential chain; only the LFO could move, ~7 %, at the cost of a block
  of coupling delay). The free core 1 is kept for future features.
- **Isolated engine underruns (dt 145-255 us, so not compute) all coincide within 2 s with a process launch on the
  device** (the soak scripts' `python3 setp.py`, ssh logins), ~28 in 60 ms at one launch. A plain ssh login during a
  window did nothing. **Control through the bridge is clean** (2026-11-12): a client on the Pi speaking gRPC-web like
  the webapp (one persistent HTTP connection, no process launched on the Bela), 15 min, 6205 `SetParameterValue`
  (siren `Volume` at 30 msg/s with the siren whistling, then a `Tone`/`Mode`/`Speed` change every 5 s): **0 underrun,
  `winMaxUs` <= 197 us, 0 siren underrun**. The culprit is ssh-side activity on the device, and it scales with volume:
  `ssh ... 'grep -a underrunCount /dev/shm/audio-engine.log'` streaming the whole 4.4 MB log to the Pi caused **129
  underruns in 1 s, `maxUs` 481 us**, while sessions running several full `grep`s of the same log piped to `tail`
  (a few lines back) caused none. **Never stream the engine log off the device during a run: read its end only
  (`tail -c 4096 ... | grep`).** To check: the webapp's own SD paths (page load, preset save/load, sample upload).
- **On the A53 the siren fits, on its own core** (version E, 2026-11-05, mean per 16 frames, alone on core 2): worst
  285 us (whistle `Mode` 4 `Tone` 4) for a 363 us budget, scan of 73 power-on settings, worst power-on delay 5.2 ms
  against 7.25 ms of ring margin. It cannot share the audio core (p99 above budget before the dedicated core).
- **On the Bela it renders on its own core, built with `ENGINE_SIREN_OFFCORE`** (`native-preamp/siren/`, 2026-11-05):
  a static ring (384 frames kept ahead, 8.7 ms of latency on the siren only), controls in one 64-bit atomic, a SCHED_FIFO thread on
  core 2 (`ENGINE_SIREN_CPU`). Desktop and host tests keep rendering inline. `SirenWorkerImpl.inl` is deliberately not a
  `.cpp`: the pipeline compiles it with g++ into a `.S`, which the Bela Makefile assembles, because this solver is
  slower under clang. `FINAL sirenUnderruns` counts the siren falling behind. The CI cross-build still renders inline under clang.
  **Soak of version E, 2026-11-05, full engine, `-p16`, bridge up, without the control surface:** 0 siren underrun and 0
  engine underrun in every steady-state window, and 0 siren underrun over 18 cold power-ons (the 6 costliest settings, 3
  each). Core 2 load: whistle 84 %, whistle then `Mode` 3 89 %, `Mode` 4 `Tone` 3 76 %, `Mode` 3 `Tone` 4 `Speed` 3 69 %,
  `Mode` 2 41 %, `Mode` 1 35 %. 11 isolated engine underruns outside those windows (dt 156-214 us, so not our compute),
  9 of them while the soak script launched one Python process per command: NOT attributed. To check in prod: a control
  change through the bridge, with no process launched. `sirenUnderruns` starts at 256: the warmup blocks read an empty
  ring, harmless. Version E sits 3-14 cents and 0.12 dB from the VST; Leo heard a slight extra harmonic in `Mode` 3
  `Tone` 4 OFF (2 dB more noise between partials, from x2 combined with `SIREN_MODE3_STEP_MAX`). x4 removes it at about
  the same cost in `Mode` 3/4 (Pi, A53 not measured), but Leo heard no difference and kept x2 (2026-11-10).
- **Every solver setting in `siren/SirenConfig.h` was A/B-listened by Leo (2026-11-05), and the reference is the
  Siren-1 VST at x4 (same core).** The core's defaults stay the VST's: the macros only change this
  engine. Do not tighten `SIREN_TIME_SHARE` or switch on `adaptiveBudget` as a "protection": at `-p16` a clipped
  budget freezes the astable, the pitch goes wrong and the block costs MORE (A76, `Tone` 4 / `Mode` 4 / `Speed` OFF:
  607 us clipped, 146 us unclipped).
- **The fast exp only pays with g++**: on the A53 it is slower under clang, the device's compiler (whistle 485
  against 448 us). Under `-ffast-math` any code change moves rounding, so "bit-identical" is only provable with
  `-O2 -ffp-contract=off`. The discharge stays fully solved: the solver only stops 22 s after power-off (`test_sleep`).

### Larsen (acoustic-feedback) killer on inputs C/D

- **Behind a FEATURE FLAG, off by default** (Leo, 2026-12-07, because it notches held musical notes): the engine
  ignores `LARSEN_*_ENABLED` unless built with `-DENGINE_LARSEN=1` (`InputCore.h`, so no preset can switch it on), and
  the SPA hides the "Feedback killer" tab unless built with `VITE_FEATURE_LARSEN=1`. Bridge, ParamIds and meter slots
  are untouched. To turn it back on, set both.
- **`nx::LarsenKiller` (`native-preamp/dsp/LarsenKiller.hpp`) sits POST-STRIP on the mono mic
  channels C and D**, one instance per channel (each mic has its own room modes — they are not
  summed). It is **OFF by default** on both channels: a feature, not a protection, so out of the box
  the engine behaves exactly as before. With the enable off `process()` is not called at all, so the
  path is bit-exact and costs nothing.
- **It runs BEFORE anything story 2.3's talkover adds, and that order is fixed — do not reorder it.**
  The chain is `strip → larsen → [talkover detector] → ducking gain → meter publish → send fan-out`.
  A building howl must never reach the talkover detector, or the system would duck the music in
  obedience to the feedback. (Placement also means one treatment protects the bus *and* both FX
  sends, and that the killer sees the post-fader level, which is the actual loop gain.)
- **Resolves PRD OQ#2 with a HYBRID** (story 2.2, 2026-07-22, FR-16): a 24-band quarter-octave
  filter-bank detector (150 Hz–8072 Hz, **one fast ~10 ms envelope per band**, run at **block rate**,
  and **scalar — the bank is NOT SIMD-vectorised**, whatever older docs claimed) drives
  narrow parametric notches, with the exact frequency **measured** between the two stages by
  interpolated zero crossings — not inferred from which band flagged. A candidate arms only when
  **emergence + frequency stability + persistence** all hold. Measured suppression at 500 ms:
  14.60 dB @ 150 Hz, 16.99 @ 1 kHz, 17.73 @ 3 kHz, 17.97 @ 7 kHz, against a 12 dB floor; out-of-band
  program down at most 0.05 dB; notches land within 0.11–0.51 Hz. Onset → −12 dB at 1 kHz: 282 ms.
  `tools/regression/native_larsen_killer_test.cpp` is the proof.
- **A chord is rejected by TWO independent guards, not one — and emergence is not the one that does
  it.** Measured: five simultaneous spread tones reach **10.33 dB** of emergence, *above* the 8 dB
  aggressive threshold, so the emergence test alone would let a chord through. The
  **frequency-stability gate** is what actually blocks it. Do not "simplify" the detector down to
  emergence on the assumption that it carries the negative cases — it does not. (The design spec
  originally credited emergence alone; corrected by measurement.)
- **7 ParamIds**, appended at the end of the enum, frozen by AD-4: `LARSEN_C_ENABLED`,
  `LARSEN_D_ENABLED` (per channel), plus **shared** tuning `LARSEN_SENSITIVITY` (one control moving
  the emergence threshold and the confirmation window together — they trade the same thing),
  `LARSEN_MAX_DEPTH_DB`, `LARSEN_NOTCH_Q`, `LARSEN_AUTO_RELEASE` (default **off**), and
  `LARSEN_CLEAR`. `LARSEN_CLEAR` is a **rising-edge-latched, write-only momentary trigger — a preset
  format MUST NOT persist it** (a preset storing 1.0 would wipe the notch pool on every recall).
  There is **no per-notch veto** and the notch display is **read-only**, by decision: a veto has to
  blacklist the frequency *and* mask the analysis band, which blinds ~±12 % per veto. Do not add one.
- **A notch does not release when the feedback stops, and that is correct.** Once the notch works the
  emergence disappears *because it was just suppressed*; releasing on "no more emergence" gives a
  guaranteed oscillation (notch → quiet → release → howl → notch). Auto-release exists but is off by
  default.
- **The notch path's RT cost is MEASURED** (2026-12-07, signal injected with `AudioInject.h`, notches really armed):
  10 min `-p16`, killer C+D alone on vs off: 0 / 0 underrun, worst block 222 vs 193 us (+29 us). The first soak
  (2026-07, no signal, bank only): 917 000 blocks, 0 underrun, maxUs 295. `maxUs` is a startup transient: never
  compare it across restarts, use `winMaxUs` within one run.
- ⚠️ **It notches sustained musical tones.** The injected test loop got -18 dB notches on a steady 300 Hz note
  (held 3 s, near -50 dBFS) and -10 dB on a decaying 148 Hz pluck, as well as the 1 kHz howl. A pure stable tone
  is indistinguishable from feedback by design, but a held synth/organ note may get notched, and with auto-release
  off the notch stays until `LARSEN_CLEAR`. To listen on a real source before tuning anything.
- ⚠️ **The growth accelerator described in the design spec is NOT implemented.** The shipped detector
  is emergence + stability + persistence only — the conservative subset. It never confirms *faster*
  than the spec specifies and the timing budget does not depend on it. Read the spec's accelerator
  section as design intent, not as code. Implementing it means **re-adding a slow (~200 ms) follower
  per band**: the bank shipped with one and it was ticked every block and read by nothing, so it was
  removed 2026-07-23. Re-adding it means re-running the AD-19 soak — the always-on bank is the
  dominant cost.
- **Disabling a channel does NOT clear its notch pool.** The `larsenCOn_`/`larsenDOn_` short-circuit
  in `InputCore.h` skips `process()` outright, so the pool freezes rather than resets: re-enabling
  re-applies the old notches instantly at full depth, while the display showed nothing throughout.
  Accepted, not a bug — clearing on disable would surprise an operator toggling the enable to A/B.
  `LARSEN_CLEAR` is the explicit way to empty the pool.
- Design: `docs/superpowers/specs/2026-07-22-larsen-feedback-killer-design.md`.

### Input noise gates A–D (story 2.4, FR-33)

- **`nx::NoiseGate` (`native-preamp/dsp/NoiseGate.hpp`), one per input, BEFORE the strip** (2026-11-30, Leo): it
  reads the raw input, so its threshold does not follow the gain/fader. On C/D the chain is
  `gate → strip → larsen → [talkover detector]`: the fixed larsen/talkover order is untouched. A/B are stereo-linked.
- **OFF by default; off = not called, the strip reads the input buffer itself: bit-exact** (`native_noise_gate_test`
  checks it after an enable/tune/disable round trip). Re-enabling starts the gate OPEN, it closes through its release.
- **24 ParamIds `GATE_<A..D>_{ENABLED, THRESHOLD, RANGE, ATTACK, HOLD, RELEASE}`**, appended (AD-4): threshold
  −80..0 dB, range 0..80 dB, attack log 0.1..50 ms, hold 0..500 ms, release log 5..2000 ms; defaults off, −50 dB,
  80 dB, 1 ms, 50 ms, 150 ms. Bridge processors `noise_gate_a..d`, first on each input track.
- **Anti-chatter = a fixed 4 dB hysteresis + the hold, and the hold counts CONTINUOUS time under the close level.**
  Counting it cumulatively (the first version) let the dips of a low note add up and close the gate on a sustained
  signal; `gate_does_not_chatter_at_the_threshold` is the proof. Detector: peak, 20 ms fall.
- **Soaked on the A53 with the gate switching** (2026-12-07, `-p16`, 10 min, signal injected into A-D with
  `AudioInject.h`, gates opening/closing all along): 0 underrun, worst block 203 us of 363 (+8 us on the same signal
  gates off). Measured on the captured master out: holds 50 ms, then releases -57 -> -89 dB; a note hovering at
  -50 +/- 3 dB keeps it open (hysteresis), no chatter. Listened OK by Leo (2026-12-09, engine captures OFF/ON).
  Cost is a few flops per sample per enabled input.
- **Web UI: no gate LED of its own** (Leo, 2026-11-30): the input's level LED (`GainLevelLed`, `gate` prop) turns
  violet `#a146ff` while its gate is closed. The on/off button lives only in the Main Module settings, "Noise gate" tab
  (Leo, 2026-12-03: no GATE pill under the strips). The faceplate does not show the
  gate yet (it would need a palette colour + a protocol bump).

### Reverb LFO filter (2026-11-30)

- **`nx::LfoBell` (`native-preamp/dsp/LfoBell.hpp`), a bell on the reverb return right after Freeverb, its centre
  swept by a sine LFO in OCTAVES** (`verbInStrip → predelay → revmodel → verbLfo_ → verbOutStrip`). It brings back
  the sushi-era `reverb_autofilter` (a JUCE plug-in then), rewritten, not ported.
- **6 ParamIds `VERB_LFO_{ENABLED, FREQ, RES, GAIN, DEPTH, RATE}`**, appended (AD-4): centre log 50..8000 Hz, Q log
  0.5..10, gain -15..+15 dB, depth 0..4 oct, rate log 0.05..20 Hz; defaults off, 1 kHz, 2, +9 dB, 1 oct, 0.5 Hz.
  Bridge processor `reverb_lfo` on the reverb track, between `reverb_processor` and `verb_out_strip`.
- **OFF = not called, bit-exact.** On/off and the gain knob glide over 20 ms (no click); it leaves the path once
  glided back to 0 dB and forgets its state. Coefficients are recomputed every 16 samples, not per sample.
- **Soaked on the A53** (2026-12-06, `-p16`, 10 min, on with the four gates): 0 underrun, worst block 197 us of 363.
  Listened OK by Leo (2026-12-09, reverb-return captures OFF/ON). Cost: one sin/cos/pow per 16 samples + one stereo biquad.
- **The reverb's High Cut used to do nothing** (`VERB_OUT_LP_ON` defaulted off, nothing turned it on). Since
  2026-11-30 the LP defaults ON at 20 kHz (`VERB_OUT_LP_FREQ` = 1.0, engine and bridge): near-transparent at rest,
  and the knob works.

### Meters (shm pipeline)

- **Data path**: the engine writes per-block into POSIX shm `/dev/shm/nexus-meters`
  (header magic 'NXMT' v1, 32 slots × {frame_counter, flags, float values[8]}) with relaxed
  atomic stores — no locks/syscalls/alloc, RT-safe. Readers poll decoupled. The bridge exposes
  `GET /ws/meters` (binary frames). **gRPC is control-only — never used for metering** (rate-limited,
  per-update alloc, gRPC bursts have OOM-killed the engine). Contract header:
  `native-preamp/dsp/MeterShm.hpp` (canonical); the Rust mirror is `webapp/backend/src/meters.rs`.
  Slots are mapped lazily and claimed from the audio thread — degrades to a no-op if the shm is
  unavailable.
- **Slot map** — `InputCore` owns the writers: **0 = Moses** (values[0..3] = 4-band peak, measured
  post-compression — what actually leaves each band (the per-band bells left Moses on 2026-11-30 for
  the master-bus Parametric EQ, `MASTER_PEQ_*`, `dsp/ParametricEq.h`); values[4..7] = per-band
  gain reduction dB, measured in the gain computer),
  **1-4 = input strips A–D**, **5 = fxA strip**, **6 = fxB strip** (peak L/R, via
  `meterWriterStrip_[0..5]` claiming slots 1–6), **7 = master limiter**
  (values[0] = GR dB, [1] = peak L, [2] = peak R, [3] = clip bite 0..1),
  **8 = siren LED** (values[0] = `siren_.ledLevel()` 0..1, follows the switched rail: lit while the
  siren is powered). Ballistics computed reader-side. Reader-side slot constants live in
  `webapp/frontend/src/lib/meters.ts` (`METER_SLOT_MOSES`/`_MASTER`/`_SIREN`, plus
  `_INPUT_A..D`/`_FXA`/`_FXB`).
- **Slots 3/4 (inputs C/D) read post-Larsen** (story 2.2, 2026-07-22): the Larsen killer sits
  between the strip and the meter tap on channels C and D, so when `LARSEN_C_ENABLED` /
  `LARSEN_D_ENABLED` is on for that channel, slot 3 / slot 4 shows the signal **after** any
  notching, not the strip's raw output. A deliberate amendment to the slot map above — documented
  rather than silent — because it is what actually leaves the strip, the same standard slots 9/10
  are held to. Off, the tap is bit-exact unchanged (the killer is not called at all).
- **Slots 9/10 = the OUTPUT STAGE** (story 1.4): **9 = master out**, **10 = booth out**,
  `values[0] = peak L, [1] = peak R, [2] = gain reduction dB` (same meaning as slot 7's
  `values[0]`), measured **post-gain, post-limiter/clip** — i.e. what actually leaves the box.
  **Slot 7 is the BUS** (pre-gain), so a level LED fed from slot 7 does NOT follow the output
  faders; use 9/10 for output metering and 7 for the bus stage.
  Reader-side: `METER_SLOT_MASTER_OUT` / `METER_SLOT_BOOTH_OUT`.
- **The clip stage is a DETAIL-PRESERVING clipper** (story 2.1, 2026-07-20; resolves PRD OQ#3).
  `nx::MasterLimiter::softClip()` is no longer a tanh: it is identity up to the knee, then a hard-knee
  corner with slope law `1 - t^5` (`W = (6/5)(ceiling - knee)`), applied **sample-wise and stateless**.
  Detail-preserving means a *harder* curve, not a softer one. Transparency below the knee is keyed off
  `min(knee, ceiling)`, not `knee` alone — the ceiling is independently settable and can sit *below*
  the knee. The result is clamped to the ceiling because the curve reaches it *exactly* and float
  rounding can land an ulp over. Measured: **+11.58 dB** less onset shape error than tanh at +1.2 dBFS
  drive, and **69.7 % cheaper** — 77.96 → 23.62 ns/sample/channel on the A53, i.e. −8.70 µs per
  16-frame block across the five instances (measured 2026-07-22 on the shipped stateless curve;
  tanh is an expensive libm call, and the removed ADAA wrapper added an antiderivative plus a
  division per sample on top). Contract: no new ParamId, no preset migration —
  AD-4 freezes param *laws*, and the shape between knee and ceiling was never one. **All five instances
  share the one shaper** — there is no per-instance curve selector, by decision.
  `tools/regression/native_detail_clipper_test.cpp` is the proof.
- **The clip stage has NO anti-aliasing, deliberately — do not "fix" this** (corrected 2026-07-21).
  It originally shipped wrapped in **ADAA-1** gated to the shaped region. That was measured and
  **removed**: ADAA-1 outputs at a half-sample group delay, the gated linear path does not, so every
  knee crossing stepped between delayed and undelayed output — two discontinuities per cycle. Measured
  at four fundamentals (`tools/audition/alias_probe.cpp`, same curve, ADAA on vs off, +4 dB drive): the
  gated ADAA carried **+12 to +16 dB MORE alias energy** than the plain curve. It was worse than no
  anti-aliasing at all. Ungating it does suppress aliasing (−7 to −11 dB) but the ADAA quotient over
  the linear region is `(x[n]+x[n-1])/2`, a lowpass on *everything* (−0.31 dB @ 6 kHz, −0.88 dB @
  9.5 kHz even when nothing clips) — that trades away the stage's transparency. Real anti-aliasing here
  needs oversampling, which the `-p16` budget cannot afford. **If anyone re-adds ADAA it is only correct
  with a matched delay on the linear region, and it must be MEASURED with `alias_probe`, not reasoned
  about** — this exact mistake shipped once, defended by a confident comment.
- **Every output has its own limiter + clip stage.** `MASTER_OUT_*` / `BOOTH_OUT_*` (downstream of
  each output gain) and `FXA_SEND_*` / `FXB_SEND_*` (on the send buses) — all four are the same
  `nx::MasterLimiter` with the same control set and the same defaults as the bus stage. Rationale:
  the bus limiter is *upstream* of a +12 dB output gain, so boost defeats it; and the FX sends
  bypass the bus stage entirely. The duplication is deliberate — do not "simplify" it away.
- **`FX_SEND_SAT_ON` is DEPRECATED** (2026-07-20) — accepted on the wire, **ignored** by the engine,
  kept only so the ParamId ordinal does not shift (it shipped, AD-4 freezes the name). Same status
  as BigKnob's `Mode` / `Free/Step` and the `FX_BIGKNOB_*` ids. Do not wire new UI to it. It armed
  `param_conv::fxSendSat`, a **thresholdless** shaper that coloured at every level (−0.97 dB at 0.5,
  −2.58 dB at 0.9) to buy a ceiling only needed near full scale. `param_conv::fxSendSat` itself is
  now unused by the audio path — do not reach for it as "protection": the knee-gated clip stage is
  bit-transparent below the knee, which `fxSendSat` never was.
- **Slots 5/6 meter the RETURN, not the send** (since story 1.2): `pre` taps the external hardware
  return inputs (IN 6/7, 8/9), `post` taps the per-channel return-strip outputs. An **unpatched FX
  loop therefore reads 0** — correct, not a broken meter.
- **Slots 11/12 = the FX SENDS** (2026-07-20): **11 = fxA send**, **12 = fxB send**, same layout as
  9/10 (`values[0] = peak L, [1] = peak R, [2] = gain reduction dB`), measured **post-limiter** — what
  actually leaves on OUT 6-9. Reader-side: `METER_SLOT_FXA_SEND` / `METER_SLOT_FXB_SEND`.
  **Channel numbering:** every channel number in this file and in `Config.h` is a 0-based ENGINE
  index. The webapp labels the same jacks 1-based (operator convention: OUT 1/2, 3/4, 7/8, 9/10).
  Jack N = engine index N-1 — deliberate, documented in the `Config.h` header. Don't reconcile them.
  Do not confuse them with 5/6, which meter the RETURN. (There used to be no send meter at all, on
  the rationale that the sends were guarded by an always-on saturator rather than by the operator;
  that rationale died with the saturator.)
- **Slots 13/14 = the LARSEN KILLER** (story 2.2, 2026-07-22): **13 = larsen C**, **14 = larsen D**,
  using the **4+4 layout slot 0 (Moses) already uses**, NOT the 3-value layout of slots 9–12:
  `values[0..3]` = the four notch frequencies in Hz (**`0` = a free slot**), `values[4..7]` = the
  matching depth in dB (always ≤ 0). Four notches per channel — that is exactly what one slot holds,
  and coalescing (a new candidate falling inside an active notch's bandwidth deepens that notch
  instead of allocating a second) is what makes four enough. No `flags` use and **no `MeterShm`
  contract change** — two purely additive slots. Reader-side: `METER_SLOT_LARSEN_C` /
  `METER_SLOT_LARSEN_D`.
- **Slots 15/16 = LARSEN A/B**, same layout as 13/14 (added 2026-07-24). **Slots 17-25 = raw pot positions** (2026-11-05,
  written by `SurfaceLink`, not the audio thread): 65 values in pot index order, 8 per slot, 0..1 after invert, `-1` =
  unknown or no pot. Cleared when `SurfaceLink` starts (even disabled): the segment outlives the engine. Published on change
  only, so read them with `isSlotPublished`, NOT `isSlotFresh`. They drive the ghost needle (`lib/ghostPots.ts`, whose
  table `tools/regression/check_ghost_pots.py` checks against `SurfaceMap.h`).
- **Slot 26 = the INPUT NOISE GATES** (story 2.4, 2026-11-30): `values[0..3]` = gate gain A..D (0..1, 1 = open),
  `values[4..7]` = 1 if that gate is enabled. Reader-side: `METER_SLOT_GATES` (turns the input level LEDs violet).
- **The web meters wear the faceplate palette** (2026-11-30): `lib/meterPalette.ts` reads `LED Color *` on the
  `surface` processor and uses the Pico's zones (of 18 segments: 13 green, 3 amber, 2 red). Band meters, input LEDs,
  the navbar limiter and the Master/Booth VUs (continuous bars in the Moses meters' style
  over 48 dB, not LED segments, Leo 2026-12-03; under the Moses bands: bar · Master pot · bar · D37 · Booth pot,
  see "Output VU mode" below) all follow it.
- **Bridge knobs**: `NEXUS_METERS_WS=off` disables the endpoint (404); `NEXUS_METERS_HZ_MAX`
  (default 30) caps server rate; client picks rate via `/ws/meters?hz=N`. Webapp settings menu:
  meters on/off + stream rate (30/15/5) + display rate (60/30/10), persisted.

### Control surface (Pico ↔ Bela over I2C, Epic 4)

- ⚠️ **Written and host-tested 2026-11-05, NOT yet run on hardware**: no real Pico, no device build, **no `-p16` soak
  with I2C traffic**. Do not claim RT safety before that soak.
- **Firmware**: `firmware/control_surface/` (C, pico-sdk, `tools/setup_toolchain.sh` installs it all in user space,
  `tests/run.sh` runs on the host and checks the code against `hardware/`). Dumb on purpose: filtered positions, LEDs,
  4.5 A limiter, 5 V sequence, I2C slave. With no Bela, LEVEL bars mirror their own pot: that is the faceplate test.
  A 58 KB UF2 has no USB console (TinyUSB submodule missing, and the SDK does not fail the build): throw it away.
- **Contract**: `native-preamp/surface/SurfaceProtocol.h`, one header compiled by both sides, address `0x42`,
  fixed-length frames. Bump `NXS_PROTO_VERSION` on any layout change. Stable pots MUST repeat the exact same value.
- **Engine**: `native-preamp/SurfaceLink.h` (non-RT thread, included by `render.cpp` ONLY, so the desktop never sees
  it), bus from `NEXUS_SURFACE_I2C` (`off` disables; the default `/dev/i2c-1` is UNVERIFIED), **its own SPSC queue**
  (`pushParamSurface`: never add a producer to `pushParam`). `surface/SurfaceMap.h` is the fixed pot → `ParamId` table.
- **Takeover runs in the ENGINE** (`surface/SurfaceIngest.h`, Leo 2026-11-05, amends AD-11), policy from
  `docs/superpowers/specs/2026-06-11-pot-takeover-design.md`. **Faceplate seen within 30 s of engine start = applied**
  (Leo, 2026-11-19, amends the spec): that first connection writes every pot's position and every kill lever's state,
  once per engine run. Any later (re)connection writes nothing, toggles then jump on an edge only. A send-target change
  within 15 s of that apply (the bridge restoring its setting) is applied too, later ones re-baseline without a jump.
  Its own in-flight write must never read as a foreign one.
- **Send-pot targets** (2026-11-19): device settings `SURFACE_SEND_A_SLOT` / `_B_SLOT` (appended, never in a preset,
  persisted by the bridge in `device-settings.json` as `send_a_slot` / `send_b_slot`, 1..8, must differ) re-point the
  Send A / Send B pots of all four inputs at another send slot (`resolveTargets()` in `SurfaceMap.h`; `kPots` keeps
  the printed 6/7). SPA: "Send A/B pots drive" in the gear menu; the ghost needle follows (`stores/sendTargetsStore.ts`).
  Same for the **Booth pot** (pot 64): `SURFACE_BOOTH_INPUT` (0 = BOOTH_GAIN as printed, 1..4 = input A..D) and
  `SURFACE_BOOTH_SLOT` (1..8, default 3 roar), bridge `booth_input` / `booth_slot`; a slot already owned by the send
  pots is refused by the bridge and falls back to BOOTH_GAIN in the engine. Slot 5 is the input's DRY path to Moses,
  not an effect (labelled "Dry → Moses").
- **Bridge**: re-dumps the engine at 10 Hz and broadcasts the diff (the SPA and captures would miss pots otherwise),
  never writing back to the engine.
- **Faceplate LEDs (protocol v2, 2026-11-14)**: `LED_BRIGHTNESS` (global, MeterFrame `[3]`, law
  `param_conv::ledBrightnessByte` = `1 + round(254 n^2)`, default 0.70711 = byte 128, floor 1 so never dark) and
  `LED_RAINBOW` (flags `[22]` bit 0; the Pico renders the standby hue wheel `anim_standby`, since 2026-11-16; `SurfaceLink` clears it at the first pot or
  KILL that differs from the previous frame, the first frame after (re)connection being the reference). Web UI:
  slider in the gear menu ("Faceplate"), rainbow button in the navbar, bridge processor `surface`.
  **The bridge persists the brightness in `surface.json`** (next to `midi-map.json`, user writes only — gRPC and
  MIDI, never engine re-dumps — one atomic write 2 s after the last move) and replays it at every engine
  (re)connection; the rainbow is never persisted. **A preset format MUST store neither.** Engine and UF2 ship
  together (any two protocol versions reject each other's frames; current is v5).
- **Output VU mode (protocol v5, 2026-12-01, Leo)**: `LED_VU_MODE` (appended, `surface` processor 'LED VU Mode', persisted
  in `surface.json` as `vu_mode`, **never in a preset**), set in Main Module settings › Meters; the web UI AND the Pico
  follow it. 0 = master stereo (the faceplate as built: L on the Master board, R on the Booth board, master GR under both,
  booth level on D37); 1 = master | booth, each with its own GR, D37 dark. On the wire: MeterFrame flags bit 1
  (`NXS_METER_FLAG_VU_BOOTH`); with it set, [12] = master max L/R, [14] = booth, [15] = booth GR. Same 41 bytes, so a
  v4/v5 pair shows the red mismatch pulse. ⚠️ Host-tested only, not run on a Pico. The web row keeps the faceplate's mm
  proportions (`OutputControls.tsx`), no cards.
- **Known limits**: an unplugged ribbon's pot floats and DOES write real parameters, the filter cannot tell (partial
  assembly: `NEXUS_SURFACE_I2C=off`). Full scan is ~50 Hz, up to 20 ms per pot (computed), so story 4.2's old 1 kHz and
  NFR7's 2-3 ms are not met. Pot direction in `SurfaceMap.h` is inferred from schematics, to check on the faceplate.
- **Faceplate animations + protocol v2** (2026-11-15, design `docs/superpowers/specs/2026-11-15-faceplate-boot-standby-animations-design.md`):
  ⚠️ **written and host-tested, NOT run on hardware** (real colour/brightness, the 1 ms/frame budget on the Pico and a real
  Bela boot → exit are unmeasured). The Pico runs a face state machine **boot (violet `#A146FF`) → exit → VU → standby**, plus
  **mismatch** (protocol version differs: pots ignored, MeterFrames still written); console `t` = test mode. Boot/standby/mismatch
  are dim (`FACE_BRIGHT_ANIM` 32/255, provisional), VU unchanged. Sound = level byte > 72 (−60 dBFS) on Master or Booth out.
- **Protocol v4 (2026-11-15, merge of the two v2 branches) = v3 + MeterFrame byte [39] carries the standby setting**
  (`0` unknown → 30 s default, `255` off, `1..254` x 10 s), CRC moved to [40], **41 bytes**. The animations branch first put the
  standby in byte [3] as its own "v2"; that collided with the brightness byte of the LED branch's v2/v3, never shipped, and was
  moved. ParamIds: `SURFACE_IDLE_*` come AFTER `LED_CLIP_MODE`. The Pico scales its dim animations with the web UI brightness
  (`FACE_BRIGHT_ANIM` at the default byte 128), the exit animation uses the palette, rainbow wins over the VU in VU mode.
  **Engine and Pico must be deployed together**. The engine detects another version on the StatusFrame (same length in every
  version) and enters mismatch. The Pico only detects it on a MeterFrame of the SAME length, so a v3 engine (40 bytes) facing a
  v4 Pico leaves the Pico on the BOOT animation, no red pulse; only future same-length transitions
  show the red pulse. The setting is the engine params `SURFACE_IDLE_ENABLED` / `SURFACE_IDLE_DELAY` (**never in a preset**), filled by
  `SurfaceLinkCore`; it is persisted by the **bridge** in `device-settings.json` (`NEXUS_CONFIG_DIR`, default `/data/nexus/config`),
  exposed on `GET/POST /api/device/settings`, and re-pushed to the engine on every reconnect. SPA: "Faceplate" section in Settings.

## Licensing (decided 2026-10-25, Leo)

- **PolyForm Shield 1.0.0 + CLA, project-wide including `hardware/`. NOT AGPL, NOT "open source".**
  **Landed 2026-10-29**: `LICENSE` (official text + `Required Notice:` / `Licensor Line of Business:`
  preamble), `NOTICE`, `CLA.md`, `CONTRIBUTING.md`, `hardware/LICENSE`, SPDX headers on first-party
  sources (`SPDX-License-Identifier: PolyForm-Shield-1.0.0`; third-party files keep their own header
  and are listed in `NOTICE`), the web UI too. Say **"source-available"** in anything
  public. Shield allows any
  use, personal or commercial forks included, except competing with Leo; the CLA (licence grant, via
  CLA assistant) is what lets contributed code also ship in the proprietary **Dubplex Audio Siren-1**
  VST, which shares the siren circuit model with the engine. **The desktop host moves from JUCE to
  iPlug2 (zlib licence) — decided 2026-10-27, story 7-10, no Linux in v1** — because JUCE's AGPL mode would
  force AGPL on everything compiled into the desktop app (the whole engine) and its commercial EULA is a
  third-party dependency with a revenue threshold. Execution checklist + rejected options:
  `docs/superpowers/specs/2026-10-25-licensing-shield-cla-decision.md`; host design:
  `docs/superpowers/specs/2026-10-27-desktop-host-iplug2-design.md`.

## TODOs

- [ ] **Release v1 — what remains**: ASIO on Windows once Steinberg countersigns.

- [ ] **Pot takeover (façade physique)**: machine à états écrite dans le moteur (2026-11-05), à valider sur la façade.
  Aiguille fantôme écrite (2026-11-05), jamais vue avec un vrai Pico. Reste : boot sur le dernier preset (Epic 3).
  Spec : `docs/superpowers/specs/2026-06-11-pot-takeover-design.md`.

- [x] **Roar Reverb crossfade** — DONE: routing moved inside the engine as `SUBROAR_MIX` (equal-power
  dry → master ◄► wet → common reverb), exposed by the bridge as `Dry/Wet` on the `Valve` processor
  (`webapp/backend/src/graph_model.rs`). The old `roar_verb_send` is vestigial and internal.
- [ ] **Nexus USB installer**: a script that finds the Bela over USB (gadget network), then deploys + installs the whole stack — engine, bridge (`/opt/nexus/bridge`) + SPA, and `nexus-utils/` scripts — onto a fresh device in one shot. (`nexus-utils/provision-bela.sh` covers the RT/multicore part of this.) Largely superseded by the "Shippable appliance" effort below.
- [x] **Core isolation + RT multicore** — DONE 2026-06-10: -p 32 (0.73 ms) clean with backend on. See `docs/superpowers/specs/2026-06-10-core-isolation-rt-multicore-design.md`.

- [ ] **Shippable appliance (3-piece effort)**: turn the dev prototype into a robust, updatable,
  source-available appliance (final stack is native-preamp + bridge + SPA + nexus-utils, **no sushi**).
  Decomposed into three specs, coupled by the partition decision:
  - [ ] *Piece 1 — resilient foundation*: SPEC DONE (`docs/superpowers/specs/2026-06-19-resilient-appliance-foundation-design.md`).
    Read-only root via overlay-tmpfs + writable `/data` (`/data/samples` + `/data/nexus`), systemd
    autostart (`nexus-engine`/`nexus-bridge`, health-gated restart, bridge stays up if engine dies),
    service minimization (bluetooth disable-not-mask, re-enableable), `/data/.rw-root` maintenance
    flag, non-destructive `/data` partition. Subsumes boot autostart (there is no separate
    `nexus-preamp.service` item any more) + part of the "Nexus USB installer" item above.
  - [ ] *Piece 2 — update mechanism*: SPEC DONE (`docs/superpowers/specs/2026-06-20-update-mechanism-design.md`).
    SWUpdate local mode, **offline USB-C** signed `.swu`, app-payload single-copy on
    `/data/nexus/app/<v>/` with atomic `current`/`previous` symlink swap, maintainer-signed +
    maker-overridable key, health gate + auto/manual rollback, bridge update endpoints + webapp page.
  - [ ] **Piece 3 — reproducible flashable image + CI release (SPEC TODO — brainstorm next)**: the
    artifact other makers flash to bootstrap their build. Build a small, reproducible SD image (minimal
    fixed layout, `/data` **grows on first boot** — do NOT require a large card; target 8 GB rec /
    4 GB min), bake pieces 1 & 2 into it, and wire the CI release pipeline that **cross-builds
    native-preamp** (currently on-device `make` — hard dependency for `.swu`), packs + signs the
    `.swu` (`make-swu.sh`), and publishes the image + `.swu` (e.g. GitHub Releases). Optional, deferred:
    full **A/B-root via SWUpdate + U-Boot env** for OS-level OTA (device facts recorded in the piece-2
    spec: U-Boot present `tiboot3/tispl/u-boot.img`, MBR 4-primary, `fw_*env`/`fw_env.config` absent).
