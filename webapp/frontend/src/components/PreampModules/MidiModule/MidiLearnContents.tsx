// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import React from 'react';
import {toast} from 'sonner';
import {AlertTriangle, ArrowRight, Plug, Plus, Radio, Trash2, Waypoints} from 'lucide-react';
import {Button} from '@/components/ui/button.tsx';
import {Switch} from '@/components/ui/switch.tsx';
import {Badge} from '@/components/ui/badge.tsx';
import {
    fetchMap,
    fetchParams,
    getLearn,
    saveMap,
    setLearn,
    type MidiBinding,
    type MidiEncoding,
    type MidiMap,
    type MidiMode,
    type MidiTarget,
} from '@/lib/midiApi.ts';
import {onMidiLearn, onMidiLearnOpen, type LearnEvent} from '@/lib/midiLearnEvents.ts';
import {applyLearn, targetLabel} from '@/lib/midiLearnPolicy.ts';
import {useSettingsStore} from '@/stores/settingsStore.ts';

// The app's live-interaction accent (matches the scrollbar violet + the Silk velvet), used ONLY to
// signal the armed/listening state; everywhere else stays on the neutral shadcn tokens.
const ARM_RING = 'ring-1 ring-[#610BF5]/60 border-[#610BF5]/40';

const labelCls = 'text-[11px] uppercase tracking-wide text-muted-foreground';
const selectCls =
    'bg-background border border-border rounded-md px-2 py-1.5 text-sm text-foreground ' +
    'focus:outline-none focus:ring-1 focus:ring-[#610BF5]/60 disabled:opacity-50';

export function MidiLearnContents() {
    const [targets, setTargets] = React.useState<MidiTarget[]>([]);
    // One entry per target name (a name shown by two controls is listed once), labelled like the UI.
    const params = React.useMemo(() => [...new Set(targets.map((t) => t.name))], [targets]);
    const allowMulti = useSettingsStore((s) => s.midiAllowMulti);
    const setAllowMulti = useSettingsStore((s) => s.setMidiAllowMulti);
    const [map, setMap] = React.useState<MidiMap>({schema_version: 1, mappings: []});
    const [learnOn, setLearnOn] = React.useState(false);
    const [last, setLast] = React.useState<LearnEvent | null>(null);
    const [target, setTarget] = React.useState('');
    const [mode, setMode] = React.useState<MidiMode>('absolute');
    const [encoding, setEncoding] = React.useState<MidiEncoding>('signbit');
    const [busy, setBusy] = React.useState(false);
    const [loading, setLoading] = React.useState(true);
    const [loadError, setLoadError] = React.useState<string | null>(null);

    // The /ws stream is always-on, but the listener is registered once (on mount). A ref lets it
    // read the *current* armed state so we only capture while Learn is on (review P5).
    const learnOnRef = React.useRef(false);
    React.useEffect(() => {
        learnOnRef.current = learnOn;
    }, [learnOn]);
    // Leaving armed state (manual toggle, or the bridge auto-disarming on disconnect) clears the
    // captured control, so a stale "captured" badge can't linger or be bound afterwards (review P5).
    React.useEffect(() => {
        if (!learnOn) setLast(null);
    }, [learnOn]);

    const refresh = React.useCallback(async () => {
        try {
            const [p, m, l] = await Promise.all([fetchParams(), fetchMap(), getLearn()]);
            setTargets(p);
            setMap(m);
            setLearnOn(l);
            setLoadError(null);
        } catch (e) {
            const msg = e instanceof Error ? e.message : String(e);
            setLoadError(msg);
            toast.error(`MIDI: failed to load (${msg})`);
        } finally {
            setLoading(false);
        }
    }, []);

    React.useEffect(() => {
        void refresh();
        // Live event stream. Only capture while armed (review P5); the stream itself is always-on.
        const offEv = onMidiLearn((ev) => {
            if (learnOnRef.current) setLast(ev);
        });
        // Resync the persisted map + gate on every (re)connect — the event stream alone doesn't
        // carry them, so a bridge restart would otherwise leave the table stale (review D2 / AC6).
        const offOpen = onMidiLearnOpen(() => {
            void refresh();
        });
        return () => {
            offEv();
            offOpen();
        };
    }, [refresh]);

    async function toggleLearn(on: boolean) {
        setBusy(true);
        try {
            setLearnOn(await setLearn(on));
        } catch (e) {
            toast.error(`MIDI: learn toggle failed (${e instanceof Error ? e.message : String(e)})`);
            // The POST may have landed even though the response was lost — reconcile with the
            // bridge's real gate state rather than trusting our optimistic value (review P8).
            try {
                setLearnOn(await getLearn());
            } catch {
                /* leave as-is; the next refresh reconciles */
            }
        } finally {
            setBusy(false);
        }
    }

    async function commit(next: MidiMap, okMsg: string): Promise<boolean> {
        setBusy(true);
        try {
            const res = await saveMap(next);
            if (!res.ok) {
                toast.error(`MIDI: ${res.error ?? 'invalid mapping'}`);
            } else {
                if (res.warnings.length) toast.warning(res.warnings[0]);
                toast.success(okMsg);
            }
            await refresh();
            return res.ok;
        } catch (e) {
            toast.error(`MIDI: save failed (${e instanceof Error ? e.message : String(e)})`);
            return false;
        } finally {
            setBusy(false);
        }
    }

    async function addMapping() {
        if (!target || !last || !params.includes(target)) return;
        const binding: MidiBinding = {
            source: {device: last.device, type: last.kind, channel: last.channel, number: last.number},
            target,
            mode,
            range: [0, 1],
            ...(mode === 'relative' ? {encoding} : {}),
        };
        // Same rule as the in-context learn mode (Ableton by default, many-to-many when allowed).
        const next = applyLearn(map, binding, allowMulti);
        const label = targetLabel(targets, target);
        const replaced = next.mappings.length <= map.mappings.length;
        const msg = replaced
            ? `Replaced mapping for ${last.kind} ${last.number} → ${label}`
            : `Mapped ${last.kind} ${last.number} → ${label}`;
        const ok = next === map || await commit(next, msg);
        // Clear the target after a successful add so a second click can't silently re-add it (P6).
        if (ok) setTarget('');
    }

    function deleteMapping(idx: number) {
        const mappings = map.mappings.filter((_, i) => i !== idx);
        void commit({...map, mappings}, 'Mapping deleted');
    }

    return (
        <div data-testid="midi-learn" className="flex flex-col gap-5 w-full max-w-2xl px-2 py-2 text-foreground">
            {/* What this is: device-global, config not performance. Stated once, up top. */}
            <p className="flex items-center gap-2 text-xs text-muted-foreground">
                <Waypoints className="size-3.5 shrink-0" strokeWidth={1.75} />
                Assign your USB controller to any parameter. Mappings live on the device, never inside a preset.
            </p>

            {/* Learn-mode gate. The armed state is loud on purpose: while it's on, MIDI does NOT drive audio. */}
            <div
                className={
                    'flex items-center justify-between gap-3 rounded-lg border bg-card/40 px-4 py-3 transition-colors ' +
                    (learnOn ? ARM_RING : 'border-border')
                }
            >
                <div className="flex items-center gap-3">
                    <span
                        className={
                            'relative flex size-2.5 shrink-0 rounded-full ' +
                            (learnOn ? 'bg-[#610BF5]' : 'bg-muted-foreground/40')
                        }
                    >
                        {learnOn && (
                            <span className="absolute inline-flex size-full rounded-full bg-[#610BF5] opacity-75 motion-safe:animate-ping" />
                        )}
                    </span>
                    <div className="flex flex-col">
                        <span className="text-sm font-medium leading-tight">
                            {learnOn ? 'Listening for a control' : 'Learn mode'}
                        </span>
                        <span className="text-xs text-muted-foreground">
                            {learnOn
                                ? 'Captured below but muted, so learning a fader never blasts the sound.'
                                : 'Turn on to capture a control without driving audio.'}
                        </span>
                    </div>
                </div>
                <Switch
                    data-testid="midi-learn-switch"
                    checked={learnOn}
                    disabled={busy}
                    onCheckedChange={(v) => void toggleLearn(v)}
                />
            </div>

            <label className="flex items-center justify-between gap-3 rounded-lg border border-border bg-card/40 px-4 py-3">
                <span className="flex flex-col">
                    <span className="text-sm font-medium leading-tight">Allow several mappings per control</span>
                    <span className="text-xs text-muted-foreground">
                        {allowMulti
                            ? 'A control can drive several parameters, a parameter can have several controls.'
                            : 'Like Ableton: a new mapping replaces the old one on that control and that parameter.'}
                    </span>
                </span>
                <Switch checked={allowMulti} onCheckedChange={setAllowMulti} />
            </label>

            {/* Capture + add */}
            <div className="flex flex-col gap-3 rounded-lg border border-border bg-card/40 px-4 py-3">
                <div className="text-sm font-medium">Add a mapping</div>

                {/* Live capture readout: the last control moved. */}
                <div className={labelCls}>Captured control</div>
                <div className="text-sm" data-testid="midi-last-event">
                    {last ? (
                        <Badge
                            variant="secondary"
                            className="gap-1.5 font-mono text-xs font-normal"
                        >
                            <Radio className="size-3 shrink-0 text-[#8b5cf6]" strokeWidth={2} />
                            {last.device} · {last.kind} ch{last.channel} #{last.number}
                            <span className="text-muted-foreground">= {last.value}</span>
                        </Badge>
                    ) : (
                        <span className="text-muted-foreground">
                            {learnOn ? 'Move a control on your device…' : 'Turn on Learn mode, then move a control.'}
                        </span>
                    )}
                </div>

                {/* Controls: labelled above their inputs. */}
                <div className="flex flex-wrap items-end gap-3 pt-1">
                    <div className="flex flex-col gap-1">
                        <label className={labelCls} htmlFor="midi-target">Target parameter</label>
                        <select
                            id="midi-target"
                            data-testid="midi-target-select"
                            className={selectCls}
                            value={target}
                            disabled={busy}
                            onChange={(e) => setTarget(e.target.value)}
                        >
                            <option value="">Select…</option>
                            {params.map((p) => (
                                <option key={p} value={p}>
                                    {targetLabel(targets, p)}
                                </option>
                            ))}
                        </select>
                    </div>
                    <div className="flex flex-col gap-1">
                        <label className={labelCls} htmlFor="midi-mode">Mode</label>
                        <select
                            id="midi-mode"
                            className={selectCls}
                            value={mode}
                            disabled={busy}
                            onChange={(e) => setMode(e.target.value as MidiMode)}
                        >
                            <option value="absolute">absolute</option>
                            <option value="relative">relative (encoder)</option>
                        </select>
                    </div>
                    {mode === 'relative' && (
                        <div className="flex flex-col gap-1">
                            <label className={labelCls} htmlFor="midi-encoding">Encoding</label>
                            <select
                                id="midi-encoding"
                                className={selectCls}
                                value={encoding}
                                disabled={busy}
                                onChange={(e) => setEncoding(e.target.value as MidiEncoding)}
                            >
                                <option value="signbit">signbit</option>
                                <option value="twos">two's complement</option>
                                <option value="signbit2">signbit-2</option>
                            </select>
                        </div>
                    )}
                    <Button
                        data-testid="midi-add"
                        size="sm"
                        className="gap-1.5 active:scale-[0.98]"
                        disabled={busy || !last || !params.includes(target)}
                        onClick={addMapping}
                    >
                        <Plus className="size-4" strokeWidth={2} />
                        Add mapping
                    </Button>
                </div>
            </div>

            {/* Existing mappings */}
            <div className="flex flex-col gap-2">
                <div className="text-sm font-medium">
                    Mappings <span className="text-muted-foreground">({map.mappings.length})</span>
                </div>
                {loading ? (
                    <div className="flex flex-col gap-2 py-1" aria-hidden>
                        {[0, 1].map((i) => (
                            <div key={i} className="h-8 rounded-md bg-muted/50 motion-safe:animate-pulse" />
                        ))}
                    </div>
                ) : loadError ? (
                    // A load failure must NOT masquerade as a confirmed-empty map (review P7).
                    <div className="flex flex-col items-center gap-2 rounded-lg border border-dashed border-destructive/40 py-8 text-center">
                        <AlertTriangle className="size-6 text-destructive/70" strokeWidth={1.5} />
                        <p className="text-sm text-destructive">Couldn't load mappings</p>
                        <p className="max-w-xs text-xs text-muted-foreground/70">{loadError}</p>
                        <Button
                            size="sm"
                            variant="outline"
                            className="mt-1 active:scale-[0.98]"
                            onClick={() => void refresh()}
                        >
                            Retry
                        </Button>
                    </div>
                ) : map.mappings.length === 0 ? (
                    <div className="flex flex-col items-center gap-2 rounded-lg border border-dashed border-border/70 py-8 text-center">
                        <Plug className="size-6 text-muted-foreground/50" strokeWidth={1.5} />
                        <p className="text-sm text-muted-foreground">No mappings yet</p>
                        <p className="max-w-xs text-xs text-muted-foreground/70">
                            Arm Learn mode, move a control, pick a target, then Add.
                        </p>
                    </div>
                ) : (
                    <div className="overflow-x-auto">
                        <table data-testid="midi-mappings" className="w-full text-sm">
                            <thead>
                                <tr className="text-left text-[11px] uppercase tracking-wide text-muted-foreground">
                                    <th className="px-2 py-1.5 font-medium">Device</th>
                                    <th className="px-2 py-1.5 font-medium">Source</th>
                                    <th className="px-2 py-1.5 font-medium">Target</th>
                                    <th className="px-2 py-1.5 font-medium">Mode</th>
                                    <th className="px-2 py-1.5" />
                                </tr>
                            </thead>
                            <tbody className="divide-y divide-border/60">
                                {map.mappings.map((b, i) => (
                                    <tr key={`${b.source.device}-${b.source.type}-${b.source.channel}-${b.source.number}-${i}`}
                                        data-testid="midi-mapping-row"
                                        className="group hover:bg-muted/30">
                                        <td className="px-2 py-1.5">{b.source.device}</td>
                                        <td className="px-2 py-1.5 font-mono text-xs">
                                            {b.source.type} ch{b.source.channel} #{b.source.number}
                                        </td>
                                        <td className="px-2 py-1.5 font-mono text-xs">
                                            <span className="inline-flex items-center gap-1.5">
                                                <ArrowRight className="size-3 shrink-0 text-[#8b5cf6]" strokeWidth={2} />
                                                {targetLabel(targets, b.target)}
                                            </span>
                                        </td>
                                        <td className="px-2 py-1.5 text-xs text-muted-foreground">
                                            {b.mode ?? 'absolute'}
                                            {b.mode === 'relative' && b.encoding ? ` · ${b.encoding}` : ''}
                                        </td>
                                        <td className="px-2 py-1.5 text-right">
                                            <Button
                                                size="icon"
                                                variant="ghost"
                                                aria-label={`Delete mapping for ${b.target}`}
                                                className="size-7 text-muted-foreground opacity-60 transition-opacity hover:text-destructive hover:opacity-100 focus-visible:opacity-100 group-hover:opacity-100 active:scale-[0.98]"
                                                disabled={busy}
                                                onClick={() => deleteMapping(i)}
                                            >
                                                <Trash2 className="size-4" strokeWidth={1.75} />
                                            </Button>
                                        </td>
                                    </tr>
                                ))}
                            </tbody>
                        </table>
                    </div>
                )}
            </div>
        </div>
    );
}

export default MidiLearnContents;
