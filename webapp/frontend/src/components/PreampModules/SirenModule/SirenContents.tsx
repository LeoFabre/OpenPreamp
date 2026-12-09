// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import {Separator} from '@/components/ui/separator.tsx';
import {ParameterKnob} from '@/components/controls/knobs/ParameterKnob.tsx';
import {ParameterArcadeButton} from '@/components/controls/buttons/ParameterArcadeButton.tsx';
import {ParameterSwitch} from '@/components/controls/switches/ParameterToggleSwitch.tsx';
import {SirenLed} from '@/components/PreampModules/SirenModule/SirenLed.tsx';
import {useProcessorTrack} from '@/stores/procStore.ts';

// DBT NJD-style analog siren on the "siren" track. The processor is named
// "siren_dsp" (uid "DBT NJD Siren-1") — "siren" is taken by the track itself.
// Dedicated single sends into the common FX returns, like the sampler's.
export const SIREN_PROC_NAME = 'siren_dsp';
export const SIREN_ECHO_SEND_PROC_NAME = 'siren_echo_send';
export const SIREN_VERB_SEND_PROC_NAME = 'siren_verb_send';
export const SIREN_GRAIN_SEND_PROC_NAME = 'siren_grain_send';

const SIREN_TRACK_FALLBACK = 'siren';

export function useSirenTrack(): string {
    return useProcessorTrack(SIREN_PROC_NAME, SIREN_TRACK_FALLBACK);
}

function SirenSendKnob({label, processorName}: {label: string; processorName: string}) {
    const trackName = useProcessorTrack(processorName, SIREN_TRACK_FALLBACK);
    return (
        <ParameterKnob
            label={label}
            theme={'sky'}
            size={'small'}
            trackName={trackName}
            processorName={processorName}
            parameterName={'gain'}
        />
    );
}

export function SirenContents() {
    const trackName = useSirenTrack();
    return (
        <div className={'flex flex-col gap-y-5 lg:flex-row lg:gap-y-0'}>
            {/* Selectors + volume. Each of the three groups stays on ONE line, by design (Leo,
                2026-11-30): never flex-wrap here; the gaps tighten instead. */}
            <div className="flex flex-row flex-nowrap w-full justify-center items-center gap-x-5 lg:gap-x-6 xl:gap-x-9">
                <ParameterKnob
                    label={'Tone'}
                    theme={'stone'}
                    size={'medium'}
                    steps={4}
                    trackName={trackName}
                    processorName={SIREN_PROC_NAME}
                    parameterName={'Tone'}
                />
                <ParameterKnob
                    label={'Mode'}
                    theme={'stone'}
                    size={'medium'}
                    steps={4}
                    trackName={trackName}
                    processorName={SIREN_PROC_NAME}
                    parameterName={'Mode'}
                />
                <ParameterKnob
                    label={'Speed'}
                    theme={'stone'}
                    size={'medium'}
                    steps={4}
                    trackName={trackName}
                    processorName={SIREN_PROC_NAME}
                    parameterName={'Speed'}
                />
                <ParameterKnob
                    label={'Volume'}
                    theme={'green'}
                    size={'medium'}
                    trackName={trackName}
                    processorName={SIREN_PROC_NAME}
                    parameterName={'Volume'}
                />
            </div>
            <div className="w-full flex lg:my-0 lg:hidden px-6">
                <Separator orientation="horizontal"/>
            </div>
            <div className="hidden lg:flex lg:mx-4 xl:mx-8">
                <Separator orientation={"vertical"}/>
            </div>
            {/* Performance buttons */}
            <div className="flex flex-row flex-nowrap shrink-0 content-center justify-center items-center gap-4 xl:gap-6 xl:px-4">
                {/* Panel LED — lit while the siren is powered (engine ledLevel via meter slot 8). */}
                <div className="flex flex-col items-center justify-center gap-1 h-12 lg:h-16">
                    <SirenLed className="h-3 w-3 lg:h-4 lg:w-4"/>
                    <span className="text-[9px] uppercase tracking-widest text-foreground/50 select-none">LED</span>
                </div>
                {/* Faceplate order and colours of the real unit (Siren-1 VST): SIREN green, TONE yellow, TRIG red. */}
                <ParameterArcadeButton
                    caption={'Siren'}
                    label={'SIR'}
                    color={'green'}
                    mode={'momentary'}
                    className={'w-12 h-12 lg:w-16 lg:h-16 text-xs lg:text-sm'}
                    trackName={trackName}
                    processorName={SIREN_PROC_NAME}
                    parameterName={'Siren Button'}
                />
                <ParameterArcadeButton
                    caption={'Tone'}
                    label={'TON'}
                    color={'yellow'}
                    mode={'momentary'}
                    className={'w-12 h-12 lg:w-16 lg:h-16 text-xs lg:text-sm'}
                    trackName={trackName}
                    processorName={SIREN_PROC_NAME}
                    parameterName={'Tone Button'}
                />
                <ParameterArcadeButton
                    caption={'Trigger'}
                    label={'🔥'}
                    color={'red'}
                    mode={'momentary'}
                    className={'w-12 h-12 lg:w-16 lg:h-16 text-sm lg:text-xl'}
                    trackName={trackName}
                    processorName={SIREN_PROC_NAME}
                    parameterName={'Trigger'}
                />
                <ParameterSwitch
                    label={'Hold'}
                    trackName={trackName}
                    processorName={SIREN_PROC_NAME}
                    parameterName={'Hold'}
                    isVertical
                    // Default (switch-sized) slot, so the label sits the same distance
                    // above the switch as every other caption does above its control.
                    // The switch still centres on the buttons: the row is items-center
                    // and each column carries the same label + gap above its control.
                />
            </div>

            <div className="w-full flex lg:my-0 lg:hidden px-6">
                <Separator orientation="horizontal"/>
            </div>
            <div className="hidden lg:flex lg:mx-4 xl:mx-8">
                <Separator orientation={"vertical"}/>
            </div>

            {/* Sends into the common FX returns */}
            <div className="flex flex-row flex-nowrap shrink-0 items-center content-center justify-center gap-x-6 xl:gap-x-9 xl:px-4">
                <SirenSendKnob label={'Echo'} processorName={SIREN_ECHO_SEND_PROC_NAME}/>
                <SirenSendKnob label={'Verb'} processorName={SIREN_VERB_SEND_PROC_NAME}/>
                <SirenSendKnob label={'Grain'} processorName={SIREN_GRAIN_SEND_PROC_NAME}/>
            </div>
        </div>
    );
}
