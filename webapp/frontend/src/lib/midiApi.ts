// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import {BRIDGE_URL} from '@/lib/sushi';
// Story 7.5 review: these calls used bare `fetch`, so with a password set they sent no cookie
// cross-origin and — worse — a 401 from an expired session (a password change drops every session by
// design) surfaced as a generic `Error: <url>: 401`. The user saw the MIDI mapping UI as broken instead
// of being asked to log in again. `apiFetchAbsolute` adds the credentials and the 401 → login hook.
import {apiFetchAbsolute} from '@/lib/auth';

// REST API for USB-MIDI mapping, hosted by nexus-bridge (story 6.1/6.2, see src/main.rs):
//   GET  /api/midi/params  -> MidiTarget[]  the valid target names (lowercased ParamId enum names),
//                              each with the control that shows it (processor/parameter, null if none)
//   GET  /api/midi/map     -> MidiMap   the persisted midi-map.json (empty map if absent)
//   POST /api/midi/map     <- MidiMap   validate + persist + hot-reload; -> MapResult
//   GET  /api/midi/learn   -> {learn}   learn-mode gate state
//   POST /api/midi/learn?on=1|0         set (no arg = toggle) -> {learn}
const API = `${BRIDGE_URL}/api/midi`;

export type MidiEventKind = 'cc' | 'note';
export type MidiMode = 'absolute' | 'relative';
export type MidiEncoding = 'signbit' | 'twos' | 'signbit2';

export type MidiSource = {
    device: string;                // ALSA client NAME (survives replug), e.g. "APC40 mkII"
    type: MidiEventKind;
    channel: number;               // 0..15
    number: number;                // CC number / note, 0..127
};

export type MidiBinding = {
    source: MidiSource;
    target: string;                // a name from /api/midi/params
    mode?: MidiMode;               // default absolute
    encoding?: MidiEncoding;       // required when mode==='relative'
    range?: [number, number];      // normalized; reversed [1,0] inverts
};

/** A MIDI target and the control that shows it. A name may appear twice (two controls), or once
 *  with null processor/parameter (no control on screen: mappable from Settings > MIDI only). */
export type MidiTarget = {name: string; processor: string | null; parameter: string | null};

export type MidiMap = {schema_version: number; mappings: MidiBinding[]};

export type MapResult = {ok: boolean; bindings: number; warnings: string[]; error: string | null};

async function getJson(url: string): Promise<unknown> {
    const res = await apiFetchAbsolute(url, {cache: 'no-store'});
    if (!res.ok) throw new Error(`${url}: ${res.status} ${await res.text().catch(() => '')}`);
    return res.json();
}

export async function fetchParams(): Promise<MidiTarget[]> {
    const data = await getJson(`${API}/params`);
    return Array.isArray(data) ? (data as MidiTarget[]) : [];
}

export async function fetchMap(): Promise<MidiMap> {
    const data = (await getJson(`${API}/map`)) as Partial<MidiMap>;
    return {
        schema_version: typeof data?.schema_version === 'number' ? data.schema_version : 1,
        mappings: Array.isArray(data?.mappings) ? (data!.mappings as MidiBinding[]) : [],
    };
}

/** Persist the full map (validate-before-write on the bridge). Returns the outcome even on a
 *  400 (malformed) so the caller can surface the error/warnings. */
export async function saveMap(map: MidiMap): Promise<MapResult> {
    const res = await apiFetchAbsolute(`${API}/map`, {method: 'POST', body: JSON.stringify(map)});
    const data = (await res.json().catch(() => ({}))) as Partial<MapResult>;
    if (!res.ok && data?.error == null) throw new Error(`save map: ${res.status}`);
    return {
        ok: !!data?.ok,
        bindings: typeof data?.bindings === 'number' ? data.bindings : 0,
        warnings: Array.isArray(data?.warnings) ? data.warnings : [],
        error: data?.error ?? null,
    };
}

export async function getLearn(): Promise<boolean> {
    const data = (await getJson(`${API}/learn`)) as {learn?: boolean};
    return !!data?.learn;
}

export async function setLearn(on: boolean): Promise<boolean> {
    const res = await apiFetchAbsolute(`${API}/learn?on=${on ? 1 : 0}`, {method: 'POST'});
    const data = (await res.json().catch(() => ({}))) as {learn?: boolean};
    return !!data?.learn;
}
