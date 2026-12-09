// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import {cn} from '@/lib/utils';

/**
 * Text whose box never changes width when it switches between known values.
 *
 * Every option is laid in the same grid cell; only `current` is visible, the rest are
 * `invisible` (they still take space) and hidden from screen readers. The cell is
 * therefore always as wide as the LONGEST option — so a status badge going
 * "Connected" → "Connecting..." does not shove its neighbours sideways.
 */
export function StableLabel({options, current, className}: {
    options: readonly string[];
    current: string;
    className?: string;
}) {
    const all = options.includes(current) ? options : [...options, current];
    return (
        <span className={cn('inline-grid text-left', className)}>
            {all.map((o) => (
                <span
                    key={o}
                    className={cn('col-start-1 row-start-1 whitespace-nowrap', o !== current && 'invisible')}
                    aria-hidden={o !== current}
                >
                    {o}
                </span>
            ))}
        </span>
    );
}
