#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Check exported KiCad connectivity, the firmware map and faceplate alignment (RGB-3).

Run kicad-cli sch export netlist --format kicadxml to review/netlist.xml first.
This checks the actual saved files, not just the generator's component manifest.
An unrouted board can pass these structural checks; ERC/DRC are separate gates.

RGB-3 (2026-09-30) : LED adressables (WS2812B-2020 depuis le 2026-10-05, XL-3210 avant) en chaine WS2812B, plus de driver, plus rien
de CMS au verso. Une seule commande couvre Moses et Master/Booth : --board.
"""
import csv
import argparse
import importlib.util
import json
import math
import xml.etree.ElementTree as ET

from gen_moses_rgb import ROOT, OUT, NAME, LED_PINS, parse, children, first, string


def require(condition, message):
    if not condition:
        raise ValueError(message)


def walk_chain(pcb_nets, leds):
    """Suit DIN -> D?.2 ... D?.4 -> DOUT dans les nets du PCB ; renvoie l'ordre physique."""
    din, dout, gnd, vdd = (LED_PINS[k] for k in ('DIN', 'DOUT', 'GND', 'VDD'))
    for r in leds:
        require(pcb_nets[(r, gnd)] == '/GND', f'{r} pastille {gnd} doit etre GND')
        require(pcb_nets[(r, vdd)] == '/+5V', f'{r} pastille {vdd} doit etre +5V')
    order = [r for r in leds if pcb_nets[(r, din)] == '/DIN']
    require(len(order) == 1, 'exactement une LED doit recevoir DIN')
    # CEM : la derniere LED sort sur DOUT_LED, R1 (33 R) fait DOUT_LED -> DOUT vers J1.
    while pcb_nets[(order[-1], dout)] != '/DOUT_LED':
        net = pcb_nets[(order[-1], dout)]
        nxt = [r for r in leds if pcb_nets[(r, din)] == net]
        require(len(nxt) == 1, f'net {net} doit relier exactement une DIN')
        require(sum(1 for k, n in pcb_nets.items() if n == net) == 2, f'net {net} : autre charge')
        order.append(nxt[0])
    require(len(order) == len(leds), f'{len(order)} LED dans la chaine, {len(leds)} attendues')
    return order


def check(out=OUT, name=NAME, kind='moses'):
    board = parse((out / (name + '.kicad_pcb')).read_text())
    footprints = {}
    pcb_nets = {}
    for fp in children(board, 'footprint'):
        # Les reperes d'assemblage (fiduciaires, board_only) et le percage de light guide
        # (LG1, exclude_from_bom, pose a la main) n'existent que sur le PCB, volontairement,
        # et ne doivent pas casser la parite avec le schema.
        attrs = {a for attr in children(fp, 'attr') for a in attr[1:]}
        ref = next(string(p[2]) for p in children(fp, 'property') if string(p[1]) == 'Reference')
        require(ref not in footprints, f'Duplicate footprint {ref}')
        if 'board_only' in attrs or ('exclude_from_bom' in attrs and ref.startswith(('LG', 'FID'))):
            continue
        footprints[ref] = fp
        for pad in children(fp, 'pad'):
            nets = children(pad, 'net')
            if nets:
                pcb_nets[(ref, string(pad[1]))] = string(nets[0][-1])

    xml = ET.parse(out / 'review/netlist.xml').getroot()
    components = {c.attrib['ref']: c for c in xml.findall('components/comp')}
    require(set(components) == set(footprints), 'Schematic/PCB component set mismatch')
    sch_nets = {}
    for net in xml.findall('nets/net'):
        for node in net.findall('node'):
            key = (node.attrib['ref'], node.attrib['pin'])
            require(key not in sch_nets, f'Pin appears on multiple nets: {key}')
            sch_nets[key] = net.attrib['name']
    require(sch_nets == pcb_nets, 'Saved PCB pad nets do not match exported schematic')

    # --- RGB-3 : plus de driver ; la seule resistance est R1 (33 R sur DOUT) ; CMS recto seul.
    require(not any(r.startswith('U') for r in footprints), 'RGB-3 : pas de driver sur une fille VU')
    require({r for r in footprints if r.startswith('R') and not r.startswith('RV')} == {'R1'}, 'seule R1 (33 R DOUT) est attendue')
    require(pcb_nets[('R1', '1')] == '/DOUT_LED' and pcb_nets[('R1', '2')] == '/DOUT', 'R1 doit relier DOUT_LED a DOUT')
    require(components['R1'].findtext('value').startswith('33R'), 'R1 doit faire 33 R')
    # --- CEM : 100 nF entre le curseur de chaque pot et GND, pattes MP a GND, curseur a 3 extremites.
    pots = sorted(r for r in footprints if r.startswith('RV'))
    for rv in pots:
        wiper = pcb_nets[(rv, '2')]
        require(pcb_nets.get((rv, 'MP')) == '/GND', f'{rv} : pattes MP a GND attendues')
        caps = [r for r in footprints if r.startswith('C') and pcb_nets.get((r, '1')) == wiper and pcb_nets.get((r, '2')) == '/GND']
        require(len(caps) == 1, f'{rv} : un 100 nF curseur -> GND attendu, trouve {caps}')
        require(components[caps[0]].findtext('value').startswith('100n'), f'{caps[0]} doit faire 100 nF')
        ends = {k for k, n in pcb_nets.items() if n == wiper}
        require(ends == {(rv, '2'), (caps[0], '1')} | {k for k in ends if k[0] == 'J1'} and sum(1 for k in ends if k[0] == 'J1') == 1,
                f'{wiper} doit relier exactement J1, {rv}.2 et {caps[0]}.1 : {sorted(ends)}')
    for ref, fp in footprints.items():
        if ref.startswith(('C', 'D', 'RV', 'SW')):
            require(string(first(fp, 'layer')[1]) == 'F.Cu', f'{ref} doit etre au recto')
    require(string(first(footprints['J1'], 'layer')[1]) == 'B.Cu', 'J1 reste au verso')

    # --- la chaine physique, lue dans le PCB, doit etre celle de channel_map.csv.
    n_leds = 36 if kind == 'moses' else 37
    leds = [f'D{i}' for i in range(1, n_leds + 1)]
    order = walk_chain(pcb_nets, leds)
    with (out / 'channel_map.csv').open() as f:
        rows = list(csv.DictReader(f))
    require([r['led'] for r in rows] == order, 'channel_map.csv ne suit pas la chaine reelle')
    require([int(r['index']) for r in rows] == list(range(n_leds)), 'index de chaine non contigu')
    for row in rows:
        number = int(row['led'][1:])
        if number <= 18:
            require(row['bar'] == 'level' and int(row['segment']) == number - 1, f'Wrong level map: {row}')
        elif number <= 36:
            require(row['bar'] == 'gr' and int(row['segment']) == 36 - number, f'Wrong gr map: {row}')
        else:
            require(row['bar'] == 'status' and int(row['segment']) == 0, f'Wrong status map: {row}')

    # Import only the pure geometry from the faceplate generator (Fusion is optional).
    path = ROOT / 'hardware/main_module/faceplate/main_module_faceplate/main_module_faceplate.py'
    spec = importlib.util.spec_from_file_location('rgb_faceplate', path)
    panel = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(panel)
    if kind == 'moses':
        zones = [('Moses 0', None)]
        all_vus = panel.moses_bands(panel.PARAMS)[2]
    else:
        zones = [('Master VU', 'L'), ('Booth VU', 'R')]
        all_vus = panel.master_bridge(panel.PARAMS)[1]
    # WS2812B-2020 (depuis le 2026-10-05) : empreinte KiCad LED_SMD, pastilles 0,7 x 0,7 a
    # (+-0,915, +-0,55), meme disposition que l'empreinte JLCPCB/EasyEDA (broche 1 en haut a gauche).
    expected_pads = {'1': ((-0.915, -0.55), (0.7, 0.7)), '2': ((-0.915, 0.55), (0.7, 0.7)),
                     '3': ((0.915, 0.55), (0.7, 0.7)), '4': ((0.915, -0.55), (0.7, 0.7))}
    for i in range(1, 37):
        ref = f'D{i}'
        fp = footprints[ref]
        at = first(fp, 'at')
        # route_vu_chain.py oriente chaque LED (DOUT en aval, axe des 0,55 le long de la file) :
        # 0/180 sur les colonnes de Moses, 90/270 sur les rangees de la VU.
        require(((float(at[3]) if len(at) > 3 else 0) % 360) in ((0, 180) if kind == 'moses' else (90, 270)),
                f'Unexpected LED rotation: {ref}')
        # D1..D18 = LEVEL segment 0..17 (bas -> haut) ; D19..D36 = GR segment 17..0 (haut -> bas).
        idx = i - 1 if i <= 18 else 36 - i
        for zone_name, side in zones:
            _, x0, y0, x1, y1 = next(z for z in panel.pcb_zones(panel.PARAMS) if z[0] == zone_name)
            vus = [v for v in all_vus if x0 <= v['x'] <= x1 and y0 <= v['y'] <= y1]
            if side is None:
                v = next(v for v in vus if v['col'] == ('a' if i <= 18 else 'b') and v['idx'] == idx)
            else:
                v = next(v for v in vus if v['bar'] == ('level' if i <= 18 else 'gr') and v['idx'] == idx)
            require(math.dist((float(at[1]), float(at[2])), (v['x'] - x0, y1 - v['y'])) < .001,
                    f'LED no longer matches {zone_name} faceplate: {ref}')
    for ref in leds:
        for pad in children(footprints[ref], 'pad'):
            xy, size = expected_pads[string(pad[1])]
            require(tuple(map(float, first(pad, 'at')[1:3])) == xy, f'LED pad position differs from manufacturer: {ref}')
            require(tuple(map(float, first(pad, 'size')[1:3])) == size, f'LED pad size differs from manufacturer: {ref}')

    if kind == 'moses':
        expected_j1 = ['+5V', 'GND', '+5V', 'GND', '+3V3', 'GND', 'DIN', 'DOUT', 'GND', 'GND',
                       'POT_MOS_1', 'POT_MOS_2', 'POT_MOS_3', 'POT_MOS_4', 'POT_MOS_5', 'TOGGLE']
    else:
        expected_j1 = ['+5V', 'GND', '+5V', 'GND', '+3V3', 'GND', 'DIN', 'DOUT', 'GND', 'GND',
                       'POT_VU_1', 'GND', 'GND', 'GND', 'GND', 'GND']
    for pin, net in enumerate(expected_j1, 1):
        require(pcb_nets[('J1', str(pin))] == '/' + net, f'Wrong J1 pin {pin}')

    if kind == 'vu':
        check_vu_mechanics(panel, footprints, board)
        require(order[-1] == 'D37', 'D37 (statut) doit etre la derniere LED de la chaine')
        variants = json.loads((out / 'assembly_variants.json').read_text())
        require(not variants['Master']['dnp'] and not variants['Booth']['dnp'],
                'RGB-3 : une seule BOM, rien de non-monte')
    result = dict(components=len(footprints), connected_pins=len(pcb_nets),
                  nets=len(set(pcb_nets.values())), chain_length=len(order),
                  faceplate_led_centres_checked=36 * len(zones), result='PASS',
                  limitation='Structural checks only; routing and optical qualification remain.')
    (out / 'review/structure.json').write_text(json.dumps(result, indent=2) + '\n')
    print(json.dumps(result, indent=2))


def check_vu_mechanics(panel, footprints, board):
    """Check both instances, including pot shaft, status aperture, screws and contour."""
    def feature(ref, shaft=False):
        fp = footprints[ref]
        at = first(fp, 'at')
        x, y = map(float, at[1:3])
        if shaft:
            # Le cercle F.Fab sert a retrouver l'axe optique/mecanique quand il est DECALE
            # de l'ancre de l'empreinte : c'est le cas du pot RK09L, dont l'ancre est la
            # pastille 1. Une empreinte CMS centree sur son boitier n'en a pas besoin et
            # n'en porte pas : l'ancre EST le centre. Absence de cercle = pas de decalage.
            circle = next((c for c in children(fp, 'fp_circle')
                           if string(first(c, 'layer')[1]) == 'F.Fab'), None)
            if circle is not None:
                cx, cy = map(float, first(circle, 'center')[1:3])
                angle = math.radians(float(at[3]) if len(at) > 3 else 0)
                x, y = x + cx * math.cos(angle) + cy * math.sin(angle), y - cx * math.sin(angle) + cy * math.cos(angle)
        return x, y

    for zone_name, knob in (('Master VU', 'master'), ('Booth VU', 'booth')):
        p = panel.PARAMS
        _, x0, y0, x1, y1 = next(z for z in panel.pcb_zones(p) if z[0] == zone_name)
        local = lambda x, y: (x-x0, y1-y)
        require(math.dist(feature('RV1', True), local(p[knob+'_x'], p[knob+'_y'])) < .001,
                f'Pot shaft misaligned on {zone_name}')
        require(math.dist(feature('D37', True), local(p[knob+'_x']+p['booth_led_dx'], p[knob+'_y']+p['booth_led_dy'])) < .001,
                f'Status LED misaligned on {zone_name}')
        holes = sorted((h for h in panel.master_vu_screw_holes(p) if x0 <= h['x'] <= x1), key=lambda h: h['x'])
        require(len(holes) == 2, 'Unexpected baffle mounting arrangement')
        for ref, hole in zip(('MH1', 'MH2'), holes):
            require(math.dist(feature(ref), local(hole['x'], hole['y'])) < .001,
                    f'Mounting hole {ref} misaligned on {zone_name}')
        edges = [g for g in children(board, 'gr_line') if string(first(g, 'layer')[1]) == 'Edge.Cuts']
        points = [tuple(map(float, first(g, end)[1:3])) for g in edges for end in ('start', 'end')]
        require(len(edges) == 4 and set(points) == {(0., 0.), (round(x1-x0, 6), 0.),
                (round(x1-x0, 6), round(y1-y0, 6)), (0., round(y1-y0, 6))},
                f'Board contour differs from {zone_name}')


if __name__ == '__main__':
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--board', choices=('moses_band_rgb', 'vu_strip_rgb'), default='moses_band_rgb')
    args = ap.parse_args()
    check(ROOT / 'hardware/main_module/pcb' / args.board, args.board,
          'vu' if args.board == 'vu_strip_rgb' else 'moses')
