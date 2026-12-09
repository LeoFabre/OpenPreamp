// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import * as React from 'react';
import clsx from 'clsx';
import {acquireMeters, getSlotValues, isSlotFresh, METER_SLOT_GATES} from '@/lib/meters';
import {FLOOR_DB, LEVEL_DECAY_DB_PER_S, linToDb, dbToRatio} from '@/lib/meterColor';
import {levelColor, useMeterPalette} from '@/lib/meterPalette';
import {useSettingsStore} from '@/stores/settingsStore';

/**
 * A single RGB level LED for one meter slot (gain-pot level). Mirrors
 * MasterLimiterMeter's discipline: owns its meter subscription, reads the
 * zero-copy slot view in a rAF loop, computes ballistics in locals, and only
 * setState's when the quantized colour/level changes. Dims when the slot is
 * stale (>500 ms) or meters are disabled in settings. Colours follow the faceplate palette.
 *
 * Noise gate (story 2.4): pass `gate` (input index 0..3) and the LED doubles as the gate's
 * indicator instead of growing a second LED. While that gate is enabled and CLOSING, the LED
 * turns GATE_COLOR, as bright as the gate is shut (meter slot 26, values[i] = gate gain 0..1,
 * values[4 + i] = enabled). Open, it shows the level as usual.
 */
export const GATE_COLOR = '#a146ff';   // the Dubplex violet: no level colour uses it
type LedView = {fresh: boolean; ratio: number; shut: number};
const IDLE: LedView = {fresh: false, ratio: 0, shut: 0};
const QUANT = 60;

function useLedView(slot: number, gate?: number): LedView {
    const [view, setView] = React.useState<LedView>(IDLE);
    React.useEffect(() => {
        const release = acquireMeters();
        let dispDb = FLOOR_DB;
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

            const fresh = isSlotFresh(slot, now);
            const vals = getSlotValues(slot);
            const lin = fresh ? Math.max(vals[0], vals[1]) : 0;
            const targetDb = linToDb(lin);
            dispDb = targetDb >= dispDb
                ? targetDb
                : Math.max(targetDb, dispDb - LEVEL_DECAY_DB_PER_S * dt);

            const ratio = dbToRatio(dispDb);
            let shut = 0;
            if (gate !== undefined && isSlotFresh(METER_SLOT_GATES, now)) {
                const g = getSlotValues(METER_SLOT_GATES);
                if (g[4 + gate] > 0.5) shut = 1 - Math.min(1, Math.max(0, g[gate]));
            }
            const key = `${fresh ? 'f' : 's'}|${Math.round(ratio * QUANT)}|${Math.round(shut * 16)}`;
            if (key !== prevKey) {
                prevKey = key;
                setView({fresh, ratio, shut});
            }
        };
        raf = requestAnimationFrame(tick);
        return () => {
            cancelAnimationFrame(raf);
            release();
        };
    }, [slot, gate]);
    return view;
}

export function GainLevelLed({
    slot,
    gate,
    size = 8,
    className,
    title,
}: {
    slot: number;
    /** Input index 0..3 whose noise gate this LED also shows. */
    gate?: number;
    size?: number;
    className?: string;
    title?: string;
}) {
    const view = useLedView(slot, gate);
    const palette = useMeterPalette();
    const enabled = useSettingsStore((s) => s.metersEnabled);
    const gated = enabled && view.shut > 0.5;
    const lit = enabled && view.fresh && view.ratio > 0.001;
    const color = gated ? GATE_COLOR : lit ? levelColor(palette, view.ratio) : 'rgba(120,120,120,0.25)';
    const glow = gated ? 0.3 + 0.7 * view.shut : lit ? 0.3 + 0.7 * view.ratio : 0;
    return (
        <span
            aria-hidden
            title={title ?? (enabled ? 'Gain level' : 'Meters disabled in settings')}
            className={clsx('inline-block rounded-full', className)}
            style={{
                width: size,
                height: size,
                background: color,
                boxShadow: glow > 0 ? `0 0 ${(4 * glow).toFixed(1)}px ${color}` : 'none',
                transition: 'background 60ms linear, box-shadow 60ms linear',
                flexShrink: 0,
            }}
        />
    );
}
