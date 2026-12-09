#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Fusionne les segments colineaires qui se chevauchent (meme net, meme couche, meme largeur).

    $KPY hardware/common/kicad/tools/cleanup_tracks.py carte.kicad_pcb [--dry-run]

Pourquoi : l'A* peut longer du cuivre deja pose du meme net (il n'est pas un obstacle) et
poser un second segment par-dessus le premier. Sans effet electrique, mais KiCad y voit des
pointes de cuivre (copper_sliver) la ou les deux traces divergent d'un pas de grille, et les
gerbers portent du cuivre en double. Vecu sur eq_block (+3V3). C'est le « nettoyage des
pistes » de KiCad, en ligne de commande.
"""
import math
import sys
import pcbnew
sys.path.insert(0, __file__.rsplit('/', 1)[0])
from board_edit import remove

P = [a for a in sys.argv[1:] if a.endswith('.kicad_pcb')][0]
DRY = '--dry-run' in sys.argv
mm, F = pcbnew.ToMM, pcbnew.FromMM
bd = pcbnew.LoadBoard(P)
segs = [t for t in bd.GetTracks() if not isinstance(t, pcbnew.PCB_VIA)]
merged = 0
changed = True
while changed:
    changed = False
    segs = [t for t in bd.GetTracks() if not isinstance(t, pcbnew.PCB_VIA)]
    for i, a in enumerate(segs):
        ax, ay, bx, by = mm(a.GetStart().x), mm(a.GetStart().y), mm(a.GetEnd().x), mm(a.GetEnd().y)
        L = math.hypot(bx - ax, by - ay)
        if L < 1e-6: remove(bd, a); merged += 1; changed = True; break
        ux, uy = (bx - ax) / L, (by - ay) / L
        for b in segs[i + 1:]:
            if b.GetNetCode() != a.GetNetCode() or b.GetLayer() != a.GetLayer() or b.GetWidth() != a.GetWidth(): continue
            cx, cy, dx, dy = mm(b.GetStart().x), mm(b.GetStart().y), mm(b.GetEnd().x), mm(b.GetEnd().y)
            # colineaire : les deux extremites de b a moins de 0,01 mm de la droite de a
            def off(x, y): return abs((x - ax) * uy - (y - ay) * ux)
            if off(cx, cy) > 0.01 or off(dx, dy) > 0.01: continue
            def proj(x, y): return (x - ax) * ux + (y - ay) * uy
            pa, pb, pc, pd = 0.0, L, proj(cx, cy), proj(dx, dy)
            lo, hi = min(pa, pb, pc, pd), max(pa, pb, pc, pd)
            if max(min(pc, pd), pa) <= min(max(pc, pd), pb) + 1e-6:      # chevauchement ou contact
                a.SetStart(pcbnew.VECTOR2I(F(ax + ux * lo), F(ay + uy * lo)))
                a.SetEnd(pcbnew.VECTOR2I(F(ax + ux * hi), F(ay + uy * hi)))
                remove(bd, b); merged += 1; changed = True; break
        if changed: break
# Decrochements d'un pas de grille (deux troncons <= 0,15 mm a angle droit, sommet de degre 2) :
# l'A* les laisse en contournant un obstacle d'une case, fix_corners les refuse (trop courts
# pour un chanfrein). On rabat les deux en une seule diagonale : meme cuivre, un coin droit de moins.
def key(v): return (round(mm(v.x), 4), round(mm(v.y), 4))
unjog = 0
changed = True
while changed:
    changed = False
    segs = [t for t in bd.GetTracks() if not isinstance(t, pcbnew.PCB_VIA)]
    ends = {}
    for t in segs:
        for v in (t.GetStart(), t.GetEnd()): ends.setdefault((key(v), t.GetLayer(), t.GetNetCode()), []).append(t)
    for (pt, layer, net), ts in ends.items():
        if len(ts) != 2: continue
        a, b = ts
        if any(math.dist(key(t.GetStart()), key(t.GetEnd())) > 0.15 for t in ts): continue
        oa = a.GetEnd() if key(a.GetStart()) == pt else a.GetStart()
        ob = b.GetEnd() if key(b.GetStart()) == pt else b.GetStart()
        ax, ay = key(oa)[0] - pt[0], key(oa)[1] - pt[1]; bx, by = key(ob)[0] - pt[0], key(ob)[1] - pt[1]
        if abs(ax * bx + ay * by) > 1e-6: continue          # pas a angle droit
        if a.GetWidth() != b.GetWidth(): continue
        a.SetStart(oa); a.SetEnd(ob); remove(bd, b); unjog += 1; merged += 1; changed = True; break
print('%s : %d segments fusionnes ou supprimes (dont %d decrochements rabattus)' % (P.rsplit('/', 1)[-1], merged, unjog))
if not DRY and merged:
    bd.Save(P)
