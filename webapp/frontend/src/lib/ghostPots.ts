// SPDX-License-Identifier: PolyForm-Shield-1.0.0
/**
 * Ghost needle: where the physical pot of a knob really is, when that differs from the parameter.
 *
 * The engine publishes the 65 pot positions on meter slots 17-25 (8 values per slot, in pot order,
 * 0..1 after invert, -1 = unknown). This table says which knob each pot drives: same order and same
 * targets as `native-preamp/surface/SurfaceMap.h`, which `tools/regression/check_ghost_pots.py`
 * checks against the bridge's graph. Pure on purpose: no React, no store, testable under plain node.
 */

const FIRST_SLOT = 17;
const VALUES_PER_SLOT = 8;

/** Under this gap the takeover has snapped back to 1:1 (its ε), so there is nothing to show. */
export const GHOST_MIN_GAP = 0.02;

type PotTarget = readonly [processorName: string, parameterName: string];

const input = (strip: string, sends: string): PotTarget[] => [
    [strip, 'Gain'], [strip, 'EQ High'], [strip, 'EQ Mid'], [strip, 'EQ Low'],
    [sends, 'gain_6'], [sends, 'gain_7'],
];
const fxReturn = (strip: string): PotTarget[] => [
    [strip, 'Gain'], [strip, 'HP Freq'], [strip, 'LP Freq'],
];
const mosesBand = (n: number): PotTarget[] =>
    ['Release', 'Attack', 'Ratio', 'Threshold', 'Makeup'].map(
        (p): PotTarget => ['Moses', `Band ${n} ${p}`],
    );
const EQ_BANDS = ['31 Hz', '40 Hz', '50 Hz', '63 Hz', '80 Hz', '125 Hz', '250 Hz', '500 Hz',
    '1 kHz', '2 kHz', '4 kHz', '8 kHz', '16 kHz'];

/** Index = pot index on the wire. */
export const GHOST_POTS: readonly PotTarget[] = [
    ...input('input_strip', 'sends_a'),
    ...input('input_strip_b', 'sends_b'),
    ...input('input_strip_c', 'sends_c'),
    ...input('input_strip_d', 'sends_d'),
    ...fxReturn('fxA_strip'),
    ...fxReturn('fxB_strip'),
    ...EQ_BANDS.map((b): PotTarget => ['master_eq', b]),
    ...mosesBand(1), ...mosesBand(2), ...mosesBand(3), ...mosesBand(4),
    ['master_out', 'Gain'],
    ['booth_out', 'Gain'],
];

const potByKnob = new Map<string, number>(
    GHOST_POTS.map(([proc, param], i): [string, number] => [`${proc}\0${param}`, i]),
);

const SENDS_PROCS = ['sends_a', 'sends_b', 'sends_c', 'sends_d'];
const POTS_PER_INPUT = 6;
const SEND_A_POT = 4;
const SEND_B_POT = 5;
const BOOTH_POT = 64;

/**
 * Pot index driving this knob. GHOST_POTS is the faceplate as printed (send pots on gain_6 / gain_7);
 * the device settings can re-point the Send A / Send B pots of every input at another send slot
 * (SurfaceMap.h resolveTargets), so the sends are resolved from those two slots instead.
 */
export function potIndex(
    processorName: string,
    parameterName: string,
    sendA = 6,
    sendB = 7,
    boothInput = 0,
    boothSlot = 3,
): number | null {
    // Same rules as the engine: both send pots on one slot -> Send B keeps a default; a Booth target
    // on a slot the send pots own -> the Booth pot stays on the booth level.
    const b = sendB === sendA ? (sendA === 7 ? 6 : 7) : sendB;
    const boothOnSend = boothInput >= 1 && boothInput <= 4 && boothSlot !== sendA && boothSlot !== b;
    const input = SENDS_PROCS.indexOf(processorName);
    if (input >= 0) {
        if (parameterName === `gain_${sendA}`) return input * POTS_PER_INPUT + SEND_A_POT;
        if (parameterName === `gain_${b}`) return input * POTS_PER_INPUT + SEND_B_POT;
        if (boothOnSend && input === boothInput - 1 && parameterName === `gain_${boothSlot}`) return BOOTH_POT;
        return null;
    }
    const i = potByKnob.get(`${processorName}\0${parameterName}`) ?? null;
    return i === BOOTH_POT && boothOnSend ? null : i;
}

/** Where a knob's pot is published, or null if no pot drives this knob. */
export function ghostLocation(
    processorName: string,
    parameterName: string,
    sendA = 6,
    sendB = 7,
    boothInput = 0,
    boothSlot = 3,
): {slot: number; offset: number} | null {
    const i = potIndex(processorName, parameterName, sendA, sendB, boothInput, boothSlot);
    if (i === null) return null;
    return {slot: FIRST_SLOT + Math.floor(i / VALUES_PER_SLOT), offset: i % VALUES_PER_SLOT};
}

/** The published position if it means something, else null (-1, NaN, out of range). */
export function knownPosition(raw: number): number | null {
    return Number.isFinite(raw) && raw >= 0 && raw <= 1 ? raw : null;
}

/** What to draw: the position, or null when pot and value agree. */
export function ghostToShow(position: number | null, value01: number): number | null {
    if (position === null) return null;
    return Math.abs(position - value01) < GHOST_MIN_GAP ? null : position;
}
