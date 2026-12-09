// SPDX-License-Identifier: PolyForm-Shield-1.0.0
/**
 * REST client for the host's audio I/O routing (story 7.6).
 *
 * **This file deliberately contains no knowledge of the product's I/O.** No port names, no channel
 * counts, no list of which source kinds exist. Every one of those comes from the bridge, which reads
 * them from the audio host's own declaration. That is AC2, and the reason for it is story 7.9: making
 * the Bela's I/O selectable must be a change to what the host DECLARES, not a change to this app. If
 * you find yourself adding a table of port labels here, the story has gone wrong.
 *
 * Endpoints (webapp/backend/src/main.rs, mirrored from the `midi-map` pair):
 *   GET  /api/routing/map  -> Declaration   the routable surface + the device's real channel list
 *   POST /api/routing/map  <- MapRequest    apply a whole map; -> MapResult (even on a 400)
 *
 * Both are behind the story 7.5 auth gate, so `apiFetchAbsolute` is mandatory rather than a
 * preference: a bare `fetch` sends no session cookie and turns an expired session into
 * `Error: <url>: 401` instead of a login prompt.
 */

import {BRIDGE_URL} from '@/lib/sushi';
import {apiFetchAbsolute} from '@/lib/auth';

const API = `${BRIDGE_URL}/api/routing`;

/**
 * Where one port is routed.
 *
 * `kind` is a string from the host, not a union type this file closes over — an engine newer than this
 * bundle can report a kind we have never heard of (the bridge passes it through as `unknown:<n>`), and
 * the UI must show that rather than silently rewriting it to something it recognises.
 */
export type Route = {
    kind: string;
    /** Present iff `kind === 'device'`. 0-BASED engine/buffer index. */
    device_ch?: number;
    /** Present iff `kind === 'loopback'`. `'A'` or `'B'`. */
    bus?: string;
};

/** One engine port, as the host declares it. */
export type PortDecl = {
    /** Operator-facing name. Rendered as given — this app holds no table of these. */
    label: string;
    /** The kinds this port accepts. The selector is built from THIS, not from a local list. */
    allowed: string[];
    /** Index of the stereo partner in the same array, absent for a mono port (inputs C and D). */
    pair?: number;
    route: Route;
};

export type Declaration = {
    /** False => this host offers no routing. The module is absent for that reason alone (AC2). */
    routable: boolean;
    /** Is "System audio" offered as an input source here (story 7.8)? */
    system_audio: boolean;
    /** Does this host have the two internal FX loopback buses? */
    loopback_buses: boolean;
    /** The current audio device, or '' when none is open. */
    device_name: string;
    inputs: PortDecl[];
    outputs: PortDecl[];
    /** The device's REAL channel names, in channel order (AC4). */
    device_inputs: string[];
    device_outputs: string[];
};

/** A whole map, positionally addressed: entry `i` is declaration port `i`. */
export type MapRequest = {inputs: Route[]; outputs: Route[]};

/**
 * The outcome of an apply.
 *
 * `warnings` arrive on SUCCESS — legal configurations that will surprise the operator (a channel this
 * device does not have; a half-routed stereo stage). `error` arrives on refusal. `declaration` is the
 * host's re-read surface, so the UI shows what the host now believes rather than what we sent.
 */
export type MapResult = {
    ok: boolean;
    declaration: Declaration | null;
    warnings: string[];
    error: string | null;
};

/** An empty, not-routable declaration — the shape to fall back to, never `null` polarity guesses. */
export const NO_ROUTING: Declaration = {
    routable: false,
    system_audio: false,
    loopback_buses: false,
    device_name: '',
    inputs: [],
    outputs: [],
    device_inputs: [],
    device_outputs: [],
};

function asRoute(v: unknown): Route {
    const o = (v ?? {}) as Partial<Route>;
    return {
        kind: typeof o.kind === 'string' ? o.kind : 'silence',
        device_ch: typeof o.device_ch === 'number' ? o.device_ch : undefined,
        bus: typeof o.bus === 'string' ? o.bus : undefined,
    };
}

function asPort(v: unknown): PortDecl {
    const o = (v ?? {}) as Partial<PortDecl>;
    return {
        label: typeof o.label === 'string' ? o.label : '',
        allowed: Array.isArray(o.allowed) ? o.allowed.filter((k): k is string => typeof k === 'string') : [],
        pair: typeof o.pair === 'number' ? o.pair : undefined,
        route: asRoute(o.route),
    };
}

function asStrings(v: unknown): string[] {
    return Array.isArray(v) ? v.map((s) => (typeof s === 'string' ? s : '')) : [];
}

/** Normalise a declaration defensively — an older/newer bridge must degrade, never throw mid-render. */
export function asDeclaration(v: unknown): Declaration {
    const o = (v ?? {}) as Partial<Declaration>;
    return {
        routable: !!o.routable,
        system_audio: !!o.system_audio,
        loopback_buses: !!o.loopback_buses,
        device_name: typeof o.device_name === 'string' ? o.device_name : '',
        inputs: Array.isArray(o.inputs) ? o.inputs.map(asPort) : [],
        outputs: Array.isArray(o.outputs) ? o.outputs.map(asPort) : [],
        device_inputs: asStrings(o.device_inputs),
        device_outputs: asStrings(o.device_outputs),
    };
}

export async function fetchRouting(): Promise<Declaration> {
    const res = await apiFetchAbsolute(`${API}/map`, {cache: 'no-store'});
    if (!res.ok) throw new Error(`${API}/map: ${res.status} ${await res.text().catch(() => '')}`);
    return asDeclaration(await res.json());
}

/**
 * Apply a whole map. Returns the outcome even on a 400, so the caller renders one object instead of
 * interpreting a status code — the same contract as `saveMap` in `midiApi.ts`.
 */
export async function applyRouting(map: MapRequest): Promise<MapResult> {
    const res = await apiFetchAbsolute(`${API}/map`, {method: 'POST', body: JSON.stringify(map)});
    const data = (await res.json().catch(() => ({}))) as Partial<MapResult>;
    if (!res.ok && data?.error == null) throw new Error(`apply routing: ${res.status}`);
    return {
        ok: !!data?.ok,
        declaration: data?.declaration ? asDeclaration(data.declaration) : null,
        warnings: Array.isArray(data?.warnings) ? data.warnings : [],
        error: data?.error ?? null,
    };
}

// ── Pure helpers the UI needs, kept out of the component so they are readable and reusable ──────

/**
 * Human label for a kind, WITHOUT enumerating what kinds exist.
 *
 * The map is a display courtesy for the kinds we know about today; anything else falls through to the
 * host's own string. So a newer engine's source appears as itself rather than being hidden — and this
 * function never decides whether a kind is *offered*, which is `allowed`'s job alone.
 */
export function kindLabel(kind: string): string {
    switch (kind) {
        case 'silence':
            return 'Silent';
        case 'none':
            return 'Not routed';
        case 'device':
            return 'Audio device';
        case 'loopback':
            return 'Internal FX bus';
        case 'system':
            return 'System audio';
        default:
            return kind;
    }
}

/**
 * Label a device channel the way an operator reads a jack: 1-based, with the device's own name.
 *
 * The engine index is 0-based (`Config.h`'s convention) and the webapp labels jacks 1-based. That
 * translation lives HERE and nowhere else, and it is the only place in this feature where the two
 * numberings meet.
 */
export function channelLabel(index: number, names: string[]): string {
    const name = names[index];
    const jack = index + 1;
    if (!name) return `Channel ${jack}`;
    // Many drivers already name the channel "1", "Input 1", etc. Prefixing those would read "1 — 1".
    return name.trim() === String(jack) ? `Channel ${jack}` : `${jack} — ${name}`;
}

/** Is a route fully specified? An incomplete one is refused by the bridge, so Apply must be disabled. */
export function routeComplete(r: Route): boolean {
    if (r.kind === 'device') return typeof r.device_ch === 'number';
    if (r.kind === 'loopback') return r.bus === 'A' || r.bus === 'B';
    return true;
}

/** Is this port routed to anything at all? (`silence` on an input, `none` on an output are not.) */
export function isRouted(r: Route): boolean {
    return r.kind !== 'silence' && r.kind !== 'none';
}

/**
 * The half-routed stereo stages in a set of output routes, by partner index pair.
 *
 * Why the UI cares: `prepareOutputs()` skips an output stage unless BOTH its ports are routed, so
 * routing one side silences the WHOLE stage. The host accepts it with a warning (it is legal, and the
 * operator may be mid-edit); this app prevents it at input time, which is what the story asks for.
 * Returns the indices of ports whose partner disagrees with them.
 */
export function halfRoutedOutputs(ports: PortDecl[], routes: Route[]): Set<number> {
    const bad = new Set<number>();
    ports.forEach((p, i) => {
        if (p.pair === undefined || routes[i] === undefined) return;
        const other = routes[p.pair];
        if (other === undefined) return;
        if (isRouted(routes[i]) !== isRouted(other)) bad.add(i);
    });
    return bad;
}
