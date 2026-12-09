#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Applique les corrections MECANIQUES de preparation a la fab, sur toutes les cartes.

    ~/Applications/KiCad/KiCad.app/Contents/Frameworks/Python.framework/Versions/3.9/bin/python3 \
        hardware/common/kicad/tools/fix_fab_ready.py [--dry-run] [carte ...]

Il ne touche QUE ce qui n'appelle aucun jugement. Il ne route rien, ne deplace rien, ne
choisit aucune reference. Sauvegarde dans `<carte>-backups/` avant toute ecriture.

  1. Percages hors BOM. Un trou de fixation ou de light guide n'est pas une piece : sans
     exclude_from_bom il sort dans la BOM comme un composant a poser. L'attribut ne
     s'herite pas toujours de l'empreinte de bibliotheque -- constate sur LG1 de
     fx_returns_rgb, qui n'avait herite que exclude_from_pos_files.

  2. Remplissage perime. Un plan pas re-rempli depuis la derniere modification fait rendre
     au DRC des violations fantomes -- des dizaines, vu deux fois sur ce projet. Le fichier
     enregistre ment alors sur son propre cuivre.

Ce qu'il NE fait PAS, parce que ca demande une decision : router, choisir une reference
LCSC, poser des fiduciaires, rendre la serigraphie visible, ecrire un README.
"""
import os
import shutil
import sys
import time

import pcbnew

mm = pcbnew.ToMM
ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..', '..', '..'))
PCBDIR = os.path.join(ROOT, 'hardware', 'main_module', 'pcb')
BOARDS = ['moses_band_rgb', 'vu_strip_rgb', 'input_strip_rgb', 'fx_returns_rgb',
          'eq_block', 'eq_block_2band', 'ctrl_motherboard_smd_reordered']
DRY = '--dry-run' in sys.argv

# Valeur normalisee du percage de light guide : "M2 baffle" est un reste des vis de baffle
# et decrit autre chose que ce que le trou porte.
LG_VALUE = 'light guide M2 - percage seul'


def zone_area(bd):
    tot = 0.0
    for z in bd.Zones():
        if not z.GetNetname():
            continue
        poly = z.GetFilledPolysList(z.GetLayer())
        for i in range(poly.OutlineCount()):
            o = poly.Outline(i)
            pts = [(mm(o.CPoint(k).x), mm(o.CPoint(k).y)) for k in range(o.PointCount())]
            tot += abs(sum(pts[k][0]*pts[(k+1) % len(pts)][1] - pts[(k+1) % len(pts)][0]*pts[k][1]
                           for k in range(len(pts)))) / 2
    return tot


for name in ([a for a in sys.argv[1:] if not a.startswith('--')] or BOARDS):
    path = os.path.join(PCBDIR, name, name + '.kicad_pcb')
    if not os.path.exists(path):
        print('%-22s absente' % name); continue
    bd = pcbnew.LoadBoard(path)
    todo = []
    for f in bd.GetFootprints():
        lib = str(f.GetFPID().GetLibItemName())
        if 'Hole' not in lib:
            continue
        if not f.IsExcludedFromBOM():
            todo.append(('bom', f.GetReference()))
        if not f.IsExcludedFromPosFiles():
            todo.append(('cpl', f.GetReference()))
        if f.GetReference().startswith('LG') and f.GetValue() != LG_VALUE:
            todo.append(('valeur', f.GetReference()))
    before = zone_area(bd)
    pcbnew.ZONE_FILLER(bd).Fill(bd.Zones())
    after = zone_area(bd)
    stale = abs(after - before) > 0.5
    if not todo and not stale:
        print('%-22s rien a faire' % name); continue
    msg = ', '.join('%s hors %s' % (r, k) if k in ('bom', 'cpl') else '%s valeur' % r
                    for k, r in todo)
    if stale:
        msg = (msg + ' | ' if msg else '') + 'remplissage rafraichi (%+.1f mm2)' % (after - before)
    print('%-22s %s' % (name, msg))
    if DRY:
        continue
    shutil.copy(path, os.path.join(PCBDIR, name, name + '-backups',
                                   '%s-%s-avant-fix-fab.kicad_pcb'
                                   % (name, time.strftime('%Y-%m-%d_%H%M%S'))))
    for f in bd.GetFootprints():
        if 'Hole' not in str(f.GetFPID().GetLibItemName()):
            continue
        f.SetExcludedFromBOM(True)
        f.SetExcludedFromPosFiles(True)
        if f.GetReference().startswith('LG'):
            f.SetValue(LG_VALUE)
    bd.Save(path)
