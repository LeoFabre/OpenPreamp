// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import * as React from "react";
import {toast} from "sonner";
import {sampleFileUrl} from "@/lib/samplerApi";

// One shared <audio> element so only a single preview plays at a time.
let audioEl: HTMLAudioElement | null = null;
let currentFile: string | null = null;
const listeners = new Set<() => void>();

function notify() {
    listeners.forEach((l) => l());
}

function setCurrent(f: string | null) {
    currentFile = f;
    notify();
}

function getAudio(): HTMLAudioElement {
    if (!audioEl) {
        audioEl = new Audio();
        audioEl.addEventListener("ended", () => setCurrent(null));
        audioEl.addEventListener("error", () => {
            const f = currentFile;
            setCurrent(null);
            if (f) toast.error(`Impossible de lire "${f}" dans le navigateur`);
        });
    }
    return audioEl;
}

/** Play `filename`, or stop if it is already the one playing. */
export function togglePreview(filename: string): void {
    const a = getAudio();
    if (currentFile === filename) {
        a.pause();
        setCurrent(null);
        return;
    }
    a.src = sampleFileUrl(filename);
    setCurrent(filename);
    void a.play().catch((err: unknown) => {
        // AbortError is normal when src is swapped quickly; real load failures fire 'error'.
        if ((err as {name?: string})?.name !== "AbortError") setCurrent(null);
    });
}

/** Subscribe a component to preview-state changes. */
export function useSamplePreview(): {
    playingFile: string | null;
    toggle: (filename: string) => void;
} {
    const [, force] = React.useReducer((n: number) => n + 1, 0);
    React.useEffect(() => {
        listeners.add(force);
        return () => {
            listeners.delete(force);
        };
    }, []);
    return {playingFile: currentFile, toggle: togglePreview};
}
