#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""BOM et CPL au format JLCPCB pour une carte, a partir de components.json et du PCB.

    ~/Applications/KiCad/KiCad.app/Contents/Frameworks/Python.framework/Versions/3.9/bin/python3 \
        hardware/common/kicad/tools/export_jlcpcb.py <carte> [<carte> ...]

Ecrit <carte>/bom_jlcpcb.csv (Comment, Designator, Footprint, LCSC Part #) et
<carte>/cpl_jlcpcb.csv (Designator, Val, Package, Mid X, Mid Y, Rotation, Layer).

Perimetre : les CMS que JLCPCB pose. Les traversants (connecteurs, Pico, pots, toggle),
les trous et les fiduciaires n'y sont pas ; les traversants se soudent a la main.

Code LCSC : le champ `lcsc` du manifeste (cartes filles RGB-3), sinon la table CODES
ci-dessous (mere), indexee sur la valeur. Une piece sans code fait ECHOUER l'export :
une BOM incomplete a JLCPCB vaut une carte assemblee a moitie.

Rotation CPL : angle KiCad + correction par boitier (table ROTATION), verifiee empreinte
par empreinte contre la bibliotheque EasyEDA/JLCPCB (voir les README) ; au verso,
180 - angle avant correction (convention Fabrication Toolkit). Mid Y est negatif comme
dans les fichiers de position de KiCad (y vers le haut chez JLCPCB).
"""
import csv
import json
import os
import sys
from pathlib import Path

import pcbnew

ROOT = Path(__file__).resolve().parents[4]
PCBDIR = ROOT / 'hardware/main_module/pcb'
mm = pcbnew.ToMM

# valeur (telle qu'ecrite dans le generateur) -> (code LCSC, libelle JLCPCB). Base / etendu
# selon la bibliotheque JLCPCB du 2026-09-30 (CD4051BM96 et SN65HVD230DR y sont passes en base).
CODES = {
    'CD4051BM': ('C21379', 'CD4051BM96 SOIC-16 (base)'),
    '100n / 16V X7R': ('C49678', '100nF 50V X7R 0805 (base)'),
    'SN65HVD230DR': ('C12084', 'SN65HVD230DR SOIC-8 (base)'),
    '2N7002 / inherited CAN termination': ('C8545', '2N7002 SOT-23 (base)'),
    '10k': ('C17414', '10k 0805 1% (base)'),
    '10k / 1%': ('C17414', '10k 0805 1% (base)'),
    '120R': ('C17437', '120R 0805 1% (base)'),
    '100k': ('C149504', '100k 0805 1% (base)'),
    '100k / 1%': ('C149504', '100k 0805 1% (base)'),
    '4k7': ('C17673', '4.7k 0805 1% (base)'),
    '4.7k': ('C17673', '4.7k 0805 1% (base)'),
    '100u / 16V / select MPN': ('C2992605', '100uF 16V 6.3x7.7 KNSCHA (etendu)'),
    '10u / 16V X5R': ('C13585', '10uF 50V X5R 1206 (base)'),
    'SS14 / USB backfeed block': ('C2480', 'SS14 SMA (base)'),
    '1n / 50V X7R': ('C46653', '1nF 50V X7R 0805 (base)'),
    '100R / serie donnees': ('C17408', '100R 0805 1% (base)'),
    '33R / serie DOUT': ('C17634', '33R 0805 1% (base)'),
    # spec CEM 2026-09-30 : entree 5 V de la mere, port CAN
    'SMAJ5.0A / TVS 5V': ('C10758', 'SMAJ5.0A TVS 5V SMA (etendu)'),
    '5A hold 10A trip / 2920': ('C49318506', '2920L500/16V fusible rearmable 5A 2920 (etendu)'),
    '0R / pont L1': ('C17888', '0R 1206 (base)'),
    '1k': ('C17513', '1k 0805 1% (base)'), '30k': ('C17621', '30k 0805 1% (base)'), '1M': ('C17514', '1M 0805 1% (base)'),
    '2N7002': ('C8545', '2N7002 SOT-23 (base)'), 'AO3400A': ('C20917', 'AO3400A SOT-23 (base)'), '1N4148W': ('C81598', '1N4148W SOD-123 (base)'),
    'NUP2105L': ('C14486', 'NUP2105LT1G TVS CAN SOT-23 (etendu)'), 'LM393DR2G': ('C7955', 'LM393DR2G SOIC-8 (base)'),
    '2.5A hold 5A trip / 2920 16V': ('C20826', 'SMD2920P250TF fusible rearmable 2,5A 16V 2920 (etendu)'),
    'SMAJ15A / TVS 12V': ('C86819', 'SMAJ15A TVS 15V SMA (etendu)'),
    '10u / 50V X5R': ('C13585', '10uF 50V X5R 1206 (base)'),
    'BSS138': ('C52895', 'BSS138 onsemi SOT-23 (etendu)'),
    'ACT45B-101-2P-TL003 / 100uH': ('C88056', 'TDK ACT45B-101-2P-TL003 self mode commun CAN (etendu)'),
    # cartes filles (le manifeste porte deja le code, ceci n'est que le libelle)
    '22u / 16V X5R': ('C12891', '22uF 25V X5R 1206 (base)'),
    'RGB VU segment': ('C52917434', 'WS2812B-2020-V6 LED RGB adressable 2020 top view (etendu)'),
    'RGB status / Booth': ('C52917434', 'WS2812B-2020-V6 LED RGB adressable 2020 top view (etendu)'),
    'RGB status': ('C52917434', 'WS2812B-2020-V6 LED RGB adressable 2020 top view (etendu)'),
}
# correction d'angle par boitier, du plus specifique au plus general (sous-chaine du nom
# d'empreinte). Verifiee le 2026-09-30 contre EasyEDA : SOIC/TSSOP-24/SOT-23-5 -90,
# SOT-23 / SOT-23-6 / SC-70 +180, WS2812B-2020 0 (broche 1 en haut a gauche comme nous).
ROTATION = [('SOT-23-5', -90), ('SOT-23-6', 180), ('SOT-363', 180), ('SOT-23', 180),
            ('SOIC-16', -90), ('SOIC-8', -90), ('TSSOP-24', -90), ('TSSOP-28', 0),
            ('LED_WS2812B-2020', 0), ('D_SMA', 0), ('CP_Elec', 0)]   # ..._HandSolder : meme cle


def correction(fpname):
    for key, rot in ROTATION:
        if key in fpname:
            return rot
    return 0


def export(name):
    out = PCBDIR / name
    parts = {p['ref']: p for p in json.loads((out / 'components.json').read_text()) if p['footprint']}
    bd = pcbnew.LoadBoard(str(out / (name + '.kicad_pcb')))
    bom, cpl, missing = {}, [], []
    for f in sorted(bd.GetFootprints(), key=lambda f: (f.GetReference()[0], int(''.join(c for c in f.GetReference()[1:] if c.isdigit()) or 0))):
        ref = f.GetReference()
        if f.GetAttributes() & pcbnew.FP_SMD == 0 or f.IsExcludedFromBOM() or f.IsBoardOnly() or ref not in parts or f.IsDNP():
            continue        # DNP (L1 de la mere, self optionnelle) : ni BOM ni CPL
        p = parts[ref]
        value = p['value']; fpname = p['footprint'].split(':')[1]
        code = p.get('lcsc') or CODES.get(value, (None,))[0]
        if not code:
            missing.append(ref); continue
        comment = CODES.get(value, (None, value + ' ' + fpname))[1]
        bom.setdefault((comment, fpname, code), []).append(ref)
        rot = f.GetOrientationDegrees()
        back = f.IsFlipped()
        if back:
            rot = 180 - rot
        rot = (rot + correction(fpname)) % 360
        cpl.append(dict(Designator=ref, Val=value, Package=fpname,
                        **{'Mid X': '%.6f' % mm(f.GetPosition().x), 'Mid Y': '%.6f' % -mm(f.GetPosition().y),
                           'Rotation': '%.1f' % rot, 'Layer': 'bottom' if back else 'top'}))
    if missing:
        raise SystemExit('%s : pas de code LCSC pour %s' % (name, ', '.join(missing)))
    with (out / 'bom_jlcpcb.csv').open('w', newline='') as fh:
        w = csv.writer(fh); w.writerow(['Comment', 'Designator', 'Footprint', 'LCSC Part #'])
        for (comment, fpname, code), refs in bom.items():
            w.writerow([comment, ','.join(refs), fpname, code])
    with (out / 'cpl_jlcpcb.csv').open('w', newline='') as fh:
        w = csv.DictWriter(fh, fieldnames=['Designator', 'Val', 'Package', 'Mid X', 'Mid Y', 'Rotation', 'Layer'])
        w.writeheader(); w.writerows(cpl)
    ext = sum(1 for (c, _, _) in bom if '(etendu)' in c)
    print('%-28s %3d CMS, %2d lignes de BOM (%d etendues), %d au verso' % (name, len(cpl), len(bom), ext, sum(1 for r in cpl if r['Layer'] == 'bottom')))


for name in [a for a in sys.argv[1:] if not a.startswith('--')]:
    export(name)
