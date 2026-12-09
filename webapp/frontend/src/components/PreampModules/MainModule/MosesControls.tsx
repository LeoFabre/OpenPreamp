// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import {ParameterKnob} from '@/components/controls/knobs/ParameterKnob.tsx';
import {ParameterSwitch} from '@/components/controls/switches/ParameterToggleSwitch.tsx';
import {BandLevelMeter, useMosesMeterView} from '@/components/PreampModules/MainModule/BandMeters.tsx';
import {useSettingsStore} from '@/stores/settingsStore';

export const MOSES_TRACK_NAME = 'moses';

type MosesMeterView = ReturnType<typeof useMosesMeterView>;

interface MosesBandControlsProps {
    bandNumber: number,
    label: string,
    view: MosesMeterView,
    metersEnabled: boolean,
}

function MosesBandControls({bandNumber, label, view, metersEnabled}: MosesBandControlsProps) {
    return (
      <div className={'flex flex-row items-center gap-2'}>
        <div className={'flex w-36 @[880px]/moses:w-40 flex-col flex-shrink-0'}>
            {/* The compressor, in its original zigzag. The band's bell EQ used to fill the
                gaps; it left the bands on 2026-11-30 to become the Parametric EQ module. */}
            <div
                className="grow p-4 lg:p-8 content-center grid grid-cols-2 gap-y-2 lg:gap-x-12 items-start justify-items-center">
                <div className="col-start-2 row-start-1 -mt-6">
                    <ParameterKnob
                        label="Release"
                        theme="stone"
                        size="small"
                        trackName={MOSES_TRACK_NAME}
                        processorName="Moses"
                        parameterName={`Band ${bandNumber} Release`}
                    />
                </div>
                <div className="col-start-1 row-start-2 -mt-6">
                    <ParameterKnob
                        label="Attack"
                        theme="stone"
                        size="small"
                        trackName={MOSES_TRACK_NAME}
                        processorName="Moses"
                        parameterName={`Band ${bandNumber} Attack`}
                    />
                </div>
                <div className="col-start-2 row-start-3 -mt-6">
                    <ParameterKnob
                        label="Ratio"
                        theme="stone"
                        size="small"
                        trackName={MOSES_TRACK_NAME}
                        processorName="Moses"
                        parameterName={`Band ${bandNumber} Ratio`}
                    />
                </div>
                <div className="col-start-1 row-start-4 -mt-6">
                    <ParameterKnob
                        label="Threshold"
                        theme="stone"
                        size="small"
                        trackName={MOSES_TRACK_NAME}
                        processorName="Moses"
                        parameterName={`Band ${bandNumber} Threshold`}
                    />
                </div>
            </div>
            {/*Bottom section (level, kill switch)*/}
            <div className={'flex h-1/4'}>
                <div className={'flex flex-row w-1/2 justify-center align-middle'}>
                    <ParameterKnob
                        label="Level"
                        theme="green"
                        size={'medium'}
                        trackName={MOSES_TRACK_NAME}
                        processorName={'Moses'}
                        parameterName={`Band ${bandNumber} Makeup`}/>
                </div>
                <div className={'flex flex-row w-1/2 justify-center align-middle'}>
                    <ParameterSwitch
                        label={label}
                        trackName={MOSES_TRACK_NAME}
                        processorName="Moses"
                        parameterName={`Band ${bandNumber} Kill`}
                        defaultChecked={false}
                        isVertical
                    />
                </div>
            </div>
        </div>
        <BandLevelMeter band={bandNumber - 1} view={view} enabled={metersEnabled} withScale />
      </div>
    );
}

export function MosesControls() {
    const view = useMosesMeterView();
    const metersEnabled = useSettingsStore((s) => s.metersEnabled);
    const bands: {n: number; label: string}[] = [
        {n: 1, label: 'Sub Bass'},
        {n: 2, label: 'Bass'},
        {n: 3, label: 'Mediums'},
        {n: 4, label: 'Highs'},
    ];
    return (
        <div className="@container/moses w-full">
            <div className="grid grid-cols-2 @[880px]/moses:grid-cols-4 gap-1 @[880px]/moses:gap-4 justify-items-center min-w-0">
                {bands.map(({n, label}) => (
                    <div
                        key={n}
                        className="rounded-lg border border-white/5 bg-white/[0.02] p-1 min-w-0"
                    >
                        <MosesBandControls
                            bandNumber={n}
                            label={label}
                            view={view}
                            metersEnabled={metersEnabled}
                        />
                    </div>
                ))}
            </div>
        </div>
    );
}