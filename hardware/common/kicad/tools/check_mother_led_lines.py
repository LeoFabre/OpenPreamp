#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Mere RGB-3 : six lignes de donnees LED avec 100 R serie, chaine de statut J15.8 -> J20..J25,
SENSE_5V sur GP28, +3V3 permanent sur les nappes VU, plus rien de l'ancien bus RGB.

    python3 hardware/common/kicad/tools/check_mother_led_lines.py

Lit connector_map.csv, gpio_map.csv et bom.csv ecrits par gen_motherboard_smd.py --schematic.
"""
import csv
from pathlib import Path
ROOT = Path(__file__).resolve().parents[4]
D = ROOT / 'hardware/main_module/pcb/ctrl_motherboard_smd_reordered'
con = {(r['connector'], r['pin']): r['net'] for r in csv.DictReader((D / 'connector_map.csv').open())}
gpio = {r['pico_pin']: r['net'] for r in csv.DictReader((D / 'gpio_map.csv').open())}
# broche du module Pico -> GPn : 4 GP2, 5 GP3, 6 GP4, 7 GP5, 12 GP9, 20 GP15, 34 GP28
for k, (j, pin) in enumerate((('J10', '4'), ('J11', '5'), ('J12', '6'), ('J13', '7'), ('J14', '12'), ('J15', '20'))):
    assert con[(j, '7')] == f'VU{k}_DIN', (j, con[(j, '7')])
    assert gpio[pin] == f'VU{k}_DATA', (pin, gpio[pin])
    assert con[(j, '5')] == '+3V3', (j, '5', con[(j, '5')])
    assert con[(j, '9')] == 'GND' and con[(j, '6')] == 'GND' and con[(j, '10')] == 'GND', j
    assert con[(j, '8')] == ('STATUS_DIN' if j == 'J15' else 'NC'), (j, '8', con[(j, '8')])
for j in ('J14', 'J15'):
    assert all(con[(j, p)] == 'GND' for p in ('12', '13', '14', '15', '16')), j
# chaine de statut : Booth (J15.8) -> INA (J20) -> INB -> INC -> IND -> FXA (J24) -> FXB (J25)
# DIN/DOUT/GND = pots+4 / pots+5 / pots+6 : 10/11/12 sur les Input (6 pots), 7/8/9 sur les FX (3 pots).
hop = [('J20', 10, 11), ('J21', 10, 11), ('J22', 10, 11), ('J23', 10, 11), ('J24', 7, 8), ('J25', 7, 8)]
prev = 'STATUS_DIN'
assert con[('J15', '8')] == prev
for i, (j, din, dout) in enumerate(hop):
    assert con[(j, str(din))] == prev, (j, din, con[(j, str(din))], prev)
    assert con[(j, str(din + 2))] == 'GND', (j, din + 2)
    prev = con[(j, str(dout))]
    assert prev == (f'STATUS_{i + 1}' if i < 5 else 'NC'), (j, dout, prev)
assert gpio['34'] == 'SENSE_5V'
bom = {r['reference']: r for r in csv.DictReader((D / 'bom.csv').open())}
gone = ('U201', 'U202', 'C201', 'C202', 'U401', 'U402', 'C401', 'C402', 'R401', 'R402', 'R403', 'R404',
        'U501', 'U502', 'R503', 'R504', 'R505', 'C501', 'C503', 'C504', 'R201', 'R218')
assert not any(r in bom for r in gone), [r for r in gone if r in bom]
assert all(f'R60{k}' in bom for k in range(1, 7)), '100 R serie manquantes'
assert all(r in bom for r in ('R501', 'R502', 'C502')), 'pont SENSE_5V manquant'
assert not any(n.startswith(('RGB_', 'VU_SDB', '+3V3_DISPLAY', 'DISPLAY_', 'STATUS_OE')) or '_STATUS_' in n
               for n in list(con.values()) + list(gpio.values())), 'anciens nets encore la'
print('mere : lignes LED, chaine de statut, SENSE_5V et +3V3 des nappes conformes')
