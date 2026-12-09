# SPDX-License-Identifier: PolyForm-Shield-1.0.0
# -*- coding: utf-8 -*-
"""Export the plate-cut DXF: the file a metal shop cuts the 2mm faceplate from.

Every feature comes from `main_module_faceplate.cut_features()` -- the SAME definition the
Fusion model is built from -- so the fab file cannot describe a different plate from the one
we designed.

WHY THIS SCRIPT EXISTS. The cut DXF used to be a manual Fusion export, and it rotted in
silence: c99bf5a took the pot bushing from 7 to 9mm (Alps RK09L) and the committed cut file
kept its 7mm holes, so cutting it would have produced a plate whose pots do not fit. A manual
Fusion export cannot be guarded -- no test can re-run Fusion to compare. A script can, and
test_layout.py does: it re-exports and diffs the geometry.

Plate coordinates, in mm, y=0 at the plate's BOTTOM edge (same frame as PARAMS).

Usage (any terminal with Python + ezdxf; no Fusion needed):
    python export_cut_dxf.py [out.dxf]
"""

import os
import sys

_here = os.path.dirname(os.path.abspath(__file__))
if _here not in sys.path:
    sys.path.insert(0, _here)

import ezdxf
from main_module_faceplate import PARAMS, cut_features, plate_boundary, pot_hole_path, vu_window_path

# One layer per feature class: a shop can pick cut order / tool per layer, and a human
# diffing the file can see at a glance which class moved.
LAYERS = {
    'Outline': 3,     # green  — the plate perimeter
    'Pots':    4,     # cyan
    'Toggles': 6,     # magenta
    'LEDs':    1,     # red
    'VU':      2,     # yellow — rectangular windows
    'Screws':  7,     # white  — baffle screw holes
    'PCB':     8,     # grey
    'Mounts':  5,     # blue   — ear slots
    'Box':     30,    # orange — box screws (countersunk M3 on the front face, see the STEP)
}

# Which circle group lands on which layer, in cut_features()['circles'] order ('Pots' = the round
# EQ holes, lug cut off ; the keyholes go on 'Pots' too, through add_path).
CIRCLE_LAYERS = ['Toggles', 'Pots', 'LEDs', 'PCB', 'Screws', 'Box']


def add_path(msp, segments, layer):
    """Draw a plate_boundary() segment path into the DXF. A TRANSLATOR, not a second definition
    -- it knows how to say 'line' and 'arc' to ezdxf, and nothing about the plate.

    A DXF ARC is ALWAYS stored counter-clockwise from start_angle to end_angle, so a clockwise
    segment (a1 < a0 -- the notch caps) is the same curve with its endpoints swapped."""
    for seg in segments:
        if seg[0] == 'line':
            _k, a, b = seg
            msp.add_line(a, b, dxfattribs={'layer': layer})
        else:
            _k, c, r, a0, a1 = seg
            if a1 < a0:
                a0, a1 = a1, a0
            msp.add_arc(c, r, a0, a1, dxfattribs={'layer': layer})


def add_obround(msp, x, y, width, length, vertical):
    """A closed obround (rounded-end slot): two straight sides + two half-circle caps."""
    r = width / 2.0
    half = max(0.0, (length - width) / 2.0)      # centre-to-centre of the two caps
    lay = {'layer': 'Mounts'}
    if half == 0.0:
        msp.add_circle((x, y), r, dxfattribs=lay)
        return
    if vertical:
        msp.add_line((x - r, y - half), (x - r, y + half), dxfattribs=lay)
        msp.add_line((x + r, y - half), (x + r, y + half), dxfattribs=lay)
        msp.add_arc((x, y + half), r, 0, 180, dxfattribs=lay)
        msp.add_arc((x, y - half), r, 180, 360, dxfattribs=lay)
    else:
        msp.add_line((x - half, y - r), (x + half, y - r), dxfattribs=lay)
        msp.add_line((x - half, y + r), (x + half, y + r), dxfattribs=lay)
        msp.add_arc((x + half, y), r, 270, 90, dxfattribs=lay)
        msp.add_arc((x - half, y), r, 90, 270, dxfattribs=lay)


def build_doc(p):
    cuts = cut_features(p)
    w = cuts['outline'][0]

    doc = ezdxf.new('R2010')
    doc.units = ezdxf.units.MM
    msp = doc.modelspace()
    for name, color in LAYERS.items():
        doc.layers.add(name, color=color)

    add_path(msp, plate_boundary(p), 'Outline')

    n_circles = 0
    for (items, dia), layer in zip(cuts['circles'], CIRCLE_LAYERS):
        for it in items:
            msp.add_circle((it['x'], it['y']), dia / 2.0, dxfattribs={'layer': layer})
            n_circles += 1

    # Pot holes are keyholes (bushing + anti-rotation lug notch), one closed contour each.
    for it in cuts['pot_holes']:
        add_path(msp, pot_hole_path(p, it['x'], it['y']), 'Pots')
        n_circles += 1

    # VU windows are rounded rectangles (vu_win_r) : production is milled, and the white linings
    # that go through them have the same corners.
    for win in cuts['windows']:
        add_path(msp, vu_window_path(p, win['x'], win['y'], win['w'], win['h']), 'VU')

    # The edge-opening notches are NOT drawn here: they are part of the perimeter, walked into
    # plate_boundary() above. Drawing them as separate profiles is what produced the 8
    # self-intersections a cutting service rejected. Only the CLOSED obround slots are holes.
    if not p.get('mount_open', False):
        for m in cuts['mounts']:
            add_obround(msp, m['x'], m['y'], p['mount_hole_d'], p['mount_slot_len'],
                        p.get('mount_slot_vertical', True))

    return doc, n_circles, len(cuts['windows']), len(cuts['mounts'])


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else os.path.join(
        _here, 'main_module_faceplate_cut.dxf')
    p = PARAMS
    doc, n_circles, n_windows, n_mounts = build_doc(p)
    doc.saveas(out)
    print('wrote {} ({:.0f}x{:.0f} mm plate, {} round holes, {} windows, {} ear slots)'.format(
        out, p['plate_w'], p['plate_h'], n_circles, n_windows, n_mounts))


if __name__ == '__main__':
    main()
