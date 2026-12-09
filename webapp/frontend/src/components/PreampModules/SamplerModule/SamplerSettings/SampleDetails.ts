// SPDX-License-Identifier: PolyForm-Shield-1.0.0
export interface SampleDetails {
    fileName: string,
    durationSeconds: number,
    sizeKB: number,
    isPlaying: boolean,
    isLooping: boolean,
    // Engine-reported load failure: the slot has this file configured but the
    // engine could not decode it (too large for device RAM, corrupt, or missing).
    error?: string,
    errorReason?: string,
    slot?: SampleDetails | null
}