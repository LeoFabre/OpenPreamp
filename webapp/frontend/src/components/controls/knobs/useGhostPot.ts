// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import * as React from 'react';
import {acquireMeters, getSlotValues, isSlotPublished} from '@/lib/meters';
import {ghostLocation, knownPosition} from '@/lib/ghostPots';
import {useSendTargetsStore} from '@/stores/sendTargetsStore';

/** Enough to place a tick on a 64-unit knob, coarse enough not to re-render on ADC-sized steps. */
const QUANT = 256;

/**
 * Position of the physical pot driving this knob, or null if there is none or it is unknown.
 * Null with no surface connected: the slots are then unclaimed or read -1.
 *
 * Not `isSlotFresh`: the engine republishes a slot only when a pot in it moves, so a pot at rest is
 * legitimately silent. A lost link is signalled by the engine writing -1, not by the silence.
 */
export function useGhostPot(processorName: string, parameterName: string): number | null {
    const [position, setPosition] = React.useState<number | null>(null);
    const sendA = useSendTargetsStore((s) => s.sendA);
    const sendB = useSendTargetsStore((s) => s.sendB);
    const boothInput = useSendTargetsStore((s) => s.boothInput);
    const boothSlot = useSendTargetsStore((s) => s.boothSlot);
    const location = React.useMemo(
        () => ghostLocation(processorName, parameterName, sendA, sendB, boothInput, boothSlot),
        [processorName, parameterName, sendA, sendB, boothInput, boothSlot],
    );
    const slot = location?.slot;
    const offset = location?.offset;

    React.useEffect(() => {
        if (slot === undefined || offset === undefined) return;
        const release = acquireMeters();
        let raf = 0;
        let last: number | null = null;
        const tick = () => {
            raf = requestAnimationFrame(tick);
            const known = isSlotPublished(slot) ? knownPosition(getSlotValues(slot)[offset]) : null;
            const next = known === null ? null : Math.round(known * QUANT) / QUANT;
            if (next !== last) {
                last = next;
                setPosition(next);
            }
        };
        raf = requestAnimationFrame(tick);
        return () => {
            cancelAnimationFrame(raf);
            release();
            setPosition(null);
        };
    }, [slot, offset]);

    return position;
}
