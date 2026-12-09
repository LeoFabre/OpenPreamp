// SPDX-License-Identifier: PolyForm-Shield-1.0.0
/**
 * Optional bridge authentication — client half (story 7.5).
 *
 * The bridge's password is OPT-IN. With none configured `authRequired` is false and this module does
 * nothing: no login screen, no extra requests, no behavioural change at all. That is AC8.
 *
 * ## Why there is no token here
 *
 * The session lives in an `HttpOnly` cookie, so this module can never read it — deliberately. The
 * cookie is the only workable carrier because the protected surface includes `/ws/meters`, and the
 * browser `WebSocket` API cannot send custom headers (see `meters.ts`). Cookies, unlike headers, ride
 * the WebSocket upgrade automatically.
 *
 * Consequence: "am I logged in?" is not a value we hold, it is something the server answers. We track
 * it as a hint, refreshed from real request outcomes.
 *
 * ## Why capabilities are RETRIED
 *
 * `LoginGate` cannot know whether to show a form until `/api/capabilities` answers. The first version
 * called it exactly once and returned `null` on any failure, with no retry anywhere — so a single
 * transient failure (the bridge still starting after a desktop restart, a blip, any non-2xx) left
 * `caps` null forever and the gate fell through to rendering the app: a fully mounted, permanently dead
 * UI with no way to log in. The same staleness broke the other direction too — a password set while a
 * tab was open left `auth_required` false forever, so the login form never appeared. Both are fixed
 * here: retry with backoff, and re-read capabilities whenever a 401 arrives.
 */

import {BRIDGE_URL, closeSushi, forceReconnect, setAuthWall} from './sushi';

export type Capabilities = {
    platform: string;
    audio_device_routing: boolean;
    system_loopback: boolean;
    /** story 7.5: does this host have a password configured? */
    auth_required: boolean;
    /**
     * story 7.5 (review): may THIS connection manage the password without a session?
     *
     * True over loopback or the USB-C gadget interface — physical presence. False from the show
     * network. It is a DISPLAY HINT, not the authority: the bridge decides, and this only lets the UI
     * explain the rule ("plug in over USB-C") instead of walking the user into a 403 they cannot
     * interpret. Absent on an older bridge, hence optional.
     */
    auth_can_manage?: boolean;
};

/** Who set the current credential (decision D2). Gated endpoint — only readable with a session. */
export type AuthProvenance = {
    auth_required: boolean;
    set_by?: string;
    /** Unix seconds. */
    set_at?: number;
    /** True when the credential was set from a NON-loopback peer — the case worth showing. */
    set_remotely?: boolean;
};

export type AuthState = {
    /** null until `/api/capabilities` has answered once. */
    caps: Capabilities | null;
    /** True when the bridge wants a password and we do not appear to have a live session. */
    needsLogin: boolean;
    /** Last login failure, for the form to show. */
    error: string | null;
    /** Provenance of the current credential, once known (read after a successful login). */
    provenance: AuthProvenance | null;
    /**
     * Why the login form is showing, when it is not a failure: "your password was changed, log in
     * again". Set by `setPassword`, shown by `LoginGate`, cleared by the next login attempt. The
     * dialog that set the password unmounts the moment `needsLogin` flips, so its own success text
     * was never seen (second review, 2026-10-29).
     */
    notice: string | null;
};

let state: AuthState = {caps: null, needsLogin: false, error: null, provenance: null, notice: null};
const subs = new Set<(s: AuthState) => void>();

function emit(next: Partial<AuthState>): void {
    const wasBlocked = state.needsLogin;
    state = {...state, ...next};

    // Mirror the wall into `sushi.ts`, whose reconnect loop must not hammer a gated endpoint. It cannot
    // import this module (that would close a cycle) — see `setAuthWall`.
    setAuthWall(state.needsLogin);

    // Crossing from blocked to unblocked is the moment the control stream can come back. Its backoff
    // timer was suppressed while the wall was up, so without this nothing restarts it and the app stays
    // dead after a successful login.
    if (wasBlocked && !state.needsLogin) {
        try {
            forceReconnect();
        } catch {
            /* a failed reconnect must not break the auth state machine */
        }
    }

    for (const cb of subs) {
        try {
            cb(state);
        } catch {
            /* a bad subscriber must not break the others */
        }
    }
}

export function onAuthState(cb: (s: AuthState) => void): () => void {
    subs.add(cb);
    cb(state);
    return () => subs.delete(cb);
}

export function getAuthState(): AuthState {
    return state;
}

/**
 * `credentials: 'same-origin'` — the fetch default, stated explicitly because the choice matters.
 *
 * It was `'include'`, which is actively wrong here: the fetch spec fails a credentialed request whose
 * response carries `Access-Control-Allow-Origin: *`, so on a box with NO password every call from a
 * cross-origin dev SPA broke where it had worked before (an AC8 regression). Dev is same-origin now
 * (Vite proxy, decision D4), so the cookie is sent in every supported configuration, and a cross-origin
 * `VITE_BRIDGE_URL` override degrades to "no session" rather than "nothing works".
 */
export function bridgeFetch(path: string, init?: RequestInit): Promise<Response> {
    return fetch(`${BRIDGE_URL}${path}`, {credentials: 'same-origin', ...init});
}

/**
 * The shared caller for every `/api/*` client (`midiApi`, `samplerApi`, …).
 *
 * Routing them through here is what makes a dead session VISIBLE: they used bare `fetch` with no 401
 * handling, so a session ending mid-use (a password change drops every session by design) made the MIDI
 * and sampler surfaces fail with generic errors and no login prompt — the user saw a broken feature
 * rather than "log in again".
 */
export async function apiFetch(path: string, init?: RequestInit): Promise<Response> {
    const res = await bridgeFetch(path, init);
    if (res.status === 401) noteUnauthorized();
    return res;
}

/** Same, for callers that already hold an absolute URL built from `BRIDGE_URL`. */
export async function apiFetchAbsolute(url: string, init?: RequestInit): Promise<Response> {
    const res = await fetch(url, {credentials: 'same-origin', ...init});
    if (res.status === 401) noteUnauthorized();
    return res;
}

let capsTimer: ReturnType<typeof setTimeout> | null = null;
let capsBackoff = 500;
const CAPS_BACKOFF_MAX = 10_000;

/**
 * Read host capabilities, including whether a password is configured. Unauthenticated by design —
 * the SPA has to know whether to show a login screen *before* it can log in.
 *
 * Retries with backoff until it succeeds; a one-shot call was the root of the dead-UI failure described
 * in the module docs.
 */
export async function refreshCapabilities(): Promise<Capabilities | null> {
    if (capsTimer) {
        clearTimeout(capsTimer);
        capsTimer = null;
    }
    try {
        const res = await bridgeFetch('/api/capabilities', {cache: 'no-store'});
        if (!res.ok) throw new Error(String(res.status));
        const caps = (await res.json()) as Capabilities;
        capsBackoff = 500;
        const wasRequired = state.caps?.auth_required ?? false;
        // Only assert needsLogin when the server says a password exists. If it does not, force
        // needsLogin false so clearing the password immediately returns the SPA to its open state.
        emit({caps, needsLogin: caps.auth_required ? state.needsLogin : false});
        // A password that APPEARED since the last answer (the bridge finished starting after the first
        // probe ran with `caps === null`, or someone set one while this tab was open) has to be probed
        // now, or the app stays mounted with no session until some request happens to 401 (second
        // review, 2026-10-29).
        if (caps.auth_required && !wasRequired && !state.needsLogin) void probeSession();
        return caps;
    } catch {
        const delay = capsBackoff;
        capsBackoff = Math.min(capsBackoff * 2, CAPS_BACKOFF_MAX);
        capsTimer = setTimeout(() => {
            capsTimer = null;
            void refreshCapabilities();
        }, delay);
        return null;
    }
}

/**
 * Probe whether the current cookie (if any) is accepted, using a gated endpoint. `/api/midi/params`
 * is a cheap, side-effect-free GET that sits behind the gate — `/api/health` would be useless here
 * because it is deliberately left open for the desktop supervisor's liveness poll.
 */
export async function probeSession(): Promise<boolean> {
    return (await probeSessionDetailed()) === true;
}

/**
 * `true` = the cookie is accepted, `false` = the bridge said 401, `null` = the bridge could not be
 * reached (a transport error says nothing about the cookie, and must not be reported as if it did).
 */
export async function probeSessionDetailed(): Promise<boolean | null> {
    if (!state.caps?.auth_required) {
        emit({needsLogin: false});
        return true;
    }
    try {
        const res = await bridgeFetch('/api/midi/params', {cache: 'no-store'});
        const ok = res.status !== 401;
        emit({needsLogin: !ok});
        if (ok) void refreshProvenance();
        return ok;
    } catch {
        return null;
    }
}

/** Read who set the credential, so the UI can surface a remote claim (decision D2). Gated. */
export async function refreshProvenance(): Promise<void> {
    try {
        const res = await bridgeFetch('/api/auth/state', {cache: 'no-store'});
        if (!res.ok) return;
        emit({provenance: (await res.json()) as AuthProvenance});
    } catch {
        /* purely informational */
    }
}

export async function login(password: string): Promise<boolean> {
    try {
        const res = await bridgeFetch('/api/auth/login', {
            method: 'POST',
            headers: {'content-type': 'application/json'},
            body: JSON.stringify({password}),
        });
        if (res.ok) {
            emit({error: null, notice: null});
            // Do NOT trust the status code alone (review): `res.ok` says the bridge accepted the
            // password, not that the cookie was stored and will be sent back. If it will not be, the
            // gate would hide itself and drop the user into an app that 401s on every action. Confirm
            // against a gated endpoint — `probeSession` also clears `needsLogin` on success.
            const live = await probeSessionDetailed();
            if (live === null) emit({error: 'Logged in, but the bridge could not be reached to confirm the session. Try again.'});
            else if (!live) emit({error: 'Logged in, but this browser did not keep the session cookie. Allow cookies for this site.'});
            return live === true;
        }
        if (res.status === 503) {
            emit({error: 'The credential file on this box is unreadable. Set a new password from the device.'});
            return false;
        }
        if (res.status === 429) {
            const retry = res.headers.get('retry-after');
            emit({error: `Too many attempts. Wait ${retry ?? 'a moment'}s and try again.`});
            return false;
        }
        emit({error: res.status === 401 ? 'Wrong password.' : `Login failed (${res.status}).`});
        return false;
    } catch {
        emit({error: 'Could not reach the bridge.'});
        return false;
    }
}

export async function logout(): Promise<void> {
    try {
        await bridgeFetch('/api/auth/logout', {method: 'POST'});
    } catch {
        /* clearing a cookie is best-effort */
    }
    // "Sign out" has to end what the session opened: the bridge drops this session's streams on
    // its side, and the control stream is closed here rather than left to notice (second review).
    try {
        closeSushi();
    } catch {
        /* a failed teardown must not break the auth state machine */
    }
    emit({needsLogin: state.caps?.auth_required ?? false, provenance: null, notice: null});
}

/**
 * Set or clear the password (`null` clears it). A live session is required unless no password exists
 * yet — the bridge enforces that, not us.
 *
 * This exists because nothing in the SPA could reach `/api/auth/password` at all: the launcher can only
 * set the FIRST password (its POST is unauthenticated by placement), so once one existed there was no
 * way to change or clear it from any UI on either host — Task 5 requires all three without editing a
 * file by hand.
 */
export async function setPassword(
    next: string | null,
): Promise<{ok: true} | {ok: false; error: string}> {
    try {
        const res = await bridgeFetch('/api/auth/password', {
            method: 'POST',
            headers: {'content-type': 'application/json'},
            body: JSON.stringify({password: next}),
        });
        if (res.status === 401) {
            noteUnauthorized();
            return {ok: false, error: 'Your session expired. Log in again.'};
        }
        const body = (await res.json().catch(() => ({}))) as {ok?: boolean; error?: string};
        if (!res.ok || body.ok === false) {
            return {ok: false, error: body.error ?? `The bridge answered ${res.status}.`};
        }
        // Changing the password drops EVERY session, including this one (D3), so re-read capabilities
        // and let the gate reappear if a password is now in force. The notice travels with the gate:
        // the panel that called us unmounts the moment `needsLogin` flips.
        await refreshCapabilities();
        if (next !== null) {
            emit({
                needsLogin: true,
                provenance: null,
                notice: 'Password set. Every open session was signed out, including this one. Log in again with the new password.',
            });
        }
        return {ok: true};
    } catch {
        return {ok: false, error: 'Could not reach the bridge.'};
    }
}

/**
 * Called by any transport that sees a 401 — it means the session is gone (expired, logged out
 * elsewhere, or the password was changed, which drops every session by design). Flipping this makes
 * the login screen appear instead of leaving the UI silently dead.
 *
 * It also RE-READS capabilities. Without that, a 401 arriving while `caps` is null — or stale at
 * `auth_required: false`, e.g. a password was set from the launcher while this tab was open — sets
 * `needsLogin` on a gate whose first condition still short-circuits to rendering the app, so the prompt
 * never appears and every request keeps failing.
 */
export function noteUnauthorized(): void {
    if (!state.needsLogin) emit({needsLogin: true});
    if (!state.caps?.auth_required) void refreshCapabilities();
}
