#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Génère le guide d'assemblage interactif (dist/index.html + dist/img/).

    python3 build_guide.py            # vues 2D toujours régénérées, rendus 3D gardés s'ils existent
    python3 build_guide.py --render   # refait aussi les rendus 3D (kicad-cli, ≈ 2 min)

Besoin : KiCad 10 (son Python pour les vues 2D, kicad-cli pour la 3D) et Pillow côté Python système.
Les repères surlignés par chaque étape (steps.py) sont vérifiés contre les empreintes des .kicad_pcb :
un repère inconnu arrête la génération.
"""
import glob
import re
import unicodedata
import json
import os
import subprocess
import sys

from PIL import Image

import bench
import steps

HERE = os.path.dirname(os.path.abspath(__file__))
PCB = os.path.join(HERE, '..', 'pcb')
BUILD = os.path.join(HERE, 'build')
DIST = os.path.join(HERE, 'dist')
KICAD = os.path.expanduser('~/Applications/KiCad/KiCad.app/Contents')
KPY = glob.glob(KICAD + '/Frameworks/Python.framework/Versions/*/bin/python3')[0]
KCLI = KICAD + '/MacOS/kicad-cli'

NAMES = {
    'ctrl_motherboard_smd_reordered': 'Carte mère',
    'moses_band_rgb': 'Moses',
    'vu_strip_rgb': 'VU (Master / Booth)',
    'input_strip_rgb': 'Input',
    'fx_returns_rgb': 'FX return',
    'eq_block': 'EQ 3 bandes',
    'eq_block_2band': 'EQ 2 bandes',
}


def slug(text):
    t = unicodedata.normalize('NFKD', text).encode('ascii', 'ignore').decode().lower()
    return re.sub(r'[^a-z0-9]+', '-', t).strip('-')


def n_cards(qty):
    m = re.match(r'×(\d+)', qty or '')
    return int(m.group(1)) if m else 1


def ref_count(refs):
    """'C1–C8' -> 8, 'J3, J4, J26–J30' -> 7, '6 nappes' -> 6, '' -> 1."""
    m = re.match(r'(\d+)\s', refs)
    if m:
        return int(m.group(1)), False
    n = 0
    for part in filter(None, (p.strip() for p in refs.split(','))):
        r = re.match(r'[A-Z]+(\d+)[–-][A-Z]*(\d+)$', part)
        n += int(r.group(2)) - int(r.group(1)) + 1 if r else 1
    return max(n, 1), True


def needs(s):
    """Liste « Besoin » d'une étape : les pièces avec leur quantité, puis l'outillage."""
    out = []
    for p in s.get('parts', []):
        if len(p) > 3:
            qty = p[3]
        else:
            n, per_card = ref_count(p[0])
            qty = str(n * n_cards(s.get('qty')) if per_card else n)
        out.append(dict(kind='part', label=p[1], ref=p[2], refs=p[0], qty=qty))
    for t in s.get('tools', steps.TOOLS[s['kind']]):
        out.append(dict(kind='tool', label=t))
    return out


def render_3d(board, side, force):
    """Rendu kicad-cli fond transparent, recadré sur la carte, en WebP."""
    out = os.path.join(DIST, 'img', f'{board}_{side}.webp')
    if os.path.exists(out) and not force:
        return
    png = os.path.join(BUILD, f'{board}_{side}.png')
    subprocess.run([KCLI, 'pcb', 'render', '--side', 'top' if side == 'F' else 'bottom', '--quality', 'high',
                    '--background', 'transparent', '-w', '2400', '-h', '1600', '-o', png,
                    os.path.join(PCB, board, board + '.kicad_pcb')], check=True, capture_output=True)
    im = Image.open(png)
    im = im.crop(im.getchannel('A').getbbox())
    im.thumbnail((1800, 1800))
    im.save(out, 'WEBP', quality=82)


def main():
    force = '--render' in sys.argv
    os.makedirs(os.path.join(DIST, 'img'), exist_ok=True)
    os.makedirs(BUILD, exist_ok=True)
    subprocess.run([KPY, os.path.join(HERE, 'export_boards.py'), BUILD], check=True, capture_output=True)
    with open(os.path.join(BUILD, 'boards.json')) as fh:
        boards = json.load(fh)

    errors = []
    for i, s in enumerate(steps.STEPS):
        if s.get('board'):
            known = {f['ref'] for f in boards[s['board']]['fps']}
            errors += [f"étape {i + 1} « {s['title']} » : {r} absent de {s['board']}"
                       for r in s.get('refs', []) if r not in known]
        if s.get('script') and not os.path.exists(os.path.join(HERE, 'scripts', s['script'])):
            errors.append(f"étape {i + 1} : script {s['script']} introuvable")
    if errors:
        sys.exit('\n'.join(errors))

    used = {s['board'] for s in steps.STEPS if s.get('board')}
    svg, bdata = {}, {}
    for b in sorted(used):
        for side in ('F', 'B'):
            with open(os.path.join(BUILD, f'{b}_{side}.svg')) as fh:
                svg[f'{b}_{side}'] = fh.read()
            render_3d(b, side, force)
        bdata[b] = dict(name=NAMES[b], edge=boards[b]['edge'],
                        fps=[dict(ref=f['ref'], side=f['side'], tht=f['tht'], bb=f['bb']) for f in boards[b]['fps']])

    ids = set()
    for s in steps.STEPS:
        s['id'] = slug(s['title'])
        assert s['id'] not in ids, s['id']
        ids.add(s['id'])
        s['need'] = needs(s)
    bench.write_svgs(os.path.join(HERE, 'figures'))
    figs = {}
    for s in steps.STEPS:
        if s.get('figure'):
            with open(os.path.join(HERE, 'figures', s['figure'])) as fh:
                figs[s['figure']] = fh.read()
    data = dict(phases=steps.PHASES, steps=steps.STEPS, boards=bdata, svg=svg, figs=figs, mpremote=steps.MPREMOTE)
    scripts = {}
    for p in sorted(glob.glob(os.path.join(HERE, 'scripts', '*.py'))):
        with open(p) as fh:
            scripts[os.path.basename(p)] = fh.read()
    with open(os.path.join(HERE, 'template.html')) as fh:
        page = fh.read()
    page = (page.replace('__DATA__', json.dumps(data, ensure_ascii=False).replace('</', '<\\/'))
                .replace('__SCRIPTS__', json.dumps(scripts, ensure_ascii=False).replace('</', '<\\/')))
    # artifact.html : le fragment que la publication claude.ai enveloppe elle-même ;
    # index.html : la même page en document complet, à ouvrir directement dans un navigateur.
    with open(os.path.join(DIST, 'artifact.html'), 'w') as fh:
        fh.write(page)
    with open(os.path.join(DIST, 'index.html'), 'w') as fh:
        fh.write('<!doctype html>\n<html lang="fr"><head><meta charset="utf-8">'
                 '<meta name="viewport" content="width=device-width, initial-scale=1, viewport-fit=cover">'
                 '<style>body{margin:0}[hidden]{display:none!important}</style></head><body>\n'
                 + page + '\n</body></html>\n')
    print(f'{len(steps.STEPS)} étapes, {len(used)} cartes -> {DIST}')


if __name__ == '__main__':
    main()
