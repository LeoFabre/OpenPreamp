#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Rassemble ce qu'il faut envoyer a JLCPCB, carte par carte, pour un devis ou une commande manuelle.

    ~/Applications/KiCad/KiCad.app/Contents/Frameworks/Python.framework/Versions/3.9/bin/python3 \
        hardware/common/kicad/tools/prepare_jlcpcb_order.py

Regenere les gerbers (export_fab.py), la BOM et le placement JLCPCB (export_jlcpcb.py), puis copie dans
hardware/main_module/pcb/commande_jlcpcb/<NN>_<carte>/ exactement les fichiers a televerser : le zip gerbers,
et pour les cartes assemblees bom_jlcpcb.csv et cpl_jlcpcb.csv. Le dossier est ignore par git (il se
regenere) ; les reglages et la verification de l'apercu sont dans COMMANDE_JLCPCB.md.

Le <carte>-cpl.csv que kicad-cli ecrit dans gerbers/ n'est PAS le fichier a envoyer : il n'a ni les
colonnes JLCPCB ni la correction de rotation par boitier.
"""
import os
import shutil
import subprocess
import sys
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, '..', '..', '..', '..'))
PCBDIR = os.path.join(ROOT, 'hardware', 'main_module', 'pcb')
OUT = os.path.join(PCBDIR, 'commande_jlcpcb')

# (carte, couches, assemblee chez JLCPCB ?)
BOARDS = [
    ('ctrl_motherboard_smd_reordered', 4, True),
    ('moses_band_rgb', 2, True),
    ('vu_strip_rgb', 2, True),
    ('input_strip_rgb', 2, False),     # nues depuis le 2026-10-05 : soudees a la main (D1 a l'air chaud)
    ('fx_returns_rgb', 2, False),
    ('eq_block', 2, False),
    ('eq_block_2band', 2, False),
]


def main():
    names = [b[0] for b in BOARDS]
    subprocess.run([sys.executable, os.path.join(HERE, 'export_fab.py')] + names, check=True)
    subprocess.run([sys.executable, os.path.join(HERE, 'export_jlcpcb.py')] + [b[0] for b in BOARDS if b[2]], check=True)
    if os.path.isdir(OUT):
        shutil.rmtree(OUT)
    for i, (name, layers, assembled) in enumerate(BOARDS, 1):
        d = os.path.join(OUT, '%02d_%s' % (i, name))
        os.makedirs(d)
        z = os.path.join(PCBDIR, name, 'gerbers', name + '-gerbers.zip')
        with zipfile.ZipFile(z) as zf:
            cu = [n for n in zf.namelist() if n.endswith('_Cu.gbr')]
        assert len(cu) == layers, '%s : %d couches cuivre dans le zip, %d attendues' % (name, len(cu), layers)
        shutil.copy(z, d)
        if assembled:
            for f in ('bom_jlcpcb.csv', 'cpl_jlcpcb.csv'):
                shutil.copy(os.path.join(PCBDIR, name, f), d)
        print('%-36s %d couches  %s' % (os.path.basename(d), layers, 'zip + BOM + CPL' if assembled else 'zip seul (PCB nu)'))
    print('->', OUT)


if __name__ == '__main__':
    main()
