#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Copie des empreintes HORS SCHEMA (fiduciaires, percage de light guide) d'une carte a une autre.

    $KPY hardware/common/kicad/tools/copy_footprints.py source.kicad_pcb cible.kicad_pcb REF [REF ...]

Sert quand une carte est REGENEREE par son generateur (gen_*_rgb.py --pcb) : les
fiduciaires et le trou de light guide ont ete poses a la main apres generation, ils sont
board_only / hors BOM et n'ont pas de symbole, donc le generateur ne les connait pas.
On les recopie depuis la revision precedente, position, angle, face et attributs compris.
Une reference deja presente sur la cible est ignoree.
"""
import sys
import pcbnew

src, dst, refs = sys.argv[1], sys.argv[2], sys.argv[3:]
a = pcbnew.LoadBoard(src); b = pcbnew.LoadBoard(dst)
have = {f.GetReference() for f in b.GetFootprints()}
done = []
for f in a.GetFootprints():
    if f.GetReference() in refs and f.GetReference() not in have:
        c = pcbnew.Cast_to_FOOTPRINT(f.Duplicate(False))
        c.SetBoardOnly(True)          # hors schema par definition : la parite l'ignore
        b.Add(c)
        done.append('%s@(%.2f, %.2f)%s' % (c.GetReference(), pcbnew.ToMM(c.GetPosition().x),
                                          pcbnew.ToMM(c.GetPosition().y), ' verso' if c.IsFlipped() else ''))
# Re-remplir : un percage ajoute apres le remplissage laisserait le plan a 0 mm du trou.
pcbnew.ZONE_FILLER(b).Fill(b.Zones())
b.Save(dst)
print('copie vers', dst, ':', ', '.join(done) or 'rien')
