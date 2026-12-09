// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import {ParameterKnob} from '@/components/controls/knobs/ParameterKnob.tsx';

// Labels use a no-break space (\u00A0) so "125 Hz" never splits in a narrow column.
const bands = [
    {label: "31\u00A0Hz",  param: "31 Hz"},
    {label: "40\u00A0Hz",  param: "40 Hz"},
    {label: "50\u00A0Hz",  param: "50 Hz"},
    {label: "63\u00A0Hz",  param: "63 Hz"},
    {label: "80\u00A0Hz",  param: "80 Hz"},
    {label: "125\u00A0Hz", param: "125 Hz"},
    {label: "250\u00A0Hz", param: "250 Hz"},
    {label: "500\u00A0Hz", param: "500 Hz"},
    {label: "1\u00A0kHz",  param: "1 kHz"},
    {label: "2\u00A0kHz",  param: "2 kHz"},
    {label: "4\u00A0kHz",  param: "4 kHz"},
    {label: "8\u00A0kHz",  param: "8 kHz"},
    {label: "16\u00A0kHz", param: "16 kHz"},
];

export function EqualizerContents() {
    return (
        <div
            className={'flex flex-row flex-wrap justify-center items-start gap-x-0 gap-y-2 md:gap-x-5 lg:gap-x-7 px-2'}>
            {/* On a phone each band takes a seventh of the row, so the 13 bands always
                break 7 + 6 (centred) instead of wherever the label widths happen to fall. */}
            {bands.map(({label, param}) => (
                <div key={param} className="flex basis-[calc(100%/7)] justify-center md:basis-auto">
                    <ParameterKnob
                        label={label}
                        theme="stone"
                        trackName="master"
                        processorName="master_eq"
                        parameterName={param}
                        size="small"
                    />
                </div>
            ))}
        </div>
    )
}