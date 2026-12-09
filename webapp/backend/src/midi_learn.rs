// SPDX-License-Identifier: PolyForm-Shield-1.0.0
//! midi_learn.rs — GET /ws/midi-learn (story 6.2, MIDI-learn monitor).
//!
//! Streams each decoded MIDI event from the story-6.1 learn broadcast (`midi::LearnEvent`) as one
//! JSON text frame per event, so the webapp's MIDI-learn UI can show live controller activity and
//! capture a control to bind. The bridge already publishes every event on this broadcast (6.1,
//! always-on); this is the consumer 6.1 deliberately deferred to 6.2.
//!
//! Mirrors the meters / sample_events WS pattern (broadcast -> per-client WS). The learn-MODE gate
//! (whether a moved control also drives audio) is a separate control — see `POST /api/midi/learn`
//! in main.rs, which flips the `AtomicBool` 6.1 wired into the ingest reader. This handler also
//! **force-disarms that gate when the last learn client disconnects** (review D1), so a forgotten
//! armed gate can never silently mute all mapped MIDI control device-wide.

use std::sync::atomic::{AtomicBool, AtomicUsize, Ordering};
use std::sync::Arc;

use axum::extract::ws::{Message, WebSocket, WebSocketUpgrade};
use axum::extract::FromRequestParts;
use axum::response::IntoResponse;
use http::{Request, Response};
use hyper::body::Incoming;
use tokio::sync::broadcast;

use crate::midi::LearnEvent;

/// Upgrade to a WebSocket that forwards one JSON frame per decoded MIDI event. `gate`/`conns` let
/// the connection auto-disarm the learn gate when the last client leaves (review D1).
pub async fn handle_ws(
    req: Request<Incoming>,
    tx: broadcast::Sender<LearnEvent>,
    gate: Arc<AtomicBool>,
    conns: Arc<AtomicUsize>,
    lease: crate::auth::StreamLease,
) -> Response<axum::body::Body> {
    let (mut parts, _body) = req.into_parts();
    match WebSocketUpgrade::from_request_parts(&mut parts, &()).await {
        Ok(up) => up
            .on_upgrade(move |ws| stream(ws, tx, gate, conns, lease))
            .into_response(),
        Err(rej) => rej.into_response(),
    }
}

/// Force-disarm the learn gate when the last learn client disconnects (review D1). The gate is a
/// process-global `AtomicBool`, so an operator who arms Learn then closes the tab (or whose browser
/// crashes) would otherwise leave every mapped controller unable to drive audio until an explicit
/// `?on=0` or a bridge restart. Tying the disarm to the live-connection count covers the crash case
/// a client-side `beforeunload` cannot.
struct ConnGuard {
    gate: Arc<AtomicBool>,
    conns: Arc<AtomicUsize>,
}
impl Drop for ConnGuard {
    fn drop(&mut self) {
        if self.conns.fetch_sub(1, Ordering::AcqRel) == 1 {
            self.gate.store(false, Ordering::Relaxed);
        }
    }
}

async fn stream(
    mut ws: WebSocket,
    tx: broadcast::Sender<LearnEvent>,
    gate: Arc<AtomicBool>,
    conns: Arc<AtomicUsize>,
    mut lease: crate::auth::StreamLease,
) {
    conns.fetch_add(1, Ordering::AcqRel);
    // Drops on any exit path (client gone, error, broadcast closed, session revoked) → decrement +
    // maybe disarm.
    let _guard = ConnGuard { gate, conns };
    let mut rx = tx.subscribe();
    loop {
        tokio::select! {
            // Story 7.5 AC5 (second review): a revoked session must not keep a live MIDI feed —
            // every control the operator touches — streaming to it.
            _ = lease.ended() => break,
            r = rx.recv() => match r {
                Ok(ev) => match serde_json::to_string(&ev) {
                    // Per-event JSON, e.g. {"device":"APC40 mkII","kind":"cc","channel":0,"number":7,"value":100}
                    Ok(json) => {
                        if ws.send(Message::Text(json)).await.is_err() {
                            break; // client gone
                        }
                    }
                    // Skip an unserializable event rather than sending a garbage empty frame (review P3).
                    Err(_) => {}
                },
                // A slow client that missed events: drop the gap and keep streaming live ones
                // (the learn UI only cares about the control the operator is moving right now).
                Err(broadcast::error::RecvError::Lagged(_)) => {}
                Err(broadcast::error::RecvError::Closed) => break,
            },
            msg = ws.recv() => match msg {
                None | Some(Err(_)) | Some(Ok(Message::Close(_))) => break,
                Some(Ok(_)) => {} // ignore inbound (axum answers pings itself)
            },
        }
    }
}
