#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Geometric fit check: do the daughter-side IDC/pin headers fit each PCB zone?

Imports the faceplate generator (Fusion stubbed) and uses its REAL coordinates:
pcb_zones() rectangles vs keepouts (pot bodies, toggles, VU windows+baffle,
screws, status LEDs). Headers = measured KiCad courtyards. Orientations 0/90
(diagonal noted as fallback only if straight fails).
"""
import importlib.util
import os
import sys
import types

# stub Fusion
adsk = types.ModuleType('adsk')
adsk.core = types.ModuleType('adsk.core')
adsk.fusion = types.ModuleType('adsk.fusion')
sys.modules['adsk'] = adsk
sys.modules['adsk.core'] = adsk.core
sys.modules['adsk.fusion'] = adsk.fusion

spec = importlib.util.spec_from_file_location(
    'fp', os.path.join(os.path.dirname(__file__), '..', '..', '..', 'main_module', 'faceplate',
                 'main_module_faceplate', 'main_module_faceplate.py'))
fp = importlib.util.module_from_spec(spec)
spec.loader.exec_module(fp)
p = fp.PARAMS

# Connectors mount on the BACK of the daughter PCBs (opposite the controls) —
# keepouts = through-pad fields, not front-side bodies. Toggles pierce the board plane.
POT_K = 12.0        # RK09L through-pad field width (3 pins + 2 lugs)
POT_KH = 8.0        # RK09L through-pad field height
TOG_K = 18.0        # NKK toggle nut/body keepout
LED_K = 6.0         # 3mm status LED keepout
VU_PAD_X = 9.0      # per VU column: LED pads + baffle wall strip width
SCREW_K = 2.0 * p.get('pcb_screw_clear', 3.0)

# ---- collect obstacles (faceplate coords)
obst = []           # (x0,y0,x1,y1,tag)


def add(x, y, w, h, tag):
    obst.append((x - w / 2, y - h / 2, x + w / 2, y + h / 2, tag))


for it in fp.left_block(p):
    add(it['x'], it['y'], POT_K, POT_KH, 'pot')
for it in fp.gain_leds(p):
    add(it['x'], it['y'], LED_K, LED_K, 'led')
for it in fp.eq_row(p):
    add(it['x'], it['y'], POT_K, POT_KH, 'pot')
pots, toggles, vus = fp.moses_bands(p)
for it in pots:
    add(it['x'], it['y'], POT_K, POT_KH, 'pot')
for it in toggles:
    add(it['x'], it['y'], TOG_K, TOG_K, 'toggle')
# moses VU columns as strips
s = p.get('moses_y_shift', 0.0)
y0 = p['vu_y0'] + s
y1 = y0 + (int(p['vu_count']) - 1) * p['vu_led_pitch']
for n in range(4):
    xc = p['moses_x0'] + n * p['moses_band_pitch']
    for dx in (p['vu_dx_a'], p['vu_dx_b']):
        obst.append((xc + dx - VU_PAD_X / 2, y0 - 3, xc + dx + VU_PAD_X / 2, y1 + 3, 'vu'))
for h in fp.moses_baffle_screw_holes(p):
    add(h['x'], h['y'], SCREW_K, SCREW_K, 'screw')
for h in fp.master_vu_screw_holes(p):
    add(h['x'], h['y'], SCREW_K, SCREW_K, 'screw')
# master/booth: knob + two horizontal VU bars + booth status LED
inner = p['master_cap_d'] / 2.0 + p['master_vu_gap'] + p['master_vu_w'] / 2.0
n_vu = int(p['master_vu_count'])
for kx, ky, has_led in ((p['master_x'], p['master_y'], False), (p['booth_x'], p['booth_y'], True)):
    add(kx, ky, POT_K, POT_KH, 'pot')
    bar_x0 = kx - inner - (n_vu - 1) * p['master_vu_pitch'] - p['master_vu_w'] / 2 - 1
    bar_x1 = kx - inner + p['master_vu_w'] / 2 + 1
    for by in (p['master_vu_level_y'], p['master_vu_gr_y']):
        obst.append((bar_x0, by - p['master_vu_h'] / 2 - 2, bar_x1, by + p['master_vu_h'] / 2 + 2, 'vu'))
    if has_led:
        add(kx + p['gain_led_dx'], ky + p['gain_led_dy'], LED_K, LED_K, 'led')

# ---- headers per zone (courtyard w x h, count)
H2x7, H2x5, H2x4, H1x5, H1x3 = (26.5, 10.0), (21.4, 10.0), (18.9, 10.0), (13.8, 3.6), (8.7, 3.6)
XH5, XH3 = (16.0, 6.8), (11.0, 6.8)   # JST-XH B5B / B3B
# Final plan (2026-07-17): box IDC everywhere it fits back-side; JST-XH for the small looms.
# Requires 3 faceplate-generator tweaks (daughter stories): returns zones +3mm wide,
# strip_idc_reserve 4.5->10 + moses_y_shift 22.5->27.5, EQ zones +8mm tall.
NEED = {'Input A': [H2x5], 'Input B': [H2x5], 'Input C': [H2x5], 'Input D': [H2x5],
        'Returns FX A': [H2x4], 'Returns FX B': [H2x4],
        'EQ 31-50': [XH5], 'EQ 63-125': [XH5], 'EQ 250-1k': [XH5], 'EQ 2k-4k': [XH5], 'EQ 8k-16k': [XH5],
        'Moses 0': [H2x7, H2x4], 'Moses 1': [H2x7, H2x4], 'Moses 2': [H2x7, H2x4], 'Moses 3': [H2x7, H2x4],
        'Master VU': [H2x7, XH3], 'Booth VU': [H2x7, XH5]}
MARGIN = 0.5        # header courtyard to obstacle / board edge


def overlaps(r, o):
    return not (r[2] <= o[0] or r[0] >= o[2] or r[3] <= o[1] or r[1] >= o[3])


def best_spot(zone, w, h, extra):
    zx0, zy0, zx1, zy1 = zone
    local = [o for o in obst if overlaps((zx0, zy0, zx1, zy1), o[:4])] + extra
    best = None
    x = zx0 + MARGIN
    while x + w <= zx1 - MARGIN + 1e-9:
        y = zy0 + MARGIN
        while y + h <= zy1 - MARGIN + 1e-9:
            r = (x, y, x + w, y + h)
            ok = True
            clear = 99.0
            for o in local:
                if overlaps((r[0] - MARGIN, r[1] - MARGIN, r[2] + MARGIN, r[3] + MARGIN), o[:4]):
                    ok = False
                    break
                dx = max(o[0] - r[2], r[0] - o[2], 0)
                dy = max(o[1] - r[3], r[1] - o[3], 0)
                clear = min(clear, max(dx, dy))
            if ok and (best is None or clear > best[0]):
                best = (clear, r)
            y += 0.5
        x += 0.5
    return best


zones = {name: (x0, y0, x1, y1) for name, x0, y0, x1, y1 in fp.pcb_zones(p)}
print(f'{"zone":14s} {"taille zone":14s} résultat')
for name, needs in NEED.items():
    z = zones[name]
    zw, zh = round(z[2] - z[0], 1), round(z[3] - z[1], 1)
    placedrects = []
    results = []
    for (w, h) in needs:
        cands = []
        for ww, hh, o in ((w, h, 'H'), (h, w, 'V')):
            b = best_spot(z, ww, hh, [(r[0], r[1], r[2], r[3], 'hdr') for r in placedrects])
            if b:
                cands.append((b[0], b[1], o))
        if cands:
            clear, r, o = max(cands)
            placedrects.append(r)
            results.append(f'{w:.0f}x{h:.0f} OK ({o}, marge {clear:.1f}mm)')
        else:
            results.append(f'{w:.0f}x{h:.0f} ✗ NE TIENT PAS DROIT (diagonale/coudé à étudier)')
    print(f'{name:14s} {zw}x{zh:6} {" | ".join(results)}')
