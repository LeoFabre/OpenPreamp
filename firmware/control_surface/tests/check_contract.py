#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Compare le firmware aux fichiers qui font foi dans hardware/ : un brochage ou un timing qui
diverge doit casser ce test, pas une carte."""
import csv, json, math, re, subprocess, sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
FW = HERE.parent
PCB = FW.parent.parent / 'hardware/main_module/pcb'
BOARD = PCB / 'ctrl_motherboard_smd_reordered'
checks = failed = 0


def check(cond, msg):
    global checks, failed
    checks += 1
    if not cond:
        failed += 1
        print('  FAIL', msg)


# Brochage physique du Pico : broche -> GP.
PICO = {1: 0, 2: 1, 4: 2, 5: 3, 6: 4, 7: 5, 9: 6, 10: 7, 11: 8, 12: 9, 14: 10, 15: 11, 16: 12, 17: 13, 19: 14,
        20: 15, 21: 16, 22: 17, 24: 18, 25: 19, 26: 20, 27: 21, 29: 22, 31: 26, 32: 27, 34: 28}
pins = {m[0]: int(m[1]) for m in re.findall(r'#define GP_(\w+)\s+(\d+)', (FW / 'src/hw/pins.h').read_text())}
seen = 0
for row in csv.DictReader((BOARD / 'gpio_map.csv').open()):
    net, pin = row['net'], int(row['pico_pin'])
    if net in {'GND', 'NC', '+3V3', 'PICO_VSYS'}:
        continue
    seen += 1
    check(net in pins, f'{net} absent de pins.h')
    check(pins.get(net) == PICO[pin], f'{net}: pins.h GP{pins.get(net)} != broche {pin} = GP{PICO[pin]}')
check(seen == 25, f'gpio_map: {seen} signaux au lieu de 25')

chains = json.load((PCB / 'led_chains.json').open())
layout = (FW / 'src/pure/led_layout.h').read_text()
lens = [int(x) for x in re.search(r'led_line_len\[LED_LINES\] = \{([^}]*)\}', layout)[1].split(',')]
check(lens == [l['length'] for l in chains['lines']], 'longueurs de lignes != led_chains.json')
hw = (FW / 'src/hw/leds_hw.c').read_text()
order = re.search(r'kLineGpio\[LED_LINES\] = \{([^}]*)\}', hw)[1]
order = [pins[x.strip()[3:]] for x in order.split(',') if x.strip()]
check(order == [l['gpio'] for l in chains['lines']], f'ordre des lignes {order}')
check(chains['colour_order'] == 'GRB', 'ordre des couleurs')
check(chains['instrument_leds'] == sum(lens) == 224, 'total LED')

# Timing : les 3 durees du programme PIO a 20 MHz (50 ns le cycle).
T = {m[0]: int(m[1]) for m in re.findall(r'\.define public (T\d) (\d+)', (FW / 'src/hw/ws2812.pio').read_text())}
t = chains['timing_us']
t0h, t0l = T['T1'] * 50, (T['T2'] + T['T3']) * 50
t1h, t1l = (T['T1'] + T['T2']) * 50, T['T3'] * 50
for name, v in (('t0h', t0h), ('t0l', t0l), ('t1h', t1h), ('t1l', t1l)):
    check(abs(v / 1000 - t[name + '_typ']) < 1e-9, f'{name} {v} ns != {t[name + "_typ"]} us')
    check(t[name + '_min'] <= v / 1000 <= t[name + '_max'], f'{name} hors tolerance')
check(t0h + t0l == 1250 and t1h + t1l == 1250, 'periode')
check('20000000' in hw, 'horloge PIO 20 MHz')
check(chains['reset_us'] == 300, 'reset du contrat')
# Une SM, six lignes l'une apres l'autre : la trame doit tenir dans la periode, reset compris.
frame_us = sum(lens) * 24 * 1.25
check(frame_us + 6 * 40 + 300 < 16000, f'trame {frame_us} us')

# Mapping : ce que rend le code == channel_map.csv.
out = subprocess.run([sys.argv[1]], capture_output=True, text=True, check=True).stdout
code = {tuple(l.split(',')) for l in out.split() if not l.startswith('geo,')}
for board in ('moses_band_rgb', 'vu_strip_rgb'):
    rows = [r for r in csv.DictReader((PCB / board / 'channel_map.csv').open()) if r['bar'] != 'status']
    check({(r['index'], r['bar'], r['segment']) for r in rows} == code, f'{board}/channel_map.csv')
variants = json.load((PCB / 'vu_strip_rgb/assembly_variants.json').open())
check(variants['Booth']['visual_index'] == '17 - segment', 'inversion Booth')
check(variants['Master']['status_led'] == 'dark' and variants['Booth']['status_led'] == 'used', 'D37')

# Geometrie (led_geo.c) : chaque position de chaine, recalculee depuis le generateur de facade.
# Chaine -> (barre, segment de carte) par channel_map.csv ; segment de carte -> LED du generateur ;
# segment visuel par assembly_variants.json. Rien n'est repris de render.c.
sys.path.insert(0, str(FW.parent.parent / 'hardware/main_module/faceplate/main_module_faceplate'))
import main_module_faceplate as fp  # noqa: E402
check(fp.adsk is None, 'generateur importe hors Fusion')
P = fp.PARAMS
_, _, m_vus = fp.moses_bands(P)
b_pots, b_vus = fp.master_bridge(P)
master = next(q for q in b_pots if q['label'] == 'master')
_, booth_leds = fp.booth(P)
GEO_MOSES, GEO_OUT, GEO_STATUS, GEO_DARK = range(4)
LEN = lens
dump = {}
for l in out.split():
    if l.startswith('geo,'):
        li, i, kind, col, seg, dq = (int(x) for x in l.split(',')[1:])
        dump[(li, i)] = (kind, col, seg, dq)
check(len(dump) == 6 * 43, f'geo : {len(dump)} positions sorties au lieu de 258')


def dist(it):
    return math.hypot(it['x'] - master['x'], it['y'] - master['y'])


moses_rows = {int(r['index']): r for r in csv.DictReader((PCB / 'moses_band_rgb/channel_map.csv').open())}
strip_rows = {int(r['index']): r for r in csv.DictReader((PCB / 'vu_strip_rgb/channel_map.csv').open())}
# Les colonnes de VU Moses de gauche a droite. Ligne VUk = J1k = MOSES_(k+1) (bom.csv) = pots
# POT_MOS(k+1)_* = MOSES_BAND(k+1) = bande k du generateur, 'sub bass' a gauche.
m_xs = sorted({round(v['x'], 3) for v in m_vus})
check(len(m_xs) == 8, f'{len(m_xs)} colonnes de VU Moses')
moses_pos = {(m_xs.index(round(v['x'], 3)), v['idx']): v for v in m_vus}
for v in m_vus:   # 'a' = LEVEL a gauche dans sa bande, 'b' = GR a droite
    check((m_xs.index(round(v['x'], 3)) % 2 == 0) == (v['col'] == 'a'), f'colonne Moses {v}')
inv = {'Master': variants['Master']['visual_index'], 'Booth': variants['Booth']['visual_index']}
check(inv == {'Master': 'segment', 'Booth': '17 - segment'}, 'assembly_variants : regle visuelle')
STATUS_LABELS = ['input a', 'input b', 'input c', 'input d', 'fx a', 'fx b']
knobs = {it['label']: it for it in fp.left_block(P) if it.get('cap') == 'medium'}
gain_leds = fp.gain_leds(P)
check(len(gain_leds) == 6, 'six temoins de gain')
status_pos = [min(gain_leds, key=lambda g, k=knobs[n]: math.hypot(g['x'] - k['x'], g['y'] - k['y']))
              for n in STATUS_LABELS]
check(len({(g['x'], g['y']) for g in status_pos}) == 6, 'un temoin par bouton de gain')
check(len(booth_leds) == 1, 'une D37 Booth')
status_pos.append(booth_leds[0])
expect, used = {}, []
for li in range(6):
    for i in range(43):
        e, pos = (GEO_DARK, 0, 0), None
        if li < 4 and i < LEN[li]:
            r = moses_rows[i]
            col = 2 * li + (0 if r['bar'] == 'level' else 1)
            pos = moses_pos[(col, int(r['segment']))]
            e = (GEO_MOSES, col, int(r['segment']))
        elif li in (4, 5) and i < 36:
            r = strip_rows[i]
            side, s = ('L', 'Master') if li == 4 else ('R', 'Booth')
            pos = next(v for v in b_vus if v['side'] == side and v['bar'] == r['bar'] and v['idx'] == int(r['segment']))
            seg = int(r['segment']) if inv[s] == 'segment' else 17 - int(r['segment'])
            e = (GEO_OUT, 0, seg)
        elif li == 5 and i < LEN[5]:
            check(i == 36 or strip_rows.get(i) is None, 'index statut')
            rank = 6 if i == 36 else i - 37
            pos = status_pos[rank]
            e = (GEO_STATUS, rank, 0)
        if pos is not None:
            used.append((round(pos['x'], 3), round(pos['y'], 3)))
        got = dump.get((li, i), (-1, -1, -1, -1))
        check(got[:3] == e, f'geo ligne {li} index {i} : {got[:3]} au lieu de {e}')
        d = dist(pos) if pos is not None else 0.0
        check(abs(got[3] - d * 16) <= 1, f'geo ligne {li} index {i} : distance {got[3] / 16} au lieu de {d:.3f} mm')
        expect[(li, i)] = (e, d)
all_leds = len(m_vus) + len(b_vus) + len(status_pos)
check(len(used) == len(set(used)) == all_leds == 223, f'geo : {len(set(used))} LED distinctes, {all_leds} au generateur')
check(sum(1 for (k, _, _), _ in expect.values() if k != GEO_DARK) == 223, 'geo : 223 positions non sombres')
# seg 0 = cote potard Master : sur chaque barre de sortie, la distance croit avec le segment visuel.
for li in (4, 5):
    for bar_first in (0, 18):
        segs = sorted((expect[(li, i)][0][2], expect[(li, i)][1]) for i in range(bar_first, bar_first + 18))
        check([s for s, _ in segs] == list(range(18)) and all(a[1] < b[1] for a, b in zip(segs, segs[1:])),
              f'ligne {li} barre {bar_first} : segment visuel 0 pas du cote du potard Master')

# Pots : l'ordre de scan que pot_names.h et render.h supposent.
exp = [f'POT_IN{l}_{i}' for l in 'ABCD' for i in range(1, 7)]
exp += [f'POT_FX{l}_{i}' for l in 'AB' for i in range(1, 4)]
exp += [f'POT_EQ_{i}' for i in range(1, 14)]
exp += [f'POT_MOS{m}_{i}' for m in range(1, 5) for i in range(1, 6)]
exp += ['POT_MASTER']
rows = list(csv.DictReader((BOARD / 'pot_scan_map.csv').open()))
check([r['net'] for r in rows] == exp, 'pot_scan_map.csv a change : revoir pot_names.h')
for i, r in enumerate(rows):
    check((int(r['bank']), int(r['channel'])) == divmod(i, 8), f'pot {i}: banc/voie')
rd = (FW / 'src/pure/render.h').read_text()
idx = {m[0]: int(m[1]) for m in re.findall(r'(POT_INDEX_\w+|POT_MOSES_STRIDE) = (\d+)', rd)}
for b in range(4):
    check(rows[idx['POT_INDEX_MOSES_LEVEL_0'] + b * idx['POT_MOSES_STRIDE']]['net'] == f'POT_MOS{b + 1}_5', 'pot level Moses')
check(rows[idx['POT_INDEX_MASTER']]['net'] == 'POT_MASTER', 'pot master')
check(idx['POT_INDEX_BOOTH'] == 64 and len(rows) == 64, 'booth hors de l arbre mux, index 64')

print(f'check_contract.py      {checks} checks, {failed} echecs')
sys.exit(1 if failed else 0)
