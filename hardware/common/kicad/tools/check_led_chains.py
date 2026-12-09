#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Suit chaque ligne de donnees LED de bout en bout et publie led_chains.json (contrat firmware).

    python3 hardware/common/kicad/tools/check_led_chains.py

Pico GPn -> 100 R -> Jxx.7 (mere) -> J1.7 (fille) -> D1.2 ... Dn.4 -> J1.8 -> [mere -> fille
suivante]. Echoue si une broche DIN de la mere n'arrive pas sur un DIN de fille, si une
chaine n'a pas l'ordre de son channel_map.csv, ou si les longueurs ne sont pas
36 / 36 / 36 / 36 / 37 / 43 (Booth + les six temoins Input A-D, FX A-B).

Lit connector_map.csv et gpio_map.csv de la mere (gen_motherboard_smd.py --schematic) et
review/netlist.xml + channel_map.csv de chaque fille (kicad-cli sch export netlist).
"""
import csv
import json
import xml.etree.ElementTree as ET
from pathlib import Path
import sys
sys.path.insert(0, str(Path(__file__).resolve().parent))
from gen_moses_rgb import LED_PINS as PIN, LED_LCSC, LED_MA_PER_CHANNEL, LED_MA_IDLE

ROOT = Path(__file__).resolve().parents[4]
P = ROOT / 'hardware/main_module/pcb'
M = P / 'ctrl_motherboard_smd_reordered'
con = {(r['connector'], r['pin']): r['net'] for r in csv.DictReader((M / 'connector_map.csv').open())}
gpio = {r['net']: int(r['pico_pin']) for r in csv.DictReader((M / 'gpio_map.csv').open())}
PICO_GP = {4: 2, 5: 3, 6: 4, 7: 5, 12: 9, 20: 15}          # broche du module -> GPn
DAUGHTER = {'J10': 'moses_band_rgb', 'J11': 'moses_band_rgb', 'J12': 'moses_band_rgb', 'J13': 'moses_band_rgb',
            'J14': 'vu_strip_rgb', 'J15': 'vu_strip_rgb',
            'J20': 'input_strip_rgb', 'J21': 'input_strip_rgb', 'J22': 'input_strip_rgb', 'J23': 'input_strip_rgb',
            'J24': 'fx_returns_rgb', 'J25': 'fx_returns_rgb'}
# broches DIN / DOUT du connecteur, cote mere ET cote fille (memes numeros) : 2x8 = 7/8 ;
# 2x6 = pots+4 / pots+5, soit 10/11 sur les Input (6 pots) et 7/8 sur les FX (3 pots).
PINS = {'J10': (7, 8), 'J11': (7, 8), 'J12': (7, 8), 'J13': (7, 8), 'J14': (7, 8), 'J15': (7, 8),
        'J20': (10, 11), 'J21': (10, 11), 'J22': (10, 11), 'J23': (10, 11), 'J24': (7, 8), 'J25': (7, 8)}


def walk(board, din_pin, dout_pin):
    """Ordre physique de la chaine d'une fille, lu dans sa netlist ; verifie channel_map.csv."""
    root = ET.parse(P / board / 'review/netlist.xml').getroot()
    nets = {(n.get('ref'), n.get('pin')): net.get('name').rsplit('/', 1)[-1]
            for net in root.findall('nets/net') for n in net.findall('node')}
    assert nets[('J1', str(din_pin))] == 'DIN', (board, din_pin, nets.get(('J1', str(din_pin))))
    assert nets[('J1', str(dout_pin))] == 'DOUT', (board, dout_pin, nets.get(('J1', str(dout_pin))))
    # CEM : R1 (33 R) entre la derniere LED (DOUT_LED) et J1 (DOUT).
    assert nets[('R1', '1')] == 'DOUT_LED' and nets[('R1', '2')] == 'DOUT', (board, 'R1')
    leds = sorted({r for r, _ in nets if r.startswith('D')}, key=lambda r: int(r[1:]))
    for r in leds:
        assert nets[(r, PIN['GND'])] == 'GND' and nets[(r, PIN['VDD'])] == '+5V', (board, r)
    order = [r for r in leds if nets[(r, PIN['DIN'])] == 'DIN']
    assert len(order) == 1, (board, order)
    while nets[(order[-1], PIN['DOUT'])] != 'DOUT_LED':
        nxt = [r for r in leds if nets[(r, PIN['DIN'])] == nets[(order[-1], PIN['DOUT'])]]
        assert len(nxt) == 1, (board, order[-1])
        order.append(nxt[0])
    assert len(order) == len(leds), (board, len(order), len(leds))
    cm = P / board / 'channel_map.csv'
    if cm.exists():
        rows = list(csv.DictReader(cm.open()))
        assert [r['led'] for r in rows] == order, (board, 'channel_map.csv ne suit pas la chaine')
    return order


lines = []
for k in range(6):
    src = f'VU{k}_DATA'
    gp = PICO_GP[gpio[src]]
    j = next(c for (c, pin), net in con.items() if pin == '7' and net == f'VU{k}_DIN')
    boards = []
    while True:
        din, dout = PINS[j]
        order = walk(DAUGHTER[j], din, dout)
        boards.append(dict(connector=j, board=DAUGHTER[j], leds=len(order), first=order[0], last=order[-1]))
        nxt = con.get((j, str(dout)))
        if not nxt or nxt == 'NC':
            break
        j = next(c for (c, pin), net in con.items() if c in PINS and net == nxt and int(pin) == PINS[c][0])
    lines.append(dict(gpio=gp, pico_pin=gpio[src], net=src, boards=boards,
                      length=sum(b['leds'] for b in boards)))
lengths = [l['length'] for l in lines]
assert lengths == [36, 36, 36, 36, 37, 43], lengths
assert [b['connector'] for b in lines[5]['boards']] == ['J15', 'J20', 'J21', 'J22', 'J23', 'J24', 'J25']
# Timing de la fiche Worldsemi WS2812B-2020-V6 (LED depuis le 2026-10-05 ; la XL-3210 avait le
# sien, plus large) : T0H 0,22..0,38, T1H 0,58..1,0, T0L 0,58..1,0, T1L 0,58..1,0 us, periode
# >= 1,25 us, reset >= 280 us (on prend 300). Valeurs typ = celles a programmer, toutes dans la fenetre.
TIMING = dict(t0h_min=0.22, t0h_max=0.38, t0h_typ=0.30, t0l_min=0.58, t0l_max=1.0, t0l_typ=0.95,
              t1h_min=0.58, t1h_max=1.0, t1h_typ=0.65, t1l_min=0.58, t1l_max=1.0, t1l_typ=0.60,
              period_min=1.25, period_typ=1.25, reset_min=280)
n_leds = sum(l['length'] for l in lines)
per_led_a = (3 * LED_MA_PER_CHANNEL + LED_MA_IDLE) / 1000
out = dict(protocol='WS2812B', bitrate=800000, colour_order='GRB', reset_us=300, timing_us=TIMING,
           led='WS2812B-2020-V6 (LCSC %s)' % LED_LCSC, ma_per_channel=LED_MA_PER_CHANNEL, ma_idle_per_led=LED_MA_IDLE,
           instrument_leds=n_leds, instrument_5v_current_a_white=round(n_leds * per_led_a, 3),
           power_rule='SENSE_5V (GP28 / ADC2, pont 100k/10k) surveille EN CONTINU : lignes basses tant que '
                      '< 0.39 V (+5V < 4.3 V), trame noire immediate des que >= 0.39 V, retour aux lignes basses '
                      'a la perte du 5 V (le Pico peut rester alimente par USB a travers D1).',
           lines=lines)
(P / 'led_chains.json').write_text(json.dumps(out, indent=2) + '\n')
print('PASS', lengths, '->', P / 'led_chains.json')
