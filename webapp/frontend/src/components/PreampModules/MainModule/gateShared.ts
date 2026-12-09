// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// Shared by GateButton and GateSettings (kept out of the component files for fast refresh).
export type GateInput = 'a' | 'b' | 'c' | 'd';
/** The bridge processor of an input's noise gate (story 2.4): noise_gate_a..d. */
export const gateProcName = (input: GateInput) => `noise_gate_${input}`;
