// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import {create} from 'zustand';
import type {MidiMap, MidiTarget} from '@/lib/midiApi.ts';

/** A control picked in MIDI learn mode, and the element its popover anchors to. */
export type LearnSelection = {processor: string; parameter: string; target: string; el: HTMLElement};

/**
 * In-context MIDI learn mode (navbar MIDI button). Controls read it to draw their overlay and badge;
 * `MidiLearnMode` owns the side effects (bridge learn gate, event stream, saves). Not persisted.
 */
type MidiLearnState = {
    active: boolean;
    selected: LearnSelection | null;
    targets: MidiTarget[];
    map: MidiMap;
    setActive: (v: boolean) => void;
    select: (s: LearnSelection | null) => void;
    setTargets: (t: MidiTarget[]) => void;
    setMap: (m: MidiMap) => void;
};

export const useMidiLearnStore = create<MidiLearnState>()((set) => ({
    active: false,
    selected: null,
    targets: [],
    map: {schema_version: 1, mappings: []},
    setActive: (active) => set(active ? {active} : {active, selected: null}),
    select: (selected) => set({selected}),
    setTargets: (targets) => set({targets}),
    setMap: (map) => set({map}),
}));

/** The MIDI target name a control (processor + parameter) writes, or undefined if none. */
export function findTarget(targets: MidiTarget[], processor: string, parameter: string): string | undefined {
    return targets.find((t) => t.processor === processor && t.parameter === parameter)?.name;
}
