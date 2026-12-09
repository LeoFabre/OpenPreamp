#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Build a separate CMS/RGB motherboard prototype; never overwrite an existing PCB.

The legacy netlist is exported read-only to retain the 64-pot scan order and CAN/Bela
wiring. Run --schematic with Python 3; --pcb with KiCad's bundled Python.
"""
import argparse
import copy
import csv
import json
import math
from pathlib import Path
import shutil
import subprocess
import tempfile
import uuid
import xml.etree.ElementTree as ET

import gen_moses_rgb as rgb
from kicad_paths import library_dir
import model_overrides

ROOT = rgb.ROOT
NAME = 'ctrl_motherboard_smd_reordered'
OUT = ROOT / 'hardware/main_module/pcb' / NAME
# 'reordered' = motherboard_layout_reordered.py (la mere actuelle) ; 'legacy' = l'implantation
# historique 182 x 114 (projet ctrl_motherboard_smd, supprime le 2026-09-30, dans git).
LAYOUT = 'reordered'
SOURCE = ROOT / 'hardware/main_module/pcb/ctrl_motherboard'
NS = uuid.uuid5(uuid.NAMESPACE_URL, 'nexus:ctrl_motherboard_smd:v1')
uid = lambda key: str(uuid.uuid5(NS, key))
ROOT_ID = uid('root')
q, parse, emit, children, first, string = rgb.quote, rgb.parse, rgb.emit, rgb.children, rgb.first, rgb.string
RFP = 'Resistor_SMD:R_0805_2012Metric'
CFP = 'Capacitor_SMD:C_0805_2012Metric'
# RGB-3 (2026-09-30) : les six VU et les six temoins de statut sont des chaines WS2812B.
# Plus de TCA9548 (rgb_bus), plus de PCA9685 (status_pwm), plus de sequenceur +3V3_DISPLAY :
# six lignes de donnees du Pico a travers 100 R, et le +5V surveille par un pont sur GP28.
GROUPS = ['controller', 'analog_mux', 'can_bela', 'can_port', 'power_sequence', 'led_lines', 'vu_connectors', 'other_connectors']
TITLES = ['Pico controller / revised GPIO allocation', '64 analogue inputs / 1 nF at each mux output',
          'CAN transceiver and Bela I2C',
          'CAN port (DMX-style XLR5 IN/OUT): presence, auto 120 R termination, protections -- reusable block for child modules',
          '5V entry / polyfuse, TVS, 1000 uF / 5V sense / USB isolation',
          'Six WS2812B data lines / 100 R series / status chain',
          'Moses x4 / Master / Booth / 16-pin IDC RGB-3', 'Input / FX / EQ harnesses']


def cli():
    return shutil.which('kicad-cli') or str(Path.home() / 'Applications/KiCad/KiCad.app/Contents/MacOS/kicad-cli')


def legacy_parts():
    with tempfile.TemporaryDirectory(prefix='nexus-mother-') as tmp:
        target = Path(tmp) / 'source.xml'
        subprocess.run([cli(), 'sch', 'export', 'netlist', '--format', 'kicadxml', '-o', str(target), str(SOURCE / 'ctrl_motherboard.kicad_sch')], check=True)
        tree = ET.parse(target).getroot()
    nets = {}
    for n in tree.findall('nets/net'):
        name = n.get('name')
        name = None if name.startswith('unconnected-') else name.rsplit('/', 1)[-1]
        for p in n.findall('node'):
            nets.setdefault(p.get('ref'), {})[p.get('pin')] = name
    parts = {}
    for c in tree.findall('components/comp'):
        ref = c.get('ref'); lib = c.find('libsource')
        parts[ref] = dict(ref=ref, lib=lib.get('lib') + ':' + lib.get('part'), value=c.findtext('value'),
                          footprint=c.findtext('footprint'), nets=nets[ref], uuid=uid(ref))
    return parts


def can_port_block(add, group='can_bela', source=True):
    """Port CAN facon DMX integre a la mere (spec CEM §4 + §10) : A REPRENDRE TEL QUEL dans la carte
    mere de chaque module enfant (memes references 3xx, memes nets ; seul le transceiver et les
    lignes TERM_x / CAN_TX / CAN_RX du microcontroleur changent d'un module a l'autre).

    - J3 = CAN IN (XLR5 femelle de panneau Neutrik NC5FD-L-1, a souder, 5 fils vers ce JST XH 1x5),
      J4 = CAN OUT (NC5MD-L-1 male) ; brochage DMX : 1 GND, 2 CAN_L, 3 CAN_H, 4 +12V_OUT, 5 PRESENCE.
    - CAN_H/CAN_L (transceiver) -> L301 self de mode commun TDK ACT45B (enroulements 1-4 et 2-3)
      -> CAN_H_BUS/CAN_L_BUS (XLR) ; D301 NUP2105L sur le bus.
    - Le cable porte du 12 V (revision du 2026-10-01 : a 5 V la chute dans 9 x 30 cm de DMX 0,22 mm2
      ne laissait que 0,17 A par module ; l'alim est une Mean Well RD-65A, 5 V 6 A + 12 V 3 A).
      source=True (main module) : J5 bornier 12 V -> F301 (2,5 A rearmable, 2920, 16 V) -> +12V_OUT
      (XLR broche 4), D302 SMAJ15A en aval du fusible, C306 10 uF. Un module enfant (source=False)
      recoit +12V_OUT du cable et y prend son buck 12 -> 5 V local (bloc a dessiner avec sa mere).
    - presence : IN tire la broche 5 a 3,3 V (R312 10 k), OUT a GND (R313 10 k) ; un cable droit
      OUT -> IN met les deux en parallele, les comparateurs voient 1,8 V (IN) / 1,5 V (OUT) avec
      les 1 k serie (R310/R311) ; ecretage 2 x 1N4148W par port (D303/D304 vers +3V3, D305/D306
      vers GND), 1 nF (C303/C304).
    - U303 LM393 : A compare PRES_IN (+A) a 2,5 V (R314 10 k / R315 30 k) -> haute si IN vide ;
      B compare 0,8 V (+B, R316 30 k / R317 10 k) a PRES_OUT (-B) -> haute si OUT vide ;
      hysteresis 1 M (R318/R319) vers « + » ; pull-up 10 k sur +5V (R320/R321), aucun pull-down.
    - sortie haute = port vide = 120 R enclenche : BSS138 (Q301/Q302, seuil 0,8..1,5 V, source a
      CAN_L) en serie avec R308/R309 120 R entre CAN_H_BUS et CAN_L_BUS. BSS138 et non AO3400A
      (code « base ») : un interrupteur ouvert reste une capacite sur le bus, ~13 pF contre ~150 pF,
      et une chaine de 10 modules en porte 20 (3 nF d'AO3400A ralentissaient les fronts de ~200 ns).
      Q303/Q304 (2N7002)
      inversent le noeud de grille vers TERM_IN/TERM_OUT (tires a 3,3 V par R301/R302) : jamais
      5 V sur une GPIO. C305 100 n sur le +5V du LM393.
    """
    R = lambda ref, value, a, b: add(ref, group, 'Device:R', value, RFP, {1:a, 2:b})
    JST = 'Connector_JST:JST_XH_B5B-XH-A_1x05_P2.50mm_Vertical'
    add('J3', group, 'Connector_Generic:Conn_01x05', 'CAN IN / XLR5 femelle NC5FD-L-1', JST,
        {1:'GND', 2:'CAN_L_BUS', 3:'CAN_H_BUS', 4:'+12V_OUT', 5:'PRES_IN'})
    add('J4', group, 'Connector_Generic:Conn_01x05', 'CAN OUT / XLR5 male NC5MD-L-1', JST,
        {1:'GND', 2:'CAN_L_BUS', 3:'CAN_H_BUS', 4:'+12V_OUT', 5:'PRES_OUT'})
    add('L301', group, 'nexus:CMC_ACT45B', 'ACT45B-101-2P-TL003 / 100uH', 'nexus:L_CommonMode_TDK_ACT45B',
        {1:'CAN_H', 4:'CAN_H_BUS', 2:'CAN_L', 3:'CAN_L_BUS'})
    add('D301', group, 'Power_Protection:NUP2105L', 'NUP2105L', 'Package_TO_SOT_SMD:SOT-23', {1:'CAN_H_BUS', 2:'CAN_L_BUS', 3:'GND'})
    if source:
        add('J5', group, 'Connector_Generic:Conn_01x02', '12V IN / RD-65A sortie 12 V',
            'TerminalBlock_Phoenix:TerminalBlock_Phoenix_MKDS-1,5-2-5.08_1x02_P5.08mm_Horizontal', {1:'+12V_IN', 2:'GND'})
        add('F301', group, 'Device:Polyfuse', '2.5A hold 5A trip / 2920 16V', 'Fuse:Fuse_2920_7451Metric', {1:'+12V_IN', 2:'+12V_OUT'})
        add('C306', group, 'Device:C', '10u / 50V X5R', 'Capacitor_SMD:C_1206_3216Metric', {1:'+12V_OUT', 2:'GND'})
    add('D302', group, 'Diode:SMAJ15A', 'SMAJ15A / TVS 12V', 'Diode_SMD:D_SMA', {1:'+12V_OUT', 2:'GND'})
    add('U303', group, 'nexus:LM393_1U', 'LM393DR2G', 'Package_SO:SOIC-8_3.9x4.9mm_P1.27mm',
        {3:'PRES_IN_C', 2:'REF_2V5', 1:'TERM_IN_G', 5:'REF_0V8', 6:'PRES_OUT_C', 7:'TERM_OUT_G', 8:'+5V', 4:'GND'})
    R('R310', '1k', 'PRES_IN', 'PRES_IN_C'); R('R311', '1k', 'PRES_OUT', 'PRES_OUT_C')
    R('R312', '10k', '+3V3', 'PRES_IN_C'); R('R313', '10k', 'PRES_OUT_C', 'GND')
    for ref, net in (('D303', 'PRES_IN_C'), ('D304', 'PRES_OUT_C')):
        add(ref, group, 'Diode:1N4148W', '1N4148W', 'Diode_SMD:D_SOD-123', {1:'+3V3', 2:net})
    for ref, net in (('D305', 'PRES_IN_C'), ('D306', 'PRES_OUT_C')):
        add(ref, group, 'Diode:1N4148W', '1N4148W', 'Diode_SMD:D_SOD-123', {1:net, 2:'GND'})
    add('C303', group, 'Device:C', '1n / 50V X7R', CFP, {1:'PRES_IN_C', 2:'GND'})
    add('C304', group, 'Device:C', '1n / 50V X7R', CFP, {1:'PRES_OUT_C', 2:'GND'})
    R('R314', '10k', '+3V3', 'REF_2V5'); R('R315', '30k', 'REF_2V5', 'GND')
    R('R316', '30k', '+3V3', 'REF_0V8'); R('R317', '10k', 'REF_0V8', 'GND')
    R('R318', '1M', 'TERM_IN_G', 'PRES_IN_C'); R('R319', '1M', 'TERM_OUT_G', 'REF_0V8')
    R('R320', '10k', '+5V', 'TERM_IN_G'); R('R321', '10k', '+5V', 'TERM_OUT_G')
    add('Q301', group, 'Transistor_FET:BSS138', 'BSS138', 'Package_TO_SOT_SMD:SOT-23', {1:'TERM_IN_G', 2:'CAN_L_BUS', 3:'TERM_IN_R'})
    add('Q302', group, 'Transistor_FET:BSS138', 'BSS138', 'Package_TO_SOT_SMD:SOT-23', {1:'TERM_OUT_G', 2:'CAN_L_BUS', 3:'TERM_OUT_R'})
    R('R308', '120R', 'CAN_H_BUS', 'TERM_IN_R'); R('R309', '120R', 'CAN_H_BUS', 'TERM_OUT_R')
    add('Q303', group, 'Transistor_FET:2N7002', '2N7002', 'Package_TO_SOT_SMD:SOT-23', {1:'TERM_IN_G', 2:'GND', 3:'TERM_IN'})
    add('Q304', group, 'Transistor_FET:2N7002', '2N7002', 'Package_TO_SOT_SMD:SOT-23', {1:'TERM_OUT_G', 2:'GND', 3:'TERM_OUT'})
    add('C305', group, 'Device:C', '100n / 16V X7R', CFP, {1:'+5V', 2:'GND'})


def components():
    old = legacy_parts()
    parts = []
    def retain(ref, group, **changes):
        p = copy.deepcopy(old[ref]); p.update(group=group, **changes); parts.append(p); return p
    def add(ref, group, lib, value, fp, nets, **extra):
        p = dict(ref=ref, group=group, lib=lib, value=value, footprint=fp,
                 nets={str(k): v for k, v in nets.items()}, uuid=uid(ref), **extra)
        parts.append(p); return p
    def resistor(ref, group, value, a, b):
        return add(ref, group, 'Device:R', value, RFP, {1:a, 2:b})
    def cap(ref, group, value, supply, fp=CFP):
        return add(ref, group, 'Device:C', value, fp, {1:supply, 2:'GND'})

    pico = retain('U1', 'controller', lib='motherboard_smd:Pico_Control')
    # Six lignes WS2812B : GP2..GP5 (broches 4..7) pour les Moses, GP9 (12) Master, GP15 (20)
    # Booth ; SENSE_5V sur GP28 / ADC2 (34). Le firmware tient les six lignes basses tant
    # que SENSE_5V ne dit pas que le +5V est la (une DIN a 3,3 V sur une LED non alimentee
    # se retrouve au-dessus de VDD + 0,5 V).
    # Spec CEM : TERM_IN / TERM_OUT (etat des terminaisons du port CAN integre, GP12/GP13, ex
    # DETECT_L/R, BAS = port vide = termine) ; TERM_EN (GP14) n'a plus d'usage.
    pico['nets'].update({'4':'VU0_DATA', '5':'VU1_DATA', '6':'VU2_DATA', '7':'VU3_DATA',
                         '12':'VU4_DATA', '16':'TERM_IN', '17':'TERM_OUT', '19':None,
                         '20':'VU5_DATA', '34':'SENSE_5V', '39':'PICO_VSYS'})
    # Trous de fixation a pastille reliee a GND : la carte est liee au chassis acier par ses vis
    # (chemin des decharges, spec CEM §2).
    for i in range(1,5):
        # Pastille 5,0 mm (empreinte maison) : H1 est a 1,77 mm du centre du conge r 5 du coin,
        # la couronne de vias de _Pad_Via, la pastille 6,4 de _Pad et la 5,6 de DIN965_Pad y
        # violent toutes l'isolation au contour (0,5 mm).
        add(f'H{i}', 'controller', 'Mechanical:MountingHole_Pad', 'M3 / GND chassis',
            'nexus:MountingHole_3.2mm_M3_Pad5.0', {1:'GND'})
    for i in range(101, 110):
        retain(f'U{i}', 'analog_mux', value='CD4051BM', footprint='Package_SO:SOIC-16_3.9x9.9mm_P1.27mm')
        retain(f'C{i}', 'analog_mux', value='100n / 16V X7R', footprint=CFP)
    # CAN (spec CEM §3/§4, revision du 2026-10-01 « KISS » : le port CAN est INTEGRE a la mere, plus
    # de carte can_port). Le transceiver reste ; l'ancienne terminaison locale (Q301/R303/R304)
    # est remplacee par le bloc can_port_block() ci-dessous ; R301/R302 (10 k) restent les
    # pull-ups des lignes d'etat TERM_IN / TERM_OUT (BAS = port vide = termine).
    for ref in ['J2', 'U302', 'R301', 'R302', 'R305', 'R306', 'R307', 'C302']:
        p = retain(ref, 'can_bela')
        if ref.startswith('R'): p['footprint'] = RFP
        if ref == 'C302': p.update(footprint=CFP, value='100n / 16V X7R')
        if ref == 'U302': p.update(value='SN65HVD230DR', footprint='Package_SO:SOIC-8_3.9x4.9mm_P1.27mm')
        if ref == 'R301': p['nets'] = {'1':'+3V3', '2':'TERM_IN'}
        if ref == 'R302': p['nets'] = {'1':'+3V3', '2':'TERM_OUT'}
    can_port_block(add, group='can_port')      # feuille a part : le bloc reutilisable des modules enfants
    # Entree 5 V (spec CEM §3) : J1 -> F1 (fusible rearmable 5 A) -> D2 (TVS SMAJ5.0A, pastille 1 =
    # bande = cathode sur le rail) -> L1 (10 uH, NON MONTEE) en parallele de R608 (0 R) -> +5V.
    # C4 1000 uF radial traversant (soude a la main) absorbe au plus pres le hachage a 4,5 kHz.
    p = retain('J1', 'power_sequence'); p['nets'] = {'1':'+5V_IN', '2':'GND'}
    # 5 A de maintien (2920L500, 10 A de declenchement, 16 V) : le budget 5 V du spec (§5) est 5,2 A avec les modules
    # enfants alimentes par le port CAN, un 3 A aurait declenche a plein eclairage (revue du 2026-10-01).
    add('F1', 'power_sequence', 'Device:Polyfuse', '5A hold 10A trip / 2920', 'Fuse:Fuse_2920_7451Metric', {1:'+5V_IN', 2:'+5V_F'})
    add('D2', 'power_sequence', 'Diode:SMAJ5.0A', 'SMAJ5.0A / TVS 5V', 'Diode_SMD:D_SMA', {1:'+5V_F', 2:'GND'})
    add('L1', 'power_sequence', 'Device:L', '10uH 3.5A SRN8040 / DNP', 'Inductor_SMD:L_Bourns-SRN8040_8x8.15mm', {1:'+5V_F', 2:'+5V'}, dnp=True)
    add('R608', 'power_sequence', 'Device:R', '0R / pont L1', 'Resistor_SMD:R_1206_3216Metric', {1:'+5V_F', 2:'+5V'})
    add('C4', 'power_sequence', 'Device:C_Polarized', '1000u / 10V radial', 'Capacitor_THT:CP_Radial_D10.0mm_P5.00mm', {1:'+5V', 2:'GND'})
    for i in (1, 2):
        retain(f'C{i}', 'power_sequence', value='100u / 16V / select MPN', footprint='Capacitor_SMD:CP_Elec_6.3x7.7')
    retain('C3', 'power_sequence', lib='Device:C', value='10u / 16V X5R', footprint='Capacitor_SMD:C_1206_3216Metric')
    add('D1', 'power_sequence', 'Device:D_Schottky', 'SS14 / USB backfeed block', 'Diode_SMD:D_SMA', {1:'PICO_VSYS', 2:'+5V'})
    # Pont 100k / 10k : 5,0 V -> 0,455 V sur ADC2 ; seuil firmware 4,3 V -> 0,39 V (484 / 4095
    # a 3,3 V de reference). Le superviseur TPS3808 et l'interrupteur TPS22919 de RGB-2 ont
    # disparu avec la rampe +3V3_DISPLAY : plus rien a sequencer, le Pico lit le pont.
    resistor('R501', 'power_sequence', '100k / 1%', '+5V', 'SENSE_5V')
    resistor('R502', 'power_sequence', '10k / 1%', 'SENSE_5V', 'GND')
    cap('C502', 'power_sequence', '1n / 50V X7R', 'SENSE_5V')     # X7R « base » (C46653)
    for i, net in enumerate(('+5V', 'PICO_VSYS')):
        add(f'#FLG0{i+1}', 'power_sequence', 'power:PWR_FLAG', 'PWR_FLAG', '', {1:net})

    # Six 100 R en serie a la sortie du Pico : amortissent la ligne 3,3 V sur la nappe
    # (VIH WS2812B = 0,5 VDD = 2,5 V, marge 0,8 V) et protegent la broche si une nappe est
    # branchee a l'envers. Placees entre le Pico et les connecteurs, dans le flux.
    for k in range(6):
        resistor(f'R60{k + 1}', 'led_lines', '100R / serie donnees', f'VU{k}_DATA', f'VU{k}_DIN')
    # 1 nF C0G sur la sortie commune de chaque CD4051 et sur POT_BOOTH (spec CEM §1) : reservoir
    # d'echantillonnage de l'ADC et dernier filtre HF, tau = 3,5 us avec 3,5 k de source.
    for k, net in enumerate([f'MUX_L1_{i}' for i in range(8)] + ['POT_ADC0', 'POT_BOOTH']):
        cap(f'C{111 + k}', 'analog_mux', '1n / 50V X7R', net)      # X7R « base » (C46653) : le C0G est un code etendu

    # 2x8 des VU (RGB-3) : 5 = +3V3 PERMANENT (reference des pots ; c'etait +3V3_DISPLAY),
    # 7 = DIN, 8 = DOUT (seule celle de Booth, J15, sert : elle alimente la chaine de statut),
    # 9 = GND (ex SDB). Les deux VU rendent a GND leurs anciennes lignes de statut.
    for ch in range(6):
        ref = f'J{10+ch}'; nets = {1:'+5V',2:'GND',3:'+5V',4:'GND',5:'+3V3',6:'GND',
            7:f'VU{ch}_DIN',8:('STATUS_DIN' if ch == 5 else None),9:'GND',10:'GND'}
        if ch < 4:
            nets.update({11+i:f'POT_MOS{ch+1}_{i+1}' for i in range(5)})
            nets[16] = f'TOGGLE_{ch+1}'
        else:
            dest = 'MASTER' if ch == 4 else 'BOOTH'
            nets.update({11:'POT_'+dest,12:'GND',13:'GND',14:'GND',15:'GND',16:'GND'})
        add(ref, 'vu_connectors', 'Connector_Generic:Conn_02x08_Odd_Even', old[ref]['value']+' / RGB-3',
            'Connector_IDC:IDC-Header_2x08_P2.54mm_Vertical', nets)
    # J20-J25 portent le +5V de l'anode des temoins de statut (2026-09-22). Le +3V3 ne
    # pouvait pas etre reaffecte : il sert de reference aux potentiometres et doit rester
    # a 3,3 V, l'ADC du RP2040 ne va pas plus haut.
    #
    # On garde le 2x6 : un 2x7 au pas de 2,54 fait 26,5 mm de long et ne rentre pas sur
    # une carte fille de 24,1 mm de large dont les pots occupent deja x 6,46 a 20,55.
    # L'input_strip sacrifie donc sa seconde masse -- 6 pots + 3 statut + GND + 3V3 + 5V
    # = 12 broches pile. Tenable parce que la fille porte un 100n local qui fournit le
    # courant commute du temoin : la nappe ne voit presque que du continu.
    #
    # Ordre : pots, GND, +3V3, +5V COLLE a DIN (aller et retour de la LED voisins), DOUT,
    # GND. La chaine de statut (RGB-3) enfile les six cartes a la suite de Booth :
    # J15.8 -> J20 -> J21 -> J22 -> J23 -> J24 -> J25, soit 43 LED sur la ligne GP15.
    # DIN/DOUT/GND = pots+4/5/6 : 10/11/12 sur les Input (6 pots), 7/8/9 sur les FX (3 pots).
    prev = 'STATUS_DIN'
    for i, dest in enumerate(('INA','INB','INC','IND','FXA','FXB')):
        count = 6 if i < 4 else 3
        rows = 6
        nets = {j:f'POT_{dest}_{j}' for j in range(1,count+1)}
        p0 = count + 1
        nets[p0] = 'GND'
        nets[p0+1] = '+3V3'
        nets[p0+2] = '+5V'
        nets[p0+3] = prev
        prev = f'STATUS_{i+1}' if i < 5 else None
        nets[p0+4] = prev
        nets.update({j:'GND' for j in range(p0+5, 2*rows+1)})
        add(f'J{20+i}', 'other_connectors', f'Connector_Generic:Conn_02x{rows:02d}_Odd_Even',
            old[f'J{20+i}']['value']+' / RGB-3', f'Connector_IDC:IDC-Header_2x{rows:02d}_P2.54mm_Vertical', nets)
    for i in range(26,31): retain(f'J{i}', 'other_connectors')
    return parts


def symbol_tree(lib):
    """Flatten a standard library inheritance tree before embedding or cloning it."""
    group, name = lib.split(':')
    path = Path(library_dir('symbols'))/(group+'.kicad_sym')
    if group == 'nexus': path = ROOT/'hardware/common/kicad/symbols/nexus.kicad_sym'     # symboles maison (CMC_ACT45B, LM393_1U)
    tree = parse(path.read_text())
    def resolve(name):
        node = copy.deepcopy(next(s for s in children(tree,'symbol') if string(s[1]) == name))
        bases = children(node,'extends')
        if bases:
            base = resolve(string(bases[0][1]))
            own_props = {string(p[1]) for p in children(node,'property')}
            base = [v for v in base if not (isinstance(v,list) and v and v[0]=='property' and string(v[1]) in own_props)]
            base.extend(v for v in node[2:] if v not in bases)
            node = base
        node[1] = q(name)
        for sub in children(node,'symbol'):
            suffix = string(sub[1]).rsplit('_',2)[-2:]
            sub[1] = q(name+'_'+'_'.join(suffix))
        return node
    return resolve(name)


def library(lib):
    if lib.startswith('motherboard_smd:'):
        tree = parse((OUT/'motherboard_smd.kicad_sym').read_text())
        node = copy.deepcopy(next(s for s in children(tree,'symbol') if string(s[1])==lib.split(':')[1]))
    else: node = symbol_tree(lib)
    node[1] = q(lib)
    pins = []
    for sub in children(node,'symbol'):
        for pin in children(sub,'pin'):
            at = first(pin,'at')
            pins.append((string(first(pin,'number')[1]), float(at[1]), float(at[2]), float(at[3])))
    return emit(node), pins


def schematic():
    OUT.mkdir(parents=True, exist_ok=True)
    pico = symbol_tree('MCU_Module:RaspberryPi_Pico'); pico[1] = q('Pico_Control')
    for sub in children(pico,'symbol'):
        sub[1] = q('Pico_Control_'+'_'.join(string(sub[1]).rsplit('_',2)[-2:]))
        for pin in children(sub,'pin'):
            # AGND is bonded to GND on the module, not a second independent source.
            if string(first(pin,'number')[1]) == '33': pin[1] = 'passive'
    fet = symbol_tree('Transistor_FET:2N7002')
    (OUT/'motherboard_smd.kicad_sym').write_text('(kicad_symbol_lib (version 20241209) (generator "nexus")\n'+emit(pico)+'\n'+emit(fet)+')\n')
    (OUT/'sym-lib-table').write_text('(sym_lib_table (lib (name "motherboard_smd")(type "KiCad")(uri "${KIPRJMOD}/motherboard_smd.kicad_sym")(options "")(descr "Project-local Pico AGND and flattened SMD FET"))'
                                     ' (lib (name "nexus")(type "KiCad")(uri "${KIPRJMOD}/../../../common/kicad/symbols/nexus.kicad_sym")(options "")(descr "Symboles maison nexus (CMC_ACT45B, LM393_1U)")))\n')
    (OUT/'fp-lib-table').write_text((SOURCE/'fp-lib-table').read_text())
    parts = components()
    root = [f'(kicad_sch (version 20250114) (generator "nexus") (uuid "{ROOT_ID}") (paper "A3")',
            '(title_block (title "Control motherboard / CMS RGB-3") (rev "CMS-2")) (lib_symbols)']
    for page, (group, title) in enumerate(zip(GROUPS,TITLES),2):
        sheet_id = uid('sheet:'+group)
        sx = 30.48 + ((page-2)%2)*190.5; sy = 38.1 + ((page-2)//2)*55.88
        root.append(f'(sheet (at {sx} {sy}) (size 165.1 38.1) (stroke (width 0.1524)(type solid)) (fill (color 0 0 0 0)) (uuid "{sheet_id}")'
                    f'(property "Sheetname" {q(group)} (at {sx} {sy-1.27} 0) (effects (font (size 1.27 1.27))(justify left bottom)))'
                    f'(property "Sheetfile" "{group}.kicad_sch" (at {sx} {sy+39.37} 0) (effects (font (size 1.27 1.27))(justify left top))))')
        subset = [p for p in parts if p['group']==group]
        # Large ICs first, capacitors/resistors afterwards. Spacious columns keep all
        # named endpoints readable; no invisible cross-sheet local labels.
        subset.sort(key=lambda p:(not p['ref'].startswith('U'), p['ref']))
        libs = {p['lib']:library(p['lib']) for p in subset}
        content = [f'(kicad_sch (version 20250114) (generator "nexus") (uuid "{uid("file:"+group)}") (paper "A2")',
                   f'(title_block (title {q(title)}) (rev "CMS-2") (comment 1 "RGB-3: WS2812B chains, no I2C display bus"))',
                   '(lib_symbols '+' '.join(v[0] for v in libs.values())+')']
        col=0; y=40.64
        for p in subset:
            ref=p['ref']; pins=libs[p['lib']][1]
            assert set(p['nets']) == {v[0] for v in pins}, (ref, set(p['nets']),pins)
            up=max([v[2] for v in pins]+[5.08]); down=max([-v[2] for v in pins]+[5.08])
            height=up+down+22.86
            if y+height > 378.46: col+=1; y=40.64
            assert col<4, ('Sheet overflow',group)
            x=76.2+col*139.7; cy=round(y+up+7.62,4)
            p.update(x=x,y=cy,sheet_uuid=sheet_id)
            # Trous de fixation hors BOM des deux cotes (symbole et empreinte), sinon la parite
            # KiCad signale l'attribut « exclure de la BOM » comme un desaccord.
            in_bom='no' if ref.startswith('H') else 'yes'
            dnp='yes' if p.get('dnp') else 'no'
            block=f'(symbol (lib_id {q(p["lib"])}) (at {x} {cy} 0) (unit 1) (in_bom {in_bom})(on_board yes)(dnp {dnp})(uuid "{p["uuid"]}")'
            for key,value,dy,hide in [('Reference',ref,-up-5.08,False),('Value',p['value'],down+7.62,False),('Footprint',p['footprint'],0,True)]:
                block+=f'(property {q(key)} {q(value)} (at {x} {round(cy+dy,4)} 0)(effects(font(size 1 1))'+(' hide' if hide else '')+'))'
            block+=f'(instances(project "{NAME}" (path "/{ROOT_ID}/{sheet_id}" (reference "{ref}")(unit 1)))))'
            content.append(block)
            for number,px,py,angle in pins:
                net=p['nets'][number]; a=(round(x+px,4),round(cy-py,4))
                if net is None:
                    content.append(f'(no_connect (at {a[0]} {a[1]})(uuid "{uid(ref+number+"nc")}"))'); continue
                b=(round(a[0]-2.54*math.cos(math.radians(angle)),4),round(a[1]+2.54*math.sin(math.radians(angle)),4))
                content.append(f'(wire (pts(xy {a[0]} {a[1]})(xy {b[0]} {b[1]}))(stroke(width 0)(type default))(uuid "{uid(ref+number+"wire")}"))')
                # Keep supply names horizontal so long labels never grow into the
                # next component in the column.
                orient = (angle+180)%360 if angle in (0,180) else 0
                just='right' if orient in (180,270) else 'left'
                content.append(f'(global_label {q(net)} (shape input)(at {b[0]} {b[1]} {orient})(effects(font(size 0.9 0.9))(justify {just}))(uuid "{uid(ref+number+"label")}")'
                               f'(property "Intersheetrefs" "${{INTERSHEET_REFS}}" (at {b[0]} {b[1]} 0)(effects(font(size 1 1)) hide)))')
            y=round(y+height,4)
        content.append(')')
        (OUT/(group+'.kicad_sch')).write_text('\n'.join(content)+'\n')
    root.append('(sheet_instances(path "/" (page "1"))))')
    (OUT/(NAME+'.kicad_sch')).write_text('\n'.join(root)+'\n')
    (OUT/'components.json').write_text(json.dumps(parts,indent=2)+'\n')
    project=json.loads((SOURCE/'ctrl_motherboard.kicad_pro').read_text())
    project['meta']['filename']=NAME+'.kicad_pro'
    project.get('erc',{}).update(erc_exclusions=[])
    project.get('board',{}).get('design_settings',{}).update(drc_exclusions=[])
    if not (OUT/(NAME+'.kicad_pro')).exists(): (OUT/(NAME+'.kicad_pro')).write_text(json.dumps(project,indent=2)+'\n')
    for filename, rows in (
        ('connector_map.csv', [dict(connector=p['ref'],name=p['value'],pin=pin,net=net or 'NC') for p in parts if p['ref'].startswith('J') for pin,net in sorted(p['nets'].items(),key=lambda v:int(v[0]))]),
        ('gpio_map.csv', [dict(pico_pin=pin,net=net or 'NC') for p in parts if p['ref']=='U1' for pin,net in sorted(p['nets'].items(),key=lambda v:int(v[0]))]),
        ('bom.csv', [dict(reference=p['ref'],value=p['value'],footprint=p['footprint']) for p in parts if p['footprint']])):
        with (OUT/filename).open('w') as f:
            w=csv.DictWriter(f,fieldnames=list(rows[0])); w.writeheader(); w.writerows(rows)
    (OUT/'review').mkdir(exist_ok=True)
    subprocess.run([cli(), 'sch', 'export', 'netlist', '--format', 'kicadxml', '-o', str(OUT/'review/netlist.xml'), str(OUT/(NAME+'.kicad_sch'))], check=True)
    print('Generated motherboard schematic:',len(parts),'symbols')


def pcb():
    import pcbnew as pcb
    target=OUT/(NAME+'.kicad_pcb')
    if target.exists(): raise RuntimeError('PCB exists: preserve manual edits; use --output for a fresh placement')
    parts={p['ref']:p for p in json.loads((OUT/'components.json').read_text()) if p['footprint']}
    board=pcb.LoadBoard(str(SOURCE/'ctrl_motherboard.kicad_pcb'))
    if list(board.GetTracks()): raise RuntimeError('Source gained routing; do not discard it')
    # Keep the wrappers alive while removing footprints (KiCad SWIG ownership).
    originals=list(board.GetFootprints())
    original_zones=list(board.Zones())
    original_drawings=list(board.GetDrawings())
    oldpos={f.GetReference():(pcb.ToMM(f.GetPosition().x),pcb.ToMM(f.GetPosition().y),f.GetOrientationDegrees()) for f in originals}
    for f in originals: board.Remove(f)
    for z in original_zones: board.Remove(z)
    for d in original_drawings:
        if d.GetLayer()!=pcb.Edge_Cuts or LAYOUT: board.Remove(d)
    if LAYOUT=='reordered':
        import motherboard_layout_reordered as L
        r=L.CORNER_R
        for (ax,ay),(bx,by) in (((L.X0+r,L.Y0),(L.X1-r,L.Y0)),((L.X1,L.Y0+r),(L.X1,L.Y1-r)),
                                ((L.X1-r,L.Y1),(L.X0+r,L.Y1)),((L.X0,L.Y1-r),(L.X0,L.Y0+r))):
            seg=pcb.PCB_SHAPE(board,pcb.SHAPE_T_SEGMENT); seg.SetLayer(pcb.Edge_Cuts); seg.SetWidth(pcb.FromMM(0.1))
            seg.SetStart(pcb.VECTOR2I(pcb.FromMM(ax),pcb.FromMM(ay))); seg.SetEnd(pcb.VECTOR2I(pcb.FromMM(bx),pcb.FromMM(by))); board.Add(seg)
        c=math.cos(math.radians(45))*r
        for cx,cy,sx,sy,ex,ey,mx,my in ((L.X0+r,L.Y0+r,L.X0,L.Y0+r,L.X0+r,L.Y0,L.X0+r-c,L.Y0+r-c),
                                        (L.X1-r,L.Y0+r,L.X1-r,L.Y0,L.X1,L.Y0+r,L.X1-r+c,L.Y0+r-c),
                                        (L.X1-r,L.Y1-r,L.X1,L.Y1-r,L.X1-r,L.Y1,L.X1-r+c,L.Y1-r+c),
                                        (L.X0+r,L.Y1-r,L.X0+r,L.Y1,L.X0,L.Y1-r,L.X0+r-c,L.Y1-r+c)):
            arc=pcb.PCB_SHAPE(board,pcb.SHAPE_T_ARC); arc.SetLayer(pcb.Edge_Cuts); arc.SetWidth(pcb.FromMM(0.1))
            arc.SetArcGeometry(pcb.VECTOR2I(pcb.FromMM(sx),pcb.FromMM(sy)),pcb.VECTOR2I(pcb.FromMM(mx),pcb.FromMM(my)),
                               pcb.VECTOR2I(pcb.FromMM(ex),pcb.FromMM(ey))); board.Add(arc)
        placed=L.placement()
    board.SetCopperLayerCount(4)
    # Include KiCad's named no-connect nets, so Update PCB reports exact parity.
    xml=ET.parse(OUT/'review/netlist.xml').getroot()
    actual_nets={(node.get('ref'),node.get('pin')):n.get('name')
                 for n in xml.findall('nets/net') for node in n.findall('node')}
    existing=board.GetNetsByName(); nets={}
    for name in sorted(set(actual_nets.values())):
        if name in existing: net=existing[name]
        else:
            net=pcb.NETINFO_ITEM(board,name); board.Add(net)
        nets[name]=net
    fixed={
        'C1':(78,35,0),'C2':(117,36,0),'C3':(115,44,0),'D1':(114,55,90),
        'U302':(76,89,0),'C302':(81,88,90),
        'R301':(83,68,90),'R302':(83,77,90),
        'R305':(81,94,90),'R306':(70,53,0),'R307':(83,59,90),
        'U201':(123,53,0),'U202':(149,53,0),'C201':(129,49,90),'C202':(155,49,90),
        'U401':(185,51,0),'U402':(197,62,0),'C401':(191,47,90),'C402':(201,62,90),
        'R401':(177,46,90),'R402':(177,51,90),'R403':(197,67,0),'R404':(170,60,90),
        'U501':(217,44,0),'U502':(232,44,0),
        'R501':(211,39,90),'R502':(211,44,90),'R503':(222,39,90),'R504':(217,51,0),
        'R505':(232,49,0),
        'C501':(222,44,90),'C502':(211,49,90),'C503':(227,44,90),'C504':(237,44,90),
    }
    for i in range(9):
        fixed[f'U{101+i}']=(123+i*13,85,0)
        fixed[f'C{101+i}']=(128.5+i*13,80,90)
    for i in range(18): fixed[f'R{201+i}']=(116+(i//3)*10,64+(i%3)*4,0)
    for ref,p in parts.items():
        if LAYOUT=='reordered': x,y,angle=placed[ref]
        elif ref.startswith(('J','H')) or ref=='U1':
            x,y,angle=oldpos[ref]
            if ref in [f'J{i}' for i in range(20,26)]: y-=2.54
        else: x,y,angle=fixed[ref]
        group,name=p['footprint'].split(':')
        folder=Path(library_dir('footprints'))/(group+'.pretty')
        if group=='nexus': folder=ROOT/'hardware/common/kicad/footprints/nexus.pretty'
        fp=pcb.FootprintLoad(str(folder),name)
        if not fp: raise RuntimeError('Missing footprint '+p['footprint'])
        model_overrides.apply(fp,p['footprint'])   # STEP absents de KiCad 10 (2920, SRN8040)
        board.Add(fp); fp.SetReference(ref); fp.SetValue(p['value'])
        fp.SetFPID(pcb.LIB_ID(group,name)); fp.SetExcludedFromBOM(ref.startswith('H'))   # un trou n'est pas une piece
        if p.get('dnp'): fp.SetDNP(True)
        fp.SetOrientationDegrees(angle); fp.SetPosition(pcb.VECTOR2I(pcb.FromMM(x),pcb.FromMM(y)))
        fp.SetPath(pcb.KIID_PATH('/'+ROOT_ID+'/'+p['sheet_uuid']+'/'+p['uuid']))
        fp.Reference().SetVisible(ref.startswith(('U','J','H'))); fp.Value().SetVisible(False)
        fp.Reference().SetTextSize(pcb.VECTOR2I(pcb.FromMM(.8),pcb.FromMM(.8)))
        if LAYOUT=='reordered':
            if ref in L.HIDDEN_REFS: fp.Reference().SetVisible(False)
        if ref in [f'J{i}' for i in range(20,26)] and not LAYOUT:
            fp.Reference().SetPosition(pcb.VECTOR2I(pcb.FromMM(x+1.27),pcb.FromMM(141.3)))
        if ref=='U1' and not LAYOUT:
            fp.Reference().SetPosition(pcb.VECTOR2I(pcb.FromMM(113),pcb.FromMM(75)))
        for pad in fp.Pads():
            number=pad.GetNumber()
            if (ref,number) in actual_nets: pad.SetNet(nets[actual_nets[(ref,number)]])
    if LAYOUT=='reordered':
        # pistes larges et vias de l'entree 5 V (motherboard_layout_reordered.tracks / vias)
        padpos={(f.GetReference(),pad.GetNumber()):(pcb.ToMM(pad.GetPosition().x),pcb.ToMM(pad.GetPosition().y))
                for f in board.GetFootprints() for pad in f.Pads()}
        for net,pts in L.tracks(padpos):
            for (ax,ay),(bx,by) in zip(pts,pts[1:]):
                if (ax,ay)==(bx,by): continue
                t=pcb.PCB_TRACK(board); t.SetLayer(pcb.F_Cu); t.SetWidth(pcb.FromMM(L.POWER_TRACK)); t.SetNet(nets[net])
                t.SetStart(pcb.VECTOR2I(pcb.FromMM(ax),pcb.FromMM(ay))); t.SetEnd(pcb.VECTOR2I(pcb.FromMM(bx),pcb.FromMM(by))); board.Add(t)
        for net,x,y in L.vias(padpos):
            v=pcb.PCB_VIA(board); v.SetViaType(pcb.VIATYPE_THROUGH); v.SetLayerPair(pcb.F_Cu,pcb.B_Cu)
            v.SetWidth(pcb.F_Cu,pcb.FromMM(0.6)); v.SetDrill(pcb.FromMM(0.3)); v.SetNet(nets[net])
            v.SetPosition(pcb.VECTOR2I(pcb.FromMM(x),pcb.FromMM(y))); board.Add(v)
    layer_id={'In1.Cu':pcb.In1_Cu,'In2.Cu':pcb.In2_Cu}
    zone_specs=(L.zones() if LAYOUT=='reordered' else
                [('GND','In1.Cu',[(64.06,29.14),(245.56,29.14),(245.56,142.64),(64.06,142.64)]),
                 ('+5V','In2.Cu',[(64.06,29.14),(245.56,29.14),(245.56,142.64),(64.06,142.64)])])
    for net,layer,poly in zone_specs:
        zone=pcb.ZONE(board); zone.SetLayer(layer_id[layer]); zone.SetNet(nets[net])
        zone.SetIslandRemovalMode(pcb.ISLAND_REMOVAL_MODE_ALWAYS)
        outline=zone.Outline(); outline.NewOutline()
        for x,y in poly:
            outline.Append(pcb.FromMM(x),pcb.FromMM(y))
        board.Add(zone)
    texts=(L.labels() if LAYOUT=='reordered' else
           [('NEXUS / CTRL CMS RGB-1 / 4L',154,33,1.2),
            ('PLACEMENT PROTOTYPE - UNROUTED',154,37,.9),
            ('NEW RGB IDC - CHECK PIN 1',196,137,.9)])
    for text,x,y,size in texts:
        t=pcb.PCB_TEXT(board); t.SetText(text); t.SetLayer(pcb.F_SilkS)
        t.SetTextSize(pcb.VECTOR2I(pcb.FromMM(size),pcb.FromMM(size)))
        if LAYOUT=='reordered': t.SetTextThickness(pcb.FromMM(L.TEXT_THICKNESS))
        t.SetPosition(pcb.VECTOR2I(pcb.FromMM(x),pcb.FromMM(y))); board.Add(t)
    board.BuildConnectivity()
    pcb.ZONE_FILLER(board).Fill(board.Zones())
    pcb.SaveBoard(str(target),board)
    # CLI reload/refill removes stale island connectivity after large pcbnew edits.
    # These checks intentionally still report the unrouted connections.
    subprocess.run([cli(), 'pcb', 'drc', '--refill-zones', '--save-board', '--schematic-parity',
                    '--severity-error', '--severity-warning', '--format', 'json', '-o',
                    str(OUT/'review/drc.json'), str(target)], check=True)
    print('Generated CMS motherboard:',len(parts),'footprints;',len(nets),'nets')


if __name__=='__main__':
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--schematic',action='store_true'); ap.add_argument('--pcb',action='store_true')
    ap.add_argument('--output',type=Path)
    ap.add_argument('--layout',choices=['reordered','legacy'],default='reordered',help="'reordered' (defaut) ou 'legacy', l'implantation historique 182 x 114")
    args=ap.parse_args()
    if args.output:
        OUT=args.output.resolve(); NAME=OUT.name     # le nom du projet KiCad suit le dossier
    LAYOUT=None if args.layout=='legacy' else args.layout
    if args.schematic: schematic()
    if args.pcb: pcb()
