#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Chanfreine a la main un coin droit precis que fix_corners a refuse (retouche locale, apres DRC).

    python3(KiCad) chamfer_at.py carte.kicad_pcb X,Y,D [X,Y,D ...]

X,Y = sommet (mm), D = longueur retiree sur chaque bras. Le DRC doit etre relance ensuite.
"""
import math
import sys
import pcbnew
mm, FromMM = pcbnew.ToMM, pcbnew.FromMM
path = sys.argv[1]
bd = pcbnew.LoadBoard(path)
for spec in sys.argv[2:]:
    x, y, d = (float(v) for v in spec.split(','))
    pt = pcbnew.VECTOR2I(FromMM(x), FromMM(y))
    hits = []
    for t in bd.GetTracks():
        if isinstance(t, pcbnew.PCB_VIA): continue
        if (t.GetStart() - pt).EuclideanNorm() < FromMM(0.01): hits.append((t, True))
        elif (t.GetEnd() - pt).EuclideanNorm() < FromMM(0.01): hits.append((t, False))
    if len(hits) != 2:
        print('%s : %d troncon(s) au sommet, attendu 2' % (spec, len(hits))); continue
    new = []
    for t, at_start in hits:
        other = t.GetEnd() if at_start else t.GetStart()
        L = (other - pt).EuclideanNorm()
        k = FromMM(d) / L
        moved = pcbnew.VECTOR2I(int(pt.x + (other.x - pt.x) * k), int(pt.y + (other.y - pt.y) * k))
        if at_start: t.SetStart(moved)
        else: t.SetEnd(moved)
        new.append(moved)
    t0 = hits[0][0]
    s = pcbnew.PCB_TRACK(bd); s.SetStart(new[0]); s.SetEnd(new[1]); s.SetWidth(t0.GetWidth()); s.SetLayer(t0.GetLayer()); s.SetNet(t0.GetNet()); bd.Add(s)
    print('%s : chanfreine (%.2f mm)' % (spec, mm((new[0] - new[1]).EuclideanNorm())))
bd.Save(path)
