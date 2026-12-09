// SPDX-License-Identifier: PolyForm-Shield-1.0.0
//! control_channel.rs — TCP client for the native preamp engine control port.
//!
//! The native binary listens on 127.0.0.1:51099 for 6-byte LE frames:
//!   { u16 id, f32 value }  (little-endian, packed)
//!
//! ## Full-state snapshot (DUMP)
//!
//! On each (re)connect, BEFORE entering the normal write loop, the task sends a
//! special 6-byte dump request with id=0xFFFF.  The engine responds:
//!   [u16 count (LE)] [count × {u16 id (LE), f32 norm (LE)}]
//!
//! The snapshot is parsed into a `Vec<(u16, f32)>` and published on a
//! `tokio::sync::watch` channel.  Callers subscribe via
//! `ControlChannel::snapshot_rx()` to drive hydration of the SharedState.
//!
//! Until the first dump arrives the watch contains `None` (fallback to
//! GraphModel defaults is handled by the caller).  On reconnect the task
//! re-dumps, so the watch always reflects the latest engine state.
//!
//! ## Defaults dump (id=0xFFFE)
//!
//! Immediately after the 0xFFFF current-state dump, the task also sends a
//! 6-byte request with id=0xFFFE.  The engine responds with the same framing:
//!   [u16 count (LE)] [count × {u16 id (LE), f32 default_norm (LE)}]
//!
//! These are the TRUE engine-side canonical defaults (i.e. the values the
//! engine would reset a parameter to on double-click).  They are published on
//! a separate `tokio::sync::watch` channel (`defaults_rx`).  Callers subscribe
//! via `ControlChannel::defaults_rx()`.
//!
//! The defaults are re-fetched on every reconnect (harmless, they don't change).
//!
//! ## Live re-dump (control surface)
//!
//! A pot writes straight into the engine (AD-11: the surface keeps working if the bridge dies), so the
//! bridge cannot learn about it from its own writes. While connected, the writer task therefore repeats
//! the 0xFFFF dump every `LIVE_DUMP_PERIOD`, on this same connection and in between commands, so replies
//! cannot interleave. A dump byte-identical to the previous one stops there: the idle case allocates
//! nothing and wakes nobody. `ControlChannel::live_rx()` carries the ones that differ, and
//! `sushi_compat::spawn_live_sync_watcher` turns them into `ParameterUpdate`s. Nothing on this path
//! writes to the engine.
//!
//! ## Normal write path (unchanged)
//!
//! Callers (gRPC handlers) enqueue frames via `ControlChannel::send()`.  A
//! writer task drains the mpsc channel and sends bytes over the live TCP
//! connection.  The gRPC handler returns immediately (non-blocking).
//!
//! Usage:
//!   let ctrl = ControlChannel::start("127.0.0.1:51099");
//!   let mut snap_rx = ctrl.snapshot_rx();
//!   let mut defs_rx = ctrl.defaults_rx();
//!   ctrl.send(engine_id, value);   // non-blocking

use std::time::Duration;

use tokio::io::{AsyncReadExt, AsyncWriteExt};
use tokio::net::TcpStream;
use tokio::sync::{mpsc, oneshot, watch};
use tracing::{debug, info, warn};

/// Period of the live re-dump. Bounds how late the webapp sees a pot move.
const LIVE_DUMP_PERIOD: Duration = Duration::from_millis(100);

/// A command to send to the native engine.
#[derive(Debug, Clone, Copy)]
pub struct EngineCmd {
    pub engine_id: u16,
    pub value: f32,
}

/// An item enqueued for the writer task. `Cmd` is fire-and-forget (params,
/// notes, reload). `Query` writes a sentinel and reads a 2-byte LE reply back,
/// delivered on the oneshot — used for the sampler decode-failure status.
enum Outbound {
    Cmd(EngineCmd),
    Query { engine_id: u16, resp: oneshot::Sender<u16> },
    /// A sentinel whose reply is variable-length: `[u16 len LE][len bytes]` (story 7.6). `req` is an
    /// optional request payload written straight after the 6-byte frame, whose LENGTH travels in the
    /// frame's float32 value field — that keeps the fixed 6-byte framing the engine's accumulator
    /// depends on, instead of introducing a second frame shape it would have to disambiguate.
    Blob { engine_id: u16, req: Vec<u8>, resp: oneshot::Sender<Vec<u8>> },
}

/// A snapshot of (engine_id, normalized_value) pairs received from the engine
/// on (re)connect.  `None` means no snapshot has been received yet.
pub type Snapshot = Option<Vec<(u16, f32)>>;

/// Handle to the control channel task.
#[derive(Clone)]
pub struct ControlChannel {
    tx: mpsc::Sender<Outbound>,
    /// Kept alive so the watch channel stays open (dropping it would close
    /// the channel before any subscriber sees the snapshot).
    #[allow(dead_code)]
    snapshot_tx: watch::Sender<Snapshot>,
    snapshot_rx: watch::Receiver<Snapshot>,
    /// Kept alive so the defaults watch channel stays open.
    #[allow(dead_code)]
    defaults_tx: watch::Sender<Snapshot>,
    defaults_rx: watch::Receiver<Snapshot>,
    /// Kept alive so the live-dump watch channel stays open.
    #[allow(dead_code)]
    live_tx: watch::Sender<Snapshot>,
    live_rx: watch::Receiver<Snapshot>,
}

impl ControlChannel {
    /// Spawn the writer task and return a handle.
    pub fn start(addr: &str) -> Self {
        let (tx, rx) = mpsc::channel::<Outbound>(256);
        let (snapshot_tx, snapshot_rx) = watch::channel::<Snapshot>(None);
        let (defaults_tx, defaults_rx) = watch::channel::<Snapshot>(None);
        let (live_tx, live_rx) = watch::channel::<Snapshot>(None);
        let addr = addr.to_string();
        tokio::spawn(writer_task(addr, rx, snapshot_tx.clone(), defaults_tx.clone(), live_tx.clone()));
        ControlChannel { tx, snapshot_tx, snapshot_rx, defaults_tx, defaults_rx, live_tx, live_rx }
    }

    /// Enqueue a 6-byte frame.  Non-blocking; drops silently if the channel is
    /// full (the channel is 256-deep so this only happens under extreme burst).
    pub fn send(&self, engine_id: u16, value: f32) {
        let _ = self.tx.try_send(Outbound::Cmd(EngineCmd { engine_id, value }));
    }

    /// Query the engine's sampler decode-failure bitmask (0xFFFA sentinel).
    /// Bit i set => slot i has a configured path the engine could not decode.
    /// Returns `None` if the engine is down or did not reply in time (e.g. an
    /// older engine that predates the sentinel — callers treat that as "all ok").
    pub async fn sampler_failed_mask(&self) -> Option<u16> {
        let (resp, rx) = oneshot::channel();
        // Ordered after any prior reload on the same single connection, so the
        // mask reflects the latest reconcile.
        self.tx.send(Outbound::Query { engine_id: 0xFFFA, resp }).await.ok()?;
        rx.await.ok()
    }

    /// Ask the host to declare its routable surface (0xFFF9 sentinel, story 7.6). Returns the raw
    /// payload for `crate::routing::decode_declaration`, or `None` if the engine is down, did not
    /// answer in time, or predates the sentinel — all of which callers treat as "no routing offered",
    /// which is also the appliance's honest answer today.
    pub async fn routing_declaration(&self) -> Option<Vec<u8>> {
        self.blob(crate::routing::SENTINEL_DECLARE, Vec::new()).await
    }

    /// Apply a routing map (0xFFF8 sentinel, story 7.6). `payload` is what
    /// `crate::routing::encode_apply` produced; the reply is decoded by
    /// `crate::routing::decode_apply_reply`. `None` means the engine never answered — which the
    /// caller must NOT report as success, since the map may or may not have been applied.
    pub async fn routing_apply(&self, payload: Vec<u8>) -> Option<Vec<u8>> {
        self.blob(crate::routing::SENTINEL_APPLY, payload).await
    }

    /// Round-trip a variable-length sentinel. Bounded by `routing::MAX_DECL_BYTES`: a reply claiming
    /// more is refused rather than allocated, since the length comes from the peer.
    async fn blob(&self, engine_id: u16, req: Vec<u8>) -> Option<Vec<u8>> {
        let (resp, rx) = oneshot::channel();
        self.tx.send(Outbound::Blob { engine_id, req, resp }).await.ok()?;
        // Bounded: with no engine connected the request sits in the queue and the reply never comes,
        // and the UNAUTHENTICATED `/api/capabilities` (which asks for the routing declaration) hung
        // for the whole socket timeout — found by running the 7.5 e2e against a bridge with no
        // engine (2026-10-29). `None` is the "engine never answered" the callers already handle.
        tokio::time::timeout(Duration::from_secs(2), rx).await.ok()?.ok()
    }

    /// Trigger a sampler note on the engine (0xFFFC sentinel, note in the value).
    pub fn note_on(&self, note: u8) {
        self.send(0xFFFC, note as f32);
    }

    /// Release a sampler note (0xFFFB sentinel).
    pub fn note_off(&self, note: u8) {
        self.send(0xFFFB, note as f32);
    }

    /// Ask the engine to re-read samples_config.json and live-reload changed
    /// slots (0xFFFD sentinel). Non-blocking; if the engine is down the config
    /// is still on disk and is applied at next engine start.
    pub fn reload_samples(&self) {
        self.send(0xFFFD, 0.0);
    }

    /// Subscribe to engine current-value snapshots.  Returns a cloned `watch::Receiver`.
    /// The initial value is `None`; it becomes `Some(pairs)` once the first
    /// dump response arrives, and is updated on every reconnect.
    pub fn snapshot_rx(&self) -> watch::Receiver<Snapshot> {
        self.snapshot_rx.clone()
    }

    /// Subscribe to the live re-dumps: every dump that differs from the previous one.
    pub fn live_rx(&self) -> watch::Receiver<Snapshot> {
        self.live_rx.clone()
    }

    /// Subscribe to engine canonical defaults.  Returns a cloned `watch::Receiver`.
    /// The initial value is `None`; it becomes `Some(pairs)` once the first
    /// 0xFFFE defaults dump arrives.  Re-fetched on every reconnect.
    pub fn defaults_rx(&self) -> watch::Receiver<Snapshot> {
        self.defaults_rx.clone()
    }
}

// ── Wire format helpers ──────────────────────────────────────────────────────

/// Pack engine_id + value into a 6-byte LE frame.
fn pack_frame(cmd: EngineCmd) -> [u8; 6] {
    let mut buf = [0u8; 6];
    buf[0..2].copy_from_slice(&cmd.engine_id.to_le_bytes());
    buf[2..6].copy_from_slice(&cmd.value.to_le_bytes());
    buf
}

/// Parse a dump response blob into (engine_id, value) pairs.
///
/// Expected layout (all LE):
///   [u16 count] [count × {u16 id, f32 value}]
///
/// Returns `None` if the buffer is too short or inconsistent.
pub fn parse_snapshot(buf: &[u8]) -> Option<Vec<(u16, f32)>> {
    if buf.len() < 2 {
        return None;
    }
    let count = u16::from_le_bytes([buf[0], buf[1]]) as usize;
    let expected_len = 2 + count * 6;
    if buf.len() < expected_len {
        return None;
    }
    let mut pairs = Vec::with_capacity(count);
    for i in 0..count {
        let base = 2 + i * 6;
        let id = u16::from_le_bytes([buf[base], buf[base + 1]]);
        let val = f32::from_le_bytes([buf[base + 2], buf[base + 3], buf[base + 4], buf[base + 5]]);
        pairs.push((id, val));
    }
    Some(pairs)
}

// ── Background task ──────────────────────────────────────────────────────────

/// Background task: maintains the TCP connection and drains the rx channel.
///
/// On each (re)connect:
///   1. Send the 0xFFFF current-state dump request; read + parse; publish on snapshot_tx.
///   2. Send the 0xFFFE defaults dump request; read + parse; publish on defaults_tx.
///   3. Enter the normal mpsc-driven write loop, with the live re-dump in between commands.
async fn writer_task(
    addr: String,
    mut rx: mpsc::Receiver<Outbound>,
    snapshot_tx: watch::Sender<Snapshot>,
    defaults_tx: watch::Sender<Snapshot>,
    live_tx: watch::Sender<Snapshot>,
) {
    let mut backoff_ms: u64 = 100;
    loop {
        info!("control_channel: connecting to {addr}");
        match TcpStream::connect(&addr).await {
            Ok(mut stream) => {
                info!("control_channel: connected to {addr}");
                backoff_ms = 100; // reset on success

                // ── Step 1: current-state dump (id=0xFFFF) ───────────────────
                let dump_req = pack_frame(EngineCmd { engine_id: 0xFFFF, value: 0.0 });
                let current_ok = match stream.write_all(&dump_req).await {
                    Err(e) => {
                        warn!("control_channel: 0xFFFF write error: {e}; reconnecting");
                        false
                    }
                    Ok(()) => {
                        match read_dump_response(&mut stream, "0xFFFF").await {
                            Some(pairs) => {
                                let _ = snapshot_tx.send(Some(pairs));
                                true
                            }
                            None => false,
                        }
                    }
                };

                if !current_ok {
                    // reconnect
                } else {
                    // ── Step 2: defaults dump (id=0xFFFE) ────────────────────
                    let defaults_req = pack_frame(EngineCmd { engine_id: 0xFFFE, value: 0.0 });
                    let defaults_ok = match stream.write_all(&defaults_req).await {
                        Err(e) => {
                            warn!("control_channel: 0xFFFE write error: {e}; reconnecting");
                            false
                        }
                        Ok(()) => {
                            match read_dump_response(&mut stream, "0xFFFE").await {
                                Some(pairs) => {
                                    info!(
                                        "control_channel: defaults dump ok — {} params",
                                        pairs.len()
                                    );
                                    let _ = defaults_tx.send(Some(pairs));
                                    true
                                }
                                None => false,
                            }
                        }
                    };

                    if defaults_ok {
                        // ── Step 3: normal write loop ─────────────────────────
                        let mut live_tick = tokio::time::interval(LIVE_DUMP_PERIOD);
                        live_tick.set_missed_tick_behavior(tokio::time::MissedTickBehavior::Skip);
                        let mut dump_buf: Vec<u8> = Vec::new();
                        let mut last_dump: Vec<u8> = Vec::new();
                        loop {
                            // Biased: commands first, a re-dump never delays a write.
                            let next = tokio::select! {
                                biased;
                                msg = rx.recv() => Some(msg),
                                _ = live_tick.tick() => None,
                            };
                            let msg = match next {
                                Some(msg) => msg,
                                None => {
                                    if !poll_live_dump(&mut stream, &mut dump_buf, &mut last_dump, &live_tx).await {
                                        break; // reconnect: the stream may be misaligned
                                    }
                                    continue;
                                }
                            };
                            match msg {
                                Some(Outbound::Cmd(cmd)) => {
                                    let frame = pack_frame(cmd);
                                    debug!(
                                        "control_channel: send id={} v={:.4}",
                                        cmd.engine_id, cmd.value
                                    );
                                    if let Err(e) = stream.write_all(&frame).await {
                                        warn!("control_channel: write error: {e}; reconnecting");
                                        break;
                                    }
                                }
                                Some(Outbound::Query { engine_id, resp }) => {
                                    // Write the sentinel, then read its 2-byte LE
                                    // reply inline. The engine only emits bytes in
                                    // response to a request, so the stream stays
                                    // framed even when queries interleave with cmds.
                                    let frame = pack_frame(EngineCmd { engine_id, value: 0.0 });
                                    if let Err(e) = stream.write_all(&frame).await {
                                        warn!("control_channel: query write error: {e}; reconnecting");
                                        break;
                                    }
                                    let mut mask_buf = [0u8; 2];
                                    match read_exact_timeout(
                                        &mut stream,
                                        &mut mask_buf,
                                        Duration::from_secs(2),
                                    )
                                    .await
                                    {
                                        Ok(()) => {
                                            let _ = resp.send(u16::from_le_bytes(mask_buf));
                                        }
                                        Err(e) => {
                                            // No reply (timeout / old engine): drop the
                                            // responder (caller sees None). The stream is
                                            // still aligned (no partial frame consumed on
                                            // timeout), so keep the connection.
                                            warn!("control_channel: query read error: {e}");
                                            drop(resp);
                                        }
                                    }
                                }
                                Some(Outbound::Blob { engine_id, req, resp }) => {
                                    // Story 7.6: a sentinel with a variable-length reply. The frame's
                                    // value field carries the REQUEST length, so the engine's 6-byte
                                    // accumulator is unchanged; the reply is [u16 len][len bytes].
                                    let frame = pack_frame(EngineCmd {
                                        engine_id,
                                        value: req.len() as f32,
                                    });
                                    if let Err(e) = stream.write_all(&frame).await {
                                        warn!("control_channel: blob write error: {e}; reconnecting");
                                        break;
                                    }
                                    if !req.is_empty() {
                                        if let Err(e) = stream.write_all(&req).await {
                                            warn!("control_channel: blob payload write error: {e}; reconnecting");
                                            break;
                                        }
                                    }
                                    let mut len_buf = [0u8; 2];
                                    if let Err(e) = read_exact_timeout(
                                        &mut stream,
                                        &mut len_buf,
                                        Duration::from_secs(2),
                                    )
                                    .await
                                    {
                                        // No reply (timeout / an engine predating the sentinel): the
                                        // caller sees None. Nothing was consumed, so the stream is
                                        // still aligned — keep the connection, exactly as the 0xFFFA
                                        // query does.
                                        warn!("control_channel: blob len read error: {e}");
                                        drop(resp);
                                        continue;
                                    }
                                    let len = u16::from_le_bytes(len_buf) as usize;
                                    if len == 0 || len > crate::routing::MAX_DECL_BYTES {
                                        // The length comes from the peer, so it is not trusted. A
                                        // wrong length also means the stream is now MISALIGNED (we
                                        // cannot know how much to skip), so drop the connection
                                        // rather than mis-frame every later request.
                                        warn!("control_channel: blob len {len} out of range; reconnecting");
                                        drop(resp);
                                        break;
                                    }
                                    let mut payload = vec![0u8; len];
                                    if let Err(e) = read_exact_timeout(
                                        &mut stream,
                                        &mut payload,
                                        Duration::from_secs(2),
                                    )
                                    .await
                                    {
                                        // Here a timeout DOES misalign the stream: the length header
                                        // was consumed and the body was not. Reconnect.
                                        warn!("control_channel: blob payload read error: {e}; reconnecting");
                                        drop(resp);
                                        break;
                                    }
                                    let _ = resp.send(payload);
                                }
                                None => {
                                    // Channel closed — bridge is shutting down.
                                    info!("control_channel: channel closed, exiting");
                                    return;
                                }
                            }
                        }
                    }
                }
            }
            Err(e) => {
                warn!("control_channel: connect to {addr} failed: {e}; retry in {backoff_ms}ms");
            }
        }
        tokio::time::sleep(Duration::from_millis(backoff_ms)).await;
        // Exponential backoff, capped at 5 s.
        backoff_ms = (backoff_ms * 2).min(5_000);
    }
}

/// One live re-dump. Returns false if the connection must be dropped. `buf` and `last` persist across
/// calls, so an unchanged dump costs no allocation; it logs nothing either, at 10 Hz it would flood.
async fn poll_live_dump(
    stream: &mut TcpStream,
    buf: &mut Vec<u8>,
    last: &mut Vec<u8>,
    live_tx: &watch::Sender<Snapshot>,
) -> bool {
    let req = pack_frame(EngineCmd { engine_id: 0xFFFF, value: 0.0 });
    if let Err(e) = stream.write_all(&req).await {
        warn!("control_channel: live dump write error: {e}; reconnecting");
        return false;
    }
    let mut count_buf = [0u8; 2];
    if let Err(e) = read_exact_timeout(stream, &mut count_buf, Duration::from_secs(3)).await {
        warn!("control_channel: live dump count read error: {e}; reconnecting");
        return false;
    }
    let total = 2 + u16::from_le_bytes(count_buf) as usize * 6;
    buf.clear();
    buf.extend_from_slice(&count_buf);
    buf.resize(total, 0);
    if let Err(e) = read_exact_timeout(stream, &mut buf[2..], Duration::from_secs(3)).await {
        warn!("control_channel: live dump payload read error: {e}; reconnecting");
        return false;
    }
    if buf.as_slice() == last.as_slice() {
        return true;
    }
    match parse_snapshot(buf.as_slice()) {
        Some(pairs) => {
            let _ = live_tx.send(Some(pairs));
        }
        None => {
            warn!("control_channel: live dump parse failed; reconnecting");
            return false;
        }
    }
    std::mem::swap(buf, last);
    true
}

/// Read a [u16 count][count*6 bytes] dump response from the stream.
/// Returns parsed pairs on success; logs a warning and returns None on error.
async fn read_dump_response(stream: &mut TcpStream, tag: &str) -> Option<Vec<(u16, f32)>> {
    let mut count_buf = [0u8; 2];
    if let Err(e) = read_exact_timeout(stream, &mut count_buf, Duration::from_secs(3)).await {
        warn!("control_channel: {tag} count read error: {e}; reconnecting");
        return None;
    }
    let count = u16::from_le_bytes(count_buf) as usize;
    let payload_len = count * 6;
    let mut payload = vec![0u8; payload_len];
    if let Err(e) = read_exact_timeout(stream, &mut payload, Duration::from_secs(3)).await {
        warn!("control_channel: {tag} payload read error: {e}; reconnecting");
        return None;
    }
    let mut full = Vec::with_capacity(2 + payload_len);
    full.extend_from_slice(&count_buf);
    full.extend_from_slice(&payload);
    match parse_snapshot(&full) {
        Some(pairs) => {
            info!("control_channel: {tag} dump ok — {} params", pairs.len());
            Some(pairs)
        }
        None => {
            warn!("control_channel: {tag} dump parse failed; reconnecting");
            None
        }
    }
}

/// Read exactly `buf.len()` bytes from `stream` within the given timeout.
/// Loops internally to handle short reads (the kernel may deliver fewer bytes
/// than requested per poll, especially for TCP).
async fn read_exact_timeout(
    stream: &mut TcpStream,
    buf: &mut [u8],
    timeout: Duration,
) -> std::io::Result<()> {
    tokio::time::timeout(timeout, stream.read_exact(buf))
        .await
        .map_err(|_| std::io::Error::new(std::io::ErrorKind::TimedOut, "dump read timed out"))?
        .map(|_| ())
}

// ── Tests ────────────────────────────────────────────────────────────────────

#[cfg(test)]
mod tests {
    use super::*;

    // ── pack_frame tests (unchanged) ─────────────────────────────────────────

    #[test]
    fn pack_frame_round_trip() {
        let cmd = EngineCmd { engine_id: 64, value: 0.8333333 };
        let buf = pack_frame(cmd);
        let id = u16::from_le_bytes([buf[0], buf[1]]);
        let v = f32::from_le_bytes([buf[2], buf[3], buf[4], buf[5]]);
        assert_eq!(id, 64);
        assert!((v - 0.8333333f32).abs() < 1e-6);
    }

    #[test]
    fn pack_frame_zero() {
        let cmd = EngineCmd { engine_id: 0, value: 0.0 };
        let buf = pack_frame(cmd);
        assert_eq!(buf, [0u8; 6]);
    }

    #[test]
    fn pack_frame_max_id() {
        let cmd = EngineCmd { engine_id: 195, value: 1.0 };
        let buf = pack_frame(cmd);
        let id = u16::from_le_bytes([buf[0], buf[1]]);
        assert_eq!(id, 195);
    }

    // ── parse_snapshot tests ─────────────────────────────────────────────────

    /// Build a synthetic snapshot blob: [count LE] [id LE, val LE] ...
    fn make_snapshot_blob(pairs: &[(u16, f32)]) -> Vec<u8> {
        let count = pairs.len() as u16;
        let mut buf = Vec::with_capacity(2 + pairs.len() * 6);
        buf.extend_from_slice(&count.to_le_bytes());
        for (id, val) in pairs {
            buf.extend_from_slice(&id.to_le_bytes());
            buf.extend_from_slice(&val.to_le_bytes());
        }
        buf
    }

    #[test]
    fn parse_snapshot_empty() {
        let blob = make_snapshot_blob(&[]);
        let result = parse_snapshot(&blob).expect("parse ok");
        assert!(result.is_empty());
    }

    #[test]
    fn parse_snapshot_single() {
        let blob = make_snapshot_blob(&[(42u16, 0.75f32)]);
        let result = parse_snapshot(&blob).expect("parse ok");
        assert_eq!(result.len(), 1);
        assert_eq!(result[0].0, 42);
        assert!((result[0].1 - 0.75).abs() < 1e-6);
    }

    #[test]
    fn parse_snapshot_full_219() {
        // Simulate the real 219-param dump: ids 0..218, values 0.1*i (clamped).
        let pairs: Vec<(u16, f32)> = (0u16..219)
            .map(|i| (i, (i as f32) / 218.0))
            .collect();
        let blob = make_snapshot_blob(&pairs);
        assert_eq!(blob.len(), 2 + 219 * 6); // 1316 bytes as per spec
        let result = parse_snapshot(&blob).expect("parse ok");
        assert_eq!(result.len(), 219);
        for (i, (id, val)) in result.iter().enumerate() {
            assert_eq!(*id, i as u16);
            let expected = (i as f32) / 218.0;
            assert!(
                (val - expected).abs() < 1e-5,
                "pair {} value mismatch: got {}, expected {}", i, val, expected
            );
        }
    }

    #[test]
    fn parse_snapshot_moses_threshold_at_203() {
        // Moses Band 1 Threshold = engine_id 203, value 1.0
        let mut pairs: Vec<(u16, f32)> = (0u16..219).map(|i| (i, 0.5)).collect();
        pairs[203] = (203, 1.0); // override threshold
        let blob = make_snapshot_blob(&pairs);
        let result = parse_snapshot(&blob).expect("parse ok");
        assert_eq!(result[203].0, 203);
        assert!((result[203].1 - 1.0).abs() < 1e-6);
    }

    #[test]
    fn parse_snapshot_truncated_returns_none() {
        // count says 5 but only 2 frames present
        let pairs: Vec<(u16, f32)> = vec![(1, 0.1), (2, 0.2)];
        let mut blob = make_snapshot_blob(&pairs);
        // Lie about count: say 5
        blob[0] = 5;
        blob[1] = 0;
        assert!(parse_snapshot(&blob).is_none());
    }

    #[test]
    fn parse_snapshot_too_short_header() {
        assert!(parse_snapshot(&[]).is_none());
        assert!(parse_snapshot(&[0u8]).is_none());
    }

    #[test]
    fn dump_request_frame_is_0xffff() {
        let cmd = EngineCmd { engine_id: 0xFFFF, value: 0.0 };
        let buf = pack_frame(cmd);
        assert_eq!(buf[0], 0xFF);
        assert_eq!(buf[1], 0xFF);
    }

    #[test]
    fn defaults_request_frame_is_0xfffe() {
        let cmd = EngineCmd { engine_id: 0xFFFE, value: 0.0 };
        let buf = pack_frame(cmd);
        // 0xFFFE in LE = [0xFE, 0xFF]
        assert_eq!(buf[0], 0xFE);
        assert_eq!(buf[1], 0xFF);
    }

    #[test]
    fn parse_snapshot_as_defaults_moses_threshold_203() {
        // Feed engine defaults with engine_id=203 → default_norm=1.0
        let mut pairs: Vec<(u16, f32)> = (0u16..219).map(|i| (i, 0.5)).collect();
        pairs[203] = (203, 1.0); // override Moses Band 1 Threshold
        let blob = make_snapshot_blob(&pairs);
        let result = parse_snapshot(&blob).expect("parse ok");
        assert_eq!(result[203].0, 203);
        assert!((result[203].1 - 1.0).abs() < 1e-6,
            "Moses threshold default should be 1.0, got {}", result[203].1);
    }
}
