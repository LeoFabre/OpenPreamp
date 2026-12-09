// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// Run: node src/lib/midiLearnPolicy.test.ts  (Node >= 23 strips the types itself)
import assert from 'node:assert/strict';
import type {MidiBinding, MidiMap} from './midiApi.ts';
import {applyLearn} from './midiLearnPolicy.ts';

const src = (number: number, device = 'APC40') => ({device, type: 'cc' as const, channel: 0, number});
const bind = (number: number, target: string, device?: string): MidiBinding =>
    ({source: src(number, device), target, mode: 'absolute', range: [0, 1]});
const mapOf = (...m: MidiBinding[]): MidiMap => ({schema_version: 1, mappings: m});
const pairs = (m: MidiMap) => m.mappings.map((b) => `${b.source.device}/${b.source.number}>${b.target}`);

// Ableton: learning CC21 on B moves it off A.
assert.deepEqual(pairs(applyLearn(mapOf(bind(21, 'a')), bind(21, 'b'), false)), ['APC40/21>b']);
// Ableton: a new source on an already-mapped target replaces the old source.
assert.deepEqual(pairs(applyLearn(mapOf(bind(21, 'a')), bind(22, 'a'), false)), ['APC40/22>a']);
// Multi: both kept, in both directions.
assert.deepEqual(pairs(applyLearn(mapOf(bind(21, 'a')), bind(21, 'b'), true)), ['APC40/21>a', 'APC40/21>b']);
assert.deepEqual(pairs(applyLearn(mapOf(bind(21, 'a')), bind(22, 'a'), true)), ['APC40/21>a', 'APC40/22>a']);
// Same pair again: no change, same object (no save), keeps the existing binding's options.
const relative = mapOf({...bind(21, 'a'), mode: 'relative', encoding: 'twos'});
assert.equal(applyLearn(relative, bind(21, 'a'), false), relative);
assert.equal(applyLearn(relative, bind(21, 'a'), true), relative);
// Same pair, but Ableton mode and another binding on that target: the other one goes.
const crowded = applyLearn(mapOf({...bind(21, 'a'), mode: 'relative', encoding: 'twos'}, bind(22, 'a')), bind(21, 'a'), false);
assert.deepEqual(pairs(crowded), ['APC40/21>a']);
assert.equal(crowded.mappings[0].mode, 'relative');
// Another device's CC21 is another source.
assert.deepEqual(pairs(applyLearn(mapOf(bind(21, 'a')), bind(21, 'b', 'LPD8'), false)), ['APC40/21>a', 'LPD8/21>b']);

console.log('midiLearnPolicy: ok');
