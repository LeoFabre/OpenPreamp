// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import {Section} from '@/components/PreampModules/EchoModule/EchoShared.tsx';
import {ParameterKnob} from '@/components/controls/knobs/ParameterKnob.tsx';
import {ParameterSwitch} from '@/components/controls/switches/ParameterToggleSwitch.tsx';
import {ParameterArcadeButton} from '@/components/controls/buttons/ParameterArcadeButton.tsx';
import {LarsenNotchTable} from '@/components/PreampModules/MainModule/LarsenNotchTable.tsx';
import {LarsenNotchGraph} from '@/components/PreampModules/MainModule/LarsenNotchGraph.tsx';
import {useProcessorTrack} from '@/stores/procStore.ts';
import {
    METER_SLOT_LARSEN_A,
    METER_SLOT_LARSEN_B,
    METER_SLOT_LARSEN_C,
    METER_SLOT_LARSEN_D,
} from '@/lib/meters';
import {
    LARSEN_ENABLE_A,
    LARSEN_ENABLE_B,
    LARSEN_ENABLE_C,
    LARSEN_ENABLE_D,
    LARSEN_PROC,
    LARSEN_TRACK,
    useLarsenEnabled,
} from '@/components/PreampModules/MainModule/larsenShared.ts';

const CHANNEL_COLORS = {
    a: '#38bdf8',
    b: '#a78bfa',
    c: '#f59e0b',
    d: '#22c55e',
};

export function LarsenSettings() {
    const trackName = useProcessorTrack(LARSEN_PROC, LARSEN_TRACK);
    const onA = useLarsenEnabled(LARSEN_ENABLE_A, trackName);
    const onB = useLarsenEnabled(LARSEN_ENABLE_B, trackName);
    const onC = useLarsenEnabled(LARSEN_ENABLE_C, trackName);
    const onD = useLarsenEnabled(LARSEN_ENABLE_D, trackName);

    const channels = [
        {label: 'Input A', slot: METER_SLOT_LARSEN_A, enabled: onA, color: CHANNEL_COLORS.a},
        {label: 'Input B', slot: METER_SLOT_LARSEN_B, enabled: onB, color: CHANNEL_COLORS.b},
        {label: 'Input C', slot: METER_SLOT_LARSEN_C, enabled: onC, color: CHANNEL_COLORS.c},
        {label: 'Input D', slot: METER_SLOT_LARSEN_D, enabled: onD, color: CHANNEL_COLORS.d},
    ];

    const knob = (parameterName: string, label: string, steps?: number) => (
        <ParameterKnob
            trackName={trackName}
            processorName={LARSEN_PROC}
            parameterName={parameterName}
            theme={'stone'}
            size={'small'}
            label={label}
            steps={steps}
        />
    );

    return (
        <div className="h-full overflow-y-auto p-4">
            <div className="flex flex-col gap-6">
                <div className="flex flex-col">
                    <span className="text-sm font-medium">Feedback killer</span>
                    <span className="text-xs opacity-60">Switch it on per input; the tuning below is shared.</span>
                </div>

                <div className="flex flex-col items-start gap-4 xl:flex-row">
                    <Section label="Channels">
                        <div className="grid grid-cols-2 gap-x-4 gap-y-2">
                            <ParameterSwitch
                                label="Input A"
                                trackName={trackName}
                                processorName={LARSEN_PROC}
                                parameterName={LARSEN_ENABLE_A}
                                defaultChecked={false}
                            />
                            <ParameterSwitch
                                label="Input B"
                                trackName={trackName}
                                processorName={LARSEN_PROC}
                                parameterName={LARSEN_ENABLE_B}
                                defaultChecked={false}
                            />
                            <ParameterSwitch
                                label="Input C"
                                trackName={trackName}
                                processorName={LARSEN_PROC}
                                parameterName={LARSEN_ENABLE_C}
                                defaultChecked={false}
                            />
                            <ParameterSwitch
                                label="Input D"
                                trackName={trackName}
                                processorName={LARSEN_PROC}
                                parameterName={LARSEN_ENABLE_D}
                                defaultChecked={false}
                            />
                        </div>
                    </Section>

                    <Section label="Tuning">
                        <div className="flex flex-row flex-wrap items-center gap-3">
                            {knob('Sensitivity', 'Sensitivity')}
                            {knob('Max Depth', 'Max Depth')}
                            {knob('Notch Q', 'Notch Q')}
                            {knob('Auto Release', 'Auto Release', 4)}
                        </div>
                    </Section>

                    <Section label="Pool">
                        <ParameterArcadeButton
                            caption="Drop all notches"
                            label="CLEAR"
                            color="violet"
                            mode="momentary"
                            trackName={trackName}
                            processorName={LARSEN_PROC}
                            parameterName="Clear"
                        />
                    </Section>
                </div>

                <div className="flex flex-col gap-4">
                    <LarsenNotchGraph channels={channels}/>
                    <div className="grid grid-cols-1 items-start gap-4 sm:grid-cols-2 xl:grid-cols-4">
                        {channels.map((channel) => (
                            <LarsenNotchTable
                                key={channel.label}
                                slot={channel.slot}
                                label={channel.label}
                                enabled={channel.enabled}
                            />
                        ))}
                    </div>
                </div>
            </div>
        </div>
    );
}

export default LarsenSettings;
