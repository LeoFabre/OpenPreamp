#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Ecrit (ou reecrit) dans nexus.kicad_sym les symboles maison derives, pour la carte can_port :

  - CMC_ACT45B : self de mode commun TDK ACT45B. Copie aplatie de Device:Filter_EMI_LL dont les
    broches sont RENUMEROTEES selon la fiche TDK : enroulement du haut 1 (gauche) - 4 (droite),
    enroulement du bas 2 (gauche) - 3 (droite). Le symbole KiCad d'origine numerote 1-2 et 3-4,
    ce qui, pose sur l'empreinte du fabricant, mettrait un enroulement en serie sur une ligne
    et laisserait l'autre en l'air.
  - LM393_1U : les deux comparateurs et l'alimentation du LM393 dans UNE unite (le writer de
    schema des cartes filles ne place qu'une unite par symbole). Brochage SOIC-8 : 1 OUT A,
    2 -A, 3 +A, 4 GND, 5 +B, 6 -B, 7 OUT B, 8 V+. Sorties a collecteur ouvert.

    python3 hardware/common/kicad/tools/gen_nexus_symbols.py       (idempotent)
"""
import copy
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from gen_moses_rgb import ROOT, parse, emit, children, first, string, quote
from kicad_paths import library_dir

SYM = ROOT / 'hardware/common/kicad/symbols/nexus.kicad_sym'


def flattened(lib_file, name, new_name):
    tree = parse((Path(library_dir('symbols')) / lib_file).read_text())
    def resolve(n):
        node = copy.deepcopy(next(s for s in children(tree, 'symbol') if string(s[1]) == n))
        bases = children(node, 'extends')
        if bases:
            base = resolve(string(bases[0][1]))
            own = {string(p[1]) for p in children(node, 'property')}
            base = [v for v in base if not (isinstance(v, list) and v and v[0] == 'property' and string(v[1]) in own)]
            base.extend(v for v in node[2:] if v not in bases)
            node = base
        return node
    node = resolve(name)
    node[1] = quote(new_name)
    for sub in children(node, 'symbol'):
        sub[1] = quote(new_name + '_' + '_'.join(string(sub[1]).rsplit('_', 2)[-2:]))
    return node


def set_property(node, key, value):
    for p in children(node, 'property'):
        if string(p[1]) == key:
            p[2] = quote(value); return
    node.append(['property', quote(key), quote(value), ['at', '0', '0', '0'], ['effects', ['font', ['size', '1.27', '1.27']], 'hide']])


def cmc():
    node = flattened('Device.kicad_sym', 'Filter_EMI_CommonMode', 'CMC_ACT45B')
    # gauche haut 1 -> 1, droite haut 2 -> 4, gauche bas 3 -> 2, droite bas 4 -> 3
    renum = {'1': '1', '2': '4', '3': '2', '4': '3'}
    for sub in children(node, 'symbol'):
        for pin in children(sub, 'pin'):
            n = first(pin, 'number'); n[1] = quote(renum[string(n[1])])
            nm = first(pin, 'name'); nm[1] = quote(renum[string(nm[1])])
    set_property(node, 'Value', 'CMC_ACT45B')
    set_property(node, 'Footprint', 'nexus:L_CommonMode_TDK_ACT45B')
    set_property(node, 'Description', 'Self de mode commun TDK ACT45B, enroulements 1-4 et 2-3 (fiche TDK), bornes 1/2 a gauche')
    set_property(node, 'ki_keywords', 'common mode choke CAN')
    return node


def lm393():
    def pin(kind, name, number, x, y, angle):
        return ['pin', kind, 'line', ['at', str(x), str(y), str(angle)], ['length', '2.54'],
                ['name', quote(name), ['effects', ['font', ['size', '1.27', '1.27']]]],
                ['number', quote(number), ['effects', ['font', ['size', '1.27', '1.27']]]]]
    body = ['symbol', quote('LM393_1U_0_1'),
            ['rectangle', ['start', '-7.62', '10.16'], ['end', '7.62', '-10.16'],
             ['stroke', ['width', '0.254'], ['type', 'default']], ['fill', ['type', 'background']]]]
    pins = ['symbol', quote('LM393_1U_1_1'),
            pin('input', '+A', '3', -10.16, 5.08, 0), pin('input', '-A', '2', -10.16, 2.54, 0),
            pin('input', '+B', '5', -10.16, -2.54, 0), pin('input', '-B', '6', -10.16, -5.08, 0),
            pin('open_collector', 'OUTA', '1', 10.16, 3.81, 180), pin('open_collector', 'OUTB', '7', 10.16, -3.81, 180),
            pin('power_in', 'V+', '8', 0, 12.7, 270), pin('power_in', 'GND', '4', 0, -12.7, 90)]
    node = ['symbol', quote('LM393_1U'), ['exclude_from_sim', 'no'], ['in_bom', 'yes'], ['on_board', 'yes'],
            ['property', quote('Reference'), quote('U'), ['at', '-7.62', '11.43', '0'], ['effects', ['font', ['size', '1.27', '1.27']], ['justify', 'left']]],
            ['property', quote('Value'), quote('LM393_1U'), ['at', '-7.62', '-11.43', '0'], ['effects', ['font', ['size', '1.27', '1.27']], ['justify', 'left']]],
            ['property', quote('Footprint'), quote('Package_SO:SOIC-8_3.9x4.9mm_P1.27mm'), ['at', '0', '0', '0'], ['effects', ['font', ['size', '1.27', '1.27']], 'hide']],
            ['property', quote('Datasheet'), quote('https://www.onsemi.com/pdf/datasheet/lm393-d.pdf'), ['at', '0', '0', '0'], ['effects', ['font', ['size', '1.27', '1.27']], 'hide']],
            ['property', quote('Description'), quote('Double comparateur LM393 en une seule unite, sorties a collecteur ouvert, SOIC-8'), ['at', '0', '0', '0'], ['effects', ['font', ['size', '1.27', '1.27']], 'hide']],
            body, pins]
    return node


def run():
    tree = parse(SYM.read_text())
    keep = [s for s in tree if not (isinstance(s, list) and s and s[0] == 'symbol' and string(s[1]) in ('CMC_ACT45B', 'LM393_1U'))]
    tree[:] = keep
    tree.append(cmc()); tree.append(lm393())
    SYM.write_text(emit(tree) + '\n')
    print('nexus.kicad_sym : CMC_ACT45B et LM393_1U ecrits')


if __name__ == '__main__':
    run()
