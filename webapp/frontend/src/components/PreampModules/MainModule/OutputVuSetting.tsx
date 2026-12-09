// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// Main Module settings › Meters: what the two output VU bars show, on screen AND on the faceplate.
// A device setting (ParamId::LED_VU_MODE on the `surface` processor, saved by the bridge in surface.json,
// never in a preset), carried to the Pico in MeterFrame flags bit 1 (protocol v5).
import clsx from 'clsx';
import {setParam} from '@/lib/sushi';
import {type OutputVuMode, useOutputVuMode} from '@/lib/meterPalette';

const OPTIONS: {value: OutputVuMode; v01: number; label: string; hint: string}[] = [
    {value: 'master-stereo', v01: 0, label: 'Master stereo', hint: 'Left bar master L, right bar master R, the booth level on its LED'},
    {value: 'master-booth', v01: 1, label: 'Master | Booth', hint: 'Left bar master, right bar booth, each with its own limiter'},
];

export function OutputVuSetting() {
    const mode = useOutputVuMode();
    return (
        <div className="flex flex-col gap-2">
            <div className="flex flex-col gap-1">
                <span className="text-sm font-medium">Output VUs</span>
                <span className="text-xs opacity-60">
                    What the two bars around the Master pot show, here and on the faceplate. Level on top,
                    limiter gain reduction below.
                </span>
            </div>
            <div className="flex flex-wrap gap-1" role="radiogroup" aria-label="Output VUs">
                {OPTIONS.map((o) => (
                    <button
                        key={o.value}
                        type="button"
                        role="radio"
                        aria-checked={mode === o.value}
                        title={o.hint}
                        onClick={() => setParam('surface', 'surface', 'LED VU Mode', o.v01)}
                        className={clsx('rounded border px-2 py-1 text-xs',
                            mode === o.value ? 'border-primary bg-primary/15 text-foreground' : 'border-border text-muted-foreground')}
                    >
                        {o.label}
                    </button>
                ))}
            </div>
        </div>
    );
}
