// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import {useId, useRef} from 'react';
import {Separator} from '@/components/ui/separator.tsx';
import {KnobBase} from '@/components/controls/knobs/KnobBase.tsx';
import {Switch} from '@/components/ui/switch.tsx';
import {Label} from '@/components/ui/label.tsx';
import {ParameterSwitch} from '@/components/controls/switches/ParameterToggleSwitch.tsx';
import {setParam} from '@/lib/sushi.ts';
import {makeKey, useParamStore, type ParamValue} from '@/stores/paramStore.ts';
import {useProcessorTrack} from '@/stores/procStore.ts';
import {
    INPUTS,
    type InputLetter,
    inputTrackName,
    SEND_SLOTS,
    sendGainParam,
    sendsProcName,
} from '@/components/PreampModules/ModuleInputs.tsx';
import {CONTROL_LABEL_CLS} from '@/components/controls/controlLabel.ts';

// --- BigKnob dub filter ------------------------------------------------------
// ONE filter instance ("bigknob") on the input punch bus (track "filter", fed
// by multi_send slot 8 of each input — flipped against slot 5, the moses dry
// path). Two modes via "Filter Mode": Vintage HP (King-Tubby resonant high-shelf,
// stepped) and Combo LP/HP (DJM-style single-knob sweep). The old fx_bigknob
// FX-master filter was removed (2026-06). "Punch All" is an engine-side OVERRIDE
// (bigknob 'Punch All' = PUNCH_ALL, 2026-11-30): while on, every input goes through
// the filter whatever its own switch says; off, each input is back on its own switch.
// It never moves the per-input switches. Controls write the "bigknob" processor.
export const BIGKNOB_PROC_NAME = 'bigknob';

// 0 dB on the engine's send law (send_gain::normToLin: -60..0 dB, norm 1.0 = 0 dB, the dry
// send's default). It was 120/144, the old sushi law, which is -10 dB here: punching dropped the
// input 10 dB and un-punching left its dry at -10 dB (fixed 2026-11-30).
const DB0_NORM = 1;

function useBigKnobTrack(): string {
    return useProcessorTrack(BIGKNOB_PROC_NAME, 'filter');
}

// Same formatted-string display as ParameterKnob (sushi provides the text).
function paramDisplayFn(entry: ParamValue | undefined) {
    return (): string => {
        const fmt = typeof entry?.formatted === 'string' ? entry.formatted : '';
        const unit = typeof entry?.unit === 'string' ? entry.unit : '';
        if (!fmt) return '';
        if (!unit) return fmt;
        const hasUnitAlready =
            fmt.toLowerCase().includes(unit.toLowerCase()) ||
            /(%|db|hz)\s*$/.test(fmt.toLowerCase());
        return hasUnitAlready ? fmt : `${fmt} ${unit}`;
    };
}

// ── Frequency selector (Vintage) + display ──────────────────────────────────
// Vintage is an EVEN-spaced 11-position enum: selector 0 = OFF (filter bypassed),
// 1..10 = the stepped cutoffs, equal distance between each on the pot. The engine
// reads the same selector as round(sweep * SEL_MAX) (native-preamp/dsp/BigKnobDsp.hpp,
// recomputeTargets). KEEP THE STEP LIST + SEL_MAX IN SYNC with that file.
const STEP_FREQS = [70, 100, 150, 250, 500, 1000, 2000, 3000, 5000, 7500];
const SEL_MAX = STEP_FREQS.length;               // selector range 0..SEL_MAX (0 = OFF)
const fmtHz = (hz: number): string =>
    hz >= 1000 ? `${(hz / 1000).toFixed(hz % 1000 === 0 ? 0 : 1)} kHz` : `${Math.round(hz)} Hz`;
// 0..1 norm -> selector index 0..SEL_MAX (matches engine round(sweep * SEL_MAX))
const freqSel = (norm: number): number =>
    Math.min(SEL_MAX, Math.max(0, Math.round(norm * SEL_MAX)));
// Vintage detent: snap norm to the nearest evenly-spaced selector position.
const freqStepSnap = (norm: number): number => freqSel(norm) / SEL_MAX;

// Combo DJM sweep (mirror comboSweep): dead-zone 0.48..0.52, LP down to 80 Hz,
// HP up to 5 kHz, log law.
const SWEEP_D = 0.02, SWEEP_LO = 80, SWEEP_LP_HI = 10000, SWEEP_HP_HI = 5000;
function comboSweep(s: number): {lp: boolean; hz: number; active: boolean} {
    if (s < 0.5 - SWEEP_D) {
        const t = s / (0.5 - SWEEP_D);
        return {lp: true, hz: SWEEP_LO * Math.pow(SWEEP_LP_HI / SWEEP_LO, t), active: true};
    }
    if (s > 0.5 + SWEEP_D) {
        const t = (s - (0.5 + SWEEP_D)) / (0.5 - SWEEP_D);
        return {lp: false, hz: SWEEP_LO * Math.pow(SWEEP_HP_HI / SWEEP_LO, t), active: true};
    }
    return {lp: false, hz: SWEEP_LO, active: false};
}

// Mode-aware Frequency display: Vintage shows the quantized step; Combo shows
// the actually-applied swept cutoff, or "Neutral" in the dead-zone.
function freqDisplayFn(comboMode: boolean): (n: number) => string {
    return (n: number): string => {
        if (comboMode) {
            const c = comboSweep(n);
            return c.active ? `${c.lp ? 'LP' : 'HP'} ${fmtHz(c.hz)}` : 'Neutral';
        }
        const k = freqSel(n);
        return k === 0 ? 'OFF' : fmtHz(STEP_FREQS[k - 1]);
    };
}

/** One knob writing a parameter on the bigknob processor. */
function FilterKnob({
                        label,
                        parameterName,
                        theme = 'stone',
                        size = 'small',
                        valueDisplayFn,
                        snapFn,
                    }: {
    label: string;
    parameterName: string;
    theme?: 'stone' | 'pink' | 'green' | 'sky';
    size?: 'small' | 'medium' | 'large' | 'xlarge';
    /** Override the displayed text (raw value is the 0..1 norm). */
    valueDisplayFn?: (norm: number) => string;
    /** Detent: snap the 0..1 norm to a discrete position. */
    snapFn?: (norm: number) => number;
}) {
    const filterTrack = useBigKnobTrack();
    const key = makeKey(filterTrack, BIGKNOB_PROC_NAME, parameterName);
    const entry = useParamStore(s => s.values[key]);

    // Throttled write (same pacing as useParameterControl).
    const throttleTimeoutRef = useRef<number | null>(null);
    const pendingRef = useRef<number | null>(null);

    const apply = (v: number) => {
        setParam(filterTrack, BIGKNOB_PROC_NAME, parameterName, v);
    };

    const handleChange = (v: number) => {
        if (throttleTimeoutRef.current === null) {
            apply(v);
            throttleTimeoutRef.current = window.setTimeout(() => {
                throttleTimeoutRef.current = null;
                if (pendingRef.current !== null) {
                    apply(pendingRef.current);
                    pendingRef.current = null;
                }
            }, 30);
        } else {
            pendingRef.current = v;
        }
    };

    const valueDefault = typeof entry?.default01 === 'number' ? entry.default01 : 0.5;
    const valueExternal = typeof entry?.v01 === 'number' ? entry.v01 : valueDefault;

    return (
        <KnobBase
            label={label}
            theme={theme}
            size={size}
            valueDefault={valueDefault}
            valueMin={0}
            valueMax={1}
            stepFn={() => 0.01}
            stepLargerFn={() => 0.1}
            valueRawRoundFn={Math.round}
            valueRawDisplayFn={valueDisplayFn ?? paramDisplayFn(entry)}
            snapFn={snapFn}
            trackName={filterTrack}
            processorName={BIGKNOB_PROC_NAME}
            parameterName={parameterName}
            logChange={false}
            sendUpdates={false} // write happens in onValueChange
            valueExternal={valueExternal}
            onValueChange={handleChange}
        />
    );
}

/**
 * Boolean toggle on the bigknob processor. Thin captioned wrapper around the
 * shared ParameterSwitch — which provides the on/off labels, the param binding
 * AND the isVertical layout — so this stays DRY instead of re-rolling its own
 * Switch. `label` is the off-state name (left), `labelEngaged` the on-state
 * name (right, mapped to ParameterSwitch's offLabel slot).
 */
function FilterSwitch({
                          caption,
                          label,
                          labelEngaged,
                          parameterName,
                          isVertical = false,
                      }: {
    caption?: string;
    label: string;
    labelEngaged: string;
    parameterName: string;
    isVertical?: boolean;
}) {
    const filterTrack = useBigKnobTrack();
    return (
        <div className="flex flex-col items-center gap-2 text-xs select-none">
            {caption && <span className={CONTROL_LABEL_CLS}>{caption}</span>}
            <ParameterSwitch
                label={label}
                offLabel={labelEngaged}
                trackName={filterTrack}
                processorName={BIGKNOB_PROC_NAME}
                parameterName={parameterName}
                isVertical={isVertical}
            />
        </div>
    );
}

/**
 * Per-input punch switch: HARD flip of the dry path (multi_send slot 5, moses)
 * against the filter bus (slot 8, bigknob). 0 dB <-> off; sushi's gain smoothing
 * keeps the flip clickless.
 */
function PunchSwitch({input, overridden}: {input: InputLetter; overridden: boolean}) {
    const trackName = inputTrackName(input);
    const procName = sendsProcName(input);
    const punchKey = makeKey(trackName, procName, sendGainParam(SEND_SLOTS.punch));
    const v01 = useParamStore(s => s.values[punchKey]?.v01);
    const engaged = (v01 ?? 0) > 0.01; // disengaged is exactly 0.0 (-120 dB)
    const id = useId();

    const onCheckedChange = (next: boolean) => {
        setParam(trackName, procName, sendGainParam(SEND_SLOTS.moses), next ? 0 : DB0_NORM);
        setParam(trackName, procName, sendGainParam(SEND_SLOTS.punch), next ? DB0_NORM : 0);
    };

    return (
        <div
            className={`flex flex-col items-center gap-1 select-none transition-opacity ${overridden ? 'opacity-40' : ''}`}
            title={overridden ? 'Punch All is on: this input is punched whatever this switch says' : undefined}
        >
            <Label htmlFor={id} className={`${CONTROL_LABEL_CLS} select-none`}>
                {input.toUpperCase()}
            </Label>
            {/* Vertical switch: wrap in a post-rotation-sized box (w/h swapped)
                so the rotated, visually-narrow switch centers under the label
                instead of leaving its wide w-8 bounding box behind. */}
            <div className="flex items-center justify-center w-[1.15rem] h-8">
                <Switch id={id} checked={engaged} onCheckedChange={onCheckedChange} className="rotate-90"/>
            </div>
        </div>
    );
}

/** "Punch All": the engine-side override (bigknob 'Punch All' = PUNCH_ALL). */
function usePunchAll(): boolean {
    const filterTrack = useBigKnobTrack();
    return (useParamStore(s => s.values[makeKey(filterTrack, BIGKNOB_PROC_NAME, 'Punch All')]?.v01) ?? 0) >= 0.5;
}

function PunchAllSwitch({on}: {on: boolean}) {
    const filterTrack = useBigKnobTrack();
    const id = useId();
    return (
        <div className="flex flex-col items-center gap-1 select-none">
            <Label htmlFor={id} className={`${CONTROL_LABEL_CLS} whitespace-nowrap select-none`}>Punch All</Label>
            {/* Vertical switch: same post-rotation-sized box as PunchSwitch. */}
            <div className="flex items-center justify-center w-[1.15rem] h-8">
                <Switch
                    id={id}
                    checked={on}
                    onCheckedChange={(next) => setParam(filterTrack, BIGKNOB_PROC_NAME, 'Punch All', next ? 1 : 0)}
                    className="rotate-90"
                />
            </div>
        </div>
    );
}

export function BigKnobContents() {
    const filterTrack = useBigKnobTrack();
    const modeKey = makeKey(filterTrack, BIGKNOB_PROC_NAME, 'Filter Mode');
    const comboMode = (useParamStore(s => s.values[modeKey]?.v01) ?? 0) >= 0.5;
    const freqLabel = comboMode ? 'LP ◄ Sweep ► HP' : 'Frequency';
    const punchAll = usePunchAll();

    return (
        <div className={'flex flex-col lg:flex-row'}>
            {/* Engagement panel: input punch routing + Punch All */}
            {/* One line of five switches: the "Punch" heading sits above A-D only, and Punch All
                shares their row (its own label at the same height as A-D's). */}
            <div className="flex flex-col items-center justify-center gap-2 mb-2 lg:mb-0 lg:px-4 select-none">
                <div className="grid grid-cols-[repeat(4,auto)_auto] items-end justify-items-center gap-x-6 lg:gap-x-9 gap-y-2">
                    <span className={`${CONTROL_LABEL_CLS} col-span-4`}>Punch</span>
                    <span aria-hidden/>
                    {INPUTS.map((input) => (
                        <PunchSwitch key={input} input={input} overridden={punchAll}/>
                    ))}
                    <PunchAllSwitch on={punchAll}/>
                </div>
            </div>
            <div className="w-full flex lg:my-0 lg:hidden px-6">
                <Separator orientation="horizontal"/>
            </div>
            <div className="hidden lg:flex lg:mx-8">
                <Separator orientation={"vertical"}/>
            </div>
            {/* The filter itself — single instance ("bigknob") */}
            {/* On a phone the five controls do not fit one row: the big Frequency knob
                takes its own row on top and the other four share the next one. */}
            <div className="flex flex-row flex-wrap sm:flex-nowrap w-full justify-center items-center gap-x-5 sm:gap-x-6 lg:gap-x-9 gap-y-3">
                <FilterSwitch
                    label={'Vintage HP'}
                    labelEngaged={'Combo LP/HP'}
                    parameterName={'Filter Mode'}
                    isVertical
                />
                <FilterKnob
                    label={'Resonance'}
                    parameterName={'Resonance'}
                />
                <div className={'content-center order-first basis-full flex justify-center sm:order-none sm:basis-auto'}>
                    <FilterKnob
                        label={freqLabel}
                        theme={'pink'}
                        size={'xlarge'}
                        parameterName={'Frequency'}
                        valueDisplayFn={freqDisplayFn(comboMode)}
                        snapFn={comboMode ? undefined : freqStepSnap}
                    />
                </div>
                <FilterKnob
                    label={'Color'}
                    parameterName={'Color'}
                />
                <FilterKnob
                    label={'Out Gain'}
                    theme={'green'}
                    parameterName={'Out Gain'}
                />
            </div>
        </div>
    );
}
