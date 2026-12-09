// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// Stable ids of the page's modules, in their default order. Persisted (stores/moduleLayoutStore.ts): never
// rename one, append new ones where they belong in the default order.
export const MODULE_IDS = [
    'sampler', 'siren', 'main', 'parametric-eq', 'bigknob', 'echo', 'subroar', 'reverb', 'grain-delay',
] as const;
export type ModuleId = (typeof MODULE_IDS)[number];

export const MODULE_LABELS: Record<ModuleId, string> = {
    'sampler': 'Sampler',
    'siren': 'NJD Siren',
    'main': 'Main Module',
    'parametric-eq': 'Parametric EQ',
    'bigknob': 'Big Knob Filter',
    'echo': 'Dubwize Echo',
    'subroar': 'Sub Roar',
    'reverb': 'Reverb',
    'grain-delay': 'Grain Delay',
};

/** The DOM id of a module's wrapper in App.tsx, the target of the header's module buttons (ModuleJumpBar). */
export const moduleAnchorId = (id: ModuleId) => `module-${id}`;
