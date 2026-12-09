#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Placement d'une empreinte CMS au recto, au plus pres d'une cible, sans chevauchement.

    from place_free import Placer
    pl = Placer(board, extra_rects=[(x0, y0, x1, y1), ...], keep_circles=[(cx, cy, r), ...])
    x, y = pl.place(footprint, target_xy, angle_deg)      # pose l'empreinte et l'enregistre

Sert aux 100 nF de curseur (spec CEM 2026-09-30) : un par pot, a poser a cote de la broche 2
sur des cartes deja denses (baffle, oreilles, J1 traversant, light guide). La recherche est
une spirale de pas 0,25 mm autour de la cible ; un candidat est retenu si son courtyard
(a l'angle demande) ne touche ni le bord (marge 0,5), ni un courtyard existant du recto, ni
une pastille traversante (elles percent les deux faces), ni les rectangles et cercles
interdits passes par l'appelant (corps et oreilles du baffle, tete de vis du light guide).
Chaque empreinte posee devient un obstacle pour les suivantes.
"""
import math

import pcbnew

mm, FromMM = pcbnew.ToMM, pcbnew.FromMM


def _box(bb):
    return (mm(bb.GetLeft()), mm(bb.GetTop()), mm(bb.GetRight()), mm(bb.GetBottom()))


def _overlap(a, b, gap):
    return a[0] < b[2] + gap and b[0] < a[2] + gap and a[1] < b[3] + gap and b[1] < a[3] + gap


class Placer:
    def __init__(self, board, extra_rects=(), keep_circles=(), edge=0.5, gap=0.15):
        self.board = board
        self.gap = gap
        self.rects = list(extra_rects)
        self.circles = list(keep_circles)
        e = board.GetBoardEdgesBoundingBox()
        self.x0, self.y0, self.x1, self.y1 = mm(e.GetLeft()) + edge, mm(e.GetTop()) + edge, mm(e.GetRight()) - edge, mm(e.GetBottom()) - edge
        self.obstacles = []
        for f in board.GetFootprints():
            self.add_obstacle(f)

    def add_obstacle(self, f):
        cy = f.GetCourtyard(pcbnew.B_CrtYd if f.IsFlipped() else pcbnew.F_CrtYd)
        if not f.IsFlipped() and cy.OutlineCount():
            self.obstacles.append(_box(cy.BBox()))
        for p in f.Pads():
            if p.GetAttribute() in (pcbnew.PAD_ATTRIB_PTH, pcbnew.PAD_ATTRIB_NPTH) or not f.IsFlipped():
                self.obstacles.append(_box(p.GetBoundingBox()))

    def _fits(self, box):
        if box[0] < self.x0 or box[1] < self.y0 or box[2] > self.x1 or box[3] > self.y1:
            return False
        if any(_overlap(box, o, self.gap) for o in self.obstacles + self.rects):
            return False
        for cx, cy, r in self.circles:
            dx = max(box[0] - cx, 0, cx - box[2]); dy = max(box[1] - cy, 0, cy - box[3])
            if math.hypot(dx, dy) < r:
                return False
        return True

    def place(self, f, target, angle, max_radius=30.0):
        f.SetOrientationDegrees(angle)
        f.SetPosition(pcbnew.VECTOR2I(FromMM(target[0]), FromMM(target[1])))
        cy = f.GetCourtyard(pcbnew.F_CrtYd).BBox()
        hw, hh = mm(cy.GetWidth()) / 2, mm(cy.GetHeight()) / 2
        ox, oy = mm(cy.GetCenter().x) - target[0], mm(cy.GetCenter().y) - target[1]
        tx, ty = target
        for rad in [0.0] + [0.25 * k for k in range(1, int(max_radius / 0.25) + 1)]:
            for ang in (range(0, 360, 15) if rad else (0,)):
                x = tx + rad * math.cos(math.radians(ang)); y = ty + rad * math.sin(math.radians(ang))
                box = (x + ox - hw, y + oy - hh, x + ox + hw, y + oy + hh)
                if self._fits(box):
                    f.SetPosition(pcbnew.VECTOR2I(FromMM(x), FromMM(y)))
                    self.add_obstacle(f)
                    return (x, y)
        raise RuntimeError('aucune place pour %s pres de %s' % (f.GetReference(), target))
