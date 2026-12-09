// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import clsx from 'clsx';
import {useSettingsStore} from '@/stores/settingsStore';
import {
    formatLarsenHz,
    LARSEN_NOTCH_COUNT,
    useLarsenPoolView,
} from '@/components/PreampModules/MainModule/larsenMeters.ts';

/**
 * Read-only view of one Larsen input's notch pool.
 *
 * Data path is the meter WebSocket (slots 13-16 = C/D/A/B), never gRPC.
 * Layout matches slot 0 (Moses): values[0..3] = notch frequency in Hz where
 * 0 means the slot is free, values[4..7] = depth in dB, always <= 0.
 */
export function LarsenNotchTable({slot, label, enabled}: {
    slot: number;
    label: string;
    enabled: boolean;
}) {
    const view = useLarsenPoolView(slot);
    const metersOn = useSettingsStore((s) => s.metersEnabled);
    const active = view.notches.filter((n) => n.hz > 0).length;

    let status: string;
    if (!metersOn) status = 'meters off';
    else if (!enabled) status = 'off';
    else if (!view.fresh) status = 'no signal';
    else if (active === 0) status = 'listening';
    else status = `${active}/${LARSEN_NOTCH_COUNT} notched`;

    return (
        <div className={clsx('flex flex-col gap-1 min-w-[10.5rem]', !enabled && 'opacity-50')}>
            <div className="flex items-baseline justify-between gap-2">
                <span className="text-sm font-medium">{label}</span>
                <span className="text-xs opacity-60">{status}</span>
            </div>
            <table className="w-full text-xs tabular-nums">
                <thead>
                    <tr className="text-foreground/50">
                        <th className="w-6 text-left font-normal">#</th>
                        <th className="text-right font-normal">Freq</th>
                        <th className="text-right font-normal">Depth</th>
                    </tr>
                </thead>
                <tbody>
                    {view.notches.map((n, i) => {
                        const free = !(metersOn && enabled && view.fresh && n.hz > 0);
                        return (
                            <tr key={i} className={clsx('border-t border-border/30', free && 'text-foreground/35')}>
                                <td className="py-0.5 text-left">{i + 1}</td>
                                <td className="py-0.5 text-right">{free ? '-' : formatLarsenHz(n.hz)}</td>
                                <td className="py-0.5 text-right">{free ? '-' : `${n.db.toFixed(1)} dB`}</td>
                            </tr>
                        );
                    })}
                </tbody>
            </table>
        </div>
    );
}

export default LarsenNotchTable;
