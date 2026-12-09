// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// The 4-band parametric EQ on the master bus (2026-11-30): four full-range bells after Moses,
// before the bus limiter. They used to sit one per Moses band; on the faceplate they are a
// module of their own, so here too. Engine: native-preamp/dsp/ParametricEq.h, ids MASTER_PEQ_*.
// Each band is one ROW, Freq · Gain · Q (Leo, 2026-11-30), in a labelled region like the echo's.
import {ParameterKnob} from '@/components/controls/knobs/ParameterKnob.tsx';
import {Section} from '@/components/PreampModules/EchoModule/EchoShared.tsx';

const BANDS = [1, 2, 3, 4] as const;

function PeqBand({band}: {band: number}) {
    const knob = (label: string, suffix: string, size: 'small' | 'medium', theme: 'stone' | 'green') => (
        <ParameterKnob
            label={label}
            theme={theme}
            size={size}
            trackName="master"
            processorName="parametric_eq"
            parameterName={`Band ${band} ${suffix}`}
        />
    );
    return (
        <Section label={`Band ${band}`} className="w-full">
            <div className="flex flex-row flex-nowrap items-center justify-center gap-4">
                {knob('Freq', 'Freq', 'small', 'stone')}
                {knob('Gain', 'Gain', 'medium', 'green')}
                {knob('Q', 'Q', 'small', 'stone')}
            </div>
        </Section>
    );
}

export function ParametricEqContents() {
    return (
        <div className="grid w-full grid-cols-1 gap-3 px-2 sm:grid-cols-2 xl:grid-cols-4 lg:gap-4 md:max-w-6xl md:mx-auto">
            {BANDS.map((b) => <PeqBand key={b} band={b}/>)}
        </div>
    );
}
