// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import {Section, EchoKnob} from './EchoShared.tsx';

// Rarely-touched echo controls, surfaced in the Settings modal: what the new Dubwize Echo face
// puts on its LCD pages (filter resonances, mod wave) plus tape bias and the effects routing.
// Routing and Wave are stepped enums; their named labels (Feedback/Wet/Input, Sine/Triangle)
// come from the bridge `formatted` string.
export function EchoSettingsContents() {
    return (
        <div className="h-full overflow-y-auto p-4">
            <div className="flex flex-col xl:flex-row justify-center items-start gap-4">
                <Section label="Filter">
                    <div className="flex flex-row items-center gap-3">
                        <EchoKnob label={'Low Cut Res'} parameterName={'LowCut Res'}/>
                        <EchoKnob label={'High Cut Res'} parameterName={'HighCut Res'}/>
                    </div>
                </Section>

                <Section label="Tape">
                    <EchoKnob label={'Bias'} parameterName={'Tape Bias'}/>
                </Section>

                <Section label="Modulation">
                    <EchoKnob label={'Wave'} parameterName={'Mod Wave'} steps={2}/>
                </Section>

                <Section label="Routing">
                    <EchoKnob label={'Routing'} parameterName={'Effects Routing'} steps={3}/>
                </Section>
            </div>
        </div>
    );
}
