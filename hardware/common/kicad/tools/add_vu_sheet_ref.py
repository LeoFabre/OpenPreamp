#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Surgically replace the 36 inline VU LEDs in a daughter parent with ONE
reference to ../_shared/vu_display.kicad_sch. Preserves every other element.
Usage: add_vu_sheet_ref.py <board>   (moses_band | vu_strip)"""
import os, re, sys, shutil, uuid as uu
sys.path.insert(0, os.path.dirname(__file__))
from gen_daughter import VU_SHEET_UUID, emit_vu_sheet_symbol

G = 1.27
def snap(v): return round(round(v / G) * G, 4)
def fnum(v): return ('%f' % v).rstrip('0').rstrip('.') or '0'
def bal(t, i):
    d = 0
    while i < len(t):
        if t[i] == '(': d += 1
        elif t[i] == ')':
            d -= 1
            if d == 0: return i
        i += 1

def run(board):
    ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..', '..', '..'))
    f = os.path.join(ROOT, 'hardware', 'main_module', 'pcb', board, f'{board}.kicad_sch')
    shutil.copy(f, f + '.bak')
    s = open(f).read()
    lm = re.search(r'\(lib_symbols', s); le = bal(s, lm.start())

    # LED pin offsets from the Device:LED lib block embedded in this sheet
    lib = s[re.search(r'\(symbol "Device:LED"', s).start():]
    lib = lib[:bal(lib, 0) + 1]
    pin_off = [(float(a), float(b)) for a, b in
               re.findall(r'\(pin \w+ line\s*\(at (-?\d+\.?\d*) (-?\d+\.?\d*) ', lib)]
    assert len(pin_off) == 2, pin_off

    def blocks(tag):
        out = []
        for m in re.finditer(r'\(' + tag + r'\s', s):
            if m.start() < le: continue
            e = bal(s, m.start()); out.append((m.start(), e + 1, s[m.start():e + 1]))
        return out
    wireblks = blocks('wire')
    labelblks = blocks('label')
    def near(a, b, eps=0.06): return abs(a[0] - b[0]) < eps and abs(a[1] - b[1]) < eps
    def wpts(b): return [(float(x), float(y)) for x, y in re.findall(r'\(xy (-?\d+\.?\d*) (-?\d+\.?\d*)\)', b)]
    def lpos(b):
        m = re.search(r'\(at (-?\d+\.?\d*) (-?\d+\.?\d*)', b); return (float(m.group(1)), float(m.group(2)))

    # find the 36 VU LED symbol blocks + collect their elements to delete
    VU_NETS = {f'SEG_{c}' for c in 'ABCDEF'} | {f'DIG_{i}' for i in range(6)}
    remove = []          # (start, end) spans to delete
    count = 0
    for m in re.finditer(r'\(symbol\s', s):
        if m.start() < le: continue
        e = bal(s, m.start()); blk = s[m.start():e + 1]
        if re.search(r'\(property "Value"\s+"VU"', blk) is None: continue
        count += 1
        remove.append((m.start(), e + 1))
        at = re.search(r'\(at (-?\d+\.?\d*) (-?\d+\.?\d*) (-?\d+\.?\d*)\)', blk)
        sx, sy = float(at.group(1)), float(at.group(2))
        ang = float(at.group(3))
        assert ang == 0 and '(mirror' not in blk, f'VU LED at ({sx},{sy}) is rotated/mirrored (ang={ang}); pin math assumes rot 0 — unsupported'
        pins = [(round(sx + px, 2), round(sy - py, 2)) for px, py in pin_off]
        stub_ends = []
        for ws, we, wb in wireblks:
            p = wpts(wb)
            if len(p) != 2: continue
            for a in pins:
                if near(p[0], a): stub_ends.append(p[1]); remove.append((ws, we)); break
                if near(p[1], a): stub_ends.append(p[0]); remove.append((ws, we)); break
        for ls, lend, lb in labelblks:
            lt = re.search(r'\(label "([^"]+)"', lb)
            if lt and lt.group(1) in VU_NETS and any(near(lpos(lb), se) for se in stub_ends):
                remove.append((ls, lend))
    assert count == 36, f'expected 36 VU LEDs, found {count}'

    # delete spans high->low, dedupe
    seen = set()
    for a, b in sorted(set(remove), key=lambda x: -x[0]):
        if a in seen: continue
        seen.add(a)
        s = s[:a] + s[b:]

    # build the on-grid sheet symbol (left of the connector, clear area)
    sheet, wire_sx, lab_sx = emit_vu_sheet_symbol(board)

    # insert sheet + its wires/labels before the final top-level close; add sheet_instances path
    # NOTE: the regex match ends right after the (path "/" (page "1")) node closes but BEFORE
    # sheet_instances' own closing paren (which remains, untouched, immediately after the match
    # in the source text) -- so we must APPEND the new sibling (path ...) node here, not consume
    # or re-synthesize any closing parens ourselves, or the new path ends up nested inside the
    # first path node instead of as its sibling under sheet_instances.
    if '(path "/%s"' % VU_SHEET_UUID not in s:
        s = re.sub(r'\(sheet_instances\s*\(path "/"\s*\(page "1"\)\s*\)',
                   lambda m: m.group(0) + f' (path "/{VU_SHEET_UUID}" (page "2"))',
                   s, count=1)
    close = s.rfind(')')
    s = s[:close] + ' ' + sheet + ' ' + wire_sx + lab_sx + s[close:]
    open(f, 'w').write(s)
    print(f'{board}: removed 36 VU LEDs, inserted vu_display sheet ref (on-grid)')

if __name__ == '__main__':
    run(sys.argv[1])
