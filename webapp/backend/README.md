# nexus-bridge (`webapp/backend/`)

A tiny Rust server that **implements the `sushi_rpc` gRPC-Web API** + serves the SPA + exposes the
sampler REST API and the meter stream. It is the only thing the webapp talks to.

```
browser (React, gRPC-Web)  ──HTTP/1.1──▶  nexus-bridge  ──6-byte TCP frames──▶  native engine (:51099)
                                          └ also serves the SPA (static files) + /api/samples/* + /ws/meters
```

- **Not a proxy anymore.** The bridge no longer forwards to Sushi; it *is* the gRPC server. The
  `sushi_rpc` services (Parameter / AudioGraph incl. `GetFullState` / Notification stream / Transport
  / System) are backed by a static `GraphModel` (frozen graph) + a `(proc,param)→ParamId` table.
  Parameter writes are forwarded to the native engine as **6-byte little-endian frames**
  `{u16 id, f32 value}` over TCP `127.0.0.1:51099`. On (re)connect the bridge hydrates from the
  engine's full-state snapshot (control request `id=0xFFFF`) — single source of truth, no drift.
  Client code is generated from `webapp/frontend/proto/sushi_rpc.proto` (`npm run proto:gen`);
  the bridge's own Rust stubs come from `build.rs` + `tonic-build`.
- **Sampler REST API** under `$SAMPLETOWER_DIR` (default `$HOME/SampleTower`; point it at
  `/data/samples` on the appliance):
  - `GET  /api/samples/library` — the library (`library_index.json`, bare names)
  - `GET  /api/samples/loaded_samples` — the 11 slots (`samples_config.json`)
  - `POST /api/samples/load?filename=&slot=` — load a library sample into slot 0..10
    (backs up the config first; writes an **absolute** path so the engine can open it)
  - `POST /api/samples/upload` — multipart `files`, audio-only, ≤200 MB, indexed
  - `GET  /api/samples/file?...` — cacheable audio for in-browser preview
- **Health**: `GET /api/health` — engine up/down + running app version (drives the webapp status chip).
- **Meter stream**: `GET /ws/meters[?hz=N]` — WebSocket pushing one binary frame per tick
  (default ~30 Hz), read from the `/dev/shm/nexus-meters` shm segment (created by whoever boots
  first, bridge or the native engine). Slow clients skip frames (never queued). Knobs (for weak
  phones on congested venue wifi):
  - `NEXUS_METERS_WS` — kill-switch, default enabled; `0`/`off`/`false` → `/ws/meters` answers **404**.
  - `NEXUS_METERS_HZ_MAX` — server-wide rate cap, default `30`, clamped `1..=60`.
  - `?hz=N` — per-client rate; effective = `min(requested, cap)`.
  - Segment name override: `NEXUS_METERS_NAME`. Contract: `native-preamp/dsp/MeterShm.hpp` +
    the 2026-06-13 meter-shm spec. **gRPC is control-only — never used for metering.**
- **Scope**: gRPC-Web = unary + **server-streaming** (covers the control API + notification streams).

## Build & run (dev, on a host with Rust)

```bash
cd webapp/backend
cargo run --release
# env:
#   BRIDGE_LISTEN=0.0.0.0:8080          bind address
#   NATIVE_CTRL_ADDR=127.0.0.1:51099    native engine control TCP
#   STATIC_DIR=./frontend               built React app
#   SAMPLETOWER_DIR=$HOME/SampleTower   sample library + uploads
#   NEXUS_METERS_{NAME,WS,HZ_MAX}       meter stream knobs
#   NEXUS_CONFIG_DIR=/data/nexus/config auth.json + midi-map.json (absolutised at startup)
#   NEXUS_PLATFORM=bela|desktop         host role (unset = the appliance)
#   NEXUS_PAIRING_CIDRS=<cidr,…>|none   subnets whose LOCAL address counts as "plugged in over USB"
#                                       for the password endpoints (story 7.5); default = the Bela's
#                                       gadget subnets on the appliance, NONE on any other platform
```

Frontend side: the webapp uses `@connectrpc/connect-web`'s `createGrpcWebTransport` pointed at this
bridge's origin — same origin as the SPA in production, `VITE_BRIDGE_URL` (e.g.
`http://bela.local:8080`) in `vite dev`.

## Cross-compile for the Bela (aarch64)

**Use `./build-bridge-aarch64.sh`** (Docker, rust:1 on the VPS — see the `vps-bridge-binary-in-volume`
memory). It mounts the repo root (so `build.rs` can read `native-preamp/Params.h` for the engine-id
codegen) and — crucially — **copies the artifact out of the `bridge-build-cache` volume onto the host
`target/` dir**. The volume is mounted over `target/` for incremental caching, so the fresh binary
lives *inside the volume*; `scp`-ing straight from the host `target/` path ships a STALE binary (cost
hours on 2026-06-17).

Deploy + verify (a stale binary shows raw `formattedValue` instead of formatted units):

```bash
scp target/aarch64-unknown-linux-gnu/release/nexus-bridge root@<bela>:/opt/nexus/bridge   # or deploy-webapp.sh
grpcurl -plaintext -import-path ../frontend/proto -proto sushi_rpc.proto -d '{}' \
  <bela>:8080 sushi_rpc.AudioGraphController/GetFullState   # a strip Gain should format as dB, Crossover A as "250 Hz"
```
