// SPDX-License-Identifier: PolyForm-Shield-1.0.0
//! GET /ws/meters — streams the `nexus-meters` shared-memory segment over a
//! WebSocket (default ~30 Hz, configurable — see below).
//!
//! SHM contract (layout v2, see native-preamp/dsp/MeterShm.hpp — the canonical
//! writer-side header — and
//! docs/superpowers/specs/2026-06-13-meter-shm-pipeline-design.md):
//!
//!   nexus-meters, fixed 4096 bytes, little-endian. Backed by /dev/shm on
//!   unix/macOS and by a Win32 named section ("Local\\nexus-meters") on Windows
//!   — the byte layout is identical on every platform:
//!     Header  { u32 magic = 'NXMT' (0x4E584D54); u32 version = 2;
//!               u32 nslots = 32; u32 _pad[13]; }                   = 64 B
//!     Slot[32]{ u32 frame_counter; u32 flags (bit0 = claimed);
//!               f32 values[8]; u32 _pad[6]; }                      = 64 B each
//!                                                                    (one cache line)
//!
//! The bridge is a *reader*: it maps the segment read-only and never writes a
//! slot. On unix it creates the segment (+ header) if it arrives before the
//! engine, so boot order does not matter; on Windows it only OPENS the section
//! the engine (writer) creates and degrades gracefully until it exists. Slot
//! reads use an acquire load of `frame_counter` and volatile loads of the
//! floats — tearing between independent floats is acceptable for meters.
//!
//! Per connected client, one BINARY frame per tick:
//!     u32 layout_version, u32 nslots, then per slot: u32 frame_counter,
//!     8 x f32 values — all LE, fixed `WS_FRAME_BYTES` = 8 + 32*36 = 1160 B.
//! Backpressure: the tick interval skips missed ticks, so a slow client gets
//! fewer frames instead of a growing queue (meters are ephemeral).
//!
//! Rate (weak phones on congested venue wifi):
//!   - `NEXUS_METERS_HZ_MAX` caps the server rate (default 30, clamped 1..=60).
//!   - A client may request a lower rate via `GET /ws/meters?hz=N`; effective
//!     rate = min(requested, cap); absent/invalid `hz` = cap. Per connection.
//!   - `NEXUS_METERS_WS=0|off|false` disables the endpoint entirely (the caller
//!     — main.rs — answers 404 and skips all shm work).
//!
//! The segment name is injectable for tests/dev via the `NEXUS_METERS_NAME`
//! env var (a bare shm name like `/nexus-meters` resolves under /dev/shm; a
//! value with an inner '/' is taken as a literal filesystem path) or directly
//! via `Meters::new(path)`.

#[cfg(unix)]
use std::io::{Read, Seek, SeekFrom, Write};
use std::path::{Path, PathBuf};
use std::sync::atomic::{AtomicU32, Ordering};
use std::sync::{Arc, Mutex};
use std::time::Duration;

use axum::extract::ws::{Message, WebSocket, WebSocketUpgrade};
use axum::extract::FromRequestParts;
use axum::response::IntoResponse;
use http::{Request, Response};
use hyper::body::Incoming;

// ---- layout v2 constants (mirror nxmeter:: in MeterShm.hpp) -----------------
// Kept byte-for-byte in sync with the C++ writer by hand (the contract is
// duplicated per the project rule). The layout_parity guard test below pins
// these to the exact values MeterShm.hpp fixes so the two cannot drift silently
// again — the v1/v2 skew that predated story 7.2 slipped through precisely
// because nothing cross-language checked it.

pub const MAGIC: u32 = 0x4E58_4D54; // 'NXMT'
pub const LAYOUT_VERSION: u32 = 2;
pub const NSLOTS: usize = 32;
pub const SLOT_VALUES: usize = 8;
pub const SEGMENT_BYTES: usize = 4096;
pub const HEADER_BYTES: usize = 64;
pub const SLOT_BYTES: usize = 64; // v2 cache-line padded
/// One WS frame: u32 layout_version + u32 nslots + NSLOTS * (u32 + 8 x f32).
pub const WS_FRAME_BYTES: usize = 8 + NSLOTS * (4 + SLOT_VALUES * 4);

const _: () = assert!(WS_FRAME_BYTES == 1160);
const _: () = assert!(HEADER_BYTES + NSLOTS * SLOT_BYTES <= SEGMENT_BYTES);

const DEFAULT_NAME: &str = "/nexus-meters";
const NAME_ENV: &str = "NEXUS_METERS_NAME";
const ENABLED_ENV: &str = "NEXUS_METERS_WS";
const HZ_CAP_ENV: &str = "NEXUS_METERS_HZ_MAX";
const HZ_DEFAULT: u32 = 30;
const HZ_MIN: u32 = 1;
const HZ_MAX: u32 = 60;

/// Feature kill-switch: `NEXUS_METERS_WS` — enabled unless `0`/`off`/`false`
/// (case-insensitive). When disabled, main.rs answers /ws/meters with 404 and
/// never touches the shm segment.
pub fn ws_enabled() -> bool {
    match std::env::var(ENABLED_ENV) {
        Ok(v) => !matches!(v.trim().to_ascii_lowercase().as_str(), "0" | "off" | "false"),
        Err(_) => true,
    }
}

/// Server-wide rate cap: `NEXUS_METERS_HZ_MAX` (default 30, clamped 1..=60).
/// An unparseable value falls back to the default.
pub fn hz_cap() -> u32 {
    std::env::var(HZ_CAP_ENV)
        .ok()
        .and_then(|v| v.trim().parse::<u32>().ok())
        .unwrap_or(HZ_DEFAULT)
        .clamp(HZ_MIN, HZ_MAX)
}

/// Effective per-client rate: min(requested, cap); cap when absent/invalid
/// (invalid includes 0). `cap` is assumed already clamped (see `hz_cap`).
fn effective_hz(requested: Option<u32>, cap: u32) -> u32 {
    match requested {
        Some(hz) if hz >= HZ_MIN => hz.min(cap),
        _ => cap,
    }
}

/// Extract `hz=N` from a request query string (`None` = absent/unparseable).
fn parse_hz_query(query: Option<&str>) -> Option<u32> {
    query?
        .split('&')
        .find_map(|kv| kv.strip_prefix("hz="))
        .and_then(|v| v.parse::<u32>().ok())
}

/// Resolve `NEXUS_METERS_NAME` (default "/nexus-meters") to a filesystem path.
#[cfg(unix)]
pub fn default_path() -> PathBuf {
    // An empty NEXUS_METERS_NAME counts as unset, matching the C++ writer's
    // `env[0] != '\0'` guard (MeterShm.hpp map()); otherwise Ok("") would target
    // /dev/shm/ and diverge from the writer's /nexus-meters.
    let name = std::env::var(NAME_ENV)
        .ok()
        .filter(|s| !s.is_empty())
        .unwrap_or_else(|| DEFAULT_NAME.into());
    let bare = name.trim_start_matches('/');
    if bare.contains('/') {
        // explicit filesystem path (dev hosts without /dev/shm)
        PathBuf::from(name)
    } else if cfg!(target_os = "macos") {
        // macOS has no /dev/shm: a POSIX shm object lives in the kernel namespace
        // only, so keep the raw shm name and let `open_or_create` shm_open() it.
        PathBuf::from(format!("/{bare}"))
    } else {
        // POSIX shm name, same resolution as shm_open() on Linux
        Path::new("/dev/shm").join(bare)
    }
}

/// macOS: is `path` a bare POSIX shm name ("/nexus-meters") rather than a file?
#[cfg(target_os = "macos")]
fn is_shm_name(path: &Path) -> bool {
    path.to_str()
        .and_then(|s| s.strip_prefix('/'))
        .is_some_and(|bare| !bare.is_empty() && !bare.contains('/'))
}

/// On Windows the "path" is not a filesystem path but the raw segment name;
/// `MeterShm::open_or_create` turns it into a Win32 object name via
/// `win_object_name`. The public `PathBuf` API is kept identical to unix so
/// `main.rs` (`Meters::new(default_path())`) needs no platform-specific code.
#[cfg(windows)]
pub fn default_path() -> PathBuf {
    // Empty == unset (see the unix variant + MeterShm.hpp map()): Ok("") would
    // otherwise resolve to the bare "Local\\" prefix and miss the writer.
    let name = std::env::var(NAME_ENV)
        .ok()
        .filter(|s| !s.is_empty())
        .unwrap_or_else(|| DEFAULT_NAME.into());
    PathBuf::from(name)
}

// ---- read-only mapping of the segment ---------------------------------------

/// A read-only mapping of the meter segment: `MAP_SHARED` mmap on unix, a
/// mapped view of a Win32 named section on Windows.
pub struct MeterShm {
    ptr: *const u8,
    #[cfg(windows)]
    handle: windows_sys::Win32::Foundation::HANDLE,
}

// SAFETY: the mapping is read-only and shared; all accesses go through
// atomic/volatile loads, so concurrent use from multiple tasks is fine.
unsafe impl Send for MeterShm {}
unsafe impl Sync for MeterShm {}

impl MeterShm {
    /// Open (creating + writing the v2 header if absent — whoever boots first,
    /// bridge or engine, lays the segment down) and map it read-only.
    ///
    /// Unix/macOS: a `/dev/shm` (or dev-path) file + `MAP_SHARED` mmap. The
    /// reader may create the segment so boot order does not matter.
    #[cfg(unix)]
    pub fn open_or_create(path: &Path) -> std::io::Result<Self> {
        #[cfg(target_os = "macos")]
        if is_shm_name(path) {
            return Self::open_shm_macos(path);
        }
        let mut file = std::fs::OpenOptions::new()
            .read(true)
            .write(true)
            .create(true)
            .open(path)?;
        if file.metadata()?.len() < SEGMENT_BYTES as u64 {
            file.set_len(SEGMENT_BYTES as u64)?;
        }
        // Idempotent header init (same bytes whoever wins a creation race).
        let mut magic = [0u8; 4];
        file.seek(SeekFrom::Start(0))?;
        file.read_exact(&mut magic)?;
        if u32::from_le_bytes(magic) != MAGIC {
            let mut hdr = [0u8; HEADER_BYTES];
            hdr[0..4].copy_from_slice(&MAGIC.to_le_bytes());
            hdr[4..8].copy_from_slice(&LAYOUT_VERSION.to_le_bytes());
            hdr[8..12].copy_from_slice(&(NSLOTS as u32).to_le_bytes());
            file.seek(SeekFrom::Start(0))?;
            file.write_all(&hdr)?;
        }

        use std::os::unix::io::AsRawFd;
        let ptr = unsafe {
            libc::mmap(
                std::ptr::null_mut(),
                SEGMENT_BYTES,
                libc::PROT_READ,
                libc::MAP_SHARED,
                file.as_raw_fd(),
                0,
            )
        };
        if ptr == libc::MAP_FAILED {
            return Err(std::io::Error::last_os_error());
        }
        Ok(Self { ptr: ptr as *const u8 })
    }

    /// macOS: OPEN (read-only) the POSIX shm object the C++ engine writer
    /// created with shm_open(). Like Windows, the reader does not create it: on
    /// the desktop the engine is always the writer, and a macOS shm object can be
    /// sized only once, so a reader-created one would race the writer's
    /// ftruncate. If the engine is not up yet this errors and the caller retries.
    #[cfg(target_os = "macos")]
    fn open_shm_macos(path: &Path) -> std::io::Result<Self> {
        use std::os::unix::ffi::OsStrExt;
        let name = std::ffi::CString::new(path.as_os_str().as_bytes())
            .map_err(|e| std::io::Error::new(std::io::ErrorKind::InvalidInput, e))?;
        let fd = unsafe { libc::shm_open(name.as_ptr(), libc::O_RDONLY) };
        if fd < 0 {
            return Err(std::io::Error::last_os_error());
        }
        let ptr = unsafe {
            libc::mmap(
                std::ptr::null_mut(),
                SEGMENT_BYTES,
                libc::PROT_READ,
                libc::MAP_SHARED,
                fd,
                0,
            )
        };
        unsafe { libc::close(fd) }; // the mapping keeps its own reference
        if ptr == libc::MAP_FAILED {
            return Err(std::io::Error::last_os_error());
        }
        Ok(Self { ptr: ptr as *const u8 })
    }

    /// Windows: OPEN (read-only) the Win32 named section the C++ engine writer
    /// created. Unlike unix, the reader does NOT create it — in the desktop
    /// topology (story 7.4) the engine is always the writer and creates the
    /// section; if it is not up yet, this returns an error and the caller
    /// retries next tick (same graceful-degrade behaviour as an absent
    /// /dev/shm segment on unix). The Win32 object name is derived from the
    /// path (see `win_object_name`), matching `MeterShm.hpp`'s `winObjectName`.
    ///
    /// ⚠️ STORY 7.2: COMPILE-VERIFIED ONLY. This path cannot be exercised until
    /// the bridge runs on Windows as a child process (story 7.4). The exact
    /// `windows-sys` API surface (HANDLE type, `MEMORY_MAPPED_VIEW_ADDRESS`
    /// wrapper) must be confirmed by a Windows build; the required-but-not-run
    /// gate is `cargo build --target x86_64-pc-windows-msvc`.
    #[cfg(windows)]
    pub fn open_or_create(path: &Path) -> std::io::Result<Self> {
        use std::io::{Error, ErrorKind};
        use windows_sys::Win32::Foundation::CloseHandle;
        use windows_sys::Win32::System::Memory::{
            MapViewOfFile, OpenFileMappingA, UnmapViewOfFile, FILE_MAP_READ,
            MEMORY_MAPPED_VIEW_ADDRESS,
        };

        let name = win_object_name(path);
        let mut name_z: Vec<u8> = name.into_bytes();
        name_z.push(0); // NUL-terminate for the ANSI (PCSTR) API

        // SAFETY: name_z is a valid NUL-terminated buffer for the call's duration.
        let handle = unsafe { OpenFileMappingA(FILE_MAP_READ, 0, name_z.as_ptr()) };
        if handle.is_null() {
            return Err(Error::new(
                ErrorKind::NotFound,
                "OpenFileMappingA: meter section not present (engine writer not up yet?)",
            ));
        }

        // SAFETY: mapping a read-only view of a valid section handle.
        let view = unsafe { MapViewOfFile(handle, FILE_MAP_READ, 0, 0, SEGMENT_BYTES) };
        if view.Value.is_null() {
            let e = Error::last_os_error();
            unsafe { CloseHandle(handle) };
            return Err(e);
        }
        let ptr = view.Value as *const u8;

        // Validate the header magic before trusting the section, like the unix
        // path — except the unix reader RE-INITIALIZES a bad/absent header (it
        // may create the segment), whereas the Windows reader is open-only, so on
        // mismatch it cannot re-init: it degrades to Err/retry. This also covers
        // the race where the writer has created the section (openable) but not yet
        // stored the header — magic reads 0, so we retry next tick.
        // The C++ writer publishes the header with a RELEASE store on nslots
        // (offset 8), AFTER relaxed stores of magic (offset 0) and version
        // (offset 4) — see MeterShm.hpp map(). So the acquire that establishes
        // happens-before over the whole header must be on nslots, not magic: an
        // acquire on magic alone synchronizes with nothing (magic is written
        // relaxed), and a reader could pass the gate while version/nslots are
        // still zero and emit a version=0 frame. Acquire nslots, then validate
        // both fields.
        // SAFETY: the view maps SEGMENT_BYTES (>= 12) at a page-aligned base.
        let nslots = unsafe { (*(ptr.add(8) as *const AtomicU32)).load(Ordering::Acquire) };
        let magic = unsafe { (*(ptr as *const AtomicU32)).load(Ordering::Relaxed) };
        if magic != MAGIC || nslots != NSLOTS as u32 {
            // SAFETY: ptr/handle are exactly what MapViewOfFile/OpenFileMappingA returned.
            unsafe {
                UnmapViewOfFile(MEMORY_MAPPED_VIEW_ADDRESS { Value: ptr as *mut core::ffi::c_void });
                CloseHandle(handle);
            }
            return Err(Error::new(
                ErrorKind::InvalidData,
                "meter section header not ready (magic/nslots mismatch — engine writer not initialized yet?)",
            ));
        }
        Ok(Self { ptr, handle })
    }

    #[inline]
    fn load_u32_acquire(&self, offset: usize) -> u32 {
        debug_assert!(offset % 4 == 0 && offset + 4 <= SEGMENT_BYTES);
        // SAFETY: in-bounds, 4-aligned (page-aligned base + multiple-of-4
        // offset); AtomicU32 view of writer-shared memory.
        unsafe { (*(self.ptr.add(offset) as *const AtomicU32)).load(Ordering::Acquire) }
    }

    #[inline]
    fn load_f32(&self, offset: usize) -> f32 {
        debug_assert!(offset % 4 == 0 && offset + 4 <= SEGMENT_BYTES);
        // SAFETY: in-bounds, 4-aligned; volatile so the compiler re-reads the
        // shared memory every tick.
        unsafe { std::ptr::read_volatile(self.ptr.add(offset) as *const f32) }
    }

    /// Serialize one WS frame (`WS_FRAME_BYTES`, all little-endian):
    /// u32 layout_version, u32 nslots, then per slot u32 frame_counter + 8xf32.
    /// Slot-0 (Moses) frame counter — the engine bumps it every audio block,
    /// so an advancing value means the audio engine is actually running.
    pub fn slot0_counter(&self) -> u32 {
        self.load_u32_acquire(HEADER_BYTES)
    }

    pub fn ws_frame(&self) -> Vec<u8> {
        let mut out = Vec::with_capacity(WS_FRAME_BYTES);
        out.extend_from_slice(&self.load_u32_acquire(4).to_le_bytes()); // header.version
        out.extend_from_slice(&(NSLOTS as u32).to_le_bytes());
        for slot in 0..NSLOTS {
            let base = HEADER_BYTES + slot * SLOT_BYTES;
            // acquire on frame_counter orders the value reads after it
            out.extend_from_slice(&self.load_u32_acquire(base).to_le_bytes());
            for v in 0..SLOT_VALUES {
                out.extend_from_slice(&self.load_f32(base + 8 + 4 * v).to_le_bytes());
            }
        }
        debug_assert_eq!(out.len(), WS_FRAME_BYTES);
        out
    }
}

impl Drop for MeterShm {
    #[cfg(unix)]
    fn drop(&mut self) {
        // SAFETY: ptr/len are exactly what mmap returned.
        unsafe {
            libc::munmap(self.ptr as *mut libc::c_void, SEGMENT_BYTES);
        }
    }

    #[cfg(windows)]
    fn drop(&mut self) {
        use windows_sys::Win32::Foundation::CloseHandle;
        use windows_sys::Win32::System::Memory::{UnmapViewOfFile, MEMORY_MAPPED_VIEW_ADDRESS};
        // SAFETY: ptr/handle are exactly what MapViewOfFile/OpenFileMappingA returned.
        unsafe {
            UnmapViewOfFile(MEMORY_MAPPED_VIEW_ADDRESS { Value: self.ptr as *mut core::ffi::c_void });
            CloseHandle(self.handle);
        }
    }
}

/// Map a POSIX-style segment name ("/nexus-meters") to a Win32 object name,
/// matching `MeterShm.hpp::winObjectName`: a name already containing a
/// backslash is verbatim; otherwise strip one leading '/' and prepend the
/// per-session "Local\\" prefix (no privilege, unlike "Global\\").
#[cfg(windows)]
fn win_object_name(path: &Path) -> String {
    let raw = path.to_string_lossy();
    if raw.contains('\\') {
        return raw.into_owned();
    }
    let stripped = raw.strip_prefix('/').unwrap_or(&raw);
    format!("Local\\{stripped}")
}

// ---- shared state + WS endpoint ----------------------------------------------

/// Lazily-mapped segment shared by all WS clients. Mapping failures are never
/// fatal (the bridge must outlive any metering hiccup); each tick retries.
pub struct Meters {
    path: PathBuf,
    map: Mutex<Option<MeterShm>>,
}

impl Meters {
    pub fn new(path: PathBuf) -> Self {
        Self { path, map: Mutex::new(None) }
    }

    /// Try to map the segment now (logs once); harmless if it fails.
    pub fn try_open(&self) {
        let mut g = self.map.lock().unwrap();
        if g.is_none() {
            match MeterShm::open_or_create(&self.path) {
                Ok(m) => {
                    tracing::info!("meters: mapped {:?}", self.path);
                    *g = Some(m);
                }
                Err(e) => tracing::warn!("meters: cannot map {:?}: {e} (will retry)", self.path),
            }
        }
    }

    /// Read the engine's slot-0 frame counter, mapping lazily. None if unmapped.
    /// Used by the audio-engine healthcheck (counter advancing = audio running).
    pub fn engine_counter(&self) -> Option<u32> {
        self.try_open();
        let g = self.map.lock().unwrap();
        g.as_ref().map(MeterShm::slot0_counter)
    }

    /// One serialized WS frame, or None while the segment can't be mapped.
    fn ws_frame(&self) -> Option<Vec<u8>> {
        let mut g = self.map.lock().unwrap();
        if g.is_none() {
            match MeterShm::open_or_create(&self.path) {
                Ok(m) => {
                    tracing::info!("meters: mapped {:?}", self.path);
                    *g = Some(m);
                }
                Err(e) => {
                    tracing::debug!("meters: cannot map {:?}: {e}", self.path);
                    return None;
                }
            }
        }
        g.as_ref().map(MeterShm::ws_frame)
    }
}

/// GET /ws/meters[?hz=N]: upgrade to a WebSocket and stream binary meter
/// frames at min(requested hz, `NEXUS_METERS_HZ_MAX` cap) — per connection.
/// `revoked` carries session-revocation events from `auth::Auth` (story 7.5 review, AC5).
///
/// The auth gate runs once, at the UPGRADE — which is the whole point of AC4 (nothing per-frame, so
/// meter frames cost what they always cost). The consequence, found in review, is that clearing the
/// session set on a password change only affected *future requests*: an already-open meter socket kept
/// streaming to a client whose session had just been revoked, and that socket is the long-lived
/// majority of the protected surface. Selecting on this receiver is what makes D3's "old sessions must
/// not survive" true for streams as well, still without touching the per-frame path.
pub async fn handle_ws(
    req: Request<Incoming>,
    meters: Arc<Meters>,
    lease: crate::auth::StreamLease,
) -> Response<axum::body::Body> {
    let hz = effective_hz(parse_hz_query(req.uri().query()), hz_cap());
    let (mut parts, _body) = req.into_parts();
    match WebSocketUpgrade::from_request_parts(&mut parts, &()).await {
        Ok(up) => up.on_upgrade(move |ws| stream(ws, meters, hz, lease)).into_response(),
        Err(rej) => rej.into_response(),
    }
}

async fn stream(
    mut ws: WebSocket,
    meters: Arc<Meters>,
    hz: u32,
    mut lease: crate::auth::StreamLease,
) {
    let mut tick = tokio::time::interval(Duration::from_secs_f64(1.0 / hz.max(HZ_MIN) as f64));
    // Drop-on-backpressure: send() awaits the socket (TCP backpressure); a
    // slow client makes us miss ticks, which are skipped — never queued.
    tick.set_missed_tick_behavior(tokio::time::MissedTickBehavior::Skip);
    loop {
        tokio::select! {
            _ = tick.tick() => {
                let Some(frame) = meters.ws_frame() else { continue }; // no segment yet
                if ws.send(Message::Binary(frame)).await.is_err() {
                    break; // client gone
                }
            }
            msg = ws.recv() => {
                match msg {
                    None | Some(Err(_)) | Some(Ok(Message::Close(_))) => break,
                    Some(Ok(_)) => {} // ignore (axum answers pings itself)
                }
            }
            // The session this socket was opened with is gone (AC5): the password changed, this
            // session logged out, or its TTL ran out. Either way the client must reconnect and
            // re-auth. With no password configured the lease never ends.
            _ = lease.ended() => break,
        }
    }
    // dropping `ws` completes the close handshake if still open
}

// ---- tests --------------------------------------------------------------------

#[cfg(test)]
mod tests {
    use super::*;
    #[cfg(unix)]
    use std::os::unix::fs::FileExt;

    // hz_resolution + layout_parity_matches_cpp_header are platform-agnostic and
    // compile everywhere; the file-backed tests below exercise the unix reader
    // (open_or_create over a real file), so they are #[cfg(unix)] — that lets the
    // cross-language parity guard compile under a Windows `cargo test` target too.
    #[cfg(unix)]
    fn temp_segment(tag: &str) -> PathBuf {
        std::env::temp_dir().join(format!("nexus-meters-test-{tag}-{}", std::process::id()))
    }

    #[test]
    fn hz_resolution() {
        // requested below cap -> requested
        assert_eq!(effective_hz(Some(10), 30), 10);
        // requested at cap -> cap
        assert_eq!(effective_hz(Some(30), 30), 30);
        // requested above cap -> capped
        assert_eq!(effective_hz(Some(60), 30), 30);
        // absent -> cap
        assert_eq!(effective_hz(None, 30), 30);
        // invalid (0) -> cap
        assert_eq!(effective_hz(Some(0), 30), 30);
        // works against a non-default cap too
        assert_eq!(effective_hz(Some(45), 60), 45);

        // query parsing: absent/invalid -> None (-> cap via effective_hz)
        assert_eq!(parse_hz_query(None), None);
        assert_eq!(parse_hz_query(Some("")), None);
        assert_eq!(parse_hz_query(Some("hz=15")), Some(15));
        assert_eq!(parse_hz_query(Some("foo=1&hz=20")), Some(20));
        assert_eq!(parse_hz_query(Some("hz=abc")), None);
        assert_eq!(parse_hz_query(Some("hz=-5")), None);
        assert_eq!(parse_hz_query(Some("rate=10")), None);
    }

    #[test]
    fn layout_parity_matches_cpp_header() {
        // Cross-language guard (story 7.2): these are the exact values
        // native-preamp/dsp/MeterShm.hpp fixes with static_assert. The contract
        // is hand-duplicated per the project rule; if the C++ header changes the
        // layout, THIS test must change in lockstep. It is what would have caught
        // the pre-7.2 v1/v2 version skew (Rust said 1 while C++ shipped 2).
        assert_eq!(MAGIC, 0x4E58_4D54, "kMagic 'NXMT'");
        assert_eq!(LAYOUT_VERSION, 2, "kVersion");
        assert_eq!(NSLOTS, 32, "kNumSlots");
        assert_eq!(SLOT_VALUES, 8, "kSlotValues");
        assert_eq!(SEGMENT_BYTES, 4096, "kSegmentSize");
        assert_eq!(HEADER_BYTES, 64, "sizeof(Header)");
        assert_eq!(SLOT_BYTES, 64, "sizeof(Slot)");
        // frame_counter@0, flags@4, values@8 within a slot; WS frame excludes flags.
        assert_eq!(WS_FRAME_BYTES, 8 + NSLOTS * (4 + SLOT_VALUES * 4), "1160 B WS frame");
        assert_eq!(WS_FRAME_BYTES, 1160);
    }

    #[cfg(unix)]
    #[test]
    fn creates_segment_with_header() {
        let p = temp_segment("create");
        let _ = std::fs::remove_file(&p);
        let m = MeterShm::open_or_create(&p).expect("create+map");
        let bytes = std::fs::read(&p).unwrap();
        assert_eq!(bytes.len(), SEGMENT_BYTES);
        assert_eq!(u32::from_le_bytes(bytes[0..4].try_into().unwrap()), MAGIC);
        assert_eq!(u32::from_le_bytes(bytes[4..8].try_into().unwrap()), LAYOUT_VERSION);
        assert_eq!(u32::from_le_bytes(bytes[8..12].try_into().unwrap()), NSLOTS as u32);
        // the rest is zeroed (no slot ever written)
        assert!(bytes[HEADER_BYTES..].iter().all(|&b| b == 0));
        drop(m);
        let _ = std::fs::remove_file(&p);
    }

    /// Write a slot into the *file* (MAP_SHARED sees page-cache writes) without
    /// truncating it (truncate under an mmap is a SIGBUS).
    #[cfg(unix)]
    fn write_slot(p: &Path, slot: usize, frame_counter: u32, values: [f32; 8]) {
        let f = std::fs::OpenOptions::new().write(true).open(p).unwrap();
        let mut buf = [0u8; SLOT_BYTES];
        buf[0..4].copy_from_slice(&frame_counter.to_le_bytes());
        buf[4..8].copy_from_slice(&1u32.to_le_bytes()); // claimed
        for (i, v) in values.iter().enumerate() {
            buf[8 + 4 * i..12 + 4 * i].copy_from_slice(&v.to_le_bytes());
        }
        f.write_all_at(&buf, (HEADER_BYTES + slot * SLOT_BYTES) as u64).unwrap();
    }

    #[cfg(unix)]
    #[test]
    fn ws_frame_layout_v2() {
        let p = temp_segment("frame");
        let _ = std::fs::remove_file(&p);
        let m = MeterShm::open_or_create(&p).expect("create+map");

        let v0 = [0.5f32, -0.25, 0.0, 0.0, 0.0, 0.0, 0.0, 1.0];
        let v31 = [1.5f32, 2.5, 3.5, 4.5, 5.5, 6.5, 7.5, 8.5];
        write_slot(&p, 0, 7, v0);
        write_slot(&p, 31, 0xDEAD_BEEF, v31);

        let frame = m.ws_frame();
        assert_eq!(frame.len(), WS_FRAME_BYTES);
        assert_eq!(frame.len(), 1160);

        // prologue: layout_version, nslots
        assert_eq!(&frame[0..4], &LAYOUT_VERSION.to_le_bytes());
        assert_eq!(&frame[4..8], &(NSLOTS as u32).to_le_bytes());

        let slot_at = |i: usize| 8 + i * (4 + SLOT_VALUES * 4);

        // slot 0
        let s = slot_at(0);
        assert_eq!(&frame[s..s + 4], &7u32.to_le_bytes());
        for (i, v) in v0.iter().enumerate() {
            let o = s + 4 + 4 * i;
            assert_eq!(f32::from_le_bytes(frame[o..o + 4].try_into().unwrap()), *v);
        }

        // an untouched slot is all zeros (frame_counter 0 = never written)
        let s = slot_at(13);
        assert!(frame[s..s + 36].iter().all(|&b| b == 0));

        // slot 31 (last) — and nothing follows it
        let s = slot_at(31);
        assert_eq!(&frame[s..s + 4], &0xDEAD_BEEFu32.to_le_bytes());
        for (i, v) in v31.iter().enumerate() {
            let o = s + 4 + 4 * i;
            assert_eq!(f32::from_le_bytes(frame[o..o + 4].try_into().unwrap()), *v);
        }
        assert_eq!(s + 36, frame.len());

        drop(m);
        let _ = std::fs::remove_file(&p);
    }

    #[cfg(unix)]
    #[test]
    fn keeps_existing_header_and_data() {
        let p = temp_segment("reopen");
        let _ = std::fs::remove_file(&p);
        // first opener creates...
        let m1 = MeterShm::open_or_create(&p).expect("create");
        write_slot(&p, 3, 42, [9.0; 8]);
        drop(m1);
        // ...second opener must not re-init anything
        let m2 = MeterShm::open_or_create(&p).expect("reopen");
        let frame = m2.ws_frame();
        let s = 8 + 3 * 36;
        assert_eq!(&frame[s..s + 4], &42u32.to_le_bytes());
        assert_eq!(f32::from_le_bytes(frame[s + 4..s + 8].try_into().unwrap()), 9.0);
        drop(m2);
        let _ = std::fs::remove_file(&p);
    }
}
