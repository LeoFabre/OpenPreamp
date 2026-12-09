# Nexus Preamp - Full Stack on Bela

Date: 2026-06-07

## Goal

Deploy the complete Nexus Preamp stack on the Bela (PocketBeagle2): Sushi audio engine with all VST3 plugins, Python backend for gRPC bridge + WebSocket server, and React SPA for browser-based parameter control from any device on the LAN.

## Architecture

```
Any device on LAN (phone/PC/tablet)
  browser → http://bela.local:8081  (React SPA served by Python HTTP)
         ↕ WebSocket (port 8082)
Python Backend (on Bela, or dev PC for debugging)
         ↕ gRPC (port 51051)
Sushi (REACTIVE mode, embedded in Bela binary)
         ↕ Audio RT (Bela audio thread)
VST3 Plugins (cross-compiled aarch64)
```

### Key design decisions

- **gRPC enabled in Sushi reactive mode**: `options.use_grpc = true` in render.cpp. The gRPC server runs on a non-RT thread, same as standalone Sushi.
- **Backend address is configurable via env var**: `SUSHI_ADDR` defaults to `localhost:51051` (prod on Bela), overridable to `bela.local:51051` for dev from PC.
- **SPA WebSocket URL is dynamic**: resolves from `window.location.hostname` so it works from any device accessing the Bela on LAN, without hardcoding a hostname.
- **Embedded HTTP server removed from render.cpp**: the Python backend takes over all HTTP/WS duties.
- **TroublemakerSmoothGain replaced by `sushi.testing.gain`**: internal Sushi plugin, no cross-compilation needed.
- **StrangeReturns replaced by Dubplex Dubwize Echo**: already cross-compiled and deployed.
- **MVerb VST2 replaced by MVerb2020 VST3**: same algorithm, built with JUCE CMake.
- **Sample rate**: 44100 Hz to match Bela native rate (48 kHz to be tested later).

## Components

### 1. render.cpp changes

- Set `options.use_grpc = true`
- Remove the embedded HTTP server (lines 28-331: HTTP thread, HTML page, url_decode, build_params_json, send_response, handle_request, discover_parameters, http_server_thread, ParamMapping, g_params, g_params_mutex)
- Remove `#include <sys/socket.h>`, `<netinet/in.h>`, `<unistd.h>`, `<thread>`, `<mutex>`, `<sstream>`, `<vector>` (keep `<atomic>`, `<string>`, `<cstdlib>`, `<cstdio>`)
- Keep cleanup() joining any gRPC threads Sushi may spawn internally

### 2. Sushi config (nexus-preamp.json)

Adapted from troublemaker.json with these changes:

| Track | Plugins | Changes from troublemaker.json |
|-------|---------|-------------------------------|
| input_a | `sushi.testing.gain` (input_a_gain) + eq3band + 4 sends + Moses | TroublemakerSmoothGain -> sushi.testing.gain |
| sampler | SampleTower + `sushi.testing.gain` (sampler_gain) + 3 sends | idem |
| echo | echo_return + DubwizeEcho + echo_highpass_filter + `sushi.testing.gain` (echo_gain) | StrangeReturns -> DubwizeEcho (uid: "Dubplex Dubwize Echo", path: "Dubplex Dubwize Echo.vst3") |
| grain | grain_return + Graindr + `sushi.testing.gain` (grain_gain) | idem |
| subroar | roar_return + roar_lowpass_filter + Hamburger + MVerb2020 (roar_verb) + roar_highpass_filter + `sushi.testing.gain` (roar_out_gain) | MVerb-vst.so VST2 -> MVerb2020.vst3 VST3 |
| reverb | verb_return + reverb_highpass_filter + reverb_lowpass_filter + MVerb2020 (reverb_processor) + JuceAutoFilter + `sushi.testing.gain` (verb_gain) | idem |
| master (post_track) | 13x sushi.brickworks.multi_filter (EQ bands) | unchanged |

The `sushi.testing.gain` plugin UID is `"sushi.testing.gain"`, type `"internal"`. It exposes a `gain` parameter (normalized 0-1).

Sample rate: 44100 Hz.
Send/return routing, MIDI mappings, and initial_state preserved from troublemaker.json with name updates for replaced plugins.

### 3. Plugins to cross-compile

5 plugins using the existing `cross-build-plugin.sh`:

| Plugin | Source path | Notes |
|--------|------------|-------|
| SampleTower | `%USERPROFILE%\Documents\GitHub\SampleTower` | Synth (MIDI input) |
| Graindr | `%USERPROFILE%\Documents\GitHub\Graindr` | Effect, grain processor |
| Hamburger | `%USERPROFILE%\Documents\GitHub\Hamburger` | Effect, distortion. Pass `-DFETCHCONTENT_FULLY_DISCONNECTED=ON` to skip clap-juce-extensions |
| MVerb2020 | `%USERPROFILE%\Documents\GitHub\mverb` | Effect, reverb |
| JuceAutoFilter | `%USERPROFILE%\Documents\GitHub\juce-simple-lfo-filter` | Effect, LFO filter |

Already compiled and on Bela: Dubplex Dubwize Echo, Moses.

### 4. Python backend adaptations

Source: `%USERPROFILE%\PycharmProjects\NexusPreampBackend`

Changes to SharedState.py:
```python
import os
SUSHI_ADDR = os.environ.get("SUSHI_ADDR", "localhost:51051")
# Dev from PC: SUSHI_ADDR=bela.local:51051 python main.py
# Prod on Bela: just run python main.py (defaults to localhost)
```

Dependencies to install on Bela:
```bash
pip3 install elkpy websockets grpcio protobuf
```

Files to deploy:
- All .py files (main.py, SharedState.py, WebSockets.py, Cache.py, SushiNotifications.py, Keepalive.py, HttpServer.py, command_handlers/*, models/*, sampler_management/*)
- sushi_rpc.proto
- The built React SPA dist/

### 5. React SPA adaptations

Source: `%USERPROFILE%\WebstormProjects\nexus-web-ui`

Change in `src/lib/ws.ts`:
```typescript
const proto = window.location.protocol === "https:" ? "wss" : "ws";
const DEFAULT_WS = `${proto}://${window.location.hostname}:8082`;
```

This makes the WS URL dynamic based on the page's hostname (bela.local, IP, etc.), so any device on the LAN can connect.

Build: `npm run build` -> deploy `dist/` to Bela.

### 6. Deployment layout on Bela

```
/root/Bela/projects/sushi/sushi           # Bela binary (render.cpp + sushi)
/root/sushi-config.json                    # nexus-preamp.json
/usr/lib/vst3/                             # All .vst3 bundles
  Dubplex Dubwize Echo.vst3/
  Moses.vst3/
  SampleTower.vst3/
  Graindr.vst3/
  Hamburger.vst3/
  MVerb2020.vst3/
  JuceAutoFilter.vst3/
/opt/nexus/backend/                        # Python backend
  main.py
  SharedState.py
  WebSockets.py
  Cache.py
  ...
  sushi_rpc.proto
/opt/nexus/dist/                           # React SPA build
  index.html
  assets/
```

### 7. Startup sequence

1. Bela starts the sushi binary (render.cpp) -> Sushi initializes, loads plugins, starts gRPC server on :51051
2. Python backend starts: `cd /opt/nexus/backend && python3 main.py`
   - Connects to Sushi via gRPC
   - Subscribes to notifications (param updates, transport, etc.)
   - Caches full graph state
   - Starts HTTP server on :8081 (serves SPA)
   - Starts WebSocket server on :8082
3. User opens `http://bela.local:8081` on any device -> SPA loads -> WS connects -> receives state:init -> UI renders all parameters

## Error handling

- If gRPC connection fails (Sushi not started yet), `elkpy.SushiController` will raise. The existing `Keepalive.py` handles reconnection.
- If a plugin fails to load, Sushi logs it but continues. The track will be silent for that plugin slot.
- WS disconnects are handled by the SPA's auto-reconnect (1.5s backoff in ws.ts).

## Testing plan

1. Cross-compile all 5 plugins, deploy to Bela
2. Rebuild render.cpp with gRPC enabled, deploy
3. Create nexus-preamp.json, deploy
4. Start Bela binary, verify gRPC port 51051 is listening
5. Deploy Python backend, install deps, start it
6. Build SPA, deploy dist/
7. Open http://bela.local:8081 from a phone/PC
8. Verify: all parameters visible, knob changes propagate to Sushi, audio passes through

## TODO (future work)

- [ ] Use git submodules in nexus-preamp repo for: nexus-web-ui, NexusPreampBackend, and each plugin repo (SampleTower, Graindr, Hamburger, mverb, juce-simple-lfo-filter)
- [ ] Test at 48 kHz sample rate
- [ ] Automate full deploy script (build all plugins + backend + SPA + sushi binary, scp everything)
- [ ] Systemd service for Python backend auto-start on Bela boot
- [ ] Investigate if TroublemakerSmoothGain gain curve fix is needed with `sushi.testing.gain`
- [ ] Extract Docker cross-build tooling (Bela + JUCE + Sushi) into a standalone repo to help other devs run Sushi/JUCE plugins on Bela
