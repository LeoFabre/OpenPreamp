# Browser sample preview (sample-management modal)

**Date:** 2026-06-19
**Status:** Design approved, pending implementation

## Goal

Let the user audition any sample directly in the browser (laptop speakers) from the
sample-management modal. On first request the audio file is fetched from the bridge and
kept in the browser's HTTP cache; subsequent plays serve from cache.

## Scope

- **Unchanged:** the purple arcade buttons in the main view (`SamplerPad` /
  `SamplerContents`) keep triggering the hardware via MIDI `noteOn` to the Bela. This is the
  real-signal-chain audition and must not change.
- **Changed:** *only* inside the sample-management modal (`SamplerSettings`), the Play
  button — for both **library** entries and **slots** — fetches the file from the bridge,
  the browser caches it, and it plays back on the laptop.

Out of scope (YAGNI): HTTP Range / partial-seek support, persistent Cache API / offline,
waveform display, multi-sample simultaneous playback.

## Backend — `nexus-bridge` (`webapp/backend/src/main.rs`)

New endpoint, matching the existing query-param style of `load`/`eject`:

```
GET /api/samples/file?filename=<bare-filename>
```

Behaviour:

1. Parse `filename` from the query string. Sanitize to a bare basename using the same
   safe-name logic already used at upload (strip directories, keep only `[A-Za-z0-9._-]`,
   reject empty). This prevents path traversal.
2. Resolve the path under `$SAMPLETOWER_DIR`. If the file does not exist, return `404` JSON
   `{"error": ...}` (via `cors(json_response(...))`), consistent with the other endpoints.
3. Read the file with `tokio::fs::read` (samples are short; full in-memory read is fine).
4. Respond `200` with:
   - `Content-Type` chosen by extension:
     `wav→audio/wav`, `flac→audio/flac`, `mp3→audio/mpeg`, `ogg→audio/ogg`,
     `aiff|aif→audio/aiff`, `aac→audio/aac`; fallback `application/octet-stream`.
   - **`ETag`** derived from file metadata (size + mtime).
   - **`Cache-Control: public, max-age=3600`**.
   - CORS headers (reuse the existing `cors()` helper).
5. If the request carries `If-None-Match` that equals the current ETag, return `304 Not
   Modified` with no body.

This is the "download once, play from cache" mechanism: the browser caches the body and
revalidates against the ETag; re-uploading a file with the same name changes its
size/mtime, so the ETag changes and the cache is invalidated automatically.

Wiring: add the arm to `handle_api`'s `match` (e.g. `(GET, "/api/samples/file") =>
api_get_file(query, root).await`) and implement `api_get_file`.

## Frontend — `webapp/frontend`

### `lib/samplerApi.ts`

Add:

```ts
export function sampleFileUrl(filename: string): string {
    return `${API}/file?filename=${encodeURIComponent(filename)}`;
}
```

No cache code is needed on the client — caching is entirely the browser's HTTP cache,
driven by the bridge's `Cache-Control` / `ETag`.

### `lib/samplePreview.ts` (new)

A single shared preview player so only one sample plays at a time:

- Module-level singleton `HTMLAudioElement`.
- Hook `useSamplePreview()` returning `{ playingFile: string | null, toggle(filename: string): void }`.
  - `toggle(f)`: if `f` is already playing → stop and clear `playingFile`; otherwise set
    `src = sampleFileUrl(f)`, `play()`, set `playingFile = f`.
  - On `ended` or `error`, clear `playingFile`.
  - On `error`, surface a toast (e.g. "Impossible de lire <file> dans le navigateur").

### `SamplerSettingsContents.tsx`

- Use `useSamplePreview()`.
- `onPlayLibrary(sample)` → `toggle(sample.fileName)` (replaces the current
  `toast.info('Load the sample into a slot to preview it')`).
- `handlePlaySlot(index)` → browser-preview the slot's file via `toggle(slot.fileName)`,
  replacing the `sendNoteOn` / `sendNoteOff` MIDI calls *in the modal*. The `playingSlot`
  state and the MIDI imports (`sendNoteOn`, `sendNoteOff`) are no longer used here and are
  removed.
- Derive each library entry's and slot's `isPlaying` from `playingFile` (compare by
  filename).

## Format-support caveat

Browsers play `wav`, `flac`, `mp3`, `ogg`, `aac` natively. AIFF will not play in Chrome
(works in Safari). On an audio `error` event the preview player shows a toast so the
failure is explicit rather than silent.

## Testing

- **Backend:** request `GET /api/samples/file?filename=<known>` — assert `200`, correct
  `Content-Type`, `ETag` and `Cache-Control` present; a second request with `If-None-Match`
  returns `304`; a traversal attempt (`../foo`) and a missing file return `404`.
- **Frontend:** manual — open the modal, Play a library sample (hear it, button reflects
  playing state), Play again to stop, Play a slot (browser playback, not hardware), confirm
  only one plays at a time. Confirm the main-view arcade buttons still trigger the hardware.
- **Cache:** in devtools Network, confirm the first `file` request is `200` and a repeat is
  served from disk cache / `304`.
