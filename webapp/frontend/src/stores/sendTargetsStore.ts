// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import {create} from 'zustand';

/**
 * Which send slot the faceplate Send A / Send B pots of every input drive (device settings
 * `send_a_slot` / `send_b_slot`, held by the bridge; ParamIds SURFACE_SEND_A_SLOT / _B_SLOT in the
 * engine). Mirrored here so the ghost needle lands on the knob the pot really drives. Not persisted:
 * the bridge is the source, SettingsMenu loads it at startup and after every change.
 */
type SendTargetsState = {
    sendA: number;
    sendB: number;
    /** 0 = Booth pot on the booth level, 1..4 = on a send of input A..D. */
    boothInput: number;
    boothSlot: number;
    setTargets: (sendA: number, sendB: number, boothInput: number, boothSlot: number) => void;
};

export const useSendTargetsStore = create<SendTargetsState>((set) => ({
    sendA: 6,
    sendB: 7,
    boothInput: 0,
    boothSlot: 3,
    setTargets: (sendA, sendB, boothInput, boothSlot) => set({sendA, sendB, boothInput, boothSlot}),
}));
