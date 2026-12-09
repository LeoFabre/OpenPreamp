#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Validate the saved RGB-3 motherboard: schematic/PCB parity, pin tables, daughter interfaces.

    python3 hardware/common/kicad/tools/check_motherboard_smd.py

Independent pin tables (not imported from the generator). Each daughter's J1 (exported from
its own schematic) is mapped onto the motherboard connector it mates with; a net that does
not line up is a harness that will not work. ERC/DRC remain separate gates.

RGB-3 (2026-09-30): six WS2812B data lines through 100 R, the status chain, permanent +3V3
on the VU harnesses, SENSE_5V on GP28. Everything I2C-display related is asserted ABSENT.
"""
import csv
import json
from pathlib import Path
import subprocess
import tempfile
import xml.etree.ElementTree as ET
from gen_motherboard_smd import ROOT, OUT, NAME, cli, parse, children, first, string


def require(ok, reason):
    if not ok: raise ValueError(reason)


def netlist(path):
    root = ET.parse(path).getroot()
    return root, {(p.get('ref'), p.get('pin')): n.get('name') for n in root.findall('nets/net') for p in n.findall('node')}


def export(folder, tmp):
    path = ROOT / 'hardware/main_module/pcb' / folder / (folder + '.kicad_sch')
    output = Path(tmp) / (folder + '.xml')
    subprocess.run([cli(), 'sch', 'export', 'netlist', '--format', 'kicadxml', '-o', str(output), str(path)],
                   check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    return netlist(output)


def footprints(board):
    out = {}
    for f in children(board, 'footprint'):
        attrs = {a for attr in children(f, 'attr') for a in attr[1:]}
        if 'board_only' in attrs:
            continue
        out[next(string(p[2]) for p in children(f, 'property') if string(p[1]) == 'Reference')] = f
    return out


def run(schematic_only=False):
    """schematic_only : ne compare pas au PCB sauvegarde (etape schema d'une revision, avant l'implantation)."""
    xml, nets = netlist(OUT / 'review/netlist.xml')
    comps = {c.get('ref'): c for c in xml.findall('components/comp')}
    fps = comps
    if not schematic_only:
        board = parse((OUT / (NAME + '.kicad_pcb')).read_text()); fps = footprints(board)
        require(set(fps) == set(comps), 'Schematic/PCB component set differs: %s' % sorted(set(fps) ^ set(comps)))
        pads = {}
        for ref, fp in fps.items():
            require(string(fp[1]) == comps[ref].findtext('footprint'), ref + ' footprint differs')
            for p in children(fp, 'pad'):
                if children(p, 'net'): pads[(ref, string(p[1]))] = string(first(p, 'net')[-1])
        require(pads == nets, 'Saved PCB pad nets differ from exported schematic')

    def pins(ref, expected):
        for pin, name in expected.items():
            require(nets.get((ref, str(pin))) == name, f'{ref}.{pin}: expected {name}, got {nets.get((ref, str(pin)))}')
    # Pico: GP2..GP5 = module pins 4..7, GP9 = 12, GP15 = 20, GP28/ADC2 = 34.
    pins('U1', {1: 'I2C_SDA', 2: 'I2C_SCL', 4: 'VU0_DATA', 5: 'VU1_DATA', 6: 'VU2_DATA', 7: 'VU3_DATA',
                12: 'VU4_DATA', 20: 'VU5_DATA', 31: 'POT_ADC0', 32: 'POT_BOOTH', 34: 'SENSE_5V', 36: '+3V3', 39: 'PICO_VSYS'})
    pins('D1', {1: 'PICO_VSYS', 2: '+5V'})
    pins('R501', {1: '+5V', 2: 'SENSE_5V'}); pins('R502', {1: 'SENSE_5V', 2: 'GND'}); pins('C502', {1: 'SENSE_5V', 2: 'GND'})
    # --- spec CEM 2026-09-30 : entree 5 V protegee, 1 nF aux sorties de mux, trous a GND, IDC hote CAN
    pins('J1', {1: '+5V_IN', 2: 'GND'})
    pins('F1', {1: '+5V_IN', 2: '+5V_F'})                       # fusible rearmable EN AMONT de la TVS
    require(comps['F1'].findtext('value').startswith('5A hold') and '2920' in comps['F1'].findtext('footprint'), 'F1 : 5 A de maintien en 2920 (budget 5 V 5,2 A avec les modules enfants, revue du 2026-10-01)')
    pins('D2', {1: '+5V_F', 2: 'GND'})                          # SMAJ5.0A : pastille 1 = bande = cathode, sur le rail
    pins('R608', {1: '+5V_F', 2: '+5V'}); pins('L1', {1: '+5V_F', 2: '+5V'})   # 0 R monte, self DNP en parallele
    pins('C4', {1: '+5V', 2: 'GND'})
    require(comps['C4'].findtext('value').startswith('1000u'), 'C4 doit faire 1000 uF')
    require(comps['L1'].get('dnp') == 'yes' or 'DNP' in (comps['L1'].findtext('value') or ''), 'L1 doit etre non montee (DNP)')
    for k, net in enumerate([f'MUX_L1_{i}' for i in range(8)] + ['POT_ADC0', 'POT_BOOTH']):
        pins(f'C{111 + k}', {1: net, 2: 'GND'})
        require(comps[f'C{111 + k}'].findtext('value').startswith('1n'), f'C{111 + k} doit faire 1 nF')
    for h in ('H1', 'H2', 'H3', 'H4'):
        pins(h, {1: 'GND'})
    pins('U1', {16: 'TERM_IN', 17: 'TERM_OUT'})
    require(nets.get(('U1', '19'), 'unconnected').startswith('unconnected'), 'TERM_EN (Pico 19) doit etre NC')
    require(not any(r in comps for r in ('R303', 'R304')), 'ancienne terminaison locale disparue')
    # --- port CAN integre (spec §4 + §10, ex carte can_port) : memes controles que check_can_port.py
    def ends(net): return {k for k, v in nets.items() if v == net}
    pins('J3', {1: 'GND', 2: 'CAN_L_BUS', 3: 'CAN_H_BUS', 4: '+12V_OUT', 5: 'PRES_IN'})
    pins('J4', {1: 'GND', 2: 'CAN_L_BUS', 3: 'CAN_H_BUS', 4: '+12V_OUT', 5: 'PRES_OUT'})
    pins('J5', {1: '+12V_IN', 2: 'GND'})
    require('IN' in comps['J3'].findtext('value') and 'OUT' in comps['J4'].findtext('value'), 'J3 = CAN IN (femelle), J4 = CAN OUT (male)')
    pins('L301', {1: 'CAN_H', 4: 'CAN_H_BUS', 2: 'CAN_L', 3: 'CAN_L_BUS'})
    require(comps['L301'].findtext('footprint') == 'nexus:L_CommonMode_TDK_ACT45B', 'L301 sur l empreinte TDK ACT45B')
    require(ends('CAN_H') == {('U302', '7'), ('L301', '1')} or ('U302', '7') in ends('CAN_H'), 'CAN_H : transceiver -> self')
    pins('D301', {1: 'CAN_H_BUS', 2: 'CAN_L_BUS', 3: 'GND'})
    # 12 V sur le cable (RD-65A) : fusible EN AMONT de la TVS, rien du 12 V ne touche le +5V de la carte
    pins('F301', {1: '+12V_IN', 2: '+12V_OUT'}); pins('D302', {1: '+12V_OUT', 2: 'GND'}); pins('C306', {1: '+12V_OUT', 2: 'GND'})
    require(comps['D302'].findtext('value').startswith('SMAJ15A'), 'D302 : TVS 15 V pour un rail 12 V')
    require('16V' in comps['F301'].findtext('value'), 'F301 : fusible tenu a 16 V')
    require(ends('+12V_IN') == {('J5', '1'), ('F301', '1')}, '+12V_IN = J5.1, F301.1 seulement')
    require(ends('+12V_OUT') == {('F301', '2'), ('D302', '1'), ('C306', '1'), ('J3', '4'), ('J4', '4')}, '+12V_OUT = F301.2, D302.1, C306.1, J3.4, J4.4 seulement')
    pins('R310', {1: 'PRES_IN', 2: 'PRES_IN_C'}); pins('R311', {1: 'PRES_OUT', 2: 'PRES_OUT_C'})
    pins('R312', {1: '+3V3', 2: 'PRES_IN_C'}); pins('R313', {1: 'PRES_OUT_C', 2: 'GND'})
    pins('D303', {1: '+3V3', 2: 'PRES_IN_C'}); pins('D305', {1: 'PRES_IN_C', 2: 'GND'})
    pins('D304', {1: '+3V3', 2: 'PRES_OUT_C'}); pins('D306', {1: 'PRES_OUT_C', 2: 'GND'})
    pins('C303', {1: 'PRES_IN_C', 2: 'GND'}); pins('C304', {1: 'PRES_OUT_C', 2: 'GND'})
    pins('U303', {3: 'PRES_IN_C', 2: 'REF_2V5', 1: 'TERM_IN_G', 5: 'REF_0V8', 6: 'PRES_OUT_C', 7: 'TERM_OUT_G', 8: '+5V', 4: 'GND'})
    pins('R314', {1: '+3V3', 2: 'REF_2V5'}); pins('R315', {1: 'REF_2V5', 2: 'GND'}); pins('R316', {1: '+3V3', 2: 'REF_0V8'}); pins('R317', {1: 'REF_0V8', 2: 'GND'})
    for r, v in (('R314', '10k'), ('R315', '30k'), ('R316', '30k'), ('R317', '10k'), ('R318', '1M'), ('R319', '1M'), ('R320', '10k'), ('R321', '10k'), ('R308', '120R'), ('R309', '120R'), ('R310', '1k'), ('R311', '1k'), ('R312', '10k'), ('R313', '10k')):
        require(comps[r].findtext('value').startswith(v), f'{r} doit valoir {v}')
    pins('R318', {1: 'TERM_IN_G', 2: 'PRES_IN_C'}); pins('R319', {1: 'TERM_OUT_G', 2: 'REF_0V8'})
    pins('R320', {1: '+5V', 2: 'TERM_IN_G'}); pins('R321', {1: '+5V', 2: 'TERM_OUT_G'})
    for q, r, g, t in (('Q301', 'R308', 'TERM_IN_G', 'TERM_IN_R'), ('Q302', 'R309', 'TERM_OUT_G', 'TERM_OUT_R')):
        pins(q, {1: g, 2: 'CAN_L_BUS', 3: t}); pins(r, {1: 'CAN_H_BUS', 2: t})
        require(comps[q].findtext('value').startswith('BSS138'), q + ' : BSS138 (seuil bas ET faible capacite, ~13 pF : 20 sur une chaine de 10)')
    pins('Q303', {1: 'TERM_IN_G', 2: 'GND', 3: 'TERM_IN'}); pins('Q304', {1: 'TERM_OUT_G', 2: 'GND', 3: 'TERM_OUT'})
    require(ends('TERM_IN') == {('U1', '16'), ('Q303', '3'), ('R301', '2')} and ends('TERM_OUT') == {('U1', '17'), ('Q304', '3'), ('R302', '2')}, 'TERM_x : Pico, pull-up et drain de l inverseur seulement')
    require(not any(r.startswith('R') and comps[r].findtext('value').startswith('100k') and r not in ('R501',) for r in comps), 'pas de 100 k de grille')
    require(comps['R501'].findtext('value') == '100k / 1%' and comps['R502'].findtext('value') == '10k / 1%', 'Wrong 5V sense divider')
    for k in range(6):
        pins(f'R60{k + 1}', {1: f'VU{k}_DATA', 2: f'VU{k}_DIN'})
        require(comps[f'R60{k + 1}'].findtext('value').startswith('100R'), f'R60{k + 1} is not 100 R')
        endpoints = {key for key, value in nets.items() if value == f'VU{k}_DIN'}
        require(endpoints == {(f'R60{k + 1}', '2'), (f'J{10 + k}', '7')}, f'VU{k}_DIN must join R60{k + 1} and J{10 + k}.7 only')
    gone = [n for n in set(nets.values()) if n.startswith(('RGB_', 'VU_SDB', '+3V3_DISPLAY', 'DISPLAY_', 'STATUS_OE')) or '_STATUS_' in n or n.endswith(('_SDA', '_SCL')) and n.startswith('VU')]
    require(not gone, 'RGB-2 nets still present: %s' % gone)
    require(not any(r in comps for r in ('U201', 'U202', 'U401', 'U402', 'U501', 'U502')), 'RGB-2 parts still present')

    potmap = []; interfaces = []
    with tempfile.TemporaryDirectory(prefix='nexus-mother-check-') as tmp:
        oldxml, old = export('ctrl_motherboard', tmp)
        for i in range(101, 110):
            for (ref, pin), net in old.items():
                if ref == f'U{i}': require(nets[(ref, pin)] == net.rsplit('/', 1)[-1], f'Analogue scan mapping changed: {ref}.{pin}')
        channelpins = (13, 14, 15, 12, 1, 5, 2, 4)
        for bank in range(8):
            for channel, pin in enumerate(channelpins):
                potmap.append(dict(index=bank * 8 + channel, bank=bank, channel=channel, driver=f'U{101 + bank}', pin=pin, net=nets[(f'U{101 + bank}', str(pin))]))
        require(len({p['net'] for p in potmap}) == 64 and all(p['net'].startswith('POT_') for p in potmap), 'Wrong pot count')
        # Each daughter's J1 -> the motherboard connector it mates with. Daughter-local net
        # names are renamed to the motherboard's; the status chain is threaded by position.
        status_chain = ['STATUS_DIN', 'STATUS_1', 'STATUS_2', 'STATUS_3', 'STATUS_4', 'STATUS_5', 'NC']
        for folder in ('moses_band_rgb', 'vu_strip_rgb', 'input_strip_rgb', 'fx_returns_rgb', 'eq_block', 'eq_block_2band'):
            daughter, dn = export(folder, tmp)
            dp = {int(pin): net.rsplit('/', 1)[-1] for (ref, pin), net in dn.items() if ref == 'J1'}
            refs = {'moses_band_rgb': range(10, 14), 'vu_strip_rgb': range(14, 16), 'input_strip_rgb': range(20, 24),
                    'fx_returns_rgb': range(24, 26), 'eq_block': range(26, 29), 'eq_block_2band': range(29, 31)}[folder]
            for ji in refs:
                ref = f'J{ji}'; expected = {}
                if folder in ('moses_band_rgb', 'vu_strip_rgb'):
                    dest = 'MASTER' if ji == 14 else 'BOOTH'
                    mapping = {'DIN': f'VU{ji - 10}_DIN', 'DOUT': 'STATUS_DIN' if ji == 15 else 'NC',
                               'POT_VU_1': 'POT_' + dest, 'TOGGLE': f'TOGGLE_{ji - 9}'}
                    mapping.update({f'POT_MOS_{i}': f'POT_MOS{ji - 9}_{i}' for i in range(1, 6)})
                elif folder in ('input_strip_rgb', 'fx_returns_rgb'):
                    dest = ('IN' + 'ABCD'[ji - 20]) if ji < 24 else ('FX' + 'AB'[ji - 24])
                    k = ji - 20
                    mapping = {f'POT_{i}': f'POT_{dest}_{i}' for i in range(1, 7)}
                    mapping.update({'DIN': status_chain[k], 'DOUT': status_chain[k + 1]})
                else:
                    start = {26: 1, 27: 4, 28: 7, 29: 10, 30: 12}[ji]
                    mapping = {f'POT_EQ_{i}': f'POT_EQ_{start + i - 1}' for i in range(1, 4)}
                for pin, dnet in dp.items():
                    expected[pin] = mapping.get(dnet, dnet)
                actual = {int(pin): (net if not net.startswith('unconnected-') else 'NC') for (r, pin), net in nets.items() if r == ref}
                require(actual == expected, f'{ref} does not match {folder}: {actual} / expected {expected}')
                interfaces.append(dict(connector=ref, daughter=folder, pins=len(expected)))
    require(len(interfaces) == 17, 'Not all daughter connectors checked')
    with (OUT / 'pot_scan_map.csv').open('w') as f:
        w = csv.DictWriter(f, fieldnames=list(potmap[0])); w.writeheader(); w.writerows(potmap)
    erc = json.loads((OUT / 'review/erc.json').read_text())
    require(not [v for sheet in erc['sheets'] for v in sheet['violations']], 'ERC is not clean')
    summary = dict(components=len(fps), nets=len(set(nets.values())), interfaces=interfaces, result='PASS')
    (OUT / 'review/structure.json').write_text(json.dumps(summary, indent=2) + '\n')
    print(json.dumps(dict(components=len(fps), nets=summary['nets'], interfaces=len(interfaces), result='PASS')))


if __name__ == '__main__':
    import sys
    run(schematic_only='--schematic-only' in sys.argv)
