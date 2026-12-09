#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Parametric daughter-board generator for the Main Module sub-PCBs.

One reusable KiCad project per board type (input_strip, fx_returns, eq_block,
moses_band, vu_strip). Passive boards: pots + LEDs (+ toggle) + ONE connector that
mates the mother's ribbon lane plan (see ctrl_motherboard/README.md). Component
positions come from the faceplate generator so the board aligns with the plate.

This file currently emits the SCHEMATIC (.kicad_sch) + project scaffold. Run:
  python3 hardware/common/kicad/tools/gen_daughter.py input_strip
Gate: kicad-cli sch erc + netlist membership.
"""
import importlib.util
import os
import re
import sys
import uuid as uu
from kicad_paths import library_dir

ROOT = os.path.join(os.path.dirname(__file__), '..', '..', '..', '..')
SYM = library_dir('symbols') + os.sep
PROP_F = '(effects (font (size 1.27 1.27)))'
PROP_H = '(effects (font (size 1.27 1.27)) hide)'

G = 1.27  # schematic grid (mm); snap all emitted coords so symbols land on grid
def snap(v):
    return round(round(v / G) * G, 4)
VU_SHEET_UUID = "5e40b0a0-0000-4000-8000-00000000d15b"  # shared VU sheet symbol UUID (both parents)
VU_NS = uu.uuid5(uu.NAMESPACE_DNS, "nexus-preamp.vu_display")  # deterministic uuid5 namespace for emit_vu_display()
def fnum(v):
    return ('%f' % v).rstrip('0').rstrip('.') or '0'


def balanced(t, i):
    d = 0
    while i < len(t):
        if t[i] == '(':
            d += 1
        elif t[i] == ')':
            d -= 1
            if d == 0:
                return i
        i += 1


def libblock(libfile, name, embed_as):
    t = open(SYM + libfile).read()
    m = re.search(r'\(symbol "%s"' % re.escape(name), t)
    blk = t[m.start():balanced(t, m.start()) + 1]
    assert '(extends' not in blk[:200], name
    return blk.replace('(symbol "%s"' % name, '(symbol "%s"' % embed_as, 1)


# ---- board definitions (extend for other types) ----
BOARDS = {
    'input_strip': {
        'title': 'input_strip (Input A-D, x4)',
        'pots': 6,                       # P1..P6 wipers -> POT_IN_1..6
        'pot_wiper_net': 'POT_IN_%d',
        # RGB gain status LED (common cathode): R/G/B anodes -> 3 SEG lines, cathode -> DIG_0.
        'leds': [('D1', ('ST_SEG_R', 'ST_SEG_G', 'ST_SEG_B'), 'ST_DIG_0')],
        'conn': 'Conn_02x06_Odd_Even',   # 2x5->2x6: RGB needs 2 more control lines
        'conn_map': {1: 'POT_IN_1', 2: 'POT_IN_2', 3: 'POT_IN_3', 4: 'POT_IN_4',
                     5: 'POT_IN_5', 6: 'POT_IN_6', 7: 'ST_SEG_R', 8: 'ST_SEG_G',
                     9: 'ST_SEG_B', 10: 'ST_DIG_0', 11: '+3V3', 12: 'GND'},
        'conn_fp': 'Connector_IDC:IDC-Header_2x06_P2.54mm_Vertical',
    },
    'fx_returns': {
        'title': 'fx_returns (FX A / FX B, x2)',
        'pots': 3, 'pot_wiper_net': 'POT_FX_%d',
        # RGB status LED (common cathode): R/G/B anodes -> 3 SEG lines, cathode -> DIG_0.
        'leds': [('D1', ('ST_SEG_R', 'ST_SEG_G', 'ST_SEG_B'), 'ST_DIG_0')],
        'conn': 'Conn_02x05_Odd_Even',   # 2x4->2x5: RGB needs 2 more control lines
        'conn_map': {1: 'POT_FX_1', 2: 'POT_FX_2', 3: 'POT_FX_3', 4: 'ST_SEG_R',
                     5: 'ST_SEG_G', 6: 'ST_SEG_B', 7: 'ST_DIG_0', 8: '+3V3',
                     9: 'GND', 10: 'GND'},
        'conn_fp': 'Connector_IDC:IDC-Header_2x05_P2.54mm_Vertical',
    },
    'eq_block': {
        'title': 'eq_block (3-band EQ: 31-50 / 63-125 / 250-1k, x3)',
        'pots': 3, 'pot_wiper_net': 'POT_EQ_%d',
        'leds': [],
        'conn': 'Conn_01x05',
        'conn_map': {1: 'POT_EQ_1', 2: 'POT_EQ_2', 3: 'POT_EQ_3', 4: '+3V3', 5: 'GND'},
        'conn_fp': 'Connector_JST:JST_PH_B5B-PH-K_1x05_P2.00mm_Vertical',
    },
    'eq_block_2band': {
        # 2-pot EQ board for the 2-band groups (2k-4k, 8k-16k), x2. The 3-pot eq_block CANNOT
        # cover these: its 3rd pot lands off-plate (8k-16k) or overlaps the neighbour board.
        # Same JST 1x5 loom as eq_block; pin 3 = GND (no 3rd pot) per ctrl_motherboard J26-J30.
        'title': 'eq_block_2band (2-band EQ: 2k-4k / 8k-16k, x2)',
        'pots': 2, 'pot_wiper_net': 'POT_EQ_%d',
        'leds': [],
        'conn': 'Conn_01x05',
        'conn_map': {1: 'POT_EQ_1', 2: 'POT_EQ_2', 3: 'GND', 4: '+3V3', 5: 'GND'},
        'conn_fp': 'Connector_JST:JST_PH_B5B-PH-K_1x05_P2.00mm_Vertical',
    },
    'moses_band': {
        'title': 'moses_band (Moses sub/bass/mid/high, x4)',
        'pots': 5, 'pot_wiper_net': 'POT_MOS_%d',
        'leds': [],
        'vu_matrix': (6, 6),          # 36 VU LEDs: A->SEG_A..F, K->DIG_0..5
        'toggles': [('SW1', 'TOGGLE')],
        'conn': 'Conn_02x10_Odd_Even',
        'conn_map': ({i + 1: 'SEG_%s' % 'ABCDEF'[i] for i in range(6)}
                     | {7 + i: 'DIG_%d' % i for i in range(6)}
                     | {13: 'GND', 14: 'POT_MOS_1', 15: 'POT_MOS_2', 16: 'POT_MOS_3',
                        17: 'POT_MOS_4', 18: 'POT_MOS_5', 19: 'TOGGLE', 20: '+3V3'}),
        'conn_fp': 'Connector_IDC:IDC-Header_2x10_P2.54mm_Vertical',
    },
    'vu_strip': {
        'title': 'vu_strip (Master / Booth VU, x2 ; status LED = booth, DNP master)',
        'pots': 1, 'pot_wiper_net': 'POT_VU_%d',
        # RGB booth status LED (common cathode); master build DNPs it. R/G/B anodes -> 3 SEG
        # lines, cathode -> DIG_0. G/B reuse the 2x10's 2 spare GND pins (19,20) -> no bigger
        # connector needed here.
        'leds': [('D37', ('ST_SEG_R', 'ST_SEG_G', 'ST_SEG_B'), 'ST_DIG_0')],
        'vu_matrix': (6, 6),
        'conn': 'Conn_02x10_Odd_Even',
        'conn_map': ({i + 1: 'SEG_%s' % 'ABCDEF'[i] for i in range(6)}
                     | {7 + i: 'DIG_%d' % i for i in range(6)}
                     | {13: 'GND', 14: 'POT_VU_1', 15: 'ST_SEG_R', 16: 'ST_DIG_0',
                        17: '+3V3', 18: 'GND', 19: 'ST_SEG_G', 20: 'ST_SEG_B'}),
        'conn_fp': 'Connector_IDC:IDC-Header_2x10_P2.54mm_Vertical',
    },
}


def emit_vu_display():
    """Write the shared 36-LED VU sub-sheet (6x6 grid, on-grid). Board-independent.
    Anode -> SEG_<row> (right), cathode -> DIG_<col> (left). Bar A = DIG_0/1/2,
    bar B = DIG_3/4/5. Referenced via ../_shared/vu_display.kicad_sch."""
    outdir = os.path.abspath(os.path.join(ROOT, 'hardware', 'main_module', 'pcb', '_shared'))
    os.makedirs(outdir, exist_ok=True)
    led_lib = libblock('Device.kicad_sym', 'LED', 'Device:LED')
    inst, wires, hlabels = [], [], []

    def wire(a, b, key):
        wires.append(f'(wire (pts (xy {fnum(snap(a[0]))} {fnum(snap(a[1]))}) '
                     f'(xy {fnum(snap(b[0]))} {fnum(snap(b[1]))})) '
                     f'(stroke (width 0) (type default)) (uuid "{uu.uuid5(VU_NS, "wire:" + key)}"))')

    def hlabel(net, x, y, just, key):
        hlabels.append(f'(hierarchical_label "{net}" (shape passive) (at {fnum(snap(x))} {fnum(snap(y))} 0) '
                       f'(effects (font (size 1.27 1.27)) (justify {just})) (uuid "{uu.uuid5(VU_NS, "hlabel:" + key)}"))')

    X0, Y0, PX, PY = 38.1, 30.48, 31.75, 12.7   # all multiples of 1.27
    n = 0
    for r in range(6):          # rows = SEG_A..F (anodes)
        for c in range(6):      # cols = DIG_0..5 (cathodes)
            n += 1
            mx, my = snap(X0 + c * PX), snap(Y0 + r * PY)
            ref = f'D{n}'
            inst.append(
                f'(symbol (lib_id "Device:LED") (at {fnum(mx)} {fnum(my)} 0) (unit 1) (in_bom yes) (on_board yes) (dnp no) '
                f'(uuid "{uu.uuid5(VU_NS, "led:" + ref)}") '
                f'(property "Reference" "{ref}" (at {fnum(mx)} {fnum(snap(my - 7.62))} 0) {PROP_F}) '
                f'(property "Value" "VU" (at {fnum(mx)} {fnum(snap(my + 7.62))} 0) {PROP_F}) '
                f'(property "Footprint" "LED_THT:LED_D1.8mm_W3.3mm_H2.4mm" (at {fnum(mx)} {fnum(my)} 0) {PROP_H}) '
                f'(property "Datasheet" "~" (at {fnum(mx)} {fnum(my)} 0) {PROP_H}) '
                f'(instances '
                f'(project "moses_band" (path "/{VU_SHEET_UUID}" (reference "{ref}") (unit 1))) '
                f'(project "vu_strip" (path "/{VU_SHEET_UUID}" (reference "{ref}") (unit 1)))))')
            wire((mx + 3.81, my), (mx + 6.35, my), f'{ref}:seg'); hlabel('SEG_%s' % 'ABCDEF'[r], mx + 6.35, my, 'left', f'{ref}:seg')
            wire((mx - 3.81, my), (mx - 6.35, my), f'{ref}:dig'); hlabel('DIG_%d' % c, mx - 6.35, my, 'right', f'{ref}:dig')

    note = ('(text "VU 6x6 (36 LED) — barre A = DIG_0/1/2, barre B = DIG_3/4/5 (18 LED chacune). '
            'Anode->SEG, cathode->DIG. Pas de resistance: courant regle par le RSET du MAX7219 (mere)." '
            f'(at {fnum(snap(X0))} {fnum(snap(Y0 + 6 * PY))} 0) (effects (font (size 1.5 1.5)) (justify left)) '
            f'(uuid "{uu.uuid5(VU_NS, "note")}"))')

    content = (f'(kicad_sch (version 20211123) (generator "gen_daughter") (uuid "{uu.uuid5(VU_NS, "file")}") (paper "A4") '
               f'(lib_symbols {led_lib}) ' + ' '.join(inst + wires + hlabels) + ' ' + note
               + ' (sheet_instances (path "/" (page "1"))))')
    path = os.path.join(outdir, 'vu_display.kicad_sch')
    open(path, 'w').write(content)
    print('wrote', path)
    return path


def emit_vu_sheet_symbol(board):
    """Return (sheet_str, wire_sx_str, lab_sx_str) for the vu_display sheet ref in `board`.
    Deterministic UUIDs (uuid5 keyed by board+net) so re-runs don't churn.
    Shared by gen()'s matrix path and add_vu_sheet_ref.py (DRY) -- box, 12 pins,
    15.24mm external wire+label stubs, identical geometry for both callers."""
    sx0, sy0, sw, sh = snap(139.7), snap(38.1), snap(40.64), snap(35.56)
    nets = ['SEG_%s' % ch for ch in 'ABCDEF'] + ['DIG_%d' % i for i in range(6)]
    pin_sx, wire_sx, lab_sx = '', '', ''
    for i, net in enumerate(nets):
        py = snap(sy0 + 5.08 + i * 2.54)
        pin_sx += (f'(pin "{net}" input (at {fnum(sx0)} {fnum(py)} 180) '
                   f'(effects (font (size 1.27 1.27)) (justify right)) '
                   f'(uuid "{uu.uuid5(VU_NS, f"{board}:pin:{net}")}")) ')
        wire_sx += (f'(wire (pts (xy {fnum(sx0)} {fnum(py)}) (xy {fnum(snap(sx0 - 15.24))} {fnum(py)})) '
                    f'(stroke (width 0) (type default)) '
                    f'(uuid "{uu.uuid5(VU_NS, f"{board}:wire:{net}")}")) ')
        lab_sx += (f'(label "{net}" (at {fnum(snap(sx0 - 15.24))} {fnum(py)} 0) '
                   f'(effects (font (size 1.27 1.27)) (justify right bottom)) '
                   f'(uuid "{uu.uuid5(VU_NS, f"{board}:label:{net}")}")) ')
    sheet = (f'(sheet (at {fnum(sx0)} {fnum(sy0)}) (size {fnum(sw)} {fnum(sh)}) (fields_autoplaced yes) '
             f'(stroke (width 0.1524) (type solid)) (fill (color 0 0 0 0.0)) (uuid "{VU_SHEET_UUID}") '
             f'(property "Sheetname" "vu_display" (at {fnum(sx0)} {fnum(snap(sy0 - 0.7))} 0) '
             f'(effects (font (size 1.27 1.27)) (justify left bottom))) '
             f'(property "Sheetfile" "../_shared/vu_display.kicad_sch" (at {fnum(sx0)} {fnum(snap(sy0 + sh + 0.7))} 0) '
             f'(effects (font (size 1.27 1.27)) (justify left top))) '
             f'{pin_sx}(instances (project "{board}" (path "/" (page "2")))))')
    return sheet, wire_sx, lab_sx


def gen(board):
    d = BOARDS[board]
    projdir = os.path.abspath(os.path.join(ROOT, 'hardware', 'main_module', 'pcb', board))
    os.makedirs(projdir, exist_ok=True)
    # scaffold: sym/fp lib tables (KIPRJMOD-relative, zero config) + kicad_pro (minimal)
    open(os.path.join(projdir, 'sym-lib-table'), 'w').write(
        '(sym_lib_table\n  (version 7)\n'
        '  (lib (name "nexus")(type "KiCad")(uri "${KIPRJMOD}/../../../common/kicad/symbols/nexus.kicad_sym")(options "")(descr "Symboles maison nexus"))\n)\n')
    open(os.path.join(projdir, 'fp-lib-table'), 'w').write(
        '(fp_lib_table\n  (version 7)\n'
        '  (lib (name "nexus")(type "KiCad")(uri "${KIPRJMOD}/../../../common/kicad/footprints/nexus.pretty")(options "")(descr "Empreintes maison nexus"))\n)\n')
    if not os.path.exists(os.path.join(projdir, board + '.kicad_pro')):
        open(os.path.join(projdir, board + '.kicad_pro'), 'w').write(
            '{\n  "board": {},\n  "meta": {"filename": "%s.kicad_pro", "version": 1},\n'
            '  "sheets": [],\n  "text_variables": {}\n}\n' % board)

    # ---- lib symbols ----
    libs = [libblock('Device.kicad_sym', 'R_Potentiometer', 'Device:R_Potentiometer'),
            libblock('Device.kicad_sym', 'LED_RGBK', 'Device:LED_RGBK'),
            libblock('Connector_Generic.kicad_sym', d['conn'], 'Connector_Generic:%s' % d['conn']),
            libblock('power.kicad_sym', '+3V3', 'power:+3V3'),
            libblock('power.kicad_sym', 'GND', 'power:GND')]

    FPMAP = {'Device:R_Potentiometer': 'Potentiometer_THT:Potentiometer_Alps_RK09L_Single_Vertical',
             'Device:LED_RGBK': 'nexus:LED_RGB_3mm',
             'Connector_Generic:%s' % d['conn']: d['conn_fp']}
    inst, wires, labels = [], [], []
    pwr = [0]

    def sym(lib, ref, val, x, y, rot, pins_lab):
        """place a symbol; pins_lab: {pin_number: net} -> stub+label per pin."""
        inst.append(
            f'(symbol (lib_id "{lib}") (at {x:g} {y:g} {rot}) (unit 1) (in_bom yes) (on_board yes) (dnp no) '
            f'(uuid "{uu.uuid4()}") '
            f'(property "Reference" "{ref}" (at {x:g} {y - 8:g} 0) {PROP_F}) '
            f'(property "Value" "{val}" (at {x:g} {y + 8:g} 0) {PROP_F}) '
            f'(property "Footprint" "{FPMAP.get(lib, chr(34)+chr(34))}" (at {x:g} {y:g} 0) {PROP_H}) '
            f'(property "Datasheet" "~" (at {x:g} {y:g} 0) {PROP_H}))')

    def label(net, x, y, just='left'):
        """just = 'left'  -> text extends right (anchor left)  = pins on the RIGHT
           just = 'right' -> text extends left  (anchor right) = pins on the LEFT.
        Left labels MUST be right-justified or the text sits on the pin numbers."""
        if net in ('+3V3', 'GND'):
            pwr[0] += 1
            vy = y + 4.57 if net == 'GND' else y - 5.33
            inst.append(f'(symbol (lib_id "power:{net}") (at {x:g} {y:g} 0) (unit 1) (in_bom yes) (on_board yes) (dnp no) '
                        f'(uuid "{uu.uuid4()}") '
                        f'(property "Reference" "#PWR{pwr[0]:04d}" (at {x:g} {y:g} 0) {PROP_H}) '
                        f'(property "Value" "{net}" (at {x:g} {vy:g} 0) {PROP_H}) '
                        f'(property "Footprint" "" (at {x:g} {y:g} 0) {PROP_H}) '
                        f'(property "Datasheet" "~" (at {x:g} {y:g} 0) {PROP_H}))')
        else:
            labels.append(f'(label "{net}" (at {x:g} {y:g} 0) (effects (font (size 1.27 1.27)) (justify {just} bottom)) (uuid "{uu.uuid4()}"))')

    def wire(a, b):
        wires.append(f'(wire (pts (xy {a[0]:g} {a[1]:g}) (xy {b[0]:g} {b[1]:g})) (stroke (width 0) (type default)) (uuid "{uu.uuid4()}"))')

    # pots: vertical column at x=40, y=30..30+ (RV pins: 1=(0,3.81) 3=(0,-3.81) end; 2=(3.81,0) wiper)
    for i in range(d['pots']):
        y = 30 + i * 20
        sym('Device:R_Potentiometer', f'RV{i + 1}', '10k', 40, y, 0, None)
        # pin1 top (0,+3.81) -> +3V3 ; pin3 bottom (0,-3.81) -> GND ; pin2 right (3.81,0) -> wiper net
        wire((40, y + 3.81), (40, y + 6.35)); label('+3V3', 40, y + 6.35)
        wire((40, y - 3.81), (40, y - 6.35)); label('GND', 40, y - 6.35)
        wire((43.81, y), (48, y)); label(d['pot_wiper_net'] % (i + 1), 48, y)
    # RGB knob status LED (common cathode, Device:LED_RGBK). Anodes RA/GA/BA on the RIGHT at
    # symbol y=+5.08/0/-5.08 (schematic y-inverted -> ly-5.08/ly/ly+5.08); cathode K on the
    # LEFT at x=-5.08. R->anodes[0], G->anodes[1], B->anodes[2], K->knet.
    ly = 30 + d['pots'] * 20 + 5
    for ref, anodes, knet in d['leds']:
        sym('Device:LED_RGBK', ref, 'RGB', 40, ly, 0, None)
        for anet, dy in zip(anodes, (-5.08, 0.0, 5.08)):   # RA, GA, BA (top->bottom)
            wire((45.08, ly + dy), (50, ly + dy)); label(anet, 50, ly + dy)
        wire((34.92, ly), (30, ly)); label(knet, 30, ly, 'right')
    # VU matrix: shared sub-sheet (_shared/vu_display.kicad_sch) instead of 36 inline
    # LEDs. Sheet-symbol geometry mirrors add_vu_sheet_ref.py exactly (same box, 12
    # pins, 15.24mm external wire+label stubs) so fresh-gen output matches the
    # surgically-edited parents.
    sheet_instance_extra = ''
    if d.get('vu_matrix'):
        emit_vu_display()
        sheet_instance_extra = f' (path "/{VU_SHEET_UUID}" (page "2"))'
        sheet, wire_sx, lab_sx = emit_vu_sheet_symbol(board)
        inst.append(sheet)
        wires.append(wire_sx)
        labels.append(lab_sx)
    # toggles (SW_SPST): pin1->net, pin2->GND
    for ref, tnet in d.get('toggles', []):
        ty = 30 + d['pots'] * 20 + 20
        libs.append(libblock('Switch.kicad_sym', 'SW_SPST', 'Switch:SW_SPST')) if not any('Switch:SW_SPST' in L for L in libs) else None
        inst.append(f'(symbol (lib_id "Switch:SW_SPST") (at 40 {ty} 0) (unit 1) (in_bom yes) (on_board yes) (dnp no) '
                    f'(uuid "{uu.uuid4()}") '
                    f'(property "Reference" "{ref}" (at 40 {ty-6:g} 0) {PROP_F}) '
                    f'(property "Value" "KILL" (at 40 {ty+6:g} 0) {PROP_F}) '
                    f'(property "Footprint" "nexus:Toggle_NKK_MN11" (at 40 {ty} 0) {PROP_H}) '
                    f'(property "Datasheet" "~" (at 40 {ty} 0) {PROP_H}))')
        wire((34.92, ty), (30, ty)); label(tnet, 30, ty, 'right')
        wire((45.08, ty), (50, ty)); label('GND', 50, ty)
    # connector on the right
    t = open(SYM + 'Connector_Generic.kicad_sym').read()
    m = re.search(r'\(symbol "%s"' % d['conn'], t)
    cblk = t[m.start():balanced(t, m.start()) + 1]
    geo = {}
    for pm in re.finditer(r'\(pin \w+ \w+\s*\(at ([\d.-]+) ([\d.-]+) ([\d.-]+)\)', cblk):
        num = re.search(r'\(number "([^"]+)"', cblk[pm.end():pm.end() + 200]).group(1)
        geo[num] = (float(pm.group(1)), float(pm.group(2)), float(pm.group(3)))
    # matrix boards: park the connector to the RIGHT of the vu_display sheet symbol
    # (box spans x=139.7..180.34). Non-matrix boards: to the right of the pots.
    cx, cy = (255, 55) if d.get('vu_matrix') else (90, 60)
    inst.append(
        f'(symbol (lib_id "Connector_Generic:{d["conn"]}") (at {cx} {cy} 0) (unit 1) (in_bom yes) (on_board yes) (dnp no) '
        f'(uuid "{uu.uuid4()}") '
        f'(property "Reference" "J1" (at {cx} {cy - 15:g} 0) {PROP_F}) '
        f'(property "Value" "{board.upper()}" (at {cx} {cy + 15:g} 0) {PROP_F}) '
        f'(property "Footprint" "{d["conn_fp"]}" (at {cx} {cy} 0) {PROP_H}) '
        f'(property "Datasheet" "~" (at {cx} {cy} 0) {PROP_H}))')
    for num, net in d['conn_map'].items():
        px, py, ang = geo[str(num)]
        ax, ay = round(cx + px, 2), round(cy - py, 2)
        left = (ang == 0)                       # pin points left -> stub + label go left
        ex = round(ax + (-2.54 if left else 2.54), 2)
        wire((ax, ay), (ex, ay)); label(net, ex, ay, 'right' if left else 'left')

    ver = '(version 20211123)'
    content = (f'(kicad_sch {ver} (generator "gen_daughter") (uuid "{uu.uuid4()}") (paper "A4") '
               f'(lib_symbols {" ".join(libs)}) '
               + ' '.join(inst + wires + labels)
               + f' (sheet_instances (path "/" (page "1")){sheet_instance_extra}))')
    open(os.path.join(projdir, board + '.kicad_sch'), 'w').write(content)
    print('wrote', os.path.join(projdir, board + '.kicad_sch'))


if __name__ == '__main__':
    gen(sys.argv[1] if len(sys.argv) > 1 else 'input_strip')
