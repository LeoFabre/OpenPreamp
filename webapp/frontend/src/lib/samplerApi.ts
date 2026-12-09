// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import {BRIDGE_URL} from '@/lib/sushi';
// Story 7.5 review: the whole sampler surface (library, load, eject, loop, upload, delete) used bare
// `fetch` — no credentials cross-origin, and no 401 handling, so an expired session made every sampler
// action fail as a generic error with no login prompt. `apiFetchAbsolute` adds both.
import {apiFetchAbsolute, probeSession} from '@/lib/auth';

// REST API hosted by nexus-bridge (see nexus-bridge/src/main.rs).
const API = `${BRIDGE_URL}/api/samples`;

export type LibraryEntry = {
    filename: string;
    loop: boolean;
    sizeKb: number;
    durationSeconds: number;
    // Engine-reported load failure for a slot (decode failed: too large for the
    // device RAM, corrupt, or missing). Only set on loaded slots, not library entries.
    error?: string;
    errorReason?: string;
};

export const NUM_SLOTS = 11;

async function getJson(url: string): Promise<any> {
    const res = await apiFetchAbsolute(url);
    if (!res.ok) throw new Error(`${url}: ${res.status} ${await res.text().catch(() => '')}`);
    return res.json();
}

async function postJson(url: string): Promise<any> {
    const res = await apiFetchAbsolute(url, {method: 'POST'});
    if (!res.ok) throw new Error(`${url}: ${res.status} ${await res.text().catch(() => '')}`);
    return res.json();
}

function toEntry(s: any): LibraryEntry {
    return {
        filename: s?.filename ?? '',
        loop: !!s?.loop,
        sizeKb: typeof s?.size_kb === 'number' ? s.size_kb : 0,
        durationSeconds: typeof s?.duration_seconds === 'number' ? s.duration_seconds : 0,
        error: typeof s?.error === 'string' ? s.error : undefined,
        errorReason: typeof s?.error_reason === 'string' ? s.error_reason : undefined,
    };
}

export async function fetchLibrary(): Promise<LibraryEntry[]> {
    const data = await getJson(`${API}/library`);
    return (data.samples ?? []).map(toEntry);
}

/** The 11 plugin slots; empty slots are null. */
export async function fetchLoaded(): Promise<(LibraryEntry | null)[]> {
    const data = await getJson(`${API}/loaded_samples`);
    const raw: any[] = data.samples ?? [];
    const slots: (LibraryEntry | null)[] = Array(NUM_SLOTS).fill(null);
    raw.slice(0, NUM_SLOTS).forEach((s, i) => {
        if (s?.filename) slots[i] = toEntry(s);
    });
    return slots;
}

export async function loadToSlot(filename: string, slot: number): Promise<void> {
    await postJson(`${API}/load?filename=${encodeURIComponent(filename)}&slot=${slot}`);
}

export async function ejectSlot(slot: number): Promise<void> {
    await postJson(`${API}/eject?slot=${slot}`);
}

export async function setSlotLoop(slot: number, loop: boolean): Promise<void> {
    await postJson(`${API}/set_loop?slot=${slot}&loop=${loop ? 1 : 0}`);
}

/** Decode an audio file in-browser to read its length (seconds). 0 on failure. */
async function decodeDurationSeconds(file: File): Promise<number> {
    try {
        const Ctx: typeof AudioContext | undefined =
            window.AudioContext || (window as any).webkitAudioContext;
        if (!Ctx) return 0;
        const ctx = new Ctx();
        try {
            const buf = await ctx.decodeAudioData(await file.arrayBuffer());
            return buf.duration;
        } finally {
            void ctx.close?.();
        }
    } catch {
        return 0; // unsupported codec / corrupt file — non-blocking
    }
}

export async function uploadSamples(files: File[]): Promise<{accepted: number; rejected: {name: string; reason: string}[]}> {
    const form = new FormData();
    // Length is analysed client-side at import and sent as a `meta` field FIRST
    // ({name: durationSeconds}); the bridge stores it in the library index.
    const meta: Record<string, number> = {};
    for (const f of files) meta[f.name] = await decodeDurationSeconds(f);
    form.append('meta', JSON.stringify(meta));
    for (const f of files) form.append('files', f, f.name);
    let res: Response;
    try {
        res = await apiFetchAbsolute(`${API}/upload`, {method: 'POST', body: form});
    } catch (e) {
        // The gate answers 401 BEFORE consuming the multipart body; a browser still streaming the
        // file surfaces that as a TypeError, not a response, so the 401 interception never ran and
        // the user saw "upload failed" with no login prompt (second review, 2026-10-29).
        void probeSession();
        throw e;
    }
    if (!res.ok) throw new Error(`upload: ${res.status} ${await res.text().catch(() => '')}`);
    const data = await res.json();
    return {
        accepted: (data.accepted ?? []).length,
        rejected: data.rejected ?? [],
    };
}

/** URL of a library sample's raw audio on the bridge (browser-cacheable). */
export function sampleFileUrl(filename: string): string {
    return `${API}/file?filename=${encodeURIComponent(filename)}`;
}

/** Delete a library sample from the device. Throws with the server message on failure
 *  (e.g. 409 when the sample is loaded in a slot). */
export async function deleteSample(filename: string): Promise<void> {
    const res = await apiFetchAbsolute(`${API}/delete?filename=${encodeURIComponent(filename)}`,
                                      {method: 'POST'});
    if (!res.ok) {
        let msg = `${res.status}`;
        try {
            const j = await res.json();
            if (j?.error) msg = j.error;
        } catch {
            /* non-JSON body */
        }
        throw new Error(msg);
    }
}
