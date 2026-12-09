// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import {BRIDGE_URL} from '@/lib/sushi';
import {getAuthState, onAuthState, probeSession} from '@/lib/auth';   // story 7.5: never retry the WS into an auth wall
import {useSettingsStore} from '@/stores/settingsStore';

/**
 * Meter frame transport — one app-wide WebSocket to the bridge's
 * `GET /ws/meters` (see docs/superpowers/specs/2026-06-13-meter-shm-pipeline-design.md).
 *
 * The bridge pushes one BINARY frame every ~33 ms, little-endian, 1160 bytes:
 *   u32 layout_version (2), u32 nslots (32),
 *   then 32 × { u32 frame_counter, 8 × f32 values }.
 *
 * Perf contract: frames arrive at 30 Hz and must NOT flow through React
 * state. This module keeps the latest frame in preallocated typed arrays;
 * meter components read them from a rAF loop (`getSlotValues` returns a
 * zero-copy view) and only touch React state when their *quantized* display
 * actually changes. Nothing here allocates per frame.
 *
 * Lifecycle: refcounted via `acquireMeters()`. The socket opens on the first
 * acquire, auto-reconnects with exponential backoff, and closes when the
 * last consumer releases.
 *
 * User settings (`useSettingsStore`, persisted): `metersEnabled` gates the
 * socket entirely (acquire still refcounts, but nothing opens), and
 * `metersStreamHz` is appended as `?hz=` to the URL (the bridge clamps to its
 * cap). This module subscribes to the store, so flipping either setting
 * tears down / reconnects live without a reload.
 */

// WS frame format is stable across shm layout versions; accept v1 and v2.
// (v2 = cache-line-aligned shm layout, commit 3278fec; the per-slot offsets
// inside the WS frame are unchanged — the version field is carried through
// from the shm header but the frame wire format is identical.)
const ACCEPTED_VERSIONS = new Set([1, 2]);
const NSLOTS = 32;
const VALUES_PER_SLOT = 8;
const HEADER_BYTES = 8;
const SLOT_BYTES = 4 + VALUES_PER_SLOT * 4;
const FRAME_BYTES = HEADER_BYTES + NSLOTS * SLOT_BYTES; // 1160

/** A slot is stale (meters go dark) when its counter hasn't advanced for this long. */
const STALE_MS = 500;

const BACKOFF_MIN_MS = 500;
const BACKOFF_MAX_MS = 8000;

/** Config contract (CLAUDE.md): slot 0 = the `moses` dry-path 4-band compressor.
 *  values[0..3] = per-band post-comp peak (linear |sample|),
 *  values[4..7] = per-band gain reduction in dB (>= 0). */
export const METER_SLOT_MOSES = 0;

/** Config contract (CLAUDE.md): slot 7 = the native master safety stage
 *  (nx::MasterLimiter). values[0] = gain reduction in dB (>= 0),
 *  values[1] = post-clip peak L, values[2] = post-clip peak R,
 *  values[3] = soft-clip "bite" 0..1 (relative amplitude the clip pulled down). */
export const METER_SLOT_MASTER = 7;

/** Config contract (CLAUDE.md): slot 8 = the NJD siren panel LED.
 *  values[0] = siren_.ledLevel() (0..1, follows the switched rail: lit while the
 *  siren is powered, 0 when it is not). */
export const METER_SLOT_SIREN = 8;

/** Config contract (CLAUDE.md): slots 1-6 = the 6 gain-pot strips, written by
 *  the native InputCore. values[0]=values[1]=block peak (mono strips, |sample|).
 *  Pre- or post-gain per the global METER_TAP_PRE toggle. */
export const METER_SLOT_INPUT_A = 1;
export const METER_SLOT_INPUT_B = 2;
export const METER_SLOT_INPUT_C = 3;
export const METER_SLOT_INPUT_D = 4;
export const METER_SLOT_FXA = 5;
export const METER_SLOT_FXB = 6;

// Output stage (story 1.4). These are POST gain and POST limiter/clip — what
// actually leaves the box — whereas METER_SLOT_MASTER (7) is the BUS stage,
// measured before the output gains. A level LED fed from slot 7 would NOT follow
// the output fader; use these instead.
//   values[0] = peak L, values[1] = peak R, values[2] = gain reduction dB
// values[2] carries the SAME meaning as slot 7's values[0], so all three stages
// report gain reduction identically.
export const METER_SLOT_MASTER_OUT = 9;
export const METER_SLOT_BOOTH_OUT = 10;

// FX SEND meters (2026-07-20) — same layout: peak L, peak R, gain reduction dB,
// measured post-limiter, i.e. what actually leaves on OUT 6-9 (ENGINE indices,
// 0-based, as in Config.h — the UI labels these jacks 7/8 and 9/10, 1-based).
//
// NOT to be confused with METER_SLOT_FXA/_FXB (5/6), which meter the RETURN — the
// external hardware coming back in. These meter the SEND going out. There used to
// be no send meter at all, on the rationale that the sends were guarded by an
// always-on saturator rather than by the operator; they now carry a real limiter,
// so its gain reduction has to be visible.
export const METER_SLOT_FXA_SEND = 11;
export const METER_SLOT_FXB_SEND = 12;

// Larsen feedback killer (story 2.2). Layout matches METER_SLOT_MOSES:
// values[0..3] = notch frequency in Hz (0 = free slot),
// values[4..7] = depth in dB (always <= 0).
export const METER_SLOT_LARSEN_C = 13;
export const METER_SLOT_LARSEN_D = 14;
export const METER_SLOT_LARSEN_A = 15;
export const METER_SLOT_LARSEN_B = 16;

// Input noise gates (story 2.4): values[0..3] = gate gain A..D (0..1, 1 = open),
// values[4..7] = 1 if that input's gate is enabled, else 0.
export const METER_SLOT_GATES = 26;

// `http(s)://...` -> `ws(s)://...` — same origin as the SPA in prod,
// the device in `vite dev` (sushi.ts already resolves that).
const METERS_BASE_URL = BRIDGE_URL.replace(/^http/, 'ws') + '/ws/meters';

/** URL with the user's stream rate, read at connect time. */
function metersUrl(): string {
    return `${METERS_BASE_URL}?hz=${useSettingsStore.getState().metersStreamHz}`;
}

// ---- Latest-frame state (mutated in place, read by rAF consumers) ----
const values = new Float32Array(NSLOTS * VALUES_PER_SLOT);
const counters = new Uint32Array(NSLOTS);
/** performance.now() of the last counter advance, per slot; 0 = never. */
const lastAdvanceAt = new Float64Array(NSLOTS);
let wsOpen = false;

// ---- Connection management ----
let refs = 0;
let ws: WebSocket | null = null;
let reconnectTimer: ReturnType<typeof setTimeout> | null = null;
let backoffMs = BACKOFF_MIN_MS;

function parseFrame(buf: ArrayBuffer): void {
    if (buf.byteLength < FRAME_BYTES) return;
    const dv = new DataView(buf);
    if (!ACCEPTED_VERSIONS.has(dv.getUint32(0, true))) return;
    const nslots = Math.min(dv.getUint32(4, true), NSLOTS);
    const now = performance.now();
    let off = HEADER_BYTES;
    for (let s = 0; s < nslots; s++) {
        const counter = dv.getUint32(off, true);
        off += 4;
        if (counter !== counters[s]) {
            counters[s] = counter;
            lastAdvanceAt[s] = now;
        }
        const base = s * VALUES_PER_SLOT;
        for (let i = 0; i < VALUES_PER_SLOT; i++) {
            values[base + i] = dv.getFloat32(off, true);
            off += 4;
        }
    }
}

function connect(): void {
    if (refs <= 0 || ws) return;
    if (!useSettingsStore.getState().metersEnabled) return;
    let sock: WebSocket;
    try {
        sock = new WebSocket(metersUrl());
    } catch {
        scheduleReconnect();
        return;
    }
    sock.binaryType = 'arraybuffer';
    ws = sock;
    sock.onopen = () => {
        if (ws !== sock) return;
        wsOpen = true;
        backoffMs = BACKOFF_MIN_MS;
    };
    sock.onmessage = (ev) => {
        if (ws !== sock) return;
        if (ev.data instanceof ArrayBuffer) parseFrame(ev.data);
    };
    sock.onerror = () => {
        // onclose follows; nothing to do here.
    };
    sock.onclose = () => {
        if (ws !== sock) return;
        const wasOpen = wsOpen;
        ws = null;
        wsOpen = false;
        // A WebSocket cannot read the HTTP status of a refused upgrade. If a password is in force
        // and the socket never opened, ask the auth module whether the session is still good rather
        // than reconnecting every 8 s for ever with no login prompt (second review, 2026-10-29).
        if (!wasOpen && getAuthState().caps?.auth_required && !getAuthState().needsLogin) {
            void probeSession();
        }
        scheduleReconnect();
    };
}

function scheduleReconnect(): void {
    if (refs <= 0 || reconnectTimer) return;
    // Story 7.5 — do NOT retry into an auth wall. A refused upgrade closes the socket, and without
    // this the backoff would retry forever: pointless traffic, and it would repeatedly hit a path
    // whose failure the user cannot see. Worse, every attempt is a request the bridge must handle
    // while Argon2 is in play. Surface the login screen instead and let the successful login restart
    // the stream. NOTE: a WebSocket cannot read the HTTP status of a refused upgrade, so we rely on
    // the auth module's state (set by the REST/gRPC 401 paths and by the session probe), not on
    // anything the socket told us.
    if (getAuthState().needsLogin) return;
    const delay = backoffMs;
    backoffMs = Math.min(backoffMs * 2, BACKOFF_MAX_MS);
    reconnectTimer = setTimeout(() => {
        reconnectTimer = null;
        connect();
    }, delay);
}

// Story 7.5 review — the way BACK from an auth wall.
//
// `scheduleReconnect` bails while `needsLogin` is set and therefore arms no timer, so nothing in this
// module would ever call `connect()` again. In the normal flow that is harmless: `LoginGate` renders the
// form INSTEAD of its children, the meter consumers unmount, `refs` drops to 0, and the remount after
// login reconnects. But in the degraded states the review found — capabilities never answered, or a
// stale `auth_required: false` — the children stay mounted with `refs > 0`, and the stream would have
// stayed dead for the life of the page. Subscribing closes that hole without touching the frame path.
onAuthState((s) => {
    if (!s.needsLogin && refs > 0 && !ws && !reconnectTimer) connect();
});

function teardown(): void {
    if (reconnectTimer) {
        clearTimeout(reconnectTimer);
        reconnectTimer = null;
    }
    if (ws) {
        const sock = ws;
        ws = null; // detach handlers' guard before close fires
        try {
            sock.close();
        } catch { /* empty */ }
    }
    wsOpen = false;
    backoffMs = BACKOFF_MIN_MS;
}

// React to settings changes for the lifetime of the app: disable tears the
// socket down (consumers keep their refs and reconnect on re-enable), a
// stream-rate change reconnects with the new `?hz=`. `connect()` re-checks
// `metersEnabled`, so a disabled state never reopens.
let appliedStreamHz = useSettingsStore.getState().metersStreamHz;
useSettingsStore.subscribe((state) => {
    const hzChanged = state.metersStreamHz !== appliedStreamHz;
    appliedStreamHz = state.metersStreamHz;
    if (!state.metersEnabled) {
        teardown();
        return;
    }
    if (hzChanged) teardown(); // drop the old-rate socket (or pending retry)
    if (refs > 0 && !ws && !reconnectTimer) connect();
});

/**
 * Declare interest in meter frames. Opens the (single) WebSocket on first
 * acquire; returns a release function — the socket closes when the last
 * consumer releases. Idiomatic use: `useEffect(() => acquireMeters(), [])`.
 * No-op while `metersEnabled` is off — the store subscription connects later
 * if the user re-enables.
 */
export function acquireMeters(): () => void {
    refs++;
    connect();
    let released = false;
    return () => {
        if (released) return;
        released = true;
        refs--;
        if (refs <= 0) {
            refs = 0;
            teardown();
        }
    };
}

/**
 * Zero-copy view of a slot's 8 values. The view's contents mutate in place
 * as frames arrive — read it from a rAF loop, do not snapshot in React state.
 */
export function getSlotValues(slot: number): Float32Array {
    const base = slot * VALUES_PER_SLOT;
    return values.subarray(base, base + VALUES_PER_SLOT);
}

/**
 * The socket is open and the writer has published this slot at least once. For a slot published
 * only on change, where `isSlotFresh` would read a value at rest as stale (the pot positions).
 */
export function isSlotPublished(slot: number): boolean {
    return wsOpen && counters[slot] !== 0;
}

/**
 * A slot is fresh when the socket is open, the writer has published at least
 * once, and its frame counter advanced within the last `STALE_MS`.
 */
export function isSlotFresh(slot: number, now: number = performance.now()): boolean {
    return wsOpen && counters[slot] !== 0 && now - lastAdvanceAt[slot] < STALE_MS;
}
