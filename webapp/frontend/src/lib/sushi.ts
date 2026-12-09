// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import {makeKey, useParamStore} from '@/stores/paramStore';
import {useProcTrackStore} from '@/stores/procStore';
import {roundFormatted} from '@/utils/format/roundFormatted';
import {createClient} from '@connectrpc/connect';
import {createGrpcWebTransport} from '@connectrpc/connect-web';
import {
    AudioGraphController,
    KeyboardController,
    NotificationController,
    ParameterController,
    PluginType_Type,
} from '@/gen/sushi_rpc_pb';

// Served by nexus-bridge (gRPC-Web + SPA on the same origin) — in dev TOO, since story 7.5's review
// decision D4 added a Vite dev proxy (`vite.config.ts`). Dev used to point straight at
// `http://bela.local:8080`, which is cross-SITE from `localhost:5173`, so the `SameSite=Strict`
// session cookie was never attached and authenticated dev was impossible. Same-origin everywhere means
// no CORS is involved at all, in dev or production.
//
// `VITE_BRIDGE_URL` still overrides for odd setups; note that a CROSS-ORIGIN override cannot carry the
// session cookie (see the `credentials` note on `bridgeFetch`). Point the proxy at a device with
// NEXUS_BRIDGE_TARGET instead.
export const BRIDGE_URL: string =
    (import.meta as any).env?.VITE_BRIDGE_URL || window.location.origin;

/**
 * "The bridge is asking for a password and we do not have a session" — mirrored here by `auth.ts`
 * rather than read from it.
 *
 * The dependency has to run one way: `auth.ts` imports `BRIDGE_URL` from this module, so a static
 * `import {getAuthState} from './auth'` here would close a cycle (the existing 401 hook in the
 * transport below dodges it with a dynamic import for the same reason). Pushing the flag down is
 * cheaper than making every reconnect path async.
 */
let authWall = false;

export function setAuthWall(v: boolean): void {
    authWall = v;
}

export type BridgeStateSnapshot = {
    readyState: 0 | 1 | 2 | 3; // 0=Connecting, 1=Open, 2=Closing, 3=Closed
    url?: string | null;
    lastMessageAt?: number | null;
    lastError?: string | null;
    reconnects?: number;
};

type Subscriber = (s: BridgeStateSnapshot) => void;

const subs = new Set<Subscriber>();
let snapshot: BridgeStateSnapshot = {
    readyState: 3,
    url: null,
    lastMessageAt: null,
    lastError: null,
    reconnects: 0,
};

function push(next: Partial<BridgeStateSnapshot>) {
    snapshot = {...snapshot, ...next};
    for (const cb of subs) {
        try {
            cb(snapshot);
        } catch { /* empty */ }
    }
}

/** Subscribe to bridge connection state changes. Returns an unsubscribe. */
export function onBridgeState(cb: Subscriber): () => void {
    subs.add(cb);
    try {
        cb(snapshot);
    } catch { /* empty */ }
    return () => subs.delete(cb);
}

export function getBridgeSnapshot(): BridgeStateSnapshot {
    return snapshot;
}

// ---- gRPC-Web clients ----
/**
 * Story 7.5: the control transport must carry the session cookie, and must report a 401 so the UI can
 * show the login screen instead of appearing dead.
 *
 * `credentials: 'same-origin'` — which is also the fetch default, stated explicitly because the choice
 * matters. It was `'include'`, and that was a regression: `include` on a response carrying
 * `Access-Control-Allow-Origin: *` fails the CORS check outright, so with NO password configured every
 * gRPC-Web call from a cross-origin dev SPA started failing where it had worked before (an AC8 break).
 * Dev is same-origin now via the Vite proxy (decision D4), so `same-origin` sends the cookie in every
 * supported configuration; a cross-origin `VITE_BRIDGE_URL` override degrades to "no session" instead
 * of "nothing works at all".
 *
 * The 401 is intercepted here rather than per-call because connect-web surfaces transport errors as
 * ConnectError, where an auth failure would be indistinguishable from any other stream failure.
 */
const transport = createGrpcWebTransport({
    baseUrl: BRIDGE_URL,
    fetch: async (input, init) => {
        const res = await fetch(input, {credentials: 'same-origin', ...init});
        if (res.status === 401) {
            // Imported lazily to avoid a module cycle: auth.ts imports BRIDGE_URL from this file.
            const {noteUnauthorized} = await import('./auth');
            noteUnauthorized();
        }
        return res;
    },
});
const audioGraph = createClient(AudioGraphController, transport);
const parameters = createClient(ParameterController, transport);
const notifications = createClient(NotificationController, transport);
const keyboard = createClient(KeyboardController, transport);

// ---- Name <-> id registry (sushi talks ids, the UI talks names) ----
type ParamEntry = {id: number; unit: string};
type ProcEntry = {id: number; trackName: string; params: Map<string, ParamEntry>};

let trackIdByName = new Map<string, number>();
let procByName = new Map<string, ProcEntry>(); // processor names are unique engine-wide
let paramNamesById = new Map<string, {trackName: string; procName: string; paramName: string; unit: string}>();
// Initial bypass state per processor, captured from GetFullState at hydration so
// the ~46 useProcessorBypass hooks read it from here instead of each firing a
// GetProcessorBypassState round-trip at connect. Kept current by setProcessorBypass.
let bypassByProc = new Map<string, boolean>();

const idKey = (processorId: number, parameterId: number) => `${processorId}:${parameterId}`;

// ---- Connection / hydration lifecycle ----
let started = false;
let generation = 0;
let abort: AbortController | null = null;
let reconnectTimer: ReturnType<typeof setTimeout> | null = null;

// DPF VST3 plugins with MIDI input (SampleTower) expose 16ch x 130 hidden
// "MIDI Ch. N CC M" mapping parameters, flagged CAN_AUTOMATE|IS_HIDDEN — sushi
// ignores IS_HIDDEN, so they must be filtered by name (2080 ghost params
// otherwise: slow hydration and enough gRPC churn to OOM the Bela).
const MIDI_CC_PARAM_RE = /^MIDI Ch\. \d+ CC \d+$/;

async function buildRegistryAndHydrate(): Promise<void> {
    // One round-trip for the entire graph. GetFullState returns every track ->
    // processor -> parameter (info + normalized + domain + formatted) and per-proc
    // bypass in a single response, served by one synchronous sushi handler of cheap
    // cached reads. This replaces the historical ~1500-call fan-out (GetAllTracks ->
    // per-track GetTrackProcessors -> per-proc GetProcessorParameters -> 2*N
    // GetParameterValue/AsString -> per-proc GetProcessorBypassState) that had to be
    // serialized to avoid OOM-killing sushi / spiking underruns (~250/s) at connect.
    const state = await audioGraph.getFullState({});

    const nextTrackIdByName = new Map<string, number>();
    const nextProcByName = new Map<string, ProcEntry>();
    const nextParamNamesById = new Map<string, {trackName: string; procName: string; paramName: string; unit: string}>();
    const nextBypassByProc = new Map<string, boolean>();
    const bulk: Record<string, {v01?: number; formatted?: string; domain?: number; unit?: string; default01?: number}> = {};
    let paramCount = 0;

    for (const t of state.tracks) {
        const track = t.info;
        if (!track) continue;
        nextTrackIdByName.set(track.name, track.id);
        for (const p of t.processors) {
            const proc = p.info;
            if (!proc) continue;
            nextBypassByProc.set(proc.name, p.bypassed);
            const params = new Map<string, ParamEntry>();
            for (const pv of p.parameters) {
                const info = pv.info;
                if (!info || MIDI_CC_PARAM_RE.test(info.name)) continue;
                params.set(info.name, {id: info.id, unit: info.unit});
                nextParamNamesById.set(idKey(proc.id, info.id), {
                    trackName: track.name, procName: proc.name, paramName: info.name, unit: info.unit,
                });
                const key = makeKey(track.name, proc.name, info.name);
                const v01 = Math.max(0, Math.min(1, pv.normalizedValue));
                bulk[key] = {
                    v01,
                    domain: pv.domainValue,
                    formatted: pv.formattedValue ? roundFormatted(pv.formattedValue) : undefined,
                    unit: info.unit,
                    // Use the engine's canonical default (ParameterInfo.default_value, field 9).
                    // Falls back to the load-time value if the bridge doesn't populate it yet
                    // (older bridge / field absent → defaultValue is 0 from proto3 zero-default,
                    // but we treat undefined-vs-zero ambiguity via the proto3 zero check: if
                    // defaultValue is exactly 0 and v01 is non-zero we can't tell, so we fall
                    // back to the old "first hydration wins" strategy for safety).
                    default01: (info.defaultValue !== undefined && info.defaultValue !== 0)
                        ? Math.max(0, Math.min(1, info.defaultValue))
                        : (useParamStore.getState().values[key]?.default01 ?? v01),
                };
                paramCount++;
            }
            nextProcByName.set(proc.name, {id: proc.id, trackName: track.name, params});
        }
    }

    trackIdByName = nextTrackIdByName;
    procByName = nextProcByName;
    paramNamesById = nextParamNamesById;
    bypassByProc = nextBypassByProc;

    // Publish the processor -> track map (components resolve track names
    // from here instead of hardcoding them).
    const trackByProc: Record<string, string> = {};
    for (const [name, entry] of nextProcByName) trackByProc[name] = entry.trackName;
    useProcTrackStore.getState().setAll(trackByProc);

    // Values + formatted strings are all present in the one response, so the store
    // is filled in a single batch (no follow-up per-param fetches).
    useParamStore.getState().setMany(bulk);
    console.log(`[sushi] registry: ${procByName.size} processors, ${paramCount} parameters (1 round-trip)`);
}

async function runConnection(gen: number): Promise<void> {
    push({readyState: 0, url: BRIDGE_URL, lastError: null});
    abort = new AbortController();
    try {
        await buildRegistryAndHydrate();
        if (gen !== generation) return;
        push({readyState: 1, lastMessageAt: Date.now()});

        for await (const update of notifications.subscribeToParameterUpdates(
            {parameters: []},
            {signal: abort.signal},
        )) {
            if (gen !== generation) return;
            const ident = update.parameter;
            if (!ident) continue;
            const names = paramNamesById.get(idKey(ident.processorId, ident.parameterId));
            if (!names) continue;
            useParamStore.getState().set(
                makeKey(names.trackName, names.procName, names.paramName),
                {
                    v01: Math.max(0, Math.min(1, update.normalizedValue)),
                    formatted: update.formattedValue ? roundFormatted(update.formattedValue) : undefined,
                    domain: update.domainValue,
                    unit: names.unit,
                },
            );
            push({lastMessageAt: Date.now()});
        }
        // Stream ended cleanly (sushi shut down the stream): treat as a drop.
        if (gen === generation) scheduleReconnect(gen, null);
    } catch (e: any) {
        if (gen !== generation) return;
        scheduleReconnect(gen, e?.message ?? String(e));
    }
}

function scheduleReconnect(gen: number, error: string | null) {
    console.warn('[sushi] connection lost', error ?? '');
    push({readyState: 3, lastError: error});
    if (reconnectTimer) clearTimeout(reconnectTimer);
    // Story 7.5 review — do NOT retry into an auth wall. `meters.ts` got this guard and the other three
    // reconnect loops did not, so a 401'd control stream kept re-POSTing every 1500 ms forever: traffic
    // the user cannot see failing, against the one endpoint that is expensive to answer. A successful
    // login calls `forceReconnect()` (see auth.ts), which is the path back.
    if (authWall) return;
    reconnectTimer = setTimeout(() => {
        if (gen !== generation) return;
        push({reconnects: (snapshot.reconnects ?? 0) + 1});
        void runConnection(generation);
    }, 1500);
}

/** Connect to sushi through the bridge (idempotent). */
export function initSushi(): void {
    if (started && snapshot.readyState <= 1) return;
    started = true;
    generation += 1;
    void runConnection(generation);
}

export function closeSushi(): void {
    generation += 1; // invalidate any in-flight connection
    started = false;
    if (reconnectTimer) {
        clearTimeout(reconnectTimer);
        reconnectTimer = null;
    }
    try {
        abort?.abort();
    } catch { /* empty */ }
    push({readyState: 3});
}

export function forceReconnect(): void {
    closeSushi();
    initSushi();
}

/** Re-fetch all parameter values (registry included). */
export async function resync(): Promise<void> {
    try {
        await buildRegistryAndHydrate();
        push({lastMessageAt: Date.now()});
    } catch (e: any) {
        push({lastError: e?.message ?? String(e)});
    }
}

function resolveParam(processorName: string, parameterName: string): {processorId: number; parameterId: number} | null {
    const proc = procByName.get(processorName);
    if (!proc) {
        console.warn(`[sushi] unknown processor "${processorName}"`);
        return null;
    }
    const param = proc.params.get(parameterName);
    if (!param) {
        console.warn(`[sushi] unknown parameter "${parameterName}" on "${processorName}"`,
            [...proc.params.keys()]);
        return null;
    }
    return {processorId: proc.id, parameterId: param.id};
}

export function setParam(
    trackName: string,
    processorName: string,
    parameterName: string,
    value01: number,
) {
    const ident = resolveParam(processorName, parameterName);
    if (!ident) return;
    const v01 = Math.max(0, Math.min(1, value01));
    // Optimistic local echo so the knob doesn't snap back while the RPC is
    // in flight. The bridge broadcasts a ParameterUpdate (with formattedValue)
    // for every SetParameterValue, and the subscribeToParameterUpdates loop
    // above applies both v01 and formatted to the store, so no follow-up
    // getParameterValueAsString fetch is needed.
    const key = makeKey(trackName, processorName, parameterName);
    useParamStore.getState().set(key, {v01});
    parameters
        .setParameterValue({parameter: ident, value: v01})
        .catch((e) => push({lastError: e?.message ?? String(e)}));
}

/**
 * Sushi-native processor bypass (SetProcessorBypassState — ramped, clickless).
 * Not a parameter, so it lives outside the param store; resolves by name.
 */
export async function setProcessorBypass(processorName: string, bypassed: boolean): Promise<boolean> {
    const proc = procByName.get(processorName);
    if (!proc) {
        console.warn(`[sushi] unknown processor "${processorName}"`);
        return false;
    }
    try {
        await audioGraph.setProcessorBypassState({processor: {id: proc.id}, value: bypassed});
        bypassByProc.set(processorName, bypassed); // keep the hydration cache current
        return true;
    } catch (e: any) {
        push({lastError: e?.message ?? String(e)});
        return false;
    }
}

// The common case — the ~46 useProcessorBypass hooks hydrating at connect — is
// served from the bypassByProc cache filled by GetFullState, so no gRPC round-trip
// fires (these parallel reads were the same RT-stalling burst hazard as the param
// hydration above). A live read only happens for a processor not yet in the cache
// (e.g. one freshly recreated before resync); those are chained so at most one is
// in flight at a time.
let bypassReadChain: Promise<unknown> = Promise.resolve();

/** Current bypass state of a processor, or null if unknown/unreachable. */
export async function getProcessorBypass(processorName: string): Promise<boolean | null> {
    const cached = bypassByProc.get(processorName);
    if (cached !== undefined) return cached;
    const proc = procByName.get(processorName);
    if (!proc) return null;
    const run = bypassReadChain.then(async (): Promise<boolean | null> => {
        try {
            const value = (await audioGraph.getProcessorBypassState({id: proc.id})).value;
            bypassByProc.set(processorName, value);
            return value;
        } catch (e: any) {
            push({lastError: e?.message ?? String(e)});
            return null;
        }
    });
    bypassReadChain = run.catch(() => undefined);
    return run;
}

function trackId(trackName: string): number | null {
    const id = trackIdByName.get(trackName);
    if (id === undefined) {
        console.warn(`[sushi] unknown track "${trackName}"`);
        return null;
    }
    return id;
}

/**
 * Hot-reload SampleTower: the plugin reads samples_config.json only in its
 * constructor, so deleting and re-creating the processor on the sampler track
 * makes it pick up config changes without restarting sushi. Control parameters
 * are captured before and restored after; the registry is rebuilt (ids change).
 */
export async function reloadSampleTower(): Promise<void> {
    const proc = procByName.get('SampleTower');
    const track = trackIdByName.get('sampler');
    if (!proc || track === undefined) {
        throw new Error('SampleTower or sampler track not in registry');
    }
    const before = procByName.get('sampler_gain'); // SampleTower sits in front of it

    const restore: [string, number][] = [];
    for (const name of ['Speed', 'Gain', 'LowCut Enabled', 'LowCut Freq', 'LowCut Slope']) {
        const v = useParamStore.getState().values[makeKey('sampler', 'SampleTower', name)]?.v01;
        if (typeof v === 'number') restore.push([name, v]);
    }

    await audioGraph.deleteProcessorFromTrack({processor: {id: proc.id}, track: {id: track}});
    await audioGraph.createProcessorOnTrack({
        name: 'SampleTower',
        uid: 'SampleTower',
        path: '/usr/lib/vst3/SampleTower.vst3',
        type: {type: PluginType_Type.VST3X},
        track: {id: track},
        position: before ? {addToBack: false, beforeProcessor: {id: before.id}} : {addToBack: true},
    });

    // Creation is asynchronous in sushi — wait until the processor reappears.
    for (let attempt = 0; ; attempt++) {
        const res = await audioGraph.getProcessorId({value: 'SampleTower'}).catch(() => null);
        if (res && res.status?.status === 1 /* SUCCESS */) break;
        if (attempt >= 20) throw new Error('SampleTower did not come back after reload');
        await new Promise((r) => setTimeout(r, 150));
    }

    await resync();
    for (const [name, v] of restore) setParam('sampler', 'SampleTower', name, v);
}

export function sendNoteOn(trackName: string, note: number, velocity = 127, channel = 0) {
    const id = trackId(trackName);
    if (id === null) return;
    keyboard
        .sendNoteOn({track: {id}, channel, note, velocity: velocity > 1 ? velocity / 127 : velocity})
        .catch((e) => push({lastError: e?.message ?? String(e)}));
}

export function sendNoteOff(trackName: string, note: number, velocity = 0, channel = 0) {
    const id = trackId(trackName);
    if (id === null) return;
    keyboard
        .sendNoteOff({track: {id}, channel, note, velocity: velocity > 1 ? velocity / 127 : velocity})
        .catch((e) => push({lastError: e?.message ?? String(e)}));
}
