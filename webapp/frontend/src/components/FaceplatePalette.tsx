// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import {setParam} from '@/lib/sushi';
import {makeKey, useParamStore} from '@/stores/paramStore';

/**
 * Faceplate palette (ParamId::LED_COLOR_* / LED_CLIP_MODE, 2026-11-14): a DEVICE setting like the LED
 * brightness — the engine holds it, the bridge saves it in surface.json and replays it at every
 * connection. Each colour travels packed as rgb24 / 2^24 (exact in float32 both ways).
 */
const TRACK = 'surface';
const PROC = 'surface';
const SCALE = 16777216; // 2^24

const COLOURS = [
    {param: 'LED Color Green', label: 'Green', def: 0x00ff00},
    {param: 'LED Color Amber', label: 'Orange', def: 0xff6000},
    {param: 'LED Color Red', label: 'Red', def: 0xff0000},
    {param: 'LED Color GR', label: 'Gain reduction', def: 0xff6000},
    {param: 'LED Color Clip', label: 'Clip', def: 0xffffff},
] as const;

const CLIP_MODES = [
    {value: 0, label: 'Off'},
    {value: 0.5, label: 'Last segment'},
    {value: 1, label: 'Full bar'},
] as const;

const toHex = (v01: number | undefined, def: number) => {
    const rgb = typeof v01 === 'number' && Number.isFinite(v01)
        ? Math.min(0xffffff, Math.max(0, Math.floor(v01 * SCALE)))
        : def;
    return '#' + rgb.toString(16).padStart(6, '0');
};
const fromHex = (hex: string) => parseInt(hex.slice(1), 16) / SCALE;

function ColourRow({param, label, def}: {param: string; label: string; def: number}) {
    const v01 = useParamStore((s) => s.values[makeKey(TRACK, PROC, param)]?.v01);
    return (
        <label className="flex items-center justify-between gap-2 px-2 py-1 text-xs text-muted-foreground">
            <span>{label}</span>
            <input
                type="color"
                aria-label={`${label} LED colour`}
                className="h-6 w-10 cursor-pointer rounded border border-border bg-transparent p-0"
                value={toHex(v01, def)}
                onChange={(e) => setParam(TRACK, PROC, param, fromHex(e.target.value))}
            />
        </label>
    );
}

export function FaceplatePalette() {
    const clip = useParamStore((s) => s.values[makeKey(TRACK, PROC, 'LED Clip Mode')]?.v01) ?? 0;
    const reset = () => {
        for (const c of COLOURS) setParam(TRACK, PROC, c.param, c.def / SCALE);
        setParam(TRACK, PROC, 'LED Clip Mode', 0);
    };
    return (
        <div className="py-1">
            {COLOURS.map((c) => <ColourRow key={c.param} {...c} />)}
            <div className="px-2 pt-2 pb-1 text-xs text-muted-foreground">Clip white</div>
            <div className="flex gap-1 px-2 pb-1" role="radiogroup" aria-label="Clip white mode">
                {CLIP_MODES.map((m) => {
                    const on = Math.abs(clip - m.value) < 0.25;
                    return (
                        <button
                            key={m.value}
                            type="button"
                            role="radio"
                            aria-checked={on}
                            className={`flex-1 rounded border px-1 py-0.5 text-[11px] ${on ? 'border-primary bg-primary/15 text-foreground' : 'border-border text-muted-foreground'}`}
                            onClick={() => setParam(TRACK, PROC, 'LED Clip Mode', m.value)}
                        >
                            {m.label}
                        </button>
                    );
                })}
            </div>
            <button
                type="button"
                className="mx-2 mt-1 text-[11px] text-muted-foreground underline underline-offset-2 hover:text-foreground"
                onClick={reset}
            >
                Reset colours
            </button>
        </div>
    );
}
