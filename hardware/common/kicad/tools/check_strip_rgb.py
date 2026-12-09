#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Verifie que les cartes filles input/returns collent EXACTEMENT a la facade.

    python3 hardware/common/kicad/tools/check_strip_rgb.py

Pourquoi ce controle existe : _nudge_on_board() (gen_daughter_pcb.py) rentrait
silencieusement le pot du bas pour garder sa rangee de broches sur la carte, une fois les
RK09L poses broches-au-sud. Sur fx_returns_rgb RV3 et input_strip_rgb RV6 le decalage a
atteint 2,50 mm. Le fut du RK09L est un M9x0,75 dans un percage de 9,0 mm a l'epoque (9,5 depuis, 0,25 mm de jeu) :
le jeu radial est NUL, donc ce n'est pas un defaut de repere de bouton -- le pot ne rentre
pas dans la plaque. Le defaut a survecu a une relecture parce qu'il ne se voit pas : DRC
propre, parite schema propre, et seul le PAS entre deux axes le trahit.

Le script ne lit que les .kicad_pcb (regex, pas de pcbnew) et la facade, donc il tourne
avec le Python systeme et peut etre appele en CI.
"""
import math
import os
import re
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..', '..', '..'))
sys.path.insert(0, os.path.join(ROOT, 'hardware', 'main_module', 'faceplate',
                                'main_module_faceplate'))
import main_module_faceplate as fpm            # noqa: E402

# (carte, zone de la facade, parametre de rangees, tranche)
BOARDS = [
    ('input_strip_rgb', 'Input A', 'left_row_ys', slice(None)),
    ('fx_returns_rgb', 'Returns FX A', 'returns_row_ys', slice(0, 3)),
]
TOL = 0.011          # mm : on genere au 1/100, on tolere l'arrondi du format
EDGE_RULE = 0.5      # regle cuivre/bord du projet

fails = []


def note(ok, msg):
    print(('  OK   ' if ok else '  ECHEC ') + msg)
    if not ok:
        fails.append(msg)


def parse(path):
    """-> (contour (x0,y0,x1,y1), {ref: (x, y, rot)}, {ref: bbox pastilles})"""
    s = open(path).read()
    ex, ey = [], []
    for m in re.finditer(r'\(gr_(?:line|rect|arc|poly)\b(.*?)\n\t\)', s, re.S):
        if '"Edge.Cuts"' not in m.group(1):
            continue
        for v in re.finditer(r'\((?:start|end|mid|xy) ([-\d.]+) ([-\d.]+)\)', m.group(1)):
            ex.append(float(v.group(1))); ey.append(float(v.group(2)))
    axes, pads = {}, {}
    for blk in s.split('\n\t(footprint ')[1:]:
        ref = re.search(r'\(property "Reference"\s+"([^"]+)"', blk)
        at = re.search(r'\n\t\t\(at ([-\d.]+) ([-\d.]+)(?: ([-\d.]+))?\)', blk)
        if not ref or not at:
            continue
        cx, cy, rot = float(at.group(1)), float(at.group(2)), float(at.group(3) or 0)
        a = math.radians(rot)
        def to_board(lx, ly):
            return (cx + lx * math.cos(a) + ly * math.sin(a),
                    cy - lx * math.sin(a) + ly * math.cos(a))
        # L'axe du RK09L est le cercle F.Fab, PAS l'origine de l'empreinte : les pastilles
        # 1/2/3 sont a l'origine et l'axe est 7,5 mm plus loin. Confondre les deux fait
        # lire un pas juste sur une carte fausse.
        c = re.search(r'\(fp_circle\s*\(center ([-\d.]+) ([-\d.]+)\)\s*'
                      r'\(end ([-\d.]+) ([-\d.]+)\)(?:(?!\(fp_).)*?\(layer "F\.Fab"\)',
                      blk, re.S)
        axes[ref.group(1)] = to_board(*map(float, c.group(1, 2))) if c else (cx, cy)
        idx = [i.start() for i in re.finditer(r'\(pad "', blk)] + [len(blk)]
        xs, ys = [], []
        for i in range(len(idx) - 1):
            pb = blk[idx[i]:idx[i + 1]]
            ma = re.search(r'\(at ([-\d.]+) ([-\d.]+)(?: ([-\d.]+))?\)', pb)
            sz = re.search(r'\(size ([\d.]+) ([\d.]+)\)', pb)
            if not ma or not sz:
                continue
            px, py = to_board(float(ma.group(1)), float(ma.group(2)))
            w, h = float(sz.group(1)), float(sz.group(2))
            pr = (float(ma.group(3)) if ma.group(3) else 0) + rot
            if abs((pr % 180) - 90) < 1:
                w, h = h, w
            xs += [px - w / 2, px + w / 2]; ys += [py - h / 2, py + h / 2]
        if xs:
            pads[ref.group(1)] = (min(xs), min(ys), max(xs), max(ys))
    return (min(ex), min(ey), max(ex), max(ey)), axes, pads


P = fpm.PARAMS
zones = {n: (a, b, c, d) for n, a, b, c, d in fpm.pcb_zones(P)}

for board, zone, rows_key, sl in BOARDS:
    path = os.path.join(ROOT, 'hardware', 'main_module', 'pcb', board, board + '.kicad_pcb')
    print('== %s (zone %s)' % (board, zone))
    (bx0, by0, bx1, by1), axes, pads = parse(path)
    zx0, zy0, zx1, zy1 = zones[zone]
    rows = sorted(P[rows_key], reverse=True)[sl]

    note(abs((by1 - by0) - (zy1 - zy0)) < TOL,
         'hauteur carte %.2f == hauteur de zone %.2f' % (by1 - by0, zy1 - zy0))
    note((bx1 - bx0) >= (zx1 - zx0) - 6.5,
         'largeur carte %.2f (la zone est un minorant : %.2f)' % (bx1 - bx0, zx1 - zx0))

    pots = sorted((r for r in axes if r.startswith('RV')), key=lambda r: axes[r][1])
    note(len(pots) == len(rows), '%d pots pour %d rangees de facade' % (len(pots), len(rows)))
    for ref, face_y in zip(pots, rows):
        want = zy1 - face_y
        got = axes[ref][1]
        note(abs(got - want) < TOL,
             '%s axe y=%.2f == zone_haut - %.1f = %.2f  (ecart %+.3f)'
             % (ref, got, face_y, want, got - want))

    # Le temoin est rigidement lie a l'axe du premier pot : c'est ce delta que le percage
    # O3 de la plaque suppose.
    if 'D1' in axes and pots:
        dx = axes['D1'][0] - axes[pots[0]][0]
        dy = axes['D1'][1] - axes[pots[0]][1]
        note(abs(dx - P['gain_led_dx']) < TOL and abs(dy + P['gain_led_dy']) < TOL,
             'D1 a (%+.2f, %+.2f) de l axe de %s == gain_led (%+.2f, %+.2f)'
             % (dx, dy, pots[0], P['gain_led_dx'], -P['gain_led_dy']))

    worst = min(((min(p[0] - bx0, p[1] - by0, bx1 - p[2], by1 - p[3]), ref)
                 for ref, p in pads.items()), default=(9.9, '-'))
    note(worst[0] >= EDGE_RULE - 1e-9,
         'marge cuivre/bord min %.2f mm (%s) >= %.1f' % (worst[0], worst[1], EDGE_RULE))

# --- Le trou de light guide, sur les TROIS cartes qui portent un temoin RGB ------------
# Meme piece optique et meme plaque sur les trois, donc un seul ecart a l'axe du temoin.
# Il a ete pose a la main (-0,0017/+5,9927, +6,0800, +6,0000) et renormalise a +6,00 le
# 2026-09-25 ; la reference est LG1 partout, et pas MH2/MH3, parce que MH1-MH2 sont deja
# les vis de baffle sur moses_band et vu_strip -- sur vu_strip la pose a la main avait
# d'ailleurs cree un doublon de reference.
GUIDE_DY = 6.00
GUIDE_BOARDS = [('input_strip_rgb', 'D1'), ('fx_returns_rgb', 'D1'), ('vu_strip_rgb', 'D37')]
# Montage retenu (2026-09-27) : vis M2 TETE SEULE, sans rondelle. On avait d'abord reserve
# l'enveloppe d'une rondelle plate (DIN 125 A2,2, O5,0) pour garder les deux options
# ouvertes -- gratuit tant qu'aucune carte n'etait routee. Ca a cesse de l'etre : le
# couloir libre a l'est du trou sur fx_returns_rgb vaut 1,45 mm avec la tete seule mais
# 0,25 mm avec la rondelle et sa marge, donc la rondelle imposait de refaire tout le coin
# nord de la carte. Elle achetait peu en echange : le guide est en plastique, la vis ne
# reprend aucun effort, et sur un trou NON METALLISE sans bague (np_thru_hole, "no
# annular") une rondelle repartit une charge qui n'existe pas.
#
# Rayon retenu = la plus grosse tete M2 courante, la cylindrique bombee ISO 7045 / DIN 7985
# a O4,0, soit 2,00 mm, plus 0,20 de marge. Les tetes fendue (DIN 84), bombee a six pans
# creux (ISO 7380) et cylindrique a six pans creux (DIN 912) font toutes O3,8 et passent
# donc avec 0,30 de marge.
HEAD_R = 4.0 / 2.0
HEAD_MARGIN = 0.2
WASHER_R, WASHER_MARGIN = HEAD_R, HEAD_MARGIN
print('== trou de light guide (LG1)')
for board, led in GUIDE_BOARDS:
    path = os.path.join(ROOT, 'hardware', 'main_module', 'pcb', board, board + '.kicad_pcb')
    _, axes, pads = parse(path)
    ok = led in axes and 'LG1' in axes
    if not ok:
        note(False, '%s : LG1 et %s presents' % (board, led))
        continue
    dx = axes['LG1'][0] - axes[led][0]
    dy = axes['LG1'][1] - axes[led][1]
    note(abs(dx) < TOL and abs(dy - GUIDE_DY) < TOL,
         '%-16s LG1 a (%+.3f, %+.3f) de %s == (0, %+.2f)' % (board, dx, dy, led, GUIDE_DY))

    hx, hy = axes['LG1']
    near = []
    for ref, (l, t, r, b) in pads.items():          # pastilles, toutes faces confondues
        if ref == 'LG1':
            continue
        near.append((math.hypot(hx - min(max(hx, l), r), hy - min(max(hy, t), b)), ref))
    src = open(path).read()
    for m in re.finditer(r'\n\t\(segment\s*\(start ([-\d.]+) ([-\d.]+)\)\s*'
                         r'\(end ([-\d.]+) ([-\d.]+)\)\s*\(width ([\d.]+)\)', src):
        ax, ay, bx, by, w = (float(v) for v in m.groups())
        vx, vy = bx - ax, by - ay
        l2 = vx * vx + vy * vy
        u = 0.0 if l2 == 0 else max(0.0, min(1.0, ((hx - ax) * vx + (hy - ay) * vy) / l2))
        near.append((math.hypot(hx - (ax + u * vx), hy - (ay + u * vy)) - w / 2, 'piste'))
    for m in re.finditer(r'\n\t\(via\s*\(at ([-\d.]+) ([-\d.]+)\)\s*\(size ([\d.]+)\)', src):
        vx, vy, sz = (float(v) for v in m.groups())
        near.append((math.hypot(hx - vx, hy - vy) - sz / 2, 'via'))
    worst = min(near)
    # Comparaison a EPS pres : le routeur vise exactement cette borne (son keepout vaut
    # HEAD_R + HEAD_MARGIN + demi-largeur de piste), donc l'egalite est le resultat
    # NORMAL, et un `>=` nu sur des flottants la refuse pour 1e-9.
    EPS = 1e-6
    note(worst[0] >= WASHER_R + WASHER_MARGIN - EPS,
         '%-16s cuivre le plus proche de LG1 %.2f mm (%s) -> jeu tete M2 O4 %+.2f >= %+.2f'
         % (board, worst[0], worst[1], worst[0] - WASHER_R, WASHER_MARGIN))

# --- Le temoin RGB-3 (WS2812B-2020 depuis le 2026-10-05, broches de gen_moses_rgb.LED_PINS) et son
#     brochage sur J1, lus dans la netlist exportee
# (kicad-cli sch export netlist --format kicadxml -o review/netlist.xml). DIN/DOUT/GND
# suivent les pots, le +3V3 et le +5V : pots+4, pots+5, pots+6.
import xml.etree.ElementTree as ET
print('== temoin adressable D1 et brochage J1 (netlist)')
for board, _zone, _rows, _sl in BOARDS:
    xml = os.path.join(ROOT, 'hardware', 'main_module', 'pcb', board, 'review', 'netlist.xml')
    root = ET.parse(xml).getroot()
    nets = {(n.get('ref'), n.get('pin')): net.get('name').rsplit('/', 1)[-1]
            for net in root.findall('nets/net') for n in net.findall('node')}
    pots = sum(1 for (r, pin) in nets if r.startswith('RV') and pin == '2')
    from gen_moses_rgb import LED_PINS
    want = {('D1', LED_PINS['GND']): 'GND', ('D1', LED_PINS['DIN']): 'DIN', ('D1', LED_PINS['VDD']): '+5V', ('D1', LED_PINS['DOUT']): 'DOUT_LED',
            ('R1', '1'): 'DOUT_LED', ('R1', '2'): 'DOUT',
            ('J1', str(pots + 1)): 'GND', ('J1', str(pots + 2)): '+3V3', ('J1', str(pots + 3)): '+5V',
            ('J1', str(pots + 4)): 'DIN', ('J1', str(pots + 5)): 'DOUT', ('J1', str(pots + 6)): 'GND'}
    bad = {k: (nets.get(k), v) for k, v in want.items() if nets.get(k) != v}
    note(not bad, '%-16s D1 (GND, DIN, +5V, DOUT) et J1.%d..%d = DIN, DOUT, GND%s'
         % (board, pots + 4, pots + 6, '' if not bad else ' -- ecarts %s' % bad))
    note(not any(v.startswith('STATUS_') for v in nets.values()), '%-16s plus aucun net STATUS_*' % board)
    # CEM : 100 nF curseur -> GND par pot, pattes MP a GND, 3 extremites par curseur.
    bad = []
    for i in range(1, pots + 1):
        rv = 'RV%d' % i; wiper = nets.get((rv, '2'))
        caps = [r for (r, pin), n in nets.items() if r.startswith('C') and pin == '1' and n == wiper and nets.get((r, '2')) == 'GND']
        ends = {k for k, n in nets.items() if n == wiper}
        if nets.get((rv, 'MP')) != 'GND' or len(caps) != 1 or len(ends) != 3:
            bad.append((rv, nets.get((rv, 'MP')), caps, sorted(ends)))
    note(not bad, '%-16s 100 nF par curseur, MP a GND, 3 extremites%s' % (board, '' if not bad else ' -- %s' % bad))

print()
if fails:
    print('%d CONTROLE(S) EN ECHEC' % len(fails))
    sys.exit(1)
print('TOUT EST CONFORME')
