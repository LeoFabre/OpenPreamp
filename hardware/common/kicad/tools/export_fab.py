#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Genere le dossier de fabrication d'une carte : gerbers, percages, placement, archive.

    python3 hardware/common/kicad/tools/export_fab.py [carte ...]

Sans argument, traite toutes les cartes du projet. Le nom d'une carte ou un chemin direct
vers un .kicad_pcb sont acceptes.

Les couches sont deduites de la carte : une 4 couches emporte In1.Cu et In2.Cu, une 2
couches non. Les demander en dur produisait des gerbers vides, que le fabricant facture
quand meme comme des couches.

Le dossier gerbers/ est VIDE de ses anciens fichiers de fabrication avant chaque export, et
l'archive verifiee couche par couche : le zip prenait tout ce qui trainait dans le dossier, et
les In1/In2 d'un export 4 couches anterieur (Moses et VU avant RGB-3) y sont restes, si bien que
JLCPCB lisait ces cartes 2 couches comme des 4 couches (constate le 2026-10-05).

Le fichier de placement (CPL) ne contient que la face reellement peuplee en CMS. Sur une
carte a assemblage simple face, demander les deux faces livre un fichier avec des lignes
fantomes que l'assembleur interprete comme des composants manquants.
"""
import os
import subprocess
import sys
import zipfile

CLI = os.path.expanduser('~/Applications/KiCad/KiCad.app/Contents/MacOS/kicad-cli')
ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..', '..', '..'))
PCBDIR = os.path.join(ROOT, 'hardware', 'main_module', 'pcb')


def couches(pcb):
    """Les couches de cuivre reellement presentes, plus les couches techniques."""
    txt = open(pcb, encoding='utf-8', errors='replace').read(400000)
    cu = ['F.Cu']
    for n in ('In1.Cu', 'In2.Cu', 'In3.Cu', 'In4.Cu'):
        if '"%s"' % n in txt or '(%s ' % n in txt:
            cu.append(n)
    cu.append('B.Cu')
    return cu + ['F.Paste', 'B.Paste', 'F.Silkscreen', 'B.Silkscreen',
                 'F.Mask', 'B.Mask', 'Edge.Cuts']


def face_cms(pcb):
    """front / back / both, selon ou se trouvent reellement les empreintes CMS."""
    sys.path.insert(0, '~/Applications/KiCad/KiCad.app/Contents/Frameworks/'
                       'Python.framework/Versions/3.9/lib/python3.9/site-packages')
    import pcbnew
    bd = pcbnew.LoadBoard(pcb)
    av = ar = False
    for fp in bd.GetFootprints():
        if fp.GetAttributes() & pcbnew.FP_SMD:
            if fp.IsFlipped():
                ar = True
            else:
                av = True
    return 'both' if (av and ar) else ('back' if ar else 'front')


def export(pcb):
    nom = os.path.basename(pcb)[:-len('.kicad_pcb')]
    out = os.path.join(os.path.dirname(pcb), 'gerbers')
    os.makedirs(out, exist_ok=True)
    for f in os.listdir(out):           # rien d'un export precedent ne doit finir dans l'archive
        if f.endswith(('.gbr', '.drl', '.gbrjob', '.zip')) or f == nom + '-cpl.csv':
            os.remove(os.path.join(out, f))
    ly = couches(pcb)
    # --check-zones : zones recalculees avant l'export. Un PCB enregistre sans remplissage (un via
    # deplace a la main, touche B oubliee) garderait sinon un cuivre perime : court-circuit dans les gerbers.
    subprocess.run([CLI, 'pcb', 'export', 'gerbers', '--layers', ','.join(ly), '--check-zones',
                    '--no-protel-ext', '-o', out, pcb], check=True, capture_output=True)
    subprocess.run([CLI, 'pcb', 'export', 'drill', '--format', 'excellon',
                    '--excellon-separate-th', '--generate-map', '--map-format', 'gerberx2',
                    '-o', out + os.sep, pcb], check=True, capture_output=True)
    cpl = os.path.join(out, nom + '-cpl.csv')
    subprocess.run([CLI, 'pcb', 'export', 'pos', '--format', 'csv', '--units', 'mm',
                    '--side', face_cms(pcb), '--use-drill-file-origin',
                    '-o', cpl, pcb], check=True, capture_output=True)
    zpath = os.path.join(out, nom + '-gerbers.zip')
    with zipfile.ZipFile(zpath, 'w', zipfile.ZIP_DEFLATED) as z:
        for f in sorted(os.listdir(out)):
            if f.endswith(('.gbr', '.drl', '.gbrjob')):
                z.write(os.path.join(out, f), f)
    with zipfile.ZipFile(zpath) as z:
        cu = sorted(n for n in z.namelist() if n.endswith('_Cu.gbr'))
    attendu = sorted('%s-%s.gbr' % (nom, c.replace('.', '_')) for c in ly if c.endswith('.Cu'))
    assert cu == attendu, '%s : couches cuivre de l\'archive %s, attendu %s' % (nom, cu, attendu)
    print('%-22s %2d couches, CMS %-5s -> %d fichiers' % (
        nom, len([c for c in ly if c.endswith('.Cu')]), face_cms(pcb),
        len(os.listdir(out))))


if __name__ == '__main__':
    args = [a for a in sys.argv[1:] if not a.startswith('--')]
    if not args:
        args = sorted(d for d in os.listdir(PCBDIR)
                      if os.path.exists(os.path.join(PCBDIR, d, d + '.kicad_pcb')))
    for a in args:
        export(a if a.endswith('.kicad_pcb')
               else os.path.join(PCBDIR, a, a + '.kicad_pcb'))
