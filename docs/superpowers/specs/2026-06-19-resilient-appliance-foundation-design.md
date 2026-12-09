# Resilient appliance foundation — design

**Date:** 2026-06-19
**Status:** design (approved for spec)
**Scope:** piece 1 of 3 of the "shippable/robust appliance" effort.

## Context

nexus-preamp is moving from a dev prototype driven entirely over SSH (`provision-bela.sh`,
`deploy-*.sh`, manual start scripts) to a **source-available appliance**: built by the author, but
others can build their own. The target user is a *maker* — able to flash an SD and assemble
hardware, but who then wants a reliable instrument and simple updates.

The final stack **drops sushi entirely**. It is: the `native-preamp` Bela engine, `nexus-bridge`
(native mode), the SPA, `nexus-utils`, and the RT kernel cmdline + tuning. The sushi binary, JSON
configs, VST3 bundles, and Docker cross-build are legacy to be elaguer; `deploy-sushi.sh` /
`deploy-full-stack.sh` become legacy.

This effort splits into three independent specs, coupled by the partition decision:

1. **Resilient appliance foundation** (this spec) — read-only root + writable `/data` + boot
   autostart + service minimization.
2. **Update mechanism** — how a device goes vN → vN+1 without breaking boot (in-place vs A/B,
   rollback), triggered from the webapp. Depends on (1).
3. **Reproducible flashable image** — the artifact other makers flash; CI-built, documented.
   Depends on (1) and (2).

The single live-resilience failure mode driving this: **a power cut mid-write corrupting the SD**.
A read-only root makes that structurally impossible for the OS.

## Device probe (2026-06-19, mmcblk1, Bela Bookworm EVL image)

Validated on the dev device before committing to the approach:

- **Boot chain supports initramfs out of the box.** `initramfs-tools 0.142` + `update-initramfs`
  installed; initrd images present (`/boot/firmware/initrd.img`); extlinux entries carry a
  `#initrd /initrd.img` line (commented in the normal entries, *live* in "copy to eMMC"). Enabling
  the overlay = add a hook + uncomment one line. **No boot-chain surgery; supported path.**
- **overlayfs is built into the kernel** (`overlay` in `/proc/filesystems`).
- **Partition table (58.3 GB disk, only ~7.3 GB used):**
  - `mmcblk1p1` 256M FAT → `/boot/firmware`
  - `mmcblk1p2` 1G → disk **swap** (also the `resume=` device)
  - `mmcblk1p3` 6G ext4 → `/` (currently mounted **rw**: cmdline says `ro` but fstab has no `ro`,
    so systemd remounts rw)
  - `zram0` 221M → zram swap
  - **~51 GB unallocated** → `/data` can be a new `p4` in free space, **non-destructive**.

## Architecture

### Partition layout

```
p1  /boot/firmware   FAT    ro (normal)   kernel, extlinux, dtb, initrd     (exists)
p2  (1G)             —      DISABLED      ex-swap; swapoff + drop from fstab + drop resume=
p3  /                ext4   ro            OS + Nexus app (immutable)        + overlay tmpfs
p4  /data            ext4   rw            user content + device state       (new, in free space)
```

- **p3 (root)** holds all application code: the `native-preamp` Bela project, `/opt/nexus`
  (bridge binary + SPA `dist/`), `/root/nexus-utils`, `/root/Nexus`. Immutable except via piece 2.
- **p4 (/data)** is the only persistent writable surface: ext4, journaled, writes `fsync`'d.

### SD sizing — do NOT require a large card

The dev device happens to be a 64 GB card with ~51 GB free; **the product must not assume that.**
The estimated need is only a few GB (OS + app + a modest sample library). Two distinct contexts:

- **Shipped image (piece 3):** the flashed image is small — minimal fixed layout (boot + a trimmed
  root + a small `/data`, e.g. ~1 GB). On **first boot**, a one-shot service grows the last
  partition (`/data`) and its filesystem to fill whatever card the user actually has
  (`growpart` + `resize2fs`, then self-disable) — standard Raspberry-Pi-OS-style expand-on-first-
  boot. So a 4–8 GB card works, and a big card is used automatically, **without forcing any size.**
  Target: **8 GB recommended, 4 GB minimum** (to validate against the real OS+app footprint).
- **Existing dev device:** `/data` (p4) is created in the ~51 GB free space directly — no shrink,
  non-destructive. No first-boot grow needed since the partition is sized at creation.

### Read-only root via overlay-tmpfs (initramfs hook)

An initramfs hook assembles, before `pivot_root`:

```
overlay  lowerdir=<ro p3>  upperdir=<tmpfs>  workdir=<tmpfs>  →  mounted as /
```

Any write to `/` lands in the tmpfs upper and is **discarded on reboot**. The OS root is never
written, so a power cut cannot corrupt it. In steady state almost nothing writes to root (RT logs
already go to `/dev/shm`), so the tmpfs upper stays tiny — RAM cost negligible.

Implementation: an `initramfs-tools` hook + `init-bottom` (or `init-premount`) script that mounts
p3 ro, creates the tmpfs, and overlays. `fstab` root entry set to `ro`. The `initrd /initrd.img`
line is uncommented in the production boot entries. Chosen over selective tmpfs bind-mounts because
the device already supports initramfs and the full overlay gives a real safety net (absorbs *any*
stray write, not just enumerated paths).

### `/data` layout

```
/data/
  samples/        <- $SAMPLETOWER_DIR : uploaded audio, library_index.json,
                     samples_config.json, backups/   (sample-related only)
  nexus/
    presets/      reserved for save/recall of full engine state (future feature)
    config/
      network/    wifi credentials + hostname  (bind-mounted into the OS)
    logs/         bounded diagnostic capture (NOT the RT logs)
```

Split rationale (per review): everything **sample-related** under `/data/samples`; everything else
(device state, presets, network, diag) under `/data/nexus`.

| Expected location | Backed by | Mechanism |
|---|---|---|
| `$SAMPLETOWER_DIR` | `/data/samples` | env on the bridge service (no bind-mount) |
| presets / full-state (future) | `/data/nexus/presets` | env / path |
| wifi + hostname | `/data/nexus/config/network` | **bind-mount** → `/etc/NetworkManager/system-connections` (+ hostname) |
| diagnostic logs | `/data/nexus/logs` | journald **volatile** (tmpfs, RT-clean) + bounded on-failure capture written here |
| `/tmp /run /var/log /var/tmp` | RAM | tmpfs (absorbed by the overlay; RT logs already in `/dev/shm`) |

Network config persists across reboots *because* it is bind-mounted from `/data` — otherwise the
overlay would discard it.

### Boot autostart & resilience (systemd) — realizes the deferred `nexus-preamp.service` TODO

Two units, `WantedBy=multi-user.target`:

- **`nexus-engine.service`** — runs `native-preamp -p16`.
  - `ExecStartPre=` robust kill (the `stop-native.sh` logic: anchored cmdline + `/proc/exe`, never
    `pkill -x` — EVL renames the comm).
  - `Restart=on-failure`, `RestartSec=1`, `StartLimitIntervalSec=60`, `StartLimitBurst=5`.
  - RT placement (EVL attach, isolated cores 1-3) comes from the kernel cmdline already provisioned.
  - stdout/stderr → journald (volatile/tmpfs), not the SD.
- **`nexus-bridge.service`** — runs the bridge in native mode.
  - `Restart=always`. `After=nexus-engine.service` but **not** `BindsTo` → the bridge **stays up
    even when the engine is down**, so the webapp keeps serving and shows engine state.
  - `CPUAffinity=0` (off the isolated RT cores).
  - Env: `STATIC_DIR=/opt/nexus/dist`, `SAMPLETOWER_DIR=/data/samples`,
    `NATIVE_CTRL_ADDR=127.0.0.1:51099` (native mode).

Behaviour (matches the approved choice): engine crash → auto-resume in ~1-2 s; webapp always up
(the `GET /api/health` chip already exists); 5 failures within 60 s → systemd stops retrying and
the failure stays visible rather than looping forever.

### Service minimization

- **Disabled:** `bela_daemon` (already), `unattended-upgrades` + apt timers (ro root, no apt),
  `ModemManager`, `cups`, **disk swap p2** (`swapoff` + drop from fstab + drop `resume=`; SD wear +
  RT jitter), Bela demo/IDE-adjacent services. zram swap also disabled for RT cleanliness (RAM-only,
  but adds CPU/jitter).
- **Bluetooth: disabled by default but USER-RE-ENABLEABLE.** `systemctl disable` (not `mask`) +
  a documented one-command re-enable (or a webapp/settings toggle later). Never an irreversible
  `mask`.
- **Kept:** `sshd` (field debug — it's open source), `avahi-daemon` (mDNS `bela.local`, essential
  headless discovery), `NetworkManager`/wpa (wifi), `systemd-timesyncd` (sane timestamps, cheap),
  `bela-rt-tuning.sh`.
- **Stance: conservative-clean** — kill the RAM/jitter/SD-wear offenders, keep debuggability, keep
  the IDE daemon one-command re-enableable.

### Maintenance mode (developer escape hatch)

A read-only root breaks the author's dev loop (`scp` + on-device `make` write to root). The early-
boot overlay hook checks for a flag and, if present, mounts root **rw** and skips the overlay:

- Flag: `/data/.rw-root` (a file on the always-writable `/data`), **or** a dedicated `rw` extlinux
  boot entry alongside the existing `no-isol` fallback.
- Developers toggle into maintenance mode to iterate; end users stay RO.
- Recovery: the existing `no-isol` / failsafe boot entries remain as a safety net.

## Getting there (provisioning changes)

Extend `nexus-utils/provision-bela.sh` (and reuse the same steps in piece 3's image build):

1. **Create `/data` (p4)** — `sgdisk`/`parted` new partition + `mkfs.ext4`, added to fstab.
   Non-destructive: root (p3) is untouched. On the dev device, size it in the free space directly.
   In the shipped image (piece 3) it is small + grows on first boot (see *SD sizing*) — **never
   assume a card size.**
2. **Migrate** existing `$SAMPLETOWER_DIR` content into `/data/samples`; seed `/data/nexus/{presets,
   config/network,logs}`.
3. **Disable swap** (p2 + zram): `swapoff`, drop fstab entries, drop `resume=` from the cmdline.
4. **Install the overlay initramfs hook** + `update-initramfs` + uncomment `initrd` in the prod
   boot entries + set fstab root `ro`.
5. **Install systemd units** (`nexus-engine`, `nexus-bridge`) + bind-mount unit/automount for
   `/data/nexus/config/network`.
6. **Service minimization** pass (disable list above; bluetooth `disable` not `mask`).
7. **Reboot + verify** (see below).

A destructive in-place repartition is avoided entirely by using free space for p4.

## Verification / testing

- **Power-loss resilience:** pull power N times under audio load; verify clean boot, no fsck repair
  on root, samples + presets intact on `/data`.
- **Overlay semantics:** write a file to `/`, reboot, confirm it's gone; write to `/data`, reboot,
  confirm it persists.
- **Engine-down resilience:** kill the engine; confirm systemd restarts it (~1-2 s) and the bridge
  stays up + webapp shows the down→up transition. Break the engine binary; confirm backoff stops
  after 5 attempts and the bridge still serves.
- **Network persistence:** set wifi creds, reboot, confirm they survive (bind-mount works).
- **Maintenance mode:** set `/data/.rw-root`, reboot, confirm root is rw and `scp`/`make` work;
  clear it, reboot, confirm RO + overlay restored.
- **RT regression:** `nexus-utils/bench-native.sh` → 0 underruns unchanged (units must add no jitter;
  bridge stays on core 0).
- **Small-card / grow-on-first-boot:** flash the image to a small card (4 GB and 8 GB), confirm it
  boots and `/data` auto-grows to fill the card; measure the trimmed root+app footprint to confirm
  the stated minimum. (Primarily exercised in piece 3, but the layout decision lives here.)

## Risks & mitigations

- **Initramfs hook on the EVL image:** low risk (validated: tooling present, initrd supported), but
  the hook must be tested against the exact 6.12 EVL kernel; the failsafe boot entries are the
  recovery path if a regenerated initrd fails to boot.
- **First-boot ordering:** `/data` mount + bind-mounts must be up before `nexus-bridge` reads
  `$SAMPLETOWER_DIR`; encode with `RequiresMountsFor=/data` / `After=data.mount`.
- **Overlay upper growth:** if some service unexpectedly writes a lot to root, the tmpfs upper grows
  in RAM; bound `/var/log` to its own tmpfs with a size cap and watch during soak.

## Out of scope (later specs)

- The update mechanism itself (piece 2): in-place vs A/B root, rollback, webapp-triggered.
- The reproducible flashable image + CI (piece 3).
- Pruning the legacy sushi deploy scripts (tracked separately; not load-bearing here).
