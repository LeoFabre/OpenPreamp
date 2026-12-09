// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// The web meters wear the FACEPLATE palette (Settings › Faceplate: LED_COLOR_* on the `surface`
// processor), so what the screen shows and what the LEDs show are the same colours. Zones follow
// the Pico's renderer (firmware/control_surface/src/pure/render.c, zone_color): of 18 segments,
// the first 13 are green, the next 3 amber, the last 2 red.
import * as React from 'react';
import {makeKey, useParamStore} from '@/stores/paramStore';

const TRACK = 'surface';
const PROC = 'surface';
const SCALE = 16777216; // 2^24: each colour travels as rgb24 / 2^24

export const AMBER_FROM = 13 / 18;
export const RED_FROM = 16 / 18;

export type MeterPalette = {green: string; amber: string; red: string; gr: string; clip: string};

const DEFS: Record<keyof MeterPalette, [string, number]> = {
    green: ['LED Color Green', 0x00ff00],
    amber: ['LED Color Amber', 0xff6000],
    red: ['LED Color Red', 0xff0000],
    gr: ['LED Color GR', 0xff6000],
    clip: ['LED Color Clip', 0xffffff],
};

function hex(v01: number | undefined, def: number): string {
    const rgb = typeof v01 === 'number' && Number.isFinite(v01)
        ? Math.min(0xffffff, Math.max(0, Math.floor(v01 * SCALE)))
        : def;
    return '#' + rgb.toString(16).padStart(6, '0');
}

function read(values: ReturnType<typeof useParamStore.getState>['values']): MeterPalette {
    const out = {} as MeterPalette;
    for (const k of Object.keys(DEFS) as (keyof MeterPalette)[]) {
        const [param, def] = DEFS[k];
        out[k] = hex(values[makeKey(TRACK, PROC, param)]?.v01, def);
    }
    return out;
}

/** The palette, re-rendering only when one of the five colours changes. */
export function useMeterPalette(): MeterPalette {
    const key = useParamStore((s) => {
        const p = read(s.values);
        return `${p.green}|${p.amber}|${p.red}|${p.gr}|${p.clip}`;
    });
    return React.useMemo(() => {
        const [green, amber, red, gr, clip] = key.split('|');
        return {green, amber, red, gr, clip};
    }, [key]);
}

export type ClipMode = 'off' | 'last' | 'full';

/** 'LED Clip Mode' (0 off, 0.5 last segment, 1 full bar), as the faceplate reads it. */
export function useClipMode(): ClipMode {
    const v = useParamStore((s) => s.values[makeKey(TRACK, PROC, 'LED Clip Mode')]?.v01) ?? 0;
    return v >= 0.75 ? 'full' : v >= 0.25 ? 'last' : 'off';
}

/** Colour of a single LED for a 0..1 level ratio (same zones as the bars). */
export function levelColor(p: MeterPalette, ratio: number): string {
    return ratio >= RED_FROM ? p.red : ratio >= AMBER_FROM ? p.amber : p.green;
}

/** Hard-stop zone gradient for a level bar, `dir` = CSS direction ('to top', 'to right', 'to left'). */
export function levelGradient(p: MeterPalette, dir: string): string {
    const a = (AMBER_FROM * 100).toFixed(1), r = (RED_FROM * 100).toFixed(1);
    return `linear-gradient(${dir}, ${p.green} 0%, ${p.green} ${a}%, ${p.amber} ${a}%, ${p.amber} ${r}%, ${p.red} ${r}%, ${p.red} 100%)`;
}

export type OutputVuMode = 'master-stereo' | 'master-booth';

/** 'LED VU Mode' (ParamId::LED_VU_MODE, a device setting the Pico reads too): 0 master stereo, 1 master | booth. */
export function useOutputVuMode(): OutputVuMode {
    const v = useParamStore((s) => s.values[makeKey(TRACK, PROC, 'LED VU Mode')]?.v01) ?? 0;
    return v >= 0.5 ? 'master-booth' : 'master-stereo';
}
