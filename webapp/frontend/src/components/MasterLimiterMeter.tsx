// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import * as React from 'react';
import clsx from 'clsx';
import {acquireMeters, getSlotValues, isSlotFresh, METER_SLOT_MASTER} from '@/lib/meters';
import {FLOOR_DB, dbToRatio, linToDb, LEVEL_DECAY_DB_PER_S} from '@/lib/meterColor';
import {useSettingsStore} from '@/stores/settingsStore';
import {levelGradient, useMeterPalette} from '@/lib/meterPalette';

/**
 * Master limiter meter — native MasterLimiter safety stage (slot 7):
 *   values[0] = gain reduction dB (>= 0)
 *   values[1] = post-clip peak L (linear |sample|)
 *   values[2] = post-clip peak R
 *   values[3] = soft-clip "bite" 0..1
 *
 * Compact navbar widget (faceplate palette colours): an output-level bar, a gain-reduction
 * bar, and a clip LED that flashes when the soft clip bites. Same zero-state-
 * thrash discipline as BandMeters — a rAF loop reads the zero-copy slot view,
 * computes ballistics in locals, and only setState's when the quantized picture
 * changes. Goes dim when the slot is stale (>500 ms) or the socket is down.
 */

const GR_DECAY_DB_PER_S = 20;
const GR_MAX_DB = 12;
const CLIP_HOLD_MS = 600;
const CLIP_DECAY_PER_S = 3;
/** Clip bite above this lights the LED (tiny rounding noise lives below it). */
const CLIP_ON = 0.02;

type MasterMeterView = {
    fresh: boolean;
    /** Output level (max of L/R) fill ratio 0..1. */
    level: number;
    /** Gain reduction fill ratio 0..1 (0..GR_MAX_DB). */
    gr: number;
    /** Clip indicator intensity 0..1 (held + decayed for the eye). */
    clip: number;
};

const IDLE_VIEW: MasterMeterView = {fresh: false, level: 0, gr: 0, clip: 0};

const QUANT_STEPS = 100;
const quant = (r: number) => Math.round(r * QUANT_STEPS);

function useMasterMeterView(): MasterMeterView {
    const [view, setView] = React.useState<MasterMeterView>(IDLE_VIEW);

    React.useEffect(() => {
        const release = acquireMeters();

        let dispDb = FLOOR_DB;
        let dispGr = 0;
        let dispClip = 0;
        let clipAt = 0;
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

            const fresh = isSlotFresh(METER_SLOT_MASTER, now);
            const vals = getSlotValues(METER_SLOT_MASTER);

            // Output level: max of L/R peak.
            const lin = fresh ? Math.max(vals[1], vals[2]) : 0;
            const targetDb = linToDb(lin);
            dispDb =
                targetDb >= dispDb
                    ? targetDb
                    : Math.max(targetDb, dispDb - LEVEL_DECAY_DB_PER_S * dt);

            // Gain reduction: instant attack, slow fall.
            const grTarget = fresh && vals[0] > 0 ? Math.min(vals[0], GR_MAX_DB) : 0;
            dispGr =
                grTarget >= dispGr ? grTarget : Math.max(grTarget, dispGr - GR_DECAY_DB_PER_S * dt);

            // Clip bite: latch on, hold, then decay so brief bites stay visible.
            const biteNow = fresh ? vals[3] : 0;
            if (biteNow >= CLIP_ON) {
                dispClip = Math.max(dispClip, Math.min(1, biteNow));
                clipAt = now;
            } else if (now - clipAt > CLIP_HOLD_MS) {
                dispClip = Math.max(0, dispClip - CLIP_DECAY_PER_S * dt);
            }

            const level = dbToRatio(dispDb);
            const gr = Math.max(0, Math.min(1, dispGr / GR_MAX_DB));
            const clip = dispClip;

            const key = `${fresh ? 'f' : 's'}|${quant(level)}|${quant(gr)}|${quant(clip)}`;
            if (key !== prevKey) {
                prevKey = key;
                setView({fresh, level, gr, clip});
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

/** Thin horizontal bar filled left→right with a fixed gradient under a mask. */
function HBar({
    fillRatio,
    gradient,
    width,
}: {
    fillRatio: number;
    gradient: string;
    width: number;
}) {
    return (
        <div
            style={{width, height: 5, position: 'relative', flexShrink: 0}}
            className="rounded-[2px] overflow-hidden"
        >
            <div aria-hidden style={{position: 'absolute', inset: 0, background: gradient}} />
            <div
                aria-hidden
                style={{
                    position: 'absolute',
                    top: 0,
                    bottom: 0,
                    right: 0,
                    width: `${(1 - fillRatio) * 100}%`,
                    background: 'rgba(10, 10, 10, 0.88)',
                    transition: 'width 16ms linear',
                }}
            />
        </div>
    );
}

/**
 * Compact master-limiter readout for the navbar: output level (green→red),
 * gain reduction, and a clip LED. Self-contained: owns its meter
 * subscription (slot 7). Dims when stale / meters off.
 */
export function MasterLimiterMeter({className}: {className?: string}) {
    const view = useMasterMeterView();
    const palette = useMeterPalette();
    const enabled = useSettingsStore((s) => s.metersEnabled);
    const BAR_W = 44;

    return (
        <div
            title={enabled ? 'Master limiter — output / gain reduction / clip' : 'Meters disabled in settings'}
            className={clsx(
                'flex items-center gap-1.5 select-none transition-opacity duration-300',
                enabled ? (view.fresh ? 'opacity-100' : 'opacity-50') : 'opacity-25 saturate-50',
                className,
            )}
        >
            <span className="text-[9px] leading-none text-muted-foreground tracking-tight">LIM</span>
            <div className="flex flex-col gap-[3px]">
                <HBar
                    fillRatio={view.level}
                    width={BAR_W}
                    gradient={levelGradient(palette, 'to right')}
                />
                <HBar
                    fillRatio={view.gr}
                    width={BAR_W}
                    gradient={palette.gr}
                />
            </div>
            <div
                aria-hidden
                title="Soft clip active"
                style={{
                    width: 7,
                    height: 7,
                    borderRadius: '50%',
                    background: view.clip > 0 ? palette.clip : 'rgba(120,120,120,0.25)',
                    opacity: view.clip > 0 ? 0.35 + 0.65 * Math.min(1, view.clip) : 1,
                    boxShadow: view.clip > 0 ? `0 0 4px ${palette.clip}` : 'none',
                    transition: 'background 60ms linear',
                    flexShrink: 0,
                }}
            />
        </div>
    );
}
