// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import React from 'react';
import {getAuthState, onAuthState, type AuthState} from '@/lib/auth.ts';

/**
 * Does the host declare routable I/O? Gates the "Inputs & Outputs" section of Settings › Audio
 * (story 7.6, decision D3 named it; moved from its own card into the settings dialog 2026-09-24).
 *
 * **The gate's polarity is the whole contract.** The tab renders only when the host has DECLARED
 * that it routes: `audio_device_routing === true`, with unknown meaning ABSENT. Not `?? true`, which
 * is the polarity `SecurityPanel` uses for a different question — there, an older bridge that does not
 * report a capability must still let you manage a password, so the safe default is "available". Here
 * the safe default is the opposite: showing a routing page against a host that cannot route offers
 * controls that do nothing, and against the appliance it would contradict AC2 outright.
 *
 * The appliance therefore has no tab, and it has none *because the Bela declares nothing routable* —
 * not because anything here tests for a platform. Story 7.9 makes it appear by changing that
 * declaration, with no edit to this file.
 */
export function useAudioDeviceRouting(): boolean {
    const [auth, setAuth] = React.useState<AuthState>(getAuthState);
    React.useEffect(() => onAuthState(setAuth), []);
    // `=== true`, so `undefined` (capabilities not read yet, or an older bridge) hides the tab.
    return auth.caps?.audio_device_routing === true;
}
