// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import {BRIDGE_URL} from '@/lib/sushi';
import {getAuthState, onAuthState} from '@/lib/auth';   // story 7.5: never retry into an auth wall

// One app-wide WebSocket to the bridge's /ws/samples. Fans "changed" pushes out
// to all subscribers; auto-reconnects with backoff; closes when no subscribers.
const WS_URL = BRIDGE_URL.replace(/^http/, 'ws') + '/ws/samples';
const BACKOFF_MIN_MS = 500;
const BACKOFF_MAX_MS = 8000;

const subs = new Set<() => void>();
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
    };
    sock.onmessage = () => {
        subs.forEach((cb) => {
            try {
                cb();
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
    // Story 7.5 review — do not retry into an auth wall. `/ws/samples` is gated, so a refused upgrade
    // would otherwise be retried on a doubling backoff forever, invisibly. Only `meters.ts` got this
    // guard when 7.5 shipped; this is one of the three loops that were missed. The subscription below
    // is the way back, since bailing here arms no timer.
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

/** Subscribe to "samples changed" pushes. Returns an unsubscribe function. */
export function onSampleChange(cb: () => void): () => void {
    subs.add(cb);
    if (!ws) connect();
    return () => {
        subs.delete(cb);
        if (subs.size === 0 && ws) {
            ws.close();
            ws = null;
        }
    };
}
