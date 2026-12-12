// SPDX-License-Identifier: PolyForm-Shield-1.0.0
/**
 * The desktop app's channel (story 7-11, spec D5): mirror of `desktop/src/HostBridgeProtocol.h`.
 * Bump DESKTOP_HOST_VERSION on ANY change, on both sides.
 *
 * It only exists inside the OpenPreamp desktop window: iPlug2 injects `IPlugSendMsg` at document
 * start there, and nowhere else. A browser (local or on the network) never has it, so it never shows
 * the Desktop settings and can never change the sound card or open the PC to the network. That is
 * the point of using the WebView's channel rather than a bridge route.
 *
 * Messages go out with IPlugSendMsg({op, ...}); the host answers on the window event
 * 'openpreamp-host' with {op: 'state' | 'devices', version, ...}.
 */
import {useSyncExternalStore} from 'react';

export const DESKTOP_HOST_VERSION = 2; // 2: update.check + app.updater
export const HOST_EVENT = 'openpreamp-host';

export type AudioChoice = {
    api: string;          // RtAudio API key ('core', 'wasapi', 'asio', 'ds'); '' = the platform default
    input: string;        // device name; '' = no input
    output: string;       // device name; '' = the system default output
    sampleRate: number;   // 44100 | 48000
    bufferFrames: number; // 64..1024
};

export type HostState = {
    op: 'state';
    version: number;
    audio: {
        opening: boolean;
        running: boolean;
        error: string;
        note: string;
        choice: AudioChoice;
        effective: AudioChoice;
        sampleRate: number;
        bufferFrames: number;
        inputs: number;
        outputs: number;
        xruns: number;
    };
    network: {exposed: boolean; busy: boolean; urls: string[]};
    settings: {confirmQuit: boolean};
    app: {version: string; about: string; updater: boolean};
};

export type HostDevices = {
    op: 'devices';
    version: number;
    api: string;
    apis: {key: string; name: string}[];
    devices: {name: string; inputs: number; outputs: number; defaultInput: boolean; defaultOutput: boolean}[];
    sampleRates: number[];
    bufferSizes: number[];
};

export type HostMessage =
    | {op: 'hello'}
    | {op: 'audio.list'; api?: string}
    | ({op: 'audio.set'} & AudioChoice)
    | {op: 'network.set'; open: boolean}
    | {op: 'settings.set'; confirmQuit: boolean}
    | {op: 'openExternal'; url: string}
    | {op: 'quit'}
    | {op: 'update.check'};

type HostWindow = {IPlugSendMsg?: (m: unknown) => void};

/** True only inside the OpenPreamp desktop window. */
export function isDesktopHost(w: unknown = typeof window === 'undefined' ? undefined : window): boolean {
    return typeof (w as HostWindow | undefined)?.IPlugSendMsg === 'function';
}

export function sendToHost(msg: HostMessage): boolean {
    if (!isDesktopHost()) return false;
    (window as unknown as HostWindow).IPlugSendMsg!(msg);
    return true;
}

/** The one-line audio status the old launcher showed, from a state. */
export function audioStatusText(s: HostState): string {
    const a = s.audio;
    if (a.opening) return 'Opening the audio device…';
    if (!a.running) return a.error || 'Audio is not running. Pick an output device.';
    const parts = [
        a.effective.output || 'System default output',
        `${a.inputs} in / ${a.outputs} out`,
        `${a.sampleRate === 44100 ? '44.1' : '48'} kHz`,
        `${a.bufferFrames} frames`,
    ];
    if (a.xruns > 0) parts.push(`${a.xruns} ${a.xruns === 1 ? 'underrun' : 'underruns'}`);
    if (a.note) parts.push(a.note);
    return parts.join('  ·  ');
}

/** The host's event detail, accepted only when it is one of ours. */
export function readHostEvent(detail: unknown): HostState | HostDevices | null {
    if (typeof detail !== 'object' || detail === null) return null;
    const d = detail as {op?: unknown; version?: unknown};
    if (typeof d.version !== 'number') return null;
    if (d.op === 'state') return detail as HostState;
    if (d.op === 'devices') return detail as HostDevices;
    return null;
}

// ---- the store: one listener for the whole SPA, a hello on first use ----

type Snapshot = {state: HostState | null; devices: HostDevices | null};
let snapshot: Snapshot = {state: null, devices: null};
const listeners = new Set<() => void>();
let started = false;

function start() {
    if (started || !isDesktopHost()) return;
    started = true;
    window.addEventListener(HOST_EVENT, (e) => {
        const msg = readHostEvent((e as CustomEvent).detail);
        if (!msg) return;
        snapshot = msg.op === 'state' ? {...snapshot, state: msg} : {...snapshot, devices: msg};
        listeners.forEach((l) => l());
    });
    sendToHost({op: 'hello'});
}

function subscribe(l: () => void) {
    start();
    listeners.add(l);
    return () => listeners.delete(l);
}

const getSnapshot = () => snapshot;
const desktop = isDesktopHost();

/**
 * `desktop` false = a browser: render nothing desktop-specific. `state` stays null until the host
 * answers the hello. `versionOk` false = this web app and the desktop app disagree on the contract.
 */
export function useDesktopHost() {
    const s = useSyncExternalStore(subscribe, getSnapshot, getSnapshot);
    return {
        desktop,
        state: s.state,
        devices: s.devices,
        versionOk: !s.state || s.state.version === DESKTOP_HOST_VERSION,
    };
}
