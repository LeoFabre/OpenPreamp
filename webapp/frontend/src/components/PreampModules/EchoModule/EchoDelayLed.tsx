// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import * as React from 'react';
import clsx from 'clsx';
import {makeKey, useParamStore} from '@/stores/paramStore.ts';

/**
 * Dual delay-line blink LEDs — JUCE-UI parity for the Dubwize echo.
 *
 * The DPF plugin has no LED output, so the blink rate is recomputed
 * frontend-side from the same parameters the DSP uses
 * (DubwizePlugin.cpp step 8 + TapTempo::computeEffectiveTime):
 *
 *   line 1 = tapEnabled
 *              ? clamp(beatMult * tapInterval + (time - tapSnapshot), 1..2000)
 *              : time * beatMult
 *   line 2 = timeLink ? line 1 : time2 * beatMult   (engine: t2 = timeLink ? t1 : t2)
 *
 * All values come from the param store (normalized 0..1, DPF linear
 * normalization: ms = 1 + v01 * 1999). LEDs stay dark while
 * "Delay Enabled" is off or before hydration.
 */

const TRACK = 'echo';
const PROC = 'dubwize';

const TIME_MIN_MS = 1;
const TIME_MAX_MS = 2000;
/** DPF linear normalization for the 1–2000 ms time params. */
const msFrom01 = (v01: number) => TIME_MIN_MS + v01 * (TIME_MAX_MS - TIME_MIN_MS);

/** kChoicesBeatMultiply (ParameterMetadata.hpp) — integer choice param, 9 steps. */
const BEAT_MULTIPLY_FACTORS = [0.25, 1 / 3, 0.5, 2 / 3, 0.75, 1, 1.25, 4 / 3, 1.5];

/** Floor for the blink period so a 1 ms delay doesn't strobe. */
const MIN_BLINK_PERIOD_MS = 50;
/** "On" pulse length (shortened on very fast periods to keep a visible gap). */
const FLASH_MS = 80;

const clamp = (v: number, lo: number, hi: number) => Math.min(hi, Math.max(lo, v));

function useEchoParam01(parameterName: string): number | undefined {
    const key = makeKey(TRACK, PROC, parameterName);
    return useParamStore((s) => s.values[key]?.v01);
}

/**
 * Effective delay time of one line in ms, or null when unknown (not
 * hydrated yet) or when the delay section is disabled.
 */
function useEffectivePeriodMs(line: 1 | 2): number | null {
    const time01 = useEchoParam01('Time');
    const time201 = useEchoParam01('Time 2');
    const timeLink01 = useEchoParam01('Time Link');
    const tapEnabled01 = useEchoParam01('Tap Tempo Enabled');
    const tapInterval01 = useEchoParam01('Tap Interval');
    const tapSnapshot01 = useEchoParam01('Tap Time Snapshot');
    const beatMultiply01 = useEchoParam01('Beat Multiply');
    const delayEnabled01 = useEchoParam01('Delay Enabled');

    if (typeof time01 !== 'number' || typeof delayEnabled01 !== 'number') return null;
    if (delayEnabled01 < 0.5) return null;

    const beatMult =
        BEAT_MULTIPLY_FACTORS[
            clamp(
                Math.round((beatMultiply01 ?? 5 / 8) * (BEAT_MULTIPLY_FACTORS.length - 1)),
                0,
                BEAT_MULTIPLY_FACTORS.length - 1,
            )
        ];

    const timeMs = msFrom01(time01);
    const tapEnabled = (tapEnabled01 ?? 0) >= 0.5;

    // Line 1 — TapTempo::computeEffectiveTime (host sync is unused on the Bela).
    let line1Ms: number;
    if (tapEnabled && typeof tapInterval01 === 'number') {
        const tapMs = msFrom01(tapInterval01);
        const snapshotMs = typeof tapSnapshot01 === 'number' ? msFrom01(tapSnapshot01) : timeMs;
        line1Ms = clamp(beatMult * tapMs + (timeMs - snapshotMs), TIME_MIN_MS, TIME_MAX_MS);
    } else {
        line1Ms = timeMs * beatMult;
    }
    if (line === 1) return line1Ms;

    // Line 2 — follows line 1 when linked (DubwizeEngine: t2 = timeLink ? t1 : t2).
    const linked = (timeLink01 ?? 1) >= 0.5;
    if (linked) return line1Ms;
    if (typeof time201 !== 'number') return null;
    return msFrom01(time201) * beatMult;
}

/**
 * Blink driver: self-correcting setTimeout chain anchored to a phase
 * origin (no cumulative drift); restarts cleanly when the period
 * changes and clears its timer on unmount.
 */
function useBlink(periodMs: number | null): boolean {
    const [on, setOn] = React.useState(false);

    React.useEffect(() => {
        if (periodMs === null) {
            setOn(false);
            return;
        }
        const period = Math.max(MIN_BLINK_PERIOD_MS, periodMs);
        const flash = Math.min(FLASH_MS, period * 0.5);
        const origin = performance.now();
        let timer = 0;
        let cancelled = false;

        const tick = () => {
            if (cancelled) return;
            const phase = (performance.now() - origin) % period;
            if (phase < flash) {
                setOn(true);
                timer = window.setTimeout(tick, flash - phase);
            } else {
                setOn(false);
                timer = window.setTimeout(tick, period - phase);
            }
        };
        tick();

        return () => {
            cancelled = true;
            window.clearTimeout(timer);
            setOn(false);
        };
    }, [periodMs]);

    return on;
}

/**
 * One small panel LED for a delay line. Isolated component: blink-state
 * re-renders touch this dot only, never the surrounding module.
 */
export function EchoDelayLed({line, className}: {line: 1 | 2; className?: string}) {
    const periodMs = useEffectivePeriodMs(line);
    const on = useBlink(periodMs);

    return (
        <span
            aria-hidden
            title={`Delay line ${line}`}
            className={clsx('block h-2 w-2 rounded-full pointer-events-none', className)}
            style={{
                background: on
                    ? 'radial-gradient(circle at 38% 30%, #fecaca 0%, #ef4444 55%, #b91c1c 100%)'
                    : 'radial-gradient(circle at 38% 30%, #581414 0%, #3c0d0d 60%, #270808 100%)',
                boxShadow: on
                    ? '0 0 6px 2px rgba(239,68,68,0.55), inset 0 1px 1px rgba(255,255,255,0.35)'
                    : 'inset 0 1px 2px rgba(0,0,0,0.6), 0 1px 1px rgba(255,255,255,0.06)',
                border: '1px solid rgba(0,0,0,0.5)',
            }}
        />
    );
}
