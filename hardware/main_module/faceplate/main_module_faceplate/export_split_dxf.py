# SPDX-License-Identifier: PolyForm-Shield-1.0.0
# -*- coding: utf-8 -*-
"""Export the faceplate as TWO DXFs that dovetail together -- a PROTOTYPE in acrylic, cut on a
small DIY laser (bed 300 x 300 mm) that cannot take the 480 mm plate in one piece.

NOT a fabrication file: the steel plate is still main_module_faceplate_cut.dxf, in one piece.

The split runs vertically through the 12 mm free corridor between Returns FX (rightmost hole
edge x = 191.55) and Moses 0 (leftmost hole edge x = 203.55), so no hole is touched:
    left  = Inputs A-D + Returns FX   ~197.5 x 176 mm
    right = EQ + Moses + Master/Booth ~282.5 x 176 mm (shifted to x = 0 in its file)

The joint is a row of dovetails (queues d'aronde), alternating direction so each tab sits where
the OTHER piece has room behind it. A dovetail locks the pieces against being pulled apart in
the plane, which a plain tenon/finger joint would not. Both files draw the joint from the SAME
polyline, so the laser kerf alone sets the fit (gap ~ one kerf); `--clearance` shrinks the tabs
further if the fit comes out too tight.

Every hole comes from export_cut_dxf.build_doc() -- the same geometry as the steel plate.

Usage:
    python export_split_dxf.py [--clearance 0.05] [--out-dir proto_split]
"""

import argparse
import os
import sys

_here = os.path.dirname(os.path.abspath(__file__))
if _here not in sys.path:
    sys.path.insert(0, _here)

import ezdxf
from ezdxf import bbox
from ezdxf.math import Vec2
from ezdxf.path import make_path

from main_module_faceplate import PARAMS, plate_boundary
from export_cut_dxf import LAYERS, build_doc

SPLIT_X = 197.55          # middle of the free corridor 191.55 .. 203.55
TAB_DEPTH = 5.0           # how far a tab reaches into the other piece
TAB_NECK = 8.0            # tab width at the split line
TAB_HEAD = 12.0           # tab width at its tip (head > neck = the dovetail lock)
MIN_WEB = 2.5             # minimum acrylic between any joint edge and a hole

# (centre y, direction): +1 = tab belongs to the LEFT piece and points right, -1 = the reverse.
# Positions come from a scan of where a tab keeps MIN_WEB to every hole: a right-pointing tab fits
# almost anywhere below y=143 (Moses sits back from the split), a left-pointing one only in the
# gaps between the Input/Return pot rows (~33-38, 59-64, 86-90, 112-117, 139-143).
TABS = [(18.0, +1), (35.5, -1), (61.5, -1), (88.0, -1), (101.0, +1), (114.5, -1), (141.0, -1),
        (166.0, +1)]


def joint_polyline(clearance):
    """The split line, bottom to top, with the dovetails walked into it."""
    pts = [(SPLIT_X, 0.0)]
    c = clearance
    for yc, d in sorted(TABS):
        # The tab is shrunk by `clearance` on its flanks and tip: it belongs to the piece the tab
        # grows from, so shrinking it opens the gap without touching the socket.
        n, h = TAB_NECK / 2.0 - c, TAB_HEAD / 2.0 - c
        tip = SPLIT_X + d * (TAB_DEPTH - c)
        pts += [(SPLIT_X, yc - n), (tip, yc - h), (tip, yc + h), (SPLIT_X, yc + n)]
    pts.append((SPLIT_X, PARAMS['plate_h']))
    return pts


def split_boundary(left):
    """The plate perimeter segments that belong to one side, the two long edges clipped at the
    split. Every other perimeter segment lies wholly on one side (ear notches at x=10 / 470)."""
    out = []
    for seg in plate_boundary(PARAMS):
        if seg[0] == 'line':
            _k, a, b = seg
            lo, hi = min(a[0], b[0]), max(a[0], b[0])
            if lo < SPLIT_X < hi:                       # a long top/bottom edge
                y = a[1]
                out.append(('line', (lo, y), (SPLIT_X, y)) if left
                           else ('line', (SPLIT_X, y), (hi, y)))
                continue
            mid = (a[0] + b[0]) / 2.0
        else:
            mid = seg[1][0]
        if (mid < SPLIT_X) == left:
            out.append(seg)
    return out


def check_clearance(holes, joint):
    """Every hole must keep MIN_WEB of acrylic to the joint line. Holes are checked by their
    flattened contour points against every joint segment."""
    pts = [Vec2(p) for e in holes for p in make_path(e).flattening(0.05)]
    worst = 1e9
    for a, b in zip(joint, joint[1:]):
        a, b = Vec2(a), Vec2(b)
        ab = b - a
        for p in pts:
            t = max(0.0, min(1.0, (p - a).dot(ab) / ab.dot(ab)))
            worst = min(worst, (p - (a + ab * t)).magnitude)
    return worst


def write_piece(holes, left, joint, path):
    doc = ezdxf.new('R2010')
    doc.units = ezdxf.units.MM
    msp = doc.modelspace()
    for name, color in LAYERS.items():
        doc.layers.add(name, color=color)
    dx = 0.0 if left else -SPLIT_X
    lay = {'layer': 'Outline'}
    for seg in split_boundary(left):
        if seg[0] == 'line':
            msp.add_line(Vec2(seg[1]) + Vec2(dx, 0), Vec2(seg[2]) + Vec2(dx, 0), dxfattribs=lay)
        else:
            _k, c, r, a0, a1 = seg
            if a1 < a0:
                a0, a1 = a1, a0
            msp.add_arc(Vec2(c) + Vec2(dx, 0), r, a0, a1, dxfattribs=lay)
    msp.add_lwpolyline([(x + dx, y) for x, y in joint], dxfattribs=lay)
    for e in holes:
        e2 = e.copy()
        e2.translate(dx, 0, 0)
        msp.add_entity(e2)
    doc.saveas(path)
    ext = bbox.extents(msp)
    return ext.size.x, ext.size.y


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--clearance', type=float, default=0.0,
                    help='extra gap per side on the tabs, mm, on top of the kerf (default 0)')
    ap.add_argument('--out-dir', default=os.path.join(_here, 'proto_split'))
    args = ap.parse_args()

    src, _n, _w, _m = build_doc(PARAMS)
    holes_l, holes_r = [], []
    for e in src.modelspace():
        if e.dxf.layer == 'Outline':
            continue
        (holes_l if bbox.extents([e]).center.x < SPLIT_X else holes_r).append(e)

    joint = joint_polyline(args.clearance)
    web = check_clearance(holes_l + holes_r, joint)
    if web < MIN_WEB:
        sys.exit('joint passes {:.2f} mm from a hole (< {} mm): move a tab'.format(web, MIN_WEB))

    os.makedirs(args.out_dir, exist_ok=True)
    for name, holes, left in (('left', holes_l, True), ('right', holes_r, False)):
        path = os.path.join(args.out_dir, 'faceplate_proto_{}.dxf'.format(name))
        w, h = write_piece(holes, left, joint, path)
        print('wrote {} ({:.1f} x {:.1f} mm, {} hole entities)'.format(path, w, h, len(holes)))
    print('closest hole to the joint: {:.2f} mm'.format(web))


if __name__ == '__main__':
    main()
