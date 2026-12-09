// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// The input noise gate's on/off button (story 2.4), shown only in the Main Module settings drawer,
// "Noise gate" tab, next to the fine settings (threshold, range, attack, hold, release): the strips
// carry no gate button (Leo, 2026-12-03).
//
// No LED of its own: the input's level LED (GainLevelLed, `gate` prop) turns violet while the gate
// is closed, one LED per input like on the faceplate. The button wears the same violet when on.
import clsx from 'clsx';
import {makeKey, useParamStore} from '@/stores/paramStore.ts';
import {setParam} from '@/lib/sushi.ts';
import {type GateInput, gateProcName} from '@/components/PreampModules/MainModule/gateShared.ts';

export function GateButton({trackName, input, className}: {trackName: string; input: GateInput; className?: string}) {
    const proc = gateProcName(input);
    const entry = useParamStore((s) => s.values[makeKey(trackName, proc, 'Enabled')]);
    const enabled = (entry?.v01 ?? entry?.default01 ?? 0) > 0.5;
    return (
        <button
            type="button"
            aria-pressed={enabled}
            aria-label={`Noise gate ${input.toUpperCase()} ${enabled ? 'on' : 'off'}`}
            title={enabled
                ? 'Noise gate on: the input LED turns violet while it is closed (settings: Main Module settings › Noise gate)'
                : 'Noise gate off'}
            onClick={() => setParam(trackName, proc, 'Enabled', enabled ? 0 : 1)}
            className={clsx(
                'relative rounded-full border px-2 py-0.5 text-[9px] font-semibold tracking-wider',
                "after:absolute after:-inset-2 after:content-['']",   // a finger-sized target, same look
                enabled ? 'border-[#a146ff]/70 text-[#c79bff] bg-[#a146ff]/15' : 'border-white/15 text-muted-foreground bg-black/20',
                className,
            )}
        >
            GATE
        </button>
    );
}
