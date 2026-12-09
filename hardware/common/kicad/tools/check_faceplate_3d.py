#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Controle 3D des cartes filles contre la facade : ce que les controles 2D ne voient pas.

check_strip_rgb.py / check_moses_rgb.py comparent des POSITIONS (axes, LED) a la facade. Aucun
ne regarde les HAUTEURS. Or la tole est a pcb_gap = 10 mm au-dessus de chaque carte et c'est
la qu'on a trouve, le 2026-10-02, l'ergot anti-rotation des 65 RK09L qui entrait de 0,9 mm
dans la tole. Ce script pose chaque carte sous sa zone de facade, en 3D, avec les vrais
modeles STEP (export GLB de kicad-cli, le meme chemin que l'export MCAD), et verifie :

  1. tole       -- tout ce qui se trouve dans l'epaisseur de la tole passe par une decoupe
                   (trou rond, encoche d'ergot, fenetre VU), avec JEU >= 0,1 mm ;
  2. axes       -- chaque piece qui traverse un trou rond y est centree (<= 0,05 mm) ;
  3. baffles    -- baffles VU trois matieres (main_module/vu_baffle) : aucun composant dans le noir,
                   la doublure blanche, le chapeau ou le couvercle ; seule la cavite de chaque
                   alveole, sous le chapeau, est libre ; bouchon dans sa fenetre avec son jeu ;
  4. light guide-- la piece imprimee (main_module/light_guide) posee sur sa LED : jonc dans son
                   trou O3, aucun composant dedans. Saute si cadquery n'est pas installe.

Les cartes plus larges que leur zone (strips) sont recalees sur l'axe de RV1 : ce sont les
ecrous des pots qui tiennent la carte, pas le bord de zone.

    python hardware/common/kicad/tools/check_faceplate_3d.py
kicad-cli : $KICAD_CLI, sinon les emplacements Windows / macOS habituels.
"""
import importlib.util
import json
import math
import os
import shutil
import struct
import subprocess
import sys
import tempfile

import numpy as np

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..', '..', '..'))
PCB = os.path.join(ROOT, 'hardware', 'main_module', 'pcb')
FP_PY = os.path.join(ROOT, 'hardware', 'main_module', 'faceplate', 'main_module_faceplate',
                     'main_module_faceplate.py')
LG_DIR = os.path.join(ROOT, 'hardware', 'main_module', 'light_guide')

BOARD = {**{f'Input {c}': 'input_strip_rgb' for c in 'ABCD'},
         'Returns FX A': 'fx_returns_rgb', 'Returns FX B': 'fx_returns_rgb',
         'EQ 31-50': 'eq_block', 'EQ 63-125': 'eq_block', 'EQ 250-1k': 'eq_block',
         'EQ 2k-4k': 'eq_block_2band', 'EQ 8k-16k': 'eq_block_2band',
         **{f'Moses {i}': 'moses_band_rgb' for i in range(4)},
         'Master VU': 'vu_strip_rgb', 'Booth VU': 'vu_strip_rgb'}
# status LED that carries a light guide, per board (Master VU has no hole: skipped by geometry)
GUIDE_LED = {'input_strip_rgb': 'D1', 'fx_returns_rgb': 'D1', 'vu_strip_rgb': 'D37'}
CLEAR = 0.1          # minimum clearance to any cut edge
AXIS_TOL = 0.05


def kicad_cli():
    for c in (os.environ.get('KICAD_CLI'), shutil.which('kicad-cli'),
              r'C:\Program Files\KiCad\10.0\bin\kicad-cli.exe',
              r'C:\Program Files\KiCad\9.0\bin\kicad-cli.exe',
              os.path.expanduser('~/Applications/KiCad/KiCad.app/Contents/MacOS/kicad-cli'),
              '/Applications/KiCad/KiCad.app/Contents/MacOS/kicad-cli'):
        if c and os.path.exists(c):
            return c
    sys.exit('kicad-cli introuvable : definis KICAD_CLI')


def load_glb(path):
    """{reference: Nx3 vertices in mm, KiCad frame (x, y down) + height}, board key '_PCB'."""
    b = open(path, 'rb').read()
    n = struct.unpack('<I', b[12:16])[0]
    j = json.loads(b[20:20 + n])
    binoff = 20 + n + 8

    def mat(nd):
        if 'matrix' in nd:
            return np.array(nd['matrix']).reshape(4, 4).T
        t = nd.get('translation', [0, 0, 0]); x, y, z, w = nd.get('rotation', [0, 0, 0, 1])
        s = nd.get('scale', [1, 1, 1])
        R = np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                      [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                      [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])
        T = np.eye(4); T[:3, :3] = R * np.array(s); T[:3, 3] = t
        return T

    out = {}

    def walk(i, M, ref):
        nd = j['nodes'][i]; M = M @ mat(nd)
        name = nd.get('name')
        if ref is None and name and not name.startswith('=>') and i != 0:
            ref = name
        if 'mesh' in nd:
            mesh = j['meshes'][nd['mesh']]
            key = '_PCB' if (mesh.get('name') or '').endswith('_PCB') else ref
            if key and not (mesh.get('name') or '').endswith('_pad'):
                for prim in mesh['primitives']:
                    a = j['accessors'][prim['attributes']['POSITION']]
                    bv = j['bufferViews'][a['bufferView']]
                    o = binoff + bv.get('byteOffset', 0) + a.get('byteOffset', 0)
                    v = np.frombuffer(b[o:o + a['count'] * 12], dtype='<f4').reshape(-1, 3)
                    out.setdefault(key, []).append((np.c_[v, np.ones(len(v))] @ M.T)[:, :3] * 1000)
        for c in nd.get('children', []):
            walk(c, M, ref)

    for r in j['scenes'][0]['nodes']:
        walk(r, np.eye(4), None)
    out = {k: np.vstack(v) for k, v in out.items()}
    top = out['_PCB'][:, 1].max()
    # -> columns: kicad x, kicad y, height above the PCB top face
    return {k: np.c_[v[:, 0], v[:, 2], v[:, 1] - top] for k, v in out.items()}


def footprint_positions(board_path):
    """{ref: (x, y, rot)} straight from the .kicad_pcb text (no pcbnew needed)."""
    import re
    s = open(board_path, encoding='utf8').read()
    pos = {}
    for m in re.finditer(r'\n\t\(footprint "[^"]+"\n(.*?)\n\t\)(?=\n)', s, re.S):
        blk = m.group(1)
        at = re.search(r'^\t\t\(at ([-\d.]+) ([-\d.]+)(?: ([-\d.]+))?\)', blk, re.M)
        ref = re.search(r'\(property "Reference" "([^"]+)"', blk)
        if at and ref:
            pos[ref.group(1)] = (float(at.group(1)), float(at.group(2)), float(at.group(3) or 0))
    return pos


def light_guide_points():
    """Light guide surface points + an inside() test, in its own frame (LED centre, model +Y =
    KiCad -y), or None without cadquery."""
    try:
        import cadquery as cq
    except ImportError:
        return None
    sys.path.insert(0, LG_DIR)
    from gen_light_guide import build
    solid = build().val()
    verts, _tris = solid.tessellate(0.02, 0.2)
    pts = np.array([(v.x, v.y, v.z) for v in verts])
    return pts, (lambda x, y, z: solid.isInside(cq.Vector(x, y, z), 1e-3)), solid.BoundingBox()


def main():
    spec = importlib.util.spec_from_file_location('fp', FP_PY)
    panel = importlib.util.module_from_spec(spec); spec.loader.exec_module(panel)
    p = panel.PARAMS
    gap, plate = p['pcb_gap'], p['plate_t']
    zones = {z[0]: z[1:] for z in panel.pcb_zones(p)}
    cut = panel.cut_features(p)
    rounds = [(it['x'], it['y'], d / 2) for items, d in cut['circles'] for it in items]
    rounds += [(it['x'], it['y'], p['pot_hole_d'] / 2) for it in cut['pot_holes']]
    hw, R = p['pot_lug_notch_w'] / 2, p['pot_lug_notch_r']
    notches = [(it['x'] - hw, it['y'] - R, it['x'] + hw, it['y']) for it in cut['pot_holes']]
    # EQ pots with eq_lug_notch False get a round hole: their lug is CUT OFF at assembly. The vendor
    # model still carries it, so its volume (the would-be notch, 0.5 mm margin) is simply removed.
    lugs_cut = [] if p.get('eq_lug_notch', True) else \
        [(it['x'] - hw - 0.5, it['y'] - R - 0.5, it['x'] + hw + 0.5, it['y'] - p['pot_hole_d'] / 2 + 0.3)
         for it in panel.eq_row(p)]
    windows = [(w['x'] - w['w'] / 2, w['y'] - w['h'] / 2, w['x'] + w['w'] / 2, w['y'] + w['h'] / 2)
               for w in cut['windows']]
    baffles = baffle_walls(panel, p, cut)
    guide = light_guide_points()

    cli = kicad_cli()
    tmp = tempfile.mkdtemp(prefix='nexus_fp3d_')
    meshes, fps = {}, {}
    fails, axes = [], []
    try:
        for board in sorted(set(BOARD.values())):
            src = os.path.join(PCB, board, board + '.kicad_pcb')
            out = os.path.join(tmp, board + '.glb')
            subprocess.run([cli, 'pcb', 'export', 'glb', '-f', '-o', out, src],
                           check=True, capture_output=True)
            meshes[board] = load_glb(out)
            fps[board] = footprint_positions(src)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)

    for zname, (x0, y0, x1, y1) in zones.items():
        board = BOARD[zname]
        parts = dict(meshes[board])
        # register on RV1's bushing (11..17 mm: the threaded part, pure cylinder)
        v = parts['RV1']; b = (v[:, 2] > 11) & (v[:, 2] < 17)
        ax, ay = x0 + (v[b, 0].min() + v[b, 0].max()) / 2, y1 - (v[b, 1].min() + v[b, 1].max()) / 2
        hx, hy, _r = min(rounds, key=lambda c: math.hypot(c[0] - ax, c[1] - ay))
        sx, sy = hx - ax, hy - ay
        face = lambda X, Y: (x0 + X + sx, y1 - Y + sy)

        # the light guide rides on its status LED, wherever the plate has a hole above it
        led = GUIDE_LED.get(board)
        if guide is not None and led:
            lx, ly, _rot = fps[board][led]
            fx_, fy_ = face(lx, ly)
            if any(math.hypot(fx_ - cx, fy_ - cy) < r for cx, cy, r in rounds):
                gp = guide[0]
                parts['LIGHT_GUIDE'] = np.c_[lx + gp[:, 0], ly - gp[:, 1], gp[:, 2]]
                check_guide_against_parts(zname, guide, parts, lx, ly, fails)

        for ref, V in parts.items():
            if ref == '_PCB':
                continue
            fx, fy = face(V[:, 0], V[:, 1]); h = V[:, 2]
            # 1. inside the plate thickness: must be inside a cut, with CLEAR to its edge
            inp = (h > gap + 0.1) & (h < gap + plate)
            if inp.any():
                X, Y = fx[inp], fy[inp]
                ok = np.zeros(len(X), bool)
                for cx, cy, r in rounds:
                    ok |= np.hypot(X - cx, Y - cy) <= r - CLEAR
                for a0, b0, a1, b1 in notches:
                    ok |= (X >= a0 + CLEAR) & (X <= a1 - CLEAR) & (Y >= b0 + CLEAR) & (Y <= b1)
                for a0, b0, a1, b1 in windows:
                    ok |= (X >= a0) & (X <= a1) & (Y >= b0) & (Y <= b1)
                if ref.startswith('RV'):
                    for a0, b0, a1, b1 in lugs_cut:
                        ok |= (X >= a0) & (X <= a1) & (Y >= b0) & (Y <= b1)
                if not ok.all():
                    k = np.argmax(~ok)
                    fails.append(f'{zname} {ref} : {int((~ok).sum())} sommets dans la tole hors decoupe '
                                 f'(ou a moins de {CLEAR} mm d un bord), ex. facade ({X[k]:.2f}, {Y[k]:.2f})')
            # 2. centred in its round hole
            thr = (h > gap + 0.2) & (h < gap + plate + 5)
            for cx, cy, r in rounds:
                sel = thr & (np.hypot(fx - cx, fy - cy) < r + 0.02)
                if sel.sum() > 4:
                    ex = math.hypot((fx[sel].min() + fx[sel].max()) / 2 - cx,
                                    (fy[sel].min() + fy[sel].max()) / 2 - cy)
                    jeu = r - np.hypot(fx[sel] - cx, fy[sel] - cy).max()
                    axes.append((zname, ref, ex, jeu, 2 * r))
                    if ex > AXIS_TOL:
                        fails.append(f'{zname} {ref} : axe a {ex:.3f} mm du centre du trou O{2 * r:.1f}')
            # 3. baffles : matiere pleine partout sous le couvercle, sauf la cavite des alveoles
            #    sous le plafond translucide (ceil_z0) -- doublure blanche comprise dans la matiere --, et
            #    l'alveole entiere sous le pied des doublures (lining_z0), ou la LED est entre les murs noirs
            low = h < gap - p['baffle_clear']
            for outer, cavities, screws, cap_z0, cells, lining_z0 in baffles:
                X, Y, H = fx[low], fy[low], h[low]
                wall = np.zeros(len(X), bool)
                for a0, b0, a1, b1 in outer:
                    wall |= (X > a0) & (X < a1) & (Y > b0) & (Y < b1)
                free = np.zeros(len(X), bool)
                for a0, b0, a1, b1 in cavities:
                    free |= (X >= a0) & (X <= a1) & (Y >= b0) & (Y <= b1)
                wall &= ~(free & (H < cap_z0))
                for a0, b0, a1, b1 in cells:            # sous les doublures : l'alveole entiere, murs noirs seuls
                    wall &= ~((X >= a0) & (X <= a1) & (Y >= b0) & (Y <= b1) & (H < lining_z0))
                for cx, cy, r in screws:
                    wall &= np.hypot(X - cx, Y - cy) > r
                if wall.any():
                    fails.append(f'{zname} {ref} : dans la matiere d un baffle VU ({int(wall.sum())} sommets)')

    print('== %d zones, %d passages dans un trou rond' % (len(zones), len(axes)))
    for d in sorted({a[4] for a in axes}):
        sub = [a for a in axes if a[4] == d]
        print('   O%-5.1f %3d pieces  ecart axe max %.3f mm  jeu radial min %.2f mm'
              % (d, len(sub), max(a[2] for a in sub), min(a[3] for a in sub)))
    if guide is None:
        print('   (light guide non verifie : cadquery absent)')
    if fails:
        print('\nECHEC')
        for f in fails:
            print('  ', f)
        sys.exit(1)
    print('\nTOUT EST CONFORME')


def baffle_walls(panel, p, cut):
    """(outer rects incl. screw lugs, free cavities, screw holes, ceil_z0) of every VU baffle, plate
    coords -- from panel.vu_baffles(), the same geometry as main_module/vu_baffle/gen_vu_baffle.py.
    Also checks each lining/ceiling against its plate window (clearance, centring)."""
    out = []
    z = panel.vu_baffle_stack(p)
    t, cap_z0 = z['cavity_inset'], z['ceil_z0']      # free cavity : cell minus fit gap minus lining
    wins = {(round(w['x'], 3), round(w['y'], 3)): (w['w'], w['h']) for w in cut['windows']}
    for b in panel.vu_baffles(p):
        cav = [(cx - cw / 2 + t, cy - ch / 2 + t, cx + cw / 2 - t, cy + ch / 2 - t) for cx, cy, cw, ch in b['cells']]
        for cx, cy, w, h in b['windows']:
            cutw = wins.get((round(cx, 3), round(cy, 3)))
            assert cutw and abs(cutw[0] - w) < 1e-6 and abs(cutw[1] - h) < 1e-6, f"{b['name']} : doublure sans sa fenetre en ({cx:.2f}, {cy:.2f})"
        assert p['baffle_win_clear'] >= CLEAR, 'doublure de baffle trop juste dans sa fenetre'
        cells = [(cx - cw / 2, cy - ch / 2, cx + cw / 2, cy + ch / 2) for cx, cy, cw, ch in b['cells']]
        out.append((b['outer'], cav, b['screws'], cap_z0, cells, z['lining_z0']))
    return out


def check_guide_against_parts(zname, guide, parts, lx, ly, fails):
    _pts, inside, bb = guide
    for ref, V in parts.items():
        if ref in ('_PCB', 'LIGHT_GUIDE'):
            continue
        gx, gy, gz = V[:, 0] - lx, -(V[:, 1] - ly), V[:, 2]
        m = (gx > bb.xmin) & (gx < bb.xmax) & (gy > bb.ymin) & (gy < bb.ymax) & (gz > bb.zmin) & (gz < bb.zmax)
        hits = sum(inside(x, y, z) for x, y, z in np.c_[gx[m], gy[m], gz[m]])
        if hits:
            fails.append(f'{zname} light guide : {hits} sommets de {ref} dans la piece')


if __name__ == '__main__':
    main()
