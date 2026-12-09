// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import * as React from 'react';
import {ArcadeButton} from './ArcadeButton.tsx';
import {setParam} from '@/lib/sushi.ts';
import {makeKey, useParamStore} from '@/stores/paramStore.ts';
import {CONTROL_LABEL_CLS} from '@/components/controls/controlLabel.ts';
import {MidiLearnOverlay} from '@/components/PreampModules/MidiModule/MidiLearnOverlay.tsx';

type ArcadeColor = React.ComponentProps<typeof ArcadeButton>['color'];

/**
 * ArcadeButton bound to a boolean sushi parameter.
 *  - momentary: 1 while held, 0 on release (trigger-style plugin params)
 *  - latch: press toggles 0/1; the plunger stays sunk while engaged
 * `labelEngaged` swaps the plunger label while the param is on (two-state
 * selectors like HP/LP). `caption` puts a knob-style label above the button.
 */
export function ParameterArcadeButton({
                                          label,
                                          labelEngaged,
                                          caption,
                                          color = 'violet',
                                          className,
                                          trackName,
                                          processorName,
                                          parameterName,
                                          mode = 'latch',
                                          onPressStart,
                                          onPressEnd,
                                      }: {
    label: React.ReactNode;
    labelEngaged?: React.ReactNode;
    caption?: string;
    color?: ArcadeColor;
    className?: string;
    trackName: string;
    processorName: string;
    parameterName: string;
    mode?: 'latch' | 'momentary';
    /** Optional hooks fired alongside the param write (e.g. tap-tempo timing). */
    onPressStart?: () => void;
    onPressEnd?: () => void;
}) {
    const key = makeKey(trackName, processorName, parameterName);
    const v01 = useParamStore(s => s.values[key]?.v01);
    const engaged = (v01 ?? 0) >= 0.5;

    const button = mode === 'momentary' ? (
        <ArcadeButton
            label={label}
            color={color}
            className={className}
            onPressStart={() => { setParam(trackName, processorName, parameterName, 1); onPressStart?.(); }}
            onPressEnd={() => { setParam(trackName, processorName, parameterName, 0); onPressEnd?.(); }}
        />
    ) : (
        <ArcadeButton
            label={engaged && labelEngaged !== undefined ? labelEngaged : label}
            color={color}
            className={className}
            active={engaged}
            onPressStart={() => setParam(trackName, processorName, parameterName, engaged ? 0 : 1)}
        />
    );

    const overlay = <MidiLearnOverlay processorName={processorName} parameterName={parameterName}/>;
    if (!caption) return <span className="relative inline-flex">{button}{overlay}</span>;
    return (
        <div className="relative flex flex-col gap-1 justify-center items-center text-xs select-none">
            <span className={`${CONTROL_LABEL_CLS} text-center`}>{caption}</span>
            {button}
            {overlay}
        </div>
    );
}
