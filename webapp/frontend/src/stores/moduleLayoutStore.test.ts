// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import {describe, expect, it, vi} from 'vitest';

// Node has no usable localStorage (the store persists to it): an in-memory one, before the store loads.
vi.hoisted(() => {
    const m = new Map<string, string>();
    Object.defineProperty(globalThis, 'localStorage', {configurable: true, value: {
        getItem: (k: string) => m.get(k) ?? null,
        setItem: (k: string, v: string) => void m.set(k, v),
        removeItem: (k: string) => void m.delete(k),
    }});
});
import {MODULE_IDS} from '@/lib/moduleIds';
import {resolveOrder, useModuleLayoutStore} from './moduleLayoutStore';

describe('resolveOrder', () => {
    it('keeps the default order when nothing is saved', () => {
        expect(resolveOrder([])).toEqual([...MODULE_IDS]);
    });
    it('drops unknown ids and keeps the saved order', () => {
        const saved = ['reverb', 'gone', ...MODULE_IDS.filter((m) => m !== 'reverb')];
        expect(resolveOrder(saved)[0]).toBe('reverb');
        expect(resolveOrder(saved)).not.toContain('gone');
        expect(resolveOrder(saved)).toHaveLength(MODULE_IDS.length);
    });
    it('inserts a module missing from an older save after its default predecessor', () => {
        const saved = MODULE_IDS.filter((m) => m !== 'echo').reverse();
        const out = resolveOrder(saved);
        expect(out.indexOf('echo')).toBe(out.indexOf('bigknob') + 1);
    });
});

describe('moduleLayoutStore', () => {
    it('moves, hides and resets', () => {
        const s = useModuleLayoutStore.getState();
        s.reset();
        s.move('siren', -1);
        expect(resolveOrder(useModuleLayoutStore.getState().order).slice(0, 2)).toEqual(['siren', 'sampler']);
        s.move('siren', -1); // already first: no-op
        expect(resolveOrder(useModuleLayoutStore.getState().order)[0]).toBe('siren');
        s.setHidden('reverb', true);
        expect(useModuleLayoutStore.getState().hidden).toEqual(['reverb']);
        s.setHidden('reverb', false);
        s.reset();
        expect(useModuleLayoutStore.getState().order).toEqual([...MODULE_IDS]);
    });
});
