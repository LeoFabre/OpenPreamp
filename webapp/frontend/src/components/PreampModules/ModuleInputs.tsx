// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import {ParameterKnob} from "@/components/controls/knobs/ParameterKnob.tsx";

// Consolidated per-input send rack: each input track owns ONE multi_send
// processor "sends_<x>" (x = a..d) with params gain_1..gain_8 — the old
// dedicated "<fx>_send_<x>" processors are gone. Gains are sushi linear-dB
// -120..+24 (norm = (dB + 120) / 144, 0 dB = 0.8333333, off = 0.0).
export const INPUTS = ['a', 'b', 'c', 'd'] as const;
export type InputLetter = (typeof INPUTS)[number];

// Slot map (multi_send destinations):
//   1=echo  2=grain  3=roar  4=verb  5=moses (dry path — NOT a send knob)
//   6=fxA loop  7=fxB loop  8=BigKnob filter (punch — flipped against 5)
export const SEND_SLOTS = {
    echo: 1,
    grain: 2,
    roar: 3,
    verb: 4,
    moses: 5,
    fxA: 6,
    fxB: 7,
    punch: 8,
} as const;

export const inputTrackName = (input: InputLetter): string => `input_${input}`;
export const sendsProcName = (input: InputLetter): string => `sends_${input}`;
export const sendGainParam = (slot: number): string => `gain_${slot}`;

interface ModuleInputsProps {
    /** multi_send slot this module is fed from (see SEND_SLOTS). */
    slot: number;
}

const InputKnobTheme = 'sky';

export function ModuleInputs({
                                 slot
                             }: ModuleInputsProps) {
    return (<>
        <div className="flex items-center content-center justify-center space-x-8 mb-2">
            {INPUTS.map((input) => (
                <ParameterKnob
                    key={input}
                    label={`Input ${input.toUpperCase()}`}
                    theme={InputKnobTheme}
                    size={'medium'}
                    trackName={inputTrackName(input)}
                    processorName={sendsProcName(input)}
                    parameterName={sendGainParam(slot)}/>
            ))}
        </div>
    </>);
}
