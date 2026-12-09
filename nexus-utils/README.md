# Nexus — Bela operational scripts

Practical scripts to run/stop the Nexus stack (the **native** engine + bridge) on
the Bela (PocketBeagle2). Mirror of `~/nexus-utils/` on the device; deploy with:

```bash
scp nexus-utils/*.sh root@<bela>:/root/nexus-utils/   # or: tar over ssh; chmod +x on device
```

## Scripts

| Script | What it does |
|---|---|
| `start-native.sh [-ip <addr>] [period=16]` | Start the **whole stack**: bridge + front, **then** the engine (robust stop first, logs to tmpfs). `-ip` runs it against a remote device from the workstation; `ENGINE_ONLY=1` restarts the engine only |
| `stop-native.sh` | Stop native-preamp (rename/deleted-binary-safe kill — never `pkill -x native-preamp`) |
| `start-bridge-native.sh` | Start the bridge alone in **native mode** (`STATIC_DIR=/opt/nexus/dist`, `NATIVE_CTRL_ADDR=51099`) |
| `stop-bridge.sh` | Stop the bridge |
| `start-daemon.sh` / `stop-daemon.sh` | Bela daemon (web IDE) — stop it for clean low-latency benches |
| `status.sh` | What's running (native + bridge) + top CPU + last underrun count + rt-tuning |
| `bench-native.sh [period=16] [secs=150]` | RT underrun soak of the native engine (0 = fits) |
| `provision-bela.sh root@<ip>` | Provision a fresh device: RT kernel cmdline + these scripts + rt-tuning + reboot |
| `bela-rt-tuning.sh on\|off\|status` | RT appliance tuning toggle (journald volatile, noatime/commit, sysctls, wifi power-save off, iwd quiet scans, **gadget firewall**: packets for the USB-gadget subnets that did not enter through `usb*` are dropped, because the bridge trusts "arrived on the gadget address" as physical presence for the first password-set; story 7.5 second review, 2026-10-29) |
| `e2e-auth.sh` | Story 7.5 runtime e2e of the bridge password over real HTTP, from the Mac with the Bela on USB-C + Wi-Fi. Refuses a box that already has a password, restores it to open on exit. `SPOOF=1` (sudo) also replays the routed-destination attack the firewall must drop. |
| `midi-e2e.py` | MIDI-mapping e2e from the Mac: simulates a controller on the device with `snd-virmidi` + `amidi`, drives `/ws/midi-learn`, `/api/midi/{learn,map,reload}` and the gRPC-Web params, checks the engine via the bridge's debug `send id=N v=` log. 48 checks, restarts the bridge 3× on a tmpfs config dir (the real `midi-map.json` is never touched), unloads virmidi on exit. Defaults to the OpenPreamp-branded device layout; `BRAND=nexus PKG=sushi_rpc` for the nexus layout. Refuses a password-protected box. |

> **Killing the native engine** — EVL renames its RT thread comm to `native-preamp:N`
> (truncated to 15 chars), so `pkill -x native-preamp` / `pgrep -x` / `killall` match
> NOTHING and silently leave it holding the audio device (next start fails with "Bela
> is already running"). Always go through `stop-native.sh` (kills by anchored cmdline
> + `/proc/<pid>/exe`, which is truth even after a rebuild replaced the binary). To
> redeploy the engine: `scp` the changed source, `make -C /root/Bela PROJECT=native-preamp`,
> then `start-native.sh` (it stops the old instance robustly first).

> **"The front" is not a process** — the SPA is a static bundle the bridge serves from
> `STATIC_DIR` (`/opt/nexus/dist`), so bringing up the bridge brings up the UI.
> `start-native.sh` checks `$STATIC_DIR/index.html` exists and warns (non-fatally) if it
> does not — a missing bundle 404s the UI while the control API still works. Deploy the
> bundle from the workstation with `./deploy-webapp.sh`.
> `ENGINE_ONLY=1 ./start-native.sh` restarts the engine **only**. It does *not* stop a
> bridge that is already running (deliberate — an engine restart should not drop the UI),
> and it says so when it finds one; run `stop-bridge.sh` first for a genuinely bridge-free
> bench. `bench-native.sh` / `bench-native-hot.sh` launch the engine themselves and are
> unaffected by any of this.

### Driving a device from the workstation: `-ip`

```bash
nexus-utils/start-native.sh -ip 192.168.1.26        # whole stack on that device
nexus-utils/start-native.sh -ip 192.168.1.26 32     # ... at -p32
ENGINE_ONLY=1 nexus-utils/start-native.sh -ip 192.168.1.26
```

`-ip` **pushes this copy of the script to the device and runs it there**, so you can never
launch a stale on-device version — the repo stays the source of truth for `~/nexus-utils/`.
It exists because `bela.local` does not resolve everywhere; the address may be an IP or a
hostname, `DEV_USER` (default `root`) sets the ssh user, and the final URL is printed with
the address you passed instead of the device's own `hostname`.local. `ENGINE_ONLY`,
`STATIC_DIR`, `BRIDGE_LISTEN`, `NATIVE_CTRL_ADDR` and `NEXUS_METERS_HZ_MAX` are forwarded
across the ssh hop. Measured: the ssh session that `-ip` holds open through engine start
does **not** perturb the RT thread (0 underruns / 236 000 blocks, maxUs 283).

> **⚠️ `start-native.sh` starts the BRIDGE BEFORE THE ENGINE, and that order is measured —
> do not swap it.** Launching the bridge reads a multi-MB binary off the SD card, and on
> this SoC an SD read stalls the memory bus long enough to blow the 0.33 ms RT budget.
> Measured on-device (44.1 kHz, `-p16`, 60 s quiet windows, no ssh during the run):
>
> | order | result |
> |---|---|
> | engine restarted, bridge **already up** | **0** underruns / 171 000 blocks (maxUs 289) |
> | engine started, **then** bridge | **26** underruns / 179 000 blocks (maxUs 292) |
> | bridge started, **then** engine | **0** underruns / 162 000 blocks (maxUs 283) |
>
> Row 1 is the one that isolates the cause: a bridge that is merely **running** costs
> nothing (matching the documented "0 underruns with the bridge on") — it is the **launch**
> that hurts. The 26 came in two bursts (t≈2.08 s, t≈5.19 s) with every `dt` far *below* the
> 363 µs budget — external bus stalls, not DSP cost. Bridge-first moves that SD work into a
> window where no RT thread is live. It works because the bridge does not need the engine up:
> it retries the control channel, so it comes up healthy and the engine joins it.
> Corollary: restarting the bridge alone on a live engine still costs that burst — expected,
> not a regression.

- **RT appliance tuning**: `bela-rt-tuning.sh` (deployed to `/root/nexus-utils/` and turned
  `on` by `provision-bela.sh`) silences background SD/MMC I/O — journald volatile, rootfs
  `noatime,commit=60`, housekeeping sysctls, Wi-Fi power save off; `status.sh` summarizes it
  as `rt-tuning: N/4 on`.

## Latency / period notes

The native engine runs **clean at -p 16 (0.33 ms/buffer) at 44.1 kHz, 0 underruns**
with the bridge on: kernel cmdline `isolcpus=1-3 irqaffinity=0 nohz_full=1-3 rcu_nocbs=1-3`,
the Bela audio thread on an isolated core, bridge pinned to core 0. The native engine
processes one sample through the whole chain in registers (cache-resident), which is what
lets it hold -p 16 where the old per-plugin streaming path could not go below -p 32.

## TODO

- [ ] **Shippable appliance** — turn the native stack into a robust, updatable, flashable
      image: read-only root + writable `/data`, SWUpdate offline USB-C updates, reproducible
      CI image. See the appliance specs in `docs/superpowers/specs/` (pieces 1–3) and the
      CLAUDE.md "Shippable appliance" TODO. `provision-bela.sh` covers the RT part for now.
