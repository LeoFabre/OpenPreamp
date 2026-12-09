# Update mechanism — design

**Date:** 2026-06-20
**Status:** design (approved for spec)
**Scope:** piece 2 of 3 of the "shippable/robust appliance" effort.
**Depends on:** piece 1 — `2026-06-19-resilient-appliance-foundation-design.md` (read-only root +
overlay, writable `/data`, systemd autostart with health + restart limit, `GET /api/health`).

## Context

nexus-preamp ships as a **source-available appliance**: built by the author, others build their own.
Updates must be **user-friendly** and, crucially, **not require internet on the Bela** — a maker
must be able to update **over USB-C** from a laptop (offline). The reference is Elk Audio OS, which
uses **SWUpdate**; we do the same.

Piece 1 makes root read-only and immutable, with `/data` as the only persistent writable surface.
That structurally rules out naive in-place writes to root and points to "the OS rarely changes; the
**app** updates." This spec defines the app-update path.

### Decisions locked in (from brainstorming)

- **Engine: SWUpdate**, local mode (no remote server), triggered via its IPC socket. Offline,
  USB-C delivery of a signed `.swu`.
- **Model: app-payload, single-copy** (NOT A/B-root). The `.swu` updates the Nexus app only
  (native-preamp binary, bridge, SPA, scripts). The OS base (kernel/Debian) changes only via a full
  image reflash (piece 3) — rare. Chosen because it is light, retrofittable on the current dev
  device without reflashing, and keeps the card size modest. A/B-root (full Elk-style OTA) was
  rejected here: it needs a disk re-layout (2× root) that only makes sense at image-build time and
  raises the minimum card size.
- **Signing: maintainer-signed + maker-overridable key.** Official releases are CMS/RSA-signed;
  SWUpdate rejects any unsigned/altered `.swu`. The public key lives on `/data/nexus/config/` so a
  fork can replace it **without touching the RO root**, then sign its own builds.

## Device facts (probed 2026-06-19/20, mmcblk1, Bela Bookworm EVL)

- **U-Boot present** (`tiboot3.bin` → `tispl.bin` → `u-boot.img`, TI AM62), reads `extlinux.conf`.
  Relevant only to A/B (not used here) — noted for piece 3.
- `fw_printenv`/`fw_setenv` **absent**, no `/etc/fw_env.config`; **swupdate not installed** → both
  must be added. For the app-payload model we need **only SWUpdate** (no U-Boot env tooling).
- Partition table is **MBR (msdos), 4-primary max**; ~54.8 GB free on the dev card. The app-payload
  model adds **no new partition** — it lives under `/data` (p4 from piece 1).
- The device can reach the internet, but we **do not depend on it** (offline USB-C is the contract).

## Architecture

### SWUpdate, local mode

SWUpdate built for arm64 and installed on root. Configuration (`/etc/swupdate.cfg`):

- **local mode only** — no remote/hawkBit; updates arrive as a `.swu` stream over IPC.
- **embedded web server DISABLED** — it defaults to :8080 and would collide with the bridge. The
  only entry point is the IPC socket, fed by our bridge.
- **CMS signature verification ON**, public key at `/data/nexus/config/update-pubkey.pem`.

### App layout on `/data` (single-copy, versioned dirs + atomic symlink)

```
/data/nexus/app/
  v1.2.0/    bin/native-preamp · bin/nexus-bridge · dist/ · nexus-utils/
  v1.3.0/    written + verified by SWUpdate (a power cut here = orphan dir, current untouched)
  current  -> v1.3.0     atomic flip via rename(2)
  previous -> v1.2.0     rollback target
```

The systemd units installed once on root in piece 1 reference `/data/nexus/app/current/…`
(`nexus-engine` → `current/bin/native-preamp`, `nexus-bridge` → `current/bin/nexus-bridge`,
`STATIC_DIR=/data/nexus/app/current/dist`). **A normal update never writes to root.** Keep 2-3 most
recent versions on `/data`, prune older to bound space.

### `.swu` artifact

A CPIO archive (SWUpdate format) containing:

- `native-preamp` **prebuilt** binary, `nexus-bridge` binary, SPA `dist/` (tar), `nexus-utils/`.
- `sw-description`: artifact list + sha256 per artifact + **version** + **`min-os`/hardware-
  compatibility** field.
- CMS signature over `sw-description`.

Produced by the release process (CI/VPS) and signed with the maintainer private key. A forking maker
produces their own `.swu` with `make-swu.sh` and signs with their own key.

### Apply flow (SWUpdate + a postinstall handler)

1. Webapp receives the `.swu` (drag-drop, **USB-C offline**); the bridge **streams it into the
   SWUpdate IPC socket**.
2. SWUpdate **verifies the CMS signature** against `/data/nexus/config/update-pubkey.pem` → reject
   if invalid/absent.
3. SWUpdate verifies the **sha256** of each artifact.
4. Extract the payload to `/data/nexus/app/<new-version>/` (a fresh dir).
5. **postinstall handler** (Lua/shell): set `previous` ← the current target, **flip `current`**
   (atomic `rename`), `systemctl restart nexus-engine nexus-bridge`.
6. **Health gate:** wait for `GET /api/health` to report healthy within N s (reuses piece-1 health
   + the 5-failure/60 s restart limit). If it never becomes healthy → **auto-rollback**: flip
   `current` back to `previous`, restart, report failure to the webapp.

### Rollback

- **Auto:** on health-gate failure after an apply (step 6).
- **Manual:** webapp "rollback to previous" — flip `current` → `previous` + restart, available
  whenever a `previous` exists.

### Signing / keys (source-available)

- Maintainer signs `.swu` (CMS/RSA) in the release process.
- Device public key at `/data/nexus/config/update-pubkey.pem` — on writable `/data`, so a fork can
  replace it without rw-root. SWUpdate's config points at it.
- **Fork workflow (documented):** drop your own public key there, sign your builds with the matching
  private key.

### Bridge additions (webapp control path)

- `POST /api/update` (multipart `.swu`) → stream into SWUpdate IPC, return a job id.
- `GET /api/update/progress` (WS or SSE) → SWUpdate progress IPC relayed to the webapp
  (verify → install → restart → health).
- `POST /api/update/rollback` → manual rollback.
- `GET /api/update/status` → current version, previous version, rollback availability, last result.
- `/api/health` enriched with the running app **version**.
- Webapp: an "Update" page in settings — current version, drag-drop `.swu`, live progress,
  apply/rollback, version history. Warns "audio will be briefly interrupted" before applying.

### Versioning & compatibility

- App version embedded in the bundle and reported by the bridge.
- `min-os` / hardware-compatibility in `sw-description`: if the `.swu` needs a newer OS base than
  installed, SWUpdate refuses and the webapp tells the user "this update needs a newer base image —
  reflash" (links to piece 3).
- The app migrates its own `/data/samples` + `/data/nexus` schema on startup if a format changes
  (per-feature detail, handled in app code).

### Build / release (light here; full CI in piece 3)

- `make-swu.sh` (or a CI job): takes prebuilt binaries + SPA + scripts, writes `sw-description`,
  packs the CPIO, signs. Reproducible. Piece 3 wires it into CI.
- **native-preamp must be cross-built** (VPS/CI), not built on-device — the enabling change for
  user-friendly updates. The bridge binary already cross-builds on the VPS; add a native-preamp
  cross-build target.

### Provisioning additions (extends piece 1 provisioning)

1. Install SWUpdate (arm64) + `/etc/swupdate.cfg` (local mode, web UI off, pubkey path).
2. Install the postinstall handler + the health-gate/rollback helper.
3. Seed `/data/nexus/app/` with the initial (image-shipped) version + `current` symlink (units from
   piece 1 already point at `current`).
4. Place the public key at `/data/nexus/config/update-pubkey.pem`.

## Verification / testing

- **Happy path:** sign a `.swu`, upload over USB-C via the webapp, confirm verify → install → flip
  → restart → health OK, and `current` points at the new version.
- **Bad signature:** a tampered/unsigned `.swu` is rejected before any file is swapped; `current`
  unchanged.
- **Power-cut during extract:** kill power mid-install; confirm the orphan version dir is ignored,
  `current` still points at the previous good version, device boots and runs.
- **Auto-rollback:** ship a `.swu` whose engine fails health; confirm auto-revert to `previous`,
  audio restored, failure surfaced in the webapp.
- **Manual rollback:** confirm the webapp can revert to `previous` and back.
- **Data preservation:** confirm `/data/samples` + `/data/nexus` (samples, presets, network config)
  survive an update and a rollback unchanged.
- **Compatibility refusal:** a `.swu` with a `min-os` newer than installed is refused with a clear
  "reflash needed" message.
- **Space bound:** apply several updates; confirm old versions are pruned to the configured keep
  count and `/data` does not fill.
- **RT regression:** after an update, `nexus-utils/bench-native.sh` → 0 underruns (no regression
  from the new app payload or service restart).

## Risks & mitigations

- **native-preamp cross-build:** currently on-device `make`; a reliable cross-build path (VPS/CI)
  is a hard dependency. Mitigation: establish + verify the cross-built binary (symbol/ABI check
  against the EVL toolchain) before the first `.swu`.
- **Unit-file changes need rw-root:** keep units stable and generic (pointing at `current`); any
  update that genuinely needs new units is an OS-level update (reflash), gated by `min-os`.
- **Audio interruption on restart:** acceptable for an explicit, user-initiated update; the webapp
  warns first. Not for live mid-set use.
- **SWUpdate arm64 availability:** no Debian package on the device; build from source (or vendor a
  `.deb`). Setup cost; pin the version.
- **Key management for forks:** documented workflow; the pubkey on `/data` avoids rw-root. The
  maintainer private key is a release-process secret (CI), never on the device.

## Out of scope (other specs)

- The resilient foundation itself (piece 1).
- The reproducible flashable image, the CI release pipeline, and the `make-swu.sh` integration
  (piece 3) — including any future A/B-root option, for which the U-Boot facts above are recorded.
- Pruning the legacy sushi deploy scripts.
