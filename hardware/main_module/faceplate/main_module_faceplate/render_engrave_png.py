#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Apercu de la facade telle que fabriquee : decoupe + marquage laser, depuis le DXF envoye a JLC.

    python3 hardware/main_module/faceplate/main_module_faceplate/render_engrave_png.py [--out DIR]

Lit main_module_faceplate_engrave.dxf (regenere-le d'abord avec export_engrave_dxf.py) : la plaque
vient des boucles du calque CUT, les textes des contours du calque ENGRAVE. On dessine donc le
fichier de production lui-meme, pas une reconstitution. Ecrit dans renders/ :
- faceplate_engrave.png         : la plaque nue, alu anodise noir, marquage laser gris clair ;
- faceplate_engrave_monte.png   : la meme avec les boutons, toggles et LED VU de render_faceplate.py.
"""
import argparse
import os
import sys

import ezdxf
from ezdxf import edgeminer, edgesmith
import matplotlib
matplotlib.use('Agg')
import matplotlib.pyplot as plt                       # noqa: E402
from matplotlib.patches import PathPatch, Circle, FancyBboxPatch, Rectangle  # noqa: E402
from matplotlib.path import Path                      # noqa: E402

HERE = os.path.dirname(os.path.abspath(__file__))
HARDWARE = os.path.abspath(os.path.join(HERE, '..', '..', '..'))
sys.path.insert(0, os.path.join(HARDWARE, 'common', 'render'))
import render_faceplate as rf                         # noqa: E402

DXF = os.path.join(HERE, 'main_module_faceplate_engrave.dxf')
PLATE, BACK, MARK, EDGE = '#17171a', '#3b3d42', '#d4d4d0', '#2c2c30'


def area(pts):
    return sum(x0 * y1 - x1 * y0 for (x0, y0), (x1, y1) in zip(pts, pts[1:] + pts[:1])) / 2.0


def compound(loops):
    """Un seul chemin matplotlib pour toutes les boucles, en pair-impair : matplotlib remplit en
    enroulement non nul, donc chaque boucle est orientee selon sa profondeur d'imbrication (paire =
    trigo, impaire = horaire) -- c'est ce qui perce les trous et les contre-formes des lettres."""
    paths = [Path(pts) for pts in loops]
    verts, codes = [], []
    for i, pts in enumerate(loops):
        depth = sum(1 for j, q in enumerate(paths) if j != i and q.contains_point(pts[0]))
        if (area(pts) > 0) == (depth % 2 == 1):
            pts = pts[::-1]
        verts += list(pts) + [pts[0]]
        codes += [Path.MOVETO] + [Path.LINETO] * (len(pts) - 1) + [Path.CLOSEPOLY]
    return Path(verts, codes)


def read_dxf(path):
    msp = ezdxf.readfile(path).modelspace()
    edges = list(edgesmith.edges_from_entities_2d(msp.query('*[layer=="CUT"]')))
    loops = [[(v.x, v.y) for v in edgesmith.path2d_from_chain(lp).flattening(0.02)]
             for lp in edgeminer.find_all_loops(edgeminer.Deposit(edges))]
    # un CERCLE est deja une boucle fermee : edges_from_entities_2d ne le rend pas
    loops += [[(v.x, v.y) for v in c.flattening(0.02)] for c in msp.query('CIRCLE[layer=="CUT"]')]
    marks = [[(v[0], v[1]) for v in e.get_points('xy')] for e in msp.query('LWPOLYLINE[layer=="ENGRAVE"]')]
    return loops, marks


def draw(loops, marks, p, path, geo=None):
    W, H = p['plate_w'], p['plate_h']
    fig, ax = plt.subplots(figsize=(19, 7.2))
    ax.set_aspect('equal')
    ax.axis('off')
    fig.patch.set_facecolor(BACK)
    ax.add_patch(PathPatch(compound(loops), facecolor=PLATE, edgecolor=EDGE, lw=0.4, zorder=1))
    ax.add_patch(PathPatch(compound(marks), facecolor=MARK, edgecolor='none', zorder=2))
    # fraisages des vis du boitier : le DXF n'a que le trou, le cone (STEP) se voit en face avant
    for h in rf.load_generator('main_module').box_screw_holes(p):
        ax.add_patch(Circle((h['x'], h['y']), p['box_screw_csk_d'] / 2.0, facecolor='#2a2a2e',
                            edgecolor='#4a4a50', lw=0.6, zorder=1.5))
        ax.add_patch(Circle((h['x'], h['y']), p['box_screw_d'] / 2.0, facecolor=BACK, zorder=1.6))
    if geo:
        for v in geo['vus']:
            w, h = rf.vu_wh(v, p)
            ax.add_patch(FancyBboxPatch((v['x'] - w / 2, v['y'] - h / 2), w, h,
                                        boxstyle='round,pad=0,rounding_size=0.6',
                                        facecolor=rf.LED_COL[v['color']], edgecolor='none', zorder=2.5))
        for it in geo['leds']:
            ax.add_patch(Circle((it['x'], it['y']), p['gain_led_d'] / 2.0, facecolor='#ff6b6b', zorder=2.5))
        for it in geo['toggles']:
            r = p['toggle_hole_d'] / 2.0
            ax.add_patch(Circle((it['x'], it['y']), r, facecolor='#3a3a3e', edgecolor='#6a6a70', lw=1.2, zorder=3))
            ax.plot([it['x'], it['x']], [it['y'], it['y'] + r * 1.5], color='#cfcfcf', lw=2.6, zorder=3.2,
                    solid_capstyle='round')
        for it in geo['pots']:
            rf.knob(ax, it['x'], it['y'], rf.cap_r(it, p), gold=(it.get('cap') == 'medium'))
    ax.set_xlim(-4, W + 4)
    ax.set_ylim(-4, H + 4)
    fig.savefig(path, dpi=200, facecolor=fig.get_facecolor(), bbox_inches='tight')
    plt.close(fig)
    print('wrote', path)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--out', default=os.path.join(HERE, 'renders'))
    a = ap.parse_args()
    fp = rf.load_generator('main_module')
    p = fp.PARAMS
    loops, marks = read_dxf(DXF)
    print('%d boucles de decoupe, %d contours graves' % (len(loops), len(marks)))
    os.makedirs(a.out, exist_ok=True)
    draw(loops, marks, p, os.path.join(a.out, 'faceplate_engrave.png'))
    draw(loops, marks, p, os.path.join(a.out, 'faceplate_engrave_monte.png'), rf.collect(fp, p))


if __name__ == '__main__':
    main()
