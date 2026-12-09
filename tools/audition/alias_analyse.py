# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""alias_analyse.py — companion to alias_probe.cpp.

Reads the raw float32 dumps and splits each branch's distortion into GENUINE
HARMONICS and ALIASING, which is the only way to tell "pleasantly bright" from
"folding garbage" — the two are indistinguishable by ear and by any broadband
HF measurement.

Exact-bin sine, so every harmonic k lands on bin (k*b mod N) with zero leakage.
Harmonic k is GENUINE if k*f0 < fs/2, otherwise it folded down and is an ALIAS.

    tools/audition/alias-probe.sh 4
    python tools/audition/alias_analyse.py tools/audition/probe-4dB-b3793

The fundamental is read from `meta.txt` inside each dump directory, written by the
probe itself. PROBE_BIN is honoured only as a fallback for directories produced
before the probe wrote meta.txt — and if both are present and disagree, this exits
rather than guessing, because a mismatched bin does not fail, it silently
misclassifies every bin and prints plausible dB figures.

NOTE ON `shipped` vs `naive`: since the ADAA-1 wrapper was removed on 2026-07-21
these two branches compute the IDENTICAL function, so that comparison necessarily
reads +-0.00 dB. That is the intended result, not a broken probe: it is the standing
assertion that the shipped stage has no wrapper. If it ever reads non-zero, a
wrapper has come back. The comparison still MATTERS for the same reason it always
did — same curve, wrapper on vs off, is the only control that attributes anything.
Comparing against `hard` confounds the curve with the wrapper and attributes
nothing — that mistake is what let a broken ADAA-1 ship in story 2.1.
"""

import sys, os, math
import numpy as np

FS, N = 48000.0, 65536
KMAX = 400          # well past where clip harmonics carry any energy


def read_meta(d):
    """Bin for this dump dir: meta.txt wins, PROBE_BIN is the legacy fallback."""
    env = os.environ.get('PROBE_BIN')
    path = os.path.join(d, 'meta.txt')
    meta = None
    if os.path.exists(path):
        kv = {}
        with open(path) as fh:
            for line in fh:
                parts = line.split()
                if len(parts) == 2:
                    kv[parts[0]] = parts[1]
        meta = int(kv['bin'])
    if meta is None and env is None:
        sys.exit(f"{d}: no meta.txt and PROBE_BIN unset — re-run the probe, or set "
                 f"PROBE_BIN to the bin it was actually run with.")
    if meta is not None and env is not None and int(env) != meta:
        sys.exit(f"{d}: PROBE_BIN={env} contradicts meta.txt bin={meta}. Refusing to "
                 f"guess — a wrong bin misclassifies silently. Unset PROBE_BIN.")
    b = meta if meta is not None else int(env)
    if b <= 0 or b % 2 == 0 or b >= N // 2:
        sys.exit(f"{d}: bin {b} must be odd, non-zero and < N/2.")
    return b


def load(p):
    return np.fromfile(p, dtype=np.float32).astype(np.float64)


def classify(b, f0):
    """-> (genuine_bins, alias_bins) as sorted unique arrays over [0, N/2]."""
    gen, ali = {}, {}
    for k in range(2, KMAX + 1):
        bin_ = (k * b) % N
        folded = min(bin_, N - bin_)
        if folded == 0 or folded == N // 2:
            continue
        if k * f0 < FS / 2:
            gen[folded] = k
        else:
            ali.setdefault(folded, k)
    # a bin claimed by a genuine harmonic is never counted as an alias
    for bb in gen:
        ali.pop(bb, None)
    return np.array(sorted(gen)), np.array(sorted(ali))


def energy(spec, bins):
    return float((np.abs(spec[bins]) ** 2).sum())


def db(a, b):
    return 10 * math.log10(max(a, 1e-30) / max(b, 1e-30))


def dbabs(a):
    """Absolute dB with the SAME floor as db(). Printing 10*log10(x) raw crashes on
    x == 0, which is a legal outcome: drive the probe below the knee and every
    branch is the identity, so the alias bins are exactly zero. A measurement tool
    should report 'nothing clipped', not raise ValueError."""
    return 10 * math.log10(max(a, 1e-30))


for d in sys.argv[1:]:
    B = read_meta(d)
    F0 = B * FS / N
    GEN, ALI = classify(B, F0)
    print(f"\n=== {os.path.basename(d)} ===")
    print(f"f0={F0:.2f} Hz (bin {B})  genuine-harmonic bins={len(GEN)}  alias bins={len(ALI)}")
    res = {}
    for name in ("hard", "naive", "shipped", "nogate"):
        p = os.path.join(d, name + ".f32")
        if not os.path.exists(p):
            print(f"  {name}: MISSING")
            continue
        x = load(p)
        if len(x) != N:
            print(f"  {name}: SHORT DUMP ({len(x)} samples, expected {N}) — skipped")
            continue
        sp = np.fft.rfft(x) / (N / 2)
        fund = float(abs(sp[B]) ** 2)
        res[name] = (fund, energy(sp, GEN), energy(sp, ALI))
        print(f"  {name:<5} fundamental {dbabs(fund):+8.2f} dB   "
              f"harmonics {dbabs(res[name][1]):+8.2f} dB   "
              f"alias {dbabs(res[name][2]):+8.2f} dB")
    if "naive" in res and "shipped" in res:
        _, gn, an = res["naive"]
        _, ga, aa = res["shipped"]
        print("  --> SHIPPED vs NAIVE (same curve — isolates whatever wrapper is in place):")
        print(f"      genuine harmonics : {db(ga, gn):+.2f} dB   (negative = droop, real HF lost)")
        print(f"      aliasing          : {db(aa, an):+.2f} dB   (negative = suppression, the point)")
        if abs(db(aa, an)) < 0.01 and abs(db(ga, gn)) < 0.01:
            print("      [both ~0.00 dB — EXPECTED since 2026-07-21: the shipped stage has no")
            print("       wrapper, so these two branches are the same function. Non-zero here")
            print("       means a wrapper came back.]")
    if "nogate" in res and "naive" in res:
        _, gn, an = res["naive"]
        _, gg, ag = res["nogate"]
        print("  --> UNGATED ADAA vs NAIVE (the diagnostic):")
        print(f"      genuine harmonics : {db(gg, gn):+.2f} dB")
        print(f"      aliasing          : {db(ag, an):+.2f} dB   (negative = ADAA works; gate was the fault)")
    if "hard" in res and "shipped" in res:
        _, gh, ah = res["hard"]
        _, ga, aa = res["shipped"]
        print("  --> SHIPPED vs HARD CLIP (different curve — context only, attributes nothing):")
        print(f"      genuine harmonics : {db(ga, gh):+.2f} dB")
        print(f"      aliasing          : {db(aa, ah):+.2f} dB")
        print(f"      alias/harmonic ratio  hard {db(ah, gh):+.2f} dB   adaa {db(aa, ga):+.2f} dB")
