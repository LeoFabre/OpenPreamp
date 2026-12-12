// SPDX-License-Identifier: PolyForm-Shield-1.0.0
/**
 * The desktop app's own settings (story 7-11, spec D4): what its launcher window used to show, now that
 * the window IS the web app. Spread over Settings by function (Audio, Access, Display › Window, About),
 * not gathered under a "Desktop" tab. Rendered only inside the OpenPreamp desktop window
 * (useDesktopHost): a browser, local or on the network, never sees them.
 */
import {useEffect, useRef, useState, type ReactNode} from 'react';
import {Button} from '@/components/ui/button';
import {Switch} from '@/components/ui/switch';
import {audioStatusText, sendToHost, useDesktopHost, type AudioChoice} from '@/lib/desktopHost';

const selectCls =
    'bg-background border border-border rounded-md px-2 py-1.5 text-sm text-foreground min-w-0 max-w-[60%] ' +
    'focus:outline-none focus:ring-1 focus:ring-[#610BF5]/60 disabled:opacity-50';

const NET_OFF_HELP = 'Only this computer can open the web app.';
const NET_ON_HELP =
    'Phones and computers on your network can open the web app. There is no encryption: a password ' +
    'keeps casual users out on a network you trust, it does not hide traffic.';

const SectionTitle = ({children}: {children: ReactNode}) => (
    <h3 className="px-2 pt-3 pb-1 text-xs uppercase tracking-wide text-muted-foreground">{children}</h3>
);

function Field({label, value, options, disabled, onChange}: {
    label: string;
    value: string;
    options: {value: string; label: string}[];
    disabled?: boolean;
    onChange: (v: string) => void;
}) {
    return (
        <label className="flex items-center justify-between gap-3 px-2 py-1.5 text-sm">
            <span className="shrink-0">{label}</span>
            <select className={selectCls} value={value} disabled={disabled} onChange={(e) => onChange(e.target.value)}>
                {!options.some((o) => o.value === value) && <option value={value}>{value || '—'}</option>}
                {options.map((o) => <option key={o.value} value={o.value}>{o.label}</option>)}
            </select>
        </label>
    );
}

function CopyRow({url}: {url: string}) {
    const [copied, setCopied] = useState(false);
    return (
        <div className="flex items-center justify-between gap-3 px-2 py-1 text-sm">
            <code className="truncate text-muted-foreground">{url}</code>
            <Button
                size="sm"
                variant="outline"
                onClick={() => {
                    void navigator.clipboard?.writeText(url).then(() => {
                        setCopied(true);
                        setTimeout(() => setCopied(false), 1500);
                    });
                }}
            >
                {copied ? 'Copied' : 'Copy link'}
            </Button>
        </div>
    );
}

/** Settings › Audio, desktop window only: the sound card the app opens. */
export function DesktopAudioDevice() {
    const {state, devices, versionOk} = useDesktopHost();

    // The device list: asked when the tab shows, and again each time an open finishes (the list may
    // have changed: a device unplugged, another driver picked).
    const opening = state?.audio.opening ?? true;
    const api = state ? (state.audio.effective.api || state.audio.choice.api) : '';
    const asked = useRef('');
    useEffect(() => {
        if (!state || opening) return;
        const key = `${api}|${state.audio.choice.output}|${state.audio.choice.input}|${state.audio.running}`;
        if (asked.current === key) return;
        asked.current = key;
        sendToHost({op: 'audio.list', api});
    }, [state, opening, api]);

    if (!state) return <p className="px-2 py-1.5 text-sm text-muted-foreground">Waiting for the desktop app…</p>;
    if (!versionOk) {
        return (
            <p className="px-2 py-1.5 text-sm text-destructive">
                This web app and the OpenPreamp desktop app are different versions. Reinstall OpenPreamp.
            </p>
        );
    }

    const choice = state.audio.choice;
    const set = (patch: Partial<AudioChoice>) => sendToHost({op: 'audio.set', ...choice, ...patch});
    const list = devices && devices.api === (api || devices.api) ? devices : null;
    const lock = opening || !list;

    const apiOptions = (list?.apis ?? []).map((a) => ({value: a.key, label: a.name}));
    const inputs = [{value: '', label: 'None'}].concat(
        (list?.devices ?? []).filter((d) => d.inputs > 0).map((d) => ({value: d.name, label: `${d.name} (${d.inputs} in)`})),
    );
    const outputs = [{value: '', label: 'System default'}].concat(
        (list?.devices ?? []).filter((d) => d.outputs > 0).map((d) => ({value: d.name, label: `${d.name} (${d.outputs} out)`})),
    );
    const rates = (list?.sampleRates ?? [44100, 48000]).map((r) => ({value: String(r), label: r === 44100 ? '44.1 kHz' : '48 kHz'}));
    const buffers = (list?.bufferSizes ?? [64, 128, 256, 512, 1024]).map((b) => ({value: String(b), label: `${b} frames`}));
    const status = audioStatusText(state);

    return (
        <div>
            <SectionTitle>Audio device</SectionTitle>
            <Field label="Driver" value={api} options={apiOptions} disabled={lock}
                onChange={(v) => set({api: v, input: '', output: ''})} />
            <Field label="Outputs to" value={choice.output} options={outputs} disabled={lock}
                onChange={(v) => set({output: v})} />
            <Field label="Inputs from" value={choice.input} options={inputs} disabled={lock}
                onChange={(v) => set({input: v})} />
            <Field label="Sample rate" value={String(choice.sampleRate)} options={rates} disabled={lock}
                onChange={(v) => set({sampleRate: Number(v)})} />
            <Field label="Buffer size" value={String(choice.bufferFrames)} options={buffers} disabled={lock}
                onChange={(v) => set({bufferFrames: Number(v)})} />
            <p className={`px-2 py-1.5 text-xs ${state.audio.running || opening ? 'text-muted-foreground' : 'text-destructive'}`}>
                {status}
            </p>

        </div>
    );
}


/** The desktop state once the host answered and agrees on the contract; null otherwise. */
function useReadyState() {
    const {state, versionOk} = useDesktopHost();
    return state && versionOk ? state : null;
}

/** Settings › Access, desktop window only: open the web app to the local network. */
export function DesktopNetwork() {
    const state = useReadyState();
    if (!state) return null;
    const net = state.network;
    return (
        <>
            <label className="flex items-center justify-between gap-3 px-2 py-1.5 text-sm">
                <span>Allow access from my network</span>
                <Switch
                    checked={net.exposed}
                    disabled={net.busy}
                    onCheckedChange={(v) => sendToHost({op: 'network.set', open: v})}
                />
            </label>
            <p className="px-2 pb-1.5 text-xs text-muted-foreground">
                {net.busy ? 'Restarting the web app server…' : net.exposed ? NET_ON_HELP : NET_OFF_HELP}
            </p>
            {net.exposed && !net.busy && net.urls.slice(1).map((u) => <CopyRow key={u} url={u} />)}
        </>
    );
}

/** Settings › Display › Window, desktop window only. */
export function DesktopWindow() {
    const state = useReadyState();
    if (!state) return null;
    return (
        <>
            <label className="flex items-center justify-between gap-3 px-2 py-1.5 text-sm">
                <span>Ask before quitting</span>
                <Switch
                    checked={state.settings.confirmQuit}
                    onCheckedChange={(v) => sendToHost({op: 'settings.set', confirmQuit: v})}
                />
            </label>
            <p className="px-2 pb-1.5 text-xs text-muted-foreground">
                Closing the window quits OpenPreamp and stops the sound. To put it out of the way, minimise it.
            </p>
        </>
    );
}

/** Settings › About, desktop window only. */
export function DesktopAbout() {
    const state = useReadyState();
    if (!state) return null;
    return (
        <>
            <p className="px-2 py-1.5 text-sm">OpenPreamp {state.app.version}</p>
            {state.app.updater && (
                <div className="px-2 pb-1.5">
                    <Button size="sm" variant="outline" onClick={() => sendToHost({op: 'update.check'})}>
                        Check for updates
                    </Button>
                </div>
            )}
            <p className="px-2 pb-3 text-xs text-muted-foreground whitespace-pre-line">{state.app.about}</p>
        </>
    );
}

/** A strip under the navbar while the desktop app's audio is not running (spec D4). Browsers: nothing. */
export function DesktopAudioBanner() {
    const {desktop, state} = useDesktopHost();
    if (!desktop || !state || state.audio.opening || state.audio.running) return null;
    return (
        <div role="alert" className="bg-destructive/15 text-destructive border-b border-destructive/40 px-4 py-1.5 text-sm">
            {audioStatusText(state)} (Settings › Audio)
        </div>
    );
}
