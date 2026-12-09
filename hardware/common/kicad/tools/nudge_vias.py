#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Deplace un via et les extremites de pistes qui y aboutissent (retouche locale apres routage).

    python3(KiCad) nudge_vias.py carte.kicad_pcb X,Y,DX,DY [X,Y,DX,DY ...]

Cas d'usage : un via pose a 0,6 mm du bord par le routeur (marge du routeur < isolation au
contour du projet, 0,5 mm) -- on le rentre de quelques dixiemes sans rerouter.
"""
import sys
import pcbnew
mm, FromMM = pcbnew.ToMM, pcbnew.FromMM
path = sys.argv[1]
bd = pcbnew.LoadBoard(path)
for spec in sys.argv[2:]:
    x, y, dx, dy = (float(v) for v in spec.split(','))
    old = pcbnew.VECTOR2I(FromMM(x), FromMM(y)); new = pcbnew.VECTOR2I(FromMM(x + dx), FromMM(y + dy))
    moved = 0
    for t in bd.GetTracks():
        if isinstance(t, pcbnew.PCB_VIA):
            if (t.GetPosition() - old).EuclideanNorm() < FromMM(0.01): t.SetPosition(new); moved += 1
        else:
            if (t.GetStart() - old).EuclideanNorm() < FromMM(0.01): t.SetStart(new); moved += 1
            if (t.GetEnd() - old).EuclideanNorm() < FromMM(0.01): t.SetEnd(new); moved += 1
    print('%s : %d element(s) deplace(s)' % (spec, moved))
# un deplacement peut reduire un troncon a un point (jog de 0,1 mm rabattu en diagonale) : on l'enleve
zero = [t for t in bd.GetTracks() if not isinstance(t, pcbnew.PCB_VIA) and (t.GetStart() - t.GetEnd()).EuclideanNorm() < FromMM(0.001)]
for t in zero: bd.Remove(t)
if zero: print('%d troncon(s) de longueur nulle retire(s)' % len(zero))
bd.Save(path)
