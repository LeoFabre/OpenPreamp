// SPDX-License-Identifier: PolyForm-Shield-1.0.0
'use client';
import * as React from 'react';
import {KnobBase} from './KnobBase.tsx';
import {makeKey, useParamStore} from '@/stores/paramStore.ts';

type KnobBaseProps = React.ComponentProps<typeof KnobBase>;
type KnobPercentageProps = Pick<
    KnobBaseProps,
    'theme' | 'label' | 'axis' | 'size' | 'trackName' | 'processorName' | 'parameterName'
> & {
    onValueChange?: (newValue: number) => void;
    /** Number of discrete positions (enum params): the knob snaps to 1/(steps-1). */
    steps?: number;
    /**
     * Render the value client-side instead of using the backend's `formatted`
     * string. Needed when a param's domain is not statically denormalizable —
     * e.g. a frequency whose Hz law depends on other live params.
     */
    formatValue?: (v01: number) => string;
};

export function ParameterKnob({
                                   onValueChange,
                                   size = 'medium',
                                   trackName,
                                   processorName,
                                   parameterName,
                                   steps,
                                   formatValue,
                                   ...props
                               }: KnobPercentageProps) {
    const key = makeKey(trackName, processorName, parameterName);
    const entry = useParamStore(s => s.values[key]);
    const valueDefault = typeof entry?.default01 === 'number' ? entry.default01 : fallbackDefault;
    const valueExternal = typeof entry?.v01 === 'number' ? entry.v01 : valueDefault;

    const stepped = typeof steps === 'number' && steps > 1;
    const stepSize = stepped ? 1 / (steps - 1) : 0.01;
    const stepFn = (): number => stepSize;
    const stepLargerFn = (): number => (stepped ? stepSize : 0.1);
    const snapFn = stepped
        ? (v: number): number => Math.round(v * (steps - 1)) / (steps - 1)
        : undefined;

    const valueRawDisplayFn = (v: number): string => {
        if (formatValue) return formatValue(v);

        const fmt = typeof entry?.formatted === 'string' ? entry.formatted : '';
        const unit = typeof entry?.unit === 'string' ? entry.unit : '';

        if (!fmt) return '';
        if (!unit) return normalizeHz(fmt);

        // évite de dupliquer l’unité si le backend la met déjà dans 'formatted'
        const hasUnitAlready =
            fmt.toLowerCase().includes(unit.toLowerCase()) ||
            // quelques heuristiques courantes (%, dB, Hz)
            /(%|db|hz)\s*$/.test(fmt.toLowerCase());

        return normalizeHz(hasUnitAlready ? fmt : `${fmt} ${unit}`);
    };


    return (
        <KnobBase
            logChange={false}
            sendUpdates={true}
            valueDefault={valueDefault}
            valueMin={valueMin}
            valueMax={valueMax}
            stepFn={stepFn}
            stepLargerFn={stepLargerFn}
            valueRawRoundFn={valueRawRoundFn}
            valueRawDisplayFn={valueRawDisplayFn}
            snapFn={snapFn}
            onValueChange={onValueChange}
            size={size}
            trackName={trackName}
            processorName={processorName}
            parameterName={parameterName}
            valueExternal={valueExternal}
            {...props}
        />
    );
}

/**
 * The bridge formats frequencies per param, so the same range read "1000 Hz" on the
 * reverb and "1.12 kHz" on Moses. Re-state any plain "<n> Hz" of 1 kHz and up as
 * kHz with 3 significant figures (1 kHz, 1.12 kHz, 20.5 kHz) — the Moses rule.
 */
function normalizeHz(s: string): string {
    const m = /^\s*(-?\d+(?:\.\d+)?)\s*Hz\s*$/i.exec(s);
    if (!m) return s;
    const hz = Number(m[1]);
    if (!(Math.abs(hz) >= 1000)) return s;
    return `${Number((hz / 1000).toPrecision(3))} kHz`;
}

const valueMin = 0;
const valueMax = 1;
const fallbackDefault = 0.5;
const valueRawRoundFn = Math.round;
