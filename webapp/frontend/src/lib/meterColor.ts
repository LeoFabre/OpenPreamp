// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// Shared meter scaling, so the navbar limiter meter and the gain-pot LEDs can't drift apart.
// Colours come from the faceplate palette: lib/meterPalette.ts.

export const FLOOR_DB = -48;
export const CEIL_DB = 0;
export const LEVEL_DECAY_DB_PER_S = 48;

/** linear |sample| -> dBFS, floored. */
export function linToDb(lin: number): number {
    return lin > 0 ? Math.max(FLOOR_DB, 20 * Math.log10(lin)) : FLOOR_DB;
}

/** dB -> 0..1 fill ratio across [FLOOR_DB, CEIL_DB]. */
export function dbToRatio(db: number): number {
    return Math.max(0, Math.min(1, (db - FLOOR_DB) / (CEIL_DB - FLOOR_DB)));
}
