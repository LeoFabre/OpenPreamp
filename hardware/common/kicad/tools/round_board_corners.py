#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Arrondit les coins des cartes filles, coin par coin, au plus grand rayon que la carte permet.

    ~/Applications/KiCad/KiCad.app/Contents/Frameworks/Python.framework/Versions/3.9/bin/python3 \
        hardware/common/kicad/tools/round_board_corners.py [--dry] [carte ...]

Pourquoi : des coins vifs piquent la main au montage et s'ecornent dans les cartons ; la carte mere
a deja des coins de 5 mm. Leo, 2026-10-16 : « arrondir les coins quand il n'y a pas un composant
dessus ».

Pour chaque coin d'un contour rectangulaire (4 segments sur Edge.Cuts), on essaie RAYONS du plus
grand au plus petit, et on garde le premier qui ne mord sur rien : la matiere retiree (le carre du
coin moins le quart de disque) doit rester a distance
  - de CUIVRE_EDGE des pastilles, pistes et vias (la garde cuivre / bord des regles de carte) ;
  - de l'encombrement (courtyard) des empreintes ;
  - de SILK_EDGE de la serigraphie (empreintes et textes de carte, dont le branding).
Test sur les boites englobantes, donc conservateur. Un coin ou meme RAYONS[-1] ne passe pas reste
vif. Les plans de cuivre sont re-remplis apres. Un contour deja arrondi n'est pas touche (relancer
l'outil ne fait rien). Verifier ensuite au DRC (check_fab_ready.py) et re-exporter (export_fab.py).
"""
import math
import os
import sys

import pcbnew

from board_edit import remove as brd_remove

HERE = os.path.dirname(os.path.abspath(__file__))
PCB = os.path.abspath(os.path.join(HERE, '..', '..', '..', 'main_module', 'pcb'))
BOARDS = ['moses_band_rgb', 'vu_strip_rgb', 'input_strip_rgb', 'fx_returns_rgb', 'eq_block', 'eq_block_2band']
RAYONS = [5.0, 4.0, 3.0, 2.5, 2.0, 1.5, 1.0]
CUIVRE_EDGE = 0.5       # garde cuivre / bord (design settings des cartes : 0,5 mm)
SILK_EDGE = 0.15
MM = pcbnew.FromMM


def to_mm(v):
    return pcbnew.ToMM(v)


def obstacles(bd):
    """[(x0, y0, x1, y1, marge)] en mm : tout ce que l'arrondi ne doit pas approcher."""
    out = []

    def box(b, m):
        out.append((to_mm(b.GetLeft()), to_mm(b.GetTop()), to_mm(b.GetRight()), to_mm(b.GetBottom()), m))

    for fp in bd.GetFootprints():
        for pad in fp.Pads():
            box(pad.GetBoundingBox(), CUIVRE_EDGE)
        for side in (pcbnew.F_CrtYd, pcbnew.B_CrtYd):
            cy = fp.GetCourtyard(side)
            if cy.OutlineCount():
                box(cy.BBox(), 0.0)
        for it in list(fp.GraphicalItems()) + [fp.Reference(), fp.Value()]:
            if it.GetLayer() in (pcbnew.F_SilkS, pcbnew.B_SilkS):
                box(it.GetBoundingBox(), SILK_EDGE)
    for t in bd.GetTracks():
        box(t.GetBoundingBox(), CUIVRE_EDGE)
    for d in bd.GetDrawings():
        if d.GetLayer() in (pcbnew.F_SilkS, pcbnew.B_SilkS):
            box(d.GetBoundingBox(), SILK_EDGE)
        elif d.GetLayer() in (pcbnew.F_Cu, pcbnew.B_Cu):
            box(d.GetBoundingBox(), CUIVRE_EDGE)
    return out


def bites(corner, sx, sy, r, obs):
    """La matiere retiree au coin `corner` (sx, sy : vers l'interieur) touche-t-elle un obstacle ?
    Region retiree = carre [corner, corner + r] prive du disque de rayon r centre en corner + (r, r)."""
    cx, cy = corner
    ax, ay = cx + sx * r, cy + sy * r                  # centre de l'arc
    qx0, qx1 = sorted((cx, ax))
    qy0, qy1 = sorted((cy, ay))
    for x0, y0, x1, y1, m in obs:
        x0, y0, x1, y1 = x0 - m, y0 - m, x1 + m, y1 + m
        ix0, ix1, iy0, iy1 = max(x0, qx0), min(x1, qx1), max(y0, qy0), min(y1, qy1)
        if ix0 > ix1 or iy0 > iy1:
            continue
        # le point de la boite (coupee au carre) le plus loin du centre de l'arc
        far = max(math.hypot(px - ax, py - ay) for px in (ix0, ix1) for py in (iy0, iy1))
        if far > r - 1e-6:
            return True
    return False


def round_board(name, dry):
    path = os.path.join(PCB, name, name + '.kicad_pcb')
    bd = pcbnew.LoadBoard(path)
    edges = [d for d in bd.GetDrawings() if d.GetLayer() == pcbnew.Edge_Cuts]
    if len(edges) != 4 or any(e.GetShape() != pcbnew.SHAPE_T_SEGMENT for e in edges):
        print('%-16s contour non rectangulaire ou deja arrondi : rien a faire' % name)
        return
    # les extremites des segments, PAS GetBoardEdgesBoundingBox() : celle-ci compte l'epaisseur du trait, et
    # la premiere version agrandissait chaque carte de 0,1 mm (attrape par check_strip_rgb / check_eq_*)
    xs = [to_mm(v) for e in edges for v in (e.GetStart().x, e.GetEnd().x)]
    ys = [to_mm(v) for e in edges for v in (e.GetStart().y, e.GetEnd().y)]
    L, T, R, B = min(xs), min(ys), max(xs), max(ys)
    w = edges[0].GetWidth()
    obs = obstacles(bd)
    corners = {'haut-gauche': ((L, T), 1, 1), 'haut-droit': ((R, T), -1, 1),
               'bas-droit': ((R, B), -1, -1), 'bas-gauche': ((L, B), 1, -1)}
    radii = {}
    for k, (c, sx, sy) in corners.items():
        cap = min(R - L, B - T) / 2 - 0.5
        radii[k] = next((r for r in RAYONS if r <= cap and not bites(c, sx, sy, r, obs)), 0.0)
    print('%-16s %s' % (name, '  '.join('%s %s' % (k, ('%.1f mm' % r) if r else 'vif') for k, r in radii.items())))
    if dry:
        return
    for e in edges:
        brd_remove(bd, e)

    def pt(x, y):
        return pcbnew.VECTOR2I(MM(x), MM(y))

    def seg(a, b):
        s = pcbnew.PCB_SHAPE(bd, pcbnew.SHAPE_T_SEGMENT)
        s.SetLayer(pcbnew.Edge_Cuts)
        s.SetWidth(w)
        s.SetStart(pt(*a))
        s.SetEnd(pt(*b))
        bd.Add(s)

    def arc(c, sx, sy, r):
        cx, cy = c
        a = pcbnew.PCB_SHAPE(bd, pcbnew.SHAPE_T_ARC)
        a.SetLayer(pcbnew.Edge_Cuts)
        a.SetWidth(w)
        k = 1 - 1 / math.sqrt(2)
        a.SetArcGeometry(pt(cx + sx * r, cy), pt(cx + sx * r * k, cy + sy * r * k), pt(cx, cy + sy * r))
        bd.Add(a)

    rtl, rtr, rbr, rbl = (radii[k] for k in ('haut-gauche', 'haut-droit', 'bas-droit', 'bas-gauche'))
    seg((L + rtl, T), (R - rtr, T))
    seg((R, T + rtr), (R, B - rbr))
    seg((R - rbr, B), (L + rbl, B))
    seg((L, B - rbl), (L, T + rtl))
    for k, (c, sx, sy) in corners.items():
        if radii[k]:
            arc(c, sx, sy, radii[k])
    pcbnew.ZONE_FILLER(bd).Fill(bd.Zones())
    bd.Save(path)


def main():
    dry = '--dry' in sys.argv
    names = [a for a in sys.argv[1:] if not a.startswith('--')] or BOARDS
    for n in names:
        round_board(n, dry)


if __name__ == '__main__':
    main()
