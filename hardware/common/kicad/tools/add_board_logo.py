#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Pose un mot-symbole en sérigraphie, dans la police du site (Syne ExtraBold), converti en polygones.

    KPY=~/Applications/KiCad/KiCad.app/Contents/Frameworks/Python.framework/Versions/3.9/bin/python3
    $KPY hardware/common/kicad/tools/add_board_logo.py <carte>.kicad_pcb --text OpenPreamp \
        --center 108.5 85.5 --width 22 [--layer F.Silkscreen]

Pourquoi des polygones et pas un texte KiCad en police TrueType : un texte en police systeme n'est trace
que si la police est installee sur la machine qui exporte les gerbers ; un polygone est le meme partout.

La police est celle du titre de la webapp (`font-['Syne'] font-extrabold tracking-tight`,
webapp/frontend/src/components/TempNavbar.tsx), lue dans @fontsource/syne (woff, latin, 800). Le
`tracking-tight` de Tailwind vaut -0,025 em. Les courbes sont aplaties a 0,02 mm. Les contours sont
assembles par pair-impair (trous des « O », « e », « a », « p »).

Idempotent : l'ancien logo (groupe nomme « logo <texte> ») est retire avant la pose.
"""
import json
import os
import subprocess
import sys

try:                                    # le Python de KiCad n'a pas fontTools : les contours sont lus par le
    from fontTools.pens.basePen import BasePen      # python3 systeme (mode --outlines), la pose par pcbnew
    from fontTools.ttLib import TTFont
except ImportError:
    BasePen = object

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', '..', '..'))
FONT = os.path.join(ROOT, 'webapp', 'frontend', 'node_modules', '@fontsource', 'syne', 'files',
                    'syne-latin-800-normal.woff')
TRACKING_EM = -0.025
FLAT_MM = 0.02


class FlatPen(BasePen):
    """Contours aplatis en listes de points (unites de la police)."""

    def __init__(self, glyphset, steps):
        super().__init__(glyphset)
        self.contours, self.cur, self.steps = [], [], steps

    def _moveTo(self, p):
        self.cur = [p]

    def _lineTo(self, p):
        self.cur.append(p)

    def _curveToOne(self, p1, p2, p3):
        p0 = self.cur[-1]
        for i in range(1, self.steps + 1):
            t = i / self.steps
            u = 1 - t
            self.cur.append((u ** 3 * p0[0] + 3 * u * u * t * p1[0] + 3 * u * t * t * p2[0] + t ** 3 * p3[0],
                             u ** 3 * p0[1] + 3 * u * u * t * p1[1] + 3 * u * t * t * p2[1] + t ** 3 * p3[1]))

    def _qCurveToOne(self, p1, p2):
        p0 = self.cur[-1]
        for i in range(1, self.steps + 1):
            t = i / self.steps
            u = 1 - t
            self.cur.append((u * u * p0[0] + 2 * u * t * p1[0] + t * t * p2[0],
                             u * u * p0[1] + 2 * u * t * p1[1] + t * t * p2[1]))

    def _closePath(self):
        if len(self.cur) > 2:
            self.contours.append(self.cur)
        self.cur = []

    _endPath = _closePath


def outlines(text, steps):
    if BasePen is object:
        r = subprocess.run(['python3', os.path.abspath(__file__), '--outlines', text, str(steps)],
                           check=True, capture_output=True, text=True)
        d = json.loads(r.stdout)
        return d['contours'], d['upm']
    font = TTFont(FONT)
    gs, cmap, hmtx = font.getGlyphSet(), font.getBestCmap(), font['hmtx']
    upm = font['head'].unitsPerEm
    x, out = 0.0, []
    for ch in text:
        name = cmap[ord(ch)]
        pen = FlatPen(gs, steps)
        gs[name].draw(pen)
        out += [[(px + x, py) for px, py in c] for c in pen.contours]
        x += hmtx[name][0] + TRACKING_EM * upm
    return out, upm


def main():
    a = sys.argv
    if a[1] == '--outlines':
        c, upm = outlines(a[2], int(a[3]))
        print(json.dumps(dict(contours=c, upm=upm)))
        return
    import pcbnew
    path = a[1]
    text = a[a.index('--text') + 1]
    cx, cy = float(a[a.index('--center') + 1]), float(a[a.index('--center') + 2])
    width = float(a[a.index('--width') + 1])
    layer_name = a[a.index('--layer') + 1] if '--layer' in a else 'F.Silkscreen'
    board = pcbnew.LoadBoard(path)
    layer = board.GetLayerID(layer_name)

    contours, upm = outlines(text, 8)
    xs = [p[0] for c in contours for p in c]
    ys = [p[1] for c in contours for p in c]
    s = width / (max(xs) - min(xs))                                 # mm par unite de police
    mx, my = (max(xs) + min(xs)) / 2, (max(ys) + min(ys)) / 2
    steps = max(4, int(min(24, (upm * s) / FLAT_MM / 40)))
    contours, _ = outlines(text, steps)

    import pcbnew

    def to_board(p):            # y de la police vers le haut, y KiCad vers le bas
        return pcbnew.VECTOR2I(pcbnew.FromMM(cx + (p[0] - mx) * s), pcbnew.FromMM(cy - (p[1] - my) * s))

    def inside(pt, c):           # point dans polygone (rayon horizontal)
        x, y, n, ok = pt[0], pt[1], len(c), False
        for i in range(n):
            (x1, y1), (x2, y2) = c[i], c[(i + 1) % n]
            if (y1 > y) != (y2 > y) and x < x1 + (y - y1) * (x2 - x1) / (y2 - y1):
                ok = not ok
        return ok

    def polyset(cs):
        ps = pcbnew.SHAPE_POLY_SET()
        for c in cs:
            one = pcbnew.SHAPE_POLY_SET()
            one.NewOutline()
            for p in c:
                one.Append(to_board(p))
            ps.BooleanAdd(one)
        return ps

    # pair-impair : un contour contenu dans un nombre impair d'autres est un trou (« O », « e », « a », « p »)
    depth = [sum(inside(c[0], o) for o in contours if o is not c) for c in contours]
    poly = polyset([c for c, d in zip(contours, depth) if d % 2 == 0])
    poly.BooleanSubtract(polyset([c for c, d in zip(contours, depth) if d % 2 == 1]))
    poly.Fracture()

    gname = 'logo ' + text
    for g in list(board.Groups()):
        if g.GetName() == gname:
            for it in list(g.GetItems()):
                board.Remove(it)
            board.Remove(g)
    group = pcbnew.PCB_GROUP(board)
    group.SetName(gname)
    board.Add(group)
    for i in range(poly.OutlineCount()):
        sh = pcbnew.PCB_SHAPE(board, pcbnew.SHAPE_T_POLY)
        one = pcbnew.SHAPE_POLY_SET()
        one.AddOutline(poly.Outline(i))
        sh.SetPolyShape(one)
        sh.SetFilled(True)
        sh.SetWidth(0)
        sh.SetLayer(layer)
        board.Add(sh)
        group.AddItem(sh)
    board.Save(path)
    h = (max(ys) - min(ys)) * s
    print('%s : « %s » en Syne ExtraBold, %.2f x %.2f mm, centre (%.2f, %.2f), %d polygone(s), %s'
          % (os.path.basename(path), text, width, h, cx, cy, poly.OutlineCount(), layer_name))


if __name__ == '__main__':
    main()
