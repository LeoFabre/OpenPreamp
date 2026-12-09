// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import React from 'react';
import { sendNoteOff, sendNoteOn } from '@/lib/sushi.ts';
import { ArcadeButton } from '@/components/controls/buttons/ArcadeButton.tsx';
import { SAMPLER_TRACK_NAME } from '@/components/PreampModules/SamplerModule/SamplerContents.tsx';

export function SamplerPad({
                             label,
                             note,
                             velocity = 127,
                             channel = 0,
                             variant,
                             className,
                           }: {
  label: React.ReactNode;
  note: number;
  velocity?: number;
  channel?: number;
  variant?: 'destructive';
  className?: string;
}) {
  return (
    <ArcadeButton
      label={label}
      color={variant === 'destructive' ? 'red' : 'violet'}
      className={className}
      onPressStart={() => sendNoteOn(SAMPLER_TRACK_NAME, note, velocity, channel)}
      onPressEnd={() => sendNoteOff(SAMPLER_TRACK_NAME, note, velocity, channel)}
    />
  );
}
