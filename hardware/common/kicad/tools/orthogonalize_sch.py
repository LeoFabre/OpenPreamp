#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""orthogonalize_sch.py — replace diagonal wires with H/V L-bends, pin-safely.

Post-processor for MCP/script-generated KiCad schematics whose wires are drawn
as direct diagonals. Each diagonal (x1,y1)->(x2,y2) becomes two segments through
a corner ((x1,y2) or (x2,y1)); electrically identical (endpoints unchanged) IF
no new segment passes through a pin point or another wire's endpoint (KiCad
connects a wire endpoint lying on a segment, and a segment crossing a pin end).
The corner is therefore chosen against the full set of "critical points":
every symbol pin position (recomputed standalone from the file's embedded
lib_symbols, with the library->schematic Y flip) plus every wire endpoint.
If neither L-corner is safe, a Z (3 segments) is searched on a 2.54 grid;
if nothing safe is found the wire stays diagonal and is reported.

Usage:  python3 orthogonalize_sch.py <file.kicad_sch>          # in place
ALWAYS gate afterwards:  kicad-cli sch erc  +  netlist membership diff
(net membership before/after must be identical).
"""
import re
import sys
import uuid

EPS = 0.02
GRID = 2.54


def parse_lib_pins(s):
    """lib symbol name -> [(x, y_lib, number), ...] from embedded lib_symbols."""
    libs = {}
    # lib symbol blocks start: (symbol "Lib:Name" ... ; instances start: (symbol (lib_id
    for m in re.finditer(r'\(symbol "([^"]+)"', s):
        name = m.group(1)
        if ':' not in name:
            continue  # sub-units are nested under the top lib symbol
        start = m.start()
        depth, i = 0, start
        while i < len(s):
            if s[i] == '(':
                depth += 1
            elif s[i] == ')':
                depth -= 1
                if depth == 0:
                    break
            i += 1
        block = s[start:i + 1]
        pins = []
        for pm in re.finditer(
                r'\(pin \w+ \w+ \(at ([\d.-]+) ([\d.-]+) [\d.-]+\).*?\(number "([^"]+)"',
                block, re.S):
            pins.append((float(pm.group(1)), float(pm.group(2)), pm.group(3)))
        libs[name] = pins
    return libs


def parse_instances(s):
    """[(lib_id, x, y, rot)] for every placed symbol instance."""
    return [(m.group(1), float(m.group(2)), float(m.group(3)), float(m.group(4)))
            for m in re.finditer(
                r'\(symbol \(lib_id "([^"]+)"\) \(at ([\d.-]+) ([\d.-]+) ([\d.-]+)\)', s)]


def pin_points(s):
    libs = parse_lib_pins(s)
    pts = set()
    for lib_id, sx, sy, rot in parse_instances(s):
        for px, py, _num in libs.get(lib_id, []):
            if rot == 0:
                x, y = sx + px, sy - py          # library Y is up, schematic Y is down
            elif rot == 180:
                x, y = sx - px, sy + py
            elif rot == 90:
                x, y = sx + py, sy + px
            elif rot == 270:
                x, y = sx - py, sy - px
            else:
                continue
            pts.add((round(x, 2), round(y, 2)))
    return pts


def parse_wires(s):
    return [((float(m.group(1)), float(m.group(2))),
             (float(m.group(3)), float(m.group(4))), m.group(0))
            for m in re.finditer(
                r'\(wire \(pts \(xy ([\d.-]+) ([\d.-]+)\) \(xy ([\d.-]+) ([\d.-]+)\)\)'
                r' \(stroke \(width [\d.]+\) \(type \w+\)\) \(uuid "[^"]+"\)\)', s)]


def seg_hits(a, b, crit, exclude):
    """True if H/V segment a->b passes through (interior) any critical point."""
    (x1, y1), (x2, y2) = a, b
    for p in crit:
        if p in exclude:
            continue
        px, py = p
        if abs(y1 - y2) < EPS and abs(py - y1) < EPS:            # horizontal
            if min(x1, x2) + EPS < px < max(x1, x2) - EPS:
                return True
        elif abs(x1 - x2) < EPS and abs(px - x1) < EPS:          # vertical
            if min(y1, y2) + EPS < py < max(y1, y2) - EPS:
                return True
    return False


def corner_ok(c, crit):
    return all(abs(c[0] - px) > EPS or abs(c[1] - py) > EPS for px, py in crit)


def wire_sexpr(a, b):
    return (f'(wire (pts (xy {a[0]:g} {a[1]:g}) (xy {b[0]:g} {b[1]:g})) '
            f'(stroke (width 0) (type default)) (uuid "{uuid.uuid4()}"))')


def main(path):
    s = open(path).read()
    pins = pin_points(s)
    wires = parse_wires(s)
    endpoints = set()
    for a, b, _t in wires:
        endpoints.add((round(a[0], 2), round(a[1], 2)))
        endpoints.add((round(b[0], 2), round(b[1], 2)))
    crit = pins | endpoints

    converted, kept = 0, 0
    for a, b, text in wires:
        if abs(a[0] - b[0]) < EPS or abs(a[1] - b[1]) < EPS:
            continue                                            # already H/V
        own = {(round(a[0], 2), round(a[1], 2)), (round(b[0], 2), round(b[1], 2))}
        segs = None
        for c in ((a[0], b[1]), (b[0], a[1])):                  # two L corners
            cr = (round(c[0], 2), round(c[1], 2))
            if corner_ok(cr, crit) and not seg_hits(a, c, crit, own) \
                    and not seg_hits(c, b, crit, own):
                segs = [(a, c), (c, b)]
                break
        if segs is None:                                        # try Z channels
            for k in range(1, 21):
                for off in (k * GRID, -k * GRID):
                    my = round((a[1] + b[1]) / 2 + off, 2)      # H-V-H via y=my
                    c1, c2 = (a[0], my), (b[0], my)
                    if (corner_ok(c1, crit) and corner_ok(c2, crit)
                            and not seg_hits(a, c1, crit, own)
                            and not seg_hits(c1, c2, crit, own)
                            and not seg_hits(c2, b, crit, own)):
                        segs = [(a, c1), (c1, c2), (c2, b)]
                        break
                if segs:
                    break
        if segs is None:
            kept += 1
            continue
        repl = ' '.join(wire_sexpr(p, q) for p, q in segs)
        s = s.replace(text, repl, 1)
        for p, q in segs:                                       # new endpoints matter too
            crit.add((round(p[0], 2), round(p[1], 2)))
            crit.add((round(q[0], 2), round(q[1], 2)))
        converted += 1

    open(path, 'w').write(s)
    print(f"pins={len(pins)} wires={len(wires)} converted={converted} kept_diagonal={kept}")
    return 0 if kept == 0 else 1


if __name__ == '__main__':
    sys.exit(main(sys.argv[1]))
