#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Verifie la bibliotheque nexus : empreinte LED Input/FX a souder a la main, symbole de potentiometre a broche MP (pattes de fixation a la masse, spec CEM)."""
import re, sys
from pathlib import Path
ROOT = Path(__file__).resolve().parents[4]
FP = ROOT / 'hardware/common/kicad/footprints/nexus.pretty/LED_WS2812B-2020_HandSolder.kicad_mod'
SYM = ROOT / 'hardware/common/kicad/symbols/nexus.kicad_sym'
sys.path.insert(0, str(Path(__file__).resolve().parent))
from gen_moses_rgb import parse, children, first, string
tree = parse(SYM.read_text())
assert not any(string(s_[1]) == 'XL-3210RGBC-WS2812B' for s_ in children(tree, 'symbol'))   # LED retiree le 2026-10-05
# Empreinte soudure main de la WS2812B-2020 (Input/FX, LED posee a l'air chaud) : pastilles 1,2 x 0,7 a
# x +-1,165, y +-0,55 ; broche 1 (DOUT) en haut a gauche comme l'empreinte stock LED_SMD:LED_WS2812B-2020.
fp = FP.read_text()
pads = {m.group(1): tuple(float(v) for v in m.group(2, 3, 4, 5))
        for m in re.finditer(r'\(pad "(\d)" smd \w+\s+\(at ([-\d.]+) ([-\d.]+)[^)]*\)\s+\(size ([-\d.]+) ([-\d.]+)\)', fp)}
assert {k: (round(abs(v[0]), 3), round(abs(v[1]), 3), v[2], v[3]) for k, v in pads.items()} == \
    {n: (1.165, 0.55, 1.2, 0.7) for n in '1234'}, pads
assert pads['1'][0] < 0 and pads['1'][1] < 0, pads
assert '(attr smd)' in fp and 'F.CrtYd' in fp
# Potentiometre a broche MP : les deux pattes de fixation du RK09L (pads "MP") prennent GND,
# chemin des decharges des boutons vers la facade et le plan (spec CEM 2026-09-30, §2).
pot = next(s_ for s_ in children(tree, 'symbol') if string(s_[1]) == 'R_Potentiometer_MP')
pins = [(string(first(p_, 'number')[1]), p_[1]) for u in children(pot, 'symbol') for p_ in children(u, 'pin')]
assert sorted(pins) == [('1', 'passive'), ('2', 'passive'), ('3', 'passive'), ('MP', 'passive')], pins
# can_port : self de mode commun TDK ACT45B (enroulements 1-4 et 2-3, fiche TDK p. 3) et LM393 mono-unite.
cmc = next(s_ for s_ in children(tree, 'symbol') if string(s_[1]) == 'CMC_ACT45B')
pins = {string(first(p_, 'number')[1]): (float(first(p_, 'at')[1]), float(first(p_, 'at')[2])) for u in children(cmc, 'symbol') for p_ in children(u, 'pin')}
assert set(pins) == {'1', '2', '3', '4'}, pins
assert pins['1'][0] < 0 and pins['2'][0] < 0 and pins['3'][0] > 0 and pins['4'][0] > 0, pins      # 1/2 a gauche, 3/4 a droite
assert pins['1'][1] == pins['4'][1] and pins['2'][1] == pins['3'][1], pins                          # enroulements 1-4 (haut) et 2-3 (bas)
ACT = ROOT / 'hardware/common/kicad/footprints/nexus.pretty/L_CommonMode_TDK_ACT45B.kicad_mod'
act = ACT.read_text()
pads = {m.group(1): tuple(float(v) for v in m.group(2, 3, 4, 5))
        for m in re.finditer(r'\(pad "(\d)" smd \w+ \(at ([-\d.]+) ([-\d.]+)\) \(size ([-\d.]+) ([-\d.]+)\)', act)}
assert pads == {'1': (-2.275, -0.9, 1.35, 1.6), '2': (-2.275, 0.9, 1.35, 1.6), '3': (2.275, 0.9, 1.35, 1.6), '4': (2.275, -0.9, 1.35, 1.6)}, pads
lm = next(s_ for s_ in children(tree, 'symbol') if string(s_[1]) == 'LM393_1U')
pins = {string(first(p_, 'number')[1]): (string(first(p_, 'name')[1]), p_[1]) for u in children(lm, 'symbol') for p_ in children(u, 'pin')}
assert pins == {'1': ('OUTA', 'open_collector'), '2': ('-A', 'input'), '3': ('+A', 'input'), '4': ('GND', 'power_in'),
                '5': ('+B', 'input'), '6': ('-B', 'input'), '7': ('OUTB', 'open_collector'), '8': ('V+', 'power_in')}, pins
print('empreinte WS2812B-2020 soudure main conforme, symbole XL-3210 absent, R_Potentiometer_MP conforme, CMC_ACT45B et LM393_1U conformes')
