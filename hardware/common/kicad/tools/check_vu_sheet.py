#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Structural gate for the shared VU-display sheet + its parent references.
  check_vu_sheet.py subsheet    -> assert _shared/vu_display.kicad_sch shape + on-grid
  check_vu_sheet.py parent BRD   -> assert BRD references the sub-sheet, no inline VU
"""
import os, re, sys
ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..', '..', '..'))
PCB = os.path.join(ROOT, 'hardware', 'main_module', 'pcb')

def _strip_lib_symbols(s):
    # Exclude the embedded lib_symbols block: it's raw stock KiCad library artwork
    # (e.g. the LED diode-arrow polylines), copied verbatim via libblock() and drawn
    # on its own internal sub-grid — not coordinates the generator computes/emits.
    i = s.find('(lib_symbols')
    if i < 0:
        return s
    depth, j = 0, i
    while j < len(s):
        if s[j] == '(':
            depth += 1
        elif s[j] == ')':
            depth -= 1
            if depth == 0:
                break
        j += 1
    return s[:i] + s[j + 1:]

def _ongrid(s, g=1.27):
    bad = []
    for m in re.finditer(r'\((?:at|xy) (-?\d+\.?\d*) (-?\d+\.?\d*)', _strip_lib_symbols(s)):
        for v in (float(m.group(1)), float(m.group(2))):
            if abs(round(v / g) * g - v) > 0.005:
                bad.append(v)
    return bad

def check_subsheet():
    s = open(os.path.join(PCB, '_shared', 'vu_display.kicad_sch')).read()
    leds = set(re.findall(r'\(property "Reference"\s+"(D\d+)"', s))
    assert len(leds) == 36, f'expected 36 LEDs, got {len(leds)}'
    for net in [f'SEG_{c}' for c in 'ABCDEF'] + [f'DIG_{i}' for i in range(6)]:
        assert f'(hierarchical_label "{net}"' in s, f'missing hier label {net}'
    assert '(project "moses_band"' in s and '(project "vu_strip"' in s, 'missing per-project instances'
    assert '5e40b0a0' in s, 'sub-sheet must reference the shared sheet uuid path'
    bad = _ongrid(s)
    assert not bad, f'{len(bad)} off-grid coords, e.g. {bad[:5]}'
    print('subsheet OK: 36 LEDs, 12 hier labels, 2 projects, all on-grid')

def check_parent(board):
    s = open(os.path.join(PCB, board, f'{board}.kicad_sch')).read()
    assert s.count('(sheet ') + s.count('(sheet\n') == 1, 'expected exactly one sheet symbol'
    assert '../_shared/vu_display.kicad_sch' in s, 'missing relative Sheetfile ref'
    assert len(re.findall(r'\(property "Value"\s+"VU"', s)) == 0, f'{board} still has inline VU LEDs'
    for net in [f'SEG_{c}' for c in 'ABCDEF'] + [f'DIG_{i}' for i in range(6)]:
        assert f'"{net}"' in s, f'{board} missing net {net}'
    print(f'{board} parent OK: 1 sheet ref, 0 inline VU LEDs, 12 nets present')

if __name__ == '__main__':
    (check_subsheet() if sys.argv[1] == 'subsheet' else check_parent(sys.argv[2]))
