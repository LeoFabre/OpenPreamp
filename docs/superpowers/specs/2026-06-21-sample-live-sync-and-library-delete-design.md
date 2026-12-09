# Live multi-client sample sync + library delete

**Date:** 2026-06-21
**Status:** Design approved, pending implementation
**Related:** builds on the native sampler trigger/reload feature
(`2026-06-20-native-sampler-trigger-and-live-reload-design.md`) and the browser-preview
feature. The bridge already auto-reloads the engine after sample config writes.

## Problem

1. **Sample slot changes don't sync across clients.** Param changes propagate live to all
   connected webapp clients via the bridge's gRPC `NotifyBus` (`broadcast` channel →
   `SubscribeToParameterUpdates` server-stream, consumed at `sushi.ts:176`). But sample
   load/eject/loop go through REST (`/api/samples/*`) + `samples_config.json`, outside that
   bus — so when one client loads or ejects a sample, other open clients never see it.

2. **No way to delete a library sample.** The library only grows (upload adds; nothing
   removes). There is no endpoint or UI to delete a sample file from the device.

## Goals

- Load/eject/loop (and upload/delete) of samples propagate **live to all connected clients**,
  the same way params already do.
- A **delete button** on each library entry, behind a confirm dialog, that **removes the
  sample file from the device** and its library-index entry.
- Deletion is **refused when the sample is loaded in any slot** — enforced by the backend
  (authoritative) and surfaced in the UI by disabling the button.

## Non-goals (YAGNI)

- No undo / trash / soft-delete — deletion is permanent.
- No bulk delete.
- No new gRPC proto messages (live sync uses a dedicated WebSocket, not the param bus).

## Architecture

### Live sync — dedicated WebSocket `/ws/samples`

Mirrors the existing `/ws/meters` pattern (axum `WebSocketUpgrade`). A
`tokio::sync::broadcast::Sender<()>` (`samples_tx`) lives in `main()`; every successful
sample mutation sends a tick; each connected `/ws/samples` socket forwards a tiny text
message (`"changed"`) to its client, which refetches library + loaded slots. Always-on
(the channel + a per-client forward task are negligible on the device).

```
client A: POST /api/samples/load ─▶ bridge writes config + ctrl.reload_samples()
                                       └▶ samples_tx.send(())
                                            ├▶ /ws/samples (client A) ─▶ "changed" ─▶ refresh()
                                            └▶ /ws/samples (client B) ─▶ "changed" ─▶ refresh()
```

The acting client receives its own event (harmless — refresh is idempotent). Its
`mutateAndReload` also calls `refresh()` directly for instant local feedback even if the WS
is down. Both paths converge on the same `refresh()`.

### Delete — `POST /api/samples/delete?filename=X`

POST (consistent with the other mutating `/api/samples/*` endpoints). Steps:
1. **Bare-basename guard** (same as `api_load`): reject if `filename` contains `/`, `\`, or
   equals `..`/`.` → `400 {"error":"invalid filename"}`.
2. **Loaded guard (authoritative):** read `samples_config.json`; if any slot's
   `basename(path)` equals `filename` → `409 {"error":"loaded in slot N"}` (N = 1-based),
   no deletion.
3. Remove the file from `$SAMPLETOWER_DIR` (`tokio::fs::remove_file`; tolerate already-gone).
4. Remove the entry from `library_index.json`.
5. `samples_tx.send(())`.
6. Return `200` with the updated library JSON (same shape `api_load` returns).

No engine reload (`ctrl.reload_samples()`) — an unloaded sample is not in the engine; the
engine only tracks loaded slots.

## Components

### Bridge (`webapp/backend/`)

- `main.rs`:
  - Create `let (samples_tx, _) = tokio::sync::broadcast::channel::<()>(16);` in `main()`.
  - Route `GET /ws/samples` → a handler that upgrades and streams (new small module
    `sample_events.rs`, mirroring `meters::handle_ws`/`stream`): `let mut rx =
    samples_tx.subscribe();` loop `rx.recv().await` → `ws.send(Message::Text("changed"))`;
    exit on client close or send error. On `RecvError::Lagged` (slow client missed ticks)
    still send one `"changed"` (the message is a level-trigger "refetch", not per-event);
    on `RecvError::Closed` exit.
  - Thread `samples_tx` (clone) into the per-connection closure and `handle_api` alongside
    `ctrl`.
  - `api_load` / `api_eject` / `api_set_loop` / `api_upload`: after the existing success
    work, `let _ = samples_tx.send(());`.
  - New `api_delete(query, root, samples_tx)`: implements the delete steps above.
- `sample_events.rs` (new): `pub async fn handle_ws(req, rx_source) -> Response` + the
  per-socket `stream` loop. Keep it ~40 lines, like the meter WS.

`basename(p)` already exists in `main.rs`; reuse it for the loaded guard.

### Frontend (`webapp/frontend/src/`)

- `lib/sampleEvents.ts` (new): open `ws(s)://<bridge>/ws/samples` with reconnect + backoff
  (mirror the meters WS client). Export `onSampleChange(cb: () => void): () => void`
  (subscribe, returns unsubscribe). Single shared socket, fan-out to subscribers.
  `wss` when the page is `https`, else `ws`; derive host from `BRIDGE_URL`.
- `lib/samplerApi.ts`: `export async function deleteSample(filename: string): Promise<void>`
  → `POST ${API}/delete?filename=...`; on non-ok, throw `new Error(<server message>)`.
- `SamplerSettingsContents.tsx`:
  - `useEffect` → `onSampleChange(() => { refresh().catch(...) })`, unsubscribe on unmount.
  - Compute `loadedFilenames = new Set(slots.filter(Boolean).map(s => s.fileName))`; pass
    to `SamplerUI`.
  - `onDeleteSample(fileName)` → `mutateAndReload('"<file>" supprimé', () =>
    deleteSample(fileName))`. (`mutateAndReload` is now just `mutation()` + `refresh()`, with
    no engine call, so it fits delete directly — no new helper needed.)
- `SamplerUI.tsx`:
  - Accept `loadedFilenames: Set<string>` and `onDeleteSample?: (fileName: string) => void`.
  - Add `deleteFileName` state; render a controlled `ConfirmDialog`
    (`open={deleteFileName !== null}`, `onOpenChange` clears it) — title
    "Supprimer le sample ?", description `Supprimer définitivement "<file>" du Bela ?`,
    `confirmText="Supprimer"`, destructive; `onConfirm` calls `onDeleteSample(deleteFileName)`.
  - Pass each `LibrarySample` `isLoaded={loadedFilenames.has(sample.fileName)}` and
    `onDelete={() => setDeleteFileName(sample.fileName)}`.
- `LibrarySample.tsx`: add a trash button. When `isLoaded`, render it `disabled` with
  `title="Éjecte-le d'abord pour supprimer"` and muted styling; otherwise active, calling
  `onDelete`. `onDelete?: () => void`, `isLoaded?: boolean` props.

## Error handling

- Delete while loaded → `409`; the UI also disables the button (defense in depth). If a stale
  client clicks anyway, the toast shows the server message.
- Delete missing file but present in library → still remove the library entry, return 200
  (idempotent cleanup). Delete of a name absent from both file and library → 404.
- WS drop → client reconnects with backoff; local mutations still refresh via
  `mutateAndReload`.
- `samples_tx.send(())` with no subscribers returns `Err` → ignore (`let _ =`).

## Testing

- **Bridge (no local cargo — VPS build + device curl):**
  - `POST /api/samples/delete?filename=<not-loaded>` → 200, file gone from `$SAMPLETOWER_DIR`,
    entry gone from `library_index.json`.
  - Load a sample into a slot, then `delete` it → 409 `{"error":"loaded in slot N"}`, file and
    entry still present.
  - `delete?filename=../../etc/passwd` → 400 invalid filename (from device localhost to bypass
    the LAN WAF that drops `etc/passwd`).
  - `/ws/samples`: connect; perform a mutation; assert a `"changed"` frame arrives.
- **Frontend:** `npx tsc -b && npm run build`; then Playwright with system Chromium
  (`/Applications/Chromium.app/...`, `playwright-core` in scratchpad, `goto` with
  `waitUntil:'domcontentloaded'` since the app holds a WS open):
  - Two browser contexts on the device URL: load/eject a slot in context A → context B's
    loaded slots update within ~1 s (no manual refresh).
  - Delete button is disabled for a loaded sample, enabled for an unloaded one.
  - Delete an unloaded sample → confirm dialog → it disappears from the library in BOTH
    contexts.
