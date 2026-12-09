// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// ParameterSwitch.tsx
import * as React from 'react';
import { Switch } from '@/components/ui/switch.tsx';
import { Label } from '@/components/ui/label.tsx';
import clsx from 'clsx';
import { useParameterControl } from '@/hooks/useParameterControl.ts';
import { makeKey, useParamStore } from '@/stores/paramStore.ts';
import {MidiLearnOverlay} from '@/components/PreampModules/MidiModule/MidiLearnOverlay.tsx';

type ParameterSwitchProps = {
  label: string;
  trackName: string;
  processorName: string;
  parameterName: string;
  defaultChecked?: boolean;
  sendUpdates?: boolean;
  logChange?: boolean;
  valueExternal01?: number;
  className?: string;
  labelClassName?: string;
  /** Affiche le switch en vertical si true */
  isVertical?: boolean;
  /** Classe de la "case" du switch vertical (défaut w-[1.15rem] h-8). Permet de
   *  matcher la hauteur d'un contrôle voisin (ex: boutons h-12 lg:h-16) pour que
   *  le switch s'aligne verticalement sur eux au lieu de coller en bas de ligne. */
  verticalSlotClassName?: string;
  /** Libellé affiché de l'autre côté quand le switch est off */
  offLabel?: string;
};

export function ParameterSwitch({
  label,
  trackName,
  processorName,
  parameterName,
  defaultChecked = false,
  sendUpdates = true,
  logChange = false,
  valueExternal01,
  className,
  labelClassName,
  isVertical = false,
  verticalSlotClassName = 'w-[1.15rem] h-8',
  offLabel,
}: ParameterSwitchProps) {
  const valueDefault = defaultChecked ? 1 : 0;

  // Get value from paramStore
  const key = makeKey(trackName, processorName, parameterName);
  const entry = useParamStore(s => s.values[key]);
  const valueExternal = typeof entry?.v01 === 'number' ? entry.v01 : valueExternal01 ?? valueDefault;

  const { valueRaw, setValueRaw } = useParameterControl({
    trackName,
    processorName,
    parameterName,
    valueDefault,
    sendUpdates,
    logChange,
    externalValue: valueExternal,
    externalLerpMs: 0,   // switch discret → jump immédiat, pas de lerp
  });

  const checked = (valueRaw ?? 0) >= 0.5;
  const onCheckedChange = (next: boolean) => setValueRaw(next ? 1 : 0);

  const id = React.useId();

  return (
    <div
      className={clsx(
        'relative flex items-center',
        // Vertical: tight gap-1 (matches caption→control spacing of neighbouring
        // controls like arcade buttons); horizontal keeps gap-2.
        isVertical ? 'flex-col gap-1' : 'gap-2',
        className,
      )}
    >
      <Label
        htmlFor={id}
        className={clsx(
          'text-sm text-foreground/80 select-none',
          labelClassName,
        )}
      >
        {label}
      </Label>
      {isVertical ? (
        // A CSS rotate leaves the switch's wide (w-8) bounding box in place, so
        // flex centering aligns that box — not the visually-narrow rotated
        // switch. Wrap it in a box sized to the post-rotation footprint (w/h
        // swapped: w-[1.15rem] × h-8) so the switch actually centers in the column.
        <div className={clsx('flex items-center justify-center', verticalSlotClassName)}>
          <Switch id={id} checked={checked} onCheckedChange={onCheckedChange} className="rotate-90" />
        </div>
      ) : (
        <Switch id={id} checked={checked} onCheckedChange={onCheckedChange} />
      )}
      {offLabel && (
        <Label
          htmlFor={id}
          className={clsx('text-sm text-foreground/60 select-none', labelClassName)}
        >
          {offLabel}
        </Label>
      )}
      <MidiLearnOverlay processorName={processorName} parameterName={parameterName} />
    </div>
  );
}
