# Meter SHM pipeline — design (v1)

**Goal.** Live metering from RT plugins to consumers (webapp now, Teensy/I2C surface later)
with zero RT cost beyond atomic stores: plugins publish into shared memory without waiting;
readers poll at whatever rate they like. gRPC stays control-only (param notifications are
rate-limited, allocate per update, and gRPC bursts have OOM-killed sushi on this device).

**Approved direction** (author, 2026-06-13): shm + websocket pusher for the webapp first;
I2C/Teensy later on the same segment.

## SHM contract (`/dev/shm/nexus-meters`, layout v1)

One fixed-size POSIX shm file, created by whoever arrives first (plugin or bridge), 4 KiB:

```
Header  { uint32 magic = 'NXMT' (0x4E584D54); uint32 version = 1;
          uint32 nslots = 32; uint32 _pad; }
Slot[32]{ uint32 frame_counter;   // writer increments after each publish; 0 = never written
          uint32 flags;           // bit0 = claimed
          float  values[8];       // v1: [0]=peak L, [1]=peak R, [2..7] reserved (GR later)
          uint32 _pad[2]; }       // slot = 48 B, no false sharing across two slots per line
```

- **Slot assignment is config-driven, not discovered**: a DPF plugin cannot know its sushi
  processor name, so each metering plugin exposes an integer parameter `Meter Slot`
  (−1..31, default −1 = metering off). The sushi config's `initial_state` pins each
  instance to a unique slot. The webapp/bridge slot map is therefore part of the config
  contract (documented in CLAUDE.md when wired).
- **Writer protocol (RT)**: shm is mapped in `activate()` (non-RT). In `run()`:
  compute per-block stereo peak (|max|), store `values[0..1]` with relaxed atomic stores,
  then increment `frame_counter` (release). No locks, no syscalls, no allocation, ~ns.
  Stale slot detection = counter not moving.
- **Reader protocol**: mmap read-only; read `frame_counter` (acquire), read values.
  Tearing across two floats is acceptable for meters (values are independent).
- Ballistics (peak-hold, decay) are computed by consumers, never by plugins.

## v1 writer: Moses (author decision 2026-06-13 — the surface displays the 4 Moses bands)

Moses is the dry-path 4-band compressor (`MultibandCompressor`, `kNumBands = 4`,
`bandGainReductionDb(b)` available per block). One slot carries the whole picture:
`values[0..3]` = per-band post-comp peak level (max |sample| over the block across
channels), `values[4..7]` = per-band gain reduction in dB (≥ 0, 0 = none). Slot 0 is
pinned to the `moses` processor in the prod configs.

The shared contract header is `MeterShm.hpp` (header-only, duplicated per plugin like
DenormalGuard; first landed in nxstrip-dpf with a `Meter Slot` capability that stays
default-off / unpinned — NXStrip strips may claim slots later for input VU meters).

## Bridge pusher

`nexus-bridge` (Rust) gains `GET /ws/meters` (WebSocket):
- mmaps the segment read-only at startup (creates it if absent, so boot order is free);
- 30 Hz tick: snapshot all claimed slots, push one **binary** frame:
  `u32 layout_version, u32 nslots, then per slot: u32 frame_counter, 8×f32 values`
  (fixed 32-slot frame ≈ 1.2 kB @30 Hz ≈ 36 kB/s per client — trivial);
- no per-client state, drop-on-backpressure (meters are ephemeral).

## Webapp

A `useMeters()` hook owning the WS connection + reconnect; per-strip VU bar component
(peak with ~20 dB/s decay + 1 s peak-hold tick) rendered in the input/return columns,
slot indices from the config contract. Meter rendering isolated so only the bars re-render.

## Validation

- Host: NXStrip unit test writing to a temp shm path; A/B regression renders unchanged
  (metering off at slot −1 default).
- Device: deploy NXStrip + configs with slots pinned, bench 60 s, then **rfkill strict
  soak ≥1200 s** (RT path touched) before sealing; cross-builds from fresh/clean trees only.

## Out of scope (later)

I2C/qwiic pusher to the Teensy 4.1 surface (same segment, separate daemon), per-band
GR once a multiband dynamics plugin exists, host-sync/tempo meters.
