// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import {create} from 'zustand';

// Processor -> track map published by the sushi registry at hydration
// (processor names are unique engine-wide). Param store keys are
// "<track>.<proc>.<param>", but the track a processor lives on is incidental
// addressing — modules for new graph nodes resolve it here instead of
// hardcoding it, so config-side track renames don't break the UI.
type ProcTrackState = {
    trackByProc: Record<string, string>;
    setAll: (m: Record<string, string>) => void;
};

export const useProcTrackStore = create<ProcTrackState>((set) => ({
    trackByProc: {},
    setAll: (m) => set({trackByProc: m}),
}));

/** Track a processor lives on, per the live registry; `fallback` until hydrated. */
export function useProcessorTrack(processorName: string, fallback: string): string {
    const track = useProcTrackStore((s) => s.trackByProc[processorName]);
    return track ?? fallback;
}
