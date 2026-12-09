// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import {ModuleInputs, SEND_SLOTS} from "@/components/PreampModules/ModuleInputs.tsx";
import {Separator} from "@/components/ui/separator.tsx";
import {ParameterKnob} from "@/components/controls/knobs/ParameterKnob.tsx";
import {ParameterSwitch} from "@/components/controls/switches/ParameterToggleSwitch.tsx";

export const GRAIN_TRACK_NAME = "grain";
export const GRAIN_PROC_NAME = "Graindr";

export function GrainDelayContents() {
    return (
        <div className={'flex flex-col lg:flex-row'}>
            <ModuleInputs slot={SEND_SLOTS.grain}/>
            <div className="w-full flex lg:my-0 lg:hidden px-6">
                <Separator orientation="horizontal"/>
            </div>
            <div className="hidden lg:flex lg:mx-8">
                <Separator orientation={"vertical"}/>
            </div>
            <div className="flex flex-row flex-wrap min-w-0 w-full justify-center gap-x-6 lg:gap-x-9 gap-y-2">
                <ParameterKnob
                    trackName={GRAIN_TRACK_NAME}
                    label={'Pitch'}
                    theme={'stone'}
                    processorName={GRAIN_PROC_NAME}
                    parameterName={'Pitch Shift'}
                    size={'small'}
                />
                <ParameterKnob
                    trackName={GRAIN_TRACK_NAME}
                    label={'Fine Tune'}
                    theme={'stone'}
                    processorName={GRAIN_PROC_NAME}
                    parameterName={'Fine Tune'}
                    size={'small'}
                />
                <ParameterKnob
                    trackName={GRAIN_TRACK_NAME}
                    label={'Grain Size'}
                    theme={'stone'}
                    processorName={GRAIN_PROC_NAME}
                    parameterName={'Grain Size'}
                    size={'small'}
                />
                <ParameterKnob
                    trackName={GRAIN_TRACK_NAME}
                    label={'Texture'}
                    theme={'stone'}
                    processorName={GRAIN_PROC_NAME}
                    parameterName={'Texture'}
                    size={'small'}
                />
                <ParameterKnob
                    trackName={GRAIN_TRACK_NAME}
                    label={'Stretch'}
                    theme={'stone'}
                    processorName={GRAIN_PROC_NAME}
                    parameterName={'Stretch'}
                    size={'small'}
                />
                <ParameterKnob
                    trackName={GRAIN_TRACK_NAME}
                    label={'Feedback'}
                    theme={'stone'}
                    processorName={GRAIN_PROC_NAME}
                    parameterName={'Feedback'}
                    size={'small'}
                />
                <ParameterKnob
                    trackName={GRAIN_TRACK_NAME}
                    label={'Shimmer'}
                    theme={'stone'}
                    processorName={GRAIN_PROC_NAME}
                    parameterName={'Shimmer'}
                    size={'small'}
                />
                <ParameterKnob
                    trackName={GRAIN_TRACK_NAME}
                    label={'Low Cut'}
                    theme={'stone'}
                    processorName={GRAIN_PROC_NAME}
                    parameterName={'Grain Lo Cut'}
                    size={'small'}
                />
                <ParameterKnob
                    trackName={GRAIN_TRACK_NAME}
                    label={'High Cut'}
                    theme={'stone'}
                    processorName={GRAIN_PROC_NAME}
                    parameterName={'Shimmer Hi Cut'}
                    size={'small'}
                />
                <ParameterSwitch
                    label={'Fwd'}
                    offLabel={'Rev'}
                    trackName={GRAIN_TRACK_NAME}
                    processorName={GRAIN_PROC_NAME}
                    parameterName={'Playback Dir'}
                    isVertical
                />
                <ParameterSwitch
                    label={'Tape'}
                    offLabel={'Digital'}
                    trackName={GRAIN_TRACK_NAME}
                    processorName={GRAIN_PROC_NAME}
                    parameterName={'Tone Type'}
                    isVertical
                />
                <ParameterKnob
                    trackName={GRAIN_TRACK_NAME}
                    label={'Level'}
                    theme={'green'}
                    processorName={'grain_gain'}
                    parameterName={'gain'}
                    size={'small'}
                />
            </div>
        </div>
    )
}