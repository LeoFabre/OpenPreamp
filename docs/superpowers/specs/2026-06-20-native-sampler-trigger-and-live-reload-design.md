# Native sampler — trigger path + live lock-free reload + per-slot lock

**Date:** 2026-06-20
**Status:** Design approved, pending implementation
**Related:** builds on the browser-sample-preview feature (`2026-06-19-browser-sample-preview-design.md`), which is independent (browser playback). This spec makes the *native engine* sampler usable from the webapp.

## Problem

On the native Bela engine (post-sushi pivot), two gaps exist:

1. **Triggering is a no-op.** Arcade pads send gRPC `noteOn`/`noteOff` to the bridge's
   `KeyboardService`, which only logs them (`sushi_compat.rs:1160`, "no-ops, log only").
   The engine's `sampler_.noteOn()` is reachable only via `debugNoteOn()`, a setup-time test
   affordance (`render.cpp:29`). So no sampler voice ever starts in production.

2. **Samples load once at startup only.** `render.cpp setup()` → `gCore.loadSamples()` reads
   `samples_config.json` and decodes into resident memory; `render()` is then lock-free
   (`InputCore.h:24`). Loading/ejecting/looping a slot from the webapp updates the config file
   but the running engine never sees it until restarted. The webapp's `reloadSampleTower()` is
   sushi-specific (recreates a VST3 processor over gRPC) and has no effect on the native engine.

Additionally, loading onto an already-loaded slot must unload it first, and the slot must be
locked (no new playback, in-progress playback stopped) for the whole window between the load
request and the moment the new buffer is live.

## Goals

- Trigger native sampler slots from the webapp (arcade pads work), with **zero added latency
  concern** (webapp soft-trigger, not a hardware keyboard).
- Live, **lock-free** per-slot reload: loading/ejecting/looping a slot takes effect on the
  running engine with **no interruption to other playing slots** (proven requirement).
- Loading onto an occupied slot unloads it first; the slot is **locked** (new `noteOn` ignored,
  in-progress voice stopped) until the new buffer is swapped in.

## Non-goals (YAGNI)

- **Hardware MIDI input** (`libraries/Midi/Midi.h`): out of scope. The RT command layer is
  designed so it can be added later by polling the MIDI parser in `process()` and issuing the
  same `NoteOn`/`NoteOff` commands under the same per-slot lock. Documented as a TODO hook only.
- Per-slot speed/gain (global params already live).
- Velocity sensitivity (the sampler ignores velocity today).

## Architecture

All sampler control originates on the engine's existing **non-RT socket thread**
(`ControlServer`) and is applied on the **RT thread** (`process()`). Two new lock-free SPSC
queues carry this, mirroring the existing param ring:

- **Command queue** (socket → RT): one ordered queue of tagged commands. A single ordered queue
  guarantees correct sequencing (a `Lock` produced before a `NoteOn` in the same window blocks
  that note). Drained at the top of `process()` right after `drainParams()`.
- **Reclaim queue** (RT → socket): retired `SampleBuffer*` handed back for `delete` off the RT
  thread (no free on RT).

The existing param SPSC queue is left untouched.

### Command variants (tagged union `SamplerCmd`)

| Variant | Producer reason | RT action |
|---|---|---|
| `NoteOn{note}` | webapp trigger | `s = note - kBaseNote`; if `0 ≤ s < 11 && reloading_[s]` → ignore; else `sampler_.noteOn(note)` (so kKillNote=59 → s=−1 passes through to `killAll()`) |
| `NoteOff{note}` | webapp trigger | `sampler_.noteOff(note)` |
| `Lock{slot}` | reload of a changed slot begins | `reloading_[slot]=true`; `voice(slot).stopImmediately()` |
| `ApplyReload{slot, SampleBuffer* buf /*null=empty*/, bool loop}` | decode finished (or eject) | `old = voice(slot).swapBuffer(buf)`; push `old` to reclaim queue; `setLoopingForSlot(slot, loop)`; `reloading_[slot]=false` |
| `SetLoop{slot, bool loop}` | loop-only change (no decode) | `setLoopingForSlot(slot, loop)` |

`slot = note - kBaseNote` (kBaseNote = 60, matches webapp `SAMPLER_BASE_NOTE`). `kKillNote = 59`
→ `killAll()` (unchanged). Notes whose slot is out of range are ignored by the engine as today.

## Components

### Engine (most of the work)

**`native-preamp/dsp/sampletower/SampleBuffer.hpp` (new)** — immutable, heap-allocated:
```
struct SampleBuffer {
    std::vector<std::vector<float>> channels; // exactly 2
    double lengthFrames = 0.0;
    double fileSampleRate = 48000.0;
};
```
Allocated only on the non-RT thread; never mutated after construction.

**`native-preamp/dsp/sampletower/SampleVoice.hpp`** — replace the by-value
`std::vector<std::vector<float>> buffer_` with `const SampleBuffer* buf_` (null = empty).
- `render()` reads `buf_` (returns if null/`!playing_`). Only the RT thread writes `buf_`.
- `const SampleBuffer* swapBuffer(const SampleBuffer* nb)`: returns the old pointer, sets
  `buf_ = nb`, recomputes `loaded_`/`lengthFrames_`/`fileSampleRate_`/increment, resets
  `playing_ = false`, `readPos_ = 0` (a changed slot stops cleanly).
- Existing `start()`/`render()`/loop logic unchanged except reading through `buf_->channels`.

**`native-preamp/dsp/sampletower/Sampler.hpp`** — add a thin `swapSlotBuffer(i, nb)` passthrough
to `voice(i).swapBuffer(nb)`; keep `noteOn/noteOff/setLoopingForSlot/render`.

**`native-preamp/InputCore.h`**:
- Add the command SPSC queue + reclaim SPSC queue (same lock-free pattern as `qBuf_`), plus
  `bool reloading_[11]` (RT-owned) and `std::string loadedPaths_[11]` (socket-owned).
- `startup loadSamples()`: decode each slot into a heap `SampleBuffer*`, `voice.swapBuffer()` it
  (discard the returned null), set loop, record `loadedPaths_`.
- `reloadSamplesFromConfig()` (non-RT, called from the socket thread on `0xFFFD`):
  1. `st::loadSampleConfig(defaultConfigPath())`.
  2. **Safety guard**: if the config file exists and is non-empty but parsed to zero entries
     (transient corruption), return without enqueuing anything (never mass-eject).
  3. For each slot 0..10, compare new `path` vs `loadedPaths_[slot]`:
     - **path changed** (incl. → empty = eject / replacing an occupied slot): enqueue
       `Lock{slot}`; if non-empty, `st::decodeAudioFile(path)` into a new `SampleBuffer*`
       (**decode failure → buf = null**, log to stderr); enqueue
       `ApplyReload{slot, buf, newLoop}`.
     - **path unchanged, loop changed**: enqueue `SetLoop{slot, newLoop}`.
     - **unchanged**: nothing.
  4. Update `loadedPaths_`; drain the reclaim queue and `delete` retired buffers.
- `drainSamplerCmds()` (RT, called at top of `process()` after `drainParams()`): apply each
  command in order per the table above; push retired buffers from `ApplyReload` to the reclaim
  queue.

**`native-preamp/ControlServer.h`** — add sentinel branches in the receiver loop (alongside
`0xFFFF`/`0xFFFE`):
- `kNoteOn = 0xFFFC`: enqueue `NoteOn{(int)val}` (val carries the MIDI note as f32).
- `kNoteOff = 0xFFFB`: enqueue `NoteOff{(int)val}`.
- `kReloadSamples = 0xFFFD`: call `core->reloadSamplesFromConfig()` (runs on this non-RT thread;
  never `pushParam`).
Note frames and reload requests do not validate `id < kParamCount` — they are handled before
that check, like the existing dump sentinels.

### Bridge

**`webapp/backend/src/control_channel.rs`** — add convenience methods on `ControlChannel`:
`note_on(note: u8)` = `send(0xFFFC, note as f32)`, `note_off(note: u8)` = `send(0xFFFB, note)`,
`reload_samples()` = `send(0xFFFD, 0.0)`. All non-blocking (drop silently if engine down).

**`webapp/backend/src/sushi_compat.rs`** — `KeyboardService` holds a `ControlChannel` handle
(constructed with it in `main.rs`). `send_note_on` → `ctrl.note_on(note)`, `send_note_off` →
`ctrl.note_off(note)`. Track id is ignored (single sampler; engine range-checks the note).

**`webapp/backend/src/main.rs`** — thread the existing `ctrl` handle into `handle_api` and
`api_load`/`api_eject`/`api_set_loop`; after a successful config write, call
`ctrl.reload_samples()`. Pass `ctrl` into `KeyboardService::new(ctrl.clone())` at service
construction.

### Frontend (minimal)

- Triggering: **no change** — arcade pads already send gRPC `noteOn`/`noteOff`; they now reach
  the engine.
- Reload: remove the `reloadSampleTower()` call from `mutateAndReload` in
  `SamplerSettingsContents.tsx` (the bridge auto-reloads). Keep `refresh()`. If
  `reloadSampleTower()` becomes unused, remove it from `sushi.ts`; if still referenced
  elsewhere, leave the definition.

## Threading / RT-safety invariants

- Command queue: single producer (socket thread), single consumer (RT) — SPSC preserved.
- Reclaim queue: single producer (RT), single consumer (socket thread) — SPSC preserved.
- `reloading_[]` is written and read only on the RT thread (`drainSamplerCmds`, `noteOn` gate)
  — no atomics needed.
- `loadedPaths_[]` is touched only on the socket thread — no atomics needed.
- `buf_` is written only on the RT thread (via `swapBuffer` in `drainSamplerCmds`); the socket
  thread only transfers ownership of a freshly-allocated `SampleBuffer*` through the queue.
- `process()` performs no allocation, free, or lock: decode/alloc happen on the socket thread;
  `delete` happens on the socket thread via the reclaim queue.
- Command queue capacity 64 (≫ 11 slots; notes are human-rate; RT drains every period). On the
  (practically impossible) full queue, the producer drops the command and logs — never blocks.

## Error handling

- **Decode failure**: slot ends empty + unlocked (matches unload-first semantics), logged to
  stderr; other slots unaffected.
- **Empty/failed config parse** while the file exists non-empty: reload is a no-op (guard above).
- **Engine disconnected** when the bridge fires a frame: `send` drops silently; the config is
  persisted and applied at next engine start.
- **Note for a locked or out-of-range slot**: ignored on the RT thread (no voice starts).

## Testing

- **Engine core — host unit tests (clang on macOS; sampletower is portable C++, no Bela deps):**
  - `SampleVoice::swapBuffer`: returns the old pointer; updates length/SR; resets
    `playing_`/`readPos_`; `render()` reads the new buffer; null buffer ⇒ silent.
  - Reconcile + command application (drive the queues manually): changed slot swapped;
    unchanged playing slot untouched; **`NoteOn` on a locked slot does not start the voice**;
    `NoteOn` after `ApplyReload` plays the new buffer; decode-failure ⇒ empty + unlocked;
    empty-parse ⇒ no commands enqueued; retired buffers land on the reclaim queue exactly once.
  - Note gating order: `Lock` then `NoteOn` in the same drain ⇒ note ignored.
- **Bridge**: VPS cross-build succeeds; `note_on/note_off/reload_samples` send the correct
  sentinels (verify by reading the frame bytes in a unit test of `pack_frame`, or by
  device observation).
- **Device manual**:
  1. Trigger a slot from the webapp arcade pad → audible (was silent before).
  2. With slot B looping, load a new sample onto occupied slot A → B keeps playing
     uninterrupted; A is silent during the swap, then plays the new sample; no engine restart.
  3. Eject a slot mid-play → it stops and stays empty; others unaffected.
  4. Toggle loop on a loaded slot → takes effect without re-decoding.

## Future hook (documented, not built)

Hardware MIDI via `libraries/Midi/Midi.h`: in `render()`, poll
`midi.getParser()->numAvailableMessages()` / `getNextChannelMessage()`, map
kmmNoteOn/kmmNoteOff → note, and call the same `sampler_.noteOn/noteOff` under the same
`reloading_[]` gate. No queue needed (polling is already on the RT thread). Add a `Midi`
member and `readFrom(port)`/`enableParser(true)` in `setup()`.
