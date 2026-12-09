// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// "Noise gate" tab of the Main Module settings (story 2.4): one column per input A-D, each with
// its enable and the five settings. The gate sits BEFORE the input's strip, so its threshold reads
// the raw input and does not move with the gain knob. A/B are stereo-linked (one detector on both
// sides). Off by default.
import {ParameterKnob} from '@/components/controls/knobs/ParameterKnob.tsx';
import {GateButton} from '@/components/PreampModules/MainModule/GateButton.tsx';
import {type GateInput, gateProcName} from '@/components/PreampModules/MainModule/gateShared.ts';

const INPUTS: {input: GateInput; label: string}[] = [
    {input: 'a', label: 'Input A'}, {input: 'b', label: 'Input B'},
    {input: 'c', label: 'Input C'}, {input: 'd', label: 'Input D'},
];

function GateColumn({input, label}: {input: GateInput; label: string}) {
    const track = `input_${input}`;
    const knob = (name: string, size: 'small' | 'medium' = 'small') => (
        <ParameterKnob label={name} theme="stone" size={size} trackName={track} processorName={gateProcName(input)} parameterName={name}/>
    );
    return (
        <div className="flex flex-col items-center gap-3 rounded-lg border border-white/5 bg-white/[0.02] px-2 py-3 min-w-0">
            <span className="text-xs uppercase tracking-wide text-muted-foreground">{label}</span>
            <GateButton trackName={track} input={input}/>
            {knob('Threshold', 'medium')}
            {knob('Range')}
            <div className="flex gap-2">{knob('Attack')}{knob('Hold')}</div>
            {knob('Release')}
        </div>
    );
}

export function GateSettings() {
    return (
        <div className="flex flex-col gap-3 px-1">
            <p className="text-xs text-muted-foreground">
                Silences an input between phrases. The gate opens above the threshold and closes once the
                level has stayed 4 dB under it for the hold time; range is how far it turns the input down
                when closed. It reads the input before its gain knob. Stereo inputs open on either side.
            </p>
            <div className="grid grid-cols-2 gap-2 md:grid-cols-4">
                {INPUTS.map((i) => <GateColumn key={i.input} {...i}/>)}
            </div>
        </div>
    );
}
