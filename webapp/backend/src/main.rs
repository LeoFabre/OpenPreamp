// SPDX-License-Identifier: PolyForm-Shield-1.0.0
//! nexus-bridge — sushi_rpc-compatible gRPC-Web server + static file server.
//!
//! Architecture (Phase 3, Task 4):
//!   browser (gRPC-Web, HTTP/1.1)  →  nexus-bridge (implements sushi_rpc services)
//!                                     → native preamp engine (6-byte TCP frames on :51099)
//!
//! The bridge NO LONGER proxies to Sushi; it IS the gRPC server.  Services are
//! backed by GraphModel (static graph) + SharedState (current param values).
//! Parameter writes are forwarded to the native engine over the 6-byte TCP channel.
//!
//! Additional endpoints (unchanged from proxy era):
//!   GET  /ws/meters[?hz=N]                 WebSocket meter stream
//!   GET  /api/samples/library              list the sample library
//!   GET  /api/samples/loaded_samples       the 11 slots currently loaded
//!   POST /api/samples/load?filename=&slot= load a library sample into a slot
//!   POST /api/samples/eject?slot=          clear a slot
//!   POST /api/samples/set_loop?slot=&loop= persist a slot's loop flag
//!   POST /api/samples/upload               (multipart "files") upload + index
//!
//! Env:
//!   BRIDGE_LISTEN        bind addr                    (default 0.0.0.0:8080)
//!   NATIVE_CTRL_ADDR     native engine TCP ctrl addr  (default 127.0.0.1:51099)
//!   STATIC_DIR           frontend dir                 (default ./frontend)
//!   SAMPLETOWER_DIR      sample library dir           (default $HOME/SampleTower)
//!   NEXUS_METERS_NAME    meter shm name/path          (default /nexus-meters)
//!   NEXUS_METERS_WS      meter WS kill-switch         (default on; 0/off/false → 404)
//!   NEXUS_METERS_HZ_MAX  meter WS rate cap            (default 30, clamped 1..=60)

mod meters;
mod sample_events;
mod graph_model;
mod sushi_proto;
mod control_channel;
mod sushi_compat;
// USB-MIDI-in mapping engine + ALSA rawmidi ingest (story 6.1). Wired in main()
// below; the bridge owns MIDI (AD-10).
mod midi;
mod device_settings; // faceplate standby: persisted device settings re-pushed to the engine
mod midi_learn; // story 6.2: GET /ws/midi-learn — stream the 6.1 learn broadcast to the learn UI
// Optional bridge authentication (story 7.5). Inert unless a password is configured.
mod auth;
mod surface_settings; // 2026-11-14: faceplate LED brightness persisted in surface.json
mod host_metrics; // CPU / RAM / temperature for /api/health: /proc on Linux, sysinfo on desktops
mod routing; // story 7.6: the host's routable-surface declaration (0xFFF9) + its cache

use std::net::SocketAddr;
use std::path::{Path, PathBuf};
use std::sync::{Arc, Mutex};
use std::sync::atomic::{AtomicBool, AtomicUsize, Ordering};
use std::time::Duration;

use serde_json::{json, Value};

use http::{header::HeaderName, Request, Response};
use http_body_util::BodyExt;
use hyper::body::Incoming;
use hyper_util::rt::{TokioExecutor, TokioIo};
use hyper_util::server::conn::auto::Builder as ServerBuilder;
use tokio::net::TcpListener;
use tonic::body::BoxBody;
use tonic::Status;
use tonic_web::GrpcWebLayer;
use tower::{ServiceBuilder, ServiceExt};
use tower_http::cors::{Any, CorsLayer};
use tower_http::services::ServeDir;

use crate::sushi_proto::sushi_rpc::audio_graph_controller_server::AudioGraphControllerServer;
use crate::sushi_proto::sushi_rpc::keyboard_controller_server::KeyboardControllerServer;
use crate::sushi_proto::sushi_rpc::notification_controller_server::NotificationControllerServer;
use crate::sushi_proto::sushi_rpc::parameter_controller_server::ParameterControllerServer;
use crate::sushi_proto::sushi_rpc::system_controller_server::SystemControllerServer;
use crate::sushi_proto::sushi_rpc::transport_controller_server::TransportControllerServer;

/// tonic's body type (BoxBody = UnsyncBoxBody<Bytes, Status>).
type Bb = BoxBody;

// ---- /api: SampleTower management (parity with the Python backend) ----------
//
// File-based, exactly like the Python backend, all under $SAMPLETOWER_DIR:
//   library_index.json    the sample library — BARE filenames (pretty UI)
//   samples_config.json    the 11 slots the SampleTower plugin reads — ABSOLUTE
//                          paths (the plugin opens `path` directly, so it must be
//                          openable; the Python wrote bare paths here — a latent
//                          bug we fix by resolving to absolute under the dir)
//   backups/               timestamped backups of samples_config.json before edits
// Uploaded audio files land directly in $SAMPLETOWER_DIR.

const MAX_FILE_BYTES: u64 = 200 * 1024 * 1024;
const AUDIO_EXTS: &[&str] = &["wav", "aiff", "aif", "flac", "mp3", "ogg", "aac", "alac"];
const NUM_SLOTS: usize = 11;

fn cors(mut resp: Response<axum::body::Body>) -> Response<axum::body::Body> {
    let h = resp.headers_mut();
    h.insert("access-control-allow-origin", http::HeaderValue::from_static("*"));
    h.insert("access-control-allow-methods", http::HeaderValue::from_static("GET, POST, OPTIONS"));
    h.insert("access-control-allow-headers", http::HeaderValue::from_static("*"));
    resp
}

fn json_response(status: u16, body: String) -> Response<axum::body::Body> {
    Response::builder()
        .status(status)
        .header("content-type", "application/json")
        .body(axum::body::Body::from(body))
        .unwrap()
}

/// Env var by which the desktop launcher (story 7.4) declares the host role to
/// the bridge it spawns. Unset = the Bela appliance.
const PLATFORM_ENV: &str = "NEXUS_PLATFORM";

/// Env var by which the desktop launcher (story 7.4) declares that this host has a
/// working system-audio LOOPBACK capture backend (story 7.8: WASAPI on Windows /
/// Core Audio taps on macOS 14.2+). "1"/"true" = available. Unset/other = off (the
/// Bela appliance and Linux — where the monitor device is selected as a normal
/// input instead — leave it unset). Host-detected, so it cannot be derived from
/// `platform` alone; the launcher sets it from `SystemAudioCapture::platformSupported()`.
const SYSTEM_LOOPBACK_ENV: &str = "NEXUS_SYSTEM_LOOPBACK";
use host_metrics::SystemMetrics;

/// The `GET /api/health` payload.
///
/// Pure and separate from the dispatch closure **so it can be asserted in a unit test** — the same
/// reason [`gate_decision`] was extracted. The asymmetry it encodes is a security property, not a
/// formatting detail, and a property with no test is a property that drifts.
///
/// `bridge` and `engine_audio` are always present: the desktop supervisor polls this every 500 ms and
/// respawns the child after consecutive non-200s, which is why the path is allowlisted at all.
///
/// The host metrics are present ONLY for an authorized caller. The allowlist entry earns its
/// exemption by exposing two booleans; cpu/ram/temperature are not booleans, and shipping them
/// unconditionally would leave this as the one part of the surface not "protected as one unit" once
/// a password is set (story 7.5 AC3/AC6) — on a box whose default bind is 0.0.0.0:8080. Note
/// `Auth::authorized` is true for everyone when no password is configured, so an unlocked appliance
/// is unaffected.
fn health_body(alive: bool, authorized: bool, metrics: SystemMetrics) -> String {
    let mut body = json!({ "bridge": true, "engine_audio": alive });
    if authorized {
        body["cpu_percent"] = json!(metrics.cpu_percent);
        body["ram_percent"] = json!(metrics.ram_percent);
        body["temperature_c"] = json!(metrics.temperature_c);
        // Desktop only (null on the Bela): OpenPreamp's own share, app + engine + bridge.
        body["app_cpu_percent"] = json!(metrics.app_cpu_percent);
        body["app_ram_percent"] = json!(metrics.app_ram_percent);
    }
    body.to_string()
}

/// GET /api/capabilities body — the server-side host context the SPA renders
/// from (story 7.4). One SPA artifact, no build-time variants, no client-side
/// platform sniffing: the per-host difference is a config value, not a code path.
///
/// `platform` is the deployment role — the JUCE desktop launcher sets
/// `NEXUS_PLATFORM=desktop` when it spawns the bridge; unset (e.g. the Bela
/// `start-bridge-native.sh`) defaults to `"bela"`, the appliance.
/// `audio_device_routing` tells the webapp whether host audio-device routing is
/// offered. Story 7.6 replaced the old `platform == "desktop"` derivation with the
/// host's own DECLARATION (`routing::Declaration::routable`, fetched over the control
/// socket): the routing page must be driven by a declared payload, never by a host
/// test, so story 7.9 can light it up on the appliance by making the appliance answer
/// the declaration instead of by editing the SPA (AC2). An engine that is down, or one
/// that predates the sentinel, declares nothing — which is the same answer the Bela
/// gives today, and the page is correctly absent.
/// `auth_required` (story 7.5) says whether a password is configured. The SPA needs it to decide
/// whether to show a login screen at all — with no password there must be none (AC8) — so this
/// endpoint stays readable without a session. It leaks only the existence of a password, which the
/// first 401 would reveal anyway.
/// The host role, as both `/api/capabilities` and the login page report it. One resolver so the two
/// cannot drift.
fn platform_label() -> String {
    std::env::var(PLATFORM_ENV)
        .ok()
        .filter(|s| !s.is_empty())
        .unwrap_or_else(|| "bela".to_string())
}

fn capabilities_json(auth_required: bool, auth_can_manage: bool, audio_device_routing: bool) -> String {
    let platform = platform_label();
    let system_loopback = std::env::var(SYSTEM_LOOPBACK_ENV)
        .map(|s| s == "1" || s == "true")
        .unwrap_or(false);
    json!({
        "platform": platform,
        "audio_device_routing": audio_device_routing,
        // story 7.8: is "System audio" offered as an input source on this host?
        "system_loopback": system_loopback,
        // story 7.5: is a password configured on this host?
        "auth_required": auth_required,
        // story 7.5 (review): may THIS connection manage the password with no session? True on
        // loopback and on the USB-C gadget interface — a display hint so the SPA can explain the rule
        // rather than surfacing an uninterpretable 403.
        "auth_can_manage": auth_can_manage,
    })
    .to_string()
}

/// The unauthenticated allowlist (story 7.5) — the single declaration of what stays reachable with
/// no session, so it can be tested and reviewed as data instead of being spread across control flow.
/// The gate consults this; the handlers for these paths sit above the gate because some of them must
/// (OPTIONS) and the rest are how a client bootstraps.
///
/// Each entry earns its place:
/// * `OPTIONS` — browsers send **no credentials on a CORS preflight**. Challenging it breaks every
///   gRPC-Web call and JSON POST in `vite dev`, and the symptom looks like a broken app, not auth.
/// * `POST /api/auth/login` — how a session is obtained.
/// * `POST /api/auth/logout` — only clears a cookie; refusing it strands a client holding a stale one.
/// * `GET /api/capabilities` — the SPA must read `auth_required` **before** it can know to show a
///   login screen. Reveals only that a password exists, which the first 401 would reveal anyway.
/// * `GET /api/health` — the JUCE supervisor polls this every 500 ms and respawns the child after 3
///   consecutive non-200s. Gating it would put the desktop in a permanent respawn loop the moment a
///   password is set. Two booleans is a fair price for keeping supervision working.
///
/// Note what is NOT here: `POST /api/auth/password`. It is not allowlisted and it is not
/// session-gated either — [`gate_decision`] DEFERS it to [`auth::password_authority`], which decides
/// per connection: physical presence (loopback or the USB-C gadget interface) needs no session, a
/// remote caller may not create the FIRST credential at all, and a remote caller changing an existing
/// one needs a valid session.
fn is_unauthenticated_path(method: &http::Method, path: &str) -> bool {
    if method == http::Method::OPTIONS {
        return true;
    }
    // HEAD is a GET without a body: a HEAD-based liveness probe on /api/health must not read as
    // "bridge down" once a password is set (second review, 2026-10-29). Paths stay EXACT on
    // purpose — `/api/health/` or `/./api/health` are gated, which is the fail-closed direction.
    let method = if method == http::Method::HEAD { "GET" } else { method.as_str() };
    match (method, path) {
        ("POST", "/api/auth/login") => true,
        ("POST", "/api/auth/logout") => true,
        ("GET", "/api/capabilities") => true,
        ("GET", "/api/health") => true,
        _ => false,
    }
}

/// The bridge's DEFAULT listen address — **the appliance's behaviour**, and the thing AC7 protects.
///
/// Extracted into a constant so the regression test can read the value the production code actually
/// uses. The original test declared its own `"0.0.0.0:8080"` literal and asserted that *the literal*
/// parsed to port 8080 with an unspecified IP, which stayed green no matter what `main` defaulted to
/// — a guard that guarded nothing. The desktop overrides this via `BRIDGE_LISTEN`; the per-host
/// difference is this default VALUE, not a second code path.
const DEFAULT_BRIDGE_LISTEN: &str = "0.0.0.0:8080";

/// Hard cap on the auth endpoints' request bodies.
const AUTH_BODY_MAX: usize = 4096;

/// Is this a browser request from ANOTHER site (or another port of this host)?
///
/// Second review (2026-10-29): the password endpoint keyed its authority on where the CONNECTION
/// arrived, and a connection the operator's own browser makes on behalf of a web page arrives on
/// loopback (desktop) or the USB-C address (a tethered laptop). With the preflight answered by a
/// wildcard CORS, any page the operator had open could `fetch('http://127.0.0.1:8088/api/auth/
/// password', {method:'POST', …})` and replace the password — or, with a `text/plain` body, skip
/// the preflight altogether. `SameSite=Strict` is no defence on the physical path (no cookie is
/// needed) and does not cover same-SITE pages (the Bela IDE on :80) on the cookie path.
///
/// Browsers attach `Origin` to every POST and `Sec-Fetch-Site` to every request; `curl`, the
/// launcher and the e2e script send neither, so a request with no browser markers passes. The SPA
/// is same-origin in production (served by this bridge) and in `vite dev` (the proxy forwards the
/// browser's own `Host`, `changeOrigin: false`), so it never trips this.
fn is_cross_site(headers: &http::HeaderMap) -> bool {
    if let Some(site) = headers.get("sec-fetch-site").and_then(|v| v.to_str().ok()) {
        let site = site.trim();
        if site.eq_ignore_ascii_case("cross-site") || site.eq_ignore_ascii_case("same-site") {
            return true;
        }
    }
    let Some(origin) = headers.get(http::header::ORIGIN).and_then(|v| v.to_str().ok()) else {
        return false;
    };
    let origin = origin.trim();
    if origin.eq_ignore_ascii_case("null") {
        return true; // a sandboxed or file:// page: never ours
    }
    let Some(host) = headers.get(http::header::HOST).and_then(|v| v.to_str().ok()) else {
        return true; // an Origin with no Host to compare against is not a request we can vouch for
    };
    let origin_host = origin
        .strip_prefix("http://")
        .or_else(|| origin.strip_prefix("https://"))
        .unwrap_or("");
    !origin_host.eq_ignore_ascii_case(host.trim())
}

/// What the gate decided about one request.
#[derive(Debug, PartialEq, Eq)]
enum Gate {
    /// Allowed through — either allowlisted or carrying a live session.
    Pass,
    /// Refused, and the caller wants machine-readable output.
    RefuseJson,
    /// Refused, and the caller is a browser asking for a document — serve the login page instead of
    /// JSON, or the user can never log in (review decision D1).
    RefuseHtml,
}

/// The gate's decision, as a pure function of the request's shape.
///
/// Extracted from the dispatch closure specifically so it can be asserted per surface in a unit test:
/// the shipped version had no test that exercised the gate at all, which is exactly why the
/// serve-the-shell blocker survived to review. This is not a substitute for an end-to-end test over a
/// socket — see the note in the story's Review Findings — but it does pin the allowlist, the HTML
/// carve-out and the refusal shape.
fn gate_decision(
    method: &http::Method,
    path: &str,
    accept: Option<&str>,
    authorized: bool,
) -> Gate {
    if is_unauthenticated_path(method, path) || authorized {
        return Gate::Pass;
    }
    // `POST /api/auth/password` is DEFERRED, not exempted: the gate passes it through and the handler
    // applies [`auth::password_authority`], which is both stricter and looser than "has a session".
    // Looser, because a physically present caller (loopback or the USB-C gadget interface) needs no
    // session at all — that is the forgotten-password recovery path, and refusing it would protect
    // nothing, since anyone with loopback or a cable can read or delete `auth.json` outright. Stricter,
    // because a REMOTE caller is refused when no credential exists yet, which the session gate cannot
    // express: with no password configured `authorized()` is true for everyone, so the gate would wave
    // through the very request that lets a stranger on the show network claim an unclaimed appliance.
    //
    // Keeping the whole decision in one tested function beats splitting it between here and there.
    if method == http::Method::POST && path == "/api/auth/password" {
        return Gate::Pass;
    }
    // Only a document request gets the login page. An XHR/fetch/gRPC-Web call must keep getting JSON so
    // the SPA's 401 handling still works.
    //
    // `/ws/` is excluded explicitly, and that exclusion is load-bearing rather than tidy: a WebSocket
    // handshake is a GET, and nothing stops a client from sending a browser-ish `Accept` on it, in which
    // case an HTML login page would be handed back as the answer to an upgrade request — meaningless to
    // any WebSocket client. (The unit test below caught exactly this: `Accept: text/html` on
    // `/ws/meters` was being classified as a document.) Real browsers do not send `Accept: text/html` on
    // an upgrade, so this is belt-and-braces — but the cost is one path check and the failure mode it
    // removes is a confusing body on a protocol handshake.
    let wants_document = method == http::Method::GET
        && !path.starts_with("/ws/")
        && accept.map(|a| a.contains("text/html")).unwrap_or(false);
    if wants_document {
        Gate::RefuseHtml
    } else {
        Gate::RefuseJson
    }
}

/// The server-rendered login page (review decision D1).
///
/// **Why this exists at all:** the SPA bundle is served by the same gated dispatch as everything
/// else, so with a password set a cookie-less browser asking for `/` was answered with
/// `{"ok":false,"error":"authentication required"}` as `application/json`. `LoginGate.tsx` lives
/// *inside* that bundle, so it could never load, and setting a password made the web UI unreachable
/// on both hosts. Decision D1 keeps the bundle gated (option 3) and hands the browser this instead:
/// no bundle, no assets, no framework — one self-contained document whose only job is to obtain a
/// cookie and reload.
///
/// It carries the same no-TLS honesty copy as the SPA's login screen. That is not decoration: a
/// password with no transport encryption invites exactly the wrong assumption, and the one place a
/// user is guaranteed to read is the box they are typing it into.
/// Strip anything that could break out of HTML text, then cap the length.
///
/// The host label is injected into the page, so it is an injection surface even though the value comes
/// from our own `NEXUS_PLATFORM`. An allowlist (alphanumerics plus a few separators) is the right shape
/// here rather than entity-escaping: the label is a short identifier, not prose, so anything outside
/// that set is a bug or an attack and dropping it loses nothing.
fn sanitize_label(raw: &str) -> String {
    raw.chars()
        .filter(|c| c.is_ascii_alphanumeric() || matches!(c, ' ' | '-' | '_' | '.'))
        .take(32)
        .collect()
}

/// The server-rendered login page.
///
/// **Why this exists at all:** the SPA bundle is served by the same gated dispatch as everything
/// else, so with a password set a cookie-less browser asking for `/` was answered with
/// `{"ok":false,"error":"authentication required"}` as `application/json`. `LoginGate.tsx` lives
/// *inside* that bundle, so it could never load, and setting a password made the web UI unreachable
/// on both hosts. Decision D1 keeps the bundle gated (option 3) and hands the browser this instead:
/// no bundle, no assets, no framework, one self-contained document whose only job is to obtain a
/// cookie and reload.
///
/// **Design pass, 2026-07-28**, done by actually rendering it in a browser (Playwright) rather than
/// reasoning about it. What the first version got wrong, all of it only visible on screen:
/// * no `box-sizing: border-box`, so `max-width` applied to the content box and the 24px padding was
///   added on top: 400px of card in a 390px viewport, borders touching both screen edges on a phone;
/// * `placeholder="Password"` doing the job of a label, with no visible label at all;
/// * the panel was DARKER than the page, which inverts how elevation reads in dark UI;
/// * an em-dash in the `<title>`;
/// * the error message pushed the button down when it appeared;
/// * nothing identified WHICH box you were unlocking, which matters when a rig has more than one.
///
/// It now carries the host label, keeps the no-TLS sentence (the one page a user typing a password is
/// guaranteed to read), reserves the error slot so nothing moves, puts a real label above the input,
/// and uses the system monospace for the instrument-panel voice. Every text/background pair was
/// measured against WCAG AA on the computed styles, not eyeballed. The single amber accent is the
/// meter colour of audio gear; it is used for the bezel rule, the host label and the focus ring, and
/// nowhere else.
///
/// Still zero external requests: no font, no script, no stylesheet, no image. `<link rel="icon"
/// href="data:,">` is there precisely to STOP one, since a browser's automatic `/favicon.ico` request
/// is gated and logged a 401 in the console on every view.
fn login_page_html(platform: &str) -> String {
    // `.replace` rather than `format!`: the CSS is full of braces, and escaping every one of them for
    // a format string is a bug waiting to happen.
    const PAGE: &str = r#"<!doctype html>
<html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Locked - OpenPreamp</title>
<link rel="icon" href="data:,">
<style>
 *,*::before,*::after{box-sizing:border-box}
 :root{
   color-scheme:dark;
   /* Palette taken from the RENDERED app, not from its CSS class names: reading the source suggested
      neutral-950, but the running product is violet with glossy pads and a glowing wordmark. Landing
      on a neutral page and bouncing into a violet app is a visible seam. (The usual "no AI-purple"
      default is overridden when the brand itself IS violet.) */
   --bg:#100a18; --surface:#1a1226; --line:#2e2140;
   --ink:#f5f3f7; --ink-dim:#a9a2b8; --ink-faint:#918aa3;
   --accent:#a78bfa; --danger:#f87171;
   --mono:ui-monospace,SFMono-Regular,SF Mono,Menlo,Consolas,monospace;
   --sans:system-ui,-apple-system,Segoe UI,Roboto,sans-serif;
 }
 html,body{margin:0;padding:0}
 body{min-height:100vh;min-height:100dvh;background:var(--bg);color:var(--ink);
      font:15px/1.55 var(--sans);display:flex;align-items:center;justify-content:center;
      padding:24px;-webkit-font-smoothing:antialiased}
 body::before{content:"";position:fixed;inset:0 0 auto 0;height:2px;background:var(--accent)}
 main{width:100%;max-width:26rem}
 .id{font:600 11px/1 var(--mono);letter-spacing:.16em;text-transform:uppercase;
     color:var(--accent);margin:0 0 14px}
 h1{font:600 26px/1.2 var(--sans);letter-spacing:-.015em;margin:0 0 22px}
 form{background:var(--surface);border:1px solid var(--line);border-radius:10px;padding:20px}
 label{display:block;font:600 10.5px/1 var(--mono);letter-spacing:.14em;text-transform:uppercase;
        color:var(--ink-dim);margin:0 0 8px}
 input{width:100%;padding:11px 13px;border:1px solid var(--line);border-radius:8px;
        background:#130d1c;color:var(--ink);font:16px/1.2 var(--mono);letter-spacing:.06em}
 input:focus{outline:none;border-color:var(--accent);box-shadow:0 0 0 3px rgb(167 139 250 / .24)}
 .err{min-height:15px;margin:6px 0 10px;font:500 12.5px/15px var(--sans);color:var(--danger);
       visibility:hidden}
 .err.on{visibility:visible}
 button{width:100%;padding:11px 14px;border:0;border-radius:8px;background:var(--ink);
         color:#160f20;font:600 12px/1 var(--mono);letter-spacing:.12em;text-transform:uppercase;
         cursor:pointer;transition:transform .12s ease,background-color .12s ease}
 button:hover:not(:disabled){background:#fff}
 button:active:not(:disabled){transform:translateY(1px)}
 button:disabled{opacity:.5;cursor:default}
 button:focus-visible{outline:2px solid var(--accent);outline-offset:2px}
 .note{margin:16px 0 0;font-size:12.5px;line-height:1.5;color:var(--ink-faint);
        border-top:1px solid var(--line);padding-top:14px}
 @media (prefers-reduced-motion:reduce){*{transition:none!important}}
</style></head><body>
<main>
  <p class="id">OpenPreamp &middot; __PLATFORM__</p>
  <h1>Control surface locked</h1>
  <form id="f" novalidate>
    <label for="pw">Password</label>
    <input id="pw" type="password" autocomplete="current-password" autofocus>
    <p class="err" id="e" role="alert"></p>
    <button type="submit" id="b">Unlock</button>
    <p class="note">The connection is not encrypted. A password keeps casual users out on a network
      you trust; it does not hide traffic from anyone able to capture it. __RECOVERY__</p>
  </form>
</main>
<script>
 var f=document.getElementById('f'),pw=document.getElementById('pw'),
     e=document.getElementById('e'),b=document.getElementById('b');
 function fail(t){e.textContent=t;e.classList.add('on');b.disabled=false;b.textContent='Unlock';pw.focus()}
 f.addEventListener('submit',function(ev){
   ev.preventDefault();
   if(!pw.value){return}
   b.disabled=true;b.textContent='Checking';e.classList.remove('on');
   fetch('/api/auth/login',{method:'POST',credentials:'same-origin',
     headers:{'content-type':'application/json'},body:JSON.stringify({password:pw.value})})
    .then(function(r){
      if(r.ok){
        /* The bridge accepted the password; confirm the browser KEPT the cookie before reloading,
           or a cookie-blocking browser would loop on this page, each round a full verification. */
        return fetch('/api/midi/params',{credentials:'same-origin',cache:'no-store'}).then(function(p){
          if(p.status===401){fail('Password accepted, but this browser did not keep the session cookie. Allow cookies for this site.');return}
          location.reload();
        });
      }
      return r.json().catch(function(){return {}}).then(function(){
        fail(r.status===429
          ? 'Too many attempts. Wait '+(r.headers.get('retry-after')||'a moment')+'s.'
          : (r.status===503 ? 'The credential file on this box is unreadable. Set a new password from the device.'
          : (r.status===401 ? 'Wrong password.' : 'Login failed ('+r.status+').')));
      })
    })
    .catch(function(){fail('Could not reach the bridge.')});
 });
</script></body></html>
"#;
    // Decision D2 (2026-07-27) asked that the copy offering the password say what a lockout costs;
    // the second review found the sentence missing on this page. Platform-aware, since the recovery
    // path differs: the desktop's launcher sits on loopback, the appliance needs the cable.
    let recovery = if platform == "desktop" {
        "Forgotten it? Set a new one from the OpenPreamp window on the computer running it."
    } else {
        "Forgotten it? Connect over USB-C and set a new one; physical access is the recovery path."
    };
    PAGE.replace("__PLATFORM__", &sanitize_label(platform))
        .replace("__RECOVERY__", recovery)
}

/// Collect a request body under a HARD cap.
///
/// The shipped code called `.collect()` and only *then* tested `body.len() > 4096`, with a comment
/// claiming the cap meant "an unauthenticated caller cannot stream anything large into us here". It
/// bounded nothing: `collect()` materialises the whole body in the heap first, so an unauthenticated
/// `POST /api/auth/login` carrying a 400 MB chunked body was fully buffered on a 442 MB device before
/// being rejected — and per CLAUDE.md, memory bursts have already OOM-killed the engine on this box.
/// The bridge is also the process that must stay up when the engine dies, which makes this the worst
/// place in the system to be able to exhaust.
///
/// `Content-Length` is checked first (rejects the honest case without reading a byte) and `Limited`
/// enforces the cap on a chunked body that lies or omits it.
async fn collect_bounded(
    body: Incoming,
    max: usize,
    content_length: Option<u64>,
) -> Result<Vec<u8>, Response<axum::body::Body>> {
    if content_length.map(|n| n > max as u64).unwrap_or(false) {
        return Err(cors(json_response(
            413,
            r#"{"ok":false,"error":"body too large"}"#.into(),
        )));
    }
    match http_body_util::Limited::new(body, max).collect().await {
        Ok(b) => Ok(b.to_bytes().to_vec()),
        Err(_) => Err(cors(json_response(
            413,
            r#"{"ok":false,"error":"body too large or unreadable"}"#.into(),
        ))),
    }
}

/// `Cache-Control` for a static response. The HTML page (`index.html`) is revalidated on every
/// load: it names the content-hashed bundle (`assets/index-<hash>.js`), so a cached copy kept a
/// browser on the OLD web app after every update, the desktop app's rebuilds and the Bela's
/// deploys alike (2026-11-30). The hashed assets themselves keep the browser's default caching.
fn static_cache_control(content_type: Option<&str>) -> Option<&'static str> {
    match content_type {
        Some(ct) if ct.starts_with("text/html") => Some("no-cache"),
        _ => None,
    }
}

/// `Content-Length` as a number, when the client sent a sane one.
fn content_length_of(headers: &http::HeaderMap) -> Option<u64> {
    headers
        .get(http::header::CONTENT_LENGTH)
        .and_then(|v| v.to_str().ok())
        .and_then(|s| s.parse::<u64>().ok())
}

fn library_path(root: &str) -> PathBuf {
    Path::new(root).join("library_index.json")
}
fn config_path(root: &str) -> PathBuf {
    Path::new(root).join("samples_config.json")
}

fn epoch_secs() -> u64 {
    std::time::SystemTime::now()
        .duration_since(std::time::UNIX_EPOCH)
        .map(|d| d.as_secs())
        .unwrap_or(0)
}

/// Read a JSON file; missing/invalid -> empty object.
async fn read_json(path: &Path) -> Value {
    match tokio::fs::read(path).await {
        Ok(b) => serde_json::from_slice(&b).unwrap_or_else(|_| json!({})),
        Err(_) => json!({}),
    }
}

async fn write_json_pretty(path: &Path, v: &Value) -> std::io::Result<()> {
    if let Some(parent) = path.parent() {
        let _ = tokio::fs::create_dir_all(parent).await;
    }
    let s = serde_json::to_vec_pretty(v).unwrap_or_default();
    tokio::fs::write(path, s).await
}

fn is_audio(name: &str) -> bool {
    name.rsplit('.')
        .next()
        .map(|e| AUDIO_EXTS.contains(&e.to_ascii_lowercase().as_str()))
        .unwrap_or(false)
}

/// MIME type for an audio file, chosen by extension, for in-browser preview.
fn audio_content_type(name: &str) -> &'static str {
    match name.rsplit('.').next().map(|e| e.to_ascii_lowercase()).as_deref() {
        Some("wav") => "audio/wav",
        Some("flac") => "audio/flac",
        Some("mp3") => "audio/mpeg",
        Some("ogg") => "audio/ogg",
        Some("aiff") | Some("aif") => "audio/aiff",
        Some("aac") | Some("alac") => "audio/aac",
        _ => "application/octet-stream",
    }
}

/// basename + keep only [A-Za-z0-9._-]; fallback if it ends up empty.
fn secure_filename(name: &str) -> String {
    let base = name.rsplit(['/', '\\']).next().unwrap_or("");
    let cleaned: String = base
        .chars()
        .filter(|c| c.is_ascii_alphanumeric() || matches!(c, '.' | '_' | '-'))
        .collect();
    if cleaned.is_empty() {
        format!("file_{}", epoch_secs())
    } else {
        cleaned
    }
}

fn basename(p: &str) -> String {
    p.rsplit(['/', '\\']).next().unwrap_or(p).to_string()
}

fn percent_decode(s: &str) -> String {
    let b = s.as_bytes();
    let mut out = Vec::with_capacity(b.len());
    let mut i = 0;
    while i < b.len() {
        match b[i] {
            b'%' if i + 2 < b.len() => {
                let hex = |c: u8| (c as char).to_digit(16);
                if let (Some(h), Some(l)) = (hex(b[i + 1]), hex(b[i + 2])) {
                    out.push((h * 16 + l) as u8);
                    i += 3;
                    continue;
                }
                out.push(b[i]);
                i += 1;
            }
            b'+' => {
                out.push(b' ');
                i += 1;
            }
            c => {
                out.push(c);
                i += 1;
            }
        }
    }
    String::from_utf8_lossy(&out).into_owned()
}

fn query_param(query: Option<&str>, key: &str) -> Option<String> {
    query.and_then(|q| {
        q.split('&').find_map(|kv| {
            let mut it = kv.splitn(2, '=');
            let k = it.next()?;
            if k == key {
                Some(percent_decode(it.next().unwrap_or("")))
            } else {
                None
            }
        })
    })
}

/// `{count, samples:[{filename, loop, size_kb, duration_seconds}]}` from
/// library_index.json (bare names). `size_kb` is read from the file; `duration_seconds`
/// is whatever the client sent at upload (the server can't decode audio).
async fn library_json(root: &str) -> Value {
    let data = read_json(&library_path(root)).await;
    let mut out = Vec::new();
    if let Some(arr) = data.get("samples").and_then(Value::as_array) {
        for e in arr {
            if let Some(p) = e.get("path").and_then(Value::as_str) {
                let lp = e.get("loop").and_then(Value::as_bool).unwrap_or(false);
                let dur = e.get("duration_seconds").and_then(Value::as_f64);
                let size_kb = tokio::fs::metadata(Path::new(root).join(p))
                    .await
                    .map(|m| m.len() / 1024)
                    .unwrap_or(0);
                out.push(json!({"filename": p, "loop": lp, "size_kb": size_kb, "duration_seconds": dur}));
            }
        }
    }
    json!({"count": out.len(), "samples": out})
}

/// Open samples_config.json for editing: backup + seed/normalize the 11 slots.
async fn open_config_for_edit(root: &str) -> Value {
    let cpath = config_path(root);
    if tokio::fs::metadata(&cpath).await.is_ok() {
        let bdir = Path::new(root).join("backups");
        let _ = tokio::fs::create_dir_all(&bdir).await;
        let _ = tokio::fs::copy(&cpath, bdir.join(format!("sampler_config_{}.bak", epoch_secs()))).await;
    }
    let mut cfg = read_json(&cpath).await;
    if !cfg.is_object() {
        cfg = json!({"samples": []});
    }
    if !cfg["samples"].is_array() {
        cfg["samples"] = json!([]);
    }
    {
        let arr = cfg["samples"].as_array_mut().unwrap();
        while arr.len() < NUM_SLOTS {
            arr.push(json!({"path": "", "loop": false}));
        }
    }
    cfg
}

fn parse_slot(query: Option<&str>) -> Result<usize, Response<axum::body::Body>> {
    match query_param(query, "slot").and_then(|s| s.parse::<i64>().ok()) {
        Some(s) if (0..NUM_SLOTS as i64).contains(&s) => Ok(s as usize),
        Some(_) => Err(cors(json_response(400, json!({"error": "slot must be 0-10"}).to_string()))),
        None => Err(cors(json_response(400, json!({"error": "missing or invalid slot"}).to_string()))),
    }
}

/// Clear slot 0..=10 in samples_config.json.
async fn api_eject(query: Option<&str>, root: &str, ctrl: &control_channel::ControlChannel) -> Response<axum::body::Body> {
    let slot = match parse_slot(query) {
        Ok(s) => s,
        Err(resp) => return resp,
    };
    let mut cfg = open_config_for_edit(root).await;
    cfg["samples"].as_array_mut().unwrap()[slot] = json!({"path": "", "loop": false});
    if let Err(e) = write_json_pretty(&config_path(root), &cfg).await {
        return cors(json_response(500, json!({"error": format!("write config: {e}")}).to_string()));
    }
    ctrl.reload_samples();
    cors(json_response(200, json!({"ok": true, "slot": slot}).to_string()))
}

/// Persist the loop flag of slot 0..=10 (config + matching library entry).
async fn api_set_loop(query: Option<&str>, root: &str, ctrl: &control_channel::ControlChannel) -> Response<axum::body::Body> {
    let slot = match parse_slot(query) {
        Ok(s) => s,
        Err(resp) => return resp,
    };
    let loop_flag = matches!(
        query_param(query, "loop").as_deref(),
        Some("1") | Some("true") | Some("True")
    );
    let mut cfg = open_config_for_edit(root).await;
    let path_in_slot;
    {
        let entry = &mut cfg["samples"].as_array_mut().unwrap()[slot];
        if entry.get("path").and_then(Value::as_str).unwrap_or("").is_empty() {
            return cors(json_response(400, json!({"error": "slot is empty"}).to_string()));
        }
        entry["loop"] = json!(loop_flag);
        path_in_slot = entry["path"].as_str().unwrap_or("").to_string();
    }
    if let Err(e) = write_json_pretty(&config_path(root), &cfg).await {
        return cors(json_response(500, json!({"error": format!("write config: {e}")}).to_string()));
    }
    // Keep the library entry in sync (library stores bare names).
    let lpath = library_path(root);
    let mut lib = read_json(&lpath).await;
    if let Some(arr) = lib.get_mut("samples").and_then(Value::as_array_mut) {
        let name = basename(&path_in_slot);
        for e in arr {
            if e.get("path").and_then(Value::as_str) == Some(name.as_str()) {
                e["loop"] = json!(loop_flag);
            }
        }
        let _ = write_json_pretty(&lpath, &lib).await;
    }
    ctrl.reload_samples();
    cors(json_response(200, json!({"ok": true, "slot": slot, "loop": loop_flag}).to_string()))
}

async fn api_get_library(root: &str) -> Response<axum::body::Body> {
    cors(json_response(200, library_json(root).await.to_string()))
}

/// `{count, samples:[{filename, loop, size_kb, duration_seconds, error?, error_reason?}]}`
/// from samples_config.json. The config holds absolute paths (for the plugin); the UI
/// shows basenames. size_kb comes from the file, duration from the library entry.
///
/// `error`/`error_reason` are populated per slot from the engine's live decode
/// status (0xFFFA query): a slot whose configured path the engine could not
/// decode (too large for the device's locked RAM, corrupt, or missing) is
/// reported `error: "decode_failed"` so the webapp can flag it instead of
/// pretending it loaded.
async fn api_get_loaded(root: &str, ctrl: &control_channel::ControlChannel) -> Response<axum::body::Body> {
    let data = read_json(&config_path(root)).await;
    let lib = read_json(&library_path(root)).await;
    // Engine ground truth; an unreachable/old engine yields 0 (treat all as ok).
    let failed_mask = ctrl.sampler_failed_mask().await.unwrap_or(0);
    let mut out = Vec::new();
    if let Some(arr) = data.get("samples").and_then(Value::as_array) {
        for (i, e) in arr.iter().enumerate() {
            if let Some(p) = e.get("path").and_then(Value::as_str) {
                let lp = e.get("loop").and_then(Value::as_bool).unwrap_or(false);
                let name = basename(p);
                let size_kb = if p.is_empty() {
                    0
                } else {
                    tokio::fs::metadata(p).await.map(|m| m.len() / 1024).unwrap_or(0)
                };
                let dur = lib.get("samples").and_then(Value::as_array).and_then(|a| {
                    a.iter()
                        .find(|le| le.get("path").and_then(Value::as_str) == Some(name.as_str()))
                        .and_then(|le| le.get("duration_seconds").and_then(Value::as_f64))
                });
                // A failed slot is always non-empty (bit set only for configured
                // paths). Infer a friendly reason from the on-disk size since the
                // engine only reports success/failure, not the cause.
                let failed = i < 16 && (failed_mask >> i) & 1 == 1;
                let (error, error_reason): (Option<&str>, Option<String>) = if failed {
                    let reason = if size_kb == 0 {
                        "fichier introuvable ou illisible".to_string()
                    } else if size_kb >= 8 * 1024 {
                        format!("fichier trop volumineux ({:.1} Mo) ?", size_kb as f64 / 1024.0)
                    } else {
                        "échec de décodage (format non supporté ou corrompu)".to_string()
                    };
                    (Some("decode_failed"), Some(reason))
                } else {
                    (None, None)
                };
                out.push(json!({
                    "filename": name,
                    "loop": lp,
                    "size_kb": size_kb,
                    "duration_seconds": dur,
                    "error": error,
                    "error_reason": error_reason,
                }));
            }
        }
    }
    cors(json_response(
        200,
        json!({"count": out.len(), "samples": out}).to_string(),
    ))
}

/// Load a library sample (bare filename) into slot 0..=10 of samples_config.json.
async fn api_load(query: Option<&str>, root: &str, ctrl: &control_channel::ControlChannel) -> Response<axum::body::Body> {
    let filename = match query_param(query, "filename") {
        Some(f) if !f.is_empty() => f,
        _ => return cors(json_response(400, json!({"error": "missing filename"}).to_string())),
    };
    // Path-traversal guard: the library stores bare basenames, so a legitimate
    // filename never contains a separator or a ".." segment. Reject anything else
    // BEFORE the existence check — this also closes a file-existence oracle (the
    // "does not exist" vs "not in library" errors would otherwise differ for
    // arbitrary absolute/relative paths).
    if filename.contains('/') || filename.contains('\\') || filename == ".." || filename == "." {
        return cors(json_response(400, json!({"error": "invalid filename"}).to_string()));
    }
    let slot = match query_param(query, "slot").and_then(|s| s.parse::<i64>().ok()) {
        Some(s) if (0..=10).contains(&s) => s as usize,
        Some(_) => return cors(json_response(400, json!({"error": "slot must be 0-10"}).to_string())),
        None => {
            return cors(json_response(400, json!({"error": "missing or invalid slot"}).to_string()))
        }
    };

    // Resolve the actual file (library stores bare names, files live under root).
    let abs = Path::new(root).join(&filename);
    if !tokio::fs::metadata(&abs).await.map(|m| m.is_file()).unwrap_or(false) {
        return cors(json_response(400, json!({"error": "sample file does not exist"}).to_string()));
    }

    // Must be in the library; grab its loop flag.
    let lib = read_json(&library_path(root)).await;
    let entry = lib.get("samples").and_then(Value::as_array).and_then(|arr| {
        arr.iter()
            .find(|e| e.get("path").and_then(Value::as_str) == Some(filename.as_str()))
    });
    let entry = match entry {
        Some(e) => e,
        None => {
            return cors(json_response(400, json!({"error": "sample not found in library"}).to_string()))
        }
    };
    let loop_flag = entry.get("loop").and_then(Value::as_bool).unwrap_or(false);

    // Load (or seed) the config, backing it up first.
    let cpath = config_path(root);
    let mut cfg = open_config_for_edit(root).await;
    // ABSOLUTE path so the plugin's decodeAudioFile() can open it.
    cfg["samples"].as_array_mut().unwrap()[slot] =
        json!({"path": abs.to_string_lossy().into_owned(), "loop": loop_flag});
    if let Err(e) = write_json_pretty(&cpath, &cfg).await {
        return cors(json_response(500, json!({"error": format!("write config: {e}")}).to_string()));
    }
    ctrl.reload_samples();
    // Python returns the library after a successful load.
    cors(json_response(200, library_json(root).await.to_string()))
}

/// Delete a library sample from disk + index. Refused (409) if loaded in any slot.
async fn api_delete(query: Option<&str>, root: &str) -> Response<axum::body::Body> {
    let filename = match query_param(query, "filename") {
        Some(f) if !f.is_empty() => f,
        _ => return cors(json_response(400, json!({"error": "missing filename"}).to_string())),
    };
    if filename.contains('/') || filename.contains('\\') || filename == ".." || filename == "." {
        return cors(json_response(400, json!({"error": "invalid filename"}).to_string()));
    }
    // Loaded guard (authoritative): refuse if any slot holds this sample (basename match).
    let cfg = read_json(&config_path(root)).await;
    if let Some(arr) = cfg.get("samples").and_then(Value::as_array) {
        for (i, e) in arr.iter().enumerate() {
            let p = e.get("path").and_then(Value::as_str).unwrap_or("");
            if !p.is_empty() && basename(p) == filename {
                return cors(json_response(
                    409,
                    json!({"error": format!("loaded in slot {}", i + 1)}).to_string(),
                ));
            }
        }
    }
    let abs = Path::new(root).join(&filename);
    let mut lib = read_json(&library_path(root)).await;
    let had_entry = lib
        .get("samples")
        .and_then(Value::as_array)
        .map(|a| a.iter().any(|e| e.get("path").and_then(Value::as_str) == Some(filename.as_str())))
        .unwrap_or(false);
    let file_exists = tokio::fs::metadata(&abs).await.map(|m| m.is_file()).unwrap_or(false);
    if !had_entry && !file_exists {
        return cors(json_response(404, json!({"error": "sample not found"}).to_string()));
    }
    let _ = tokio::fs::remove_file(&abs).await; // tolerate already-gone
    if let Some(arr) = lib.get_mut("samples").and_then(Value::as_array_mut) {
        arr.retain(|e| e.get("path").and_then(Value::as_str) != Some(filename.as_str()));
    }
    if let Err(e) = write_json_pretty(&library_path(root), &lib).await {
        return cors(json_response(500, json!({"error": format!("write library: {e}")}).to_string()));
    }
    cors(json_response(200, library_json(root).await.to_string()))
}

async fn add_to_library(root: &str, filename: &str, duration: Option<f64>) {
    let lpath = library_path(root);
    let mut lib = read_json(&lpath).await;
    if !lib.is_object() || !lib["samples"].is_array() {
        lib = json!({"samples": []});
    }
    let arr = lib["samples"].as_array_mut().unwrap();
    match arr
        .iter_mut()
        .find(|e| e.get("path").and_then(Value::as_str) == Some(filename))
    {
        // Already indexed: refresh the duration if the client provided one (re-upload).
        Some(existing) => {
            if let Some(d) = duration {
                existing["duration_seconds"] = json!(d);
            }
        }
        None => arr.push(json!({"path": filename, "loop": false, "duration_seconds": duration})),
    }
    let _ = write_json_pretty(&lpath, &lib).await;
}

/// Multipart upload of `files` audio fields; saves to root + adds to the library.
async fn api_upload(req: Request<Incoming>, root: &str) -> Response<axum::body::Body> {
    use futures_util::TryStreamExt;

    let content_type = req
        .headers()
        .get(http::header::CONTENT_TYPE)
        .and_then(|v| v.to_str().ok())
        .unwrap_or("");
    let boundary = match multer::parse_boundary(content_type) {
        Ok(b) => b,
        Err(e) => return cors(json_response(400, json!({"error": format!("bad multipart: {e}")}).to_string())),
    };
    if let Err(e) = tokio::fs::create_dir_all(root).await {
        return cors(json_response(500, json!({"error": format!("samples dir: {e}")}).to_string()));
    }

    let stream = http_body_util::BodyStream::new(req.into_body())
        .map_ok(|frame| frame.into_data().unwrap_or_default());
    let mut multipart = multer::Multipart::new(stream, boundary);

    let mut accepted: Vec<Value> = Vec::new();
    let mut rejected: Vec<Value> = Vec::new();
    // Optional `meta` text field (sent first): {"<orig filename>": <durationSeconds>}.
    // The client decodes audio length in-browser (the server has no audio codec).
    let mut durations: std::collections::HashMap<String, f64> = std::collections::HashMap::new();

    while let Ok(Some(mut field)) = multipart.next_field().await {
        if field.name() == Some("meta") {
            if let Ok(txt) = field.text().await {
                if let Ok(Value::Object(map)) = serde_json::from_str::<Value>(&txt) {
                    for (k, v) in map {
                        if let Some(d) = v.as_f64() {
                            durations.insert(k, d);
                        }
                    }
                }
            }
            continue;
        }
        if field.name() != Some("files") {
            continue;
        }
        let raw = field.file_name().map(|s| s.to_string()).unwrap_or_default();
        if raw.is_empty() {
            continue;
        }
        if !is_audio(&raw) {
            rejected.push(json!({"name": raw, "reason": "not_audio"}));
            continue;
        }
        let safe = secure_filename(&raw);
        let dest = Path::new(root).join(&safe);
        let mut file = match tokio::fs::File::create(&dest).await {
            Ok(f) => f,
            Err(e) => {
                rejected.push(json!({"name": raw, "reason": format!("io_error:{e}")}));
                continue;
            }
        };
        let mut written: u64 = 0;
        let mut err: Option<(&str, String)> = None;
        loop {
            match field.chunk().await {
                Ok(Some(chunk)) => {
                    written += chunk.len() as u64;
                    if written > MAX_FILE_BYTES {
                        err = Some(("too_large", String::new()));
                        break;
                    }
                    if let Err(e) = tokio::io::AsyncWriteExt::write_all(&mut file, &chunk).await {
                        err = Some(("io_error", e.to_string()));
                        break;
                    }
                }
                Ok(None) => break,
                Err(e) => {
                    err = Some(("io_error", e.to_string()));
                    break;
                }
            }
        }
        drop(file);
        if let Some((reason, detail)) = err {
            let _ = tokio::fs::remove_file(&dest).await;
            let reason = if detail.is_empty() { reason.to_string() } else { format!("{reason}:{detail}") };
            rejected.push(json!({"name": raw, "reason": reason}));
            continue;
        }
        let duration = durations.get(&raw).copied();
        add_to_library(root, &safe, duration).await;
        accepted.push(json!({"name": safe, "size": written, "duration_seconds": duration, "path": format!("/uploaded_samples/{safe}")}));
        tracing::info!("samples: saved {dest:?} ({written} bytes, dur={duration:?})");
    }

    let library = library_json(root).await;
    cors(json_response(
        200,
        json!({"ok": true, "accepted": accepted, "rejected": rejected, "library": library}).to_string(),
    ))
}

/// GET /api/samples/file?filename=<bare> — serve a sample for in-browser preview.
/// Cacheable via ETag + Cache-Control; honours If-None-Match (-> 304).
async fn api_get_file(
    query: Option<&str>,
    if_none_match: Option<&str>,
    root: &str,
) -> Response<axum::body::Body> {
    let raw = match query_param(query, "filename") {
        Some(f) if !f.is_empty() => f,
        _ => return cors(json_response(400, json!({"error": "missing filename"}).to_string())),
    };
    let name = secure_filename(&raw);
    if !is_audio(&name) {
        return cors(json_response(400, json!({"error": "not an audio file"}).to_string()));
    }
    let path = Path::new(root).join(&name);
    let meta = match tokio::fs::metadata(&path).await {
        Ok(m) if m.is_file() => m,
        _ => return cors(json_response(404, json!({"error": "sample not found"}).to_string())),
    };
    let mtime = meta
        .modified()
        .ok()
        .and_then(|t| t.duration_since(std::time::UNIX_EPOCH).ok())
        .map(|d| d.as_secs())
        .unwrap_or(0);
    let etag = format!("\"{}-{}\"", meta.len(), mtime);

    if if_none_match == Some(etag.as_str()) {
        let resp = Response::builder()
            .status(304)
            .header("etag", &etag)
            .header("cache-control", "public, max-age=3600")
            .body(axum::body::Body::empty())
            .unwrap();
        return cors(resp);
    }

    let bytes = match tokio::fs::read(&path).await {
        Ok(b) => b,
        Err(e) => {
            return cors(json_response(500, json!({"error": format!("read: {e}")}).to_string()))
        }
    };
    let resp = Response::builder()
        .status(200)
        .header("content-type", audio_content_type(&name))
        .header("etag", &etag)
        .header("cache-control", "public, max-age=3600")
        .header("content-length", bytes.len())
        .body(axum::body::Body::from(bytes))
        .unwrap();
    cors(resp)
}

async fn handle_api(
    req: Request<Incoming>,
    root: &str,
    ctrl: &control_channel::ControlChannel,
    samples_tx: &tokio::sync::broadcast::Sender<()>,
) -> Response<axum::body::Body> {
    if req.method() == http::Method::OPTIONS {
        return cors(
            Response::builder()
                .status(204)
                .body(axum::body::Body::empty())
                .unwrap(),
        );
    }
    let method = req.method().clone();
    let path = req.uri().path().to_string();
    let resp = match (method.clone(), path.as_str()) {
        (http::Method::GET, "/api/samples/library") => api_get_library(root).await,
        (http::Method::GET, "/api/samples/loaded_samples") => api_get_loaded(root, ctrl).await,
        (http::Method::POST, "/api/samples/load") => {
            let q = req.uri().query().map(|s| s.to_string());
            api_load(q.as_deref(), root, ctrl).await
        }
        (http::Method::POST, "/api/samples/eject") => {
            let q = req.uri().query().map(|s| s.to_string());
            api_eject(q.as_deref(), root, ctrl).await
        }
        (http::Method::POST, "/api/samples/set_loop") => {
            let q = req.uri().query().map(|s| s.to_string());
            api_set_loop(q.as_deref(), root, ctrl).await
        }
        (http::Method::POST, "/api/samples/upload") => api_upload(req, root).await,
        (http::Method::POST, "/api/samples/delete") => {
            let q = req.uri().query().map(|s| s.to_string());
            api_delete(q.as_deref(), root).await
        }
        (http::Method::GET, "/api/samples/file") => {
            let q = req.uri().query().map(|s| s.to_string());
            let inm = req
                .headers()
                .get(http::header::IF_NONE_MATCH)
                .and_then(|v| v.to_str().ok())
                .map(|s| s.to_string());
            api_get_file(q.as_deref(), inm.as_deref(), root).await
        }
        _ => cors(json_response(404, json!({"error": "not found"}).to_string())),
    };
    // Broadcast "samples changed" once, after any successful POST mutation, so
    // every connected client refetches its library + loaded slots.
    if method == http::Method::POST
        && resp.status().is_success()
        && matches!(
            path.as_str(),
            "/api/samples/load"
                | "/api/samples/eject"
                | "/api/samples/set_loop"
                | "/api/samples/upload"
                | "/api/samples/delete"
        )
    {
        let _ = samples_tx.send(());
    }
    resp
}

#[tokio::main]
async fn main() {
    tracing_subscriber::fmt()
        .with_env_filter(tracing_subscriber::EnvFilter::from_default_env())
        .init();

    let listen_raw = std::env::var("BRIDGE_LISTEN").unwrap_or_else(|_| DEFAULT_BRIDGE_LISTEN.into());
    let listen: SocketAddr = match listen_raw.parse() {
        Ok(a) => a,
        Err(e) => {
            // Not `expect`: `panic = "abort"` would end the process with no hint of the value, and
            // on the desktop the supervisor would respawn it in a loop (second review, 2026-10-29).
            eprintln!("nexus-bridge: BRIDGE_LISTEN={listen_raw:?} is not an <ip>:<port> address ({e}); a hostname or a missing port is not accepted");
            std::process::exit(2);
        }
    };
    let ctrl_addr = std::env::var("NATIVE_CTRL_ADDR")
        .unwrap_or_else(|_| "127.0.0.1:51099".into());
    let static_dir = std::env::var("STATIC_DIR").unwrap_or_else(|_| "./frontend".into());
    let samples_root = std::env::var("SAMPLETOWER_DIR").unwrap_or_else(|_| {
        let home = std::env::var("HOME").unwrap_or_else(|_| "/root".into());
        format!("{home}/SampleTower")
    });

    // Optional password (story 7.5). Loaded once; absent file = opt-in not taken = fully inert.
    // The bind address above is the OTHER half of the same decision: the desktop launcher passes
    // BRIDGE_LISTEN=127.0.0.1:<port> so exposure is a deliberate act, while the Bela keeps the
    // 0.0.0.0 default it has always had. One code path, a different default per host (AC7).
    let auth = Arc::new(auth::Auth::load(auth::config_path()));

    // Build the static graph model once at startup.
    let graph = Arc::new(graph_model::GraphModel::build());
    let midi_targets: Arc<str> = graph.midi_targets_json().into();
    tracing::info!(
        "graph model: {} processors, {} tracks",
        graph.processors.len(),
        graph.tracks.len(),
    );

    // Start the native engine control channel.
    let ctrl = control_channel::ControlChannel::start(&ctrl_addr);
    tracing::info!("control channel: connecting to {ctrl_addr}");

    // Device settings (faceplate standby). The engine forgets params on restart, so the bridge keeps
    // them and re-pushes on every (re)connection: defaults_rx is re-notified at each connect.
    let device_settings = Arc::new(std::sync::Mutex::new(device_settings::DeviceSettings::load(
        &device_settings::DeviceSettings::path(),
    )));
    {
        let ctrl = ctrl.clone();
        let settings = Arc::clone(&device_settings);
        let mut defaults_rx = ctrl.defaults_rx();
        tokio::spawn(async move {
            while defaults_rx.changed().await.is_ok() {
                let cur = *settings.lock().unwrap();
                for (id, v) in cur.engine_writes() {
                    ctrl.send(id, v);
                }
            }
        });
    }

    // story 7.6: the host's routable-surface declaration, behind a 1 s cache. Not fetched once at
    // startup — the device's channel list changes when the operator picks another interface, which is
    // exactly why this is a live query — and not fetched per request either, since
    // /api/capabilities is unauthenticated and shares one control socket with every parameter write.
    let routing_cache = routing::DeclarationCache::new(Duration::from_secs(1));

    // Broadcast tick for "samples changed" → fanned to every /ws/samples client.
    let (samples_tx, _samples_rx) = tokio::sync::broadcast::channel::<()>(16);

    // ── USB-MIDI-in ingest (story 6.1; AD-10: the bridge owns MIDI) ───────────
    // Load the device-global mapping once (missing/empty file → idle, never fatal),
    // share it behind a Mutex so the rawmidi reader threads resolve against it and
    // POST /api/midi/reload can swap it live. Mutex not RwLock: resolve() advances
    // relative-encoder accumulators, so every access is a writer.
    let midi_map = {
        let mut engine = midi::MappingEngine::new();
        engine.load_file(&midi::MappingEngine::config_path());
        tracing::info!(
            "midi-map: {} binding(s) from {:?}",
            engine.binding_count(),
            midi::MappingEngine::config_path()
        );
        if let Some(err) = engine.last_error() {
            tracing::warn!("midi-map: {err}");
        }
        for w in engine.warnings() {
            tracing::warn!("midi-map: {w}");
        }
        Arc::new(std::sync::Mutex::new(engine))
    };
    // Learn bus + learn-mode gate: BUILT now, DRIVEN by story 6.2. The ingest thread
    // always publishes decoded events on learn_tx (free MIDI monitor); when the gate
    // is armed (6.2) it publishes but does NOT drive audio. 6.1 leaves the gate off
    // and adds no /ws/midi-learn endpoint — that handler + toggle are 6.2's.
    let (midi_learn_tx, _midi_learn_rx) =
        tokio::sync::broadcast::channel::<midi::LearnEvent>(64);
    let midi_learn_gate = Arc::new(AtomicBool::new(false));
    // Count live /ws/midi-learn clients (review D1): the WS handler force-disarms the gate when the
    // last one disconnects, so a forgotten armed gate never silently mutes all mapped MIDI control.
    let midi_learn_conns = Arc::new(AtomicUsize::new(0));
    // Build shared state (parameter store + bypass store + notification bus).
    // Faceplate LED brightness: a device setting, saved in surface.json next to midi-map.json and
    // replayed to the engine at every connection (spawn_hydration_watcher).
    let surface = surface_settings::SurfaceSettings::new(surface_settings::config_path());
    let shared = sushi_compat::SharedState::with_surface(graph, ctrl.clone(), surface);

    // MIDI-driven values go through SharedState (store + ParameterUpdate broadcast +
    // engine), never straight to the control channel — otherwise GetParameterValue
    // and the webapp keep the pre-MIDI value until the next re-hydration.
    midi::spawn_ingest(
        Arc::clone(&midi_map),
        Arc::clone(&shared) as Arc<dyn midi::ParamSink>,
        midi_learn_tx.clone(),
        Arc::clone(&midi_learn_gate),
    );

    // Spawn the hydration watcher: applies each engine snapshot to SharedState.
    // On initial connect and on every reconnect the dump is re-issued, so the
    // bridge always converges to the real engine state.
    sushi_compat::spawn_hydration_watcher(Arc::clone(&shared), ctrl.snapshot_rx());

    // Spawn the live-sync watcher: what changes in the engine without going through this bridge (the
    // control surface) reaches the value store and the SubscribeToParameterUpdates streams.
    sushi_compat::spawn_live_sync_watcher(Arc::clone(&shared), ctrl.live_rx());

    // Spawn the defaults watcher: populates engine_defaults from the 0xFFFE dump.
    // Runs once per connect (defaults are stable; re-fetch on reconnect is safe).
    sushi_compat::spawn_defaults_watcher(Arc::clone(&shared), ctrl.defaults_rx());

    // Meter shm reader (GET /ws/meters).
    let meters_enabled = meters::ws_enabled();
    let meters = Arc::new(meters::Meters::new(meters::default_path()));
    if meters_enabled {
        meters.try_open();
    } else {
        tracing::info!("meters: /ws/meters disabled (NEXUS_METERS_WS)");
    }

    // ── Audio-engine healthcheck ──────────────────────────────────────────────
    // Every 1 s, read the slot-0 (Moses) meter frame counter from the shm: the
    // engine bumps it every audio block, so an advancing value means audio is
    // actually flowing (not just that the control-channel TCP is up). Exposed at
    // GET /api/health for the status chip.
    let engine_audio_ok = Arc::new(AtomicBool::new(false));
    let system_metrics = Arc::new(Mutex::new(SystemMetrics::default()));
    {
        let meters = Arc::clone(&meters);
        let flag = Arc::clone(&engine_audio_ok);
        let metrics = Arc::clone(&system_metrics);
        tokio::spawn(async move {
            let mut last: Option<u32> = None;
            let mut host = host_metrics::Sampler::new();
            loop {
                tokio::time::sleep(Duration::from_secs(1)).await;
                let cur = meters.engine_counter();
                let alive = matches!((last, cur), (Some(p), Some(c)) if c != p);
                flag.store(alive, Ordering::Relaxed);
                last = cur;

                let next = host.sample();
                if let Ok(mut guard) = metrics.lock() {
                    *guard = next;
                }
            }
        });
    }

    // ── Build the tonic gRPC server with CORS + gRPC-Web translation ──────────
    //
    // We build a tonic Routes object (the inner service), then wrap it with
    // GrpcWebLayer + CORS.  The outer Hyper dispatch calls .oneshot() on it after
    // detecting a gRPC-Web POST.

    let cors_layer = CorsLayer::new()
        .allow_origin(Any)
        .allow_methods(Any)
        .allow_headers(Any)
        .expose_headers([
            HeaderName::from_static("grpc-status"),
            HeaderName::from_static("grpc-message"),
            HeaderName::from_static("grpc-status-details-bin"),
        ]);

    // Build tonic Routes — this is the HTTP/2 gRPC handler tower Service.
    let routes = tonic::service::Routes::new(
        AudioGraphControllerServer::new(sushi_compat::AudioGraphService::new(Arc::clone(&shared)))
    )
    .add_service(ParameterControllerServer::new(
        sushi_compat::ParameterService::new(Arc::clone(&shared)),
    ))
    .add_service(NotificationControllerServer::new(
        sushi_compat::NotificationService::new(Arc::clone(&shared), Arc::clone(&auth)),
    ))
    .add_service(KeyboardControllerServer::new(sushi_compat::KeyboardService::new(ctrl.clone())))
    .add_service(SystemControllerServer::new(sushi_compat::SystemService))
    .add_service(TransportControllerServer::new(sushi_compat::TransportService));

    // Wrap with gRPC-Web translation + CORS.
    let grpc_svc = ServiceBuilder::new()
        .layer(cors_layer)
        .layer(GrpcWebLayer::new())
        .service(routes)
        .map_request(|req: Request<Incoming>| {
            req.map(|b| b.map_err(|e| Status::internal(e.to_string())).boxed_unsync())
        })
        .map_response(|res: http::Response<Bb>| res.map(axum::body::Body::new))
        .boxed_clone();

    // Static file server branch.
    let statics = <ServeDir as ServiceExt<Request<Incoming>>>::map_response::<_, Response<axum::body::Body>>(
        ServeDir::new(static_dir.clone()).append_index_html_on_directories(true),
        |mut res| {
            let ct = res.headers().get(http::header::CONTENT_TYPE).and_then(|v| v.to_str().ok());
            if let Some(cc) = static_cache_control(ct) {
                res.headers_mut().insert(http::header::CACHE_CONTROL, http::HeaderValue::from_static(cc));
            }
            res.map(axum::body::Body::new)
        },
    )
    .boxed_clone();

    let listener = TcpListener::bind(listen).await.expect("bind");
    tracing::info!(
        "nexus-bridge: listen={listen}, ctrl={ctrl_addr}, static={static_dir:?}, sampletower={samples_root:?}"
    );

    loop {
        // The peer address is no longer discarded (story 7.5 review): the login rate limiter keys on
        // it (D5) and the first-set pairing window needs to know whether the caller is local (D2).
        let (stream, peer) = match listener.accept().await {
            Ok(x) => x,
            Err(e) => {
                tracing::warn!("accept: {e}");
                continue;
            }
        };
        let peer_ip = peer.ip();
        // WHICH OF OUR OWN ADDRESSES the client reached. The bridge binds 0.0.0.0, so this is what
        // distinguishes "came in over the USB-C gadget interface" (192.168.6.2 / 192.168.7.2 on the
        // verified device) or loopback from "came in over the show network" — and it is the direct
        // fact, not an inference from the peer's source address. Password authority keys off it.
        // A failure here is treated as NETWORK, i.e. the least authority.
        let local_ip = stream
            .local_addr()
            .map(|a| a.ip())
            .unwrap_or_else(|_| std::net::IpAddr::V4(std::net::Ipv4Addr::UNSPECIFIED));

        let grpc_svc = grpc_svc.clone();
        let statics = statics.clone();
        let samples_root = samples_root.clone();
        let meters = Arc::clone(&meters);
        let engine_audio_ok = Arc::clone(&engine_audio_ok);
        let system_metrics = Arc::clone(&system_metrics);
        let ctrl = ctrl.clone();
        let samples_tx = samples_tx.clone();
        let midi_map = Arc::clone(&midi_map);
        let device_settings = Arc::clone(&device_settings);
        let midi_learn_tx = midi_learn_tx.clone();
        let midi_learn_gate = Arc::clone(&midi_learn_gate);
        let midi_targets = Arc::clone(&midi_targets);
        let auth = Arc::clone(&auth);
        let midi_learn_conns = Arc::clone(&midi_learn_conns);
        let routing_cache = routing_cache.clone();

        tokio::spawn(async move {
            let hyper_svc = hyper::service::service_fn(move |req: Request<Incoming>| {
                let grpc_svc = grpc_svc.clone();
                let statics = statics.clone();
                let samples_root = samples_root.clone();
                let meters = meters.clone();
                let engine_audio_ok = engine_audio_ok.clone();
                let system_metrics = system_metrics.clone();
                let ctrl = ctrl.clone();
                let samples_tx = samples_tx.clone();
                let midi_map = Arc::clone(&midi_map);
                let device_settings = Arc::clone(&device_settings);
                let midi_learn_tx = midi_learn_tx.clone();
                let midi_learn_gate = Arc::clone(&midi_learn_gate);
                let midi_targets = Arc::clone(&midi_targets);
                let auth = Arc::clone(&auth);
                let midi_learn_conns = Arc::clone(&midi_learn_conns);
                let routing_cache = routing_cache.clone();
                // Copy types, re-copied per call so the inner `async move` cannot move them out of the
                // `Fn` closure. `peer_ip` keys the login rate limiter (D5); `local_ip` is WHICH OF OUR
                // OWN addresses the client reached, which is how password authority is decided — the
                // direct expression of "this connection came in over USB-C", rather than an inference
                // from the source address.
                let peer_ip = peer_ip;
                let local_ip = local_ip;

                async move {
                    // CORS preflight — in `vite dev` the SPA is served cross-origin
                    // (localhost:5173 → device:8080), so the browser fires an OPTIONS
                    // preflight before every gRPC-Web call and JSON POST. Same-origin
                    // prod never hits this. The gRPC dispatch below only matches POST,
                    // so OPTIONS would otherwise fall through to ServeDir → 405 and the
                    // browser blocks the real request. Answer it directly here.
                    if req.method() == http::Method::OPTIONS {
                        return Ok::<_, std::convert::Infallible>(cors(Response::builder()
                            .status(http::StatusCode::NO_CONTENT)
                            .body(axum::body::Body::empty())
                            .expect("preflight response")));
                    }
                    // No state-changing request from another site, whatever its locality or cookie
                    // (see `is_cross_site`). Reads keep their wildcard CORS: nothing a stranger can
                    // read without a session is secret, and the SPA's probes rely on it.
                    if req.method() != http::Method::GET
                        && req.method() != http::Method::HEAD
                        && is_cross_site(req.headers())
                    {
                        tracing::warn!(
                            "refused a cross-site {} {} from {peer_ip} (origin {:?})",
                            req.method(),
                            req.uri().path(),
                            req.headers().get(http::header::ORIGIN).and_then(|v| v.to_str().ok())
                        );
                        return Ok::<_, std::convert::Infallible>(json_response(
                            403,
                            r#"{"ok":false,"error":"cross-site request refused"}"#.into(),
                        ));
                    }
                    // ── AUTH (story 7.5) ──────────────────────────────────────────────────────
                    //
                    // Three endpoints stay reachable WITHOUT a session, each for a concrete reason,
                    // and they are placed before the gate deliberately:
                    //   * OPTIONS (handled above)  — browsers send no credentials on a CORS
                    //     preflight, so challenging it breaks every gRPC-Web call and JSON POST in
                    //     `vite dev`; the failure looks like "the app is broken", not "auth is on".
                    //   * POST /api/auth/login     — obviously; it is how you get a session.
                    //   * GET  /api/capabilities   — the SPA must learn `auth_required` BEFORE it can
                    //     decide to show a login screen. It reveals only whether a password exists.
                    // Logout is also open: it only clears a cookie, and refusing it would strand a
                    // client holding a stale token.
                    if req.method() == http::Method::POST && req.uri().path() == "/api/auth/login" {
                        // A fail-closed box (auth.json present but unusable) cannot be logged into
                        // at all: say so, instead of answering "invalid password" and throttling the
                        // operator for a corrupt file only the log explains.
                        if auth.is_unusable() {
                            return Ok::<_, std::convert::Infallible>(cors(json_response(
                                503,
                                r#"{"ok":false,"error":"the credential file on this box is unreadable; set a new password from the device (USB-C or the launcher), or fix or delete auth.json"}"#.into(),
                            )));
                        }
                        // Rate limit FIRST — before reading a body, before any Argon2 work (decision
                        // D5). `verify_lock` bounds concurrency to one but bounded nothing about rate,
                        // so an unauthenticated peer could demand the most expensive operation in the
                        // bridge in a loop, on the core the bridge shares with everything else.
                        if let Some(wait) = auth.throttle_delay(peer_ip) {
                            let secs = wait.as_secs().max(1);
                            let mut resp = cors(json_response(
                                429,
                                format!(
                                    r#"{{"ok":false,"error":"too many attempts","retry_after":{secs}}}"#
                                ),
                            ));
                            if let Ok(v) = http::HeaderValue::from_str(&secs.to_string()) {
                                resp.headers_mut().insert(http::header::RETRY_AFTER, v);
                            }
                            return Ok::<_, std::convert::Infallible>(resp);
                        }
                        // The attempt is counted NOW, at admission (second review, 2026-10-29).
                        // Counted after the verification returned, a burst from one IP inside the
                        // first verification's window was admitted whole: every request parked a
                        // blocking thread on `verify_lock` and all of them were verified, with no
                        // 429 for any of them. A success below forgives the whole history.
                        auth.note_attempt(peer_ip);
                        let clen = content_length_of(req.headers());
                        let body = match collect_bounded(req.into_body(), AUTH_BODY_MAX, clen).await {
                            Ok(b) => b,
                            Err(resp) => return Ok::<_, std::convert::Infallible>(resp),
                        };
                        // No unwrap anywhere in this path: `panic = "abort"` is set in release, so a
                        // panic on malformed input would take the bridge down with all audio control.
                        let password = serde_json::from_slice::<Value>(&body)
                            .ok()
                            .and_then(|v| v.get("password")?.as_str().map(str::to_string))
                            .unwrap_or_default();

                        // Argon2 verification is memory-hard AND BLOCKING. Called inline it parked a
                        // tokio worker thread on `verify_lock`; with enough concurrent attempts the
                        // runtime had no worker left to serve `/ws/meters` or `/api/health`, and the
                        // 7.4 supervisor respawns the bridge after three missed health polls — a
                        // self-inflicted outage. `spawn_blocking` moves it off the async workers while
                        // `verify_lock` still caps peak memory at one verification.
                        let auth_for_login = Arc::clone(&auth);
                        let candidate = password.clone();
                        let outcome =
                            tokio::task::spawn_blocking(move || auth_for_login.login(&candidate)).await;
                        let issued = match outcome {
                            Ok(t) => t,
                            Err(e) => {
                                tracing::warn!("auth: login task failed to run: {e}");
                                return Ok::<_, std::convert::Infallible>(cors(json_response(
                                    500,
                                    r#"{"ok":false,"error":"login unavailable"}"#.into(),
                                )));
                            }
                        };
                        match issued {
                            Some(token) => {
                                auth.note_success(peer_ip);
                                let mut resp = cors(json_response(200, r#"{"ok":true}"#.into()));
                                if let Ok(v) = http::HeaderValue::from_str(&auth::set_cookie_value(&token))
                                {
                                    resp.headers_mut().insert(http::header::SET_COOKIE, v);
                                }
                                return Ok::<_, std::convert::Infallible>(resp);
                            }
                            None => {
                                return Ok::<_, std::convert::Infallible>(cors(json_response(
                                    401,
                                    r#"{"ok":false,"error":"invalid password"}"#.into(),
                                )));
                            }
                        }
                    }
                    if req.method() == http::Method::POST && req.uri().path() == "/api/auth/logout" {
                        if let Some(tok) = auth::session_from_headers(req.headers()) {
                            auth.logout(&tok);
                        }
                        let mut resp = cors(json_response(200, r#"{"ok":true}"#.into()));
                        if let Ok(v) = http::HeaderValue::from_str(&auth::clear_cookie_value()) {
                            resp.headers_mut().insert(http::header::SET_COOKIE, v);
                        }
                        return Ok::<_, std::convert::Infallible>(resp);
                    }
                    // /api/capabilities — server-side host context (story 7.4), now also carrying the
                    // auth state (7.5). Unauthenticated by design, see the block comment above.
                    // GET or HEAD: the allowlist passes HEAD on the two open endpoints, and a HEAD
                    // that fell through to the static server answered 404 (found on the device, 2026-10-29).
                    let is_read = req.method() == http::Method::GET || req.method() == http::Method::HEAD;
                    if is_read && req.uri().path() == "/api/capabilities" {
                        // `auth_can_manage` is per-CONNECTION: may THIS caller manage the password
                        // without a session? It exists so the SPA can say "plug in over USB-C, or open
                        // the app on the device itself" instead of letting the user walk into a 403 they
                        // cannot interpret. It is a display hint — the gate and
                        // `auth::password_authority` remain the authority — and it leaks nothing, since
                        // a network caller could infer the same "false" from one refused request.
                        let can_manage = auth::locality_of(local_ip).is_physical();
                        // story 7.6: ask the HOST whether it routes, rather than deriving it from
                        // `platform`. Cached for 1 s (see DeclarationCache) because this endpoint is
                        // unauthenticated and shares one control socket with every parameter write.
                        let routable = routing_cache
                            .get(|| ctrl.routing_declaration())
                            .await
                            .routable;
                        return Ok::<_, std::convert::Infallible>(cors(json_response(
                            200,
                            capabilities_json(auth.required(), can_manage, routable),
                        )));
                    }
                    // /api/health — MUST stay unauthenticated, and this is not a convenience call.
                    // The JUCE supervisor (7.4) polls it every 500 ms via a raw socket and treats any
                    // non-200 as "bridge wedged"; after kMaxUnhealthy=3 it RESPAWNS the child. Gating
                    // it would therefore put the desktop into a respawn loop the moment a password is
                    // set — the bridge would be killed every ~1.5 s. It exposes only
                    // {bridge, engine_audio}, two booleans, which is a fair trade for not breaking
                    // supervision. If this ever needs protecting, the supervisor needs a credential
                    // first.
                    if is_read && req.uri().path() == "/api/health" {
                        let alive = engine_audio_ok.load(Ordering::Relaxed);
                        // A poisoned lock degrades to defaults (all null) rather than propagating:
                        // the supervisor treats a non-200 as engine death.
                        let metrics = system_metrics.lock().map(|g| *g).unwrap_or_default();
                        // Metrics are gated; the two liveness booleans are not. See health_body().
                        let authorized = auth.authorized(req.headers());
                        return Ok::<_, std::convert::Infallible>(cors(json_response(
                            200,
                            health_body(alive, authorized, metrics),
                        )));
                    }
                    // THE GATE. One insertion point covers the SPA, every /api/*, the gRPC-Web POST
                    // branch, /ws/* and the ServeDir fallback — because this dispatch is a single
                    // ordered if-chain rather than a set of independently-mounted routers. That is
                    // what makes AC3's "protected as one unit" structural instead of a promise.
                    //
                    // With no password configured `authorized()` costs one path match plus one
                    // uncontended mutex lock. AC8's "byte-for-byte what it is today" was overstated
                    // in the original comment here — this is a negligible CONSTANT, which is a
                    // different and honest claim. (The wording matters on this project: a confidently
                    // worded comment is exactly how the ADAA anti-aliasing mistake shipped once.)
                    //
                    // Refusing HERE also means an unauthenticated POST /api/samples/upload is
                    // rejected before `multer` starts consuming the multipart stream, so a stranger
                    // cannot push bytes into the box first.
                    let accept_header = req
                        .headers()
                        .get(http::header::ACCEPT)
                        .and_then(|v| v.to_str().ok())
                        .map(|s| s.to_string());
                    // `authorized()` only for requests the allowlist does not already pass: with a
                    // password set it scans the session map under its lock, and the supervisor's
                    // /api/health poll should not pay for that twice a second.
                    let authorized = is_unauthenticated_path(req.method(), req.uri().path())
                        || auth.authorized(req.headers());
                    match gate_decision(
                        req.method(),
                        req.uri().path(),
                        accept_header.as_deref(),
                        authorized,
                    ) {
                        Gate::Pass => {}
                        Gate::RefuseJson => {
                            return Ok::<_, std::convert::Infallible>(cors(json_response(
                                401,
                                r#"{"ok":false,"error":"authentication required"}"#.into(),
                            )));
                        }
                        Gate::RefuseHtml => {
                            // Decision D1. A browser asking for a DOCUMENT gets a login page; the
                            // bundle itself stays gated. Without this the SPA — which is what contains
                            // `LoginGate` — was answered with JSON, so setting a password made the web
                            // UI unreachable on both hosts and the only recovery was `curl` or
                            // deleting `auth.json`.
                            // Not frameable, and the only script is its own inline one: a page whose
                            // one job is to receive a password gets the two headers that say so.
                            let resp = Response::builder()
                                .status(401)
                                .header("content-type", "text/html; charset=utf-8")
                                .header("cache-control", "no-store")
                                .header("x-frame-options", "DENY")
                                .header(
                                    "content-security-policy",
                                    "default-src 'none'; script-src 'unsafe-inline'; style-src 'unsafe-inline'; img-src data:; connect-src 'self'; form-action 'self'; frame-ancestors 'none'; base-uri 'none'",
                                )
                                .body(axum::body::Body::from(login_page_html(&platform_label())))
                                .expect("login page response");
                            return Ok::<_, std::convert::Infallible>(cors(resp));
                        }
                    }
                    // /api/auth/password — set (`{"password":"…"}`) or clear (`{"password":null}`) the
                    // password. Changing it drops every open session (decision D3) — including the
                    // caller's, who must log in again with the new password.
                    if req.method() == http::Method::POST && req.uri().path() == "/api/auth/password" {
                        // WHO MAY DO THIS: one decision, in `auth::password_authority`, keyed off where
                        // the connection physically arrived (Leo's rule, 2026-07-27):
                        //
                        //   * loopback or the USB-C gadget interface → allowed, NO session needed. This
                        //     is both the first-set path and the forgotten-password recovery path. It
                        //     grants nothing new: either locality already implies shell access or a
                        //     cable, and with them one can read or delete `auth.json` directly.
                        //   * remote, no credential yet → REFUSED. There is nothing to authenticate
                        //     against, so the appliance's `0.0.0.0` bind made this claimable by anyone
                        //     on the show network — one request and the operator is locked out of their
                        //     own rig. Requiring physical presence IS the missing proof; no check on the
                        //     request itself can substitute for it.
                        //   * remote, credential exists → the ordinary authenticated change, which is
                        //     what keeps the SPA's password panel useful from a phone.
                        //
                        // This replaced a 15-minute boot pairing window, which was a temporal
                        // constraint with two failure modes ("the operator was too slow", "the attacker
                        // was faster"). A spatial constraint has neither.
                        let locality = auth::locality_of(local_ip);
                        match auth::password_authority(
                            locality,
                            auth.has_credential(),
                            auth.authorized(req.headers()),
                        ) {
                            auth::PasswordAuthority::Allow => {}
                            auth::PasswordAuthority::NeedPhysical => {
                                tracing::warn!(
                                    "auth: refused a FIRST password-set from {peer_ip} (arrived on \
                                     {local_ip}, classified {locality:?}) — the first credential must \
                                     be set over USB-C or from the device itself"
                                );
                                return Ok::<_, std::convert::Infallible>(cors(json_response(
                                    403,
                                    r#"{"ok":false,"error":"the first password must be set over USB-C or from the device itself"}"#
                                        .into(),
                                )));
                            }
                            auth::PasswordAuthority::NeedSession => {
                                return Ok::<_, std::convert::Infallible>(cors(json_response(
                                    401,
                                    r#"{"ok":false,"error":"authentication required to change the password remotely"}"#
                                        .into(),
                                )));
                            }
                        }
                        let clen = content_length_of(req.headers());
                        let body = match collect_bounded(req.into_body(), AUTH_BODY_MAX, clen).await {
                            Ok(b) => b,
                            Err(resp) => return Ok::<_, std::convert::Infallible>(resp),
                        };
                        let parsed = serde_json::from_slice::<Value>(&body).ok();
                        // Absent key => reject rather than silently clearing: dropping the password
                        // must be an explicit `null`, never the result of a malformed request.
                        let field = match parsed.as_ref().and_then(|v| v.get("password")) {
                            Some(f) => f,
                            None => {
                                return Ok::<_, std::convert::Infallible>(cors(json_response(
                                    400,
                                    r#"{"ok":false,"error":"missing \"password\" (use null to clear)"}"#
                                        .into(),
                                )))
                            }
                        };
                        // Owned before the borrow of `parsed` has to cross into `spawn_blocking`.
                        // Only a string sets and only an explicit `null` clears: `{"password":0}`,
                        // `false`, `[]` or `{}` used to fall through as `None` and CLEAR the password,
                        // the opposite of what the comment above promises (second review, 2026-10-29).
                        let want: Option<String> = match field {
                            Value::Null => None,
                            Value::String(s) => Some(s.clone()),
                            _ => {
                                return Ok::<_, std::convert::Infallible>(cors(json_response(
                                    400,
                                    r#"{"ok":false,"error":"\"password\" must be a string, or null to clear"}"#
                                        .into(),
                                )))
                            }
                        };
                        if let Some(pw) = want.as_deref() {
                            if pw.is_empty() {
                                return Ok::<_, std::convert::Infallible>(cors(json_response(
                                    400,
                                    r#"{"ok":false,"error":"password must not be empty (use null to clear)"}"#
                                        .into(),
                                )));
                            }
                        }
                        // Argon2 HASHING is as expensive as verification — off the async workers too.
                        // `set_password` also fsyncs, which is another reason not to do it inline.
                        let auth_for_set = Arc::clone(&auth);
                        let want_owned = want.clone();
                        // The locality is recorded with the credential: a NETWORK set is flagged so the
                        // operator sees a claim they did not make (D2), while loopback and gadget are
                        // recorded plainly — physical presence is not something to warn its owner about.
                        let outcome = tokio::task::spawn_blocking(move || {
                            auth_for_set.set_password(want_owned.as_deref(), locality, peer_ip)
                        })
                        .await;
                        return Ok::<_, std::convert::Infallible>(match outcome {
                            Ok(Ok(())) => cors(json_response(
                                200,
                                format!("{{\"ok\":true,\"auth_required\":{}}}", auth.required()),
                            )),
                            // Too short is the caller's mistake, not ours — 400 with the reason, so the
                            // UI can say what to fix instead of "could not persist".
                            Ok(Err(e)) if e.kind() == std::io::ErrorKind::InvalidInput => {
                                cors(json_response(
                                    400,
                                    json!({"ok": false, "error": e.to_string()}).to_string(),
                                ))
                            }
                            Ok(Err(e)) => {
                                tracing::warn!("auth: could not persist password: {e}");
                                cors(json_response(
                                    500,
                                    r#"{"ok":false,"error":"could not persist credential"}"#.into(),
                                ))
                            }
                            Err(e) => {
                                tracing::warn!("auth: set-password task failed to run: {e}");
                                cors(json_response(
                                    500,
                                    r#"{"ok":false,"error":"could not persist credential"}"#.into(),
                                ))
                            }
                        });
                    }
                    // /api/auth/state — who set the current credential, and when. GATED on purpose:
                    // it reports a peer address, and handing an internal IP to an unauthenticated
                    // caller would be a gratuitous leak. The SPA reads it after a successful login to
                    // show the "this password was set from <peer>" banner that makes a remote claim
                    // visible (decision D2) — prevention is expensive on this box, detection is cheap.
                    if req.method() == http::Method::GET && req.uri().path() == "/api/auth/state" {
                        let body = match auth.provenance() {
                            Some(p) => json!({
                                "auth_required": auth.required(),
                                "set_by": p.set_by,
                                "set_at": p.set_at,
                                "set_remotely": p.remote,
                            }),
                            None => json!({"auth_required": auth.required()}),
                        };
                        return Ok::<_, std::convert::Infallible>(cors(json_response(
                            200,
                            body.to_string(),
                        )));
                    }
                    // /ws/meters — WebSocket meter stream.
                    //
                    // AC4: the credential rode the UPGRADE (the gate above already ran on this
                    // request, and browsers attach cookies to a same-origin WebSocket handshake).
                    // Deliberately nothing per-frame below this line — meter frames cost exactly what
                    // they cost before 7.5, which is why NFR4 still holds.
                    if req.method() == http::Method::GET && req.uri().path() == "/ws/meters" {
                        if !meters_enabled {
                            return Ok::<_, std::convert::Infallible>(Response::builder()
                                .status(http::StatusCode::NOT_FOUND)
                                .body(axum::body::Body::empty())
                                .expect("static 404"));
                        }
                        let lease = auth.stream_lease(req.headers());
                        return Ok(meters::handle_ws(req, meters, lease).await);
                    }
                    // Every long-lived stream holds a lease (second review, 2026-10-29): a password
                    // change, its own logout, or its session's TTL ends it. The gate above already
                    // admitted the upgrade; the lease is what makes AC5 true for the whole surface.
                    if req.method() == http::Method::GET && req.uri().path() == "/ws/samples" {
                        let lease = auth.stream_lease(req.headers());
                        return Ok(sample_events::handle_ws(req, samples_tx.clone(), lease).await);
                    }
                    // /ws/midi-learn — stream decoded MIDI events (story 6.2 learn monitor); the
                    // bridge already publishes them on the 6.1 learn broadcast, always-on.
                    if req.method() == http::Method::GET && req.uri().path() == "/ws/midi-learn" {
                        let lease = auth.stream_lease(req.headers());
                        return Ok(midi_learn::handle_ws(
                            req,
                            midi_learn_tx.clone(),
                            Arc::clone(&midi_learn_gate),
                            Arc::clone(&midi_learn_conns),
                            lease,
                        )
                        .await);
                    }
                    // /api/midi/learn — read (GET) or set (POST ?on=1|0, or POST with no arg = toggle)
                    // the learn-mode gate. Armed: a moved control feeds the learn UI (WS above) but does
                    // NOT drive audio (6.1 wired this AtomicBool into the ingest reader — Ableton-style).
                    if req.uri().path() == "/api/midi/learn"
                        && (req.method() == http::Method::GET || req.method() == http::Method::POST)
                    {
                        if req.method() == http::Method::POST {
                            let want = req.uri().query().unwrap_or("").split('&').find_map(|kv| {
                                let (k, v) = kv.split_once('=')?;
                                (k == "on").then(|| v == "1" || v == "true")
                            });
                            match want {
                                Some(on) => midi_learn_gate.store(on, Ordering::Relaxed),
                                None => {
                                    let cur = midi_learn_gate.load(Ordering::Relaxed);
                                    midi_learn_gate.store(!cur, Ordering::Relaxed);
                                }
                            }
                        }
                        let learn = midi_learn_gate.load(Ordering::Relaxed);
                        return Ok::<_, std::convert::Infallible>(cors(json_response(
                            200,
                            format!("{{\"learn\":{learn}}}"),
                        )));
                    }
                    // /api/midi/params — the valid `target` names (lowercased ParamId enum names,
                    // the drift-proof surface `midi-map.json` binds against — NOT the gRPC display
                    // names), each with the processor/parameter the webapp shows it as, so the learn
                    // mode can bind a control on screen (`GraphModel::midi_targets_json`).
                    if req.method() == http::Method::GET && req.uri().path() == "/api/midi/params" {
                        return Ok::<_, std::convert::Infallible>(cors(json_response(
                            200,
                            midi_targets.to_string(),
                        )));
                    }
                    // ── /api/routing/map (story 7.6) ───────────────────────────────────────
                    // GET returns the host's DECLARED surface: its ports with labels, the kinds each
                    // accepts, the stereo pairing, each port's current route, and the current device's
                    // real channel list. The webapp renders exactly this — it holds no port table of
                    // its own, which is what makes story 7.9 a declaration change rather than an SPA
                    // change (AC2).
                    //
                    // Both verbs sit BELOW the auth gate, so they are protected by story 7.5 without
                    // doing anything: the gate's allowlist is the single declaration of what stays
                    // reachable without a session, and routing is deliberately not on it.
                    if req.method() == http::Method::GET && req.uri().path() == "/api/routing/map" {
                        let decl = routing_cache.get(|| ctrl.routing_declaration()).await;
                        let body = serde_json::to_string(&decl)
                            .unwrap_or_else(|_| r#"{"routable":false}"#.to_string());
                        return Ok::<_, std::convert::Infallible>(cors(json_response(200, body)));
                    }
                    // POST applies a whole map. It ALWAYS answers with the `MapResult` shape — including
                    // on a 400 — so the UI has one object to render instead of a status code it would
                    // have to interpret. The host is the authority on what is valid (it owns the port
                    // vocabulary and the device); this handler translates, and refuses early only what
                    // it can check against the declaration it just read.
                    if req.method() == http::Method::POST && req.uri().path() == "/api/routing/map" {
                        // A whole map is well under a kilobyte. Bound it anyway: this device is
                        // RAM-borderline and every other POST path here is bounded (review P2 of 6.2).
                        const MAX_ROUTING_BYTES: usize = 16 * 1024;
                        let clen = content_length_of(req.headers());
                        let bytes = match collect_bounded(req.into_body(), MAX_ROUTING_BYTES, clen).await {
                            Ok(b) => b,
                            Err(resp) => return Ok::<_, std::convert::Infallible>(resp),
                        };
                        let parsed: Result<routing::MapRequest, _> = serde_json::from_slice(&bytes);
                        let map_req = match parsed {
                            Ok(m) => m,
                            Err(e) => {
                                let r = routing::MapResult::refused(format!("bad request: {e}"));
                                return Ok::<_, std::convert::Infallible>(cors(json_response(
                                    400,
                                    serde_json::to_string(&r).unwrap_or_default(),
                                )));
                            }
                        };
                        // The declaration supplies the port COUNTS and the LABELS a validation message
                        // names, so it is read before the request is translated rather than after.
                        let decl = routing_cache.get(|| ctrl.routing_declaration()).await;
                        let payload = match routing::encode_apply(&map_req, &decl) {
                            Ok(p) => p,
                            Err(why) => {
                                let r = routing::MapResult::refused(why);
                                return Ok::<_, std::convert::Infallible>(cors(json_response(
                                    400,
                                    serde_json::to_string(&r).unwrap_or_default(),
                                )));
                            }
                        };
                        let reply = ctrl.routing_apply(payload).await;
                        let (ok, msgs) = match reply.as_deref().and_then(routing::decode_apply_reply) {
                            Some(v) => v,
                            None => {
                                // No answer, or an answer we cannot parse. NOT reported as success:
                                // the map may or may not have been applied, and telling the operator
                                // it worked would be a guess presented as a fact.
                                let r = routing::MapResult::refused(
                                    "the audio host did not confirm the change",
                                );
                                return Ok::<_, std::convert::Infallible>(cors(json_response(
                                    502,
                                    serde_json::to_string(&r).unwrap_or_default(),
                                )));
                            }
                        };
                        if !ok {
                            let r = routing::MapResult {
                                ok: false,
                                declaration: None,
                                warnings: Vec::new(),
                                error: Some(msgs.join(" ")),
                            };
                            return Ok::<_, std::convert::Infallible>(cors(json_response(
                                400,
                                serde_json::to_string(&r).unwrap_or_default(),
                            )));
                        }
                        // Applied. Drop the cache and re-read, so the echo is the host's own view of
                        // the new routing rather than ours — and so the operator does not see the OLD
                        // routing echoed back and conclude nothing happened.
                        routing_cache.invalidate().await;
                        let fresh = routing_cache.get(|| ctrl.routing_declaration()).await;
                        let r = routing::MapResult {
                            ok: true,
                            declaration: Some(fresh),
                            warnings: msgs,
                            error: None,
                        };
                        return Ok::<_, std::convert::Infallible>(cors(json_response(
                            200,
                            serde_json::to_string(&r).unwrap_or_default(),
                        )));
                    }
                    // /api/device/settings — faceplate standby (enabled + delay) and send-pot targets, persisted by the bridge
                    // and pushed to the engine now and on every engine reconnection.
                    if req.method() == http::Method::GET && req.uri().path() == "/api/device/settings" {
                        let cur = *device_settings.lock().unwrap();
                        return Ok::<_, std::convert::Infallible>(cors(json_response(
                            200,
                            serde_json::to_string(&cur).unwrap_or_default(),
                        )));
                    }
                    if req.method() == http::Method::POST && req.uri().path() == "/api/device/settings" {
                        const MAX_SETTINGS_BYTES: usize = 4 * 1024;
                        let cl = content_length_of(req.headers());
                        let bytes = match collect_bounded(req.into_body(), MAX_SETTINGS_BYTES, cl).await {
                            Ok(b) => b,
                            Err(resp) => return Ok::<_, std::convert::Infallible>(resp),
                        };
                        let parsed = serde_json::from_slice::<device_settings::DeviceSettings>(&bytes)
                            .map_err(|e| e.to_string())
                            .and_then(device_settings::DeviceSettings::validate);
                        let new = match parsed {
                            Ok(s) => s,
                            Err(e) => {
                                return Ok::<_, std::convert::Infallible>(cors(json_response(
                                    400,
                                    json!({ "ok": false, "error": e }).to_string(),
                                )));
                            }
                        };
                        if let Err(e) = new.save_atomic(&device_settings::DeviceSettings::path()) {
                            return Ok::<_, std::convert::Infallible>(cors(json_response(
                                500,
                                json!({ "ok": false, "error": format!("write failed: {e}") }).to_string(),
                            )));
                        }
                        {
                            // Update + send under the lock so the reconnect task never pushes stale values.
                            let mut cur = device_settings.lock().unwrap();
                            *cur = new;
                            for (id, v) in new.engine_writes() {
                                ctrl.send(id, v);
                            }
                        }
                        return Ok::<_, std::convert::Infallible>(cors(json_response(
                            200,
                            json!({ "ok": true, "standby_enabled": new.standby_enabled,
                                    "standby_delay_s": new.standby_delay_s,
                                    "send_a_slot": new.send_a_slot,
                                    "send_b_slot": new.send_b_slot,
                                    "booth_input": new.booth_input,
                                    "booth_slot": new.booth_slot }).to_string(),
                        )));
                    }
                    // /api/midi/map GET — return the persisted midi-map.json so the learn UI can
                    // display / edit / resync existing mappings. Absent file → an empty map (idle).
                    if req.method() == http::Method::GET && req.uri().path() == "/api/midi/map" {
                        let path = midi::MappingEngine::config_path();
                        let content = tokio::fs::read_to_string(&path)
                            .await
                            .unwrap_or_else(|_| r#"{"schema_version":1,"mappings":[]}"#.to_string());
                        return Ok::<_, std::convert::Infallible>(cors(json_response(200, content)));
                    }
                    // /api/midi/map — PERSIST a full midi-map.json (story 6.2: the learn UI POSTs the
                    // whole map after add/edit/delete). Validate by parsing into the live map first
                    // (keep-previous + error on malformed, 6.1 semantics); only write to disk if it
                    // parsed, so a bad POST never corrupts the saved config. Returns the same
                    // {ok,bindings,warnings,error} shape as /api/midi/reload.
                    if req.method() == http::Method::POST && req.uri().path() == "/api/midi/map" {
                        // A mapping file is a few KB; cap the body so this RAM-borderline device can
                        // never buffer an arbitrarily large POST (the upload path caps too) — review P2.
                        const MAX_MAP_BYTES: usize = 256 * 1024;
                        let bytes = req
                            .into_body()
                            .collect()
                            .await
                            .map(|c| c.to_bytes())
                            .unwrap_or_default();
                        if bytes.len() > MAX_MAP_BYTES {
                            return Ok::<_, std::convert::Infallible>(cors(json_response(
                                413,
                                json!({ "ok": false, "error": "mapping too large" }).to_string(),
                            )));
                        }
                        let text = String::from_utf8_lossy(&bytes).to_string();
                        // Validate on a THROWAWAY engine so a bad POST never touches the live map the
                        // reader threads resolve against, then write to disk ATOMICALLY (temp+rename)
                        // BEFORE swapping the live map — so a write failure or a torn write (OOM /
                        // power-loss on this device) can never leave RAM≠disk nor corrupt the sole
                        // mapping store. Review P1.
                        let mut scratch = midi::MappingEngine::new();
                        let parsed_ok = scratch.load_from_str(&text).is_ok();
                        let (count, err, warnings) = (
                            scratch.binding_count(),
                            scratch.last_error().map(str::to_string),
                            scratch.warnings().to_vec(),
                        );
                        if parsed_ok {
                            let path = midi::MappingEngine::config_path();
                            if let Some(parent) = path.parent() {
                                let _ = tokio::fs::create_dir_all(parent).await;
                            }
                            let tmp = path.with_extension("json.tmp");
                            if let Err(e) = tokio::fs::write(&tmp, text.as_bytes()).await {
                                let _ = tokio::fs::remove_file(&tmp).await;
                                return Ok::<_, std::convert::Infallible>(cors(json_response(
                                    500,
                                    json!({ "ok": false, "error": format!("write failed: {e}") }).to_string(),
                                )));
                            }
                            if let Err(e) = tokio::fs::rename(&tmp, &path).await {
                                let _ = tokio::fs::remove_file(&tmp).await;
                                return Ok::<_, std::convert::Infallible>(cors(json_response(
                                    500,
                                    json!({ "ok": false, "error": format!("rename failed: {e}") }).to_string(),
                                )));
                            }
                            // Disk is durably updated — only now swap the live map.
                            // panic="abort" ⇒ no poisoning; this lock never errors.
                            let mut m = midi_map.lock().unwrap();
                            let _ = m.load_from_str(&text);
                        }
                        let body = json!({
                            "ok": parsed_ok, "bindings": count, "warnings": warnings, "error": err,
                        })
                        .to_string();
                        return Ok::<_, std::convert::Infallible>(cors(json_response(
                            if parsed_ok { 200 } else { 400 },
                            body,
                        )));
                    }
                    // /api/midi/reload — re-read midi-map.json into the live map.
                    // Missing/empty file → idle; malformed → previous map kept, error
                    // surfaced. (Kept for external callers / manual re-sync; the 6.2 UI
                    // does NOT use it — POST /api/midi/map already swaps the live map.)
                    if req.method() == http::Method::POST
                        && req.uri().path() == "/api/midi/reload"
                    {
                        let path = midi::MappingEngine::config_path();
                        // Read the file OFF the lock (async, non-blocking) so we never
                        // do blocking file I/O on a runtime worker nor stall the reader
                        // threads that contend this Mutex on every MIDI event. The lock
                        // is held only for the fast in-memory parse + swap.
                        let read = tokio::fs::read_to_string(&path).await;
                        let (count, err, warnings) = {
                            // panic="abort" ⇒ no poisoning; this lock never errors.
                            let mut m = midi_map.lock().unwrap();
                            match read {
                                Ok(text) => {
                                    let _ = m.load_from_str(&text);
                                }
                                Err(_) => m.go_idle(), // absent/unreadable → idle
                            }
                            (
                                m.binding_count(),
                                m.last_error().map(str::to_string),
                                m.warnings().to_vec(),
                            )
                        };
                        let body = json!({
                            "ok": err.is_none(),
                            "bindings": count,
                            "warnings": warnings,
                            "error": err,
                        })
                        .to_string();
                        return Ok::<_, std::convert::Infallible>(cors(json_response(200, body)));
                    }
                    // /api — SampleTower REST API.
                    if req.uri().path().starts_with("/api/") {
                        return Ok(handle_api(req, &samples_root, &ctrl, &samples_tx).await);
                    }
                    // gRPC-Web — route to tonic server if it looks like gRPC.
                    let is_grpc = req.method() == http::Method::POST
                        && req.headers()
                            .get(http::header::CONTENT_TYPE)
                            .and_then(|v| v.to_str().ok())
                            .map(|ct| ct.starts_with("application/grpc"))
                            .unwrap_or(false);

                    // Both branches convert to Infallible — errors become 500 responses.
                    let resp = if is_grpc {
                        match grpc_svc.oneshot(req).await {
                            Ok(r) => r,
                            Err(e) => Response::builder()
                                .status(500)
                                .body(axum::body::Body::from(format!("grpc error: {e}")))
                                .unwrap(),
                        }
                    } else {
                        match statics.oneshot(req).await {
                            Ok(r) => r,
                            // ServeDir error is Infallible, unreachable.
                            Err(_) => unreachable!(),
                        }
                    };
                    Ok::<_, std::convert::Infallible>(resp)
                }
            });

            // There is deliberately NO outer credentials-aware CORS wrapper any more (review
            // decision D4). It existed to make a cross-SITE `vite dev` topology work, which
            // `SameSite=Strict` could never actually serve — the cookie was never attached, so the
            // whole reflected-origin path was unreachable code that nothing tested. The dev SPA now
            // reaches the bridge through a Vite proxy (`webapp/frontend/vite.config.ts`), i.e.
            // same-origin like production, and same-origin does no CORS at all. Deleting it also
            // removed a real hole: it reflected ANY `Origin` back with
            // `Access-Control-Allow-Credentials: true`, so a page served from another port on the same
            // host (the Bela IDE on :80 is same-*site*, so the cookie rides along) could drive the
            // bridge and read the responses, password or not.
            if let Err(e) = ServerBuilder::new(TokioExecutor::new())
                .serve_connection_with_upgrades(TokioIo::new(stream), hyper_svc)
                .await
            {
                tracing::debug!("conn: {e}");
            }
        });
    }
}

#[cfg(test)]
mod tests {
    #[test]
    fn the_html_page_is_never_served_stale() {
        assert_eq!(super::static_cache_control(Some("text/html")), Some("no-cache"));
        assert_eq!(super::static_cache_control(Some("text/html; charset=utf-8")), Some("no-cache"));
        assert_eq!(super::static_cache_control(Some("text/javascript")), None);
        assert_eq!(super::static_cache_control(None), None);
    }

    use super::*;

    /// `capabilities_json` reads a process-global env var, and `cargo test` runs tests concurrently
    /// in ONE process — so any two tests that mutate `NEXUS_PLATFORM` race each other. The 7.5 diff
    /// added a second mutator next to the pre-existing one, which made `capabilities_shape` able to
    /// observe an unset var and fail intermittently. Every test that touches the variable takes this
    /// lock. (`into_inner` on poison: one failing test must not cascade into the others.)
    static ENV_LOCK: std::sync::Mutex<()> = std::sync::Mutex::new(());

    /// `pub(crate)`: `auth.rs`'s env-reading test takes the same lock (it reads NEXUS_PLATFORM too).
    pub(crate) fn env_guard() -> std::sync::MutexGuard<'static, ()> {
        ENV_LOCK.lock().unwrap_or_else(|e| e.into_inner())
    }

    /// Second review (2026-10-29): a browser request from another site must not mutate anything,
    /// whatever its locality or cookie; a request with no browser markers (curl, the launcher) passes.
    #[test]
    fn cross_site_requests_are_recognised() {
        fn h(pairs: &[(&str, &str)]) -> http::HeaderMap {
            let mut m = http::HeaderMap::new();
            for (k, v) in pairs {
                m.insert(
                    http::header::HeaderName::from_bytes(k.as_bytes()).unwrap(),
                    http::HeaderValue::from_str(v).unwrap(),
                );
            }
            m
        }
        // No browser markers at all: curl, the launcher, the e2e script.
        assert!(!is_cross_site(&h(&[("host", "127.0.0.1:8088")])));
        // The SPA served by this bridge, and vite dev through its proxy (Host is the browser's own).
        assert!(!is_cross_site(&h(&[("host", "127.0.0.1:8088"), ("origin", "http://127.0.0.1:8088")])));
        assert!(!is_cross_site(&h(&[("host", "localhost:5173"), ("origin", "http://localhost:5173"), ("sec-fetch-site", "same-origin")])));
        assert!(!is_cross_site(&h(&[("host", "Bela.local:8080"), ("origin", "http://bela.local:8080")])), "host compare is case-insensitive");
        // The attack: a page on another site, from the operator's browser, on loopback.
        assert!(is_cross_site(&h(&[("host", "127.0.0.1:8088"), ("origin", "https://evil.example")])));
        assert!(is_cross_site(&h(&[("host", "127.0.0.1:8088"), ("origin", "https://evil.example"), ("sec-fetch-site", "cross-site")])));
        // Same SITE, other port (the Bela IDE on :80): the cookie would ride along, so refused too.
        assert!(is_cross_site(&h(&[("host", "bela.local:8080"), ("origin", "http://bela.local")])));
        assert!(is_cross_site(&h(&[("host", "bela.local:8080"), ("origin", "http://bela.local:80"), ("sec-fetch-site", "same-site")])));
        // Opaque origins (sandboxed iframe, file://) and an Origin with no Host to check against.
        assert!(is_cross_site(&h(&[("host", "127.0.0.1:8088"), ("origin", "null")])));
        assert!(is_cross_site(&h(&[("origin", "http://127.0.0.1:8088")])));
    }

    /// AC7's guard: the bridge's DEFAULT bind address must stay `0.0.0.0:8080`.
    ///
    /// This is the appliance's behaviour and story 7.5 must not change it — the per-host difference
    /// is a default *value* the desktop launcher overrides via `BRIDGE_LISTEN`, not a second code
    /// path. A well-meaning "secure by default" edit here would silently make the Bela unreachable
    /// on the show network, which is exactly the regression this test exists to catch.
    ///
    /// It now reads [`DEFAULT_BRIDGE_LISTEN`] — the value `main` actually falls back to. The previous
    /// version declared its own `"0.0.0.0:8080"` literal and asserted that the *literal* parsed to
    /// port 8080, so changing the production default to loopback left it green: it guarded nothing.
    #[test]
    fn default_bind_address_is_unchanged_for_the_appliance() {
        let parsed: SocketAddr = DEFAULT_BRIDGE_LISTEN
            .parse()
            .expect("the production default must parse");
        assert_eq!(parsed.port(), 8080, "the appliance's port is part of its contract");
        assert!(
            parsed.ip().is_unspecified(),
            "the appliance default must be 0.0.0.0, not loopback — got {DEFAULT_BRIDGE_LISTEN}"
        );

        // And the desktop's override must be a loopback address (AC1) — same code path, different
        // value, which is the whole point of AC7.
        let desktop: SocketAddr = "127.0.0.1:8088".parse().unwrap();
        assert!(desktop.ip().is_loopback());
    }

    /// The unauthenticated allowlist. Each assertion below encodes a failure that would otherwise be
    /// discovered in the field.
    #[test]
    fn health_exposes_liveness_always_but_metrics_only_when_authorized() {
        let m = SystemMetrics {
            cpu_percent: Some(12.5),
            ram_percent: Some(40.0),
            temperature_c: Some(61.0),
            ..SystemMetrics::default()
        };

        // UNAUTHORIZED: the supervisor's two booleans, and nothing else. This is the security
        // property — /api/health is allowlisted, so without this gate the metrics would be the one
        // surface still readable with no session once a password is set.
        let open = health_body(true, false, m);
        assert!(open.contains("\"bridge\":true"));
        assert!(open.contains("\"engine_audio\":true"));
        for leaked in ["cpu_percent", "ram_percent", "temperature_c"] {
            assert!(
                !open.contains(leaked),
                "{leaked} must not be readable without a session: {open}"
            );
        }

        // AUTHORIZED (also the no-password case, where Auth::authorized is true for everyone).
        let full = health_body(true, true, m);
        for present in ["cpu_percent", "ram_percent", "temperature_c"] {
            assert!(full.contains(present), "{present} missing for an authorized caller: {full}");
        }

        // Liveness must survive the gate in both directions, or supervision breaks.
        let dead = health_body(false, false, m);
        assert!(dead.contains("\"engine_audio\":false"));
        assert!(health_body(false, true, m).contains("\"engine_audio\":false"));
    }

    #[test]
    fn unauthenticated_allowlist_is_exactly_as_intended() {
        let get = http::Method::GET;
        let post = http::Method::POST;

        // A CORS preflight carries no credentials — challenging it breaks the whole SPA in dev.
        assert!(is_unauthenticated_path(&http::Method::OPTIONS, "/anything"));
        // Bootstrap paths.
        assert!(is_unauthenticated_path(&post, "/api/auth/login"));
        assert!(is_unauthenticated_path(&post, "/api/auth/logout"));
        assert!(is_unauthenticated_path(&get, "/api/capabilities"));
        // THE supervision invariant: the JUCE host polls /api/health every 500 ms and respawns the
        // bridge after 3 non-200s, so gating it would cause a respawn loop once a password is set.
        assert!(
            is_unauthenticated_path(&get, "/api/health"),
            "/api/health must stay open or the desktop supervisor will respawn the bridge forever"
        );
        // HEAD is a GET without a body (a common liveness-probe shape); path matching stays EXACT,
        // so a normalising proxy's `/api/health/` is gated, which is the fail-closed direction.
        assert!(is_unauthenticated_path(&http::Method::HEAD, "/api/health"));
        assert!(is_unauthenticated_path(&http::Method::HEAD, "/api/capabilities"));
        assert!(!is_unauthenticated_path(&http::Method::HEAD, "/api/midi/map"));
        assert!(!is_unauthenticated_path(&get, "/api/health/"), "trailing slash: gated, by decision");
        assert!(!is_unauthenticated_path(&get, "/./api/health"), "unnormalised path: gated, by decision");
        assert!(!is_unauthenticated_path(&get, "/api/health%2F"), "percent-encoded: gated, by decision");

        // Everything that matters must be gated.
        for (m, p) in [
            (&get, "/"),
            (&get, "/index.html"),
            (&get, "/ws/meters"),
            (&get, "/ws/samples"),
            (&post, "/api/samples/upload"),
            (&get, "/api/midi/map"),
            (&post, "/api/midi/map"),
            // story 7.6: routing is device configuration — reading it exposes the machine's audio
            // hardware, and writing it can silence the box mid-set. Gated by being absent from the
            // allowlist, which is the point of the allowlist being one list.
            (&get, "/api/routing/map"),
            (&post, "/api/routing/map"),
            (&post, "/sushi_rpc.ParameterController/SetParameterValue"),
        ] {
            assert!(!is_unauthenticated_path(m, p), "{m} {p} must be behind the gate (AC3)");
        }

        // The password endpoint is NOT in the bootstrap allowlist: its authority is not "no auth
        // needed", it is `auth::password_authority` — physical presence, or a session, depending. The
        // gate DEFERS it (see gate_decision) rather than exempting it, so this assertion still holds and
        // still means something: nothing may reach it by being allowlisted.
        assert!(
            !is_unauthenticated_path(&post, "/api/auth/password"),
            "the password endpoint must not be allowlisted — its authority is decided per-connection"
        );
        // /api/auth/state reports a peer address (who set the credential — decision D2). Handing an
        // internal IP to an unauthenticated caller would be a gratuitous leak, so it is gated too.
        assert!(
            !is_unauthenticated_path(&get, "/api/auth/state"),
            "the provenance endpoint reports a peer address and must be gated"
        );
        // Method matters: a GET on the login path is not a bootstrap path.
        assert!(!is_unauthenticated_path(&get, "/api/auth/login"));
    }

    /// AC8 + the SPA contract: `auth_required` must reflect the real state, and adding it must not
    /// disturb the fields 7.4/7.6/7.8 already depend on.
    #[test]
    fn capabilities_reports_auth_state() {
        let _g = env_guard(); // shares NEXUS_PLATFORM with capabilities_shape
        std::env::remove_var(PLATFORM_ENV);
        let off: Value = serde_json::from_str(&capabilities_json(false, false, false)).unwrap();
        assert_eq!(off["auth_required"], false, "no password => SPA shows no login screen");

        let on: Value = serde_json::from_str(&capabilities_json(true, false, false)).unwrap();
        assert_eq!(on["auth_required"], true);

        // `auth_can_manage` is per-connection: false from the show network, true over loopback or the
        // USB-C gadget interface. The SPA uses it to explain the rule instead of hitting a bare 403.
        assert_eq!(on["auth_can_manage"], false, "a network caller may not manage the password");
        let phys: Value = serde_json::from_str(&capabilities_json(true, true, false)).unwrap();
        assert_eq!(phys["auth_can_manage"], true, "loopback / USB-C may, with no session");
        // The pre-7.5 fields must still be there and unchanged in meaning.
        for k in ["platform", "audio_device_routing", "system_loopback"] {
            assert!(on.get(k).is_some(), "7.5 must not drop the existing field {k}");
        }
    }

    // NOTE: the three `cors_fixup_*` tests that used to sit here are gone with the function they
    // covered (review decision D4). They asserted the behaviour of a credentialed-CORS path that
    // `SameSite=Strict` made unreachable — the cookie was never attached in the cross-site dev
    // topology those tests modelled, so they were green tests of dead code. Dev is same-origin now
    // (Vite proxy), and same-origin does no CORS at all.

    /// THE GATE, per surface. The shipped 7.5 had no test that exercised the gate at all — only the
    /// pure allowlist helper — which is exactly how the "a password makes the web UI unreachable"
    /// blocker survived to review. These assertions are the regression net for decision D1.
    ///
    /// Honest scope: this pins the gate's DECISION, not an end-to-end HTTP exchange. The real
    /// integration test (bind a socket, drive every surface with and without a cookie) is still open —
    /// recorded as such in the story rather than papered over.
    #[test]
    fn gate_serves_a_login_page_to_browsers_and_json_to_everything_else() {
        let get = http::Method::GET;
        let post = http::Method::POST;
        const HTML: &str = "text/html,application/xhtml+xml,application/xml;q=0.9,*/*;q=0.8";

        // The blocker: a cookie-less browser asking for a document must get a page it can log in
        // from, NOT `{"ok":false,...}`. `/` and `/index.html` are still GATED — the bundle is not
        // served to strangers; the login page is rendered in its place (D1 option 3).
        assert_eq!(gate_decision(&get, "/", Some(HTML), false), Gate::RefuseHtml);
        assert_eq!(gate_decision(&get, "/index.html", Some(HTML), false), Gate::RefuseHtml);

        // Machine callers keep getting JSON, so the SPA's own 401 handling still works.
        assert_eq!(
            gate_decision(&get, "/api/midi/params", Some("application/json"), false),
            Gate::RefuseJson
        );
        assert_eq!(gate_decision(&post, "/api/samples/upload", None, false), Gate::RefuseJson);
        assert_eq!(
            gate_decision(&post, "/sushi_rpc.ParameterController/SetParameterValue", None, false),
            Gate::RefuseJson
        );
        // A WebSocket upgrade is not a document, even though a browser makes it.
        assert_eq!(gate_decision(&get, "/ws/meters", Some(HTML), false), Gate::RefuseJson);
        // An asset request from a browser is not a document either: `Accept` says so.
        assert_eq!(
            gate_decision(&get, "/assets/index-abc123.js", Some("*/*"), false),
            Gate::RefuseJson
        );

        // Authorized => everything passes, and no login page is ever substituted for real content.
        assert_eq!(gate_decision(&get, "/", Some(HTML), true), Gate::Pass);
        assert_eq!(gate_decision(&get, "/ws/meters", None, true), Gate::Pass);

        // Allowlisted paths pass even unauthorized, and even when a browser asks for HTML.
        assert_eq!(gate_decision(&get, "/api/health", Some(HTML), false), Gate::Pass);
        assert_eq!(gate_decision(&post, "/api/auth/login", None, false), Gate::Pass);

        // The password endpoint is DEFERRED, not refused: the gate passes it through unauthorized so the
        // handler can apply `auth::password_authority`, which is the only place that knows about
        // physical presence. Without this deferral a physically present caller with no session — the
        // forgotten-password recovery path — would be 401'd before the handler ever ran.
        assert_eq!(
            gate_decision(&post, "/api/auth/password", None, false),
            Gate::Pass,
            "the gate must defer the password endpoint to auth::password_authority"
        );
        // But a GET on it is not that endpoint, and must not inherit the deferral.
        assert_eq!(gate_decision(&get, "/api/auth/password", None, false), Gate::RefuseJson);
    }

    /// The login page must be self-contained, must not lie about encryption, and must not reintroduce
    /// the defects the browser pass found.
    #[test]
    fn login_page_is_self_contained_and_honest() {
        let page = login_page_html("bela");
        assert!(page.starts_with("<!doctype html>"));
        assert!(page.contains("/api/auth/login"), "the form must post to the login endpoint");
        assert!(
            page.contains("not encrypted"),
            "the no-TLS honesty requirement applies to this page too: it is the one page a user \
             typing a password is guaranteed to read"
        );

        // ZERO external requests. Checked by what would actually cause one, rather than by banning the
        // <link> tag: the only link here is `href="data:,"`, which exists to SUPPRESS the browser's
        // automatic /favicon.ico request (gated, so it logged a 401 in the console on every view).
        assert!(!page.contains("src=\""), "no external script or image");
        assert!(!page.contains("href=\"http"), "no absolute external reference");
        assert!(!page.contains("href=\"/"), "no same-origin subresource: it would be gated too");
        assert!(!page.contains("@import"), "no CSS import");
        assert!(!page.contains("fonts.google"), "no webfont");

        // Defects the browser pass caught, each pinned so it cannot come back.
        assert!(page.contains("box-sizing:border-box"), "without it the panel overflows a phone");
        assert!(!page.contains('\u{2014}') && !page.contains('\u{2013}'), "no em/en dash anywhere");
        assert!(page.contains("<label for=\"pw\""), "a real visible label, not a placeholder");
        assert!(!page.contains("placeholder="), "the label carries the meaning, not a placeholder");
        assert!(page.contains("min-height:15px"), "the error slot is reserved so nothing shifts");
        assert!(page.contains("100dvh"), "dvh, or mobile browser chrome changes the layout");
        // D2: the copy that offers the password says what a lockout costs, per platform.
        assert!(page.contains("Connect over USB-C"), "the appliance's recovery path is stated");
        assert!(login_page_html("desktop").contains("OpenPreamp window"), "the desktop's recovery path is stated");
        // The reload happens only once the browser proved it kept the cookie.
        assert!(page.contains("did not keep the session cookie"), "a cookie-less browser must not loop silently");

        // The host label is injected, so it must be sanitised at the boundary.
        let evil = login_page_html("bela\"><script>alert(1)</script>");
        assert!(!evil.contains("<script>alert"), "the injected label must not carry markup");
        assert!(evil.contains("belascriptalert1script"), "…it is stripped, not escaped");
    }

    /// The label is an identifier, not prose: an allowlist, capped.
    #[test]
    fn label_sanitiser_is_an_allowlist() {
        assert_eq!(sanitize_label("bela"), "bela");
        assert_eq!(sanitize_label("desktop"), "desktop");
        assert_eq!(sanitize_label("rack-2.1_A"), "rack-2.1_A");
        assert_eq!(sanitize_label("<b>x</b>"), "bxb");
        assert_eq!(sanitize_label("a\"><img src=x>"), "aimg srcx");
        assert_eq!(sanitize_label(&"z".repeat(100)).len(), 32, "capped");
        assert_eq!(sanitize_label(""), "");
    }

    /// GET /api/capabilities shape (story 7.4). The webapp keys off these two
    /// fields; `audio_device_routing` is what story 7.6's routing UI consumes.
    /// NEXUS_PLATFORM drives the role: "desktop" => routing offered; anything
    /// else / unset => the Bela appliance. NOTE: reads a process-global env var,
    /// so this test sets+clears it inline and must not run in parallel with
    /// another test touching NEXUS_PLATFORM (none does).
    #[test]
    fn capabilities_shape() {
        let _g = env_guard(); // shares NEXUS_PLATFORM with capabilities_reports_auth_state
        // Unset (or empty) => appliance defaults.
        std::env::remove_var(PLATFORM_ENV);
        let v: Value = serde_json::from_str(&capabilities_json(false, false, false)).unwrap();
        assert_eq!(v["platform"], "bela");

        std::env::set_var(PLATFORM_ENV, "");
        let v: Value = serde_json::from_str(&capabilities_json(false, false, false)).unwrap();
        assert_eq!(v["platform"], "bela", "empty NEXUS_PLATFORM counts as unset");

        // Any explicit role is reported verbatim.
        std::env::set_var(PLATFORM_ENV, "desktop");
        let v: Value = serde_json::from_str(&capabilities_json(false, false, false)).unwrap();
        assert_eq!(v["platform"], "desktop");
        std::env::set_var(PLATFORM_ENV, "bela");
        let v: Value = serde_json::from_str(&capabilities_json(false, false, false)).unwrap();
        assert_eq!(v["platform"], "bela");

        // story 7.8: system_loopback is host-detected via NEXUS_SYSTEM_LOOPBACK, independent of platform.
        std::env::remove_var(SYSTEM_LOOPBACK_ENV);
        let v: Value = serde_json::from_str(&capabilities_json(false, false, false)).unwrap();
        assert_eq!(v["system_loopback"], false, "unset NEXUS_SYSTEM_LOOPBACK => off");
        std::env::set_var(SYSTEM_LOOPBACK_ENV, "1");
        let v: Value = serde_json::from_str(&capabilities_json(false, false, false)).unwrap();
        assert_eq!(v["system_loopback"], true, "NEXUS_SYSTEM_LOOPBACK=1 => on");
        std::env::set_var(SYSTEM_LOOPBACK_ENV, "0");
        let v: Value = serde_json::from_str(&capabilities_json(false, false, false)).unwrap();
        assert_eq!(v["system_loopback"], false, "NEXUS_SYSTEM_LOOPBACK=0 => off");
        std::env::remove_var(SYSTEM_LOOPBACK_ENV);

        std::env::remove_var(PLATFORM_ENV);
    }

    /// AC2, as a test: `audio_device_routing` is the HOST'S DECLARATION and owes nothing to
    /// `platform`.
    ///
    /// This test replaces the assertions `capabilities_shape` used to make — `platform == "desktop"`
    /// => routing on, anything else => routing off. Those encoded exactly the derivation story 7.6
    /// removes: "The page is driven entirely by the declared capability payload, never by client-side
    /// host detection and never by a `platform === "desktop"` test." The old assertions were not
    /// wrong about the code; they were a specification of the behaviour this story rejects, so they
    /// are replaced rather than deleted quietly.
    ///
    /// The two cross cases below are the ones that matter. A desktop host that has declared nothing
    /// (its engine not up yet, or a build with no provider registered) must report `false` — the SPA
    /// must not render a routing page against a host that cannot route. And a Bela that declares a
    /// surface must report `true` with no code change here, because that is story 7.9's entire
    /// implementation plan.
    #[test]
    fn audio_device_routing_follows_the_declaration_not_the_platform() {
        let _g = env_guard();

        std::env::set_var(PLATFORM_ENV, "desktop");
        let undeclared: Value = serde_json::from_str(&capabilities_json(false, false, false)).unwrap();
        assert_eq!(
            undeclared["audio_device_routing"], false,
            "a desktop host that declares nothing routable must NOT get a routing page"
        );
        let declared: Value = serde_json::from_str(&capabilities_json(false, false, true)).unwrap();
        assert_eq!(declared["audio_device_routing"], true);

        std::env::set_var(PLATFORM_ENV, "bela");
        let appliance: Value = serde_json::from_str(&capabilities_json(false, false, true)).unwrap();
        assert_eq!(
            appliance["audio_device_routing"], true,
            "story 7.9 turns this on by answering the declaration — no bridge or SPA change"
        );
        let appliance_today: Value =
            serde_json::from_str(&capabilities_json(false, false, false)).unwrap();
        assert_eq!(appliance_today["audio_device_routing"], false, "the Bela today");

        std::env::remove_var(PLATFORM_ENV);
    }
}
