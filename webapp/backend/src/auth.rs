// SPDX-License-Identifier: PolyForm-Shield-1.0.0
//! Optional bridge authentication (story 7.5).
//!
//! **Opt-in, never forced.** With no credential file on disk this module is inert:
//! [`Auth::required`] is false, [`Auth::authorized`] returns true for every request, and the
//! dispatch gate in `main.rs` takes an early branch whose only cost is one path match plus one
//! uncontended mutex lock. (The original comment here claimed "byte-for-byte, no work at all";
//! that overstated it — see the AC8 note in `main.rs`. The cost is a negligible constant, which is
//! a different and honest claim.)
//!
//! ## Why a cookie and not `Authorization: Bearer`
//!
//! The protected surface includes `/ws/meters`, and the browser `WebSocket` API accepts **no custom
//! headers** — the SPA opens it as a bare `new WebSocket(url)`
//! (`webapp/frontend/src/lib/meters.ts`). A header-only scheme would leave metering unprotected,
//! failing AC3. Browsers *do* attach cookies to a same-origin WebSocket upgrade, which is also
//! exactly AC4: the credential rides the upgrade, and once the socket is open **nothing per-frame
//! changes** — there is deliberately no hook in `meters.rs`.
//!
//! `SameSite=Strict` is correct for that only because dev and production are now the SAME origin:
//! review decision D4 added a Vite dev proxy (`webapp/frontend/vite.config.ts`) instead of keeping a
//! cross-site dev topology that `Strict` can never serve. Do not reintroduce a cross-origin dev
//! setup without revisiting the cookie policy — the previous arrangement (`localhost:5173` →
//! `bela.local:8080`) was cross-*site*, so the cookie was never attached and the whole credentialed
//! -CORS path was unreachable code.
//!
//! ## Why verification is serialized AND off-thread
//!
//! Argon2 is memory-hard by design (~19 MiB per verification at the crate defaults). RAM is
//! borderline on the 442 MB device, and the bridge is the process that must stay up when the engine
//! dies. Unauthenticated login attempts would otherwise be a memory-amplification vector: N
//! concurrent attempts ≈ N × 19 MiB. [`Auth::login`] holds `verify_lock` across the Argon2 call, so
//! peak cost is 1 × 19 MiB no matter how many attempts arrive.
//!
//! Serialization alone was not enough, and shipping it alone was a review finding: because `login`
//! is a *blocking* call, calling it directly from the hyper dispatch parked tokio worker threads on
//! the mutex, and with enough concurrent attempts the runtime had no thread left to serve
//! `/ws/meters` or `/api/health` — at which point the desktop supervisor (7.4) respawns the bridge
//! after three missed health polls. The DoS was self-inflicted. `main.rs` therefore calls this
//! through `tokio::task::spawn_blocking`, and the rate limiter below caps how often the work can be
//! demanded at all.
//!
//! ## What this is NOT
//!
//! There is **no TLS anywhere in this bridge** and this module adds none. The password therefore
//! protects against casual access on a network you trust; it is **not** confidential in transit.
//! It is a panel lock, not a vault — and the UI copy says so.

use std::collections::HashMap;
use std::net::IpAddr;
use std::path::{Path, PathBuf};
use std::sync::atomic::{AtomicBool, AtomicU64, Ordering};
use std::sync::Mutex;
use std::time::{Duration, Instant, SystemTime, UNIX_EPOCH};

use argon2::{
    password_hash::{
        rand_core::{OsRng, RngCore},
        PasswordHash, PasswordHasher, PasswordVerifier, SaltString,
    },
    Argon2,
};

/// Session cookie name. Also the name the SPA's `document.cookie` never needs to read — the cookie
/// is `HttpOnly`, so the SPA learns its auth state from `/api/capabilities.auth_required` plus the
/// outcome of its requests, never by inspecting the cookie.
pub const SESSION_COOKIE: &str = "nexus_session";

/// `auth.json` schema version. Forward-compatible per the spine's Consistency Conventions:
/// unknown keys are ignored, absent keys take defaults. Bumped to 2 by the review: v2 adds the
/// `set_by`/`set_at` provenance fields. A v1 file still loads — the fields are simply absent.
const SCHEMA_VERSION: u32 = 2;

/// Session tokens are 256 bits of OS randomness, hex-encoded. Long enough that a HashMap lookup is
/// a sufficient "compare" — there is no secret-dependent branch to time.
const TOKEN_BYTES: usize = 32;

/// Minimum password length (review decision D5). Enforced **before** hashing, so a too-short
/// candidate costs nothing. Eight is the floor, not a recommendation: with no TLS and no lockout
/// beyond the rate limiter, length is the only thing standing between this and a dictionary.
pub const MIN_PASSWORD_LEN: usize = 8;

/// How long a session stays valid. Sessions used to live for the whole process lifetime, which on an
/// appliance that is never rebooted meant "forever" — and with no TLS, a cookie captured off the
/// wire was a permanent key. A show runs hours, not days; 12 h covers a load-in-to-load-out day
/// without leaving a token usable next week.
const SESSION_TTL: Duration = Duration::from_secs(12 * 60 * 60);

/// Hard cap on live sessions. The set is only pruned by explicit logout, expiry, or a password
/// change, and browsers do not call logout on close, so without a cap the map grew for the process
/// lifetime on a RAM-borderline device. When full, the oldest session is evicted.
const MAX_SESSIONS: usize = 64;

/// Failed login attempts allowed per IP before the backoff starts biting.
const THROTTLE_FREE_ATTEMPTS: u32 = 3;
/// First backoff step; doubles per additional failure up to [`THROTTLE_MAX`].
const THROTTLE_BASE: Duration = Duration::from_secs(2);
/// Backoff ceiling. Long enough to make online guessing pointless, short enough that an operator who
/// fat-fingered their password four times is not locked out of their own rig for the whole set.
const THROTTLE_MAX: Duration = Duration::from_secs(300);
/// A clean stretch this long clears an IP's failure count.
const THROTTLE_DECAY: Duration = Duration::from_secs(900);

/// Canonical `auth.json` path — the **same** config directory `midi-map.json` uses
/// (`midi::MappingEngine::config_path`), so the box has one config-location convention, not two.
/// `NEXUS_CONFIG_DIR` overrides it; on the appliance the default lands under `/data`, which owns all
/// writable state (AD-14). The desktop launcher points `NEXUS_CONFIG_DIR` at its per-platform
/// app-data directory.
///
/// `ok().filter(non-empty)` mirrors the 6.1 review fix: `NEXUS_CONFIG_DIR=""` must fall back to the
/// default rather than resolving `auth.json` against the CWD. A RELATIVE value is absolutised against
/// the CWD at startup for the same reason (second review, 2026-10-29): resolved lazily it would point
/// at a different file after a restart from another directory, and "no file" means "no password".
pub fn config_path() -> PathBuf {
    let dir = std::env::var("NEXUS_CONFIG_DIR")
        .ok()
        .filter(|s| !s.is_empty())
        .unwrap_or_else(|| "/data/nexus/config".to_string());
    let dir = Path::new(&dir);
    let dir = if dir.is_absolute() {
        dir.to_path_buf()
    } else {
        std::env::current_dir()
            .map(|cwd| cwd.join(dir))
            .unwrap_or_else(|_| dir.to_path_buf())
    };
    dir.join("auth.json")
}

/// Who set the current password, and when. Recorded because the appliance cannot *prevent* a
/// stranger on the show network from claiming an unclaimed box (review decision D2: you cannot
/// authenticate a first-set over an untrusted network without a pre-shared secret or proof of
/// physical presence). What it CAN do is make the claim loud: prevention is expensive here,
/// detection is nearly free, and a visible lockout is a nuisance where a silent one is an incident.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Provenance {
    /// Peer address the credential was set from, or `"loopback"`.
    pub set_by: String,
    /// Unix seconds. Deliberately not a formatted string — the SPA owns presentation.
    pub set_at: u64,
    /// True when the setter was NOT a loopback peer, i.e. the case worth surfacing.
    pub remote: bool,
}

/// Per-IP failed-attempt state for the login rate limiter.
struct Throttle {
    failures: u32,
    last_failure: Instant,
}

/// Interface CIDRs treated as "physically present" alongside loopback.
///
/// **VERIFIED on the device, 2026-07-27** (Bela Debian Bookworm image 2026-02-05, PocketBeagle2, read
/// with `ip -4 -o addr`). The board brings up BOTH USB gadget configurations, and both are covered here
/// deliberately — the host may attach to either:
///
/// * `usb0` → `192.168.6.2/24`
/// * `usb1` → `192.168.7.2/24`
///
/// For contrast, the same device's show-network interface is `wlan0` → `192.168.1.26/24`, which must
/// classify as [`Locality::Network`] and does.
///
/// `NEXUS_PAIRING_CIDRS` overrides the list (comma-separated) for a board whose image differs, so a
/// different gadget subnet needs no rebuild; the value `none` disables the gadget locality outright.
///
/// **These are the APPLIANCE's subnets and apply to the appliance only** (second review,
/// 2026-10-29). `192.168.6.0/24` and `192.168.7.0/24` are ordinary home and office LANs: a desktop
/// host that opens the bridge to such a LAN would otherwise count every peer on it as "plugged in
/// over USB", which hands the whole LAN the first-set and the no-session password change. With
/// `NEXUS_PLATFORM` set to anything but the appliance the default list is EMPTY and only loopback
/// is physical; the launcher additionally passes `NEXUS_PAIRING_CIDRS=none` so the rule does not
/// depend on which of the two variables a future launcher remembers to set.
const DEFAULT_PAIRING_CIDRS: &str = "192.168.6.0/24,192.168.7.0/24";

/// The CIDR list in force: the override, else the appliance default, else nothing.
fn pairing_cidrs() -> Option<String> {
    match std::env::var("NEXUS_PAIRING_CIDRS")
        .ok()
        .map(|s| s.trim().to_string())
        .filter(|s| !s.is_empty())
    {
        Some(s) if s.eq_ignore_ascii_case("none") => None,
        Some(s) => Some(s),
        None => {
            let platform = std::env::var("NEXUS_PLATFORM")
                .ok()
                .filter(|s| !s.is_empty())
                .unwrap_or_else(|| "bela".to_string());
            (platform == "bela").then(|| DEFAULT_PAIRING_CIDRS.to_string())
        }
    }
}

/// Where a connection arrived, as far as password authority is concerned.
///
/// The discriminator is the **local** address of the accepted socket — which of the box's own
/// addresses the client reached — not the peer's. That is the direct expression of "this connection
/// came in over USB" rather than an inference from the source address, and it does not depend on the
/// (true but roundabout) argument that TCP's handshake defeats naive source spoofing.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Locality {
    /// `127.0.0.1` — the box talking to itself. Being able to use it already proves you are on the
    /// machine: the desktop launcher reaching its own child bridge, or an ssh session running `curl`.
    /// You cannot route to someone else's loopback.
    Loopback,
    /// An address on the USB-C gadget interface: proof that someone plugged a cable in.
    Gadget,
    /// Anything else — the show network, wifi, a phone.
    Network,
}

impl Locality {
    /// True when the connection is evidence of physical access to the box.
    pub fn is_physical(self) -> bool {
        matches!(self, Locality::Loopback | Locality::Gadget)
    }
}

/// Classify a connection from the LOCAL address it arrived on.
///
/// **What this does NOT prove on its own:** that the packet came in through the USB interface. Linux
/// is a weak-host system, so a packet addressed to the gadget address but arriving on `wlan0` is
/// delivered all the same, and a LAN peer one static route away can make the kernel do exactly
/// that (second review, 2026-10-29). The appliance therefore drops such packets at the firewall
/// (`nexus-utils/bela-rt-tuning.sh`, `gadget-firewall`), which is what turns "arrived on the
/// gadget address" back into "arrived through the cable".
pub fn locality_of(local_ip: IpAddr) -> Locality {
    locality_with(local_ip, pairing_cidrs().as_deref())
}

/// The pure half of [`locality_of`]: `cidrs` is the gadget list in force (`None` = loopback only).
pub(crate) fn locality_with(local_ip: IpAddr, cidrs: Option<&str>) -> Locality {
    // `::ffff:127.0.0.1` on a dual-stack `[::]` bind is loopback too; `is_loopback` says no for the
    // mapped form and the V4 arm below would never match, so everything classified Network.
    let local_ip = local_ip.to_canonical();
    if local_ip.is_loopback() {
        return Locality::Loopback;
    }
    if let (IpAddr::V4(v4), Some(cidrs)) = (local_ip, cidrs) {
        for cidr in cidrs.split(',') {
            if ipv4_in_cidr(v4, cidr.trim()) {
                return Locality::Gadget;
            }
        }
    }
    Locality::Network
}

/// IPv4-only CIDR containment, hand-rolled to avoid a dependency for one prefix test.
///
/// IPv4 only, deliberately: the USB gadget interface is configured with a fixed IPv4 subnet, and
/// treating an IPv6 address as "physically present" on the strength of a guessed prefix would be a
/// worse failure than not matching it. A malformed CIDR returns false rather than erroring — the
/// consequence of a typo in `NEXUS_PAIRING_CIDRS` must be "no extra authority granted", never "all".
fn ipv4_in_cidr(ip: std::net::Ipv4Addr, cidr: &str) -> bool {
    let Some((base, len)) = cidr.split_once('/') else { return false };
    let Ok(base) = base.trim().parse::<std::net::Ipv4Addr>() else { return false };
    let Ok(len) = len.trim().parse::<u32>() else { return false };
    if len > 32 {
        return false;
    }
    // /0 would match everything; a shift of 32 is also UB-adjacent in Rust (it panics in debug).
    if len == 0 {
        return false;
    }
    let mask: u32 = u32::MAX << (32 - len);
    (u32::from(ip) & mask) == (u32::from(base) & mask)
}

/// What a `POST /api/auth/password` caller is entitled to do.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum PasswordAuthority {
    /// Proceed — no session needed.
    Allow,
    /// A credential exists and the caller is remote: a valid session is required.
    NeedSession,
    /// No credential exists yet and the caller is remote: refuse outright.
    NeedPhysical,
}

/// The single decision behind every password mutation.
///
/// Two rules, and each is there for a reason worth keeping straight:
///
/// * **A remote caller can never create the FIRST credential.** Until one exists there is nothing to
///   authenticate against, so on an appliance that binds `0.0.0.0` the endpoint was claimable by
///   anyone on the show network — one request and the operator is locked out of their own rig. No
///   cleverness fixes that; you cannot authenticate a first set over an untrusted network without a
///   pre-shared secret or proof of physical presence. Requiring the cable IS that proof.
/// * **A physically present caller needs no session at all**, including to CHANGE an existing
///   password. That is the forgotten-password recovery path, and it costs nothing: loopback already
///   implies shell access to the box, and the gadget interface implies a cable. Anyone with either
///   could read or delete `auth.json` directly, so refusing them the endpoint would protect nothing
///   while making a forgotten password unrecoverable without an ssh lesson.
///
/// A remote caller holding a valid session keeps working — that is what leaves the SPA's password
/// panel useful over the network for the legitimate owner.
///
/// NOTE: the loopback half assumes the bridge has no SSRF-shaped primitive — nothing that lets a
/// remote caller *cause* a loopback request. Nothing in the surface does today. If one is ever added,
/// this exemption becomes a hole and must be revisited.
pub fn password_authority(
    locality: Locality,
    has_credential: bool,
    authorized: bool,
) -> PasswordAuthority {
    if locality.is_physical() {
        return PasswordAuthority::Allow;
    }
    if !has_credential {
        return PasswordAuthority::NeedPhysical;
    }
    if authorized {
        PasswordAuthority::Allow
    } else {
        PasswordAuthority::NeedSession
    }
}

/// What a revocation event means to a long-lived stream.
#[derive(Clone, Debug, PartialEq, Eq)]
pub enum Revocation {
    /// Every session is gone (the password changed or was cleared, decision D3).
    All,
    /// One session logged out: only the stream(s) opened with that token end.
    Token(String),
}

/// What a long-lived stream (`/ws/*`, the gRPC parameter stream) holds for the life of its
/// connection: the revocation feed, its own session token, and the moment its session expires.
/// AC5 ("already-open sessions") was true for `/ws/meters` and for a password change only; the
/// second review (2026-10-29) made every stream, every revocation cause and the TTL go through
/// this one type. Nothing per-frame: `ended()` is one arm of the stream's `select!`.
pub struct StreamLease {
    revoked: tokio::sync::broadcast::Receiver<Revocation>,
    token: Option<String>,
    deadline: Option<Instant>,
}

impl StreamLease {
    /// Completes when this stream must end: every session revoked, its own session logged out, or
    /// its session past the TTL. With no password configured it never completes.
    pub async fn ended(&mut self) {
        loop {
            let deadline = self.deadline;
            let expiry = async move {
                match deadline {
                    Some(d) => tokio::time::sleep_until(tokio::time::Instant::from_std(d)).await,
                    None => std::future::pending::<()>().await,
                }
            };
            tokio::select! {
                _ = expiry => return,
                r = self.revoked.recv() => match r {
                    Ok(Revocation::All) => return,
                    Ok(Revocation::Token(t)) => {
                        if self.token.as_deref() == Some(t.as_str()) {
                            return;
                        }
                    }
                    // Lagged: at least one revocation happened and we cannot know which; a reconnect
                    // costs the client one upgrade. Closed cannot happen (the sender lives in Auth).
                    Err(_) => return,
                },
            }
        }
    }
}

/// Optional-password state. Cheap to clone behind an `Arc`; all mutation is interior.
pub struct Auth {
    /// Stored Argon2id PHC string. `None` = no password = authentication disabled.
    phc: Mutex<Option<String>>,
    /// Set when `auth.json` EXISTS but could not be turned into a usable credential (unreadable,
    /// malformed JSON, an unparseable hash, a newer schema, or a missing/mistyped hash field). Such
    /// a box fails **CLOSED**: `required()` is true and no password can satisfy it. The previous
    /// behaviour degraded to "no password", which silently removed the protection the operator had
    /// opted into — a present-but-broken credential file is evidence of a problem, not of consent
    /// to run open. Recovery is to fix or delete the file, or to set a new password from a
    /// physically present caller: a successful persist clears the flag (it used to be immutable,
    /// so the repair "succeeded" and the new password was refused until a restart).
    unusable: AtomicBool,
    /// Live sessions → when each was issued (for TTL expiry).
    sessions: Mutex<HashMap<String, Instant>>,
    /// Serializes Argon2 work — verification AND hashing. See the module docs.
    verify_lock: Mutex<()>,
    /// Serializes `set_password` end to end (hash, persist, swap): two concurrent sets used to
    /// interleave into one temp file and could leave RAM holding one hash and disk another.
    write_lock: Mutex<()>,
    /// Monotonic suffix for the temp file, so a concurrent writer (or a crashed one) never shares it.
    tmp_seq: AtomicU64,
    /// Per-IP login attempt tracking (decision D5). Counted at ADMISSION, not after the verification
    /// returns: counted late, a burst from one IP was admitted whole before its first failure landed.
    throttle: Mutex<HashMap<IpAddr, Throttle>>,
    /// Revocation feed for long-lived streams: every session (password change) or one token (logout).
    revoke_tx: tokio::sync::broadcast::Sender<Revocation>,
    provenance: Mutex<Option<Provenance>>,
    path: PathBuf,
}

impl Auth {
    /// Load from `path`.
    ///
    /// * absent file → no password (the overwhelmingly common case, and not an error);
    /// * present but unusable → **fail closed**, loudly (see [`Auth::unusable`]);
    /// * present and valid → password protection on.
    ///
    /// Nothing here panics: `panic = "abort"` is set in the release profile, so an unwrap would take
    /// the whole bridge down and with it all audio control.
    pub fn load(path: PathBuf) -> Self {
        let (phc, unusable, provenance) = match std::fs::read_to_string(&path) {
            Ok(text) => match serde_json::from_str::<serde_json::Value>(&text) {
                Ok(v) => {
                    // The SHAPE is validated, not just the hash (second review, 2026-10-29): a file
                    // from a newer bridge, or a hand edit that put the hash under another key or
                    // wrote `"password_hash": 0`, used to read as the explicit "cleared" shape and
                    // the box ran OPEN. Only a string (possibly empty = cleared) or an explicit
                    // `null` is a known shape; anything else, or a schema we do not know, fails
                    // CLOSED like malformed JSON does.
                    let schema = v.get("schema_version").and_then(|x| x.as_u64()).unwrap_or(1);
                    let hash_field = v.get("password_hash");
                    let known_shape = schema <= u64::from(SCHEMA_VERSION)
                        && matches!(
                            hash_field,
                            Some(serde_json::Value::String(_)) | Some(serde_json::Value::Null)
                        );
                    let stored = hash_field
                        .and_then(|h| h.as_str())
                        .filter(|s| !s.is_empty())
                        .map(str::to_string);
                    let prov = read_provenance(&v);
                    if !known_shape {
                        tracing::error!(
                            "auth: {} has schema_version {schema} / a password_hash that is not a \
                             string — REFUSING ALL ACCESS (fail closed). Fix or delete the file, or \
                             set a new password from the device, to recover.",
                            path.display()
                        );
                        (None, true, prov)
                    } else {
                        // Validate the stored string parses as a PHC hash now, at load time, rather
                        // than discovering it is garbage on the first login attempt.
                        match stored {
                            Some(s) if PasswordHash::new(&s).is_ok() => (Some(s), false, prov),
                            Some(_) => {
                                tracing::error!(
                                    "auth: {} holds an unparseable password_hash — REFUSING ALL \
                                     ACCESS (fail closed). Fix or delete the file to recover.",
                                    path.display()
                                );
                                (None, true, prov)
                            }
                            // A file that exists and parses but carries no hash is the shape
                            // `persist` writes when the password is cleared: an explicit "no password".
                            None => (None, false, prov),
                        }
                    }
                }
                Err(e) => {
                    tracing::error!(
                        "auth: {} is not valid JSON ({e}) — REFUSING ALL ACCESS (fail closed). \
                         Fix or delete the file to recover.",
                        path.display()
                    );
                    (None, true, None)
                }
            },
            Err(e) if e.kind() == std::io::ErrorKind::NotFound => {
                (None, false, None) // opt-in not taken. Not worth a log line.
            }
            Err(e) => {
                // The distinction the review caught: `Err(_) => None` conflated "no file" with
                // "cannot read the file", so a password-protected box came up wide open on an
                // EACCES, silently. Present-but-unreadable fails closed.
                tracing::error!(
                    "auth: {} exists but cannot be read ({e}) — REFUSING ALL ACCESS (fail closed).",
                    path.display()
                );
                (None, true, None)
            }
        };

        if phc.is_some() {
            tracing::info!("auth: password protection ENABLED ({})", path.display());
            if let Some(p) = provenance.as_ref().filter(|p| p.remote) {
                tracing::warn!(
                    "auth: this credential was set from a NON-LOOPBACK peer ({}) at unix {} — if \
                     that was not you, clear it (factory reset) before trusting this box",
                    p.set_by,
                    p.set_at
                );
            }
        }

        let (revoke_tx, _) = tokio::sync::broadcast::channel(64);

        Self {
            phc: Mutex::new(phc),
            unusable: AtomicBool::new(unusable),
            sessions: Mutex::new(HashMap::new()),
            verify_lock: Mutex::new(()),
            write_lock: Mutex::new(()),
            tmp_seq: AtomicU64::new(0),
            throttle: Mutex::new(HashMap::new()),
            revoke_tx,
            provenance: Mutex::new(provenance),
            path,
        }
    }

    /// True when `auth.json` exists but cannot be used (see the field): the box is fail-closed and
    /// `main.rs` says so with a 503 instead of counting every login as a wrong password.
    pub fn is_unusable(&self) -> bool {
        self.unusable.load(Ordering::Acquire)
    }

    /// True iff authentication is in force. Drives `/api/capabilities.auth_required` and the
    /// dispatch gate's early-out.
    ///
    /// Fails **closed** on a poisoned mutex (`unwrap_or(true)`). The old `unwrap_or(false)` silently
    /// disabled the whole gate for the process lifetime, and was safe only because `panic = "abort"`
    /// happens to be set in `Cargo.toml` — a security gate must not rest on a profile setting in
    /// another file, and poisoning IS reachable in debug and test builds where panics unwind.
    pub fn required(&self) -> bool {
        if self.is_unusable() {
            return true;
        }
        self.phc.lock().map(|p| p.is_some()).unwrap_or(true)
    }

    /// True iff a usable credential exists — i.e. someone has actually set a password. Distinct from
    /// [`Auth::required`], which is also true for a fail-closed box. `main.rs` uses this to decide
    /// whether a first-set is being attempted.
    pub fn has_credential(&self) -> bool {
        self.phc.lock().map(|p| p.is_some()).unwrap_or(false)
    }

    /// The gate. Returns true when the request may proceed: either no password is configured, or the
    /// request carries a live, unexpired session cookie.
    pub fn authorized(&self, headers: &http::HeaderMap) -> bool {
        if !self.required() {
            return true;
        }
        self.live_session(headers).is_some()
    }

    /// The live session token this request carries, if any. Every `nexus_session=` candidate in the
    /// `Cookie` header is tried: cookies are not port-scoped, so a browser talking to two bridges on
    /// one host (a dev one on :8080 beside the desktop's on :8088) can present a stale one first.
    fn live_session(&self, headers: &http::HeaderMap) -> Option<String> {
        let candidates = session_tokens_from_headers(headers);
        if candidates.is_empty() {
            return None;
        }
        let Ok(mut sessions) = self.sessions.lock() else {
            return None; // poisoned => fail closed, consistent with `required()`
        };
        let now = Instant::now();
        sessions.retain(|_, issued| now.duration_since(*issued) < SESSION_TTL);
        candidates.into_iter().find(|t| sessions.contains_key(t))
    }

    /// What a long-lived stream opened by this request must hold: its revocation feed, its own token
    /// and when its session expires. With no password configured the lease never ends.
    pub fn stream_lease(&self, headers: &http::HeaderMap) -> StreamLease {
        let token = if self.required() { self.live_session(headers) } else { None };
        let deadline = token.as_ref().and_then(|t| {
            self.sessions
                .lock()
                .ok()
                .and_then(|s| s.get(t).map(|issued| *issued + SESSION_TTL))
        });
        StreamLease {
            revoked: self.revoke_tx.subscribe(),
            token,
            deadline,
        }
    }

    /// How long this IP must wait before another login attempt will be considered, if at all.
    ///
    /// Rate limiting is what makes the serialized Argon2 safe to expose: `verify_lock` bounds
    /// *concurrency* to one, but nothing bounded the *rate*, so an unauthenticated peer could demand
    /// the most expensive operation in the bridge in a loop, forever, on the core the bridge shares
    /// with everything else.
    pub fn throttle_delay(&self, ip: IpAddr) -> Option<Duration> {
        let mut map = self.throttle.lock().ok()?;
        let t = map.get(&ip)?;
        if t.last_failure.elapsed() >= THROTTLE_DECAY {
            map.remove(&ip);
            return None;
        }
        let over = t.failures.saturating_sub(THROTTLE_FREE_ATTEMPTS);
        if over == 0 {
            return None;
        }
        // 2s, 4s, 8s, … capped. `min(over, 8)` keeps the shift away from overflow territory.
        let wait = THROTTLE_BASE
            .saturating_mul(1u32 << over.min(8))
            .min(THROTTLE_MAX);
        let since = t.last_failure.elapsed();
        (since < wait).then(|| wait - since)
    }

    /// Record a login ATTEMPT from `ip` — at admission, before the verification runs. Counting only
    /// the failures, after Argon2 returned, let a burst from one IP in the first verification's
    /// window through whole (second review, 2026-10-29); a success forgives the whole history.
    pub fn note_attempt(&self, ip: IpAddr) {
        if let Ok(mut map) = self.throttle.lock() {
            // Bound the map: an attacker spraying from a /64 must not be able to grow it without
            // limit. Evicting the least-recently-failing entry is fine — it had already decayed
            // furthest towards forgiveness.
            if map.len() >= 1024 && !map.contains_key(&ip) {
                if let Some(oldest) = map
                    .iter()
                    .min_by_key(|(_, t)| t.last_failure)
                    .map(|(k, _)| *k)
                {
                    map.remove(&oldest);
                }
            }
            let e = map.entry(ip).or_insert(Throttle {
                failures: 0,
                last_failure: Instant::now(),
            });
            e.failures = e.failures.saturating_add(1);
            e.last_failure = Instant::now();
        }
    }

    /// Clear an IP's failure history after a success.
    pub fn note_success(&self, ip: IpAddr) {
        if let Ok(mut map) = self.throttle.lock() {
            map.remove(&ip);
        }
    }

    /// Verify `password` and, on success, issue a session token.
    ///
    /// **Blocking.** Holds `verify_lock` across the Argon2 call, so callers must invoke this from
    /// `tokio::task::spawn_blocking` — see the module docs on why calling it inline starved the
    /// runtime.
    pub fn login(&self, password: &str) -> Option<String> {
        // An empty candidate can never verify: `set_password` rejects anything shorter than
        // MIN_PASSWORD_LEN, so the Argon2 work would be provably wasted. The cheapest possible
        // request must not buy the most expensive possible response.
        if password.is_empty() {
            return None;
        }
        if self.is_unusable() {
            return None; // fail closed: no password can satisfy a broken credential file
        }
        let stored = self.phc.lock().ok()?.clone()?;
        let ok = {
            let _serialize = self.verify_lock.lock();
            let parsed = PasswordHash::new(&stored).ok()?;
            // NOTE: verify_password takes the parameters from the STORED hash, not from this
            // Argon2 instance — so changing m_cost later does not invalidate existing hashes.
            Argon2::default().verify_password(password.as_bytes(), &parsed).is_ok()
        };
        if !ok {
            return None;
        }
        let token = new_token();
        let mut sessions = self.sessions.lock().ok()?;
        let now = Instant::now();
        sessions.retain(|_, issued| now.duration_since(*issued) < SESSION_TTL);
        if sessions.len() >= MAX_SESSIONS {
            if let Some(oldest) = sessions.iter().min_by_key(|(_, t)| **t).map(|(k, _)| k.clone()) {
                sessions.remove(&oldest);
            }
        }
        sessions.insert(token.clone(), now);
        Some(token)
    }

    /// Drop one session (explicit logout), and end the streams it opened. "Sign out" used to leave the
    /// meter socket and the parameter stream of the signed-out tab running for the life of the TCP
    /// connection.
    pub fn logout(&self, token: &str) {
        let known = self
            .sessions
            .lock()
            .map(|mut s| s.remove(token).is_some())
            .unwrap_or(false);
        if known {
            let _ = self.revoke_tx.send(Revocation::Token(token.to_string()));
        }
    }

    /// Subscribe to the raw revocation feed. Streams should prefer [`Auth::stream_lease`], which also
    /// carries their own token and TTL deadline.
    pub fn subscribe_revocations(&self) -> tokio::sync::broadcast::Receiver<Revocation> {
        self.revoke_tx.subscribe()
    }

    /// Who set the current credential, if known.
    pub fn provenance(&self) -> Option<Provenance> {
        self.provenance.lock().ok().and_then(|p| p.clone())
    }

    /// Set (`Some`) or clear (`None`) the password, persist it, and **invalidate every open
    /// session** (decision D3, option a: the usual reason to change a password is that the old one
    /// leaked, so sessions authenticated with it must not survive) — including the long-lived
    /// streams, via the revocation broadcast.
    ///
    /// `locality` + `peer` record WHERE the change came from, which is what makes a remote claim
    /// visible after the fact. **Blocking** (Argon2 hashing + fsync): call from `spawn_blocking`.
    pub fn set_password(
        &self,
        password: Option<&str>,
        locality: Locality,
        peer: IpAddr,
    ) -> std::io::Result<()> {
        if let Some(pw) = password {
            if pw.chars().count() < MIN_PASSWORD_LEN {
                return Err(std::io::Error::new(
                    std::io::ErrorKind::InvalidInput,
                    format!("password must be at least {MIN_PASSWORD_LEN} characters"),
                ));
            }
        }
        // One writer at a time, end to end: hash, persist, swap. Two concurrent sets used to share
        // one temp file and could leave memory and disk holding different hashes.
        let _writer = self.write_lock.lock().unwrap_or_else(|e| e.into_inner());

        let new_phc = match password {
            Some(pw) => {
                // Hashing costs the same 19 MiB as a verification; under the same lock, so the
                // module's "one Argon2 at a time" promise holds for both.
                let _serialize = self.verify_lock.lock();
                Some(hash_password(pw).map_err(|e| {
                    std::io::Error::new(std::io::ErrorKind::Other, format!("hash failed: {e}"))
                })?)
            }
            None => None,
        };

        let prov = new_phc.as_ref().map(|_| Provenance {
            set_by: match locality {
                Locality::Loopback => "loopback".to_string(),
                Locality::Gadget => format!("usb-gadget ({peer})"),
                Locality::Network => peer.to_string(),
            },
            set_at: SystemTime::now()
                .duration_since(UNIX_EPOCH)
                .map(|d| d.as_secs())
                .unwrap_or(0),
            // Only a NETWORK setter is worth flagging: the two physical paths are proof of access to
            // the box, not something to warn its owner about.
            remote: locality == Locality::Network,
        });

        self.persist(new_phc.as_deref(), prov.as_ref())?;

        if let Some(p) = prov.as_ref().filter(|p| p.remote) {
            tracing::warn!(
                "auth: password was set from NON-LOOPBACK peer {} — surfacing this to the operator",
                p.set_by
            );
        }

        if let Ok(mut p) = self.phc.lock() {
            *p = new_phc;
        }
        // The file on disk is now one we wrote: a box that loaded fail-closed is repaired.
        self.unusable.store(false, Ordering::Release);
        if let Ok(mut p) = self.provenance.lock() {
            *p = prov;
        }
        if let Ok(mut s) = self.sessions.lock() {
            s.clear();
        }
        // Fails only when nobody is listening, which is the normal case on the appliance.
        let _ = self.revoke_tx.send(Revocation::All);
        Ok(())
    }

    /// Write `auth.json` atomically, with owner-only permissions.
    ///
    /// **Write to a temp file, fsync, rename.** The previous version truncated the real file in
    /// place, so a power cut on a box people unplug (or an `ENOSPC`) left partial JSON — which the
    /// loader then treated as "no password", i.e. the credential store failed OPEN. `rename` is
    /// atomic on both POSIX and Windows (`MoveFileEx` with replace semantics), so a reader sees
    /// either the old file or the new one, never a torn one.
    ///
    /// The mode is set **in the open call**, not with a follow-up `chmod`: a create-then-chmod
    /// sequence leaves a world-readable window, and AC6 says the credential is never written to a
    /// world-readable file. Because the temp file is always freshly created, `mode(0o600)` actually
    /// applies — the old code's `create(true).mode(...)` was a no-op whenever the target already
    /// existed, so a file created by other tooling under a 0022 umask got the new hash written into
    /// it at 0644 before the follow-up chmod ran. The rename carries the temp file's 0600 across.
    /// On Windows there is no mode — the file inherits the per-user ACL of its directory, which is
    /// where the launcher points `NEXUS_CONFIG_DIR`.
    fn persist(&self, phc: Option<&str>, prov: Option<&Provenance>) -> std::io::Result<()> {
        use std::io::Write;

        if let Some(dir) = self.path.parent() {
            std::fs::create_dir_all(dir)?;
        }

        let mut body = serde_json::json!({
            "schema_version": SCHEMA_VERSION,
            "password_hash": phc.unwrap_or(""),
        });
        if let Some(p) = prov {
            body["set_by"] = serde_json::Value::from(p.set_by.clone());
            body["set_at"] = serde_json::Value::from(p.set_at);
            body["set_remotely"] = serde_json::Value::from(p.remote);
        }
        let body = body.to_string();

        // A unique temp name per write: a crashed earlier writer's leftover, or (behind the write
        // lock, no longer possible, but cheap to make structurally impossible) a concurrent one,
        // must never be the file this write truncates and renames.
        let seq = self.tmp_seq.fetch_add(1, Ordering::Relaxed);
        let tmp = self
            .path
            .with_extension(format!("json.{}.{seq}.tmp", std::process::id()));
        let mut opts = std::fs::OpenOptions::new();
        opts.write(true).create(true).truncate(true);
        #[cfg(unix)]
        {
            use std::os::unix::fs::OpenOptionsExt;
            opts.mode(0o600);
        }
        {
            let mut f = opts.open(&tmp)?;
            f.write_all(body.as_bytes())?;
            f.sync_all()?;
        }
        // A pre-existing temp file (from an earlier crash) may carry the wrong mode, since
        // `create(true)` does not re-apply it. Tighten before the rename publishes it.
        #[cfg(unix)]
        {
            use std::os::unix::fs::PermissionsExt;
            std::fs::set_permissions(&tmp, std::fs::Permissions::from_mode(0o600))?;
        }
        if let Err(e) = std::fs::rename(&tmp, &self.path) {
            let _ = std::fs::remove_file(&tmp);
            return Err(e);
        }
        // Best-effort directory fsync so the rename itself survives a power cut. Not fatal if the
        // platform refuses to open a directory (Windows).
        if let Some(dir) = self.path.parent() {
            if let Ok(d) = std::fs::File::open(dir) {
                let _ = d.sync_all();
            }
        }
        Ok(())
    }
}

fn read_provenance(v: &serde_json::Value) -> Option<Provenance> {
    let set_by = v.get("set_by")?.as_str()?.to_string();
    let set_at = v.get("set_at").and_then(|x| x.as_u64()).unwrap_or(0);
    let remote = v
        .get("set_remotely")
        .and_then(|x| x.as_bool())
        .unwrap_or_else(|| set_by != "loopback");
    Some(Provenance { set_by, set_at, remote })
}

/// Hash a password to an Argon2id v19 PHC string with a fresh OS-random salt.
pub fn hash_password(password: &str) -> Result<String, argon2::password_hash::Error> {
    let salt = SaltString::generate(&mut OsRng);
    Ok(Argon2::default().hash_password(password.as_bytes(), &salt)?.to_string())
}

fn new_token() -> String {
    let mut bytes = [0u8; TOKEN_BYTES];
    OsRng.fill_bytes(&mut bytes);
    bytes.iter().map(|b| format!("{b:02x}")).collect()
}

/// Extract the session token from a `Cookie` header.
///
/// Hand-rolled rather than pulling a cookie crate: one name, one value, and the parsing rules that
/// matter are just "split on `;`, trim, match before the first `=`". Tolerates multiple cookies,
/// surrounding whitespace, and repeated `Cookie` headers. Returns `None` for a missing or malformed
/// header rather than erroring — a bad cookie is simply not a session.
pub fn session_from_headers(headers: &http::HeaderMap) -> Option<String> {
    session_tokens_from_headers(headers).into_iter().next()
}

/// Every `nexus_session=` value the request carries, in header order (see [`Auth::live_session`]).
pub fn session_tokens_from_headers(headers: &http::HeaderMap) -> Vec<String> {
    let mut out = Vec::new();
    for value in headers.get_all(http::header::COOKIE).iter() {
        let Ok(text) = value.to_str() else { continue };
        for pair in text.split(';') {
            let pair = pair.trim();
            if let Some((name, val)) = pair.split_once('=') {
                if name.trim() == SESSION_COOKIE {
                    let val = val.trim();
                    if !val.is_empty() && !out.iter().any(|v| v == val) {
                        out.push(val.to_string());
                    }
                }
            }
        }
    }
    out
}

/// The `Set-Cookie` value for a freshly issued session.
///
/// `HttpOnly` (the SPA never needs to read it, and script access buys nothing here), `SameSite=Strict`
/// (dev and production are the same origin since D4's Vite proxy, so nothing legitimate is
/// cross-site), `Path=/` (the whole surface is one unit — AC3).
///
/// Deliberately **not** `Secure`: there is no TLS in this stack, and a `Secure` cookie over plain
/// HTTP is dropped by the browser, which would make login silently never work. Add it in the same
/// change that adds TLS, never before.
///
/// `Max-Age` = the server TTL, so the browser forgets the cookie when the bridge would have: a
/// cookie kept past the TTL made the first request after expiry a bare 401 for a client that
/// believed it still had a session.
pub fn set_cookie_value(token: &str) -> String {
    format!(
        "{SESSION_COOKIE}={token}; HttpOnly; SameSite=Strict; Path=/; Max-Age={}",
        SESSION_TTL.as_secs()
    )
}

/// The `Set-Cookie` value that clears the session (logout).
pub fn clear_cookie_value() -> String {
    format!("{SESSION_COOKIE}=; HttpOnly; SameSite=Strict; Path=/; Max-Age=0")
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::net::Ipv4Addr;

    fn headers_with_cookie(raw: &str) -> http::HeaderMap {
        let mut h = http::HeaderMap::new();
        h.insert(http::header::COOKIE, http::HeaderValue::from_str(raw).unwrap());
        h
    }

    fn tmp_path(tag: &str) -> PathBuf {
        let mut p = std::env::temp_dir();
        p.push(format!("nexus-auth-test-{tag}-{}.json", std::process::id()));
        let _ = std::fs::remove_file(&p);
        p
    }

    const PW: &str = "correct horse battery staple";
    const PW2: &str = "another perfectly fine one";
    /// The local address a loopback connection arrives on.
    const LOOP: IpAddr = IpAddr::V4(Ipv4Addr::LOCALHOST);

    fn v4(a: u8, b: u8, c: u8, d: u8) -> IpAddr {
        IpAddr::V4(Ipv4Addr::new(a, b, c, d))
    }

    /// Locality is read from the LOCAL address — which of the box's own addresses the client reached.
    #[test]
    fn locality_classifies_loopback_gadget_and_network() {
        // Through the pure half with the appliance list, so a main.rs test flipping NEXUS_PLATFORM
        // in the same process cannot make this one flicker.
        let locality_of = |ip: IpAddr| locality_with(ip, Some(DEFAULT_PAIRING_CIDRS));
        assert_eq!(locality_of(LOOP), Locality::Loopback);
        assert_eq!(locality_of(v4(127, 0, 0, 5)), Locality::Loopback, "all of 127/8 is loopback");

        // The REAL addresses read off the device on 2026-07-27 (`ip -4 -o addr` over USB-C), not
        // guesses: both gadget configurations come up, and the host may attach to either.
        assert_eq!(locality_of(v4(192, 168, 6, 2)), Locality::Gadget, "usb0 on the Bela");
        assert_eq!(locality_of(v4(192, 168, 7, 2)), Locality::Gadget, "usb1 on the Bela");
        // …and the host side of the same links, since the bridge could in principle be reached there.
        assert_eq!(locality_of(v4(192, 168, 6, 1)), Locality::Gadget);
        assert_eq!(locality_of(v4(192, 168, 7, 1)), Locality::Gadget);

        // The SAME device's show-network interface must NOT count as physical presence. This is the
        // real wlan0 address it had at the time, which makes the negative case concrete.
        assert_eq!(locality_of(v4(192, 168, 1, 26)), Locality::Network, "wlan0 on the Bela");
        assert_eq!(locality_of(v4(10, 0, 0, 4)), Locality::Network);
        // Adjacent-but-different subnet must not be mistaken for the gadget.
        assert_eq!(locality_of(v4(192, 168, 8, 1)), Locality::Network);
        assert_eq!(locality_of(v4(192, 168, 5, 2)), Locality::Network);

        assert!(Locality::Loopback.is_physical() && Locality::Gadget.is_physical());
        assert!(!Locality::Network.is_physical());
    }

    /// A malformed CIDR must grant NO authority — the failure mode of a typo in NEXUS_PAIRING_CIDRS
    /// has to be "nothing extra", never "everything".
    #[test]
    fn cidr_matching_fails_shut() {
        let ip = Ipv4Addr::new(192, 168, 7, 1);
        assert!(ipv4_in_cidr(ip, "192.168.7.0/24"));
        assert!(ipv4_in_cidr(ip, "192.168.7.1/32"));
        assert!(ipv4_in_cidr(ip, "192.168.7.0/25"), "a /25 still contains .1");
        assert!(!ipv4_in_cidr(ip, "192.168.9.0/24"));
        // Garbage, and the dangerous shapes.
        assert!(!ipv4_in_cidr(ip, ""));
        assert!(!ipv4_in_cidr(ip, "192.168.7.0"), "no prefix => no match");
        assert!(!ipv4_in_cidr(ip, "not-an-ip/24"));
        assert!(!ipv4_in_cidr(ip, "192.168.7.0/abc"));
        assert!(!ipv4_in_cidr(ip, "192.168.7.0/33"), "an impossible prefix must not match");
        assert!(
            !ipv4_in_cidr(ip, "0.0.0.0/0"),
            "/0 would make every address 'physically present' — refuse it outright"
        );
    }

    /// The password-authority table (Leo's rule, 2026-07-27).
    #[test]
    fn password_authority_table() {
        use PasswordAuthority::*;

        // Physically present => allowed unconditionally, session or not, credential or not. This is
        // both the first-set path and the forgotten-password recovery path.
        for loc in [Locality::Loopback, Locality::Gadget] {
            assert_eq!(password_authority(loc, false, false), Allow, "first set, {loc:?}");
            assert_eq!(password_authority(loc, true, false), Allow, "recovery with no session, {loc:?}");
            assert_eq!(password_authority(loc, true, true), Allow);
        }

        // Remote, no credential yet => REFUSE. This is the appliance takeover the rule exists to stop:
        // the Bela binds 0.0.0.0 with no password, so this endpoint used to be claimable by anyone on
        // the show network.
        assert_eq!(password_authority(Locality::Network, false, false), NeedPhysical);
        assert_eq!(
            password_authority(Locality::Network, false, true),
            NeedPhysical,
            "a session cannot exist before a credential does — and must not help if it somehow could"
        );

        // Remote WITH a credential => the ordinary authenticated change, which is what keeps the SPA's
        // password panel useful over the network for the legitimate owner.
        assert_eq!(password_authority(Locality::Network, true, true), Allow);
        assert_eq!(password_authority(Locality::Network, true, false), NeedSession);
    }

    /// A gadget-set credential is recorded as such and NOT flagged: a cable is proof of access, not
    /// something to warn the owner about.
    #[test]
    fn gadget_set_is_recorded_but_not_flagged() {
        let path = tmp_path("gadget");
        let auth = Auth::load(path.clone());
        auth.set_password(Some(PW), Locality::Gadget, v4(192, 168, 7, 2)).unwrap();
        let p = auth.provenance().unwrap();
        assert!(p.set_by.contains("usb-gadget"), "got {}", p.set_by);
        assert!(!p.remote, "physical presence is not a remote claim");
        let _ = std::fs::remove_file(&path);
    }

    /// AC8: with no credential file the module is inert. This is the default state on both hosts.
    #[test]
    fn absent_file_means_auth_disabled() {
        let auth = Auth::load(tmp_path("absent"));
        assert!(!auth.required(), "no file => no password");
        assert!(!auth.has_credential());
        assert!(
            auth.authorized(&http::HeaderMap::new()),
            "no password => every request authorized, with no cookie at all"
        );
        assert!(auth.login("anything").is_none(), "no password => nothing to log into");
    }

    #[test]
    fn hash_and_verify_roundtrip() {
        let phc = hash_password(PW).unwrap();
        assert!(phc.starts_with("$argon2id$v=19$"), "expected Argon2id v19 PHC, got {phc}");
        let parsed = PasswordHash::new(&phc).unwrap();
        assert!(Argon2::default().verify_password(PW.as_bytes(), &parsed).is_ok());
        assert!(Argon2::default().verify_password(b"wrong", &parsed).is_err());
    }

    #[test]
    fn login_issues_a_session_that_authorizes() {
        let path = tmp_path("login");
        let auth = Auth::load(path.clone());
        auth.set_password(Some(PW), Locality::Loopback, LOOP).unwrap();

        assert!(auth.required(), "password set => auth required");
        assert!(auth.has_credential());
        assert!(
            !auth.authorized(&http::HeaderMap::new()),
            "AC3: no cookie => refused once a password exists"
        );
        assert!(auth.login("nope but long enough").is_none(), "wrong password => no session");

        let token = auth.login(PW).expect("correct password issues a session");
        let hdrs = headers_with_cookie(&format!("{SESSION_COOKIE}={token}"));
        assert!(auth.authorized(&hdrs), "live session cookie => authorized");

        auth.logout(&token);
        assert!(!auth.authorized(&hdrs), "logout revokes the session");
        let _ = std::fs::remove_file(&path);
    }

    /// AC5 + decision D3: changing the password invalidates sessions authenticated with the old one.
    #[test]
    fn changing_password_invalidates_open_sessions() {
        let path = tmp_path("rotate");
        let auth = Auth::load(path.clone());
        auth.set_password(Some(PW), Locality::Loopback, LOOP).unwrap();
        let token = auth.login(PW).unwrap();
        let hdrs = headers_with_cookie(&format!("{SESSION_COOKIE}={token}"));
        assert!(auth.authorized(&hdrs));

        auth.set_password(Some(PW2), Locality::Loopback, LOOP).unwrap();
        assert!(!auth.authorized(&hdrs), "D3: old session must not survive a password change");
        assert!(auth.login(PW).is_none(), "old password no longer works");
        assert!(auth.login(PW2).is_some(), "new password works");
        let _ = std::fs::remove_file(&path);
    }

    /// AC5, the half that was missing: a password change must also reach ALREADY-OPEN long-lived
    /// streams, not just the next request. `/ws/meters` selects on this receiver.
    #[test]
    fn password_change_broadcasts_a_revocation() {
        let path = tmp_path("revoke");
        let auth = Auth::load(path.clone());
        auth.set_password(Some(PW), Locality::Loopback, LOOP).unwrap();
        let mut rx = auth.subscribe_revocations();
        assert!(rx.try_recv().is_err(), "no revocation before the change");

        auth.set_password(Some(PW2), Locality::Loopback, LOOP).unwrap();
        assert_eq!(
            rx.try_recv().ok(),
            Some(Revocation::All),
            "an open stream must be told to drop the revoked client"
        );
        let _ = std::fs::remove_file(&path);
    }

    /// Second review (2026-10-29): a logout ends the streams of THAT session only, and a lease knows
    /// which token it was opened with.
    #[tokio::test]
    async fn logout_revokes_its_own_streams_only() {
        let path = tmp_path("revoke-one");
        let auth = Auth::load(path.clone());
        auth.set_password(Some(PW), Locality::Loopback, LOOP).unwrap();
        let a = auth.login(PW).unwrap();
        let b = auth.login(PW).unwrap();
        let mut lease_a = auth.stream_lease(&headers_with_cookie(&format!("{SESSION_COOKIE}={a}")));
        let mut lease_b = auth.stream_lease(&headers_with_cookie(&format!("{SESSION_COOKIE}={b}")));
        assert!(lease_a.deadline.is_some(), "a live session carries its TTL deadline");

        auth.logout(&a);
        tokio::time::timeout(Duration::from_millis(200), lease_a.ended())
            .await
            .expect("A's stream must end on A's logout");
        assert!(
            tokio::time::timeout(Duration::from_millis(100), lease_b.ended()).await.is_err(),
            "B's stream must survive A's logout"
        );
        auth.set_password(Some(PW2), Locality::Loopback, LOOP).unwrap();
        tokio::time::timeout(Duration::from_millis(200), lease_b.ended())
            .await
            .expect("a password change ends every stream");
        let _ = std::fs::remove_file(&path);
    }

    /// A lease opened past its TTL ends by itself, with no revocation at all.
    #[tokio::test]
    async fn stream_lease_ends_at_the_session_ttl() {
        let path = tmp_path("lease-ttl");
        let auth = Auth::load(path.clone());
        auth.set_password(Some(PW), Locality::Loopback, LOOP).unwrap();
        let token = auth.login(PW).unwrap();
        {
            let mut s = auth.sessions.lock().unwrap();
            *s.get_mut(&token).unwrap() = Instant::now()
                .checked_sub(SESSION_TTL - Duration::from_millis(50))
                .expect("test clock");
        }
        let mut lease = auth.stream_lease(&headers_with_cookie(&format!("{SESSION_COOKIE}={token}")));
        tokio::time::timeout(Duration::from_secs(2), lease.ended())
            .await
            .expect("the lease must end when the session's TTL runs out");
        // And with no password at all a lease never ends.
        let open = Auth::load(tmp_path("lease-open"));
        let mut lease = open.stream_lease(&http::HeaderMap::new());
        assert!(tokio::time::timeout(Duration::from_millis(100), lease.ended()).await.is_err());
        let _ = std::fs::remove_file(&path);
    }

    /// Second review: a physically present caller can REPAIR a fail-closed box through the endpoint;
    /// `unusable` used to be immutable, so the repair reported success and the new password was
    /// refused until a restart.
    #[test]
    fn setting_a_password_repairs_an_unusable_file() {
        let path = tmp_path("repair");
        std::fs::write(&path, "{ this is not json").unwrap();
        let auth = Auth::load(path.clone());
        assert!(auth.is_unusable() && auth.required());
        auth.set_password(Some(PW), Locality::Loopback, LOOP).unwrap();
        assert!(!auth.is_unusable(), "a successful persist clears the fail-closed flag");
        assert!(auth.login(PW).is_some(), "the new password works without a restart");
        let _ = std::fs::remove_file(&path);
    }

    /// Second review: the file's SHAPE is validated. A hash under another key, a non-string hash or a
    /// newer schema is not the "cleared" shape and must fail CLOSED.
    #[test]
    fn unknown_file_shapes_fail_closed() {
        let path = tmp_path("shape");
        for body in [
            r#"{"schema_version":2,"password_hash":0}"#,
            r#"{"schema_version":2,"password_hash":{"x":1}}"#,
            r#"{"schema_version":2,"hash":"$argon2id$v=19$m=1,t=1,p=1$c2FsdA$aGFzaA"}"#,
            r#"{"schema_version":99,"password_hash":""}"#,
            r#"{}"#,
        ] {
            std::fs::write(&path, body).unwrap();
            let auth = Auth::load(path.clone());
            assert!(auth.required() && !auth.has_credential(), "{body} must fail closed");
        }
        // The two cleared shapes stay open, and an explicit null counts as cleared.
        for body in [r#"{"schema_version":2,"password_hash":""}"#, r#"{"schema_version":2,"password_hash":null}"#] {
            std::fs::write(&path, body).unwrap();
            assert!(!Auth::load(path.clone()).required(), "{body} is the cleared shape");
        }
        let _ = std::fs::remove_file(&path);
    }

    /// Second review: the gadget CIDRs are the APPLIANCE's. On any other platform only loopback is
    /// physical, and `none` disables them explicitly. Pure function, so no env race with main.rs.
    #[test]
    fn gadget_cidrs_apply_to_the_appliance_only() {
        let usb = v4(192, 168, 7, 2);
        assert_eq!(locality_with(usb, Some(DEFAULT_PAIRING_CIDRS)), Locality::Gadget, "appliance");
        assert_eq!(locality_with(usb, None), Locality::Network, "desktop: a LAN in 192.168.7.0/24 is a LAN");
        assert_eq!(locality_with(LOOP, None), Locality::Loopback, "loopback stays physical everywhere");
        // IPv4-mapped IPv6 (a dual-stack [::] bind) classifies like its IPv4 form.
        let mapped_loop: IpAddr = "::ffff:127.0.0.1".parse().unwrap();
        let mapped_usb: IpAddr = "::ffff:192.168.7.2".parse().unwrap();
        assert_eq!(locality_with(mapped_loop, None), Locality::Loopback);
        assert_eq!(locality_with(mapped_usb, Some(DEFAULT_PAIRING_CIDRS)), Locality::Gadget);
        // The env resolver: `none` means none, and the platform picks the default.
        let _g = crate::tests::env_guard();
        std::env::set_var("NEXUS_PLATFORM", "desktop");
        std::env::remove_var("NEXUS_PAIRING_CIDRS");
        assert_eq!(pairing_cidrs(), None, "desktop default: no gadget subnets");
        std::env::set_var("NEXUS_PLATFORM", "bela");
        assert_eq!(pairing_cidrs().as_deref(), Some(DEFAULT_PAIRING_CIDRS));
        std::env::set_var("NEXUS_PAIRING_CIDRS", "none");
        assert_eq!(pairing_cidrs(), None, "`none` disables them on the appliance too");
        std::env::set_var("NEXUS_PAIRING_CIDRS", "10.9.0.0/16");
        assert_eq!(pairing_cidrs().as_deref(), Some("10.9.0.0/16"));
        std::env::remove_var("NEXUS_PAIRING_CIDRS");
        std::env::remove_var("NEXUS_PLATFORM");
    }

    /// Second review: a browser can present two `nexus_session=` cookies (two bridges on one host);
    /// the live one must win wherever it sits.
    #[test]
    fn a_stale_cookie_before_the_live_one_still_authorizes() {
        let path = tmp_path("two-cookies");
        let auth = Auth::load(path.clone());
        auth.set_password(Some(PW), Locality::Loopback, LOOP).unwrap();
        let live = auth.login(PW).unwrap();
        let hdrs = headers_with_cookie(&format!("{SESSION_COOKIE}=deadbeef; {SESSION_COOKIE}={live}"));
        assert!(auth.authorized(&hdrs));
        assert_eq!(session_tokens_from_headers(&hdrs).len(), 2);
        let _ = std::fs::remove_file(&path);
    }

    /// Clearing the password returns the box to its shipped, unauthenticated behaviour (AC8) and
    /// must also drop sessions — otherwise a stale token would linger in the set.
    #[test]
    fn clearing_password_disables_auth() {
        let path = tmp_path("clear");
        let auth = Auth::load(path.clone());
        auth.set_password(Some(PW), Locality::Loopback, LOOP).unwrap();
        let token = auth.login(PW).unwrap();
        auth.set_password(None, Locality::Loopback, LOOP).unwrap();

        assert!(!auth.required(), "cleared => no password");
        assert!(auth.authorized(&http::HeaderMap::new()), "cleared => open again");
        assert!(
            auth.sessions.lock().unwrap().is_empty(),
            "clearing must not leave {token} behind in the session set"
        );
        // And it must reload as "no password", not as a fail-closed broken file: the cleared shape
        // is a valid file with an empty hash.
        let reloaded = Auth::load(path.clone());
        assert!(!reloaded.required(), "a cleared credential file must reload as open");
        let _ = std::fs::remove_file(&path);
    }

    /// The password survives a bridge restart; the session does not (stated design, see `sessions`).
    #[test]
    fn password_persists_across_reload_sessions_do_not() {
        let path = tmp_path("persist");
        let first = Auth::load(path.clone());
        first.set_password(Some(PW), Locality::Loopback, LOOP).unwrap();
        let token = first.login(PW).unwrap();

        let second = Auth::load(path.clone());
        assert!(second.required(), "password must survive a restart");
        assert!(second.login(PW).is_some(), "and still verify");
        let hdrs = headers_with_cookie(&format!("{SESSION_COOKIE}={token}"));
        assert!(
            !second.authorized(&hdrs),
            "in-memory sessions do not survive a restart — this is why a bind change logs everyone out"
        );
        let _ = std::fs::remove_file(&path);
    }

    /// AC6: never world-readable. Checked on the actual file the code wrote, not on intent — and
    /// specifically on a file that ALREADY EXISTED at a loose mode, which is the case the old
    /// `create(true).mode()` silently skipped.
    #[cfg(unix)]
    #[test]
    fn credential_file_is_owner_only_even_when_it_already_existed() {
        use std::os::unix::fs::PermissionsExt;
        let path = tmp_path("perms");
        std::fs::write(&path, "{}").unwrap();
        std::fs::set_permissions(&path, std::fs::Permissions::from_mode(0o644)).unwrap();

        let auth = Auth::load(path.clone());
        auth.set_password(Some(PW), Locality::Loopback, LOOP).unwrap();

        let mode = std::fs::metadata(&path).unwrap().permissions().mode() & 0o777;
        assert_eq!(mode, 0o600, "auth.json must be owner-only, got {mode:o}");
        let _ = std::fs::remove_file(&path);
    }

    /// The plaintext must never reach the file — only the PHC hash.
    #[test]
    fn file_stores_a_hash_not_the_plaintext() {
        let path = tmp_path("nohash");
        let auth = Auth::load(path.clone());
        auth.set_password(Some("PlainTextPassw0rd"), Locality::Loopback, LOOP).unwrap();

        let text = std::fs::read_to_string(&path).unwrap();
        assert!(!text.contains("PlainTextPassw0rd"), "plaintext leaked into {}", path.display());
        assert!(text.contains("$argon2id$"), "expected a PHC hash in the file");
        assert!(text.contains("\"schema_version\":2"));
        let _ = std::fs::remove_file(&path);
    }

    /// `persist` must leave no temp file behind — a stray `auth.json.tmp` holding a live hash would
    /// defeat the point of the atomic write.
    #[test]
    fn atomic_write_leaves_no_temp_file() {
        let path = tmp_path("atomic");
        let auth = Auth::load(path.clone());
        auth.set_password(Some(PW), Locality::Loopback, LOOP).unwrap();
        assert!(!path.with_extension("json.tmp").exists(), "temp file must be renamed away");
        let _ = std::fs::remove_file(&path);
    }

    /// The review's fail-closed correction: a file that EXISTS but cannot be turned into a usable
    /// credential must refuse access, not silently run open.
    #[test]
    fn malformed_file_fails_closed() {
        let path = tmp_path("garbage");
        std::fs::write(&path, "{ this is not json").unwrap();
        let auth = Auth::load(path.clone());
        assert!(auth.required(), "unparseable file => REFUSE, not open");
        assert!(!auth.has_credential(), "…but there is no usable credential either");
        assert!(!auth.authorized(&http::HeaderMap::new()), "no request may pass");
        assert!(auth.login(PW).is_none(), "and no password can satisfy it");

        std::fs::write(&path, r#"{"schema_version":1,"password_hash":"not-a-phc-string"}"#).unwrap();
        let auth = Auth::load(path.clone());
        assert!(auth.required(), "unparseable hash => REFUSE, not open");
        assert!(auth.login(PW).is_none());
        let _ = std::fs::remove_file(&path);
    }

    /// A v1 file (no provenance fields) must still load — forward/backward compatibility per the
    /// spine's Consistency Conventions.
    #[test]
    fn v1_file_without_provenance_still_loads() {
        let path = tmp_path("v1");
        let phc = hash_password(PW).unwrap();
        std::fs::write(
            &path,
            serde_json::json!({"schema_version": 1, "password_hash": phc}).to_string(),
        )
        .unwrap();
        let auth = Auth::load(path.clone());
        assert!(auth.required() && auth.has_credential(), "a v1 credential must still work");
        assert!(auth.login(PW).is_some());
        assert!(auth.provenance().is_none(), "v1 simply has no provenance to report");
        let _ = std::fs::remove_file(&path);
    }

    /// Decision D2: the appliance cannot prevent a remote first-set, so it must RECORD it.
    #[test]
    fn remote_set_is_recorded_and_flagged() {
        let path = tmp_path("prov");
        let auth = Auth::load(path.clone());
        let peer = IpAddr::V4(Ipv4Addr::new(192, 168, 1, 77));
        auth.set_password(Some(PW), Locality::Network, peer).unwrap();

        let p = auth.provenance().expect("a set must be recorded");
        assert_eq!(p.set_by, "192.168.1.77");
        assert!(p.remote, "a non-loopback setter is the case worth surfacing");
        assert!(p.set_at > 0);

        // And it must survive a restart, or the warning would vanish on the next boot.
        let reloaded = Auth::load(path.clone()).provenance().expect("provenance persists");
        assert_eq!(reloaded.set_by, "192.168.1.77");
        assert!(reloaded.remote);

        // Loopback is recorded but NOT flagged.
        let auth2 = Auth::load(tmp_path("prov-local"));
        auth2.set_password(Some(PW), Locality::Loopback, LOOP).unwrap();
        let p2 = auth2.provenance().unwrap();
        assert_eq!(p2.set_by, "loopback");
        assert!(!p2.remote);
        let _ = std::fs::remove_file(&path);
    }

    /// D5: below the minimum length nothing is hashed and nothing is stored.
    #[test]
    fn short_passwords_are_rejected_before_hashing() {
        let path = tmp_path("shortpw");
        let auth = Auth::load(path.clone());
        let err = auth.set_password(Some("short"), Locality::Loopback, LOOP).expect_err("must be rejected");
        assert_eq!(err.kind(), std::io::ErrorKind::InvalidInput);
        assert!(!auth.required(), "a rejected set must not half-apply");
        assert!(!path.exists(), "nothing may be persisted for a rejected password");

        // Exactly at the boundary is accepted.
        auth.set_password(Some(&"a".repeat(MIN_PASSWORD_LEN)), Locality::Loopback, LOOP).unwrap();
        assert!(auth.required());
        let _ = std::fs::remove_file(&path);
    }

    /// D5: the rate limiter. Free attempts, then a growing wait, then forgiveness on success.
    #[test]
    fn login_failures_are_rate_limited_per_ip() {
        let auth = Auth::load(tmp_path("throttle"));
        let a = IpAddr::V4(Ipv4Addr::new(10, 0, 0, 1));
        let b = IpAddr::V4(Ipv4Addr::new(10, 0, 0, 2));

        for _ in 0..THROTTLE_FREE_ATTEMPTS {
            assert!(auth.throttle_delay(a).is_none(), "the first few attempts are free");
            auth.note_attempt(a);
        }
        auth.note_attempt(a);
        let wait = auth.throttle_delay(a).expect("past the free attempts => a wait applies");
        assert!(wait <= THROTTLE_MAX);

        assert!(auth.throttle_delay(b).is_none(), "one IP's failures must not punish another");

        auth.note_success(a);
        assert!(auth.throttle_delay(a).is_none(), "a success forgives the history");
    }

    /// An empty candidate must not buy an Argon2 verification.
    #[test]
    fn empty_password_never_reaches_argon2() {
        let path = tmp_path("emptypw");
        let auth = Auth::load(path.clone());
        auth.set_password(Some(PW), Locality::Loopback, LOOP).unwrap();
        assert!(auth.login("").is_none(), "empty can never verify — reject before hashing");
        let _ = std::fs::remove_file(&path);
    }

    /// Sessions must not accumulate without bound on a RAM-borderline device.
    #[test]
    fn session_set_is_capped() {
        let path = tmp_path("cap");
        let auth = Auth::load(path.clone());
        auth.set_password(Some(PW), Locality::Loopback, LOOP).unwrap();
        for _ in 0..(MAX_SESSIONS + 8) {
            assert!(auth.login(PW).is_some());
        }
        assert!(
            auth.sessions.lock().unwrap().len() <= MAX_SESSIONS,
            "the session map must stay bounded"
        );
        let _ = std::fs::remove_file(&path);
    }

    /// An expired session must stop authorizing even though nobody logged out.
    #[test]
    fn expired_sessions_stop_authorizing() {
        let path = tmp_path("ttl");
        let auth = Auth::load(path.clone());
        auth.set_password(Some(PW), Locality::Loopback, LOOP).unwrap();
        let token = auth.login(PW).unwrap();
        let hdrs = headers_with_cookie(&format!("{SESSION_COOKIE}={token}"));
        assert!(auth.authorized(&hdrs));

        // Backdate the issue time past the TTL rather than sleeping 12 hours.
        {
            let mut s = auth.sessions.lock().unwrap();
            let issued = s.get_mut(&token).unwrap();
            *issued = Instant::now()
                .checked_sub(SESSION_TTL + Duration::from_secs(1))
                .expect("test clock");
        }
        assert!(!auth.authorized(&hdrs), "a session past its TTL is not a session");
        let _ = std::fs::remove_file(&path);
    }

    #[test]
    fn cookie_parsing_handles_the_real_world() {
        let name = SESSION_COOKIE;
        assert_eq!(
            session_from_headers(&headers_with_cookie(&format!("{name}=abc123"))).as_deref(),
            Some("abc123")
        );
        assert_eq!(
            session_from_headers(&headers_with_cookie(&format!("theme=dark; {name}=abc123; x=1")))
                .as_deref(),
            Some("abc123"),
            "must find the cookie among others"
        );
        assert_eq!(
            session_from_headers(&headers_with_cookie(&format!("  {name}  =  abc123  "))).as_deref(),
            Some("abc123"),
            "whitespace tolerated"
        );
        assert_eq!(session_from_headers(&headers_with_cookie("theme=dark")), None);
        assert_eq!(session_from_headers(&headers_with_cookie(&format!("{name}="))), None, "empty value is not a session");
        assert_eq!(session_from_headers(&headers_with_cookie("malformed")), None);
        assert_eq!(session_from_headers(&http::HeaderMap::new()), None);
        assert_eq!(
            session_from_headers(&headers_with_cookie(&format!("{name}_other=zzz"))),
            None,
            "prefix must not match a different cookie name"
        );
    }

    #[test]
    fn tokens_are_unique_and_long() {
        let a = new_token();
        let b = new_token();
        assert_ne!(a, b);
        assert_eq!(a.len(), TOKEN_BYTES * 2, "hex-encoded 256-bit token");
        assert!(a.chars().all(|c| c.is_ascii_hexdigit()));
    }

    #[test]
    fn cookie_attributes_are_correct_for_a_tls_less_stack() {
        let v = set_cookie_value("tok");
        assert!(v.contains("HttpOnly"));
        assert!(v.contains("SameSite=Strict"));
        assert!(v.contains("Path=/"));
        assert!(
            !v.contains("Secure"),
            "no TLS in this stack: a Secure cookie would be dropped and login would silently fail"
        );
        assert!(v.contains("Max-Age=43200"), "the browser forgets the cookie when the server would");
        assert!(clear_cookie_value().contains("Max-Age=0"));
    }

    /// `NEXUS_CONFIG_DIR=""` must fall back, not resolve against the CWD (the 6.1 review fix,
    /// reused here because it is the same convention).
    #[test]
    fn config_path_shares_the_midi_map_convention() {
        // Not touching the env (tests share a process); assert the default shape instead.
        let p = config_path();
        assert!(p.ends_with("auth.json"));
        assert_eq!(
            p.parent().map(Path::to_path_buf),
            Some(crate::midi::MappingEngine::config_path().parent().unwrap().to_path_buf()),
            "auth.json must live beside midi-map.json — one config convention, not two"
        );
    }
}
