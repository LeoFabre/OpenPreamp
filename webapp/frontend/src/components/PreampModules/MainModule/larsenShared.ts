// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import {makeKey, useParamStore} from '@/stores/paramStore.ts';

/**
 * Addressing + state helpers for the Larsen feedback killer.
 *
 * ONE processor with per-input enables (A/B/C/D), every tuning control shared.
 * See graph_model.rs.
 */

export const LARSEN_PROC = 'larsen';
export const LARSEN_TRACK = 'larsen';
export const LARSEN_ENABLE_A = 'Killer A';
export const LARSEN_ENABLE_B = 'Killer B';
export const LARSEN_ENABLE_C = 'Killer C';
export const LARSEN_ENABLE_D = 'Killer D';

export function useLarsenEnabled(parameterName: string, track: string): boolean {
    const v01 = useParamStore((s) => s.values[makeKey(track, LARSEN_PROC, parameterName)]?.v01);
    return (v01 ?? 0) >= 0.5;
}
