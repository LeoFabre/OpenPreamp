// SPDX-License-Identifier: PolyForm-Shield-1.0.0
'use client';
import * as React from 'react';
import {useParameterControl} from '@/hooks/useParameterControl.ts';
import {makeKey, useParamStore} from '@/stores/paramStore.ts';

/**
 * Spectrum-analyzer style crossover editor: log-frequency grid (20 Hz → 20 kHz)
 * with the four LR4 band responses drawn FabFilter-style and three draggable
 * vertical cursors bound to Moses' crossover parameters. Clicking a frequency
 * chip switches it to direct text entry.
 *
 * Moses' crossover domain is linear 20..15000 Hz over the normalized 0..1
 * parameter; the display axis is logarithmic like any RTA/EQ.
 */

const TRACK = 'moses';
const PROC = 'Moses';

// Display axis (log)
const F_MIN = 20;
const F_MAX = 20000;
// Moses parameter domain (linear over normalized 0..1)
const P_MIN = 20;
const P_MAX = 15000;
// Keep cursors ordered with a minimum ratio between neighbours. Must mirror the
// engine's anti-overlap clamp (MultibandCompressor::setCrossoverA/B/C: B*1.25 <= A,
// A*1.25 <= C) — if this drifts from 1.25 the webapp lets the user park a crossover
// closer than the engine will accept, and keeps displaying the value the engine
// silently rejected.
const MIN_RATIO = 1.25;

const xOf = (f: number) => Math.log(f / F_MIN) / Math.log(F_MAX / F_MIN); // 0..1
const fOfX = (x: number) => F_MIN * Math.pow(F_MAX / F_MIN, x);
const fOfV = (v: number) => P_MIN + v * (P_MAX - P_MIN);
const vOfF = (f: number) => (Math.min(P_MAX, Math.max(P_MIN, f)) - P_MIN) / (P_MAX - P_MIN);

function fmtHz(f: number): string {
    if (f >= 10000) return `${(f / 1000).toFixed(1)}k`;
    if (f >= 1000) return `${(f / 1000).toFixed(2)}k`;
    return `${Math.round(f)}`;
}

/** "85", "2500", "2.5k", "2,5 kHz", "850hz" → Hz (or null). */
function parseHz(text: string): number | null {
    const t = text.trim().toLowerCase().replace(',', '.').replace(/\s+/g, '');
    const m = t.match(/^(\d+(?:\.\d+)?)(k(?:hz)?|hz)?$/);
    if (!m) return null;
    const n = parseFloat(m[1]);
    if (!isFinite(n)) return null;
    return m[2]?.startsWith('k') ? n * 1000 : n;
}

// 20→20k log series: minor ticks + the labelled ones
const MINOR_TICKS: number[] = [];
for (const decade of [10, 100, 1000, 10000]) {
    for (let m = 2; m <= 9; m++) {
        const f = decade * m;
        if (f >= F_MIN && f <= F_MAX) MINOR_TICKS.push(f);
    }
}
// The 10000 decade loop already yields 20000 (m = 2): add each only once — a
// duplicate here was a duplicate React key on the grid lines.
for (const f of [10000, 20000]) if (!MINOR_TICKS.includes(f)) MINOR_TICKS.push(f);
const LABELED_TICKS = [20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000];
// A phone-wide plot cannot hold all ten without "10.0k20.0k" colliding: one label a decade, plus 5k.
const LABELED_TICKS_NARROW = [20, 100, 1000, 5000, 20000];
const DECADES = [100, 1000, 10000];

const CURSORS = [
    {param: 'Crossover B', color: '#fbbf24', glow: 'rgba(251,191,36,0.45)'}, // sub / bass
    {param: 'Crossover A', color: '#4ade80', glow: 'rgba(74,222,128,0.45)'}, // bass / mids
    {param: 'Crossover C', color: '#38bdf8', glow: 'rgba(56,189,248,0.45)'}, // mids / highs
] as const;

const BANDS = [
    {name: 'SUB', color: '#f87171'},
    {name: 'BASS', color: '#fbbf24'},
    {name: 'MIDS', color: '#4ade80'},
    {name: 'HIGHS', color: '#38bdf8'},
];

// LR4 magnitudes: |H| = 1/(1+(f/fc)^4) (squared 2nd-order Butterworth)
// -> -6.02 dB at the crossover, 24 dB/oct asymptote.
const lr4LpDb = (f: number, fc: number) => -20 * Math.log10(1 + Math.pow(f / fc, 4));
const lr4HpDb = (f: number, fc: number) => -20 * Math.log10(1 + Math.pow(fc / f, 4));

function useCursor(param: string) {
    const key = makeKey(TRACK, PROC, param);
    const entry = useParamStore((s) => s.values[key]);
    const external = typeof entry?.v01 === 'number' ? entry.v01 : undefined;
    const fallback = vOfF(param === 'Crossover B' ? 75 : param === 'Crossover A' ? 250 : 5000);
    const def = typeof entry?.default01 === 'number' ? entry.default01 : fallback;
    const ctl = useParameterControl({
        trackName: TRACK,
        processorName: PROC,
        parameterName: param,
        valueDefault: external ?? def,
        sendUpdates: true,
        externalValue: external,
    });
    return {...ctl, def};
}

export function CrossoverGrid() {
    const containerRef = React.useRef<HTMLDivElement>(null);
    const inputRef = React.useRef<HTMLInputElement>(null);
    const [width, setWidth] = React.useState(0);
    const [dragging, setDragging] = React.useState<number | null>(null);
    const [editing, setEditing] = React.useState<{index: number; text: string} | null>(null);
    const [hoverX, setHoverX] = React.useState<number | null>(null);

    React.useLayoutEffect(() => {
        const el = containerRef.current;
        if (!el) return;
        const ro = new ResizeObserver(() => setWidth(el.clientWidth));
        ro.observe(el);
        setWidth(el.clientWidth);
        return () => ro.disconnect();
    }, []);

    React.useEffect(() => {
        if (editing) inputRef.current?.select();
    }, [editing?.index]);

    const b = useCursor('Crossover B');
    const a = useCursor('Crossover A');
    const c = useCursor('Crossover C');
    const cursors = [b, a, c];

    const H = 192;
    const AXIS_H = 22;
    const plotH = H - AXIS_H;
    const Y0 = 58; // 0 dB line
    const PX_PER_DB = 2.1;
    const dbToY = (db: number) => Math.min(plotH, Y0 - db * PX_PER_DB);

    const freqs = cursors.map((ctl) => fOfV(ctl.valueRaw));
    const xs = freqs.map((f) => xOf(Math.max(F_MIN, Math.min(F_MAX, f))) * width);

    const clampFreq = (index: number, f: number): number => {
        let lo = P_MIN;
        let hi = P_MAX;
        if (index > 0) lo = Math.max(lo, freqs[index - 1] * MIN_RATIO);
        if (index < 2) hi = Math.min(hi, freqs[index + 1] / MIN_RATIO);
        return Math.max(lo, Math.min(hi, f));
    };

    const setCursorFreq = (index: number, f: number) => {
        const ctl = cursors[index];
        ctl.onPointerDown();
        ctl.setValueRaw(vOfF(clampFreq(index, f)));
        ctl.onPointerUp();
    };

    const moveTo = (index: number, clientX: number) => {
        const el = containerRef.current;
        if (!el || width === 0) return;
        const x = (clientX - el.getBoundingClientRect().left) / width;
        const f = clampFreq(index, fOfX(Math.max(0, Math.min(1, x))));
        cursors[index].setValueRaw(vOfF(f));
    };

    const startDrag = (index: number) => (e: React.PointerEvent) => {
        e.preventDefault();
        (e.target as Element).setPointerCapture(e.pointerId);
        cursors[index].onPointerDown();
        setDragging(index);
        moveTo(index, e.clientX);
    };
    const onDrag = (index: number) => (e: React.PointerEvent) => {
        if (dragging === index) moveTo(index, e.clientX);
    };
    const endDrag = (index: number) => (e: React.PointerEvent) => {
        if (dragging !== index) return;
        (e.target as Element).releasePointerCapture(e.pointerId);
        cursors[index].onPointerUp();
        setDragging(null);
    };
    const resetCursor = (index: number) => () => setCursorFreq(index, fOfV(cursors[index].def));

    const commitEdit = () => {
        if (!editing) return;
        const f = parseHz(editing.text);
        if (f !== null) setCursorFreq(editing.index, f);
        setEditing(null);
    };

    // Band responses: HP at the lower edge × LP at the upper edge (in dB).
    const bandPath = (lo: number | null, hi: number | null): string => {
        const N = 110;
        let d = '';
        for (let i = 0; i <= N; i++) {
            const f = fOfX(i / N);
            let db = 0;
            if (lo !== null) db += lr4HpDb(f, lo);
            if (hi !== null) db += lr4LpDb(f, hi);
            const x = (i / N) * width;
            const y = dbToY(Math.max(db, -60));
            d += `${i === 0 ? 'M' : 'L'} ${x.toFixed(1)} ${y.toFixed(1)} `;
        }
        return d;
    };
    const bandEdges: [number | null, number | null][] = [
        [null, freqs[0]],
        [freqs[0], freqs[1]],
        [freqs[1], freqs[2]],
        [freqs[2], null],
    ];
    const zoneEdges = [0, ...xs, width];

    return (
        <div className="w-full select-none">
            <div
                ref={containerRef}
                className="relative w-full rounded-lg border border-white/10 bg-gradient-to-b from-zinc-950 to-zinc-900 shadow-inner overflow-hidden"
                style={{height: H, touchAction: 'none'}}
                onPointerMove={(e) => {
                    if (e.pointerType === 'touch') return;
                    const r = containerRef.current?.getBoundingClientRect();
                    if (r) setHoverX(Math.max(0, Math.min(width, e.clientX - r.left)));
                }}
                onPointerLeave={() => setHoverX(null)}
            >
                {width > 0 && (
                    <svg width={width} height={H} className="absolute inset-0">
                        {/* minor grid */}
                        {MINOR_TICKS.map((f) => (
                            <line key={`m${f}`} x1={xOf(f) * width} x2={xOf(f) * width} y1={0} y2={plotH}
                                  stroke="rgba(255,255,255,0.05)" strokeWidth={1}/>
                        ))}
                        {DECADES.map((f) => (
                            <line key={`d${f}`} x1={xOf(f) * width} x2={xOf(f) * width} y1={0} y2={plotH}
                                  stroke="rgba(255,255,255,0.16)" strokeWidth={1}/>
                        ))}
                        {/* 0 dB / -12 / -24 reference lines */}
                        {[0, -12, -24].map((db) => (
                            <g key={db}>
                                <line x1={0} x2={width} y1={dbToY(db)} y2={dbToY(db)}
                                      stroke={db === 0 ? 'rgba(255,255,255,0.14)' : 'rgba(255,255,255,0.05)'}
                                      strokeDasharray={db === 0 ? undefined : '2 4'} strokeWidth={1}/>
                                <text x={4} y={dbToY(db) - 3} className="fill-white/25"
                                      style={{font: '8px ui-monospace, monospace'}}>
                                    {db === 0 ? '0 dB' : `${db}`}
                                </text>
                            </g>
                        ))}

                        {/* band responses (LR4: 24 dB/oct, -6 dB at the crossover) */}
                        {BANDS.map((band, i) => {
                            const [lo, hi] = bandEdges[i];
                            const d = bandPath(lo, hi);
                            return (
                                <g key={band.name}>
                                    <path d={`${d} L ${width} ${plotH} L 0 ${plotH} Z`}
                                          fill={band.color} opacity={0.08}/>
                                    <path d={d} fill="none" stroke={band.color} strokeWidth={1.5}
                                          opacity={0.75}/>
                                </g>
                            );
                        })}

                        {/* band names */}
                        {BANDS.map((band, i) => (
                            <text key={band.name}
                                  x={(zoneEdges[i] + zoneEdges[i + 1]) / 2} y={16} textAnchor="middle"
                                  fill={band.color} opacity={0.5}
                                  style={{font: '600 9px ui-monospace, monospace', letterSpacing: '0.2em'}}>
                                {band.name}
                            </text>
                        ))}

                        {/* axis */}
                        <line x1={0} x2={width} y1={plotH} y2={plotH} stroke="rgba(255,255,255,0.15)"/>
                        {(width < 480 ? LABELED_TICKS_NARROW : LABELED_TICKS).map((f) => (
                            <text key={`l${f}`} x={xOf(f) * width} y={H - 7}
                                  textAnchor={f === F_MIN ? 'start' : f === F_MAX ? 'end' : 'middle'}
                                  className="fill-white/40" style={{font: '10px ui-monospace, monospace'}}>
                                {fmtHz(f)}
                            </text>
                        ))}

                        {/* hover crosshair + frequency readout on the axis */}
                        {hoverX !== null && width > 0 && (
                            <g style={{pointerEvents: 'none'}}>
                                <line x1={hoverX} x2={hoverX} y1={0} y2={plotH}
                                      stroke="rgba(255,255,255,0.18)" strokeWidth={1}
                                      strokeDasharray="3 3"/>
                                <g transform={`translate(${Math.max(24, Math.min(width - 24, hoverX))}, ${plotH + 2})`}>
                                    <rect x={-24} y={0} width={48} height={17} rx={3}
                                          fill="rgba(0,0,0,0.85)" stroke="rgba(255,255,255,0.25)"
                                          strokeWidth={1}/>
                                    <text x={0} y={12} textAnchor="middle" className="fill-white/80"
                                          style={{font: '600 10px ui-monospace, monospace'}}>
                                        {fmtHz(fOfX(hoverX / width))}
                                    </text>
                                </g>
                            </g>
                        )}

                        {/* cursors */}
                        {CURSORS.map((cfg, i) => {
                            const x = xs[i];
                            const active = dragging === i;
                            return (
                                <g key={cfg.param}>
                                    <line x1={x} x2={x} y1={0} y2={plotH} stroke={cfg.color}
                                          strokeWidth={active ? 3 : 2}
                                          style={{filter: `drop-shadow(0 0 ${active ? 8 : 4}px ${cfg.glow})`}}/>
                                    <path d={`M ${x - 6} ${plotH} L ${x + 6} ${plotH} L ${x} ${plotH - 9} Z`}
                                          fill={cfg.color}/>
                                    {/* hit zone (drag) */}
                                    <rect x={x - 14} y={0} width={28} height={plotH} fill="transparent"
                                          style={{cursor: 'ew-resize'}}
                                          onPointerDown={startDrag(i)}
                                          onPointerMove={onDrag(i)}
                                          onPointerUp={endDrag(i)}
                                          onPointerCancel={endDrag(i)}
                                          onDoubleClick={resetCursor(i)}/>
                                    {/* frequency chip — on top of the hit zone, click to edit */}
                                    {editing?.index !== i && (
                                        <g transform={`translate(${Math.max(26, Math.min(width - 26, x))}, 28)`}
                                           style={{cursor: 'text'}}
                                           onPointerDown={(e) => e.stopPropagation()}
                                           onClick={() => setEditing({index: i, text: fmtHz(freqs[i])})}>
                                            <rect x={-24} y={-1} width={48} height={16} rx={3}
                                                  fill="rgba(0,0,0,0.7)"
                                                  stroke={active ? cfg.color : 'rgba(255,255,255,0.15)'}
                                                  strokeWidth={1}/>
                                            <text x={0} y={11} textAnchor="middle" fill={cfg.color}
                                                  style={{font: '600 10px ui-monospace, monospace'}}>
                                                {fmtHz(freqs[i])}
                                            </text>
                                        </g>
                                    )}
                                </g>
                            );
                        })}
                    </svg>
                )}

                {/* inline text entry over the SVG */}
                {editing && width > 0 && (
                    <input
                        ref={inputRef}
                        autoFocus
                        value={editing.text}
                        onChange={(e) => setEditing({...editing, text: e.target.value})}
                        onKeyDown={(e) => {
                            if (e.key === 'Enter') commitEdit();
                            else if (e.key === 'Escape') setEditing(null);
                        }}
                        onBlur={commitEdit}
                        className="absolute z-10 w-[64px] -translate-x-1/2 rounded border bg-black/90 px-1 py-0.5 text-center font-mono text-[11px] outline-none"
                        style={{
                            left: Math.max(34, Math.min(width - 34, xs[editing.index])),
                            top: 24,
                            color: CURSORS[editing.index].color,
                            borderColor: CURSORS[editing.index].color,
                        }}
                        inputMode="decimal"
                        placeholder="ex: 2.5k"
                    />
                )}
            </div>
            <div className="mt-2 flex justify-center gap-6 text-[10px] font-mono text-white/40">
                {CURSORS.map((cfg, i) => (
                    <button key={cfg.param} type="button"
                            className="flex items-center gap-1.5 hover:text-white/70 transition-colors"
                            onClick={() => setEditing({index: i, text: fmtHz(freqs[i])})}>
                        <span className="inline-block h-2 w-2 rounded-full" style={{background: cfg.color}}/>
                        {['Sub / Bass', 'Bass / Mids', 'Mids / Highs'][i]} — {fmtHz(freqs[i])} Hz
                    </button>
                ))}
            </div>
        </div>
    );
}
