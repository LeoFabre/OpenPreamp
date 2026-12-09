// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// Pure MIDI-learn rules, shared by the in-context learn mode and the Settings > MIDI tab.
// Type-only imports, so `node src/lib/midiLearnPolicy.test.ts` runs it without a bundler.
import type {MidiBinding, MidiMap, MidiSource, MidiTarget} from './midiApi.ts';

export function sameSource(a: MidiSource, b: MidiSource): boolean {
    return a.device === b.device && a.type === b.type && a.channel === b.channel && a.number === b.number;
}

/**
 * The map after learning `binding`. Default (Ableton): one source <-> one target, so the new binding
 * evicts every binding on the same source OR the same target. `allowMulti`: only an identical pair is
 * replaced, so a source can drive several targets and a target can have several sources.
 * Returns the SAME map object when nothing changes (the pair is already bound), so a controller that
 * keeps sending after the capture does not trigger a save per message.
 */
export function applyLearn(map: MidiMap, binding: MidiBinding, allowMulti: boolean): MidiMap {
    const pair = (b: MidiBinding) => b.target === binding.target && sameSource(b.source, binding.source);
    const evicted = allowMulti
        ? pair
        : (b: MidiBinding) => b.target === binding.target || sameSource(b.source, binding.source);
    const kept = map.mappings.filter((b) => !evicted(b));
    const existing = map.mappings.find(pair);   // re-learning a pair keeps its mode/range
    if (existing && kept.length === map.mappings.length - 1) return map;
    return {...map, mappings: [...kept, existing ?? binding]};
}

/** "Siren · Volume" for a target name, the raw name when no control shows it. */
export function targetLabel(targets: MidiTarget[], name: string): string {
    const t = targets.find((x) => x.name === name && x.processor);
    return t ? `${t.processor} · ${t.parameter}` : name;
}

/** Short source tag for badges: "CC21", "N36". */
export function sourceTag(s: MidiSource): string {
    return `${s.type === 'cc' ? 'CC' : 'N'}${s.number}`;
}
