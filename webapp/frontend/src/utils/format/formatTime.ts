// SPDX-License-Identifier: PolyForm-Shield-1.0.0
//Expects seconds, returns HH:MM string
export const formatTime = (s: number) =>
    `${Math.floor(s / 60).toString().padStart(2, '0')}:${Math.floor(s % 60).toString().padStart(2, '0')}`;

export default formatTime;