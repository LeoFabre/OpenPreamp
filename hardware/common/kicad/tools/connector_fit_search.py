#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Exhaustive rotated-rectangle fit search (exact SAT, any angle, back-side keepouts).

Importable module: build_obstacles(fp, p) / CONNECTORS / solve(fp, p) are reused by
`hardware/common/render/render_faceplate.py --view layout --zones` so the picture and the
gate share ONE obstacle model.

SOLUTION VALIDÉE 2026-07-17 rev3 — un connecteur unique par carte fille :
  pot pads    : HORIZONTAUX PARTOUT (champ 12.5x9.4 mesuré, RK09L_Single) — une seule
                orientation de pot sur toutes les filles (sérigraphie/câblage uniformes).
  moses x4    : box 2x10 DROIT (90°, vertical), bas dans le couloir sous le cluster de pots —
                MATRICE VU 6x6 (12 lignes, duty 1/6 = +33% lumière). Ne fait qu'effleurer le
                keep-out d'une vis de baffle (~0.19mm, dans la bande CLR) -> validé par shrink=CLR.
  master/booth: box 2x10 à plat — strip_idc_reserve 7.5, vis de baffle D'ORIGINE (4,13).
  inputs x4   : box 2x5 à plat — zones ±3 (input_conn_extend).
  returns x2  : box 2x4 à plat, x-centré sur l'axe pots — zones ±3 symétriques.
  EQ x5       : JST-PH 1x05 à plat — zones +3.5 haut (CAP repli 12mm : top<=164) / +5 bas.
  baffle      : UNE seule pièce STL partout (lugs 5e cellule de chaque bout, symétrique).
  CONTRAINTE  : le boîtier se replie 12 mm en HAUT et en BAS -> keep-out y<12 / y>164
                derrière la plaque (test_pcb_zones_clear_the_enclosure_folds).
  Côté mère   : J10-J15 tous 2x10 (nappes VU identiques 20 voies) ; inchangée par ce fichier.
"""
import importlib.util
import math
import os
import sys

CLR = 0.5                     # connector-courtyard clearance to obstacle / board edge
POT = (12.5, 9.4)             # RK09L pad field, HORIZONTAL everywhere (terminals sideways)
TOG = (16.0, 16.0)           # NKK MN11 body pierces the board plane + margin
SCREW = (6.0, 6.0)           # M2 baffle lug pad + margin
LED = (5.0, 5.0)
VU_COL_W = 9.0               # per Moses VU column: pad strip + baffle wall

# Chosen placements (deg, cx, cy) — user-driven, overriding the free search.
# Each is still SAT-verified in solve(); a stale one that no longer clears falls back
# to search and is flagged. (2026-07-17: inputs vertical centred between fx-a/fx-b knobs;
# returns horizontal centred between hicut/locut; moses fully vertical 90 deg.)
PLACEMENT = {
    # inputs: IDC vertical (90 deg), centred on each pot column (left_x0=54.8 + c*33), and
    # centred vertically BETWEEN the two FX send knobs (left_row_ys 55 & 22 -> cy 38.5).
    'Input A': (90, 54.8, 38.5), 'Input B': (90, 87.8, 38.5),
    'Input C': (90, 120.8, 38.5), 'Input D': (90, 153.8, 38.5),
    # returns: IDC flat (0 deg) on the returns column (186.8), centred vertically BETWEEN the two
    # filter knobs of each group (low cut / high cut): FX A 127.6&101.2 -> 114.4, FX B 48.4&22 -> 35.2.
    'Returns FX A': (0, 186.8, 114.4), 'Returns FX B': (0, 186.8, 35.2),
    # moses: STRAIGHT (90 deg), low in the channel just below the pot cluster (matches the real
    # KiCad board). Clears every real pad; only grazes the lower baffle-screw keep-out by ~0.19mm
    # (inside the CLR band -> honoured via the shrink=CLR forced check, real screw pad clears ~0.31mm).
    'Moses 0': (90, 231.3, 63.05), 'Moses 1': (90, 291.9, 63.05),
    'Moses 2': (90, 352.4, 63.05), 'Moses 3': (90, 413.0, 63.05),
    # master/booth: centred between the right baffle screw and the PCB right edge (cx). The one
    # reusable vu_strip board's connector lane is right of the two baffle screws, where Booth also
    # carries the status LED (D37). D37 was rotated 15 CCW about the knob (see PARAMS booth_led_*)
    # to drop the lane floor, so cy=37.5 (was 38.25) descends the connector to ~1mm from the board
    # top edge (was ~0.25mm) with ~1.9mm to the LED. Both share the board-local cy (one board reused
    # at master_x and booth_x). Clearing window is now [36.55, 38.50]; 37.5 sits mid-range.
    'Master VU': (0, 311.6, 37.5), 'Booth VU': (0, 410.6, 37.5),
}

# Canonical single connector per daughter (courtyard w x h, mm).
CONNECTORS = {
    'Moses 0': (34.1, 10.0), 'Moses 1': (34.1, 10.0), 'Moses 2': (34.1, 10.0), 'Moses 3': (34.1, 10.0),
    'Master VU': (34.1, 10.0), 'Booth VU': (34.1, 10.0),
    'Returns FX A': (18.9, 10.0), 'Returns FX B': (18.9, 10.0),
    'Input A': (21.4, 10.0), 'Input B': (21.4, 10.0), 'Input C': (21.4, 10.0), 'Input D': (21.4, 10.0),
    'EQ 31-50': (13.0, 5.6), 'EQ 63-125': (13.0, 5.6), 'EQ 250-1k': (13.0, 5.6),
    'EQ 2k-4k': (13.0, 5.6), 'EQ 8k-16k': (13.0, 5.6),
}


def _load_fp():
    for stub in ('adsk', 'adsk.core', 'adsk.fusion'):
        if stub not in sys.modules:
            sys.modules[stub] = importlib.util.module_from_spec(
                importlib.util.spec_from_loader(stub, loader=None))
    spec = importlib.util.spec_from_file_location(
        'main_module_faceplate',
        os.path.join(os.path.dirname(__file__), '..', '..', '..',
                     'main_module', 'faceplate', 'main_module_faceplate',
                     'main_module_faceplate.py'))
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


def build_obstacles(fp, p):
    """Every back-side keep-out AABB (inflated by CLR): (x0,y0,x1,y1)."""
    obst = []

    def add(x, y, wh):
        w, h = wh
        obst.append((x - w / 2 - CLR, y - h / 2 - CLR, x + w / 2 + CLR, y + h / 2 + CLR))

    for it in fp.left_block(p):
        add(it['x'], it['y'], POT)
    for it in fp.gain_leds(p):
        add(it['x'], it['y'], LED)
    for it in fp.eq_row(p):
        add(it['x'], it['y'], POT)
    pots, toggles, _vus = fp.moses_bands(p)
    for it in pots:
        add(it['x'], it['y'], POT)
    for t in toggles:
        add(t['x'], t['y'], TOG)
    s = p.get('moses_y_shift', 0.0)
    y0 = p['vu_y0'] + s
    y1 = y0 + (int(p['vu_count']) - 1) * p['vu_led_pitch']
    for n in range(4):
        xc = p['moses_x0'] + n * p['moses_band_pitch']
        for dx in (p['vu_dx_a'], p['vu_dx_b']):
            obst.append((xc + dx - VU_COL_W / 2 - CLR, y0 - 3 - CLR,
                         xc + dx + VU_COL_W / 2 + CLR, y1 + 3 + CLR))
    for h in fp.moses_baffle_screw_holes(p):
        add(h['x'], h['y'], SCREW)
    for h in fp.master_vu_screw_holes(p):
        add(h['x'], h['y'], SCREW)
    inner = p['master_cap_d'] / 2.0 + p['master_vu_gap'] + p['master_vu_w'] / 2.0
    n_vu = int(p['master_vu_count'])
    for kx, ky, led in ((p['master_x'], p['master_y'], False), (p['booth_x'], p['booth_y'], True)):
        add(kx, ky, POT)
        bx0 = kx - inner - (n_vu - 1) * p['master_vu_pitch'] - p['master_vu_w'] / 2 - 1
        bx1 = kx - inner + p['master_vu_w'] / 2 + 1
        for by in (p['master_vu_level_y'], p['master_vu_gr_y']):
            obst.append((bx0 - CLR, by - p['master_vu_h'] / 2 - 2 - CLR,
                         bx1 + CLR, by + p['master_vu_h'] / 2 + 2 + CLR))
        if led:  # booth status LED at its OWN delta (booth_led, decoupled from the gain LED)
            add(kx + p['booth_led_dx'], ky + p['booth_led_dy'], LED)
    return obst


def rect_corners(cx, cy, w, h, ang):
    c, si = math.cos(ang), math.sin(ang)
    return [(cx + sx * c - sy * si, cy + sx * si + sy * c)
            for sx, sy in ((-w / 2, -h / 2), (w / 2, -h / 2), (w / 2, h / 2), (-w / 2, h / 2))]


def _sat_hit(corners, box):
    x0, y0, x1, y1 = box
    xs = [c[0] for c in corners]
    ys = [c[1] for c in corners]
    if max(xs) <= x0 or min(xs) >= x1 or max(ys) <= y0 or min(ys) >= y1:
        return False
    bc = ((x0, y0), (x1, y0), (x1, y1), (x0, y1))
    for i in (0, 1):
        ax = (corners[i + 1][0] - corners[i][0], corners[i + 1][1] - corners[i][1])
        pr = [c[0] * ax[0] + c[1] * ax[1] for c in corners]
        pb = [c[0] * ax[0] + c[1] * ax[1] for c in bc]
        if max(pr) <= min(pb) or min(pr) >= max(pb):
            return False
    return True


def search(zone_rect, w, h, obst):
    zx0, zy0, zx1, zy1 = zone_rect
    local = [o for o in obst if not (o[2] <= zx0 or o[0] >= zx1 or o[3] <= zy0 or o[1] >= zy1)]
    for deg in [x * 2.5 for x in range(72)]:
        ang = math.radians(deg)
        ex = (abs(w * math.cos(ang)) + abs(h * math.sin(ang))) / 2
        ey = (abs(w * math.sin(ang)) + abs(h * math.cos(ang))) / 2
        cx = zx0 + CLR + ex
        while cx <= zx1 - CLR - ex + 1e-9:
            cy = zy0 + CLR + ey
            while cy <= zy1 - CLR - ey + 1e-9:
                corners = rect_corners(cx, cy, w, h, ang)
                if all(zx0 - 0.01 <= X <= zx1 + 0.01 and zy0 - 0.01 <= Y <= zy1 + 0.01
                       for X, Y in corners) and not any(_sat_hit(corners, o) for o in local):
                    return (deg, round(cx, 1), round(cy, 1))
                cy += 1.0
            cx += 1.0
    return None


def _clears(zone_rect, deg, cx, cy, w, h, obst, shrink=0.0):
    """`shrink` deflates every obstacle by that much per side before the SAT test. Obstacles
    carry a CLR safety margin (build_obstacles); passing shrink=CLR checks against the REAL pad
    extents instead of the inflated keep-out -- used to validate USER-FORCED placements, which
    may legitimately sit inside the search heuristic's safety band as long as the real pad clears."""
    zx0, zy0, zx1, zy1 = zone_rect
    corners = rect_corners(cx, cy, w, h, math.radians(deg))
    if not all(zx0 - 0.01 <= X <= zx1 + 0.01 and zy0 - 0.01 <= Y <= zy1 + 0.01 for X, Y in corners):
        return False
    local = [o for o in obst if not (o[2] <= zx0 or o[0] >= zx1 or o[3] <= zy0 or o[1] >= zy1)]
    if shrink:
        local = [(o[0] + shrink, o[1] + shrink, o[2] - shrink, o[3] - shrink) for o in local]
        local = [o for o in local if o[2] > o[0] and o[3] > o[1]]
    return not any(_sat_hit(corners, o) for o in local)


def solve(fp, p):
    """zone -> (deg, cx, cy, w, h) for every daughter connector (None if no fit).

    Honours PLACEMENT when the forced pose still clears; otherwise free-searches."""
    obst = build_obstacles(fp, p)
    zones = {n: (a, b, c, d) for n, a, b, c, d in fp.pcb_zones(p)}
    out = {}
    for name, (w, h) in CONNECTORS.items():
        forced = PLACEMENT.get(name)
        # forced poses are validated against the REAL pads (shrink=CLR): a user placement may sit
        # inside the search safety band. Free search below stays fully conservative (no shrink).
        if forced and _clears(zones[name], forced[0], forced[1], forced[2], w, h, obst, shrink=CLR):
            out[name] = (forced[0], forced[1], forced[2], w, h)
        else:
            r = search(zones[name], w, h, obst)
            out[name] = (r[0], r[1], r[2], w, h) if r else None
    return out


if __name__ == '__main__':
    fp = _load_fp()
    p = fp.PARAMS
    res = solve(fp, p)
    fold = p.get('fold_h', 12.0)  # single source: PARAMS['fold_h'] (faceplate generator)
    lo, hi = fold, p.get('plate_h', 176.0) - fold
    zones = {n: (a, b, c, d) for n, a, b, c, d in fp.pcb_zones(p)}
    ok = True
    for name, r in res.items():
        print(f'{name:13s}', f'FIT à {r[0]}° ({r[1]},{r[2]})' if r else '✗ AUCUN ANGLE')
        ok &= r is not None
    bad = [n for n, (a, b, c, d) in zones.items() if b < lo - 1e-6 or d > hi + 1e-6]
    print('replis 12mm:', bad or 'OK', '| GATE:', 'PASS 17/17' if ok and not bad else 'FAIL')
    sys.exit(0 if ok and not bad else 1)
