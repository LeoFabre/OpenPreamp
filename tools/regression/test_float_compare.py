#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Self-contained test for float_compare.py (no pytest needed)."""
import array, os, struct, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
CMP  = os.path.join(HERE, 'float_compare.py')

def write(path, vals):
    a = array.array('f', vals)
    with open(path, 'wb') as f:
        a.tofile(f)

def run(ref, test, thr):
    return subprocess.run([sys.executable, CMP, ref, test, '--threshold-db', str(thr)],
                          capture_output=True, text=True)

def main():
    d = tempfile.mkdtemp()
    ref = os.path.join(d, 'ref.f32'); test = os.path.join(d, 'test.f32')

    # 1. identical -> pass (exit 0)
    write(ref, [0.1, 0.2, 0.3, 0.4]); write(test, [0.1, 0.2, 0.3, 0.4])
    r = run(ref, test, -120); assert r.returncode == 0, r.stdout + r.stderr

    # 2. tiny diff below threshold -> pass
    write(test, [0.1 + 1e-9, 0.2, 0.3, 0.4])
    r = run(ref, test, -120); assert r.returncode == 0, r.stdout

    # 3. large diff above threshold -> fail (exit 1)
    write(test, [0.2, 0.2, 0.3, 0.4])
    r = run(ref, test, -120); assert r.returncode == 1, r.stdout

    # 4. NaN in test -> fail and report non-finite
    with open(test, 'wb') as f:
        f.write(struct.pack('<4f', float('nan'), 0.2, 0.3, 0.4))
    r = run(ref, test, -120); assert r.returncode == 1 and 'non-finite' in r.stdout, r.stdout

    # 5. Inf in test -> fail and report non-finite
    with open(test, 'wb') as f:
        f.write(struct.pack('<4f', float('inf'), 0.2, 0.3, 0.4))
    r = run(ref, test, -120); assert r.returncode == 1 and 'non-finite' in r.stdout, r.stdout

    # 6. length mismatch -> fail and report it
    write(ref, [0.1, 0.2, 0.3, 0.4]); write(test, [0.1, 0.2, 0.3])
    r = run(ref, test, -120); assert r.returncode == 1 and 'length mismatch' in r.stdout, r.stdout

    print('OK test_float_compare')

if __name__ == '__main__':
    main()
