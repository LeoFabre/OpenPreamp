// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import {ModuleInputs, SEND_SLOTS} from "@/components/PreampModules/ModuleInputs.tsx";
import {Separator} from "@/components/ui/separator.tsx";
import {ParameterKnob} from "@/components/controls/knobs/ParameterKnob.tsx";
import {KnobCell, Section} from "@/components/PreampModules/EchoModule/EchoShared.tsx";

export const SUBROAR_TRACK_NAME = "subroar";
export const SUBROAR_VERB_SEND_PROC_NAME = "roar_verb_send"; // sushi send -> verb_return (common reverb)
export const VALVE_PROC_NAME = "Valve"; // sub-focused GRILL distortion (Hamburger algo)

// SubRoar = GRILL distortion (Hamburger algo) on a parallel sub bus.
// Knob order mirrors the signal chain: LPF (start) -> the "Saturation" region (Drive ->
// Emphasis -> Diode -> Fold), then two independent output controls:
//   - Reverb : how much of the distorted sub is sent into the common reverb.
//   - Level  : the dry distorted-sub level into the master.
function RoarKnob({label, param, theme = 'stone'}: {label: string; param: string; theme?: 'stone' | 'green'}) {
    return (
        <KnobCell>
            <ParameterKnob
                trackName={SUBROAR_TRACK_NAME}
                label={label}
                theme={theme}
                processorName={VALVE_PROC_NAME}
                parameterName={param}
                size={'small'}
            />
        </KnobCell>
    );
}

export function SubRoarContents(){
    return (
        <div className={'flex flex-col lg:flex-row'}>
            <ModuleInputs slot={SEND_SLOTS.roar} />
            <div className="w-full flex lg:my-0 lg:hidden px-6">
                <Separator orientation="horizontal"/>
            </div>
            <div className="hidden lg:flex lg:mx-8">
                <Separator orientation={"vertical"}/>
            </div>
            {/* Fixed-width knob cells + bare Sections for the loose knobs: one baseline, one spacing. */}
            <div className="flex flex-row flex-wrap min-w-0 w-full justify-center items-start gap-x-2 gap-y-3">
                <Section label="Input" bare>
                    <RoarKnob label={'LPF'} param={'LPF Freq'}/>
                </Section>
                <Section label="Saturation">
                    <div className="flex flex-row flex-nowrap items-center">
                        <RoarKnob label={'Drive'} param={'Drive'} theme={'green'}/>
                        <RoarKnob label={'Emphasis'} param={'Emphasis'}/>
                        <RoarKnob label={'Diode'} param={'Diode'}/>
                        <RoarKnob label={'Fold'} param={'Fold'}/>
                    </div>
                </Section>
                <Section label="Output" bare>
                    <div className="flex flex-row flex-nowrap items-center">
                        <RoarKnob label={'Reverb Mix'} param={'Dry/Wet'}/>
                        <RoarKnob label={'Level'} param={'Level'} theme={'green'}/>
                    </div>
                </Section>
            </div>
        </div>
    )
}
