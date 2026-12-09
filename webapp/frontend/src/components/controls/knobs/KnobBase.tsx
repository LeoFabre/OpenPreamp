// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import clsx from 'clsx';
import {useId, useRef} from 'react';
import {
    KnobHeadless,
    KnobHeadlessLabel,
    KnobHeadlessOutput,
    useKnobKeyboardControls,
} from 'react-knob-headless';
import {mapFrom01Linear, mapTo01Linear} from '@dsp-ts/math';
import {KnobBaseThumb} from './KnobBaseThumb.tsx';
import {useGhostPot} from './useGhostPot.ts';
import {ghostToShow} from '@/lib/ghostPots';
import {useParameterControl} from '@/hooks/useParameterControl.ts';
import {CONTROL_LABEL_CLS} from '@/components/controls/controlLabel.ts';
import {MidiLearnOverlay} from '@/components/PreampModules/MidiModule/MidiLearnOverlay.tsx';

type KnobHeadlessProps = React.ComponentProps<typeof KnobHeadless>;
type KnobBaseThumbProps = React.ComponentProps<typeof KnobBaseThumb>;
type KnobBaseProps = Pick<
    KnobHeadlessProps,
    | 'valueMin'
    | 'valueMax'
    | 'valueRawRoundFn'
    | 'valueRawDisplayFn'
    | 'axis'
    | 'mapTo01'
    | 'mapFrom01'
> &
    Pick<KnobBaseThumbProps, 'theme'> & {
    readonly label: string;
    readonly valueDefault: number;
    readonly stepFn: (valueRaw: number) => number;
    readonly stepLargerFn: (valueRaw: number) => number;
};

export function KnobBase({
                             theme,
                             label,
                             valueDefault,
                             valueMin,
                             valueMax,
                             valueRawRoundFn,
                             valueRawDisplayFn,
                             axis,
                             stepFn,
                             stepLargerFn,
                             mapTo01 = mapTo01Linear,
                             mapFrom01 = mapFrom01Linear,
                             onValueChange,
                             size = 'medium',
                             trackName,
                             processorName,
                             parameterName,
                             logChange,
                             sendUpdates,
                             valueExternal,
                             snapFn,
                         }: KnobBaseProps & {
    onValueChange?: (value: number) => void;
    size?: 'small' | 'medium' | 'large' | 'xlarge';
    trackName: string;
    processorName: string;
    parameterName: string;
    logChange: boolean;
    sendUpdates: boolean;
    valueExternal?: number;
    /** Quantize dragged values (stepped/enum parameters). */
    snapFn?: (valueRaw: number) => number;
}) {
    const knobId = useId();
    const labelId = useId();

    const {valueRaw, setValueRaw, onPointerDown, onPointerUp} = useParameterControl({
        trackName,
        processorName,
        parameterName,
        valueDefault,
        sendUpdates,
        logChange,
        externalValue: valueExternal,
    });

    const value01 = mapTo01(valueRaw, valueMin, valueMax);
    const ghost01 = ghostToShow(useGhostPot(processorName, parameterName), value01);
    const step = stepFn(valueRaw);
    const stepLarger = stepLargerFn(valueRaw);

    // Base drag sensitivity (px → normalized value units, per-pixel).
    // 0.006 ≈ full range in ~167 px which feels natural for a medium knob.
    const BASE_DRAG_SENSITIVITY = 0.006;

    const handleValueChange = (newValueRaw: number): void => {
        const v = snapFn ? snapFn(newValueRaw) : newValueRaw;
        setValueRaw(v);
        if (onValueChange) onValueChange(v);
    };

    // Double-click resets to the default value (Ableton-style)
    const handleDoubleClick = (): void => {
        handleValueChange(valueDefault);
    };

    const keyboardControlHandlers = useKnobKeyboardControls({
        valueRaw,
        valueMin,
        valueMax,
        step,
        stepLarger,
        onValueRawChange: handleValueChange,
    });

    // --- Distance-based drag with Shift=fine (Ableton-style) ---
    // We track a "drag baseline" so toggling Shift mid-drag never jumps.
    // On each pointermove we compute:
    //   rawDelta = (movement - baseMovement) * sensitivity(shiftKey)
    //   newValue  = clamp(baseValue + rawDelta * range, min, max)
    // When Shift state changes we rebase: baseValue = currentValue, baseMovement = movement.
    const dragBaseRef = useRef<{
        baseValue: number;
        baseMovement: number; // cumulative movement[1] at last rebase
        lastShift: boolean;
    } | null>(null);

    const handlePointerDown = (e: React.PointerEvent<HTMLDivElement>): void => {
        onPointerDown();
        dragBaseRef.current = {
            baseValue: valueRaw,
            baseMovement: 0,
            lastShift: e.shiftKey,
        };
        (e.currentTarget as HTMLElement).setPointerCapture(e.pointerId);
    };

    const handlePointerMove = (e: React.PointerEvent<HTMLDivElement>): void => {
        if (!dragBaseRef.current) return;
        if (!(e.currentTarget as HTMLElement).hasPointerCapture(e.pointerId)) return;

        // movementY is frame-to-frame delta from the raw PointerEvent — we accumulate it
        // into our own cumulative movement to stay distance-based.
        // NOTE: we accumulate because PointerEvent.movementY is per-frame (like delta), but
        // summing it gives us total distance independent of speed. Alternatively we could
        // use clientY relative to a captured start, but accumulation + rebase works cleanly
        // for the Shift-toggle case.
        const base = dragBaseRef.current;

        // Accumulate distance (up = negative movementY = increase value)
        base.baseMovement += e.movementY;

        const sensitivity = e.shiftKey
            ? BASE_DRAG_SENSITIVITY * 0.5
            : BASE_DRAG_SENSITIVITY;

        const range = valueMax - valueMin;
        const newValue = Math.max(
            valueMin,
            Math.min(valueMax, base.baseValue + -base.baseMovement * sensitivity * range),
        );

        // Rebase when Shift state changes to prevent value jump on next frame.
        // We do this AFTER computing the new value so the rebase snaps to the
        // already-computed position (no visible jump).
        if (e.shiftKey !== base.lastShift) {
            base.baseValue = newValue;
            base.baseMovement = 0;
            base.lastShift = e.shiftKey;
        }

        handleValueChange(newValue);
    };

    const handlePointerUp = (_e: React.PointerEvent<HTMLDivElement>): void => {
        onPointerUp();
        dragBaseRef.current = null;
    };

    const sizeClasses = {
        small: 'w-8 h-8 md:w-10 md:h-10',
        medium: 'w-10 h-10 md:w-12 md:h-12',
        large: 'w-14 h-14 md:w-18 md:h-18',
        xlarge: 'w-20 h-20 md:w-24 md:h-24',
    } as const;

    return (
        <div
            onDoubleClick={handleDoubleClick}
            className={clsx(
                'relative flex flex-col gap-0.5 justify-center items-center text-xs select-none',
                'outline-none focus-within:outline-1 focus-within:outline-offset-4 focus-within:outline-stone-300',
            )}
        >
            {/* Shared control caption style (see controlLabel.ts); the value readout
                below keeps the smaller text-xs. */}
            <KnobHeadlessLabel id={labelId} className={clsx(CONTROL_LABEL_CLS, 'text-center pb-1')}>
                {label}
            </KnobHeadlessLabel>
            <KnobHeadless
                id={knobId}
                aria-labelledby={labelId}
                className={clsx(
                    'relative outline-none',
                    sizeClasses[size],
                )}
                valueMin={valueMin}
                valueMax={valueMax}
                valueRaw={valueRaw}
                valueRawRoundFn={valueRawRoundFn}
                valueRawDisplayFn={valueRawDisplayFn}
                dragSensitivity={0}
                axis={axis}
                mapTo01={mapTo01}
                mapFrom01={mapFrom01}
                onValueRawChange={handleValueChange}
                onPointerDown={handlePointerDown}
                onPointerMove={handlePointerMove}
                onPointerUp={handlePointerUp}
                {...keyboardControlHandlers}
            >
                <KnobBaseThumb theme={theme} value01={value01} ghost01={ghost01}/>
            </KnobHeadless>
            {/* A value readout must never wrap: in a narrow column a two-line readout
                (e.g. Moses' "1.12 kHz") grows the knob's box and collides with whatever
                sits below it. It has room to overhang instead — knobs are centred. Tabular
                figures keep the digits from shuffling sideways while the knob turns. */}
            <KnobHeadlessOutput htmlFor={knobId} className="whitespace-nowrap tabular-nums">
                {valueRawDisplayFn(valueRaw)}
            </KnobHeadlessOutput>
            <MidiLearnOverlay processorName={processorName} parameterName={parameterName}/>
        </div>
    );
}