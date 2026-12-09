// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import {BRIDGE_URL} from '@/lib/sushi';
import {getAuthState, onAuthState} from '@/lib/auth';   // story 7.5: never retry into an auth wall
import type {MidiEventKind} from '@/lib/midiApi';

// One app-wide WebSocket to the bridge's /ws/midi-learn. Each frame is one decoded MIDI event
// (JSON). Fans parsed events out to all subscribers; auto-reconnects with backoff; closes when
// no subscribers. Mirrors lib/sampleEvents.ts, but carries a typed payload.
export type LearnEvent = {
    device: string;
    kind: MidiEventKind;
    channel: number;
    number: number;
    value: number;
};

const WS_URL = BRIDGE_URL.replace(/^http/, 'ws') + '/ws/midi-learn';
const BACKOFF_MIN_MS = 500;
const BACKOFF_MAX_MS = 8000;

const subs = new Set<(ev: LearnEvent) => void>();
const openSubs = new Set<() => void>();
let ws: WebSocket | null = null;
let backoffMs = BACKOFF_MIN_MS;
let reconnectTimer: ReturnType<typeof setTimeout> | null = null;

function connect(): void {
    let sock: WebSocket;
    try {
        sock = new WebSocket(WS_URL);
    } catch {
        scheduleReconnect();
        return;
    }
    ws = sock;
    sock.onopen = () => {
        backoffMs = BACKOFF_MIN_MS;
        // Notify open-subscribers so they can resync state the event stream doesn't carry (the
        // persisted map + learn gate) on both the first connect and every reconnect (AC6 / D2).
        openSubs.forEach((cb) => {
            try {
                cb();
            } catch {
                /* subscriber errors are their own problem */
            }
        });
    };
    sock.onmessage = (e: MessageEvent) => {
        let ev: LearnEvent;
        try {
            ev = JSON.parse(String(e.data)) as LearnEvent;
        } catch {
            return; // ignore a malformed frame
        }
        subs.forEach((cb) => {
            try {
                cb(ev);
            } catch {
                /* subscriber errors are their own problem */
            }
        });
    };
    sock.onerror = () => {
        /* onclose follows; nothing to do */
    };
    sock.onclose = () => {
        if (ws === sock) {
            ws = null;
            scheduleReconnect();
        }
    };
}

function scheduleReconnect(): void {
    if (reconnectTimer || subs.size === 0) return;
    // Story 7.5 review — do not retry into an auth wall (see the identical note in sampleEvents.ts).
    // `/ws/midi-learn` is gated too, and this was the third of the three reconnect loops that missed
    // the guard `meters.ts` received.
    if (getAuthState().needsLogin) return;
    reconnectTimer = setTimeout(() => {
        reconnectTimer = null;
        if (subs.size > 0) connect();
    }, backoffMs);
    backoffMs = Math.min(backoffMs * 2, BACKOFF_MAX_MS);
}

onAuthState((s) => {
    if (!s.needsLogin && subs.size > 0 && !ws && !reconnectTimer) connect();
});

/** Subscribe to decoded MIDI events. Returns an unsubscribe function. */
export function onMidiLearn(cb: (ev: LearnEvent) => void): () => void {
    subs.add(cb);
    if (!ws) connect();
    return () => {
        subs.delete(cb);
        if (subs.size === 0) {
            // Also clear any pending reconnect timer, else it can fire after we've dropped `ws` and
            // spawn a second orphaned socket when a new subscriber reconnects (review P9).
            if (reconnectTimer) {
                clearTimeout(reconnectTimer);
                reconnectTimer = null;
            }
            if (ws) {
                ws.close();
                ws = null;
            }
        }
    };
}

/**
 * Subscribe to WS (re)connect events. Fires on every successful open — first connect and each
 * reconnect — so callers can re-fetch state the event stream itself doesn't carry (the persisted
 * map + learn gate). Returns an unsubscribe function.
 */
export function onMidiLearnOpen(cb: () => void): () => void {
    openSubs.add(cb);
    return () => {
        openSubs.delete(cb);
    };
}
