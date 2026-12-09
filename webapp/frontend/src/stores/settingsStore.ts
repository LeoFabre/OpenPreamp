// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import {create} from 'zustand';
import {persist} from 'zustand/middleware';

/**
 * User-facing app settings, persisted in localStorage. Built for weak phones
 * on congested venue wifi: meters can be disabled outright, or their network
 * (stream) and render (display) rates lowered independently.
 *
 * `src/lib/meters.ts` subscribes to this store — toggling `metersEnabled` or
 * `metersStreamHz` takes effect live (socket opens/closes/reconnects), no
 * page reload. `metersDisplayHz` is read by meter components' rAF loops.
 */

export const STREAM_HZ_CHOICES = [60, 30, 15, 5] as const;
export const DISPLAY_HZ_CHOICES = [60, 30, 10] as const;

export type StreamHz = (typeof STREAM_HZ_CHOICES)[number];
export type DisplayHz = (typeof DISPLAY_HZ_CHOICES)[number];

type SettingsState = {
    /** When false the meters WebSocket is never opened and meters render dark. */
    metersEnabled: boolean;
    /** Server push rate, sent as `?hz=` on the /ws/meters URL (bridge clamps to its cap). */
    metersStreamHz: StreamHz;
    /** Meter render rate; 60 = uncapped rAF, lower values skip frames. */
    metersDisplayHz: DisplayHz;
    setMetersEnabled: (v: boolean) => void;
    setMetersStreamHz: (v: StreamHz) => void;
    setMetersDisplayHz: (v: DisplayHz) => void;
    /** MIDI learn: false = Ableton (one source <-> one target), true = many-to-many. Editing policy only. */
    midiAllowMulti: boolean;
    setMidiAllowMulti: (v: boolean) => void;
};

export const useSettingsStore = create<SettingsState>()(
    persist(
        (set) => ({
            metersEnabled: true,
            metersStreamHz: 30,
            metersDisplayHz: 60,
            setMetersEnabled: (metersEnabled) => set({metersEnabled}),
            setMetersStreamHz: (metersStreamHz) => set({metersStreamHz}),
            setMetersDisplayHz: (metersDisplayHz) => set({metersDisplayHz}),
            midiAllowMulti: false,
            setMidiAllowMulti: (midiAllowMulti) => set({midiAllowMulti}),
        }),
        {name: 'nexus-settings'},
    ),
);
