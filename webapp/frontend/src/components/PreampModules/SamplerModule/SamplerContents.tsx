// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import { ParameterKnob } from '@/components/controls/knobs/ParameterKnob.tsx';
import React from 'react';
import { SamplerPad } from '@/components/PreampModules/SamplerModule/SamplerPad.tsx';

export const SAMPLER_BASE_NOTE: number = 60;
export const SAMPLER_STOP_NOTE: number = 59;
export const SAMPLER_TRACK_NAME: string = "sampler";
export const SAMPLER_PROC_NAME: string = "SampleTower";

export function SamplerContents() {

  const buttons: React.ReactNode[] = [];
  for (let i = 0; i < 11; i++) {
    const note = SAMPLER_BASE_NOTE + i;
    const channel = 0;
    const velocity = 127;
    buttons.push(
      <SamplerPad
        key={i}
        note={note}
        velocity={velocity}
        channel={channel}
        className={`rounded-full w-14 h-14 md:w-16 md:h-16 lg:w-20 lg:h-20 text-xl ${
          i % 2 === 0 ? "lg:-ml-15" : "lg:mt-1"
        }`}
        label={i + 1}
      />
    );
  }
  buttons.push(
    <SamplerPad
      key={11}
      note={SAMPLER_STOP_NOTE}
      variant="destructive"
      className="w-14 h-14 md:w-16 md:h-16 lg:mt-1 lg:w-20 lg:h-20 lg:text-xl"
      label="Stop"
    />
  );
  return (
    // Progressive responsive layout (no single all-or-nothing jump):
    //  - phone  (<640): natural-order 4-col grid, knobs stacked below.
    //  - sm  (640+): same grid widened to 6 columns (2 natural rows).
    //  - md  (768+): pads move beside the knobs as a straight 2-row brick
    //                (grid-flow-col), pads grow to w-16.
    //  - lg (1024+): full-size w-20 brick with the staggered -ml/mt offset.
    <div className={'flex flex-col items-center gap-6 md:flex-row md:items-start md:gap-8 lg:gap-12'}>
      <div className={'grid grid-cols-4 gap-3 sm:grid-cols-6 sm:gap-4 md:grid-flow-col md:grid-cols-none md:grid-rows-2 md:gap-x-5 md:gap-y-3 md:mt-5 lg:gap-x-10'}>
        {buttons}
      </div>
      <div className={'grid grid-cols-3 gap-x-4 gap-y-2'}>
        <ParameterKnob
          label="Speed"
          theme="pink"
          size={'medium'}
          trackName={SAMPLER_TRACK_NAME}
          processorName={SAMPLER_PROC_NAME}
          parameterName={`Speed`}
        />
        <ParameterKnob
          label="Low Cut"
          theme="stone"
          size={'medium'}
          trackName={SAMPLER_TRACK_NAME}
          processorName={SAMPLER_PROC_NAME}
          parameterName={`LowCut Freq`}
        />
        <ParameterKnob
          label="Gain"
          theme="green"
          size={'medium'}
          trackName={SAMPLER_TRACK_NAME}
          processorName={SAMPLER_PROC_NAME}
          parameterName={`Gain`}
        />
        <ParameterKnob
          label="Delay"
          theme="stone"
          size={'medium'}
          trackName={SAMPLER_TRACK_NAME}
          processorName={'sampler_echo_send'}
          parameterName={`gain`}
        />
        <ParameterKnob
          label="Reverb"
          theme="stone"
          size={'medium'}
          trackName={SAMPLER_TRACK_NAME}
          processorName={'sampler_verb_send'}
          parameterName={`gain`}
        />
        <ParameterKnob
          label="Grain"
          theme="stone"
          size={'medium'}
          trackName={SAMPLER_TRACK_NAME}
          processorName={'sampler_grain_send'}
          parameterName={`gain`}
        />
      </div>
    </div>
  );
}