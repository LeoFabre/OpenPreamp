// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// The order and visibility of the modules on the page (Settings › Display › Modules). Per browser
// (localStorage), like the other display settings: a phone at the desk and the PC can each keep their own
// layout. A hidden module is not mounted at all, so it costs nothing (no meters, no param subscriptions);
// the engine keeps running it, hiding is display only.
//
// Stored as ids, reconciled with the registry (lib/modules.tsx) on every read: a module added in a later
// version shows up at its default place, an id that no longer exists is dropped.
import {create} from 'zustand';
import {persist} from 'zustand/middleware';
import {MODULE_IDS, type ModuleId} from '@/lib/moduleIds';

type LayoutState = {
    order: string[];
    hidden: string[];
    move: (id: ModuleId, delta: -1 | 1) => void;
    setHidden: (id: ModuleId, hidden: boolean) => void;
    reset: () => void;
};

/** The saved order, valid ids only, new modules inserted after the module that precedes them by default. */
export function resolveOrder(saved: readonly string[]): ModuleId[] {
    const known = new Set<string>(MODULE_IDS);
    const out = saved.filter((id): id is ModuleId => known.has(id));
    const seen = new Set<string>(out);
    MODULE_IDS.forEach((id, i) => {
        if (seen.has(id)) return;
        const prev = i > 0 ? out.indexOf(MODULE_IDS[i - 1]) : -1;
        out.splice(prev + 1, 0, id);
        seen.add(id);
    });
    return out;
}

export const useModuleLayoutStore = create<LayoutState>()(
    persist(
        (set, get) => ({
            order: [...MODULE_IDS],
            hidden: [],
            move: (id, delta) => {
                const order = resolveOrder(get().order);
                const i = order.indexOf(id), j = i + delta;
                if (i < 0 || j < 0 || j >= order.length) return;
                [order[i], order[j]] = [order[j], order[i]];
                set({order});
            },
            setHidden: (id, hidden) => {
                const rest = get().hidden.filter((h) => h !== id);
                set({hidden: hidden ? [...rest, id] : rest});
            },
            reset: () => set({order: [...MODULE_IDS], hidden: []}),
        }),
        {name: 'openpreamp-module-layout'},
    ),
);

/** The modules to render, in order, hidden ones left out. */
export function useVisibleModules(): ModuleId[] {
    const order = useModuleLayoutStore((s) => s.order);
    const hidden = useModuleLayoutStore((s) => s.hidden);
    return resolveOrder(order).filter((id) => !hidden.includes(id));
}
