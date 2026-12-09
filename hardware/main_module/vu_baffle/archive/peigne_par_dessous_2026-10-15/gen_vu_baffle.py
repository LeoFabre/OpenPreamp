# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Generate the VU baffle (STL per printed body + STEP assembly), CadQuery.

    python hardware/main_module/vu_baffle/gen_vu_baffle.py

ONE design, x6, built from `vu_baffles(PARAMS)` of the faceplate generator (the single source of the
outline, the cells, the windows and the screw lugs, shared with check_faceplate_3d.py): 4 Moses bands
(2 columns x 18 cells, 6 x 2 mm windows, lugs on the left) and Master/Booth (the same part turned
-90 deg). vu_baffles() asserts the six are congruent.

Why three materials. The VU LEDs are WS2812B-2020 (2.2 x 2.0 mm, 0.84 mm tall, top view), several mm under the plate.
Bare, a window shows the die as a point at the bottom of a black well; behind a diffuser held under
the plate, half of a window disappears at 45 deg (the cut is a tunnel). So each cell has BLACK walls
(no light from one cell to the next), a WHITE lining that goes on THROUGH the plate (the light the
black would absorb is sent back up, and the white replaces the aluminium tunnel) and a thin
TRANSLUCENT ceiling on top of the lining, FLUSH with the plate front (the segment lights at the front
surface, readable at any angle).

Two printed parts per baffle that slide together in one move (2026-10-02, advice of Leo's printer):

    FRAME  black, one material : outer frame, 1 mm walls, screw lugs (pilot holes for thread-forming
                                 M2 from under the PCB). Walls only, stopping under the plate.
    COMB   two materials       : a WHITE plate (baffle_comb_t) perforated at each cavity and screw,
                                 carrying the 36 WHITE linings, which rise through the plate windows ;
                                 on each lining its TRANSLUCENT ceiling (baffle_ceiling_t).

Since 2026-10-03 the plate windows are cut to the linings (vu_window_size() : lining outline +
baffle_win_clear) as rounded rectangles (vu_win_r, production is milled) ; linings and ceilings carry
the same corners minus the gap.

Clearances : baffle_fit_clear (0.3 mm) between linings and cell walls ; baffle_win_clear (0.15 mm)
between linings and the plate window (the comb floats in the frame, so the plate centres it).

Stack, z up from the PCB top (vu_baffle_stack()):

    0 ........ comb_z1        white comb plate ; the frame stands on it
    comb_z1 .. top            black walls, under the plate
    comb_z1 .. ceil_z0        white linings (cell minus fit gap, 0.4 mm wall), up through the plate
    ceil_z0 .. front          translucent ceiling, flush with the plate front

Light can only go from one cell to the next through the white plate under a black wall (a few mm of
white, down a 0.4 mm lining and back up the next one) : negligible.
"""
import importlib.util
import os
import sys

import cadquery as cq

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, '..', '..', '..'))
FP_PY = os.path.join(ROOT, 'hardware', 'main_module', 'faceplate', 'main_module_faceplate',
                     'main_module_faceplate.py')
MATERIALS = ('noir', 'blanc', 'diffuseur')
COLORS = {'noir': (0.08, 0.08, 0.08), 'blanc': (0.95, 0.95, 0.95), 'diffuseur': (0.9, 0.85, 0.6)}
COUNT = 6
TEST_ROWS = 3       # --test : rangees du bout d'essai


def load_panel():
    spec = importlib.util.spec_from_file_location('fp', FP_PY)
    panel = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(panel)
    return panel


def prism(x0, y0, x1, y1, z0, z1):
    return cq.Workplane('XY').box(x1 - x0, y1 - y0, z1 - z0, centered=False).translate((x0, y0, z0))


def rounded(cx, cy, w, h, z0, z1, r, cham=0.0):
    """Rounded-rectangle prism, optionally chamfered on its top edges."""
    s = (cq.Workplane('XY').workplane(offset=z0).center(cx, cy).rect(w, h).extrude(z1 - z0)
         .edges('|Z').fillet(r))
    return s.faces('>Z').edges().chamfer(cham) if cham > 0 else s


def lining_size(p, win):
    """Outside of the white lining (and of its ceiling) for a plate window."""
    _cx, _cy, w, h = win
    c = p['baffle_win_clear']
    return w - 2 * c, h - 2 * c


def build(p, baffle, panel):
    """-> {'noir': frame, 'blanc': comb white, 'diffuseur': comb translucent} in PLATE coordinates."""
    z = panel.vu_baffle_stack(p)
    t, c = p['baffle_lining_t'], p['baffle_fit_clear']
    r_out = p['vu_win_r'] - p['baffle_win_clear']              # the window's corner, minus the gap
    frame = None
    plate = None
    for x0, y0, x1, y1 in baffle['outer']:
        f = prism(x0, y0, x1, y1, z['comb_z1'], z['top'])
        frame = f if frame is None else frame.union(f)
        q = prism(x0, y0, x1, y1, 0.0, z['comb_z1'])
        plate = q if plate is None else plate.union(q)
    white = plate
    diffuser = None
    for (cx, cy, cw, ch), win in zip(baffle['cells'], baffle['windows']):
        assert abs(win[0] - cx) < 1e-6 and abs(win[1] - cy) < 1e-6, 'window off its cell'
        x0, y0, x1, y1 = cx - cw / 2, cy - ch / 2, cx + cw / 2, cy + ch / 2
        lw, lh = lining_size(p, win)
        assert abs(lw - (cw - 2 * c)) < 1e-6 and abs(lh - (ch - 2 * c)) < 1e-6, 'window not cut to the lining'
        # frame : the cell, open all the way up (walls only)
        frame = frame.cut(prism(x0, y0, x1, y1, z['comb_z1'] - 1.0, z['top'] + 1.0))
        # comb : the lining up to the ceiling, its cavity through the comb plate
        white = white.union(rounded(cx, cy, lw, lh, z['comb_z1'] - 0.01, z['ceil_z0'], r_out))
        white = white.cut(rounded(cx, cy, lw - 2 * t, lh - 2 * t, -1.0, z['ceil_z0'], r_out - t))
        # LED notch : the WS2812B-2020 (2.0 mm) is wider than the cavity (1.6), the lining arches over it
        nx0, ny0, nx1, ny1 = panel.vu_led_notch(p, (cx, cy, cw, ch))
        white = white.cut(prism(nx0, ny0, nx1, ny1, -1.0, z['notch_z1']))
        # translucent : the ceiling, the lining's outline, flush with the plate front
        ceil = rounded(cx, cy, lw, lh, z['ceil_z0'], z['front'], r_out, p['baffle_ceiling_chamfer'])
        diffuser = ceil if diffuser is None else diffuser.union(ceil)
    for sx, sy, sr in baffle['screws']:
        frame = frame.cut(cq.Workplane('XY').workplane(offset=-1.0).center(sx, sy).circle(sr).extrude(z['top'] + 2.0))
        white = white.cut(cq.Workplane('XY').workplane(offset=-1.0).center(sx, sy).circle(p['baffle_screw_d'] / 2).extrude(3.0))
    return {'noir': frame, 'blanc': white, 'diffuseur': diffuser}


def checks(p, baffle, bodies, panel):
    """Numbers the print depends on: lining clearance in the window, cavity around the LED pads, and the
    fit gap between the frame and the comb (the two printed parts must never overlap)."""
    out = []
    for (cx, cy, cw, ch), win in zip(baffle['cells'], baffle['windows']):
        pw, ph = lining_size(p, win)
        out.append(((win[2] - pw) / 2, (win[3] - ph) / 2))
    clear = min(min(a) for a in out)
    inset = panel.vu_baffle_stack(p)['cavity_inset']
    cw, ch = baffle['cells'][0][2], baffle['cells'][0][3]
    cav = (cw - 2 * inset, ch - 2 * inset)
    vols = {m: bodies[m].val().Volume() for m in MATERIALS}
    # the plate itself, around this baffle, with its milled rounded windows : nothing of the comb in it
    z = panel.vu_baffle_stack(p)
    xs = [r[0] for r in baffle['outer']] + [r[2] for r in baffle['outer']]
    ys = [r[1] for r in baffle['outer']] + [r[3] for r in baffle['outer']]
    slab = prism(min(xs) - 2, min(ys) - 2, max(xs) + 2, max(ys) + 2, p['pcb_gap'], z['front'])
    for wx, wy, ww, wh in baffle['windows']:
        slab = slab.cut(rounded(wx, wy, ww, wh, p['pcb_gap'] - 1, z['front'] + 1, min(p['vu_win_r'], wh / 2 - 1e-3)))
    for m in MATERIALS:
        inter = bodies[m].intersect(slab)
        v = sum(x.Volume() for x in inter.solids().vals()) if inter.vals() else 0.0
        assert v < 1e-3, f'{m} dans la tole ({v:.3f} mm3)'
    for a, b in (('noir', 'blanc'), ('noir', 'diffuseur'), ('blanc', 'diffuseur')):
        inter = bodies[a].intersect(bodies[b])
        v = sum(s.Volume() for s in inter.solids().vals()) if inter.vals() else 0.0
        assert v < 1e-3 if a == 'noir' else v < 0.5, f'{a} / {b} se chevauchent ({v:.3f} mm3)'
    return clear, cav, vols


FILES = {'noir': 'cadre_noir', 'blanc': 'peigne_blanc', 'diffuseur': 'peigne_diffuseur'}


def main():
    panel = load_panel()
    p = panel.PARAMS
    baffles = panel.vu_baffles(p)               # asserts Moses == Master/Booth turned -90 deg
    assert len(baffles) == COUNT, len(baffles)
    baffle = baffles[0]                         # Moses 0 : the reference orientation (lugs on the left)
    bodies = build(p, baffle, panel)
    x0, y0 = baffle['outer'][0][0], baffle['outer'][0][1]      # local frame : outer lower-left, PCB top z = 0
    asm = cq.Assembly(name='vu_baffle')
    for m in MATERIALS:
        solid = bodies[m].translate((-x0, -y0, 0))
        cq.exporters.export(solid, os.path.join(HERE, f'vu_baffle_{FILES[m]}.stl'), tolerance=0.01, angularTolerance=0.1)
        asm.add(solid, name=FILES[m], color=cq.Color(*COLORS[m]))
    asm.save(os.path.join(HERE, 'vu_baffle.step'))
    if '--test' in sys.argv:
        # bout d'essai : les memes pieces, coupees aux TEST_ROWS premieres rangees (au milieu du mur noir suivant),
        # pour verifier l'encoche de LED et l'emboitement sur une vraie VU avant d'imprimer les six peignes
        cells = sorted({round(c[1] - y0, 3) for c in baffle['cells']})
        y_cut = (cells[TEST_ROWS - 1] + cells[TEST_ROWS]) / 2
        box = cq.Workplane('XY').box(400, y_cut + 50, 100, centered=(True, False, True)).translate((0, -50, 0))
        for m in MATERIALS:
            part = bodies[m].translate((-x0, -y0, 0)).intersect(box)
            cq.exporters.export(part, os.path.join(HERE, f'vu_baffle_essai_{FILES[m]}.stl'), tolerance=0.01,
                                angularTolerance=0.1)
        print('essai : %d rangees (%d cellules), coupe a y = %.2f mm -> vu_baffle_essai_*.stl'
              % (TEST_ROWS, 2 * TEST_ROWS, y_cut))
    clear, cav, vols = checks(p, baffle, bodies, panel)
    print('vu_baffle x%d  jeu doublures/murs %.2f mm  doublure/fenetre %.2f mm  cavite %.1f x %.1f mm  volumes cadre %.0f / peigne blanc %.0f / translucide %.0f mm3'
          % (COUNT, p['baffle_fit_clear'], clear, cav[0], cav[1], vols['noir'], vols['blanc'], vols['diffuseur']))


if __name__ == '__main__':
    main()
