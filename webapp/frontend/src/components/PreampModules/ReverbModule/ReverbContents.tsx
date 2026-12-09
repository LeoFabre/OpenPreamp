// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import {ModuleInputs, SEND_SLOTS} from "@/components/PreampModules/ModuleInputs.tsx";
import {Separator} from "@/components/ui/separator.tsx";
import {ParameterKnob} from "@/components/controls/knobs/ParameterKnob.tsx";
import {ParameterSwitch} from "@/components/controls/switches/ParameterToggleSwitch.tsx";
import {KnobCell, Section} from "@/components/PreampModules/EchoModule/EchoShared.tsx";

export const REVERB_TRACK_NAME = "reverb";
export const REVERB_PROC_NAME = "reverb_processor"; // Freeverb (lowercase param ids)
export const REVERB_IN_STRIP_PROC_NAME = "verb_in_strip"; // NXStrip: HP/LP before the verb
export const REVERB_OUT_STRIP_PROC_NAME = "verb_out_strip"; // NXStrip: LP + output gain
export const REVERB_LFO_PROC_NAME = "reverb_lfo"; // LFO-swept bell after Freeverb (dsp/LfoBell.hpp)

function VerbKnob({label, proc, param, theme = 'stone'}: {label: string; proc: string; param: string; theme?: 'stone' | 'green'}) {
    return (
        <KnobCell>
            <ParameterKnob
                trackName={REVERB_TRACK_NAME}
                label={label}
                theme={theme}
                processorName={proc}
                parameterName={param}
                size={'small'}
            />
        </KnobCell>
    );
}

// Regions in signal order: Low Cut → Reverb (predelay, room) → LFO Filter → High Cut → Level.
// Every knob sits in a fixed-width cell and the loose ones in a bare Section, so all of them share
// one baseline and one spacing.
export function ReverbContents() {
    return (
        <div className={"flex flex-col lg:flex-row"}>
            <ModuleInputs slot={SEND_SLOTS.verb}/>
            <div className="w-full flex lg:my-0 lg:hidden px-6">
                <Separator orientation="horizontal"/>
            </div>
            <div className="hidden lg:flex lg:mx-8">
                <Separator orientation={"vertical"}/>
            </div>
            <div className="flex flex-row flex-wrap min-w-0 w-full justify-center items-start gap-x-2 gap-y-3">
                <Section label="Input" bare>
                    <VerbKnob label={'Low Cut'} proc={REVERB_IN_STRIP_PROC_NAME} param={'HP Freq'}/>
                </Section>
                <Section label="Reverb">
                    <div className="flex flex-row flex-nowrap items-center">
                        <VerbKnob label={'Predelay'} proc={REVERB_PROC_NAME} param={'predelay'}/>
                        <VerbKnob label={'Room Size'} proc={REVERB_PROC_NAME} param={'room_size'}/>
                        <VerbKnob label={'Damping'} proc={REVERB_PROC_NAME} param={'damp'}/>
                        <VerbKnob label={'Width'} proc={REVERB_PROC_NAME} param={'width'}/>
                    </div>
                </Section>
                <Section label="LFO Filter">
                    <div className="flex flex-row flex-wrap justify-center items-center">
                        <ParameterSwitch
                            label={'On'}
                            trackName={REVERB_TRACK_NAME}
                            processorName={REVERB_LFO_PROC_NAME}
                            parameterName={'Enabled'}
                            isVertical
                        />
                        <VerbKnob label={'Freq'} proc={REVERB_LFO_PROC_NAME} param={'Freq'}/>
                        <VerbKnob label={'Res'} proc={REVERB_LFO_PROC_NAME} param={'Res'}/>
                        <VerbKnob label={'Gain'} proc={REVERB_LFO_PROC_NAME} param={'Gain'}/>
                        <VerbKnob label={'Depth'} proc={REVERB_LFO_PROC_NAME} param={'Depth'}/>
                        <VerbKnob label={'Rate'} proc={REVERB_LFO_PROC_NAME} param={'Rate'}/>
                    </div>
                </Section>
                <Section label="Output" bare>
                    <div className="flex flex-row flex-nowrap items-center">
                        <VerbKnob label={'High Cut'} proc={REVERB_OUT_STRIP_PROC_NAME} param={'LP Freq'}/>
                        <VerbKnob label={'Level'} proc={REVERB_OUT_STRIP_PROC_NAME} param={'Gain'} theme={'green'}/>
                    </div>
                </Section>
            </div>
        </div>
    )
}
