# OpenPreamp — desktop host (iPlug2)

A standalone macOS / Windows application that runs the **same** `native-preamp` engine as the Bela
appliance on a PC's audio device, spawns the `nexus-bridge` and serves the web UI, so a builder can
hear the preamp before deciding whether to buy the hardware. Built on [iPlug2](https://github.com/iPlug2/iPlug2)
(zlib licence) since story 7-10 (2026-10-27); the previous JUCE host is in git history before that.

**Linux is not built in v1**: iPlug2's standalone target has no Linux implementation. The engine,
bridge and web UI are platform-free; a Linux host is a future story.

## What it is (and is not)

- **Is:** the engine at its boot defaults, on the audio device you pick; the bridge child
  (`nexus-bridge`) serving the web app on `127.0.0.1:8088` (or the next free port); **one window that
  shows the web app itself** (iPlug2's WebView: WKWebView on macOS, WebView2 on Windows), the same
  page a browser gets; system-audio capture (play the computer's audio through the preamp); optional
  network exposure with a password (story 7.5), so a phone or another computer can open it too.
- **Is not:** a control surface of its own. Every control is the web app's. What only the desktop has
  lives in the web app's Settings and appears only inside this window (story 7-11,
  `src/HostBridgeProtocol.h`): **Audio** (device, sample rate, buffer size, status, plus the routing
  between your device's channels and the engine's ports, "Inputs & Outputs", saved on this machine),
  **Access** (network exposure, password), **Display › Window** ("Ask before quitting"), **About** (the
  desktop-vs-appliance caveat, story 7.1 AC9). If audio is not running, a banner under the navbar says
  so and points to Settings › Audio.
- **Closing the window quits** the app, the engine and the bridge, after a confirmation ("Don't ask
  again" is saved as `confirmQuit` in `settings.json`, and Display › Window turns it back on).
  Minimise to keep it running in the background. A logout / shutdown quits without asking. Launching
  the app again, or clicking its Dock icon, brings the window back.
- While the audio device or the bridge is starting (the first launch on macOS waits for the
  system-audio permission prompt), the window shows a local start page, then the web app.

## Building

iPlug2 is vendored as a git submodule (`desktop/iplug2`, pinned to upstream `d54f690`); the
retouches it needs are applied at configure time from `desktop/patches/iplug2/` (never commit inside
`iplug2/`). Requirements: CMake ≥ 3.22, Ninja; **full Xcode** on macOS (the main-menu `.xib` needs
`ibtool`, and without the nib the app starts with no window — configure fails loudly instead);
**MSVC** on Windows (iPlug2 has no MinGW support).

```sh
git submodule update --init desktop/iplug2
cmake -S desktop -B desktop/build -G Ninja -DCMAKE_BUILD_TYPE=Release -DIPLUG_DEPLOY_PLUGINS=OFF
cmake --build desktop/build
ctest --test-dir desktop/build --output-on-failure
```

On macOS, `desktop/scripts/build-app` does all of it in one go (prerequisite check, submodules,
host-arch bridge, SPA, then the app with both staged into `Contents/Resources`, so the `.app` is
self-contained); `desktop/scripts/run-app` launches it (`--restart`, `--open-ui`, `--log`,
`--foreground`, `--stop`, `--debug`). `--help` on either lists the options. The CMake build signs the
bundle with the first "Apple Development" certificate in the keychain (or `-DOPENPREAMP_SIGN_IDENTITY=`):
with the linker's ad-hoc signature macOS sees every build as a new app and asks for the system-audio
and microphone permissions again. Without a certificate it says so and leaves the ad-hoc signature.

The app is `desktop/build/out/OpenPreamp.app` (macOS) or `desktop/build/out/OpenPreamp.exe`
(Windows). Without a bundled bridge it looks for a dev build at `webapp/backend/target/release/`
up to eight parents above the executable, and for the SPA at `webapp/frontend/dist`.

The build is entirely separate from the Bela on-device `make` and the aarch64 cross-build. It
compiles the engine from the **same** non-Bela source set the host tests use — header-only
`InputCore.h` plus `dsp/freeverb/{revmodel,comb,allpass}.cpp` and `dsp/sampletower/AudioFile.cpp` —
and `src/EngineHost.cpp` replaces `render.cpp` as the host. Both hosts drive the engine through the
one shared seam, `native-preamp/host/AudioCallbackContract.h`.

### How it is put together

| Part | File | Role |
|---|---|---|
| Window | `src/OpenPreampApp.{h,cpp}` | the iPlug2 "plug-in": owns everything below, shows the web app in a WebView, answers its host messages |
| Engine side | `src/EngineHost.{h,cpp}` | `InputCore` + `ControlServer` (:51099) + patchbay/routing declaration + capture; the only desktop TU that includes the engine |
| Audio device | `src/AudioEngineHost.{h,cpp}` | RtAudio 6 stream owned by OpenPreamp (Core Audio / WASAPI / DirectSound / Windows MME / ASIO when enabled), all device channels, 44.1 / 48 kHz |
| Bridge child | `src/BridgeSupervisor.{h,cpp}` | spawn, health poll, respawn, orphan cleanup (job object / process group / pidfile) |
| Capture | `src/SystemAudioCapture_{mac.mm,win.cpp}` | Core Audio process tap (14.2+) / WASAPI process loopback |
| Web app ↔ host | `src/HostBridgeProtocol.h` | the messages the web app and the window exchange (audio device, network, settings, quit); the SPA side is `webapp/frontend/src/lib/desktopHost.ts` |
| Start page | `src/WebPages.h`, `src/DubplexFont.h` | the page shown while the audio device or the bridge is starting; Univox Dubplex (CC0) for its wordmark |
| Close / quit hooks | `src/AppHooks.{h,cpp}` | patch 0008's hooks: what closing, quitting and a Windows logoff do |
| Log | `src/Log.{h,cpp}` | rotating file log that also captures the process's and the bridge child's stdout/stderr |

iPlug2's own standalone audio host is switched off (`SetNoIO`, patch 0007): its channel count is
tied to the plug-in's channel config and it has no WASAPI, so OpenPreamp opens its own stream.
Patch 0008 lets the plug-in decide what closing and quitting do (`OpenPreamp_On*` hooks, defined in
`src/AppHooks.cpp`): the close button, File › Quit (Windows) and Cmd+Q (macOS) ask the plug-in
first, a Windows logoff stops the engine and the bridge, and a second launch on Windows restores the
first instance's window. The window uses it to quit after a confirmation (“Don't ask again” is saved as
`confirmQuit` in `settings.json`), without asking when macOS logs out or shuts down.

### Where things live on disk

One root per OS, created by the app on first launch:

| | macOS | Windows |
|---|---|---|
| root | `~/Library/Application Support/OpenPreamp/` | `%LOCALAPPDATA%\OpenPreamp\` |
| `settings.json` | device choice (driver, input, output, rate, buffer) + the network switch | same |
| `patchbay.json` | the routing applied from the web app | same |
| `config/` | `auth.json`, `midi-map.json` — written by the bridge (`NEXUS_CONFIG_DIR`) | same |
| `logs/openpreamp.log` | the host log (2 MB × 3) | same |
| `bridge.pid` | the running bridge child; removed on a clean quit | same |

Earlier builds of the desktop host (before the 2026-10 rewrite) kept their files under `NexusPreamp/`,
`NexusPreampDesktop.settings` and `nexus-preamp/config`; nothing is migrated from there. The app runs as
a single instance per user: a second launch brings the first window forward and exits.

### Tests and the host diagnostic

`ctest` runs `bridge_supervisor_test`: the story 7.4/7.5 lifecycle regressions ported 1:1 (port
pick, URL filter, no reuse of a foreign bridge, orphan cleanup, meters surviving a bridge death) plus
the stale-pidfile scenario; and `host_bridge_test`, the web app ↔ window message contract (story 7-11). On Windows, `tools/regression/win-tests` additionally
runs `native_control_server_test` against the real Winsock path.

`nexus-desktop-audio-probe` (`tests/DesktopAudioProbe.cpp`) is **a report, not a gate**: it lists
the compiled audio APIs, every device with its channel counts and rates, and the capture backend's
view. What it prints depends on the machine's sound cards.

Worth knowing on Windows: RtAudio exposes no channel names (the routing page shows `Input N` /
`Output N`), WASAPI shared mode splits a multichannel interface into separate stereo endpoints, and
ASIO is compiled in only with `-DOPENPREAMP_ASIO=ON` — which waits for Steinberg's countersigned
licence agreement (story 7-10 D8). Until then a 14-channel interface is addressable 2 to 4 channels
at a time on Windows.

## Packaging and distribution

The shipped artifact is **one self-contained installer per OS**: the app, a host-platform
`nexus-bridge`, and the built SPA. The app finds the other two by a layout contract
(`OpenPreampApp::bundledResourceDir()`): **beside the executable** on Windows, inside the `.app` at
`Contents/Resources` on macOS. Nothing is read from `PATH`.

- **macOS** — `desktop/scripts/macos-pkg`: universal (arm64 + x86_64, macOS 11+) `.app` with the
  bridge checked universal too, Developer ID-signed with the hardened runtime and the
  `audio-input` entitlement (`resources/OpenPreamp.entitlements`), notarized, stapled, delivered as
  a `.pkg` into `/Applications`. Gatekeeper then opens it on a double-click with no warning; the
  system-audio capture prompts once for permission (TCC).
- **Windows** — `resources/installer/OpenPreamp.iss` (Inno Setup 6): `OpenPreamp-<version>-setup.exe`,
  per-user or per-machine. **Unsigned** (no Authenticode certificate): SmartScreen shows "Windows
  protected your PC" at first launch — click **More info → Run anyway**. The window needs the
  Microsoft Edge **WebView2 Runtime** (part of Windows 11 and up-to-date Windows 10): the installer
  carries Microsoft's Evergreen bootstrapper and runs it only when the runtime is missing (it downloads
  the runtime, so it needs the network); if the runtime is still missing at launch the app says so,
  offers Microsoft's download page and quits. Its NOTICE.txt appends the WebView2 SDK's and WIL's
  licence texts (built by CI from `build/_deps`).

CI: `.github/workflows/desktop-macos.yml` (tags + manual; needs the six signing secrets
`MACOS_CERT_APP_P12`, `MACOS_CERT_INSTALLER_P12`, `MACOS_CERT_PASSWORD`, `NOTARY_KEY_P8`,
`NOTARY_KEY_ID`, `NOTARY_ISSUER_ID`) and `desktop-windows.yml` (pushes to `master` and PRs touching
the host, tags, or a manual dispatch on any branch).
The macOS one also needs the repo variable `OPENPREAMP_TEAM_ID` (your Apple Developer team ID). On a `v*` tag they
attach their installer and the debug symbols to one **draft** release, and only when the repo
variable `DESKTOP_PUBLISH_ENABLED` is `true` — the gate that keeps story 7.5's bridge-exposure
work from shipping before it is done.

**Self-update** (`src/Updater.h`: Sparkle 2 on macOS, WinSparkle on Windows, Settings › About › "Check for
updates"). Compiled in only when the repo variable `OPENPREAMP_UPDATE_PUBKEY` is set (dev builds and forks
without it get the stub). Each tag's release job signs the `.pkg` / `setup.exe` with the secret
`OPENPREAMP_UPDATE_KEY` (Ed25519, `desktop/scripts/appcast.py`) and attaches `appcast-macos.xml` /
`appcast-windows.xml`; the apps read `releases/latest/download/appcast-*.xml`, so **publishing the draft is
what ships the update**. The private key lives in the secret and in Bitwarden only: lose it and the
installed apps can never be updated again (a new key needs a manual reinstall). The first automatic check
asks the user first (both libraries' default). Windows updates rerun the installer with
`/SILENT /UPDATE=1`, which reopens the app.

To reproduce the macOS package locally (same inputs as CI):

```sh
(cd webapp/backend  && cargo build --release --target aarch64-apple-darwin && cargo build --release --target x86_64-apple-darwin)
lipo -create -output /tmp/nexus-bridge webapp/backend/target/{aarch64,x86_64}-apple-darwin/release/nexus-bridge
(cd webapp/frontend && npm ci && npm run build)
./desktop/scripts/macos-pkg --bridge /tmp/nexus-bridge --spa "$PWD/webapp/frontend/dist" --adhoc --no-notarize
```

## Sample rates: 44.1 and 48 kHz only

Settings › Audio offers **44.1 kHz and 48 kHz**. The requested rate is snapped once to the nearest of
these that the device supports; a device supporting neither is refused with a message rather than
run unverified. **96 kHz is deferred**, on purpose: Freeverb's delay lengths are compile-time sample
counts tuned for 44.1 kHz and MonoPredelay's buffer is 500 ms at 48 kHz, and neither can be fixed
without editing DSP headers. See `_bmad-output/implementation-artifacts/deferred-work.md`.

## Performance — this is NOT the appliance

The **OpenPreamp appliance** (Bela PocketBeagle2) runs **44.1 kHz / `-p16` (0.33 ms block) / 0
underruns** on a CPU core isolated from the OS, under a tuned real-time kernel. That is a hard
real-time contract, measured and held.

This **desktop app** runs on a general-purpose OS with no such guarantee. You choose the buffer
size in Settings › Audio: a **small** buffer (64–128) gives low latency but may glitch under OS load;
a **larger** buffer (512–1024) is safer but adds latency. Glitch-free playback on the desktop is
**best-effort** and depends on your machine and buffer choice. **No desktop figure is equivalent to
the appliance's `-p16` number** — do not read one as the other.
