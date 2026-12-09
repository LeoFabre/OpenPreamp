// SPDX-License-Identifier: PolyForm-Shield-1.0.0
//! sample_events.rs — GET /ws/samples.
//! Pushes a "changed" frame to every connected client whenever the sample
//! library or slot config mutates, so all webapp clients refetch live.
//! Mirrors the meters WS pattern (see meters.rs).
use axum::extract::ws::{Message, WebSocket, WebSocketUpgrade};
use axum::extract::FromRequestParts;
use axum::response::IntoResponse;
use http::{Request, Response};
use hyper::body::Incoming;
use tokio::sync::broadcast;

/// Upgrade to a WebSocket that forwards one "changed" frame per mutation tick.
pub async fn handle_ws(
    req: Request<Incoming>,
    tx: broadcast::Sender<()>,
    lease: crate::auth::StreamLease,
) -> Response<axum::body::Body> {
    let (mut parts, _body) = req.into_parts();
    match WebSocketUpgrade::from_request_parts(&mut parts, &()).await {
        Ok(up) => up.on_upgrade(move |ws| stream(ws, tx, lease)).into_response(),
        Err(rej) => rej.into_response(),
    }
}

async fn stream(mut ws: WebSocket, tx: broadcast::Sender<()>, mut lease: crate::auth::StreamLease) {
    let mut rx = tx.subscribe();
    loop {
        tokio::select! {
            // Story 7.5 AC5 (second review): the session this socket rode in on is gone.
            _ = lease.ended() => break,
            r = rx.recv() => match r {
                // A normal tick OR a lagged receiver both mean "something changed";
                // the payload is a level-trigger refetch signal, not per-event.
                Ok(()) | Err(broadcast::error::RecvError::Lagged(_)) => {
                    if ws.send(Message::Binary(b"changed".to_vec())).await.is_err() {
                        break; // client gone
                    }
                }
                Err(broadcast::error::RecvError::Closed) => break,
            },
            msg = ws.recv() => match msg {
                None | Some(Err(_)) | Some(Ok(Message::Close(_))) => break,
                Some(Ok(_)) => {} // ignore (axum answers pings itself)
            },
        }
    }
}
