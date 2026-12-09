// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import React from 'react';
import {createPortal} from 'react-dom';
import {toast} from 'sonner';
import {useMediaQuery} from 'usehooks-ts';
import {Cable, Trash2, X} from 'lucide-react';
import {Button} from '@/components/ui/button.tsx';
import {Slider} from '@/components/ui/slider.tsx';
import {Switch} from '@/components/ui/switch.tsx';
import {
    fetchMap,
    fetchParams,
    saveMap,
    setLearn,
    type MidiBinding,
    type MidiEncoding,
    type MidiMap,
} from '@/lib/midiApi.ts';
import {onMidiLearn, onMidiLearnOpen, type LearnEvent} from '@/lib/midiLearnEvents.ts';
import {applyLearn, sourceTag, targetLabel} from '@/lib/midiLearnPolicy.ts';
import {useMidiLearnStore, type LearnSelection} from '@/stores/midiLearnStore.ts';
import {useSettingsStore} from '@/stores/settingsStore.ts';

const errMsg = (e: unknown) => (e instanceof Error ? e.message : String(e));

// Saves are chained: each POST carries the WHOLE map, so two in flight could land out of order and the
// older map would win. The store is updated first, so the next learn event already sees the new map.
let saveChain: Promise<void> = Promise.resolve();
function commitMap(next: MidiMap): void {
    useMidiLearnStore.getState().setMap(next);
    saveChain = saveChain.then(async () => {
        try {
            const res = await saveMap(next);
            if (res.ok) {
                if (res.warnings.length) toast.warning(res.warnings[0]);
                return;
            }
            toast.error(`MIDI: ${res.error ?? 'invalid mapping'}`);
        } catch (e) {
            toast.error(`MIDI: save failed (${errMsg(e)})`);
        }
        // Not saved: show what the bridge really holds.
        try {
            useMidiLearnStore.getState().setMap(await fetchMap());
        } catch {
            /* the next (re)connect reloads it */
        }
    });
}

function learnFrom(ev: LearnEvent): void {
    const {selected, map} = useMidiLearnStore.getState();
    if (!selected) return;
    const binding: MidiBinding = {
        source: {device: ev.device, type: ev.kind, channel: ev.channel, number: ev.number},
        target: selected.target,
        mode: 'absolute',
        range: [0, 1],
    };
    const next = applyLearn(map, binding, useSettingsStore.getState().midiAllowMulti);
    if (next !== map) commitMap(next);
}

function load(): void {
    const {setTargets, setMap} = useMidiLearnStore.getState();
    Promise.all([fetchParams(), fetchMap()])
        .then(([t, m]) => {
            setTargets(t);
            setMap(m);
        })
        .catch((e) => toast.error(`MIDI: failed to load (${errMsg(e)})`));
}

/**
 * Navbar MIDI button + the in-context learn mode (Ableton-style): on, every mappable control gets an
 * overlay (`MidiLearnOverlay`); click one, move a hardware control, the binding is made and saved.
 * While on, the bridge's learn gate is armed, so MIDI does not drive audio. Esc or the button exits;
 * closing the tab disarms too (the bridge drops the gate with the last learn socket).
 */
export function MidiLearnMode() {
    const active = useMidiLearnStore((s) => s.active);
    const selected = useMidiLearnStore((s) => s.selected);
    const setActive = useMidiLearnStore((s) => s.setActive);

    React.useEffect(() => {
        if (!active) return;
        const arm = (on: boolean) =>
            setLearn(on).catch((e) => on && toast.error(`MIDI: learn toggle failed (${errMsg(e)})`));
        load();
        void arm(true);
        const offEv = onMidiLearn(learnFrom);
        // A bridge restart drops the gate and may change the map: re-arm and reload on reconnect.
        const offOpen = onMidiLearnOpen(() => {
            load();
            void arm(true);
        });
        const onKey = (e: KeyboardEvent) => {
            if (e.key === 'Escape') setActive(false);
        };
        window.addEventListener('keydown', onKey);
        return () => {
            offEv();
            offOpen();
            window.removeEventListener('keydown', onKey);
            void arm(false);
        };
    }, [active, setActive]);

    return (
        <>
            <Button
                size="sm"
                variant="outline"
                aria-pressed={active}
                aria-label="MIDI learn"
                className={active ? 'border-[#610BF5] bg-[#610BF5]/20 ring-1 ring-[#610BF5]/60' : undefined}
                onClick={() => setActive(!active)}
            >
                <Cable className="size-4"/>
                <span className="hidden md:inline">MIDI</span>
            </Button>
            {active && createPortal(
                selected
                    ? <LearnPopover key={`${selected.processor}/${selected.parameter}`} sel={selected}/>
                    : (
                        <div className="fixed bottom-4 left-1/2 z-[60] -translate-x-1/2 rounded-full border border-[#610BF5]/60 bg-background/95 px-4 py-2 text-sm shadow-lg">
                            MIDI learn: click a control, then move a knob on your controller. Esc to exit.
                        </div>
                    ),
                document.body,
            )}
        </>
    );
}

const POPOVER_W = 300;

function LearnPopover({sel}: {sel: LearnSelection}) {
    const map = useMidiLearnStore((s) => s.map);
    const targets = useMidiLearnStore((s) => s.targets);
    const select = useMidiLearnStore((s) => s.select);
    const allowMulti = useSettingsStore((s) => s.midiAllowMulti);
    const isDesktop = useMediaQuery('(min-width: 768px)');
    // Follow the control while the page scrolls or resizes.
    const [, reflow] = React.useReducer((x: number) => x + 1, 0);
    React.useEffect(() => {
        window.addEventListener('scroll', reflow, true);
        window.addEventListener('resize', reflow);
        return () => {
            window.removeEventListener('scroll', reflow, true);
            window.removeEventListener('resize', reflow);
        };
    }, []);
    if (!sel.el.isConnected) return null;   // its module was folded

    let style: React.CSSProperties;
    if (isDesktop) {
        const r = sel.el.getBoundingClientRect();
        const left = Math.min(Math.max(8, r.left + r.width / 2 - POPOVER_W / 2), window.innerWidth - POPOVER_W - 8);
        // Below the control, or above it when it sits in the lower part of the screen.
        style = r.bottom > window.innerHeight * 0.6
            ? {left, width: POPOVER_W, bottom: window.innerHeight - r.top + 8}
            : {left, width: POPOVER_W, top: r.bottom + 8};
    } else {
        // Phone: docked at the bottom, not modal, so another control can still be picked.
        style = {left: 8, right: 8, bottom: 8};
    }

    const rows = map.mappings.map((b, i) => ({b, i})).filter(({b}) => b.target === sel.target);
    const update = (i: number, b: MidiBinding) =>
        commitMap({...map, mappings: map.mappings.map((x, j) => (j === i ? b : x))});
    const remove = (i: number) => commitMap({...map, mappings: map.mappings.filter((_, j) => j !== i)});

    return (
        <div
            role="dialog"
            aria-label={`MIDI mapping for ${targetLabel(targets, sel.target)}`}
            style={style}
            className="fixed z-[60] flex max-h-[60vh] flex-col gap-2 overflow-y-auto rounded-lg border border-[#610BF5]/60 bg-background/95 p-3 text-sm shadow-lg backdrop-blur"
        >
            <div className="flex items-center justify-between gap-2">
                <span className="font-medium">{sel.processor} · {sel.parameter}</span>
                <Button size="icon" variant="ghost" className="size-7" aria-label="Close" onClick={() => select(null)}>
                    <X className="size-4"/>
                </Button>
            </div>
            <p className="flex items-center gap-2 text-xs text-muted-foreground">
                <span className="relative flex size-2 shrink-0 rounded-full bg-[#610BF5]">
                    <span className="absolute inline-flex size-full rounded-full bg-[#610BF5] opacity-75 motion-safe:animate-ping"/>
                </span>
                {rows.length === 0
                    ? 'Waiting for MIDI… move a control on your controller.'
                    : allowMulti
                        ? 'Move another control to add it.'
                        : 'Move another control to replace it.'}
            </p>
            {rows.map(({b, i}) => (
                <BindingRow
                    key={`${b.source.device}/${b.source.type}/${b.source.channel}/${b.source.number}/${JSON.stringify(b.range)}`}
                    b={b}
                    onChange={(nb) => update(i, nb)}
                    onRemove={() => remove(i)}
                />
            ))}
        </div>
    );
}

const selectCls =
    'bg-background border border-border rounded-md px-1.5 py-1 text-xs text-foreground ' +
    'focus:outline-none focus:ring-1 focus:ring-[#610BF5]/60';

function BindingRow({b, onChange, onRemove}: {
    b: MidiBinding;
    onChange: (b: MidiBinding) => void;
    onRemove: () => void;
}) {
    const r = b.range ?? [0, 1];
    const inverted = r[0] > r[1];
    // Slider shows [low, high]; committed once on release (one save per gesture, not per pixel).
    const [lohi, setLohi] = React.useState<number[]>([Math.min(r[0], r[1]), Math.max(r[0], r[1])]);
    const withRange = (lo: number, hi: number, inv: boolean): MidiBinding =>
        ({...b, range: inv ? [hi, lo] : [lo, hi]});
    return (
        <div className="flex flex-col gap-2 rounded-md border border-border bg-card/40 p-2">
            <div className="flex items-center justify-between gap-2">
                <span className="font-mono text-xs">
                    {sourceTag(b.source)} · ch{b.source.channel} · {b.source.device}
                </span>
                <Button size="icon" variant="ghost" className="size-6 text-muted-foreground hover:text-destructive"
                        aria-label="Delete mapping" onClick={onRemove}>
                    <Trash2 className="size-3.5"/>
                </Button>
            </div>
            <div className="flex flex-wrap items-center gap-2">
                <select
                    aria-label="Mode"
                    className={selectCls}
                    value={b.mode === 'relative' ? (b.encoding ?? 'signbit') : 'absolute'}
                    onChange={(e) => {
                        const v = e.target.value;
                        const base = {source: b.source, target: b.target, range: b.range};
                        onChange(v === 'absolute'
                            ? {...base, mode: 'absolute'}
                            : {...base, mode: 'relative', encoding: v as MidiEncoding});
                    }}
                >
                    <option value="absolute">absolute</option>
                    <option value="signbit">relative · signbit</option>
                    <option value="twos">relative · two's complement</option>
                    <option value="signbit2">relative · signbit-2</option>
                </select>
                <label className="ml-auto flex items-center gap-1.5 text-xs">
                    invert
                    <Switch checked={inverted} onCheckedChange={(v) => onChange(withRange(lohi[0], lohi[1], v))}/>
                </label>
            </div>
            <div className="flex items-center gap-2 text-xs tabular-nums text-muted-foreground">
                <span className="w-8">{Math.round(lohi[0] * 100)}%</span>
                <Slider
                    aria-label="Range"
                    min={0}
                    max={1}
                    step={0.01}
                    value={lohi}
                    onValueChange={setLohi}
                    onValueCommit={(v) => onChange(withRange(v[0], v[1], inverted))}
                />
                <span className="w-8 text-right">{Math.round(lohi[1] * 100)}%</span>
            </div>
        </div>
    );
}
