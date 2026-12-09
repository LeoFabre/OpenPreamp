// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import {ParameterKnob} from '@/components/controls/knobs/ParameterKnob.tsx';
import {GainLevelLed} from '@/components/controls/GainLevelLed.tsx';
import {ControlColumn, ControlRow} from '@/components/PreampModules/MainModule/controlGrid.tsx';
import {
    type InputLetter,
    SEND_SLOTS,
    sendGainParam,
    sendsProcName,
} from '@/components/PreampModules/ModuleInputs.tsx';
import {
    METER_SLOT_INPUT_A, METER_SLOT_INPUT_B, METER_SLOT_INPUT_C, METER_SLOT_INPUT_D,
} from '@/lib/meters';

interface InputControlsProps {
    trackName: string;
    label: string;
}

// NXStrip instance per input track: input_a -> "input_strip", input_b -> "input_strip_b", ...
function stripProcName(trackName: string): string {
    const suffix = trackName.replace(/^input/, '');
    return suffix === '_a' ? 'input_strip' : `input_strip${suffix}`;
}

const GATE_INDEX: Record<InputLetter, number> = {a: 0, b: 1, c: 2, d: 3};

const INPUT_METER_SLOT: Record<InputLetter, number> = {
    a: METER_SLOT_INPUT_A, b: METER_SLOT_INPUT_B,
    c: METER_SLOT_INPUT_C, d: METER_SLOT_INPUT_D,
};

// Send knobs on the consolidated per-input multi_send ("sends_<x>",
// gain_1..gain_8). Only the physical FX loop sends live here — the internal
// FX sends (echo/grain/roar/verb) have their own input knobs on each module,
// and slots 5/8 (moses dry / BigKnob punch) are flipped by the punch switch.
const SEND_KNOBS: {label: string; slot: number}[] = [
    {label: 'FX A', slot: SEND_SLOTS.fxA},
    {label: 'FX B', slot: SEND_SLOTS.fxB},
];

function InputControls({trackName, label}: InputControlsProps): JSX.Element {
    const stripName = stripProcName(trackName);
    const input = trackName.replace(/^input_/, '') as InputLetter;
    // 6 knobs laid into the shared control grid (rows 0..5): Gain on the medium
    // row 0, EQ trio on rows 1-3, the two FX-loop sends on rows 4-5. Spacing is
    // uniform (no special EQ/sends break) so the column aligns row-for-row with
    // the FX Returns column.
    return (
        <ControlColumn>
            <ControlRow rowIndex={0}>
                <div className="relative">
                    <ParameterKnob
                        label={label}
                        theme="sky"
                        size={'medium'}
                        trackName={trackName}
                        processorName={stripName}
                        parameterName={'Gain'}
                    />
                    <GainLevelLed
                        slot={INPUT_METER_SLOT[input]}
                        gate={GATE_INDEX[input]}
                        title={`${label} level (violet: noise gate closed)`}
                        className="absolute bottom-0 right-0"
                    />
                </div>
            </ControlRow>
            <ControlRow rowIndex={1}>
                <ParameterKnob
                    label="High"
                    theme="stone"
                    size={'small'}
                    trackName={trackName}
                    processorName={stripName}
                    parameterName={'EQ High'}/>
            </ControlRow>
            <ControlRow rowIndex={2}>
                <ParameterKnob
                    label="Mid"
                    theme="stone"
                    size={'small'}
                    trackName={trackName}
                    processorName={stripName}
                    parameterName={'EQ Mid'}/>
            </ControlRow>
            <ControlRow rowIndex={3}>
                <ParameterKnob
                    label="Low"
                    theme="stone"
                    size={'small'}
                    trackName={trackName}
                    processorName={stripName}
                    parameterName={'EQ Low'}/>
            </ControlRow>
            {SEND_KNOBS.map(({label: sendLabel, slot}, i) => (
                <ControlRow key={slot} rowIndex={4 + i}>
                    <ParameterKnob
                        label={sendLabel}
                        theme="sky"
                        size={'small'}
                        trackName={trackName}
                        processorName={sendsProcName(input)}
                        parameterName={sendGainParam(slot)}
                    />
                </ControlRow>
            ))}
        </ControlColumn>
    );
}

export default InputControls;
