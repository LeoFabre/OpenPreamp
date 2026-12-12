// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// Run: node src/lib/desktopHost.test.ts  (Node >= 23 strips the types itself)
import assert from 'node:assert/strict';
import {audioStatusText, isDesktopHost, readHostEvent, type HostState} from './desktopHost.ts';

// Only the desktop window has IPlugSendMsg.
assert.equal(isDesktopHost(undefined), false);
assert.equal(isDesktopHost({}), false);
assert.equal(isDesktopHost({IPlugSendMsg: 'x'}), false);
assert.equal(isDesktopHost({IPlugSendMsg: () => {}}), true);

// Events: ours only.
assert.equal(readHostEvent(null), null);
assert.equal(readHostEvent({op: 'state'}), null);          // no version
assert.equal(readHostEvent({op: 'pong', version: 1}), null);
assert.equal(readHostEvent({op: 'devices', version: 1})?.op, 'devices');

const choice = {api: 'core', input: '', output: 'Scarlett 2i2', sampleRate: 48000, bufferFrames: 256};
const state = (audio: Partial<HostState['audio']>): HostState => ({
    op: 'state',
    version: 1,
    audio: {opening: false, running: true, error: '', note: '', choice, effective: choice, sampleRate: 48000,
        bufferFrames: 256, inputs: 2, outputs: 2, xruns: 0, ...audio},
    network: {exposed: false, busy: false, urls: ['http://127.0.0.1:8088/']},
    settings: {confirmQuit: true},
    app: {version: '1.0.0', about: '', updater: false},
});

// The status line.
assert.equal(audioStatusText(state({})), 'Scarlett 2i2  ·  2 in / 2 out  ·  48 kHz  ·  256 frames');
assert.equal(audioStatusText(state({xruns: 1, sampleRate: 44100})),
    'Scarlett 2i2  ·  2 in / 2 out  ·  44.1 kHz  ·  256 frames  ·  1 underrun');
assert.equal(audioStatusText(state({opening: true})), 'Opening the audio device…');
assert.equal(audioStatusText(state({running: false, error: 'Device gone.'})), 'Device gone.');
assert.equal(audioStatusText(state({running: false})), 'Audio is not running. Pick an output device.');

console.log('desktopHost: all assertions passed');
