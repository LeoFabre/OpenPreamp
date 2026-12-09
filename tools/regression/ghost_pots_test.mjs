// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// Ghost needle, pure logic. Run: node tools/regression/ghost_pots_test.mjs
import test from 'node:test';
import assert from 'node:assert/strict';
import {GHOST_POTS, GHOST_MIN_GAP, ghostLocation, knownPosition, ghostToShow}
    from '../../webapp/frontend/src/lib/ghostPots.ts';

test('65 pots, every knob at most once', () => {
    assert.equal(GHOST_POTS.length, 65);
    assert.equal(new Set(GHOST_POTS.map(([a, b]) => `${a}/${b}`)).size, 65);
});
test('slots: first, boundary, last', () => {
    assert.deepEqual(ghostLocation('input_strip', 'Gain'), {slot: 17, offset: 0});
    assert.deepEqual(ghostLocation('input_strip_b', 'EQ Low'), {slot: 18, offset: 1});   // pot 9
    assert.deepEqual(ghostLocation('master_out', 'Gain'), {slot: 24, offset: 7});        // pot 63
    assert.deepEqual(ghostLocation('booth_out', 'Gain'), {slot: 25, offset: 0});         // pot 64
});
test('a knob with no pot has no ghost', () => {
    assert.equal(ghostLocation('parametric_eq', 'Band 1 Freq'), null);
    assert.equal(ghostLocation('siren', 'Volume'), null);
});
test('unknown positions are refused', () => {
    for (const bad of [-1, NaN, Infinity, 1.01]) assert.equal(knownPosition(bad), null);
    for (const ok of [0, 0.5, 1]) assert.equal(knownPosition(ok), ok);
});
test('shown only beyond the takeover gap', () => {
    assert.equal(ghostToShow(null, 0.5), null);
    assert.equal(ghostToShow(0.5, 0.5), null);
    assert.equal(ghostToShow(0.5 + GHOST_MIN_GAP / 2, 0.5), null);
    assert.equal(ghostToShow(0.3, 0.7), 0.3);
    assert.equal(ghostToShow(0, 1), 0);                 // 0 is a position, not "nothing"
});
