// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import * as React from "react";
import {toast} from "sonner";
import {SamplerUI} from "@/components/PreampModules/SamplerModule/SamplerSettings/SamplerUI.tsx";
import type {SampleDetails} from "@/components/PreampModules/SamplerModule/SamplerSettings/SampleDetails.ts";
import {
    deleteSample,
    ejectSlot,
    fetchLibrary,
    fetchLoaded,
    loadToSlot,
    NUM_SLOTS,
    setSlotLoop,
    uploadSamples,
    type LibraryEntry,
} from "@/lib/samplerApi.ts";
import {setParam} from "@/lib/sushi.ts";
import {SAMPLER_TRACK_NAME} from "@/components/PreampModules/SamplerModule/SamplerContents.tsx";
import {useSamplePreview} from "@/lib/samplePreview.ts";
import {onSampleChange} from "@/lib/sampleEvents.ts";

function toDetails(e: LibraryEntry, isPlaying = false): SampleDetails {
    return {
        fileName: e.filename,
        durationSeconds: e.durationSeconds,
        sizeKB: e.sizeKb,
        isPlaying,
        isLooping: e.loop,
        error: e.error,
        errorReason: e.errorReason,
    };
}

export function SamplerSettingsContents() {
    const [library, setLibrary] = React.useState<SampleDetails[]>([]);
    const [slots, setSlots] = React.useState<(SampleDetails | null)[]>(Array(NUM_SLOTS).fill(null));
    const busyRef = React.useRef(false);
    const {playingFile, toggle} = useSamplePreview();

    const refresh = React.useCallback(async () => {
        const [lib, loaded] = await Promise.all([fetchLibrary(), fetchLoaded()]);
        setLibrary(lib.map((e) => toDetails(e)));
        setSlots(loaded.map((e) => (e ? toDetails(e) : null)));
        return loaded;
    }, []);

    React.useEffect(() => {
        refresh().catch((e) => toast.error(`Sampler: ${e.message ?? e}`));
    }, [refresh]);

    // Live cross-client sync: any client's load/eject/loop/upload/delete pushes a
    // "changed" event over /ws/samples; refetch library + loaded slots.
    React.useEffect(() => {
        const off = onSampleChange(() => { refresh().catch(() => {}); });
        return off;
    }, [refresh]);

    /** Run a config mutation, then refresh the views. `verify` can inspect the
     *  freshly-loaded slots and return an error message (e.g. the engine failed
     *  to decode the just-loaded sample), shown instead of the success toast. */
    const mutateAndReload = async (
        label: string,
        mutation: () => Promise<void>,
        verify?: (loaded: (LibraryEntry | null)[]) => string | null,
    ) => {
        if (busyRef.current) return;
        busyRef.current = true;
        try {
            await mutation();
            // The bridge live-reloads the native engine after each config write
            // (api_load/eject/set_loop → reload sentinel); no client call needed.
            const loaded = await refresh();
            const err = verify?.(loaded) ?? null;
            if (err) toast.error(err);
            else toast.success(label);
        } catch (e: any) {
            toast.error(`${label} failed: ${e?.message ?? e}`);
        } finally {
            busyRef.current = false;
        }
    };

    const handleUpload = async (files: File[]) => {
        try {
            const {accepted, rejected} = await uploadSamples(files);
            await refresh();
            if (accepted > 0) toast.success(`${accepted} sample${accepted > 1 ? 's' : ''} uploaded`);
            for (const r of rejected) toast.error(`${r.name}: ${r.reason}`);
        } catch (e: any) {
            toast.error(`Upload failed: ${e?.message ?? e}`);
        }
    };

    const handlePlaySlot = (index: number) => {
        const slot = slots[index];
        if (slot) toggle(slot.fileName);
    };

    const handleToggleLoop = async (index: number) => {
        const slot = slots[index];
        if (!slot) return;
        const next = !slot.isLooping;
        // Live on the running plugin…
        setParam(SAMPLER_TRACK_NAME, 'SampleTower', `Loop ${index + 1}`, next ? 1 : 0);
        // …and persisted so it survives the next reload.
        try {
            await setSlotLoop(index, next);
            setSlots((prev) => prev.map((s, i) => (i === index && s ? {...s, isLooping: next} : s)));
        } catch (e: any) {
            toast.error(`Loop: ${e?.message ?? e}`);
        }
    };

    const loadedFilenames = React.useMemo(
        () => new Set(slots.filter((s): s is SampleDetails => s !== null).map((s) => s.fileName)),
        [slots],
    );

    return (
        <div className="h-full flex flex-col min-h-0">
            <SamplerUI
                slots={slots.map((s) => (s ? {...s, isPlaying: playingFile === s.fileName} : null))}
                library={library.map((s) => ({...s, isPlaying: playingFile === s.fileName}))}
                onUpload={(files) => void handleUpload(files)}
                onPlaySlot={handlePlaySlot}
                onPlayLibrary={(fileName) => toggle(fileName)}
                onLoadToSlot={(slotIndex, sample) =>
                    void mutateAndReload(
                        `"${sample.fileName}" → slot ${slotIndex + 1}`,
                        () => loadToSlot(sample.fileName, slotIndex),
                        (loaded) => {
                            const s = loaded[slotIndex];
                            return s?.error
                                ? `Slot ${slotIndex + 1} : ${s.errorReason ?? 'failed to load'}`
                                : null;
                        },
                    )}
                onEjectSlot={(index) =>
                    void mutateAndReload(`Slot ${index + 1} ejected`, () => ejectSlot(index))}
                onToggleLoop={(index) => void handleToggleLoop(index)}
                loadedFilenames={loadedFilenames}
                onDeleteSample={(fileName) =>
                    void mutateAndReload(`"${fileName}" deleted`, () => deleteSample(fileName))}
            />
        </div>
    );
}
