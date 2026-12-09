# SPDX-License-Identifier: PolyForm-Shield-1.0.0
# -*- coding: utf-8 -*-
"""Export one DXF per PCB zone with outline + component crosshairs.

Each DXF uses local coordinates: origin at the zone bottom-left corner.
Components are placed on different layers by type for easy KiCad import.

Usage (from any terminal with Python + ezdxf):
    python export_pcb_dxf.py [output_dir]

Output defaults to ./pcb_dxf/ next to this script.
"""

import os
import sys
import re

_here = os.path.dirname(os.path.abspath(__file__))
if _here not in sys.path:
    sys.path.insert(0, _here)

import ezdxf
from main_module_faceplate import (
    PARAMS, left_block, eq_row, moses_bands, master_bridge, booth,
    gain_leds, moses_baffle_screw_holes, master_vu_screw_holes, pcb_zones,
)

CROSS_ARMS = {
    'pot': 2.0,
    'toggle': 2.0,
    'led': 1.5,
    'vu': 1.0,
    'screw': 1.5,
}

LAYER_COLORS = {
    'Outline': 3,     # green
    'Pots': 4,        # cyan
    'Toggles': 6,     # magenta
    'LEDs': 1,        # red
    'VU': 2,          # yellow
    'Screws': 7,      # white
}


def collect_all_components(p):
    left = left_block(p)
    eqs = eq_row(p)
    mpots, mtoggles, mvus = moses_bands(p)
    mbpots, mbvus = master_bridge(p)
    bpots, bleds = booth(p)
    leds = gain_leds(p) + bleds
    screws = master_vu_screw_holes(p) + moses_baffle_screw_holes(p)
    all_pots = left + eqs + mpots + mbpots + bpots
    return all_pots, mtoggles, leds, mvus + mbvus, screws


def items_in_zone(items, x0, y0, x1, y1, margin=0.5):
    """Filter items whose (x, y) falls inside the zone bbox (with margin)."""
    return [it for it in items
            if x0 - margin <= it['x'] <= x1 + margin
            and y0 - margin <= it['y'] <= y1 + margin]


def draw_cross(msp, cx, cy, arm, layer):
    msp.add_line((cx - arm, cy), (cx + arm, cy), dxfattribs={'layer': layer})
    msp.add_line((cx, cy - arm), (cx, cy + arm), dxfattribs={'layer': layer})


def sanitize_filename(name):
    return re.sub(r'[^a-zA-Z0-9_-]', '_', name)


def export_zone_dxf(name, x0, y0, x1, y1, all_pots, toggles, leds, vus, screws, out_dir):
    w = x1 - x0
    h = y1 - y0

    doc = ezdxf.new('R2010')
    doc.units = ezdxf.units.MM
    msp = doc.modelspace()

    for layer_name, color in LAYER_COLORS.items():
        doc.layers.add(layer_name, color=color)

    msp.add_lwpolyline(
        [(0, 0), (w, 0), (w, h), (0, h)],
        close=True,
        dxfattribs={'layer': 'Outline'},
    )

    def local(items):
        return [(it['x'] - x0, it['y'] - y0) for it in items]

    zone_pots = items_in_zone(all_pots, x0, y0, x1, y1)
    zone_toggles = items_in_zone(toggles, x0, y0, x1, y1)
    zone_leds = items_in_zone(leds, x0, y0, x1, y1)
    zone_vus = items_in_zone(vus, x0, y0, x1, y1)
    zone_screws = items_in_zone(screws, x0, y0, x1, y1)

    for lx, ly in local(zone_pots):
        draw_cross(msp, lx, ly, CROSS_ARMS['pot'], 'Pots')
    for lx, ly in local(zone_toggles):
        draw_cross(msp, lx, ly, CROSS_ARMS['toggle'], 'Toggles')
    for lx, ly in local(zone_leds):
        draw_cross(msp, lx, ly, CROSS_ARMS['led'], 'LEDs')
    for lx, ly in local(zone_vus):
        draw_cross(msp, lx, ly, CROSS_ARMS['vu'], 'VU')
    for lx, ly in local(zone_screws):
        draw_cross(msp, lx, ly, CROSS_ARMS['screw'], 'Screws')

    fname = sanitize_filename(name) + '.dxf'
    path = os.path.join(out_dir, fname)
    doc.saveas(path)
    total = len(zone_pots) + len(zone_toggles) + len(zone_leds) + len(zone_vus) + len(zone_screws)
    return fname, w, h, total


def main():
    out_dir = sys.argv[1] if len(sys.argv) > 1 else os.path.join(_here, 'pcb_dxf')
    os.makedirs(out_dir, exist_ok=True)

    p = PARAMS
    zones = pcb_zones(p)
    all_pots, toggles, leds, vus, screws = collect_all_components(p)

    print(f'Exporting {len(zones)} PCB zone DXFs to {out_dir}/')
    for name, x0, y0, x1, y1 in zones:
        fname, w, h, n = export_zone_dxf(
            name, x0, y0, x1, y1,
            all_pots, toggles, leds, vus, screws, out_dir)
        print(f'  {fname:30s}  {w:6.1f} x {h:5.1f} mm  ({n} markers)')

    print('Done.')


if __name__ == '__main__':
    main()
