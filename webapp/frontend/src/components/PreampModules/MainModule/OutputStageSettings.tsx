// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import {Section} from '@/components/PreampModules/EchoModule/EchoShared.tsx';
import {ParameterKnob} from '@/components/controls/knobs/ParameterKnob.tsx';
import {ParameterSwitch} from '@/components/controls/switches/ParameterToggleSwitch.tsx';
import {useProcessorTrack} from '@/stores/procStore.ts';

/**
 * Every limiter + clip stage in the box, in one view.
 *
 * There are five, and they are all the same device (nx::MasterLimiter) with the
 * same control set and the same defaults. Since 2026-07-20 the clip stage is a
 * DETAIL-PRESERVING clipper — identity up to the knee, then a hard-knee `1 - t^5`
 * corner, applied sample-wise and stateless, replacing the old tanh soft clip. All
 * five share that one shaper: there is no per-instance curve selector, deliberately.
 *
 * It shipped wrapped in ADAA-1 anti-aliasing; that was measured on 2026-07-21 and
 * REMOVED, because its knee gate made it carry 12-16 dB MORE aliasing than the plain
 * curve. The stage therefore has no anti-aliasing, deliberately — see
 * native-preamp/dsp/MasterLimiter.hpp before "fixing" that.
 * The controls below are unchanged (same ParamIds, same dB laws) — only the shape
 * between knee and ceiling moved.
 *
 * What differs between the five is only WHERE each one sits, which is the one
 * thing worth understanding here:
 *
 *   master bus   — post EQ, PRE the output gains. Program glue: it shapes the mix
 *                  as a whole. Because it is upstream of a gain that boosts to
 *                  +12 dB, it CANNOT protect a boosted output. Hence the others.
 *   master out   — post gain, OUT 1/2. Protection for what actually leaves.
 *   booth out    — post gain, OUT 3/4. Same, independently.
 *   FX A/B send  — OUT 7/8 and 9/10. These bypass the bus stage entirely, so they
 *                  are the only outputs with nothing else in front of them.
 *
 * ⚠️ The OUT numbers above and in the labels below are OPERATOR-FACING JACK
 * numbers: 1-based, the standard audio convention. The engine indexes the same
 * channels 0-based (Config.h: master 0/1, booth 2/3, FX A 6/7, FX B 8/9), as do
 * OutputControls.tsx and meters.ts. Jack N = engine index N-1. This offset is
 * deliberate — do NOT "fix" these labels to match Config.h.
 *
 * All value formatting (dB/ms) comes from the bridge `formatted` string.
 */
interface PanelProps {
    label: string;
    hint: string;
    proc: string;
    /**
     * Track the processor lives on; defaults to the processor's own name.
     * Pass it explicitly whenever proc name != track name — `master_out` and
     * `booth_out` own tracks of their own name, but `master_dynamics` lives on
     * `master` and both FX sends live on `fx_sends`. The fallback only bites
     * before the proc store hydrates, which is exactly when a wrong track name
     * is hardest to notice.
     */
    track?: string;
}

function LimiterPanel({label, hint, proc, track}: PanelProps) {
    const trackName = useProcessorTrack(proc, track ?? proc);
    const knob = (parameterName: string) => (
        <ParameterKnob
            trackName={trackName}
            processorName={proc}
            parameterName={parameterName}
            theme={'stone'}
            size={'small'}
            label={parameterName}
        />
    );
    return (
        <div className="flex flex-col gap-2">
            <div className="flex flex-col">
                <span className="text-sm font-medium">{label}</span>
                <span className="text-xs opacity-60">{hint}</span>
            </div>
            <div className="flex flex-col xl:flex-row items-start gap-4">
                <Section label="Limiter">
                    <ParameterSwitch
                        label="On"
                        trackName={trackName}
                        processorName={proc}
                        parameterName="Limiter"
                        defaultChecked={true}
                    />
                    <div className="flex flex-row items-center gap-3">
                        {knob('Threshold')}
                        {knob('Attack')}
                        {knob('Release')}
                    </div>
                </Section>

                <Section label="Soft Clip">
                    <ParameterSwitch
                        label="On"
                        trackName={trackName}
                        processorName={proc}
                        parameterName="Soft Clip"
                        defaultChecked={true}
                    />
                    <div className="flex flex-row items-center gap-3">
                        {knob('Knee')}
                        {knob('Ceiling')}
                    </div>
                </Section>
            </div>
        </div>
    );
}

export function OutputStageSettings() {
    return (
        <div className="h-full overflow-y-auto p-4">
            <div className="flex flex-col gap-6">
                <LimiterPanel
                    label="Master bus"
                    hint="Program glue — post EQ, before the output gains. Cannot protect a boosted output."
                    proc="master_dynamics"
                    track="master"
                />
                <LimiterPanel
                    label="Master out — OUT 1/2"
                    hint="Post gain. This is what protects the main PA feed."
                    proc="master_out"
                />
                <LimiterPanel
                    label="Booth out — OUT 3/4"
                    hint="Post gain, independent of Master."
                    proc="booth_out"
                />
                <LimiterPanel
                    track="fx_sends"
                    label="FX A send — OUT 7/8"
                    hint="Bypasses the master bus entirely; nothing else is in front of it."
                    proc="fxA_send"
                />
                <LimiterPanel
                    track="fx_sends"
                    label="FX B send — OUT 9/10"
                    hint="Bypasses the master bus entirely; nothing else is in front of it."
                    proc="fxB_send"
                />
            </div>
        </div>
    );
}

export default OutputStageSettings;
