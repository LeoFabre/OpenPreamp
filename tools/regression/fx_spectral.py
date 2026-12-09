#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Analyze native_fx_capture .f32 dumps for HF "bit-crush" artifacts.

Reads interleaved stereo float32. Reports, per file:
  - Steady-state spectrum of the 7 kHz tone burst: THD-ish spurious energy and
    the in-band noise floor ABOVE the tone (where quantization/aliasing grit lives).
  - Decay-tail noise floor (the silent region after the burst): broadband + HF.
A clean float path sits near -120..-140 dBFS in the tail; bit-crush / truncation
raises the floor and tilts it toward the highs.
"""
import sys, numpy as np

FS_DEFAULT = 48000.0

def load(path):
    x = np.fromfile(path, dtype='<f4')
    L = x[0::2]; R = x[1::2]
    n = min(len(L), len(R))
    return L[:n], R[:n]

def dbfs(v):
    return 20*np.log10(np.maximum(np.abs(v), 1e-20))

def analyze(path, fs=FS_DEFAULT):
    L, R = load(path)
    m = 0.5*(L+R)
    n = len(m)
    # Layout (see harness): 0.5s settle is NOT in the file. File = 3.0s sweep +
    # 0.6s tone + 1.0s tail.
    sweep = int(3.0*fs); tone = int(0.6*fs); tail = int(1.0*fs)
    print(f"\n=== {path} ===  ({n} frames, {n/fs:.2f}s)")
    peak = np.max(np.abs(m)) if n else 0
    print(f"  overall peak: {dbfs(peak):.1f} dBFS")

    # --- 7 kHz tone steady-state spectrum (skip 0.1s attack) -----------------
    t0 = sweep + int(0.1*fs); t1 = sweep + tone
    seg = m[t0:t1]
    if len(seg) > 4096:
        w = np.hanning(len(seg))
        S = np.abs(np.fft.rfft(seg*w))
        S /= np.max(S)
        f = np.fft.rfftfreq(len(seg), 1/fs)
        Sdb = dbfs(S)
        fund_bin = np.argmin(np.abs(f-7000))
        # spurious = everything outside +-50 Hz of the fundamental
        mask = np.abs(f-7000) > 50
        spur_peak = np.max(Sdb[mask])
        # noise/grit specifically ABOVE the tone (7k..Nyquist), excl. harmonics bins loosely
        hi = (f > 8000)
        hi_med = np.median(Sdb[hi])
        hi_peak = np.max(Sdb[hi])
        print(f"  [7kHz tone] highest spurious (rel fund): {spur_peak:.1f} dB")
        print(f"  [7kHz tone] >8kHz floor  median {hi_med:.1f} dB  peak {hi_peak:.1f} dB")

    # --- decay tail noise floor ----------------------------------------------
    seg = m[sweep+tone+int(0.2*fs):]   # skip 0.2s of reverb/echo decay
    if len(seg) > 4096:
        rms = np.sqrt(np.mean(seg**2))
        print(f"  [tail] broadband RMS: {dbfs(rms):.1f} dBFS")
        w = np.hanning(len(seg))
        S = np.abs(np.fft.rfft(seg*w)) * (2.0/np.sum(w))
        f = np.fft.rfftfreq(len(seg), 1/fs)
        for lo,hiF in [(20,500),(500,2000),(2000,6000),(6000,12000),(12000,fs/2)]:
            b = (f>=lo)&(f<hiF)
            if b.any():
                band = np.sqrt(np.mean(S[b]**2))
                print(f"    {lo:>6.0f}-{hiF:<6.0f} Hz: {dbfs(band):6.1f} dBFS")

if __name__ == '__main__':
    fs = FS_DEFAULT
    args = sys.argv[1:]
    if args and args[0].startswith('fs='):
        fs = float(args[0][3:]); args = args[1:]
    for p in args:
        analyze(p, fs)
