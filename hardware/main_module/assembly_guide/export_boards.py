#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Vues 2D des cartes pour le guide d'assemblage — à lancer avec le Python de KiCad.

Pour chaque carte et chaque face : un SVG en millimètres (carte, pistes, pastilles, perçages,
sérigraphie) et la boîte de chaque empreinte, de quoi surligner les composants d'une étape.
La face arrière est déjà retournée (vue de dessous), pour que le SVG ressemble à la carte posée
à l'envers sur l'établi.

    <python KiCad> export_boards.py <dossier_de_sortie>
"""
import json
import os
import sys

import pcbnew

PCB_ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'pcb')
BOARDS = ['ctrl_motherboard_smd_reordered', 'moses_band_rgb', 'vu_strip_rgb', 'input_strip_rgb',
          'fx_returns_rgb', 'eq_block', 'eq_block_2band']
MARGIN = 2.0
ERR = 5000  # tolérance de polygonisation, nm


def mm(v):
    return v / 1e6


def poly_paths(polyset, fx):
    """SHAPE_POLY_SET -> chaîne de sous-chemins SVG (contours + trous, règle evenodd)."""
    out = []
    for i in range(polyset.OutlineCount()):
        rings = [polyset.Outline(i)] + [polyset.Hole(i, h) for h in range(polyset.HoleCount(i))]
        for r in rings:
            n = r.PointCount()
            if n < 2:
                continue
            pts = [r.CPoint(k) for k in range(n)]
            out.append('M' + ' '.join(f'{fx(mm(p.x)):.2f} {mm(p.y):.2f}' for p in pts) + 'Z')
    return ''.join(out)


def item_poly(item, layer):
    ps = pcbnew.SHAPE_POLY_SET()
    if item.GetClass() in ('PCB_TEXT', 'PCB_FIELD'):
        item.TransformTextToPolySet(ps, 0, ERR, pcbnew.ERROR_INSIDE)  # les traits, pas la boîte du texte
    else:
        item.TransformShapeToPolygon(ps, layer, 0, ERR, pcbnew.ERROR_INSIDE)
    return ps


def export(name, outdir):
    b = pcbnew.LoadBoard(os.path.join(PCB_ROOT, name, name + '.kicad_pcb'))
    e = b.GetBoardEdgesBoundingBox()
    x0, y0, x1, y1 = mm(e.GetLeft()), mm(e.GetTop()), mm(e.GetRight()), mm(e.GetBottom())
    outline = pcbnew.SHAPE_POLY_SET()
    b.GetBoardPolygonOutlines(outline, True)
    fps = []
    for side in ('F', 'B'):
        cu, silk = (pcbnew.F_Cu, pcbnew.F_SilkS) if side == 'F' else (pcbnew.B_Cu, pcbnew.B_SilkS)
        fx = (lambda x: x) if side == 'F' else (lambda x: x0 + x1 - x)
        tracks, pads, holes, silks = [], [], [], []
        for t in b.GetTracks():
            if t.GetLayer() == cu and t.GetClass() in ('PCB_TRACK', 'PCB_ARC'):
                s, en = t.GetStart(), t.GetEnd()
                tracks.append(f'<line x1="{fx(mm(s.x)):.2f}" y1="{mm(s.y):.2f}" x2="{fx(mm(en.x)):.2f}" '
                              f'y2="{mm(en.y):.2f}" stroke-width="{mm(t.GetWidth()):.2f}"/>')
        for d in b.GetDrawings():
            if d.GetLayer() == silk:
                silks.append(poly_paths(item_poly(d, silk), fx))
        for f in b.GetFootprints():
            for p in f.Pads():
                if p.IsOnLayer(cu):
                    pads.append(poly_paths(item_poly(p, cu), fx))
                if p.GetDrillSize().x > 0:
                    c = p.GetPosition()
                    dx, dy = mm(p.GetDrillSize().x) / 2, mm(p.GetDrillSize().y) / 2
                    holes.append(f'<ellipse cx="{fx(mm(c.x)):.2f}" cy="{mm(c.y):.2f}" rx="{dx:.2f}" ry="{dy:.2f}"/>')
            items = list(f.GraphicalItems()) + [f.Reference()]
            for g in items:
                if g.GetLayer() == silk and (not hasattr(g, 'IsVisible') or g.IsVisible()):
                    silks.append(poly_paths(item_poly(g, silk), fx))
        vb = f'{x0 - MARGIN:.2f} {y0 - MARGIN:.2f} {x1 - x0 + 2 * MARGIN:.2f} {y1 - y0 + 2 * MARGIN:.2f}'
        svg = (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="{vb}" class="pcb">'
               f'<path class="board" fill-rule="evenodd" d="{poly_paths(outline, fx)}"/>'
               f'<g class="tracks">{"".join(tracks)}</g>'
               f'<path class="pads" fill-rule="evenodd" d="{"".join(pads)}"/>'
               f'<g class="holes">{"".join(holes)}</g>'
               f'<path class="silk" fill-rule="evenodd" d="{"".join(silks)}"/>'
               f'<g class="hl"></g></svg>')
        with open(os.path.join(outdir, f'{name}_{side}.svg'), 'w') as fh:
            fh.write(svg)
    for f in b.GetFootprints():
        bb = f.GetBoundingBox(False)
        a = f.GetAttributes()
        fps.append(dict(ref=f.GetReference(), val=f.GetValue(), side='B' if f.IsFlipped() else 'F',
                        tht=bool(a & pcbnew.FP_THROUGH_HOLE), dnp=f.IsDNP(),
                        bb=[round(mm(bb.GetLeft()), 2), round(mm(bb.GetTop()), 2),
                            round(mm(bb.GetRight()), 2), round(mm(bb.GetBottom()), 2)]))
    return dict(edge=[x0, y0, x1, y1], fps=fps)


def main():
    outdir = sys.argv[1]
    os.makedirs(outdir, exist_ok=True)
    data = {n: export(n, outdir) for n in BOARDS}
    with open(os.path.join(outdir, 'boards.json'), 'w') as fh:
        json.dump(data, fh)


if __name__ == '__main__':
    main()
