// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import * as React from 'react';
import clsx from 'clsx';
import {acquireMeters, getSlotValues, isSlotFresh, METER_SLOT_SIREN} from '@/lib/meters.ts';

/**
 * NJD siren panel LED — JUCE-UI parity for the "LED Level" output.
 *
 * The native engine publishes `siren_.ledLevel()` (follows the switched rail:
 * lit while powered, 0 when not) into meter shm slot 8. We read it
 * off the shared meter feed and drive the LED brightness/glow directly. Dark
 * when the slot is stale (meters off / not hydrated) or the siren is unpowered.
 */
export function SirenLed({className}: {className?: string}) {
    const [level, setLevel] = React.useState(0);

    React.useEffect(() => {
        const release = acquireMeters();
        let raf = 0;
        let disp = 0;
        let prevQ = -1;

        const tick = () => {
            raf = requestAnimationFrame(tick);
            const now = performance.now();
            const fresh = isSlotFresh(METER_SLOT_SIREN, now);
            const raw = fresh ? getSlotValues(METER_SLOT_SIREN)[0] : 0;
            const target = Math.min(1, Math.max(0, raw));
            // The engine's ledLevel() already follows the rail, so we
            // track it closely — only a touch of smoothing to de-strobe / limit
            // re-renders. Near-instant attack, quick release (light afterglow).
            const coef = target > disp ? 0.9 : 0.45;
            disp += (target - disp) * coef;
            // Quantize so we only re-render on a visible brightness change.
            const q = Math.round(disp * 32) / 32;
            if (q !== prevQ) {
                prevQ = q;
                setLevel(q);
            }
        };
        tick();

        return () => {
            cancelAnimationFrame(raf);
            release();
        };
    }, []);

    const on = level > 0.02;
    return (
        <span
            aria-hidden
            title="Siren LED"
            className={clsx('block h-3 w-3 rounded-full pointer-events-none', className)}
            style={{
                background: `radial-gradient(circle at 38% 30%, rgba(254,226,226,${0.4 + 0.6 * level}) 0%, rgba(239,68,68,${0.55 + 0.45 * level}) 55%, #991b1b 100%)`,
                boxShadow: on
                    ? `0 0 ${8 + 18 * level}px ${2 + 5 * level}px rgba(239,68,68,${0.35 + 0.55 * level}),`
                      + ` 0 0 ${3 + 7 * level}px ${1 + 2 * level}px rgba(255,140,120,${0.3 + 0.5 * level}),`
                      + ` inset 0 1px 1px rgba(255,255,255,0.45)`
                    : 'inset 0 1px 2px rgba(0,0,0,0.6), 0 1px 1px rgba(255,255,255,0.06)',
                border: '1px solid rgba(0,0,0,0.5)',
                opacity: 0.6 + 0.4 * level,
            }}
        />
    );
}
