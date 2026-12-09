// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import * as React from 'react';
import clsx from 'clsx';
import {ParameterKnob} from '@/components/controls/knobs/ParameterKnob.tsx';
import {useProcessorTrack} from '@/stores/procStore.ts';
import {useSettingsStore} from '@/stores/settingsStore';
import {acquireMeters, getSlotValues, isSlotFresh, METER_SLOT_MASTER_OUT, METER_SLOT_BOOTH_OUT} from '@/lib/meters';
import {dbToRatio, FLOOR_DB, LEVEL_DECAY_DB_PER_S, linToDb} from '@/lib/meterColor';
import {levelGradient, type OutputVuMode, useClipMode, useMeterPalette, useOutputVuMode} from '@/lib/meterPalette';

// The two hardware outputs (story 1.4), laid out like the faceplate (main_module_faceplate.py), under the
// four Moses bands, on one line and at its proportions:
//   [bar A  17 ... 0] (Master pot) [0 ... 17  bar B] (D37) (Booth pot)
// Each bar is a continuous meter in the Moses bands' style (BandMeters.tsx: palette gradient revealed by a
// mask, white peak-hold tick), the level on top and the limiter's gain reduction (GR) as a thin bar below,
// both starting at the Master pot and running OUTWARD like the faceplate (firmware render.c). Not LED
// segments any more (Leo, 2026-12-03: one meter style in the Main module); the Pico keeps its 18 LEDs.
// What the bars show is ParamId::LED_VU_MODE (Main Module settings › Meters), which the Pico follows too:
//   master-stereo (default, the faceplate as built): A = master L, B = master R, both with the master GR;
//                                  the booth level is D37, the single LED before the Booth pot.
//   master-booth:                  A = master, B = booth, each with its own GR; D37 dark.
//
// What used to be "the master output" is now an internal bus (post master_eq, post
// master_dynamics); these two stages tap it, each `gain -> limiter + soft clip -> hardware`:
//   master_out -> OUT 0/1        booth_out -> OUT 2/3     (ENGINE indices, 0-based)
// The operator labels in OutputStageSettings.tsx say "OUT 1/2" / "OUT 3/4": jack N = engine
// index N-1, deliberate (see native-preamp/Config.h).
//
// Gain law is -inf..+12 dB with 0 dB at norm 0.8333333, so the knob CAN boost: each output's OWN
// limiter + soft clip, downstream of this gain, keeps it off the codec's clip point (settings in
// the "Output stage protection" dialog).
//
// Reads slots 9/10 (post gain, post limiter: what leaves the box; values[0..1] = peak L/R,
// [2] = GR dB), NOT slot 7, the bus, which would not follow these pots. Same scale and ballistics
// as the faceplate: -48..0 dBFS falling 48 dB/s (zones at the Pico's 13/3/2 of 18), peak held 1 s then
// falling 40 dB/s, GR 0..12 dB falling 20 dB/s, clip = 0 dBFS held 1 s, shown per 'LED Clip Mode'. D37:
// dark at the floor, green with signal, red from -4.8 dB, clip colour while clipping.
const MASTER_PROC = 'master_out';
const BOOTH_PROC = 'booth_out';
const GR_MAX_DB = 12;
const PEAK_HOLD_MS = 1000;
const PEAK_DECAY_DB_PER_S = 40;
const GR_DECAY_DB_PER_S = 20;
const CLIP_HOLD_MS = 1000;
const STATUS_RED_DB = -4.8;

/** Fill ratios 0..1 (`peak` -1 = none), quantised to 1/200 so setState only fires on visible changes. */
type Bar = {lvl: number; peak: number; gr: number; clip: boolean};
type VuView = {fresh: boolean; a: Bar; b: Bar; led: 'off' | 'green' | 'red' | 'clip'};
const IDLE_BAR: Bar = {lvl: 0, peak: -1, gr: 0, clip: false};
const IDLE: VuView = {fresh: false, a: IDLE_BAR, b: IDLE_BAR, led: 'off'};

const q = (r: number) => Math.round(r * 200) / 200;

/** One channel's ballistics: level (dB), peak hold (dB), GR (dB) and clip hold. */
class Chan {
    db = FLOOR_DB; peak = FLOOR_DB; peakAt = 0; gr = 0; clipUntil = 0;
    step(lin: number, grDb: number, dt: number, now: number) {
        const t = linToDb(lin);
        this.db = t >= this.db ? t : Math.max(t, this.db - LEVEL_DECAY_DB_PER_S * dt);
        if (t >= this.peak) { this.peak = t; this.peakAt = now; }
        else if (now - this.peakAt > PEAK_HOLD_MS) this.peak = Math.max(this.db, this.peak - PEAK_DECAY_DB_PER_S * dt);
        const g = Math.min(Math.max(grDb, 0), GR_MAX_DB);
        this.gr = g >= this.gr ? g : Math.max(g, this.gr - GR_DECAY_DB_PER_S * dt);
        if (lin >= 1) this.clipUntil = now + CLIP_HOLD_MS;
    }
    bar(now: number): Bar {
        return {lvl: q(dbToRatio(this.db)), peak: this.peak >= FLOOR_DB + 1 ? q(dbToRatio(this.peak)) : -1,
                gr: q(this.gr / GR_MAX_DB), clip: now < this.clipUntil};
    }
}

function useOutputVu(mode: OutputVuMode): VuView {
    const [view, setView] = React.useState<VuView>(IDLE);
    React.useEffect(() => {
        const release = acquireMeters();
        // master L, master R, master (max L/R), booth (max L/R)
        const mL = new Chan(), mR = new Chan(), m = new Chan(), bo = new Chan();
        let lastT = performance.now(), prev = '', raf = 0;
        const tick = () => {
            raf = requestAnimationFrame(tick);
            const now = performance.now();
            const hz = useSettingsStore.getState().metersDisplayHz;
            if (hz < 60 && now - lastT < 1000 / hz - 1) return;
            const dt = Math.min((now - lastT) / 1000, 0.1);
            lastT = now;
            const fresh = isSlotFresh(METER_SLOT_MASTER_OUT, now);
            const mv = getSlotValues(METER_SLOT_MASTER_OUT);
            const bv = getSlotValues(METER_SLOT_BOOTH_OUT);
            const bFresh = isSlotFresh(METER_SLOT_BOOTH_OUT, now);
            mL.step(fresh ? mv[0] : 0, fresh ? mv[2] : 0, dt, now);
            mR.step(fresh ? mv[1] : 0, fresh ? mv[2] : 0, dt, now);
            m.step(fresh ? Math.max(mv[0], mv[1]) : 0, fresh ? mv[2] : 0, dt, now);
            bo.step(bFresh ? Math.max(bv[0], bv[1]) : 0, bFresh ? bv[2] : 0, dt, now);
            let next: VuView;
            if (mode === 'master-stereo') {
                const bb = bo.bar(now);
                const led = bb.clip ? 'clip' : bo.db <= FLOOR_DB ? 'off' : bo.db >= STATUS_RED_DB ? 'red' : 'green';
                next = {fresh, a: mL.bar(now), b: mR.bar(now), led};
            } else {
                next = {fresh: fresh || bFresh, a: m.bar(now), b: bo.bar(now), led: 'off'};
            }
            const key = JSON.stringify(next);
            if (key !== prev) { prev = key; setView(next); }
        };
        raf = requestAnimationFrame(tick);
        return () => { cancelAnimationFrame(raf); release(); };
    }, [mode]);
    return view;
}

// Faceplate geometry in mm (main_module_faceplate.py): bar 18 x 4 mm, Master pot centre 16 mm from the
// first window, D37 9.8 mm before the Booth pot centre. The row below is sized in flex-grow units of 1 mm,
// so the screen keeps the faceplate's proportions.
const BAR_MM = 72;        // 18 x 4 mm
const MASTER_SLOT_MM = 28; // 2 x (16 - 2): first window centres on each side of the pot
const D37_SLOT_MM = 8;
const BOOTH_SLOT_MM = 18;

/** One bar: level over GR. `outward`: it grows to the LEFT (bar A, left of the Master pot). */
function VuBar({bar, outward, title, enabled, fresh}: {bar: Bar; outward: boolean; title: string; enabled: boolean; fresh: boolean}) {
    const p = useMeterPalette();
    const clipMode = useClipMode();
    const clip = enabled && bar.clip && clipMode !== 'off';
    const lvl = enabled ? bar.lvl : 0, peak = enabled ? bar.peak : -1, gr = enabled ? bar.gr : 0;
    const near = outward ? 'right' : 'left', far = outward ? 'left' : 'right';   // pot side, outer end
    return (
        <div
            title={enabled ? title : 'Meters disabled in settings'}
            style={{flexGrow: BAR_MM, flexBasis: 0}}
            className={clsx('flex min-w-0 flex-col gap-1.5 transition-opacity duration-300',
                enabled ? (fresh ? 'opacity-100' : 'opacity-50') : 'opacity-25 saturate-50')}
        >
            <div className="relative h-3 overflow-hidden rounded-[2px]">
                <div aria-hidden className="absolute inset-0"
                     style={{background: clip && clipMode === 'full' ? p.clip : levelGradient(p, `to ${far}`)}}/>
                {/* Dark mask over the unfilled outer part. */}
                <div aria-hidden className="absolute inset-y-0"
                     style={{[far]: 0, width: `${(1 - lvl) * 100}%`, background: 'rgba(10, 10, 10, 0.88)'}}/>
                {clip && clipMode === 'last' && (
                    <div aria-hidden className="absolute inset-y-0 w-1" style={{[far]: 0, background: p.clip}}/>
                )}
                {peak >= 0 && (
                    <div aria-hidden className="absolute inset-y-0 w-0.5"
                         style={{[near]: `calc(${peak * 100}% - 2px)`, background: 'rgba(255,255,255,0.75)',
                                 boxShadow: '0 0 3px rgba(255,255,255,0.5)'}}/>
                )}
            </div>
            {/* GR fills from the outer end back toward the pot, like the faceplate (draw_gr). */}
            <div className="relative h-1 overflow-hidden rounded-[2px]">
                <div aria-hidden className="absolute inset-0" style={{background: p.gr, opacity: 0.12}}/>
                <div aria-hidden className="absolute inset-y-0" style={{[far]: 0, width: `${gr * 100}%`, background: p.gr}}/>
            </div>
        </div>
    );
}

/** D37: on the level row, just before the Booth pot. Dark in master-booth mode, as on the faceplate. */
function BoothLed({state, enabled}: {state: VuView['led']; enabled: boolean}) {
    const p = useMeterPalette();
    const on = enabled && state !== 'off';
    const color = on ? (state === 'clip' ? p.clip : state === 'red' ? p.red : p.green) : 'rgba(120,120,120,0.25)';
    return (
        <div style={{flexGrow: D37_SLOT_MM, flexBasis: 0}} className="flex min-w-[10px] flex-col gap-1.5">
            <span className="flex h-3 items-center justify-end">
                <span
                    title="Booth output level"
                    className="h-2 w-2 rounded-full"
                    style={{background: color, boxShadow: on ? `0 0 4px ${color}` : 'none'}}
                />
            </span>
            <span className="h-1"/>
        </div>
    );
}

function OutputKnob({label, processorName, mm}: {label: string; processorName: string; mm: number}) {
    const trackName = useProcessorTrack(processorName, processorName);
    return (
        <div style={{flexGrow: mm, flexBasis: 0}} className="flex min-w-fit justify-center">
            <ParameterKnob
                label={label}
                theme="sky"
                size="medium"
                trackName={trackName}
                processorName={processorName}
                parameterName={'Gain'}
            />
        </div>
    );
}

export default function OutputControls(): JSX.Element {
    const mode = useOutputVuMode();
    const view = useOutputVu(mode);
    const enabled = useSettingsStore((s) => s.metersEnabled);
    const stereo = mode === 'master-stereo';
    return (
        <div className="mx-auto flex w-full max-w-[44rem] flex-row items-center gap-1 px-1">
            <VuBar bar={view.a} outward enabled={enabled} fresh={view.fresh}
                   title={stereo ? 'Master L: level over limiter GR' : 'Master: level over limiter GR'}/>
            <OutputKnob label="Master" processorName={MASTER_PROC} mm={MASTER_SLOT_MM}/>
            <VuBar bar={view.b} outward={false} enabled={enabled} fresh={view.fresh}
                   title={stereo ? 'Master R: level over limiter GR' : 'Booth: level over limiter GR'}/>
            <BoothLed state={stereo ? view.led : 'off'} enabled={enabled}/>
            <OutputKnob label="Booth" processorName={BOOTH_PROC} mm={BOOTH_SLOT_MM}/>
        </div>
    );
}
