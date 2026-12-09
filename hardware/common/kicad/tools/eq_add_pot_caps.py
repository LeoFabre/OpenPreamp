#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Injecte dans les schemas EQ (eq_block, eq_block_2band) le spec CEM du 30 septembre 2026 :
pots a broche MP (pattes de fixation a GND) et un 100 nF radial par curseur.

    python3 hardware/common/kicad/tools/eq_add_pot_caps.py [eq_block eq_block_2band]

Ces schemas sont des fichiers KiCad ecrits par gen_daughter.py (THT, 2026-09) et retouches a
la main ; on ne les regenere pas, on les modifie chirurgicalement :
  - le symbole embarque Device:R_Potentiometer devient nexus:R_Potentiometer_MP (copie depuis
    nexus.kicad_sym), chaque instance RVn recoit un fil + label GND sur sa broche MP ;
  - Cn (Device:C, 100n, Capacitor_THT:C_Disc_D3.0mm_W1.6mm_P2.50mm) est ajoute a droite de
    chaque pot avec les labels POT_EQ_n et GND.
Idempotent : une seconde execution ne fait rien.
"""
import re
import sys
import uuid
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from gen_moses_rgb import ROOT, parse, emit, children, first, string

CAP_FP = 'Capacitor_THT:C_Disc_D3.0mm_W1.6mm_P2.50mm'
CAP_VALUE = '100n / 50V X7R radial'
NS = uuid.uuid5(uuid.NAMESPACE_URL, 'nexus:eq_add_pot_caps')


def symbol_from_lib(lib_path, name, lib_id):
    tree = parse(lib_path.read_text())
    sym = next(s for s in children(tree, 'symbol') if string(s[1]) == name)
    sym[1] = '"%s"' % lib_id
    return emit(sym)


def run(board):
    path = ROOT / 'hardware/main_module/pcb' / board / (board + '.kicad_sch')
    s = path.read_text()
    if 'nexus:R_Potentiometer_MP' in s:
        print(board, ': deja fait'); return
    # 1. symboles de bibliotheque : R_Potentiometer_MP et Device:C
    mp = symbol_from_lib(ROOT / 'hardware/common/kicad/symbols/nexus.kicad_sym', 'R_Potentiometer_MP', 'nexus:R_Potentiometer_MP')
    from kicad_paths import library_dir
    cap = symbol_from_lib(Path(library_dir('symbols')) / 'Device.kicad_sym', 'C', 'Device:C')
    s = s.replace('(lib_symbols ', '(lib_symbols ' + mp + ' ' + cap + ' ', 1)
    # 2. instances de pots -> MP, avec fil + label GND sur la broche MP (a -5,08 ; 0 -> pointe a x-5.08-2.54)
    out = []; pos = 0
    for m in re.finditer(r'\(symbol \(lib_id "Device:R_Potentiometer"\) \(at ([\d.]+) ([\d.]+) 0\)', s):
        x, y = float(m.group(1)), float(m.group(2))
        out.append((x, y))
    s = s.replace('(lib_id "Device:R_Potentiometer")', '(lib_id "nexus:R_Potentiometer_MP")')
    extra = []
    for k, (x, y) in enumerate(out, 1):
        ax, ay = round(x - 5.08, 4), round(y, 4)          # extremite de la broche MP (at -5.08 0, longueur 2.54 vers -x)
        bx = round(ax - 2.54, 4)
        u = lambda key: str(uuid.uuid5(NS, board + key + str(k)))
        extra.append(f'(wire (pts (xy {ax} {ay}) (xy {bx} {ay})) (stroke (width 0) (type default)) (uuid "{u("mpwire")}"))')
        extra.append(f'(label "GND" (at {bx} {ay} 0) (effects (font (size 1.27 1.27)) (justify right bottom)) (uuid "{u("mplabel")}"))')
        # 3. condensateur Cn a droite du pot : pin 1 en haut (POT_EQ_n), pin 2 en bas (GND)
        cx, cy = round(x + 15.24, 4), round(y, 4)
        extra.append(f'(symbol (lib_id "Device:C") (at {cx} {cy} 0) (unit 1) (in_bom yes) (on_board yes) (dnp no) (uuid "{u("cap")}")'
                     f' (property "Reference" "C{k}" (at {cx + 2.54} {cy - 1.27} 0) (effects (font (size 1.27 1.27))))'
                     f' (property "Value" "{CAP_VALUE}" (at {cx + 2.54} {cy + 1.27} 0) (effects (font (size 1.27 1.27))))'
                     f' (property "Footprint" "{CAP_FP}" (at {cx} {cy} 0) (effects (font (size 1.27 1.27)) hide))'
                     f' (property "Datasheet" "~" (at {cx} {cy} 0) (effects (font (size 1.27 1.27)) hide))'
                     f' (instances (project "{board}" (path "/{string(first(parse(s), "uuid")[1])}" (reference "C{k}") (unit 1)))))')
        for pin, dy, net, just in (('1', -3.81, f'POT_EQ_{k}', 'left'), ('2', 3.81, 'GND', 'left')):
            py = round(cy + dy, 4); qy = round(py + (-2.54 if dy < 0 else 2.54), 4)
            extra.append(f'(wire (pts (xy {cx} {py}) (xy {cx} {qy})) (stroke (width 0) (type default)) (uuid "{u("cw" + pin)}"))')
            extra.append(f'(label "{net}" (at {cx} {qy} 0) (effects (font (size 1.27 1.27)) (justify {just} bottom)) (uuid "{u("cl" + pin)}"))')
    s = s.rstrip()
    assert s.endswith(')')
    s = s[:-1] + ' ' + ' '.join(extra) + ')\n'
    path.write_text(s)
    print(board, ':', len(out), 'pots en R_Potentiometer_MP, %d condensateurs ajoutes' % len(out))


if __name__ == '__main__':
    for b in (sys.argv[1:] or ['eq_block', 'eq_block_2band']):
        run(b)
