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
                                 M2 from under the PCB). Walls only, standing on the PCB.
    COMB   two materials       : a WHITE plate (baffle_comb_t) lying on top of the walls, just under the
                                 faceplate, perforated at each cavity ; the 36 WHITE linings hang from it
                                 into the cells and rise through the plate windows ; on each lining its
                                 TRANSLUCENT ceiling (baffle_ceiling_t).

The comb is upside down since 2026-10-15 (Clement, who prints it): it used to lie on the PCB, its linings
notched around the LED (2.0 mm wide, cavity 1.56) -- the LED touched the white plastic, and the notch roof
was a one-line bridge on an already thin part. Now the linings are plain tubes stopping at lining_z0, above
the LED ; the comb drops into the frame from above and the faceplate holds it down. Printed ceilings on
the bed (print_pose()).

Since 2026-10-03 the plate windows are cut to the linings (vu_window_size() : lining outline +
baffle_win_clear) as rounded rectangles (vu_win_r, production is milled) ; linings and ceilings carry
the same corners minus the gap.

Clearances : baffle_fit_clear (0.3 mm) between linings and cell walls ; baffle_win_clear (0.15 mm)
between linings and the plate window (the comb floats in the frame, so the plate centres it).

Stack, z up from the PCB top (vu_baffle_stack()):

    0 ........ walls_z1       black walls, on the PCB
    walls_z1 . top            white comb plate, on the walls, baffle_clear under the faceplate
    lining_z0  ceil_z0        white linings (cell minus fit gap, one line), hanging, up through the plate
    ceil_z0 .. front          translucent ceiling, flush with the plate front

Light can only go from one cell to the next through the white plate on top of a black wall (1.6 mm of
white between two linings, under the aluminium) : negligible.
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


def round_outer_corners(solid, rects, r):
    """Fillet the vertical edges standing on a CONVEX corner of the union of rects (the frame's outer corners
    and the lugs' free corners) ; the concave lug/frame junctions stay sharp, so nothing grows outside the
    footprint check_faceplate_3d validates."""
    def inside(x, y):
        return any(a0 - 1e-6 <= x <= a1 + 1e-6 and b0 - 1e-6 <= y <= b1 + 1e-6 for a0, b0, a1, b1 in rects)
    convex = []
    for a0, b0, a1, b1 in rects:
        for x, y, sx, sy in ((a0, b0, -1, -1), (a1, b0, 1, -1), (a1, b1, 1, 1), (a0, b1, -1, 1)):
            e = 1e-3     # convex : the three neighbours outside the rect are outside every rect
            if not (inside(x + sx * e, y) or inside(x, y + sy * e) or inside(x + sx * e, y + sy * e)):
                convex.append((x, y))
    edges = [ed for ed in solid.edges('|Z').vals()
             if any(abs(ed.Center().x - x) < 1e-4 and abs(ed.Center().y - y) < 1e-4 for x, y in convex)]
    assert len(edges) == len(convex), (len(edges), len(convex))
    return cq.Workplane('XY').add(solid.val().fillet(r, edges))


def lining_size(p, win):
    """Outside of the white lining (and of its ceiling) for a plate window."""
    _cx, _cy, w, h = win
    c = p['baffle_win_clear']
    return w - 2 * c, h - 2 * c


def build(p, baffle, panel):
    """-> {'noir': frame, 'blanc': comb white, 'diffuseur': comb translucent} in PLATE coordinates, assembled
    (comb upside down : plate on the walls, linings hanging into the cells)."""
    z = panel.vu_baffle_stack(p)
    t, c = p['baffle_lining_t'], p['baffle_fit_clear']
    r_out = p['vu_win_r'] - p['baffle_win_clear']              # the window's corner, minus the gap
    frame = None
    for x0, y0, x1, y1 in baffle['outer']:
        f = prism(x0, y0, x1, y1, 0.0, z['walls_z1'])
        frame = f if frame is None else frame.union(f)
    frame = round_outer_corners(frame, baffle['outer'], p['baffle_corner_r'])
    # comb plate : flush with the outside of the outer linings, no rim. Printed upside down, its first layer
    # only bridges 1.6 mm from one lining to the next ; a rim over the outer frame wall (1.3 mm) or the screw
    # lugs (6 mm) would be an overhang with nothing at its end (2026-10-15). It rests on the inner walls.
    xs = [v for cx, cy, cw, ch in baffle['cells'] for v in (cx - cw / 2 + c, cx + cw / 2 - c)]
    ys = [v for cx, cy, cw, ch in baffle['cells'] for v in (cy - ch / 2 + c, cy + ch / 2 - c)]
    white = rounded((min(xs) + max(xs)) / 2, (min(ys) + max(ys)) / 2, max(xs) - min(xs), max(ys) - min(ys),
                    z['walls_z1'], z['top'], r_out)
    diffuser = None
    for (cx, cy, cw, ch), win in zip(baffle['cells'], baffle['windows']):
        assert abs(win[0] - cx) < 1e-6 and abs(win[1] - cy) < 1e-6, 'window off its cell'
        x0, y0, x1, y1 = cx - cw / 2, cy - ch / 2, cx + cw / 2, cy + ch / 2
        lw, lh = lining_size(p, win)
        assert abs(lw - (cw - 2 * c)) < 1e-6 and abs(lh - (ch - 2 * c)) < 1e-6, 'window not cut to the lining'
        # frame : the cell, open all the way (walls only)
        frame = frame.cut(prism(x0, y0, x1, y1, -1.0, z['walls_z1'] + 1.0))
        # comb : a plain lining tube from lining_z0 (above the LED) to the ceiling, its cavity through the plate
        cav_w, cav_h, cav_r = lw - 2 * t, lh - 2 * t, r_out - t
        white = white.union(rounded(cx, cy, lw, lh, z['lining_z0'], z['ceil_z0'], r_out))
        # translucent : the ceiling, the lining's outline, flush with the plate front
        ceil = rounded(cx, cy, lw, lh, z['ceil_z0'], z['front'], r_out, p['baffle_ceiling_chamfer'])
        if p['baffle_ceiling_lock']:
            # one co-printed part : white beads at the two short ends, just under the ceiling ; translucent neck
            # beside them and full-cavity head under them (the long axis of the cell is the cell's longer side)
            b, hl = p['baffle_lock_bead'], p['baffle_lock_h']
            zb = z['ceil_z0'] - hl
            nw, nh = (cav_w - 2 * b, cav_h) if cw >= ch else (cav_w, cav_h - 2 * b)
            white = white.cut(rounded(cx, cy, cav_w, cav_h, z['lining_z0'] - 1.0, zb, cav_r))
            white = white.cut(rounded(cx, cy, nw, nh, zb - 0.01, z['ceil_z0'], cav_r))
            ceil = ceil.union(rounded(cx, cy, nw, nh, zb, z['ceil_z0'], cav_r))
            ceil = ceil.union(rounded(cx, cy, cav_w, cav_h, zb - hl, zb, cav_r))
        else:
            # separate ceiling : a plug down into the lining's cavity that centres it and gives the glue a wall
            white = white.cut(rounded(cx, cy, cav_w, cav_h, z['lining_z0'] - 1.0, z['ceil_z0'], cav_r))
            pc = t + p['baffle_plug_clear']
            ceil = ceil.union(rounded(cx, cy, lw - 2 * pc, lh - 2 * pc, z['ceil_z0'] - p['baffle_plug_h'],
                                      z['ceil_z0'], max(r_out - pc, 0.05)))
        diffuser = ceil if diffuser is None else diffuser.union(ceil)
    for sx, sy, sr in baffle['screws']:
        frame = frame.cut(cq.Workplane('XY').workplane(offset=-1.0).center(sx, sy).circle(sr).extrude(z['top'] + 2.0))
    return {'noir': frame, 'blanc': white, 'diffuseur': diffuser}


def print_pose(p, panel, solid, m, x0, y0):
    """Local frame, as printed : the frame as assembled (walls up from the bed) ; the comb turned over
    (rotated 180 deg about X), ceilings flat on the bed -- the front face comes out smooth, and the linings
    rise from it with nothing to bridge but the plate between them."""
    s = solid.translate((-x0, -y0, 0))
    if m == 'noir':
        return s
    if m == 'blanc' and not p['baffle_ceiling_lock']:
        # printed alone (separate ceilings) : the right way up, the linings' feet on the bed and the plate on top
        # (2026-11-12, Leo, X2D) -- turned over, the plate's first layer was holed between the outer linings, and
        # this way the ceilings' plugs go into the clean last layers of the linings
        return s.translate((0, 0, -panel.vu_baffle_stack(p)['lining_z0']))
    front = panel.vu_baffle_stack(p)['front']
    return s.rotate((0, 0, 0), (1, 0, 0), 180).translate((0, 0, front))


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
    z = panel.vu_baffle_stack(p)
    assert z['lining_z0'] >= p['led_body_z'] + 0.5, 'doublure trop basse : elle toucherait la LED'
    assert z['walls_z1'] > z['lining_z0'], 'plaque du peigne sous le pied des doublures'
    vols = {m: bodies[m].val().Volume() for m in MATERIALS}
    # the plate itself, around this baffle, with its milled rounded windows : nothing of the comb in it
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
LAYOUT_GAP = 10.0   # mm between the frame and the comb on the print-layout STEP


def plate_layout(posed, path, comb_step=False):
    """ONE STEP holding the three printed bodies in print pose, ready to slice (Clement opens it in Fusion in
    one go -- separate STL meant re-placing the 36 ceilings by hand) : the frame, and next to it (+y) the comb,
    its white and translucent bodies still registered on each other. One named, coloured component per
    material ; the 36 ceilings are 36 bodies of the one 'peigne_diffuseur' component."""
    fy = posed['noir'].val().BoundingBox()
    if comb_step:       # co-printed comb : white and translucent registered, one row
        cy = min(posed[m].val().BoundingBox().ymin for m in ('blanc', 'diffuseur'))
        shift = {m: fy.ymax + LAYOUT_GAP - cy for m in ('blanc', 'diffuseur')}
    else:               # separate prints, in different poses : one row each
        wb = posed['blanc'].val().BoundingBox()
        shift = {'blanc': fy.ymax + LAYOUT_GAP - wb.ymin}
        shift['diffuseur'] = wb.ymax + shift['blanc'] + LAYOUT_GAP - posed['diffuseur'].val().BoundingBox().ymin
    asm = cq.Assembly(name=os.path.splitext(os.path.basename(path))[0])
    for m in MATERIALS:
        asm.add(posed[m] if m == 'noir' else posed[m].translate((0, shift[m], 0)), name=FILES[m],
                color=cq.Color(*COLORS[m]))
    asm.export(path)
    if not comb_step:
        return
    # (baffle_ceiling_lock only) the comb alone, white + translucent registered : opened in Bambu Studio it is ONE object with two parts,
    # one filament per part -- the co-printed comb of baffle_ceiling_lock
    comb = cq.Assembly(name=os.path.splitext(os.path.basename(path))[0] + '_peigne')
    for m in ('blanc', 'diffuseur'):
        comb.add(posed[m], name=FILES[m], color=cq.Color(*COLORS[m]))
    comb.export(path.replace('.step', '_peigne.step'))


def main():
    panel = load_panel()
    p = panel.PARAMS
    baffles = panel.vu_baffles(p)               # asserts Moses == Master/Booth turned -90 deg
    assert len(baffles) == COUNT, len(baffles)
    baffle = baffles[0]                         # Moses 0 : the reference orientation (lugs on the left)
    bodies = build(p, baffle, panel)
    x0, y0 = baffle['outer'][0][0], baffle['outer'][0][1]      # local frame : outer lower-left, PCB top z = 0
    posed = {m: print_pose(p, panel, bodies[m], m, x0, y0) for m in MATERIALS}
    for m in MATERIALS:
        cq.exporters.export(posed[m], os.path.join(HERE, f'vu_baffle_{FILES[m]}.stl'), tolerance=0.01, angularTolerance=0.1)
    plate_layout(posed, os.path.join(HERE, 'vu_baffle.step'), p['baffle_ceiling_lock'])
    monte = cq.Assembly(name='vu_baffle_monte')            # the CAD view : assembled, PCB top at z = 0
    for m in MATERIALS:
        monte.add(bodies[m].translate((-x0, -y0, 0)), name=FILES[m], color=cq.Color(*COLORS[m]))
    monte.export(os.path.join(HERE, 'vu_baffle_monte.step'))
    if '--test' in sys.argv:
        # bout d'essai : les memes pieces, coupees aux TEST_ROWS premieres rangees (au milieu du mur noir suivant),
        # pour verifier l'emboitement et la tenue de la LED sous les doublures sur une vraie VU avant les six
        cells = sorted({round(c[1] - y0, 3) for c in baffle['cells']})
        y_cut = (cells[TEST_ROWS - 1] + cells[TEST_ROWS]) / 2
        box = cq.Workplane('XY').box(400, y_cut + 50, 100, centered=(True, False, True)).translate((0, -50, 0))
        essai = {m: print_pose(p, panel, bodies[m].translate((-x0, -y0, 0)).intersect(box), m, 0, 0) for m in MATERIALS}
        for m in MATERIALS:
            cq.exporters.export(essai[m], os.path.join(HERE, f'vu_baffle_essai_{FILES[m]}.stl'), tolerance=0.01,
                                angularTolerance=0.1)
        plate_layout(essai, os.path.join(HERE, 'vu_baffle_essai.step'), p['baffle_ceiling_lock'])
        print('essai : %d rangees (%d cellules), coupe a y = %.2f mm -> vu_baffle_essai.step + vu_baffle_essai_*.stl'
              % (TEST_ROWS, 2 * TEST_ROWS, y_cut))
    clear, cav, vols = checks(p, baffle, bodies, panel)
    print('vu_baffle x%d  jeu doublures/murs %.2f mm  doublure/fenetre %.2f mm  cavite %.1f x %.1f mm  volumes cadre %.0f / peigne blanc %.0f / translucide %.0f mm3'
          % (COUNT, p['baffle_fit_clear'], clear, cav[0], cav[1], vols['noir'], vols['blanc'], vols['diffuseur']))


if __name__ == '__main__':
    main()
