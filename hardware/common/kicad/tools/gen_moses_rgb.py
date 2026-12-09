#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Generate the separate, reviewable Moses RGB revision; never overwrite the THT project.

Run --schematic with host Python; --pcb with KiCad's bundled Python.
The JSON manifest is shared by schematic and PCB generation for net/pin consistency.

ARCHITECTURE RGB-3 (decided 2026-09-30, spec
docs/superpowers/specs/2026-09-30-adressable-vu-status-leds-design.md, supersedes RGB-2):
one ADDRESSABLE RGB LED per VU segment, one WS2812B chain per board, no driver at all. Every SMD
part sits on the FRONT: the board is single-side assembled (the double-side assembly of RGB-2
cost +118 $ per lot).

LED CHANGED 2026-10-05: the XINGLIGHT XL-3210RGBC-WS2812B chosen on 09-30 turned out to be a
SIDE-VIEW part (it lies on its side, lens in the board plane: JLCPCB package L3.2-W1.5, tape and
soldering pattern of its datasheet), so it lit the baffle walls, not the window, and its lens hit
the white linings. Now the top-view Worldsemi WS2812B-2020. RGB-1 (2026-09-17) had rejected the
2 x 2 mm emitter because it filled 1/6 of a bare window ; the translucent ceiling of the baffle
(hardware/main_module/vu_baffle) now makes the whole 6.4 x 2.4 mm segment glow whatever the die.

  LED    Worldsemi WS2812B-2020-V6 (LCSC C52917434), 2.2 x 2.0 x 0.84 mm, top view, VDD 3.3-5.3 V,
         12 mA/channel constant current, 1=DOUT 2=GND 3=DIN 4=VDD (datasheet p.2) ; stock KiCad
         symbol LED:WS2812B-2020 and footprint LED_SMD:LED_WS2812B-2020_PLCC4_2.0x2.0mm, whose pad
         layout is the JLCPCB/EasyEDA one (pin 1 top-left) : no CPL rotation correction.
  DATA   one 3.3 V line from the motherboard (VIH = 0.55 VDD = 2.75 V) through 100 R;
         DIN = J1.7, DOUT = J1.8. The chain order is channel_map.csv (index, led, bar, segment).
"""
import argparse
import csv
import copy
import json
import math
from pathlib import Path
import re
import uuid
from kicad_paths import library_dir

ROOT = Path(__file__).resolve().parents[4]
OUT = ROOT / 'hardware/main_module/pcb/moses_band_rgb'
NAME = 'moses_band_rgb'
NS = uuid.uuid5(uuid.NAMESPACE_URL, 'openpreamp:moses_band_rgb:v2')
ROOT_ID = str(uuid.uuid5(NS, 'root'))

LED_SYM = 'LED:WS2812B-2020'
LED_FP = 'LED_SMD:LED_WS2812B-2020_PLCC4_2.0x2.0mm'
# Input/FX (soudees a la main depuis le 2026-10-05) : pastilles allongees de 0,5 mm, memes contacts.
LED_FP_HAND = 'nexus:LED_WS2812B-2020_HandSolder'
LED_LCSC = 'C52917434'
LED_DATASHEET = 'https://www.lcsc.com/product-detail/C52917434.html'
LED_PINS = {'DOUT': '1', 'GND': '2', 'DIN': '3', 'VDD': '4'}
LED_MA_PER_CHANNEL = 12.0         # courant constant interne, fiche p.4 (WS2812B-2020-V6)
LED_MA_IDLE = 0.001               # courant de repos < 1 uA, fiche p.3 (WS2812B-2020-V6)

# IDC 2x8. DIN/DOUT encadres de GND (6, 9/10). La broche 9 (ex SDB) passe a GND : plus rien
# a sequencer. La broche 5 porte le +3V3 PERMANENT (ex +3V3_DISPLAY sequence) : c'est la
# reference des potentiometres, elle doit rester sur la nappe.
CONNECTOR = {1: '+5V', 2: 'GND', 3: '+5V', 4: 'GND',
             5: '+3V3', 6: 'GND', 7: 'DIN', 8: 'DOUT',
             9: 'GND', 10: 'GND',
             11: 'POT_MOS_1', 12: 'POT_MOS_2', 13: 'POT_MOS_3',
             14: 'POT_MOS_4', 15: 'POT_MOS_5', 16: 'TOGGLE'}

SEGMENTS_PER_COLUMN = 18


POT_SYM = 'nexus:R_Potentiometer_MP'          # pattes de fixation MP a GND : chemin ESD des boutons
POT_FP = 'Potentiometer_THT:Potentiometer_Alps_RK09L_Single_Vertical'
CAP_100N = ('100n / 16V X7R', 'Capacitor_SMD:C_0805_2012Metric', 'C49678')
R_DOUT = ('33R / serie DOUT', 'Resistor_SMD:R_0805_2012Metric', 'C17634')   # Uniroyal 0805W8F330JT5E, base


def chain_nets(refs, last='DOUT_LED'):
    """Nets d'une chaine WS2812B : DIN -> refs[0] -> ... -> refs[-1] -> DOUT_LED. Le net entre
    deux LED porte le nom de la LED AMONT (D3_DOUT relie D3.4 a D4.2). La sortie de la derniere
    LED s'appelle DOUT_LED : R1 (33 R, spec CEM) fait DOUT_LED -> DOUT vers J1."""
    out = {}
    for i, ref in enumerate(refs):
        din = 'DIN' if i == 0 else f'{refs[i - 1]}_DOUT'
        dout = last if i == len(refs) - 1 else f'{ref}_DOUT'
        out[ref] = {LED_PINS['GND']: 'GND', LED_PINS['DIN']: din,
                    LED_PINS['VDD']: '+5V', LED_PINS['DOUT']: dout}
    return out


def uid(key): return str(uuid.uuid5(NS, key))
def quote(s): return json.dumps(str(s), ensure_ascii=False)


def parse(text):
    """S-expression reader preserving atom syntax, including quoted parentheses."""
    tokens = re.findall(r'"(?:\\.|[^"\\])*"|[()]|[^\s()]+', text)
    stack = []; root = []; current = root
    for token in tokens:
        if token == '(':
            child = []; current.append(child); stack.append(current); current = child
        elif token == ')': current = stack.pop()
        else: current.append(token)
    assert not stack and len(root) == 1
    return root[0]


def emit(node): return '(' + ' '.join(emit(v) if isinstance(v, list) else v for v in node) + ')'
def children(node, key): return [v for v in node if isinstance(v, list) and v and v[0] == key]
def first(node, key): return children(node, key)[0]
def string(atom): return json.loads(atom) if atom.startswith('"') else atom


def library(lib):
    group, name = lib.split(':')
    path = Path(library_dir('symbols')) / (group + '.kicad_sym')
    if group == 'nexus': path = ROOT / 'hardware/common/kicad/symbols/nexus.kicad_sym'
    tree = parse(path.read_text())

    def resolve(n):
        # Un symbole derive (extends) est aplati sur sa base : proprietes propres conservees,
        # unites de la base renommees. Meme logique que gen_motherboard_smd.symbol_tree.
        node = copy.deepcopy(next(s for s in children(tree, 'symbol') if string(s[1]) == n))
        bases = children(node, 'extends')
        if bases:
            base = resolve(string(bases[0][1]))
            own = {string(p[1]) for p in children(node, 'property')}
            base = [v for v in base if not (isinstance(v, list) and v and v[0] == 'property' and string(v[1]) in own)]
            base.extend(v for v in node[2:] if v not in bases)
            node = base
            for sub in children(node, 'symbol'):
                sub[1] = quote(n + '_' + '_'.join(string(sub[1]).rsplit('_', 2)[-2:]))
        return node
    symbol = resolve(name)
    symbol[1] = quote(lib)
    pins = []
    for unit in children(symbol, 'symbol'):
        for pin in children(unit, 'pin'):
            a = first(pin, 'at'); number = string(first(pin, 'number')[1])
            pins.append((number, float(a[1]), float(a[2]), float(a[3])))
    return emit(symbol), pins


def components():
    result = []

    def add(ref, lib, value, fp, x, y, nets, **extra):
        result.append(dict(ref=ref, lib=lib, value=value, footprint=fp, x=x, y=y,
                           nets={str(k): v for k, v in nets.items()}, uuid=uid(ref), **extra))

    # Ordre de chaine = ordre des refs : LEVEL de bas en haut (D1 = segment 0), puis GR
    # de haut en bas (D19 = segment 17 ... D36 = segment 0). Le firmware lit channel_map.csv.
    refs = [f'D{i + 1}' for i in range(36)]
    nets = chain_nets(refs)
    for i, ref in enumerate(refs):
        bar = 'level' if i < SEGMENTS_PER_COLUMN else 'gr'
        segment = i if bar == 'level' else (2 * SEGMENTS_PER_COLUMN - 1 - i)
        add(ref, LED_SYM, 'RGB VU segment', LED_FP,
            76.2 + (i % 6) * 50.8, 55.88 + (i // 6) * 38.1, nets[ref],
            datasheet=LED_DATASHEET, lcsc=LED_LCSC, bar=bar, segment=segment, index=i)

    # Un 100n par six LED (la fiche en met un par LED au maximum ; six suffisent sur une
    # epine +5V continue), plus un reservoir pour les fronts PWM a 4,5 kHz de 36 x 15 mA.
    for k in range(6):
        add(f'C{k + 1}', 'Device:C', '100n / 16V X7R', 'Capacitor_SMD:C_0805_2012Metric',
            76.2 + k * 38.1, 342.9, {1: '+5V', 2: 'GND'}, lcsc='C49678')
    add('C7', 'Device:C', '22u / 16V X5R', 'Capacitor_SMD:C_1206_3216Metric',
        330.2, 342.9, {1: '+5V', 2: 'GND'}, lcsc='C12891')

    # 33 R en serie sur DOUT (spec CEM) : amortit les fronts qui repartent vers la mere.
    add('R1', 'Device:R', R_DOUT[0], R_DOUT[1], 330.2, 292.1, {1: 'DOUT_LED', 2: 'DOUT'}, lcsc=R_DOUT[2])

    # --- Panel hardware. Pots a broche MP (pattes de fixation a GND), 100 nF par curseur
    # (C8..C12, au ras de la broche 2 sur le PCB) : spec CEM 2026-09-30.
    for i, label in enumerate(['Release', 'Attack', 'Ratio', 'Threshold', 'Level']):
        add(f'RV{i + 1}', POT_SYM, '10k / ' + label, POT_FP,
            30.48, 38.1 + i * 25.4, {1: '+3V3', 2: f'POT_MOS_{i + 1}', 3: 'GND', 'MP': 'GND'})
        add(f'C{8 + i}', 'Device:C', CAP_100N[0], CAP_100N[1], 30.48 + 20.32, 38.1 + i * 25.4,
            {1: f'POT_MOS_{i + 1}', 2: 'GND'}, lcsc=CAP_100N[2])
    add('SW1', 'Switch:SW_SPST', 'KILL', 'nexus:Toggle_NKK_MN11', 30.48, 190.5,
        {1: 'TOGGLE', 2: 'GND'})
    add('J1', 'Connector_Generic:Conn_02x08_Odd_Even', 'RGB REV3 - WS2812B CHAIN',
        'Connector_IDC:IDC-Header_2x08_P2.54mm_Vertical', 38.1, 241.3, CONNECTOR)
    for i in range(2):
        add(f'MH{i + 1}', 'Mechanical:MountingHole', 'M2 baffle',
            'MountingHole:MountingHole_2.2mm_M2', 30.48, 292.1 + i * 20.32, {})
    for i, net in enumerate(['+5V', 'GND', '+3V3']):
        add(f'#FLG0{i + 1}', 'power:PWR_FLAG', 'PWR_FLAG', '', 381.0 + i * 25.4, 254.0, {1: net})
    return result


NOTES = [
    (60.0, 15.24, '36 RGB adressables WS2812B en chaine : D1-D18 LEVEL (bas -> haut), D19-D36 GR (haut -> bas).'),
    (60.0, 22.86, 'DIN = J1.7, DOUT = J1.8. Aucun driver : chaque LED integre son IC, 5 mA/canal constant.'),
    (60.0, 27.94, 'Alimentation 5 V seule. Le +3V3 de la nappe ne sert qu aux potentiometres.'),
    (60.0, 33.02, 'Entree DIN VIH = 0,5 VDD : le Pico attaque en 3,3 V a travers 100 R sur la mere.'),
    (60.0, 374.0, 'Contrat firmware : channel_map.csv (index, led, bar, segment) ; trame GRB, 800 kbit/s, reset 300 us.'),
]


def write_channel_map(parts, out=OUT):
    """channel_map.csv (index, led, bar, segment) et budget 5 V. Cartes sans chaine : rien."""
    leds = [p for p in parts if 'index' in p]
    if not leds:
        # Carte sans matrice VU (input_strip_rgb, fx_returns_rgb) : rien a publier.
        return
    with (out / 'channel_map.csv').open('w', newline='') as f:
        w = csv.DictWriter(f, fieldnames=['index', 'led', 'bar', 'segment'])
        w.writeheader()
        for p in sorted(leds, key=lambda p: p['index']):
            w.writerow(dict(index=p['index'], led=p['ref'], bar=p['bar'], segment=p['segment']))
    n = len(leds)
    per_led = (3 * LED_MA_PER_CHANNEL + LED_MA_IDLE) / 1000
    budget = dict(led=LED_LCSC, leds=n, ma_per_channel=LED_MA_PER_CHANNEL,
                  board_5v_current_a_white=round(n * per_led, 3),
                  six_boards_5v_current_a_white=round(6 * n * per_led, 3),
                  sources=[LED_DATASHEET],
                  assumptions=['%g mA/canal constant, %g mA de repos par LED (fiche WS2812B-2020-V6).' % (LED_MA_PER_CHANNEL, LED_MA_IDLE),
                               'Blanc plein sur toutes les LED, PWM 255/256 ignore : cas de mire, pas d usage. '
                               'Le VU a pleine luminosite (vert/rouge 1 canal, ambre 2) tire ~0,4 du blanc.',
                               'Hors mere et rail +3V3 (pots).'])
    (out / 'power_budget.json').write_text(json.dumps(budget, indent=2) + '\n')


interface = write_channel_map   # nom historique, appele par write_schematic()


def design_rules(project):
    """Plus de QFN au pas de 0,4 : la regle maison 0,2 / 0,2 mm suffit partout. Les classes
    RGB-2 (RGB signals, Bus I2C) sont retirees d'un projet existant. Idempotent, en place."""
    settings = project['net_settings']
    settings['classes'] = [c for c in settings['classes'] if c['name'] not in ('RGB signals', 'Bus I2C')]
    settings['netclass_patterns'] = []
    rules = project['board']['design_settings']['rules']
    rules.update({'min_track_width': 0.2, 'min_clearance': 0.2, 'min_via_annular_width': 0.15,
                  'min_through_hole_diameter': 0.3, 'min_hole_to_hole': 0.25,
                  'min_hole_clearance': 0.25, 'min_copper_edge_clearance': 0.2})
    return project


def write_schematic(parts, out, name, root_id, notes, template, title):
    """Shared RGB sheet writer; board-specific components and output path are explicit."""
    out.mkdir(parents=True, exist_ok=True)
    wire_id = lambda key: str(uuid.uuid5(uuid.UUID(root_id), key))
    libs = {p['lib']: library(p['lib']) for p in parts}
    content = [f'(kicad_sch (version 20250114) (generator "gen_moses_rgb") (uuid "{root_id}") (paper "A2")',
               f'(title_block (title {quote(title)}) (rev "RGB-3") '
               '(comment 1 "RGB-3: WS2812B chain, single-side SMD - NOT LEGACY COMPATIBLE"))',
               '(lib_symbols ' + ' '.join(v[0] for v in libs.values()) + ')']
    for p in parts:
        x, y = p['x'], p['y']; ref = p['ref']; lib = p['lib']
        # Trous de fixation hors BOM des deux cotes (symbole ET empreinte), sinon la parite
        # schema/PCB de KiCad signale l'attribut « exclure de la BOM » comme un desaccord.
        in_bom = 'no' if ref.startswith(('MH', 'LG')) else 'yes'
        block = (f'(symbol (lib_id {quote(lib)}) (at {x} {y} 0) (unit 1) (in_bom {in_bom}) '
                 f'(on_board yes) (dnp no) (uuid "{p["uuid"]}")')
        tall = ref.startswith('U')
        for key, value, dy, hidden in [('Reference', ref, -33.02 if tall else -11.43, False),
                                       ('Value', p['value'], 33.02 if tall else 11.43, False),
                                       ('Footprint', p['footprint'], 0, True),
                                       ('Datasheet', p.get('datasheet', ''), 0, True)]:
            field_x = x + 10.16 if key == 'Reference' and ref.startswith('D') else x
            field_y = y - 6.35 if key == 'Reference' and ref.startswith('D') else y + dy
            block += (f'(property {quote(key)} {quote(value)} (at {field_x} {field_y} 0) '
                      f'(effects (font (size 1.0 1.0))' + (' hide' if hidden else '') + '))')
        block += f'(instances (project "{name}" (path "/{root_id}" (reference "{ref}") (unit 1)))))'
        content.append(block)
        for number, px, py, angle in libs[lib][1]:
            net = p['nets'][number]
            a = (round(x + px, 4), round(y - py, 4))
            if net is None:        # broche laissee libre : croix de non-connexion
                content.append(f'(no_connect (at {a[0]} {a[1]}) (uuid "{wire_id(ref + number + "nc")}"))')
                continue
            b = (round(a[0] - 2.54 * math.cos(math.radians(angle)), 4),
                 round(a[1] + 2.54 * math.sin(math.radians(angle)), 4))
            content.append(f'(wire (pts (xy {a[0]} {a[1]}) (xy {b[0]} {b[1]})) '
                           f'(stroke (width 0) (type default)) (uuid "{wire_id(ref + number + "wire")}"))')
            just = 'right' if angle == 0 else 'left'
            content.append(f'(label {quote(net)} (at {b[0]} {b[1]} 0) '
                           f'(effects (font (size 0.9 0.9)) (justify {just} bottom)) '
                           f'(uuid "{wire_id(ref + number + "label")}"))')
    for x, y, text in notes:
        content.append(f'(text {quote(text)} (at {x} {y} 0) (effects (font (size 1.27 1.27)) '
                       f'(justify left)) (uuid "{wire_id(text)}"))')
    content.append('(sheet_instances (path "/" (page "1"))))')
    (out / (name + '.kicad_sch')).write_text('\n'.join(content))
    (out / 'components.json').write_text(json.dumps(parts, indent=2) + '\n')
    original = ROOT / 'hardware/main_module/pcb' / template
    for file in ['sym-lib-table', 'fp-lib-table']:
        (out / file).write_text((original / file).read_text())
    project_path = out / (name + '.kicad_pro')
    # Rewritten every run, unlike the PCB, so the rules never drift from the generator.
    if project_path.exists():
        project = json.loads(project_path.read_text())
    else:
        project = json.loads((original / (template + '.kicad_pro')).read_text())
        project['meta']['filename'] = name + '.kicad_pro'
    project_path.write_text(json.dumps(design_rules(project), indent=2) + '\n')
    interface(parts, out)
    print('Wrote RGB schematic and shared component manifest:', out)


def schematic():
    write_schematic(components(), OUT, NAME, ROOT_ID, NOTES, 'moses_band',
                    'Moses RGB - working revision')


def pcb():
    import pcbnew as pcb
    import gen_daughter_pcb as layout
    destination = OUT / (NAME + '.kicad_pcb')
    if destination.exists():
        raise RuntimeError('RGB PCB exists; preserve manual placement and update from schematic, or use --output for a fresh placement')
    pmap = {p['ref']: p for p in json.loads((OUT / 'components.json').read_text()) if p['footprint']}
    board = pcb.LoadBoard(str(ROOT / 'hardware/main_module/pcb/moses_band/moses_band.kicad_pcb'))
    assert not list(board.GetTracks()), 'Source board gained tracks; do not silently discard routing'

    # Deux couches : recto = LED, condensateurs et pistes ; verso = plan GND (et J1).
    board.SetCopperLayerCount(2)

    fp = layout.load_faceplate(); params = fp.PARAMS
    zone = next(z for z in fp.pcb_zones(params) if z[0] == 'Moses 0')
    _, x0, y0, x1, y1 = zone

    def local(x, y): return x - x0, y1 - y

    nets = {}
    for net in sorted({n for p in pmap.values() for n in p['nets'].values()}):
        obj = pcb.NETINFO_ITEM(board, '/' + net); board.Add(obj); nets[net] = obj
    for f in list(board.GetFootprints()):
        if f.GetReference().startswith('D') or f.GetReference() == 'J1': board.Remove(f)
    footprints = {f.GetReference(): f for f in board.GetFootprints()}

    def apply(f, p):
        f.SetValue(p['value'])
        f.SetFPID(pcb.LIB_ID(p['footprint'].split(':')[0], p['footprint'].split(':')[1]))
        f.SetPath(pcb.KIID_PATH('/' + ROOT_ID + '/' + p['uuid']))
        f.SetField('Datasheet', p.get('datasheet', ''))
        f.SetExcludedFromBOM(p['ref'].startswith(('MH', 'LG')))
        f.Reference().SetVisible(False)
        f.Value().SetVisible(False)
        for pad in f.Pads():
            if pad.GetNumber() in p['nets']: pad.SetNet(nets[p['nets'][pad.GetNumber()]])

    def add(ref, x, y, angle=0, back=False):
        p = pmap[ref]; group, name = p['footprint'].split(':')
        folder = Path(library_dir('footprints')) / (group + '.pretty')
        if group == 'nexus': folder = ROOT / 'hardware/common/kicad/footprints/nexus.pretty'
        f = pcb.FootprintLoad(str(folder), name); assert f, p['footprint']
        board.Add(f); f.SetReference(ref)
        if back: f.SetLayerAndFlip(pcb.B_Cu)
        f.SetOrientationDegrees(angle); f.SetPosition(pcb.VECTOR2I(pcb.FromMM(x), pcb.FromMM(y)))
        apply(f, p); footprints[ref] = f
        return f

    for ref, f in footprints.items():
        if ref in pmap: apply(f, pmap[ref])

    pots, toggles, vus = fp.moses_bands(params)
    inzone = lambda it: x0 <= it['x'] <= x1 and y0 <= it['y'] <= y1
    # TOUS les pots a 90 deg, c'est-a-dire les trois broches vers le SUD. Ce n'est pas une
    # preference de routage : avec un bouton a trou en D, le trait indicateur est solidaire du
    # meplat, lui-meme solidaire du corps du pot -- deux pots orientes differemment donnent deux
    # traits qui ne pointent pas pareil. Et meme avec un bouton a vis, la vis est a un angle fixe
    # du trait, donc elle tombe sur le meplat ou sur le rond selon l'orientation du corps.
    # L'orientation uniforme est donc une contrainte de FACADE, pas de cuivre : ne pas la
    # re-deriver depuis `_choose_pot_rotation()` de gen_daughter_pcb.py, dont les criteres
    # ("pastilles sur la carte", "broches loin du connecteur") ignorent le bouton.
    # 90 deg est le seul choix possible ici : c'est celui qui aligne le trait, et les cinq pots
    # y tiennent (verifie contre la regle cuivre/bord de 0,5 mm -- le pire cas est RV2/RV4 a
    # 0,75 mm du bord ouest, et RV5 a 0,50 mm du bord sud). Voir le README de moses_band_rgb.
    for i, it in enumerate(filter(inzone, pots)):
        layout.place_footprint(footprints[f'RV{i + 1}'], *local(it['x'], it['y']), 90, 'F.Cu', 'shaft')
    toggle = next(filter(inzone, toggles))
    layout.place_footprint(footprints['SW1'], *local(toggle['x'], toggle['y']), 0, 'F.Cu', 'shaft')

    # The segments sit where the faceplate says, long axis along the 6 mm window width.
    for p in pmap.values():
        if not p['ref'].startswith('D'): continue
        col = 'a' if p['bar'] == 'level' else 'b'
        it = next(v for v in vus if inzone(v) and v['col'] == col and v['idx'] == p['segment'])
        add(p['ref'], *local(it['x'], it['y']))

    # Recto seul. Le baffle imprime pose son corps sur x 34,5..52,5 / y -0,5..72,5 et ses deux
    # oreilles sur x 28,5..34,5 autour de y 20,7 et 56,7 ; les pots occupent jusqu'a x 31.
    # Reste libre au recto : la bande x 31..34,5 hors oreilles, et la zone sous les LED du bas
    # (y 73..79) entre le baffle et le toggle. J1 est traversant : ses broches prennent aussi
    # le recto en x 24,8..34,8 / y 63,6..92,6. Bord cuivre 0,2 mm comme en RGB-2 (les
    # pastilles MP sans net des pots RV2/RV4 sont a 0,25 mm du bord ouest : geometrie de facade).
    # J1 sous les LED du bas, colle au toggle (position de la revision RGB-2 routee).
    add('J1', 31.04, 69.22, 180, True)
    for k, y in enumerate((5.0, 12.0, 30.0, 40.0, 50.0)):
        add(f'C{k + 1}', 32.75, y, 90, False)
    add('C6', 37.5, 76.0, 0, False)
    add('C7', 44.0, 76.0, 0, False)
    # 100 nF de curseur (C8..C12) au plus pres de la broche 2 de chaque pot, et R1 pres de J1.8 :
    # spirale sans chevauchement, hors corps (x 34,5..52,5 / y -0,5..72,5) et oreilles du baffle.
    from place_free import Placer
    # Les trois fiduciaires (hors schema, recopiees apres generation par copy_footprints) sont
    # reservees ici, sinon un condensateur se pose dessus (vecu : C12 sur FID3).
    placer = Placer(board, extra_rects=[(34.5, -0.5, 52.5, 72.5), (28.5, 17.7, 34.5, 23.7), (28.5, 53.7, 34.5, 59.7)],
                    keep_circles=[(5.0, 5.0, 1.6), (44.5, 5.0, 1.6), (5.0, 89.25, 1.6)])
    for i in range(5):
        cap = add(f'C{8 + i}', 0, 0, 90, False)
        wiper = next(q for q in footprints[f'RV{i + 1}'].Pads() if q.GetNumber() == '2').GetPosition()
        placer.place(cap, (pcb.ToMM(wiper.x), pcb.ToMM(wiper.y) + 3.0), 90)
    r1 = add('R1', 0, 0, 90, False)
    j8 = next(q for q in footprints['J1'].Pads() if q.GetNumber() == '8').GetPosition()
    placer.place(r1, (pcb.ToMM(j8.x) - 3.0, pcb.ToMM(j8.y)), 90)

    # Verso : plan GND. Le +5V est une epine de 0,5 mm au recto le long de chaque colonne.
    w, h = x1 - x0, y1 - y0
    z = pcb.ZONE(board)
    z.SetLayer(pcb.B_Cu); z.SetNet(nets['GND']); z.SetIsRuleArea(False)
    z.SetAssignedPriority(0)
    outline = z.Outline()
    outline.NewOutline()
    for px, py in ((0.25, 0.25), (w - 0.25, 0.25), (w - 0.25, h - 0.25), (0.25, h - 0.25)):
        outline.Append(pcb.FromMM(px), pcb.FromMM(py))
    board.Add(z)

    note = pcb.PCB_TEXT(board); note.SetText('MOSES RGB-3 / WS2812B / 2L / NEW J1')
    note.SetLayer(pcb.B_SilkS)
    note.SetTextSize(pcb.VECTOR2I(pcb.FromMM(.8), pcb.FromMM(.8)))
    note.SetMirrored(True)
    note.SetPosition(pcb.VECTOR2I(pcb.FromMM(22), pcb.FromMM(4))); board.Add(note)
    pcb.ZONE_FILLER(board).Fill(board.Zones())
    pcb.SaveBoard(str(OUT / (NAME + '.kicad_pcb')), board)
    print('Wrote RGB PCB placement with net assignments:', len(pmap), 'components,', len(nets), 'nets')


if __name__ == '__main__':
    ap = argparse.ArgumentParser()
    ap.add_argument('--schematic', action='store_true')
    ap.add_argument('--pcb', action='store_true')
    ap.add_argument('--output', type=Path, help='Fresh review directory; existing PCB files are never overwritten')
    args = ap.parse_args()
    if args.output:
        OUT = args.output.resolve()
    if args.schematic: schematic()
    if args.pcb: pcb()
