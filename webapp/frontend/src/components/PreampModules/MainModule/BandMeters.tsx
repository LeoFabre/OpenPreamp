// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import * as React from 'react';
import clsx from 'clsx';
import {acquireMeters, getSlotValues, isSlotFresh, METER_SLOT_MOSES} from '@/lib/meters';
import {useSettingsStore} from '@/stores/settingsStore';
import {levelGradient, useMeterPalette} from '@/lib/meterPalette';

/**
 * Moses 4-band meters — level + gain reduction from the bridge's /ws/meters
 * feed (slot 0: values[0..3] = 4-band peak, linear |sample|, measured post-compression
 * AND post-band-EQ, i.e. what actually leaves each band — so a boosted bell shows here;
 * values[4..7] = per-band GR in dB, >= 0, measured in the gain computer, upstream of
 * the bell, so the EQ does NOT feed back into the GR reading).
 *
 * Frames arrive at 30 Hz and never touch React state directly: a rAF loop
 * reads the typed-array slot view (zero-copy), computes display ballistics
 * (48 dB/s level decay, 1 s peak-hold, GR fall-back) in plain locals, then
 * maps to 0..1 fill ratios — setState fires only when the visible picture
 * actually changes, so steady audio costs very few re-renders.
 *
 * Visual: vertical zone bar in the faceplate palette (green / amber / red, same zones as the
 * Pico's LED bars) revealed by a bottom-up fill mask. GR column: narrow bar in the palette's GR
 * colour, filled from the top downward. Peak marker: thin white line.
 *
 * Meters go dark when the slot is stale (>500 ms) or the socket is down.
 */

const NUM_BANDS = 4;
const BAND_LABELS = ['Sub', 'Bass', 'Mids', 'Highs'];

const FLOOR_DB = -48;
const CEIL_DB = 0;

// Fast level fall (was 20) so the colored bar clears quickly and the held
// peak tick stands out — makes transient peaks easy to read.
const LEVEL_DECAY_DB_PER_S = 48;
const PEAK_HOLD_MS = 1000;
const PEAK_DECAY_DB_PER_S = 40;
const GR_DECAY_DB_PER_S = 20;
const GR_MAX_DB = 12;

/** Map a dB value to a 0..1 fill ratio (0 = floor, 1 = 0 dBFS). */
function dbToRatio(db: number): number {
    return Math.max(0, Math.min(1, (db - FLOOR_DB) / (CEIL_DB - FLOOR_DB)));
}

/** Map a GR amount (0..GR_MAX_DB) to a 0..1 fill ratio. */
function grToRatio(gr: number): number {
    return Math.max(0, Math.min(1, gr / GR_MAX_DB));
}

type BandView = {
    /** Level fill ratio 0..1. */
    level: number;
    /** Peak-hold fill ratio 0..1, -1 = none. */
    peak: number;
    /** GR fill ratio 0..1. */
    gr: number;
};

type MeterView = {fresh: boolean; bands: BandView[]};

const IDLE_VIEW: MeterView = {
    fresh: false,
    bands: Array.from({length: NUM_BANDS}, () => ({level: 0, peak: -1, gr: 0})),
};

/** Quantize a ratio to N steps so setState only fires on visible changes. */
const QUANT_STEPS = 200;
function quant(r: number): number {
    return Math.round(r * QUANT_STEPS);
}

export function useMosesMeterView(): MeterView {
    const [view, setView] = React.useState<MeterView>(IDLE_VIEW);

    React.useEffect(() => {
        const release = acquireMeters();

        const dispDb = new Float32Array(NUM_BANDS).fill(FLOOR_DB);
        const peakDb = new Float32Array(NUM_BANDS).fill(FLOOR_DB);
        const peakAt = new Float64Array(NUM_BANDS);
        const dispGr = new Float32Array(NUM_BANDS);
        let lastT = performance.now();
        let prevKey = '';
        let raf = 0;

        const tick = () => {
            raf = requestAnimationFrame(tick);
            const now = performance.now();
            const displayHz = useSettingsStore.getState().metersDisplayHz;
            if (displayHz < 60 && now - lastT < 1000 / displayHz - 1) return;
            const dt = Math.min((now - lastT) / 1000, 0.1);
            lastT = now;

            const fresh = isSlotFresh(METER_SLOT_MOSES, now);
            const vals = getSlotValues(METER_SLOT_MOSES);

            const bands: BandView[] = [];
            for (let b = 0; b < NUM_BANDS; b++) {
                const lin = fresh ? vals[b] : 0;
                const targetDb = lin > 0 ? Math.max(FLOOR_DB, 20 * Math.log10(lin)) : FLOOR_DB;

                dispDb[b] =
                    targetDb >= dispDb[b]
                        ? targetDb
                        : Math.max(targetDb, dispDb[b] - LEVEL_DECAY_DB_PER_S * dt);

                if (targetDb >= peakDb[b]) {
                    peakDb[b] = targetDb;
                    peakAt[b] = now;
                } else if (now - peakAt[b] > PEAK_HOLD_MS) {
                    peakDb[b] = Math.max(dispDb[b], peakDb[b] - PEAK_DECAY_DB_PER_S * dt);
                }

                const grRaw = fresh ? vals[4 + b] : 0;
                const grTarget = grRaw > 0 ? Math.min(grRaw, GR_MAX_DB) : 0;
                dispGr[b] =
                    grTarget >= dispGr[b]
                        ? grTarget
                        : Math.max(grTarget, dispGr[b] - GR_DECAY_DB_PER_S * dt);

                bands.push({
                    level: dbToRatio(dispDb[b]),
                    peak: peakDb[b] >= FLOOR_DB + 1 ? dbToRatio(peakDb[b]) : -1,
                    gr: grToRatio(dispGr[b]),
                });
            }

            let key = fresh ? 'f' : 's';
            for (const bv of bands)
                key += `|${quant(bv.level)},${quant(bv.peak)},${quant(bv.gr)}`;
            if (key !== prevKey) {
                prevKey = key;
                setView({fresh, bands});
            }
        };

        raf = requestAnimationFrame(tick);
        return () => {
            cancelAnimationFrame(raf);
            release();
        };
    }, []);

    return view;
}

/**
 * Ableton-style vertical gradient bar.
 *
 * The gradient (green→orange→red) is fixed as the bar background.
 * A dark overlay covers the TOP portion; its height = (1 - fillRatio) * 100%.
 * This reveals only the bottom `fillRatio` of the gradient — classic LED
 * ladder look without discrete steps.
 *
 * Peak marker: a thin white semi-transparent line positioned from the bottom.
 */
function GradientBar({
    fillRatio,
    peakRatio,
    width = 10,
    height = 80,
}: {
    fillRatio: number;
    peakRatio: number;
    width?: number;
    height?: number;
}) {
    const palette = useMeterPalette();
    const coverPct = `${(1 - fillRatio) * 100}%`;
    const peakPct = peakRatio >= 0 ? `${(1 - peakRatio) * 100}%` : null;

    return (
        <div
            style={{width, height, position: 'relative', flexShrink: 0}}
            className="rounded-[2px] overflow-hidden"
        >
            {/* Fixed zone background in the faceplate palette: green, amber, red from the bottom */}
            <div aria-hidden style={{position: 'absolute', inset: 0, background: levelGradient(palette, 'to top')}}/>
            {/* Dark mask covering the unfilled top portion */}
            <div
                aria-hidden
                style={{
                    position: 'absolute',
                    top: 0,
                    left: 0,
                    right: 0,
                    height: coverPct,
                    background: 'rgba(10, 10, 10, 0.88)',
                    transition: 'height 16ms linear',
                }}
            />
            {/* Peak-hold tick */}
            {peakPct !== null && (
                <div
                    aria-hidden
                    style={{
                        position: 'absolute',
                        top: peakPct,
                        left: 0,
                        right: 0,
                        height: 2,
                        background: 'rgba(255,255,255,0.75)',
                        boxShadow: '0 0 3px rgba(255,255,255,0.5)',
                    }}
                />
            )}
            {/* Subtle vertical grid lines (every 25%) */}
            {[25, 50, 75].map((pct) => (
                <div
                    key={pct}
                    aria-hidden
                    style={{
                        position: 'absolute',
                        top: `${pct}%`,
                        left: 0,
                        right: 0,
                        height: 1,
                        background: 'rgba(255,255,255,0.06)',
                        pointerEvents: 'none',
                    }}
                />
            ))}
        </div>
    );
}

/** Narrow GR bar (palette GR colour), filled from the TOP downward. */
function GrBar({fillRatio, height = 80}: {fillRatio: number; height?: number}) {
    const {gr} = useMeterPalette();
    return (
        <div
            style={{width: 4, height, position: 'relative', flexShrink: 0}}
            className="rounded-[2px] overflow-hidden"
        >
            {/* Background track */}
            <div
                aria-hidden
                style={{position: 'absolute', inset: 0, background: gr, opacity: 0.12}}
            />
            {/* Amber fill from top */}
            <div
                aria-hidden
                style={{
                    position: 'absolute',
                    top: 0,
                    left: 0,
                    right: 0,
                    height: `${fillRatio * 100}%`,
                    background: gr,
                    transition: 'height 16ms linear',
                }}
            />
        </div>
    );
}

/** dB graduation rendered alongside a meter bar. Ticks are positioned by the
 *  same FLOOR_DB..CEIL_DB linear mapping as the gradient bar, so labels line up
 *  with the fill. Numbers on the right edge, tick marks pointing at the bar. */
const DB_TICKS = [0, -6, -12, -24, -36];
function DbScale({height}: {height: number}) {
    return (
        // The dB scale only where a band card has room for a readable one (the 4-across layout):
        // in the 2x2 phone grid it was 6 px text, unreadable, and pushed the cards to the screen edge.
        <div style={{height, width: 20, position: 'relative'}} className="select-none hidden @[880px]/moses:block" aria-hidden>
            {DB_TICKS.map((db) => {
                const topPct = (1 - (db - FLOOR_DB) / (CEIL_DB - FLOOR_DB)) * 100;
                return (
                    <div
                        key={db}
                        style={{position: 'absolute', top: `${topPct}%`, right: 0, transform: 'translateY(-50%)'}}
                        className="flex items-center justify-end gap-[2px]"
                    >
                        <span className="text-[8px] leading-none text-muted-foreground tabular-nums">
                            {db}
                        </span>
                        <span style={{width: 3, height: 1, background: 'rgba(255,255,255,0.25)'}} />
                    </div>
                );
            })}
        </div>
    );
}

/** One band: optional dB scale + gradient level bar + GR bar (+ optional label). */
function BandMeter({
    label,
    view,
    height = 80,
    withScale = false,
}: {
    label?: string;
    view: BandView;
    height?: number;
    withScale?: boolean;
}) {
    return (
        <div className="flex flex-col items-center gap-1.5">
            <div className="flex flex-row items-end gap-[2px]">
                {withScale && (
                    <div className="hidden @[880px]/moses:block">
                        <DbScale height={height} />
                    </div>
                )}
                <GradientBar fillRatio={view.level} peakRatio={view.peak} height={height} />
                <GrBar fillRatio={view.gr} height={height} />
            </div>
            {label && (
                <span className="text-[9px] leading-none text-muted-foreground select-none tracking-tight">
                    {label}
                </span>
            )}
        </div>
    );
}

/** Single-band meter wired to the shared Moses meter feed — placed next to each
 *  band's controls. Owns dim/fresh styling so it can stand alone. */
export function BandLevelMeter({
    band,
    view,
    enabled,
    height = 330,
    withScale = false,
}: {
    band: number;
    view: MeterView;
    enabled: boolean;
    height?: number;
    withScale?: boolean;
}) {
    return (
        <div
            title={enabled ? undefined : 'Meters disabled in settings'}
            className={clsx(
                'flex transition-opacity duration-300',
                enabled ? (view.fresh ? 'opacity-100' : 'opacity-50') : 'opacity-25 saturate-50',
            )}
        >
            <BandMeter view={view.bands[band]} height={height} withScale={withScale} />
        </div>
    );
}

/**
 * Compact 4-band level + GR meter strip for the Moses section. Fully
 * self-contained: owns its meter subscription (slot 0) and re-renders only
 * itself when the visible picture changes.
 */
export function BandMeters({className}: {className?: string}) {
    const view = useMosesMeterView();
    const enabled = useSettingsStore((s) => s.metersEnabled);

    return (
        <div
            title={enabled ? undefined : 'Meters disabled in settings'}
            className={clsx(
                'flex flex-row items-end justify-center gap-4 transition-opacity duration-300',
                enabled ? (view.fresh ? 'opacity-100' : 'opacity-50') : 'opacity-25 saturate-50',
                className,
            )}
        >
            {BAND_LABELS.map((label, b) => (
                <BandMeter key={label} label={label} view={view.bands[b]} />
            ))}
        </div>
    );
}
