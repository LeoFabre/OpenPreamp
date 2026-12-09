// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import {BRIDGE_URL} from '@/lib/sushi';
// `apiFetchAbsolute` adds the credentials and the 401 -> login hook (bare `fetch` would send no cookie
// cross-origin once a password is set); see midiApi.ts.
import {apiFetchAbsolute} from '@/lib/auth';

// REST API for device-level settings (faceplate standby, send-pot targets), hosted by nexus-bridge:
//   GET  /api/device/settings -> DeviceSettings
//   POST /api/device/settings <- DeviceSettings  validate + persist + push to engine -> DeviceSettings
//        (400 {ok:false,error} when the delay is not 10..=2540 or not a multiple of 10, or the send slots
//        are not 1..=8 or are equal; nothing written)
const URL = `${BRIDGE_URL}/api/device/settings`;

export type DeviceSettings = {
    standby_enabled: boolean;
    standby_delay_s: number;
    /** Send slot (1..8, SEND_SLOTS) the Send A pot of every input drives; 6 = external FX A. */
    send_a_slot: number;
    /** Same for Send B; 7 = external FX B. Must differ from send_a_slot. */
    send_b_slot: number;
    /** Booth pot: 0 = the booth level (as printed), 1..4 = a send of input A..D. */
    booth_input: number;
    /** Send slot of booth_input the Booth pot drives; must differ from both send slots. */
    booth_slot: number;
};

// An older bridge omits the send slots: fall back to the faceplate as printed.
const DEFAULTS: DeviceSettings = {
    standby_enabled: true,
    standby_delay_s: 30,
    send_a_slot: 6,
    send_b_slot: 7,
    booth_input: 0,
    booth_slot: 3,
};

export async function getDeviceSettings(): Promise<DeviceSettings> {
    const res = await apiFetchAbsolute(URL, {cache: 'no-store'});
    if (!res.ok) throw new Error(`${URL}: ${res.status} ${await res.text().catch(() => '')}`);
    return {...DEFAULTS, ...((await res.json()) as Partial<DeviceSettings>)};
}

export async function setDeviceSettings(s: DeviceSettings): Promise<DeviceSettings> {
    const res = await apiFetchAbsolute(URL, {
        method: 'POST',
        headers: {'Content-Type': 'application/json'},
        body: JSON.stringify(s),
    });
    if (!res.ok) throw new Error(`${URL}: ${res.status} ${await res.text().catch(() => '')}`);
    // Success body is not guaranteed to echo the settings; fall back to what was sent.
    const body = (await res.json().catch(() => null)) as Partial<DeviceSettings> | null;
    if (typeof body?.standby_enabled !== 'boolean' || typeof body.standby_delay_s !== 'number') return s;
    return {
        ...s,
        standby_enabled: body.standby_enabled,
        standby_delay_s: body.standby_delay_s,
        ...(typeof body.send_a_slot === 'number' ? {send_a_slot: body.send_a_slot} : {}),
        ...(typeof body.send_b_slot === 'number' ? {send_b_slot: body.send_b_slot} : {}),
        ...(typeof body.booth_input === 'number' ? {booth_input: body.booth_input} : {}),
        ...(typeof body.booth_slot === 'number' ? {booth_slot: body.booth_slot} : {}),
    };
}
