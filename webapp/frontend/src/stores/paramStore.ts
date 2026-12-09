// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import {create} from 'zustand';

export type Key = string; // "track.proc.param"

export type ParamValue = {
    v01?: number;
    formatted?: string;
    domain?: number;
    unit?: string;
    /** Value captured at first hydration (sushi's initial_state) — double-click reset target. */
    default01?: number;
};

type ParamState = {
    values: Record<Key, ParamValue>;
    set: (key: Key, val: ParamValue) => void;
    setMany: (bulk: Record<Key, ParamValue>) => void;
    get: (key: Key) => ParamValue | undefined;
    get01: (key: Key) => number | undefined; // compat
    set01: (key: Key, v01: number) => void;  // compat
};

export const useParamStore = create<ParamState>((set, get) => ({
    values: {},
    set: (key, val) =>
        set((s) => ({values: {...s.values, [key]: {...(s.values[key] ?? {}), ...val}}})),
    setMany: (bulk) =>
        set((s) => {
            const next = {...s.values};
            for (const [k, v] of Object.entries(bulk)) {
                next[k] = {...(next[k] ?? {}), ...v};
            }
            return {values: next};
        }),
    get: (key) => get().values[key],
    // compat v01:
    get01: (key) => get().values[key]?.v01,
    set01: (key, v01) => set((s) => ({
        values: {...s.values, [key]: {...(s.values[key] ?? {}), v01}},
    })),
}));

export const makeKey = (track: string, proc: string, param: string) =>
    `${track}.${proc}.${param}`;
