// SPDX-License-Identifier: PolyForm-Shield-1.0.0
//! webapp/backend/src/routing.rs — story 7.6 (routing UI in the web app), Task 2.
//!
//! THE BRIDGE'S HALF OF THE ROUTABLE-SURFACE DECLARATION.
//!
//! The audio host declares what it can route — its engine ports with labels, which source/destination
//! kinds each accepts, how they pair into stereo stages, where each is routed right now, and the
//! CURRENT audio device's real channel list. This module decodes that payload and re-presents it as
//! JSON for the webapp.
//!
//! Why the bridge does not derive any of it. Until this story `/api/capabilities` answered "is routing
//! offered?" with `platform == "desktop"` — the exact client-side-shaped guess AC2 forbids, performed
//! server-side. The routing page must be driven entirely by what the host declares, so that story 7.9
//! (Bela I/O selection) turns it on by making the appliance ANSWER the declaration rather than by
//! editing the SPA. Concretely: no port names, no channel counts and no kind vocabulary are written
//! down here as data — every one of them is read off the wire. What IS written down here is the
//! *format*, which is the one thing both sides must agree on.
//!
//! The wire format is defined once in `native-preamp/host/RoutingDeclaration.h` and mirrored here.
//! That header's `decodeRoutingDecl()` round-trips the encoder in C++; this decoder is checked
//! against the same layout by the tests at the bottom of this file, including the byte-for-byte
//! fixture in `decodes_a_hand_built_payload`.
//!
//! Kind ordinals are the C++ `SrcKind` / `DstKind` enum values, and ordinal 0 means DIFFERENT things
//! in the two directions (`SrcKind::Silence` vs `DstKind::None`), so decoding is direction-aware.
//! The names chosen here are deliberately the ones `patchbay.json` already uses
//! (`silence`/`device`/`loopback`/`system`, `none`/`device`/`loopback`) so the REST surface, the
//! persisted file and the UI all speak one vocabulary.

use serde::{Deserialize, Serialize};

/// ControlServer sentinel: "declare your routable surface". Replies `[u16 len LE][len bytes]`.
pub const SENTINEL_DECLARE: u16 = 0xFFF9;

/// ControlServer sentinel: "apply this map". Request body follows the frame; replies
/// `[u8 ok][u16 textLen LE][text]`.
pub const SENTINEL_APPLY: u16 = 0xFFF8;

/// Upper bound on a declaration payload, mirroring `nxhost::kRoutingDeclMaxBytes`. A reply claiming
/// more than this is refused rather than allocated — the length prefix is attacker-adjacent only in
/// the sense that a desynced engine can lie about it, but that is enough reason not to trust it.
pub const MAX_DECL_BYTES: usize = 6
    + (1 + MAX_NAME)
    + 10 * (5 + 1 + MAX_NAME)
    + 8 * (5 + 1 + MAX_NAME)
    + 2 * MAX_DEV_CH * (1 + MAX_NAME);

/// Mirrors `RoutingDecl::kMaxName` — the per-string cap on the wire.
const MAX_NAME: usize = 31;
/// Mirrors `RoutingDecl::kMaxDevCh` / `nxhost::kMaxDevCh` — the device-channel ceiling.
const MAX_DEV_CH: usize = 32;
/// Mirrors `RoutingDecl::kVersion`.
const VERSION: u8 = 1;
/// Mirrors `RoutingDecl::kNoPair`.
const NO_PAIR: u8 = 0xFF;

/// Engine port counts, used ONLY as the decoder's sanity ceiling — never to build a port list. The
/// list itself always comes off the wire, which is what keeps 7.9 a declaration change.
const MAX_IN_PORTS: usize = 10;
const MAX_OUT_PORTS: usize = 8;

/// Where a port is routed right now.
///
/// Deliberately the SAME type on the way out and the way in: the webapp renders the `route` it was
/// given and posts the same shape back, so there is no second vocabulary to keep in step. It is also
/// what keeps the POST free of client-side port knowledge — a request is positional (index into the
/// declared `inputs`/`outputs` list), never keyed by names like `aL`/`masterL`, which the SPA would
/// then have to hold a table of.
#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
pub struct Route {
    /// `silence`/`device`/`loopback`/`system` on an input; `none`/`device`/`loopback` on an output.
    /// An ordinal this bridge does not know is passed through as `unknown:<n>` rather than dropped:
    /// the operator seeing "unknown:4" on a port is told the truth (a newer engine), where a silent
    /// fallback to "silence" would show a route that is not the one in force.
    pub kind: String,
    /// The device channel, when `kind == "device"`. 0-based ENGINE/buffer index; the webapp labels
    /// jacks 1-based, and that translation is the UI's, not this module's.
    #[serde(skip_serializing_if = "Option::is_none", default)]
    pub device_ch: Option<u8>,
    /// The internal loopback bus (`A`/`B`), when `kind == "loopback"`.
    #[serde(skip_serializing_if = "Option::is_none", default)]
    pub bus: Option<String>,
}

/// One engine port, as declared.
#[derive(Debug, Clone, PartialEq, Serialize)]
pub struct PortDecl {
    /// Operator-facing name, from the host. The SPA holds no table of these.
    pub label: String,
    /// The kinds this port accepts, in the same vocabulary as `Route::kind`.
    pub allowed: Vec<String>,
    /// Index of the stereo partner port in this list, or `None` for a mono port.
    #[serde(skip_serializing_if = "Option::is_none")]
    pub pair: Option<usize>,
    /// Where the port is routed right now.
    pub route: Route,
}

/// The whole declared surface.
#[derive(Debug, Clone, PartialEq, Serialize)]
pub struct Declaration {
    /// False => this host offers no routing at all. The SPA hides the page for THIS reason (AC2), and
    /// it is the appliance's answer until story 7.9.
    pub routable: bool,
    /// Is "System audio" available as an input source on this host (story 7.8)?
    pub system_audio: bool,
    /// Does this host have the two internal FX loopback buses?
    pub loopback_buses: bool,
    /// The current audio device's name; empty when none is open.
    pub device_name: String,
    pub inputs: Vec<PortDecl>,
    pub outputs: Vec<PortDecl>,
    /// The device's REAL input channel names, in buffer-channel order (AC4).
    pub device_inputs: Vec<String>,
    /// The device's REAL output channel names, in buffer-channel order (AC4).
    pub device_outputs: Vec<String>,
}

impl Declaration {
    /// The declaration to present when the host has not answered (yet). Distinct from a host that
    /// answered `routable: false` only in intent — both hide the page — but keeping one constructor
    /// means no caller has to invent the shape.
    pub fn none() -> Self {
        Declaration {
            routable: false,
            system_audio: false,
            loopback_buses: false,
            device_name: String::new(),
            inputs: Vec::new(),
            outputs: Vec::new(),
            device_inputs: Vec::new(),
            device_outputs: Vec::new(),
        }
    }
}

/// Name a source-kind ordinal (input ports).
fn src_kind_name(k: u8) -> String {
    match k {
        0 => "silence".to_string(),
        1 => "device".to_string(),
        2 => "loopback".to_string(),
        3 => "system".to_string(),
        n => format!("unknown:{n}"),
    }
}

/// Name a destination-kind ordinal (output ports).
fn dst_kind_name(k: u8) -> String {
    match k {
        0 => "none".to_string(),
        1 => "device".to_string(),
        2 => "loopback".to_string(),
        n => format!("unknown:{n}"),
    }
}

/// Name a `LoopBus` ordinal.
fn bus_name(b: u8) -> Option<String> {
    match b {
        1 => Some("A".to_string()),
        2 => Some("B".to_string()),
        _ => None,
    }
}

/// Ordinal -> name for every bit set in an `allowed` mask, low bit first.
fn allowed_names(mask: u8, input: bool) -> Vec<String> {
    let mut v = Vec::new();
    for bit in 0..8u8 {
        if mask & (1 << bit) != 0 {
            v.push(if input { src_kind_name(bit) } else { dst_kind_name(bit) });
        }
    }
    v
}

/// A cursor that refuses rather than panics. Every read is bounds-checked, so a truncated or
/// malicious payload yields `None` from `decode_declaration` instead of an index panic in a task that
/// would take the connection down with it.
struct Cursor<'a> {
    b: &'a [u8],
    n: usize,
}

impl<'a> Cursor<'a> {
    fn u8(&mut self) -> Option<u8> {
        let v = *self.b.get(self.n)?;
        self.n += 1;
        Some(v)
    }
    fn str(&mut self) -> Option<String> {
        let len = self.u8()? as usize;
        if len > MAX_NAME || self.n + len > self.b.len() {
            return None;
        }
        // Lossy: an OS-supplied device name is not guaranteed valid UTF-8, and a mojibake channel
        // label is a far better outcome than hiding the whole routing page.
        let s = String::from_utf8_lossy(&self.b[self.n..self.n + len]).into_owned();
        self.n += len;
        Some(s)
    }
    fn port(&mut self, input: bool) -> Option<PortDecl> {
        let allowed = self.u8()?;
        let pair = self.u8()?;
        let kind = self.u8()?;
        let device_ch = self.u8()?;
        let loop_bus = self.u8()?;
        let label = self.str()?;
        let kind_name = if input { src_kind_name(kind) } else { dst_kind_name(kind) };
        Some(PortDecl {
            label,
            allowed: allowed_names(allowed, input),
            pair: if pair == NO_PAIR { None } else { Some(pair as usize) },
            route: Route {
                device_ch: if kind_name == "device" { Some(device_ch) } else { None },
                bus: if kind_name == "loopback" { bus_name(loop_bus) } else { None },
                kind: kind_name,
            },
        })
    }
}

/// Decode a 0xFFF9 declaration payload (the bytes AFTER the `[u16 len]` prefix).
///
/// Returns `None` on any inconsistency — wrong version, short buffer, a count beyond the engine's
/// vocabulary, a string running past the end, trailing bytes. The engine and the bridge are
/// separately deployable, so a version skew is a real case, and a half-parsed surface would be shown
/// to the operator as fact.
pub fn decode_declaration(buf: &[u8]) -> Option<Declaration> {
    if buf.len() < 6 || buf.len() > MAX_DECL_BYTES || buf[0] != VERSION {
        return None;
    }
    let mut c = Cursor { b: buf, n: 1 };
    let flags = c.u8()?;
    let n_in = c.u8()? as usize;
    let n_out = c.u8()? as usize;
    let n_dev_in = c.u8()? as usize;
    let n_dev_out = c.u8()? as usize;
    if n_in > MAX_IN_PORTS || n_out > MAX_OUT_PORTS
        || n_dev_in > MAX_DEV_CH || n_dev_out > MAX_DEV_CH
    {
        return None;
    }

    let device_name = c.str()?;
    let mut inputs = Vec::with_capacity(n_in);
    for _ in 0..n_in {
        inputs.push(c.port(true)?);
    }
    let mut outputs = Vec::with_capacity(n_out);
    for _ in 0..n_out {
        outputs.push(c.port(false)?);
    }
    let mut device_inputs = Vec::with_capacity(n_dev_in);
    for _ in 0..n_dev_in {
        device_inputs.push(c.str()?);
    }
    let mut device_outputs = Vec::with_capacity(n_dev_out);
    for _ in 0..n_dev_out {
        device_outputs.push(c.str()?);
    }

    // Trailing bytes are as suspect as missing ones: they mean the peer wrote a layout this reader
    // does not know, so the fields already parsed may not mean what they appear to.
    if c.n != buf.len() {
        return None;
    }

    Some(Declaration {
        routable: flags & 1 != 0,
        system_audio: flags & 2 != 0,
        loopback_buses: flags & 4 != 0,
        device_name,
        inputs,
        outputs,
        device_inputs,
        device_outputs,
    })
}

// ── The write path ──────────────────────────────────────────────────────────────────────────────

/// The POST body: a whole map, positionally addressed.
///
/// Positional, not keyed: entry `i` of `inputs` is the port at index `i` of the declaration's
/// `inputs`. That is what lets the SPA post back exactly what it rendered without holding a table of
/// port names — and it is why story 7.9 can change the port list without an SPA change.
///
/// Whole-map, not partial: the null-PAIR rule means one port's route changes another port's
/// audibility (routing one side of a stereo stage silences the whole stage), so a partial update has
/// no well-defined meaning.
#[derive(Debug, Clone, Deserialize)]
pub struct MapRequest {
    pub inputs: Vec<Route>,
    pub outputs: Vec<Route>,
}

/// The outcome of a POST, mirroring the `midi-map` precedent's `{ok, …, warnings, error}` shape.
///
/// One deliberate difference from that precedent: the payload field is `declaration`, not
/// `bindings`. The midi endpoint echoes the bindings it stored; the useful echo here is the host's
/// re-read surface (the applied routes *as the host now reports them*), and calling a channel map
/// "bindings" would name it after a different feature's object.
///
/// `warnings` is populated on SUCCESS — legal configurations that will surprise the operator, e.g. a
/// channel the current device does not have, or a half-routed stereo stage. `error` is populated on
/// refusal. Both come from the host, which is the only thing that knows this engine's rules.
#[derive(Debug, Clone, PartialEq, Serialize)]
pub struct MapResult {
    pub ok: bool,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub declaration: Option<Declaration>,
    pub warnings: Vec<String>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub error: Option<String>,
}

impl MapResult {
    /// A refusal the bridge itself decided (a malformed body), before the host was asked.
    ///
    /// It carries the SAME shape as a host refusal on purpose: the story's requirement is that a
    /// caller gets `MapResult` with `error` set even on a 400, so the UI has one thing to render
    /// rather than a status code it has to interpret.
    pub fn refused(error: impl Into<String>) -> Self {
        MapResult { ok: false, declaration: None, warnings: Vec::new(), error: Some(error.into()) }
    }
}

/// Name -> `SrcKind` ordinal. `None` for a name this engine has no kind for.
fn src_kind_ord(name: &str) -> Option<u8> {
    match name {
        "silence" => Some(0),
        "device" => Some(1),
        "loopback" => Some(2),
        "system" => Some(3),
        _ => None,
    }
}

/// Name -> `DstKind` ordinal.
fn dst_kind_ord(name: &str) -> Option<u8> {
    match name {
        "none" => Some(0),
        "device" => Some(1),
        "loopback" => Some(2),
        _ => None,
    }
}

/// Name -> `LoopBus` ordinal.
fn bus_ord(name: &str) -> Option<u8> {
    match name {
        "A" => Some(1),
        "B" => Some(2),
        _ => None,
    }
}

/// Encode a `MapRequest` into the APPLY payload, against the surface the host just declared.
///
/// `decl` is what makes this checkable at all: the port COUNTS come from the host, so a request with
/// the wrong number of entries is refused here with a message naming both numbers, rather than being
/// sent on to be refused as an opaque size mismatch. Everything semantic (is this channel
/// addressable, does this host have system audio) is left to the host, which owns those rules — this
/// function only translates.
///
/// Returns the payload, or the reason it will not be sent.
pub fn encode_apply(req: &MapRequest, decl: &Declaration) -> Result<Vec<u8>, String> {
    if !decl.routable {
        return Err("This host does not offer audio routing.".to_string());
    }
    if req.inputs.len() != decl.inputs.len() || req.outputs.len() != decl.outputs.len() {
        return Err(format!(
            "Expected {} inputs and {} outputs, got {} and {}.",
            decl.inputs.len(),
            decl.outputs.len(),
            req.inputs.len(),
            req.outputs.len()
        ));
    }
    if req.inputs.len() > MAX_IN_PORTS || req.outputs.len() > MAX_OUT_PORTS {
        return Err("Port list longer than this engine's vocabulary.".to_string());
    }

    let mut out = Vec::with_capacity(2 + 3 * (req.inputs.len() + req.outputs.len()));
    out.push(req.inputs.len() as u8);
    out.push(req.outputs.len() as u8);

    let mut push = |r: &Route, input: bool, label: &str| -> Result<(), String> {
        let ord = if input { src_kind_ord(&r.kind) } else { dst_kind_ord(&r.kind) }
            .ok_or_else(|| format!("Unknown route kind '{}' for {label}.", r.kind))?;
        let ch = match r.device_ch {
            Some(c) => c,
            None if r.kind == "device" => {
                return Err(format!("{label} is set to a device channel but names none."))
            }
            None => 0,
        };
        let bus = match r.bus.as_deref() {
            Some(b) => bus_ord(b).ok_or_else(|| format!("Unknown bus '{b}' for {label}."))?,
            None if r.kind == "loopback" => {
                return Err(format!("{label} is set to an internal bus but names none."))
            }
            None => 0,
        };
        out.push(ord);
        out.push(ch);
        out.push(bus);
        Ok(())
    };

    // Label from the DECLARATION, so a validation message names the port the way the screen does.
    for (i, r) in req.inputs.iter().enumerate() {
        push(r, true, &decl.inputs[i].label)?;
    }
    for (i, r) in req.outputs.iter().enumerate() {
        push(r, false, &decl.outputs[i].label)?;
    }
    Ok(out)
}

/// Decode the APPLY reply `[u8 ok][u16 textLen LE][text]` into `(ok, messages)`.
///
/// The text is `'\n'`-separated: one refusal reason when `ok` is false, zero or more warnings when it
/// is true. Blank lines are dropped so an empty text yields an empty list rather than one empty
/// string the UI would render as a blank warning.
pub fn decode_apply_reply(buf: &[u8]) -> Option<(bool, Vec<String>)> {
    if buf.len() < 3 {
        return None;
    }
    let ok = buf[0] != 0;
    let len = u16::from_le_bytes([buf[1], buf[2]]) as usize;
    if buf.len() != 3 + len {
        return None;
    }
    let text = String::from_utf8_lossy(&buf[3..]);
    let msgs = text
        .split('\n')
        .map(str::trim)
        .filter(|s| !s.is_empty())
        .map(str::to_string)
        .collect();
    Some((ok, msgs))
}

/// A short-lived cache in front of the declaration query.
///
/// Two reasons it exists, and neither is speed:
///   * `/api/capabilities` is in the UNAUTHENTICATED allowlist (story 7.5) — it has to be, since the
///     SPA reads `auth_required` before it can know to show a login screen. Querying the engine once
///     per request would let an unauthenticated caller drive one control-socket round trip per
///     request, and that socket is a single connection shared with every parameter write.
///   * the declaration is still allowed to MOVE (a device change), so it cannot be fetched once and
///     kept — which is the whole reason it is a live query rather than a spawn-time env var.
/// A 1 s TTL satisfies both: a device change is visible about as fast as a human can look, and the
/// query rate is bounded no matter the request rate.
#[derive(Clone)]
pub struct DeclarationCache {
    ttl: std::time::Duration,
    inner: std::sync::Arc<tokio::sync::Mutex<Option<(std::time::Instant, Declaration)>>>,
}

impl DeclarationCache {
    pub fn new(ttl: std::time::Duration) -> Self {
        DeclarationCache { ttl, inner: std::sync::Arc::new(tokio::sync::Mutex::new(None)) }
    }

    /// Drop the cached declaration, so the next `get` fetches.
    ///
    /// Called after a successful apply: the declaration reports each port's CURRENT route, so a
    /// just-applied map would otherwise be invisible for up to the TTL — the operator would press
    /// Apply, see the old routing echoed back, and reasonably conclude it had not worked.
    pub async fn invalidate(&self) {
        *self.inner.lock().await = None;
    }

    /// Return the declaration, fetching it if the cached one is missing or stale.
    ///
    /// `fetch` yields the raw payload (the bytes after the `[u16 len]` prefix), or `None` if the
    /// engine is down / did not answer / is too old to know the sentinel.
    ///
    /// A failed fetch keeps serving the last good declaration rather than reverting to "nothing
    /// routable", and does NOT refresh the timestamp, so the next call retries. During an engine
    /// restart the routing page therefore stays put instead of blinking out and back.
    pub async fn get<F, Fut>(&self, fetch: F) -> Declaration
    where
        F: FnOnce() -> Fut,
        Fut: std::future::Future<Output = Option<Vec<u8>>>,
    {
        let mut slot = self.inner.lock().await;
        if let Some((at, decl)) = slot.as_ref() {
            if at.elapsed() < self.ttl {
                return decl.clone();
            }
        }
        match fetch().await.as_deref().and_then(decode_declaration) {
            Some(fresh) => {
                *slot = Some((std::time::Instant::now(), fresh.clone()));
                fresh
            }
            None => slot.as_ref().map(|(_, d)| d.clone()).unwrap_or_else(Declaration::none),
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    /// Build a payload the way the C++ encoder does, so these tests check the FORMAT rather than
    /// merely round-tripping the decoder against itself.
    struct Enc(Vec<u8>);
    impl Enc {
        fn new() -> Self {
            Enc(Vec::new())
        }
        fn u8(&mut self, v: u8) -> &mut Self {
            self.0.push(v);
            self
        }
        fn str(&mut self, s: &str) -> &mut Self {
            let b = s.as_bytes();
            assert!(b.len() <= MAX_NAME);
            self.0.push(b.len() as u8);
            self.0.extend_from_slice(b);
            self
        }
        fn port(&mut self, allowed: u8, pair: u8, kind: u8, ch: u8, bus: u8, label: &str) -> &mut Self {
            self.u8(allowed).u8(pair).u8(kind).u8(ch).u8(bus).str(label)
        }
    }

    /// A minimal but complete declaration: 2 inputs, 2 outputs, a 2-in/2-out device.
    fn fixture() -> Vec<u8> {
        let mut e = Enc::new();
        e.u8(VERSION)
            .u8(0b111) // routable | systemAudio | loopbackBuses
            .u8(2)
            .u8(2)
            .u8(2)
            .u8(2)
            .str("Test Device")
            // input 0: allows silence|device|loopback|system, paired with 1, routed device ch 0
            .port(0b1111, 1, 1, 0, 0, "Input A L")
            // input 1: paired with 0, routed to internal bus B
            .port(0b1111, 0, 2, 0, 2, "Input A R")
            // output 0: allows none|device|loopback, paired with 1, routed device ch 1
            .port(0b0111, 1, 1, 1, 0, "Master out L")
            // output 1: unrouted
            .port(0b0111, 0, 0, 0, 0, "Master out R")
            .str("Mic 1")
            .str("Mic 2")
            .str("Main L")
            .str("Main R");
        e.0
    }

    #[test]
    fn decodes_a_hand_built_payload() {
        let d = decode_declaration(&fixture()).expect("fixture must decode");
        assert!(d.routable);
        assert!(d.system_audio);
        assert!(d.loopback_buses);
        assert_eq!(d.device_name, "Test Device");

        assert_eq!(d.inputs.len(), 2);
        assert_eq!(d.inputs[0].label, "Input A L");
        assert_eq!(
            d.inputs[0].allowed,
            vec!["silence", "device", "loopback", "system"]
        );
        assert_eq!(d.inputs[0].pair, Some(1));
        assert_eq!(d.inputs[0].route.kind, "device");
        assert_eq!(d.inputs[0].route.device_ch, Some(0));
        assert_eq!(d.inputs[0].route.bus, None);

        // A loopback route carries a bus and NO channel — mixing them up would show a channel the
        // route does not use.
        assert_eq!(d.inputs[1].route.kind, "loopback");
        assert_eq!(d.inputs[1].route.bus.as_deref(), Some("B"));
        assert_eq!(d.inputs[1].route.device_ch, None);

        // Ordinal 0 is named per DIRECTION: silence on an input, none on an output.
        assert_eq!(d.outputs.len(), 2);
        assert_eq!(d.outputs[0].allowed, vec!["none", "device", "loopback"]);
        assert_eq!(d.outputs[0].route.kind, "device");
        assert_eq!(d.outputs[0].route.device_ch, Some(1));
        assert_eq!(d.outputs[1].route.kind, "none");

        assert_eq!(d.device_inputs, vec!["Mic 1", "Mic 2"]);
        assert_eq!(d.device_outputs, vec!["Main L", "Main R"]);
    }

    #[test]
    fn a_mono_port_declares_no_pair() {
        let mut e = Enc::new();
        e.u8(VERSION)
            .u8(0b001)
            .u8(1)
            .u8(0)
            .u8(0)
            .u8(0)
            .str("")
            .port(0b0011, NO_PAIR, 0, 0, 0, "Input C");
        let d = decode_declaration(&e.0).unwrap();
        assert_eq!(d.inputs[0].pair, None, "0xFF must decode as 'no stereo partner'");
        assert_eq!(d.inputs[0].route.kind, "silence");
    }

    #[test]
    fn an_empty_declaration_is_a_value_not_an_error() {
        // What the Bela answers today: a well-formed payload that says "nothing routable" (AC2).
        // If this decoded as an error the bridge could not tell an appliance from a broken engine.
        let mut e = Enc::new();
        e.u8(VERSION).u8(0).u8(0).u8(0).u8(0).u8(0).str("");
        let d = decode_declaration(&e.0).expect("the empty declaration must decode");
        assert!(!d.routable);
        assert!(d.inputs.is_empty() && d.outputs.is_empty());
        assert!(d.device_inputs.is_empty() && d.device_outputs.is_empty());
    }

    #[test]
    fn rejects_a_wrong_version() {
        let mut f = fixture();
        f[0] = VERSION + 1;
        assert!(decode_declaration(&f).is_none());
    }

    #[test]
    fn rejects_a_truncated_payload() {
        let f = fixture();
        assert!(decode_declaration(&[]).is_none(), "empty");
        assert!(decode_declaration(&f[..3]).is_none(), "header only");
        assert!(decode_declaration(&f[..f.len() - 1]).is_none(), "one byte short");
        // Every prefix must be refused, not just a convenient one — a short read can land anywhere.
        for cut in 1..f.len() {
            assert!(
                decode_declaration(&f[..cut]).is_none(),
                "a payload cut at {cut} must be refused"
            );
        }
    }

    #[test]
    fn rejects_trailing_bytes() {
        let mut f = fixture();
        f.push(0);
        assert!(
            decode_declaration(&f).is_none(),
            "extra bytes mean an unknown layout, not a parseable one"
        );
    }

    #[test]
    fn rejects_impossible_counts() {
        let mut f = fixture();
        f[2] = (MAX_IN_PORTS + 1) as u8;
        assert!(decode_declaration(&f).is_none(), "input port count over the ceiling");

        let mut f = fixture();
        f[3] = (MAX_OUT_PORTS + 1) as u8;
        assert!(decode_declaration(&f).is_none(), "output port count over the ceiling");

        let mut f = fixture();
        f[4] = (MAX_DEV_CH + 1) as u8;
        assert!(decode_declaration(&f).is_none(), "device input count over the ceiling");

        let mut f = fixture();
        f[5] = (MAX_DEV_CH + 1) as u8;
        assert!(decode_declaration(&f).is_none(), "device output count over the ceiling");
    }

    #[test]
    fn rejects_an_oversized_payload() {
        let big = vec![VERSION; MAX_DECL_BYTES + 1];
        assert!(decode_declaration(&big).is_none());
    }

    #[test]
    fn a_string_length_running_past_the_end_is_refused() {
        let mut e = Enc::new();
        e.u8(VERSION).u8(1).u8(0).u8(0).u8(0).u8(0);
        e.0.push(20); // claims a 20-byte device name...
        e.0.extend_from_slice(b"short"); // ...but supplies 5
        assert!(decode_declaration(&e.0).is_none());
    }

    #[test]
    fn a_string_longer_than_the_cap_is_refused() {
        let mut e = Enc::new();
        e.u8(VERSION).u8(1).u8(0).u8(0).u8(0).u8(0);
        e.0.push((MAX_NAME + 1) as u8);
        e.0.extend(std::iter::repeat(b'x').take(MAX_NAME + 1));
        assert!(
            decode_declaration(&e.0).is_none(),
            "a length above the cap means the peer is not writing this format"
        );
    }

    #[test]
    fn an_unknown_kind_is_surfaced_not_hidden() {
        // A newer engine with a source kind this bridge predates. Showing "unknown:7" is honest;
        // silently naming it "silence" would display a route that is not the one in force.
        let mut e = Enc::new();
        e.u8(VERSION)
            .u8(0b001)
            .u8(1)
            .u8(0)
            .u8(0)
            .u8(0)
            .str("")
            .port(0b1111, NO_PAIR, 7, 0, 0, "Input A L");
        let d = decode_declaration(&e.0).unwrap();
        assert_eq!(d.inputs[0].route.kind, "unknown:7");
        assert_eq!(d.inputs[0].route.device_ch, None);
        assert_eq!(d.inputs[0].route.bus, None);
    }

    #[test]
    fn a_loopback_route_with_no_bus_reports_no_bus() {
        // LOOP_NONE on a loopback route is the host's bug, not ours; report it as "no bus" rather
        // than inventing bus A. The 7.3 loader refuses this shape on the way in for the same reason.
        let mut e = Enc::new();
        e.u8(VERSION)
            .u8(0b001)
            .u8(1)
            .u8(0)
            .u8(0)
            .u8(0)
            .str("")
            .port(0b1111, NO_PAIR, 2, 0, 0, "Input A L");
        let d = decode_declaration(&e.0).unwrap();
        assert_eq!(d.inputs[0].route.kind, "loopback");
        assert_eq!(d.inputs[0].route.bus, None);
    }

    #[test]
    fn max_decl_bytes_matches_the_cpp_bound() {
        // Mirrors nxhost::kRoutingDeclMaxBytes. If the C++ side grows the port vocabulary or a cap,
        // this number must move with it — a bridge that refuses a legitimate declaration is a routing
        // page that vanishes for no visible reason.
        assert_eq!(MAX_DECL_BYTES, 2752);
    }

    #[test]
    fn declaration_none_hides_the_page() {
        let d = Declaration::none();
        assert!(!d.routable);
        assert!(!d.system_audio);
    }

    // ── The write path ──────────────────────────────────────────────────────────────────────────

    fn decl() -> Declaration {
        decode_declaration(&fixture()).unwrap()
    }

    fn route(kind: &str, ch: Option<u8>, bus: Option<&str>) -> Route {
        Route { kind: kind.to_string(), device_ch: ch, bus: bus.map(str::to_string) }
    }

    #[test]
    fn encodes_a_valid_map_positionally() {
        let d = decl();
        let req = MapRequest {
            inputs: vec![route("device", Some(3), None), route("loopback", None, Some("A"))],
            outputs: vec![route("device", Some(1), None), route("none", None, None)],
        };
        let bytes = encode_apply(&req, &d).expect("a valid map must encode");
        // [nIn][nOut] then 3 bytes per port, in declaration order.
        assert_eq!(bytes.len(), 2 + 3 * 4);
        assert_eq!(bytes[0], 2);
        assert_eq!(bytes[1], 2);
        assert_eq!(&bytes[2..5], &[1, 3, 0], "input 0: device, ch 3");
        assert_eq!(&bytes[5..8], &[2, 0, 1], "input 1: loopback, bus A");
        assert_eq!(&bytes[8..11], &[1, 1, 0], "output 0: device, ch 1");
        assert_eq!(&bytes[11..14], &[0, 0, 0], "output 1: none");
    }

    #[test]
    fn ordinal_zero_is_direction_aware_on_the_way_in_too() {
        // "silence" is only an INPUT kind and "none" only an OUTPUT kind; accepting either on the
        // wrong side would encode ordinal 0 for a port that meant something else.
        let d = decl();
        let bad_in = MapRequest {
            inputs: vec![route("none", None, None), route("silence", None, None)],
            outputs: vec![route("none", None, None), route("none", None, None)],
        };
        assert!(encode_apply(&bad_in, &d).is_err(), "'none' is not an input kind");

        let bad_out = MapRequest {
            inputs: vec![route("silence", None, None), route("silence", None, None)],
            outputs: vec![route("silence", None, None), route("none", None, None)],
        };
        assert!(encode_apply(&bad_out, &d).is_err(), "'silence' is not an output kind");
    }

    #[test]
    fn refuses_a_map_whose_length_is_not_the_declared_one() {
        let d = decl();
        let short = MapRequest {
            inputs: vec![route("silence", None, None)],
            outputs: vec![route("none", None, None), route("none", None, None)],
        };
        let err = encode_apply(&short, &d).expect_err("a short map must be refused");
        assert!(err.contains('2') && err.contains('1'), "the message must name both counts: {err}");
    }

    #[test]
    fn refuses_incomplete_routes_naming_the_port_as_the_screen_does() {
        let d = decl();
        let no_ch = MapRequest {
            inputs: vec![route("device", None, None), route("silence", None, None)],
            outputs: vec![route("none", None, None), route("none", None, None)],
        };
        let err = encode_apply(&no_ch, &d).unwrap_err();
        assert!(err.contains("Input A L"), "must name the port from the declaration: {err}");

        let no_bus = MapRequest {
            inputs: vec![route("loopback", None, None), route("silence", None, None)],
            outputs: vec![route("none", None, None), route("none", None, None)],
        };
        assert!(encode_apply(&no_bus, &d).unwrap_err().contains("Input A L"));

        let bad_bus = MapRequest {
            inputs: vec![route("loopback", None, Some("Z")), route("silence", None, None)],
            outputs: vec![route("none", None, None), route("none", None, None)],
        };
        assert!(encode_apply(&bad_bus, &d).unwrap_err().contains('Z'));

        let bad_kind = MapRequest {
            inputs: vec![route("magic", None, None), route("silence", None, None)],
            outputs: vec![route("none", None, None), route("none", None, None)],
        };
        assert!(encode_apply(&bad_kind, &d).unwrap_err().contains("magic"));
    }

    #[test]
    fn refuses_any_map_on_a_host_that_declares_no_routing() {
        let none = Declaration::none();
        let req = MapRequest { inputs: vec![], outputs: vec![] };
        assert!(
            encode_apply(&req, &none).is_err(),
            "an empty map against a non-routable host must not be sent as a no-op success"
        );
    }

    #[test]
    fn decodes_an_apply_reply() {
        // Accepted, no warnings.
        let mut r = vec![1u8, 0, 0];
        assert_eq!(decode_apply_reply(&r), Some((true, vec![])));

        // Accepted with two warnings.
        let text = b"Booth out L is silent.\nFX A send has only one channel routed.";
        r = vec![1u8];
        r.extend_from_slice(&(text.len() as u16).to_le_bytes());
        r.extend_from_slice(text);
        let (ok, msgs) = decode_apply_reply(&r).unwrap();
        assert!(ok);
        assert_eq!(msgs.len(), 2);
        assert!(msgs[1].starts_with("FX A send"));

        // Refused with a reason.
        let why = b"Port count does not match this engine.";
        r = vec![0u8];
        r.extend_from_slice(&(why.len() as u16).to_le_bytes());
        r.extend_from_slice(why);
        let (ok, msgs) = decode_apply_reply(&r).unwrap();
        assert!(!ok);
        assert_eq!(msgs, vec!["Port count does not match this engine."]);
    }

    /// THE SEAM. This is the gate that was missing when F1 shipped.
    ///
    /// `blob()` in `control_channel.rs` strips a `[u16 len]` from EVERY sentinel reply and hands the
    /// remainder to the decoder. `decode_apply_reply` then expects `[u8 ok][u16 tlen][text]`. Both
    /// halves had tests and both passed; nothing tested their COMPOSITION, so the fact that
    /// `sendRoutingResult` emitted no outer length went unnoticed — a clean apply came back as HTTP
    /// 502 with the map already applied, and a reply carrying text mis-framed and dropped the control
    /// socket.
    ///
    /// So this test speaks the bytes the C++ actually puts on the wire
    /// (`ControlServer.h::sendRoutingResult`: `[u16 bodyLen][u8 ok][u16 tlen][text]`), performs the
    /// same strip `blob()` performs, and asserts the outcome. Keep it byte-literal: the moment it
    /// describes the framing in prose instead of bytes, it stops being a gate.
    #[test]
    fn the_apply_reply_survives_the_blob_reader_that_strips_the_outer_length() {
        /// Exactly what `sendRoutingResult` writes.
        fn on_the_wire(ok: bool, text: &str) -> Vec<u8> {
            let t = text.as_bytes();
            let body_len = 3 + t.len();
            let mut v = Vec::new();
            v.extend_from_slice(&(body_len as u16).to_le_bytes()); // the outer prefix F1 was missing
            v.push(if ok { 1 } else { 0 });
            v.extend_from_slice(&(t.len() as u16).to_le_bytes());
            v.extend_from_slice(t);
            v
        }
        /// Exactly what `blob()` does: read `[u16 len]`, refuse an out-of-range length, return the rest.
        fn as_blob_reader_sees_it(wire: &[u8]) -> Option<Vec<u8>> {
            if wire.len() < 2 {
                return None;
            }
            let len = u16::from_le_bytes([wire[0], wire[1]]) as usize;
            if len == 0 || len > MAX_DECL_BYTES || wire.len() < 2 + len {
                return None;
            }
            Some(wire[2..2 + len].to_vec())
        }

        // The case that returned 502 while the map HAD been applied: ok, no warnings.
        let wire = on_the_wire(true, "");
        assert_eq!(wire, vec![3, 0, 1, 0, 0], "the exact bytes a clean apply puts on the wire");
        let payload = as_blob_reader_sees_it(&wire).expect("the blob reader must accept it");
        assert_eq!(
            decode_apply_reply(&payload),
            Some((true, vec![])),
            "a clean apply must decode as SUCCESS — this returned None (=> HTTP 502) before F1"
        );

        // The case that mis-framed and dropped the control socket: a refusal with text.
        let why = "This host does not offer audio routing.";
        let wire = on_the_wire(false, why);
        let payload = as_blob_reader_sees_it(&wire).expect("the blob reader must accept it");
        let (ok, msgs) = decode_apply_reply(&payload).expect("must decode");
        assert!(!ok);
        assert_eq!(msgs, vec![why]);

        // Warnings on success, several of them, '\n'-separated.
        let wire = on_the_wire(true, "Booth out L is silent.\nFX A send has only one channel routed.");
        let payload = as_blob_reader_sees_it(&wire).unwrap();
        let (ok, msgs) = decode_apply_reply(&payload).unwrap();
        assert!(ok);
        assert_eq!(msgs.len(), 2);

        // And the longest reply the engine can emit must still fit the reader's bound, or a
        // fully-warned apply would drop the socket instead of reporting.
        let max_text = "w".repeat(1024); // nxhost::kRoutingMsgMax
        let wire = on_the_wire(true, &max_text);
        assert!(
            as_blob_reader_sees_it(&wire).is_some(),
            "the maximum reply must be within MAX_DECL_BYTES, else a fully-warned apply is unreadable"
        );
    }

    #[test]
    fn rejects_a_malformed_apply_reply() {
        assert!(decode_apply_reply(&[]).is_none());
        assert!(decode_apply_reply(&[1, 0]).is_none(), "header short");
        assert!(decode_apply_reply(&[1, 5, 0]).is_none(), "declares 5 bytes, supplies none");
        assert!(decode_apply_reply(&[1, 0, 0, 7]).is_none(), "trailing byte");
    }

    #[test]
    fn a_bridge_refusal_carries_the_same_shape_as_a_host_refusal() {
        // The story's requirement: a caller gets MapResult with `error` set even on a 400, so the UI
        // renders one thing instead of interpreting a status code.
        let r = MapResult::refused("bad JSON");
        assert!(!r.ok);
        assert_eq!(r.error.as_deref(), Some("bad JSON"));
        assert!(r.warnings.is_empty());
        let v: serde_json::Value = serde_json::to_value(&r).unwrap();
        assert_eq!(v["ok"], false);
        assert_eq!(v["error"], "bad JSON");
        assert!(v.get("declaration").is_none(), "no surface to echo on a refusal");
    }

    #[test]
    fn a_declaration_round_trips_through_json_as_the_spa_sees_it() {
        let d = decl();
        let v = serde_json::to_value(&d).unwrap();
        // The fields the SPA must be able to render WITHOUT any table of its own.
        assert_eq!(v["inputs"][0]["label"], "Input A L");
        assert_eq!(v["inputs"][0]["allowed"][3], "system");
        assert_eq!(v["inputs"][0]["route"]["kind"], "device");
        assert_eq!(v["device_inputs"][1], "Mic 2");
        // An absent field must be ABSENT, not null: the SPA distinguishes "no channel" from
        // "channel 0", and `null` in a select value is how a 0 gets rendered as blank.
        assert!(v["outputs"][1]["route"].get("device_ch").is_none());
        assert!(v["inputs"][0]["route"].get("bus").is_none());
    }

    // ── DeclarationCache ────────────────────────────────────────────────────────────────────────

    #[tokio::test]
    async fn cache_fetches_once_within_the_ttl() {
        let cache = DeclarationCache::new(std::time::Duration::from_secs(60));
        let calls = std::sync::Arc::new(std::sync::atomic::AtomicUsize::new(0));

        for _ in 0..5 {
            let calls = calls.clone();
            let d = cache
                .get(|| async move {
                    calls.fetch_add(1, std::sync::atomic::Ordering::SeqCst);
                    Some(fixture())
                })
                .await;
            assert!(d.routable);
        }
        assert_eq!(
            calls.load(std::sync::atomic::Ordering::SeqCst),
            1,
            "an unauthenticated endpoint must not drive one engine round trip per request"
        );
    }

    #[tokio::test]
    async fn cache_refetches_once_the_ttl_expires() {
        // Zero TTL == always stale, which is the boundary the device-change case relies on.
        let cache = DeclarationCache::new(std::time::Duration::ZERO);
        let calls = std::sync::Arc::new(std::sync::atomic::AtomicUsize::new(0));
        for _ in 0..3 {
            let calls = calls.clone();
            cache
                .get(|| async move {
                    calls.fetch_add(1, std::sync::atomic::Ordering::SeqCst);
                    Some(fixture())
                })
                .await;
        }
        assert_eq!(calls.load(std::sync::atomic::Ordering::SeqCst), 3);
    }

    #[tokio::test]
    async fn a_failed_fetch_with_nothing_cached_is_not_routable() {
        let cache = DeclarationCache::new(std::time::Duration::from_secs(60));
        let d = cache.get(|| async { None }).await;
        assert!(!d.routable, "engine down => the page is absent, not broken");
    }

    #[tokio::test]
    async fn a_failed_fetch_keeps_the_last_good_declaration_and_retries() {
        let cache = DeclarationCache::new(std::time::Duration::ZERO);
        let good = cache.get(|| async { Some(fixture()) }).await;
        assert!(good.routable);

        // Engine restarting: the page must not blink out.
        let during = cache.get(|| async { None }).await;
        assert!(during.routable, "a transient failure must not revert to 'nothing routable'");
        assert_eq!(during.device_name, "Test Device");

        // And the failure must not have been cached as success — the next call fetches again.
        let after = cache.get(|| async { Some(fixture()) }).await;
        assert!(after.routable);
    }

    #[tokio::test]
    async fn a_malformed_reply_is_treated_as_a_failed_fetch() {
        let cache = DeclarationCache::new(std::time::Duration::from_secs(60));
        let d = cache.get(|| async { Some(vec![0xEE, 0x01, 0x02]) }).await;
        assert!(!d.routable, "garbage must not be presented as a surface");
    }
}
