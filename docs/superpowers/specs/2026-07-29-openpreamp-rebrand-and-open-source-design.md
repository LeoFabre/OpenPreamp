# OpenPreamp — full rebrand + source-available publication (design; the file name keeps its 2026-07 title)

**Date:** 2026-07-29
**Status:** ready for execution by a dedicated agent
**Supersedes / extends:** `_bmad-output/implementation-artifacts/chore-rebrand-to-openpreamp.md`
(that chore's Scope table and phase structure stay valid; this spec widens the scope, amends two
decisions, and adds the publication half)

---

## 1. What changed since the chore was written

The chore (2026-07-24) scoped a *display-only* rebrand and froze the internal identifiers, because a
public release might already depend on them. **Leo, 2026-07-29: nothing has been publicly released, so
the internal identifiers are in scope too.** That is the single decision this spec exists to record,
and it turns a cosmetic sweep into a real refactor.

Three consequences follow, and the executing agent must not skip them:

- **Story 7.7's D5 must be amended.** It currently reads: *"user-facing display strings ship as
  OpenPreamp; env vars, config-dir names and bundle-internal ids stay `NEXUS_*`/`nexus-preamp`."* That
  is now false. Edit D5 in `_bmad-output/implementation-artifacts/7-7-packaging-and-distribution.md`
  and say what replaced it, rather than leaving a contradiction between two live documents.
- **"Nothing released publicly" removes the *consumer* risk, not the *deployed* risk.** See §5.
- The user-facing half is **already done** (2026-07-29, commit `cdd6658`) — see §3.1. This spec covers
  what remains.

## 2. Decisions

| # | Decision | Rationale |
|---|---|---|
| **D1** | **Internal identifiers ARE in scope**: `/opt/nexus`, `/data/nexus`, `nexus-utils`, `nexus-bridge` (crate + binary), `NEXUS_*` env, `/dev/shm/nexus-meters`, `NexusPreamp*` CMake/config dirs. | Nothing publicly released; no external consumer to break. Amends the chore's freeze and 7.7's D5. |
| **D2** | ~~**Licence = AGPLv3, project-wide.**~~ **SUPERSEDED 2026-10-25 → PolyForm Shield 1.0.0 + CLA, project-wide incl. hardware; JUCE Personal/Indie; "source-available", not "open source". See `2026-10-25-licensing-shield-cla-decision.md`.** The AGPLv3 text landed in `cdd6658` but was never published (repo private, single author). | Leo: *"pour m'assurer que les gens qui veulent contribuer soient poussés à faire les choses pour la communauté plutôt que pour leur enrichissement personnel"*. Also the only open-source-compatible option, since `desktop/` links JUCE (AGPLv3-or-commercial). Record the **values** reason in the public README, not just the JUCE constraint — it is the actual motivation. |
| **D3** | **Executable drops the "(Desktop)" suffix**: `OpenPreamp (Desktop)` → `OpenPreamp`. | The distinction is not needed; the appliance ships no GUI app, so there is nothing to disambiguate from. |
| **D4** | **`sushi_rpc` stays FROZEN** (721 refs). | Not brand — it is the *wire protocol identity*. CLAUDE.md states compatibility is deliberate. Renaming is a protocol change with its own migration, not a rebrand. **Recommend keeping; if Leo wants it renamed, it is a separate spec.** |
| **D5** | **`native-preamp` stays FROZEN** (1091 refs). | It contains no "nexus" — it is a technical descriptor ("the native C++ engine", vs the retired sushi path). Renaming it is a *refactor*, out of a rebrand's definition. Also drags the on-device project dir `/root/Bela/projects/native-preamp`, `make`, and every start/bench script. |
| **D6** | **`MeterShm` magic `'NXMT'` stays FROZEN** (20 refs). | A 4-byte on-wire **format tag**, not a name. Changing it is a format break needing lockstep + version bump for zero benefit. |
| **D7** | **Config-dir rename accepts data loss, no migration.** | `NexusPreamp/` (patchbay + launcher settings) and `nexus-preamp/config/` (auth + midi-map) become `OpenPreamp/` / `openpreamp/config/`. Nothing shipped, so the only affected install is a dev machine. Cheaper than a migration nobody will ever need again — **but state it in the release notes**, and note it supersedes 7.7's D6 `midi-map.json` migration item (which becomes moot). |

## 3. Scope

### 3.1 Already done (2026-07-29, commit `cdd6658`) — do not redo

| Surface | Result |
|---|---|
| Desktop window title (`Main.cpp`) | now reads `JUCE_APPLICATION_NAME_STRING` (single source of truth) |
| Launcher caveat text (`MainComponent.cpp`) | OpenPreamp |
| Bridge lock page title + id (`main.rs:334,380`) | OpenPreamp |
| `README.md`, `desktop/README.md`, `BELA-CHEATSHEET.md` | OpenPreamp |
| `deploy-webapp.sh` banner | OpenPreamp |
| `LICENSE` | ~~AGPLv3, canonical text~~ PolyForm Shield 1.0.0 since 2026-10-29 (D2 superseded) |

A real bug was fixed in passing: `Main.cpp` hardcoded the app name while `CMakeLists.txt` had already
been changed, so the **executable was named OpenPreamp while the window title bar said Nexus Preamp**.
The fix removed the duplicate source rather than re-syncing it. **Keep that pattern** — do not
reintroduce a literal app name anywhere.

### 3.2 Remaining rename surface (measured 2026-07-29)

| Token | → | Refs | Danger |
|---|---|---|---|
| `nexus-utils` (dir + `~/nexus-utils`) | `openpreamp-utils` | 211 | two-sided (repo + device) |
| `NEXUS_*` env | `OPENPREAMP_*` | 203 | accept both for one release, prefer new |
| `nexus-bridge` crate + binary | `openpreamp-bridge` | 117 | every deploy/start script + CI artefact name |
| `/opt/nexus` | `/opt/openpreamp` | 91 | two-sided; systemd units |
| `/data/nexus` | `/data/openpreamp` | 79 | appliance specs (Epic 5) |
| `NexusPreamp*` (CMake target, config dirs) | `OpenPreamp*` | 65 | see D3 + D7 |
| `/dev/shm/nexus-meters` | `/dev/shm/openpreamp-meters` | 57 | ⚠️ **the most dangerous single item** — see §5.1 |
| SPA `<title>` (`webapp/frontend/index.html:7`) | OpenPreamp | 1 | **in the submodule** — see §5.4 |

237 files contain "nexus" outside submodules and build output.

### 3.3 Source-available publication

- New **public** repo, seeded with a **single initial commit** of the current tree. The private repo
  keeps its 709 commits, its 59 doc-referenced SHAs, and `git blame`. **Do not rewrite `master`.**
- Remove `.claude/` (**1042 tracked files** — agent config and third-party BMAD skills; not ours to
  redistribute and pure noise in a public repo).
- Anonymise `ubuntu@<your-build-host>` (**18 occurrences**) → `ubuntu@<your-build-host>`. The
  `192.168.x.x` addresses are RFC1918 and harmless; leave them or genericise, low priority.
- **`nexus-web-ui` (the frontend submodule) must be published too**, or the public repo builds
  nothing: the SPA comes from it *and* `webapp/backend/build.rs` reads `sushi_rpc.proto` from it
  (`../frontend/proto/`), with no in-repo fallback — verified 2026-07-29, `webapp/backend/proto/` does
  not exist. **This also removes the CI submodule-token blocker** (see §5.5): one action, two fixes.
- Rename it in the same pass (`nexus-web-ui` → `openpreamp-web-ui`) and update `.gitmodules`.

## 4. Phases and gates

Each phase ends at a gate. **Do not proceed past a red gate.**

- **Phase 0 — Prerequisites.** Confirm §5.2 (tree quiescence) and §5.3 (device reachable). Cut
  `chore/rebrand-openpreamp` off fresh master. Build a **scripted, reviewable rename map**
  (token → replacement, with the frozen list as an explicit exclude) — not ad-hoc `sed`. The frozen
  list is load-bearing: a blanket `s/nexus/openpreamp/g` corrupts `sushi_rpc`-adjacent code and
  `native-preamp` paths.
- **Phase 1 — Code + config identifiers.** Crate/binary, `NEXUS_*` env, CMake target + `PRODUCT_NAME`
  (D3), config dirs (D7), and the shm key **in lockstep across all three surfaces**
  (`MeterShm.hpp` + `meters.rs` + `meters.ts`).
  **Gate:** `cargo test --release` (207 tests today), `tools/crossbuild/build-tests.sh run-all`
  (38 tests today), desktop CMake build + `ctest`, and the Windows `tools/regression/win-tests`.
- **Phase 2 — Deploy paths + scripts + device.** `/opt/nexus`, `~/nexus-utils`, systemd units,
  `deploy-webapp.sh`, `start-*.sh`, `provision-bela.sh`. Decide and document whether an existing
  device is **migrated or re-provisioned**.
  **Gate:** coordinated engine **+** bridge redeploy, **0 underruns on a soak**, and **meters actually
  read in the webapp** (that is what proves the shm rename landed in lockstep).
- **Phase 3 — VPS.** Cross-build script paths + cache volume names; one clean cross-build.
- **Phase 4 — Publication.** Public repo, single initial commit, `.claude/` removed, infra
  anonymised, `openpreamp-web-ui` published, `.gitmodules` updated, AGPLv3 + values rationale in the
  public README, and the unsigned-launch click-through (7.7 AC8) carried over.
- **Phase 5 — Docs + memories.** CLAUDE.md, `_bmad-output` (incl. **amending 7.7 D5**), memory files.
  Record the frozen-token rationale so a future reader does not "finish the job" and break the
  protocol.

## 5. Risks — read before touching anything

### 5.1 The shm key is the one that fails silently

`/dev/shm/nexus-meters` is written by the engine and read by the bridge and the frontend constants.
A half-rename produces a reader mapping a name nobody writes: **metering goes dead with no error**,
audio keeps working, and nothing in a build gate catches it. All three surfaces change together, and
engine + bridge redeploy together. Phase 2's gate is a real on-device check, not a code review.

### 5.2 "Nothing released" ≠ "no risk" — the deployed device

There is a **running appliance** with `/opt/nexus`, `~/nexus-utils`, systemd units and the shm key
baked into its filesystem. A code-only rename yields a box that does not start, or starts and silently
loses metering. That risk is unaffected by the absence of a public release.

Likewise the **5 branches ahead of master** (measured 2026-07-29: `feat/faceplate-pcb-fit` +31,
`story/1.4-output-stage` +23, `worktree-feat+next-stories` +2, `feat/ctrl-motherboard-schematic` +1,
`agent/navbar-system-metrics` +1) each have to rebase onto a rename touching 237 files. The chore's
quiescence prerequisite exists for this reason and **is still unmet**. Either merge them first, or
accept and schedule the rebases — but decide deliberately. A second agent has also been pushing to
master throughout.

### 5.3 The device may be unreachable when you start

The Bela's WiFi is marginal (−83 dBm, multi-minute dropouts several times a day — a known hardware
fact, do not re-diagnose). A timeout is **not** proof it is down. Phase 2 cannot be gated without it,
so confirm reachability before starting, not halfway through.

### 5.4 The SPA `<title>` lives in a submodule

`webapp/frontend/index.html:7` still reads `Nexus Preamp`. Submodule discipline, learned the hard way
on 2026-07-28: **push the submodule branch first, then bump the superproject pointer.** And note that
an `M <submodule>` with a *clean* submodule tree means the checkout drifted, not that there is work to
push — compare `git ls-tree HEAD <path>` against `git -C <path> rev-parse HEAD` before committing, and
always before `deploy-webapp.sh`, which builds from the **checkout**, not the pointer.

### 5.5 CI

- `desktop.yml` currently **cannot check out the frontend submodule** (separate private repo; the
  default `GITHUB_TOKEN` is scoped to one repository). Publishing `openpreamp-web-ui` resolves it; so
  would a deploy key or a `NEXUS_SUBMODULE_TOKEN` secret, which the workflow already reads.
- The `Package` step archives the artefacts **directory**, not a filename, so **D3's executable rename
  costs nothing in CI** — this was a deliberate choice on 2026-07-29 and it pays off here. Only
  `desktop/README.md`'s documented artefact path needs updating.
- The `edge` release tag is deleted and recreated on every master push — self-healing, no action.
  The `crossbuild-sysroot-fb362a5` cache tag and the VPS cache volumes are Phase 3.

### 5.6 Toolchain footguns (Windows dev host)

`export MSYS_NO_PATHCONV=1` before any `scp`/`ssh`/`gh api` call, or Git Bash rewrites the path or the
API endpoint (this bit twice on 2026-07-29). PowerShell blocks `Remove-Item` on root-level paths —
use bash for deletions.

## 6. Acceptance

1. `git grep -i nexus` over code and config returns **only** documented exceptions: `sushi_rpc`
   (D4), `native-preamp` (D5), `NXMT` (D6), and history/CHANGELOG lines.
2. Every user-facing surface reads OpenPreamp: window title, SPA `<title>` and branding, bridge lock
   page, `/api/capabilities`, READMEs, installer/artefact names.
3. All four build gates green after the rename: `cargo test`, `run-all` (aarch64/qemu), desktop
   CMake + `ctest`, Windows `win-tests`.
4. Device redeployed and healthy: **0 underruns on a soak** and **meters live in the webapp**.
5. The public repo builds from a clean clone with no private access and no local toolchain
   assumptions — including its own submodule.
6. AGPLv3 present, with the community-contribution rationale stated in the public README.
7. 7.7's D5 amended; the chore story closed or updated; no live document still claims the internal
   identifiers are frozen.

## 7. Out of scope

`sushi_rpc` / `native-preamp` / `NXMT` renames (D4–D6); any wire-protocol or on-disk format change;
codesigning and notarization (7.7 D3, a fast-follow); the Epic 5 appliance effort.
