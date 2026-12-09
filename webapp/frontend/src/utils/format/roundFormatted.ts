// SPDX-License-Identifier: PolyForm-Shield-1.0.0
/**
 * Sushi formats parameter values with up to 6 decimals ("-39.000000").
 * Round every decimal number inside the string to 2 decimals, dropping
 * trailing zeros ("-39", "0.5", "2.35").
 */
export function roundFormatted(fmt: string): string {
    return fmt.replace(/-?\d+\.\d+/g, (m) => String(Math.round(parseFloat(m) * 100) / 100));
}
