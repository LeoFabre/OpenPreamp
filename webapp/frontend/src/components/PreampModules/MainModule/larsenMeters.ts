// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import * as React from 'react';
import {acquireMeters, getSlotValues, isSlotFresh} from '@/lib/meters';
import {useSettingsStore} from '@/stores/settingsStore';

export const LARSEN_NOTCH_COUNT = 4;

export type LarsenNotch = {hz: number; db: number};
export type LarsenPoolView = {fresh: boolean; notches: LarsenNotch[]};

const EMPTY_NOTCHES: LarsenNotch[] = Array.from(
    {length: LARSEN_NOTCH_COUNT},
    () => ({hz: 0, db: 0}),
);
const IDLE: LarsenPoolView = {fresh: false, notches: EMPTY_NOTCHES};

/** "412 Hz" below 1 kHz, "1.24 kHz" above. */
export function formatLarsenHz(hz: number): string {
    if (hz >= 1000) return `${(hz / 1000).toFixed(2)} kHz`;
    return `${Math.round(hz)} Hz`;
}

export function useLarsenPoolView(slot: number): LarsenPoolView {
    const [view, setView] = React.useState<LarsenPoolView>(IDLE);
    React.useEffect(() => {
        const release = acquireMeters();
        let lastT = performance.now();
        let prevKey = '';
        let raf = 0;
        const tick = () => {
            raf = requestAnimationFrame(tick);
            const now = performance.now();
            const displayHz = useSettingsStore.getState().metersDisplayHz;
            if (displayHz < 60 && now - lastT < 1000 / displayHz - 1) return;
            lastT = now;

            const fresh = isSlotFresh(slot, now);
            const vals = getSlotValues(slot);
            const notches: LarsenNotch[] = [];
            let key = fresh ? 'f' : 's';
            for (let i = 0; i < LARSEN_NOTCH_COUNT; i++) {
                const hz = fresh ? vals[i] : 0;
                const db = fresh ? vals[LARSEN_NOTCH_COUNT + i] : 0;
                notches.push({hz, db});
                key += `|${Math.round(hz)}:${Math.round(db * 10)}`;
            }
            if (key !== prevKey) {
                prevKey = key;
                setView({fresh, notches});
            }
        };
        raf = requestAnimationFrame(tick);
        return () => {
            cancelAnimationFrame(raf);
            release();
        };
    }, [slot]);
    return view;
}
