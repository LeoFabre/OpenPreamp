// SPDX-License-Identifier: PolyForm-Shield-1.0.0
//Expects size in KB, returns formatted size string in KB or MB
export const formatSize = (kb: number) =>
    kb < 1024
        ? `${kb.toFixed(0)} kb`
        : `${(kb / 1024).toFixed(1)} mb`;

export default formatSize