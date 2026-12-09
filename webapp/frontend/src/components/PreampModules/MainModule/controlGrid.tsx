// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import * as React from 'react';
import clsx from 'clsx';

// Shared row-height schedule for the Main-module control grid so the input
// columns (Input A…D) and the FX returns column line up knob-for-knob
// horizontally. Both column types render their 6 knobs into these fixed-height,
// vertically-centered cells, so a small knob sitting on a "Gain" row (e.g. the
// input EQ Low on row 3, opposite FX A Gain) stays aligned with its neighbours.
//
// Rows 0 and 3 host the medium "Gain" knobs (taller); rows 1/2/4/5 are small.
const CONTROL_ROW_H = [
    'h-[4.75rem] md:h-[5.25rem]', // row 0 — Gain (medium)
    'h-[4.25rem] md:h-[4.75rem]', // row 1 — small
    'h-[4.25rem] md:h-[4.75rem]', // row 2 — small
    'h-[4.75rem] md:h-[5.25rem]', // row 3 — Gain (medium)
    'h-[4.25rem] md:h-[4.75rem]', // row 4 — small
    'h-[4.25rem] md:h-[4.75rem]', // row 5 — small
    'h-6',                        // row 6 — the inputs' noise-gate button (story 2.4); FX returns have none
] as const;

interface ControlRowProps {
    rowIndex: number;
    children: React.ReactNode;
}

// One cell of the shared control grid: fixed height (per the schedule above)
// with its knob centred, so every column's rows share a common baseline.
export function ControlRow({rowIndex, children}: ControlRowProps): JSX.Element {
    return (
        <div className={clsx('flex items-center justify-center', CONTROL_ROW_H[rowIndex])}>
            {children}
        </div>
    );
}

// Shared column shell: the gap-3 stack of ControlRow cells. Inputs and FX
// returns both use this so they are structurally identical and therefore align
// top-to-bottom. No header row — the column identity rides the Gain knob label
// (Input A…D / FX A / FX B), mirroring the physical faceplate.
export function ControlColumn({children}: {children: React.ReactNode}): JSX.Element {
    return (
        <div className={'flex items-center flex-col'}>
            <div className="flex flex-col items-center justify-center rounded-lg gap-3">
                {children}
            </div>
        </div>
    );
}
