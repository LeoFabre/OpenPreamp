// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import {ParameterKnob} from '@/components/controls/knobs/ParameterKnob.tsx';
import {GainLevelLed} from '@/components/controls/GainLevelLed.tsx';
import {useProcessorTrack} from '@/stores/procStore.ts';
import {ControlColumn, ControlRow} from '@/components/PreampModules/MainModule/controlGrid.tsx';
import {METER_SLOT_FXA, METER_SLOT_FXB} from '@/lib/meters';

// External FX loop return strips (NXStrip on the fxA/fxB return tracks).
// Fed from multi_send slots 6 (fxA) / 7 (fxB) on each input. Rendered as a
// single "Returns" column alongside the input columns on the Main module:
// FX A group on top, FX B group below, so the column reads as one homogeneous
// control stack that aligns row-for-row with the input columns.
const FXA_STRIP_PROC_NAME = 'fxA_strip';
const FXB_STRIP_PROC_NAME = 'fxB_strip';

interface ReturnGroupProps {
    // Group identity ("FX A" / "FX B") — rides the Gain knob's label so the
    // group needs no extra header/divider that would steal a grid row.
    label: string;
    processorName: string;
    fallbackTrack: string;
    // First shared-grid row this group occupies (0 for the top group, 3 for
    // the bottom one). Gain lands on a medium row, the two cuts on small rows.
    startRow: number;
    meterSlot: number;
}

function ReturnGroup({label, processorName, fallbackTrack, startRow, meterSlot}: ReturnGroupProps): JSX.Element {
    // Track name resolved from the live registry (new tracks — don't hardcode)
    const trackName = useProcessorTrack(processorName, fallbackTrack);
    return (
        <>
            <ControlRow rowIndex={startRow}>
                <div className="relative">
                    <ParameterKnob
                        label={label}
                        theme="green"
                        size={'medium'}
                        trackName={trackName}
                        processorName={processorName}
                        parameterName={'Gain'}
                    />
                    <GainLevelLed
                        slot={meterSlot}
                        title={`${label} return level`}
                        className="absolute bottom-0 right-0"
                    />
                </div>
            </ControlRow>
            <ControlRow rowIndex={startRow + 1}>
                <ParameterKnob
                    label="Low Cut"
                    theme="stone"
                    size={'small'}
                    trackName={trackName}
                    processorName={processorName}
                    parameterName={'HP Freq'}
                />
            </ControlRow>
            <ControlRow rowIndex={startRow + 2}>
                <ParameterKnob
                    label="High Cut"
                    theme="stone"
                    size={'small'}
                    trackName={trackName}
                    processorName={processorName}
                    parameterName={'LP Freq'}
                />
            </ControlRow>
        </>
    );
}

function FxReturnsColumn(): JSX.Element {
    return (
        <ControlColumn>
            <ReturnGroup label={'FX A'} processorName={FXA_STRIP_PROC_NAME}
                fallbackTrack={'fxA'} startRow={0} meterSlot={METER_SLOT_FXA} />
            <ReturnGroup label={'FX B'} processorName={FXB_STRIP_PROC_NAME}
                fallbackTrack={'fxB'} startRow={3} meterSlot={METER_SLOT_FXB} />
        </ControlColumn>
    );
}

export default FxReturnsColumn;
