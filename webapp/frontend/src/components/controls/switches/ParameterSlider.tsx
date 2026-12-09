// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import * as React from 'react';
import clsx from 'clsx';
import { Slider } from '@/components/ui/slider.tsx';
import { useParameterControl } from '@/hooks/useParameterControl.ts';
import { makeKey, useParamStore } from '@/stores/paramStore.ts';
import {CONTROL_LABEL_CLS} from '@/components/controls/controlLabel.ts';
import {MidiLearnOverlay} from '@/components/PreampModules/MidiModule/MidiLearnOverlay.tsx';

type ParameterSliderProps = {
    label: string;
    trackName: string;
    processorName: string;
    parameterName: string;

    defaultValue01?: number;
    valueExternal01?: number;

    sendUpdates?: boolean;
    logChange?: boolean;

    className?: string;
    labelClassName?: string;
    valueClassName?: string;
    min?: number;
    max?: number;
    step?: number;
    orientation?: 'horizontal' | 'vertical';
    showValue?: boolean;
};

export function ParameterSlider({
                                    label,
                                    trackName,
                                    processorName,
                                    parameterName,
                                    defaultValue01 = 0,
                                    valueExternal01,
                                    sendUpdates = true,
                                    logChange = false,
                                    className,
                                    labelClassName,
                                    valueClassName,
                                    min = 0,
                                    max = 1,
                                    step = 0.001,
                                    orientation = 'horizontal',
                                    showValue = true,
                                }: ParameterSliderProps) {
    // --- lecture store (nouveau) pour v01 + formatted + unit
    const key = makeKey(trackName, processorName, parameterName);
    const entry = useParamStore(s => s.values[key]);

    // v01 externe: priorité à la prop, puis store, sinon default
    const external01 = typeof valueExternal01 === 'number'
        ? valueExternal01
        : (typeof entry?.v01 === 'number' ? entry.v01 : undefined);

    const { valueRaw, setValueRaw } = useParameterControl({
        trackName,
        processorName,
        parameterName,
        valueDefault: defaultValue01,
        sendUpdates,
        logChange,
        externalValue: external01,
    });

    const id = React.useId();
    const value01 = typeof valueRaw === 'number' ? valueRaw : (external01 ?? defaultValue01);

    const onValueChange = (vals: number[]) => {
        const v = vals[0] ?? 0;
        const clamped = Math.min(1, Math.max(0, v)); // clamp 0..1
        setValueRaw(clamped);
    };

    // Affichage de la valeur: formatted (+ unit si absente), sinon fallback
    const formatted = typeof entry?.formatted === 'string' ? entry.formatted : '';
    const unit = typeof entry?.unit === 'string' ? entry.unit : '';

    const hasUnitAlready =
        formatted.toLowerCase().includes(unit.toLowerCase()) ||
        /(%|db|hz)\s*$/.test(formatted.toLowerCase());

    const displayValue =
        formatted
            ? (unit && !hasUnitAlready ? `${formatted} ${unit}` : formatted)
            : value01.toFixed(2); // fallback si pas encore hydraté

    return (
        <div
            className={clsx(
                'relative flex items-center gap-3',
                orientation === 'vertical' ? 'flex-col' : 'flex-row',
                className,
            )}
        >
            <label
                htmlFor={id}
                className={clsx(CONTROL_LABEL_CLS, 'select-none', labelClassName)}
            >
                {label}
            </label>

            <div className={clsx(orientation === 'vertical' ? 'h-40' : 'w-40', 'flex items-center')}>
                <Slider
                    id={id}
                    orientation={orientation}
                    min={min}
                    max={max}
                    step={step}
                    value={[value01]}
                    onValueChange={onValueChange}
                    className={clsx(orientation === 'vertical' ? 'h-40' : 'w-full')}
                />
            </div>

            {showValue && (
                <span className={clsx('text-xs tabular-nums w-16 text-right', valueClassName)}>
          {displayValue}
        </span>
            )}
            <MidiLearnOverlay processorName={processorName} parameterName={parameterName}/>
        </div>
    );
}
