#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Generate the common Master/Booth RGB daughter, preserving both existing projects.

Run --schematic with host Python, --pcb with KiCad Python. Reuses the Moses RGB
electrical block (LED, chain nets, connector, sheet writer); never invokes its PCB
generator or writes into moses_band_rgb.

RGB-3 (2026-09-30) : 37 LED adressables (WS2812B-2020 depuis le 2026-10-05, XL-3210 avant) en UNE chaine WS2812B (D37 = temoin de
statut Booth, en queue), plus de driver, plus de resistance, une seule BOM pour Master et
Booth (le firmware Master laisse D37 eteinte). Tout le CMS au recto.
"""
import argparse
import json
from pathlib import Path
import uuid

import gen_moses_rgb as rgb
from kicad_paths import library_dir

ROOT = rgb.ROOT
NAME = 'vu_strip_rgb'
OUT = ROOT / 'hardware/main_module/pcb' / NAME
NS = uuid.uuid5(uuid.NAMESPACE_URL, 'openpreamp:vu_strip_rgb:v2')
ROOT_ID = str(uuid.uuid5(NS, 'root'))
# Broches 1..10 identiques a Moses (5 V, GND, DIN 7, DOUT 8). 11 = le pot, le reste a GND.
CONNECTOR = {**{pin: net for pin, net in rgb.CONNECTOR.items() if pin <= 10},
             11: 'POT_VU_1', 12: 'GND', 13: 'GND', 14: 'GND', 15: 'GND', 16: 'GND'}


def uid(key):
    return str(uuid.uuid5(NS, key))


def components():
    parts = []

    def add(ref, lib, value, fp, x, y, nets, **extra):
        parts.append(dict(ref=ref, lib=lib, value=value, footprint=fp, x=x, y=y,
                          nets={str(k): v for k, v in nets.items()}, uuid=uid(ref), **extra))

    # Barre A (level) du bouton vers l'exterieur (segment 0 = D1, le plus pres du bouton),
    # barre B (gr) de l'exterieur vers le bouton (D19 = segment 17 ... D36 = segment 0),
    # D37 statut en queue : la chaine physique est un serpentin qui finit a cote de J1.
    refs = [f'D{i + 1}' for i in range(37)]
    nets = rgb.chain_nets(refs)
    for i, ref in enumerate(refs):
        if i < 18:
            bar, segment = 'level', i
        elif i < 36:
            bar, segment = 'gr', 35 - i
        else:
            bar, segment = 'status', 0
        add(ref, rgb.LED_SYM, 'RGB VU segment' if i < 36 else 'RGB status / Booth',
            rgb.LED_FP, 76.2 + (i % 6) * 50.8, 55.88 + (i // 6) * 38.1, nets[ref],
            datasheet=rgb.LED_DATASHEET, lcsc=rgb.LED_LCSC, bar=bar, segment=segment, index=i)
    for k in range(6):
        add(f'C{k + 1}', 'Device:C', '100n / 16V X7R', 'Capacitor_SMD:C_0805_2012Metric',
            76.2 + k * 38.1, 342.9, {1: '+5V', 2: 'GND'}, lcsc='C49678')
    add('C7', 'Device:C', '22u / 16V X5R', 'Capacitor_SMD:C_1206_3216Metric',
        330.2, 342.9, {1: '+5V', 2: 'GND'}, lcsc='C12891')
    # Spec CEM : pot a broche MP (pattes a GND), 100 nF au ras du curseur (C8), 33 R sur DOUT (R1).
    add('RV1', rgb.POT_SYM, '10k / Master or Booth', rgb.POT_FP,
        30.48, 38.1, {1: '+3V3', 2: 'POT_VU_1', 3: 'GND', 'MP': 'GND'})
    add('C8', 'Device:C', rgb.CAP_100N[0], rgb.CAP_100N[1], 50.8, 38.1, {1: 'POT_VU_1', 2: 'GND'}, lcsc=rgb.CAP_100N[2])
    add('R1', 'Device:R', rgb.R_DOUT[0], rgb.R_DOUT[1], 330.2, 292.1, {1: 'DOUT_LED', 2: 'DOUT'}, lcsc=rgb.R_DOUT[2])
    add('J1', 'Connector_Generic:Conn_02x08_Odd_Even', 'RGB REV3 - WS2812B CHAIN',
        'Connector_IDC:IDC-Header_2x08_P2.54mm_Vertical', 38.1, 241.3, CONNECTOR)
    for i in range(2):
        add(f'MH{i + 1}', 'Mechanical:MountingHole', 'M2 baffle',
            'MountingHole:MountingHole_2.2mm_M2', 30.48, 292.1 + i * 20.32, {})
    for i, net in enumerate(['+5V', 'GND', '+3V3']):
        add(f'#FLG0{i + 1}', 'power:PWR_FLAG', 'PWR_FLAG', '', 381.0 + i * 25.4, 254.0, {1: net})
    return parts


def schematic():
    notes = [
        (60, 15.24, 'MASTER / BOOTH: one PCB, one BOM. D1-D18 LEVEL, D19-D36 GR, D37 status: ONE WS2812B chain.'),
        (60, 22.86, 'Segment 0 is nearest the knob on both boards. D37 is fitted everywhere; the Master firmware keeps it dark.'),
        (60, 27.94, 'DIN = J1.7, DOUT = J1.8. On Booth, DOUT feeds the status chain of the motherboard (Input A-D, FX A-B): 43 LEDs on that line.'),
        *rgb.NOTES[-3:],
    ]
    rgb.write_schematic(components(), OUT, NAME, ROOT_ID, notes, 'vu_strip',
                        'Master / Booth RGB - common daughter board')
    variants = dict(Master=dict(dnp=[], status_led='dark', visual_index='segment'),
                    Booth=dict(dnp=[], status_led='used', visual_index='17 - segment'))
    (OUT / 'assembly_variants.json').write_text(json.dumps(variants, indent=2) + '\n')


def pcb():
    import pcbnew as pcb
    import gen_daughter_pcb as layout
    destination = OUT / (NAME + '.kicad_pcb')
    # Even an unrouted board can contain manual placement work. Require an explicit
    # alternate output directory for experiments instead of overwriting user edits.
    if destination.exists():
        raise RuntimeError('PCB exists; update from schematic in KiCad, or use --output for a fresh placement')
    pmap = {p['ref']: p for p in json.loads((OUT / 'components.json').read_text()) if p['footprint']}
    board = pcb.LoadBoard(str(ROOT / 'hardware/main_module/pcb/vu_strip/vu_strip.kicad_pcb'))
    if list(board.GetTracks()):
        raise RuntimeError('Source PCB has routing; do not regenerate from it')
    # Deux couches : recto = LED, condensateurs et pistes ; verso = plan GND (et J1).
    board.SetCopperLayerCount(2)
    for zone in list(board.Zones()):
        board.Remove(zone)
    # Keep SWIG wrappers alive while editing the board's footprint container.
    source_footprints = list(board.GetFootprints())
    for f in source_footprints:
        if f.GetReference() not in ('RV1', 'MH1', 'MH2'):
            board.Remove(f)
    footprints = {f.GetReference(): f for f in board.GetFootprints()}
    nets = {}
    for name in sorted({net for p in pmap.values() for net in p['nets'].values()}):
        net = pcb.NETINFO_ITEM(board, '/' + name)
        board.Add(net)
        nets[name] = net

    def apply(f, p):
        f.SetValue(p['value'])
        group, name = p['footprint'].split(':')
        f.SetFPID(pcb.LIB_ID(group, name))
        f.SetPath(pcb.KIID_PATH('/' + ROOT_ID + '/' + p['uuid']))
        f.SetField('Datasheet', p.get('datasheet', ''))
        f.SetExcludedFromBOM(p['ref'].startswith(('MH', 'LG')))
        f.Reference().SetVisible(False)
        f.Value().SetVisible(False)
        for pad in f.Pads():
            if pad.GetNumber() in p['nets']:
                pad.SetNet(nets[p['nets'][pad.GetNumber()]])

    def add(ref, x, y, angle=0, back=False):
        p = pmap[ref]
        group, name = p['footprint'].split(':')
        folder = ROOT / 'hardware/common/kicad/footprints/nexus.pretty' if group == 'nexus' else Path(library_dir('footprints')) / (group + '.pretty')
        f = pcb.FootprintLoad(str(folder), name)
        if not f:
            raise RuntimeError('Missing footprint ' + p['footprint'])
        board.Add(f)
        f.SetReference(ref)
        if back:
            f.SetLayerAndFlip(pcb.B_Cu)
        f.SetOrientationDegrees(angle)
        f.SetPosition(pcb.VECTOR2I(pcb.FromMM(x), pcb.FromMM(y)))
        apply(f, p)
        footprints[ref] = f

    for ref, f in footprints.items():
        apply(f, pmap[ref])
    panel = layout.load_faceplate()
    params = panel.PARAMS
    _, x0, y0, x1, y1 = next(z for z in panel.pcb_zones(params) if z[0] == 'Master VU')
    local = lambda x, y: (x - x0, y1 - y)
    layout.place_footprint(footprints['RV1'], *local(params['master_x'], params['master_y']),
                           90, 'F.Cu', 'shaft')
    add('D37', *local(params['master_x'] + params['booth_led_dx'],
                     params['master_y'] + params['booth_led_dy']), angle=90)
    holes = [h for h in panel.master_vu_screw_holes(params) if x0 <= h['x'] <= x1]
    for ref, hole in zip(('MH1', 'MH2'), sorted(holes, key=lambda h: h['x'])):
        footprints[ref].SetPosition(pcb.VECTOR2I(*(pcb.FromMM(v) for v in local(hole['x'], hole['y']))))

    vus = [v for v in panel.master_bridge(params)[1] if v['side'] == 'L']
    for part in (p for p in pmap.values() if p.get('bar') in ('level', 'gr')):
        v = next(v for v in vus if v['bar'] == part['bar'] and v['idx'] == part['segment'])
        add(part['ref'], *local(v['x'], v['y']), angle=90)

    # Recto seul. Le baffle pose son corps sur y 15..29 (x -2,5..74,5) et ses oreilles sur
    # y 9..15 autour de x 18 et 54 ; J1 (traversant, verso) prend x 64,5..93,6 / y 1,2..11,2.
    # La bande y 4..8 entre les fiduciaires et les trous M2 est libre sur x 2..64.
    add('J1', 87.955, 7.465, 90, back=True)
    for ref, x in (('C1', 6.0), ('C2', 18.0), ('C3', 30.0), ('C4', 42.0), ('C5', 54.0), ('C6', 62.0)):
        add(ref, x, 6.0, 0)
    add('C7', 48.0, 6.0, 0)
    # C8 (100 nF curseur) au ras de la broche 2 de RV1, R1 pres de J1.8 ; hors baffle (corps
    # x -2,5..74,5 / y 15..29, oreilles y 9..15 en x 15..21 et 51..57) et hors tete de vis LG1.
    from place_free import Placer
    lg = local(params['master_x'] + params['booth_led_dx'], params['master_y'] + params['booth_led_dy'] - 6.0)
    placer = Placer(board, extra_rects=[(-2.5, 15.0, 74.5, 29.0), (15.0, 9.0, 21.0, 15.0), (51.0, 9.0, 57.0, 15.0)],
                    keep_circles=[(lg[0], lg[1], 2.2), (3.5, 3.5, 1.6), (90.5, 3.5, 1.6), (73.0, 26.5, 1.6)])   # + fiduciaires
    add('C8', 0, 0, 90)
    wiper = next(q for q in footprints['RV1'].Pads() if q.GetNumber() == '2').GetPosition()
    placer.place(footprints['C8'], (pcb.ToMM(wiper.x) - 3.0, pcb.ToMM(wiper.y)), 90)
    add('R1', 0, 0, 0)
    j8 = next(q for q in footprints['J1'].Pads() if q.GetNumber() == '8').GetPosition()
    placer.place(footprints['R1'], (pcb.ToMM(j8.x), pcb.ToMM(j8.y) + 3.5), 0)

    # Verso : plan GND. Le +5V est une epine de 0,5 mm au recto le long de chaque rangee.
    zone = pcb.ZONE(board)
    zone.SetLayer(pcb.B_Cu)
    zone.SetNet(nets['GND'])
    outline = zone.Outline()
    outline.NewOutline()
    for x, y in ((.25, .25), (x1-x0-.25, .25), (x1-x0-.25, y1-y0-.25), (.25, y1-y0-.25)):
        outline.Append(pcb.FromMM(x), pcb.FromMM(y))
    board.Add(zone)
    note = pcb.PCB_TEXT(board)
    note.SetText('MASTER / BOOTH RGB-3 / WS2812B / 2L')
    note.SetLayer(pcb.B_SilkS)
    note.SetMirrored(True)
    note.SetTextSize(pcb.VECTOR2I(pcb.FromMM(.8), pcb.FromMM(.8)))
    note.SetPosition(pcb.VECTOR2I(pcb.FromMM(27), pcb.FromMM(2)))
    board.Add(note)
    pcb.ZONE_FILLER(board).Fill(board.Zones())
    pcb.SaveBoard(str(destination), board)
    print('Wrote Master/Booth RGB placement:', len(pmap), 'components,', len(nets), 'nets')


if __name__ == '__main__':
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--schematic', action='store_true')
    ap.add_argument('--pcb', action='store_true')
    ap.add_argument('--output', type=Path, help='Fresh review directory; existing PCB files are never overwritten')
    args = ap.parse_args()
    if args.output:
        OUT = args.output.resolve()
    if args.schematic:
        schematic()
    if args.pcb:
        pcb()
