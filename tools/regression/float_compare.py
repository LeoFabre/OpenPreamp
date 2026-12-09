#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Compare two raw interleaved-stereo float32 dumps; report peak/RMS residual
in dBFS. Exit 0 iff peak residual <= --threshold-db AND test has no NaN/Inf."""
import sys, math, array

def read_f32(path):
    a = array.array('f')
    with open(path, 'rb') as f:
        a.frombytes(f.read())
    return a

def main():
    args = sys.argv[1:]
    thr = -120.0
    label = ""
    if '--threshold-db' in args:
        i = args.index('--threshold-db'); thr = float(args[i+1]); del args[i:i+2]
    if '--label' in args:
        i = args.index('--label'); label = args[i+1]; del args[i:i+2]
    ref, test = args[0], args[1]
    a = read_f32(ref); b = read_f32(test)
    tag = f"[{label}] " if label else ""

    if len(a) != len(b):
        print(f"{tag}FAIL length mismatch ref={len(a)} test={len(b)}")
        return 1

    n = len(a)
    nonfinite = 0
    peak = 0.0; sq = 0.0
    for i in range(n):
        x = b[i]
        if x != x or x == float('inf') or x == float('-inf'):
            nonfinite += 1
        d = a[i] - b[i]
        ad = -d if d < 0 else d
        if ad > peak: peak = ad
        sq += d*d
    rms = math.sqrt(sq/n) if n else 0.0
    peak_db = 20*math.log10(peak) if peak > 0 else -999.0
    rms_db  = 20*math.log10(rms)  if rms  > 0 else -999.0

    if nonfinite:
        print(f"{tag}FAIL non-finite samples in test: {nonfinite}")
        return 1
    ok = peak_db <= thr
    print(f"{tag}{'PASS' if ok else 'FAIL'} peak={peak_db:.1f}dB rms={rms_db:.1f}dB (thr {thr:.0f}dB)")
    return 0 if ok else 1

if __name__ == '__main__':
    sys.exit(main())
