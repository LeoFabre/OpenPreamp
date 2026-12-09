#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Routeur A* generique pour une petite carte 2 couches : recto pistes, verso plan GND.

    ~/Applications/KiCad/KiCad.app/Contents/Frameworks/Python.framework/Versions/3.9/bin/python3 \\
        hardware/common/kicad/tools/route_generic.py <carte.kicad_pcb> [--out f.kicad_pcb] \\
            [--wide NET1,NET2] [--first NET1,NET2] [--lg X,Y,R] [--edge 0.35] [--stitch 6]

Il RASE tout le routage existant et repart de zero. Deterministe.

Politique : TOUT au recto, le verso est le plan GND. Chaque pastille GND CMS recoit un via
vers le plan ; les pastilles GND traversantes s'y raccordent d'elles-memes. Chaque autre net
est route en chaine plus-proche-voisin depuis sa pastille de connecteur (J*), sinon depuis
sa premiere pastille. Les nets de --wide (rails) sont poses en 0,5 mm et en premier ; --first
impose un ordre de priorite. Les couloirs de masse des IDC (route_vu_chain.py) sont repris.

Sert aux cartes EQ (2 et 3 bandes, spec CEM : 100 nF de curseur en traversant) et a la
carte can_port. Une liaison qui echoue est listee et le code de sortie vaut 1.
"""
import collections
import math
import os
import sys
import time

import pcbnew

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import strip_grid
from strip_grid import build, astar, to_tracks, configure, VIA_D, VIA_DRILL, G
from board_edit import remove as brd_remove

args = sys.argv[1:]
SRC = [a for a in args if a.endswith('.kicad_pcb') and not a.startswith('--')][0]
DST = args[args.index('--out') + 1] if '--out' in args else SRC
WIDE = set(args[args.index('--wide') + 1].split(',')) if '--wide' in args else {'/+5V', '/+3V3', '+5V', '+3V3', '/+5V_OUT'}
FIRST = args[args.index('--first') + 1].split(',') if '--first' in args else []
EDGE = float(args[args.index('--edge') + 1]) if '--edge' in args else 0.35
LG = tuple(float(v) for v in args[args.index('--lg') + 1].split(',')) if '--lg' in args else None
mm, FromMM = pcbnew.ToMM, pcbnew.FromMM
TRACK, RAIL = 0.2, 0.5

bd = pcbnew.LoadBoard(SRC)
xs = [mm(v) for d in bd.GetDrawings() if d.GetLayer() == pcbnew.Edge_Cuts for v in (d.GetStart().x, d.GetEnd().x)]
ys = [mm(v) for d in bd.GetDrawings() if d.GetLayer() == pcbnew.Edge_Cuts for v in (d.GetStart().y, d.GetEnd().y)]
OX, OY = min(xs), min(ys)
BW, BH = round(max(xs) - OX, 3), round(max(ys) - OY, 3)
foots = list(bd.GetFootprints())
pads = []
for f in foots:
    for p in f.Pads():
        bb = p.GetBoundingBox()
        th = p.GetAttribute() in (pcbnew.PAD_ATTRIB_PTH, pcbnew.PAD_ATTRIB_NPTH)
        lys = ('F', 'B') if th else (('B',) if f.IsFlipped() else ('F',))
        # pastille sans net (fiduciaire) : isolation 0,6 mm dans les regles, contre 0,2 pour le cuivre
        # ordinaire -- on elargit sa boite de la difference pour que l'A* la respecte.
        grow = 0.4 if not p.GetNetname() else 0.0
        pads.append((f.GetReference(), p.GetNumber(), mm(bb.GetLeft()) - OX - grow, mm(bb.GetTop()) - OY - grow,
                     mm(bb.GetRight()) - OX + grow, mm(bb.GetBottom()) - OY + grow, p.GetNetname(), lys))
keepouts = []
for f in foots:
    for z in f.Zones():
        if not z.GetIsRuleArea(): continue
        bb = z.GetBoundingBox(); ls = z.GetLayerSet()
        lset = tuple(l for l, k in (('F', pcbnew.F_Cu), ('B', pcbnew.B_Cu)) if ls.Contains(k))
        keepouts.append((lset, mm(bb.GetLeft()) - OX, mm(bb.GetTop()) - OY, mm(bb.GetRight()) - OX, mm(bb.GetBottom()) - OY))
# couloirs d'acces au plan des masses des connecteurs au pas de 2,54 (voir route_vu_chain.py)
corridors = []
for ref in {r for r, *_ in pads if r.startswith('J')}:
    jp = [(x0, y0, x1, y1, net) for r, n, x0, y0, x1, y1, net, lys in pads if r == ref and 'B' in lys]
    if len(jp) < 4: continue
    jcx = sum((a + c) / 2 for a, b, c, d, _ in jp) / len(jp); jcy = sum((b + d) / 2 for a, b, c, d, _ in jp) / len(jp)
    sx = max(c for a, b, c, d, _ in jp) - min(a for a, b, c, d, _ in jp); sy = max(d for a, b, c, d, _ in jp) - min(b for a, b, c, d, _ in jp)
    for x0, y0, x1, y1, net in jp:
        if net not in ('/GND', 'GND'): continue
        if sx > sy: corridors.append((x0, y0 - 1.6, x1, y0) if (y0 + y1) / 2 < jcy else (x0, y1, x1, y1 + 1.6))
        else:       corridors.append((x0 - 1.6, y0, x0, y1) if (x0 + x1) / 2 < jcx else (x1, y0, x1 + 1.6, y1))
lg = (LG[0] - OX, LG[1] - OY) if LG else (-99.0, -99.0)
configure(BW, BH, lg, corridors, LG[2] if LG else 0.0, via_cost=400, edge=EDGE)
strip_grid.KEEPOUT_MARGIN = 0.35
print('%s : %.2f x %.2f mm, %d pastilles, %d keepouts, %d couloirs GND' % (os.path.basename(SRC), BW, BH, len(pads), len(keepouts), len(corridors)))
for t in list(bd.GetTracks()):
    brd_remove(bd, t)

P = {(r, n): (x0, y0, x1, y1) for r, n, x0, y0, x1, y1, _, _ in pads}
LAYERS = {(r, n): l for r, n, _, _, _, _, _, l in pads}
NET = {(r, n): net for r, n, _, _, _, _, net, _ in pads}
def ctr(ref, num):
    x0, y0, x1, y1 = P[(ref, num)]; return ((x0 + x1) / 2, (y0 + y1) / 2)
nets = lambda name: bd.FindNet(name)
tracks = []; fails = []


def seg(net, a, b, width=TRACK, layer='F'):
    if math.dist(a, b) < 1e-6: return
    t = pcbnew.PCB_TRACK(bd)
    t.SetStart(pcbnew.VECTOR2I(FromMM(a[0] + OX), FromMM(a[1] + OY))); t.SetEnd(pcbnew.VECTOR2I(FromMM(b[0] + OX), FromMM(b[1] + OY)))
    t.SetWidth(FromMM(width)); t.SetLayer(pcbnew.F_Cu if layer == 'F' else pcbnew.B_Cu); t.SetNet(nets(net)); bd.Add(t)
    tracks.append((layer, a[0], a[1], b[0], b[1], width, net))


def via(net, xy):
    v = pcbnew.PCB_VIA(bd); v.SetPosition(pcbnew.VECTOR2I(FromMM(xy[0] + OX), FromMM(xy[1] + OY)))
    v.SetWidth(pcbnew.F_Cu, FromMM(VIA_D)); v.SetDrill(FromMM(VIA_DRILL)); v.SetLayerPair(pcbnew.F_Cu, pcbnew.B_Cu)
    v.SetNet(nets(net)); bd.Add(v)
    tracks.append(('F', xy[0], xy[1], xy[0], xy[1], VIA_D, net)); tracks.append(('B', xy[0], xy[1], xy[0], xy[1], VIA_D, net))


def link(net, src, dsts, width):
    """src -> la plus proche des pastilles dsts OU du cuivre deja pose du net (use_existing) :
    une pastille se raccroche au reseau existant la ou c'est le plus court, sans longer ni
    recouvrir une piste deja posee (vecu sur eq_block : +3V3 en double avec une epingle)."""
    strip_grid.TRACK = width
    g, goal = build(pads, tracks, net, dsts, use_existing=True, keepouts=keepouts)
    strip_grid.TRACK = 0.2
    x0, y0, x1, y1 = P[src]
    starts = [(0 if ly == 'F' else 1, ix * G, iy * G) for ix in range(int(x0 / G), int(x1 / G) + 1)
              for iy in range(int(y0 / G), int(y1 / G) + 1) for ly in LAYERS[src]]
    t0 = time.time()
    dst = min(dsts, key=lambda q: math.dist(ctr(*src), ctr(*q)))
    path = astar(g, goal, starts, [ctr(*dst)], max_pops=1500000)
    if not path:
        for hw in (3, 8):
            path = astar(g, goal, starts, [ctr(*dst)], max_pops=1500000, hw=hw)
            if path: break
    if not path:
        print('  ECHEC %-12s %s.%s -> %s.%s' % (net, src[0], src[1], dst[0], dst[1])); fails.append((net, src, dst)); return False
    segs, vias = to_tracks(path)
    sc, first = ctr(*src), (path[0][1] * G, path[0][2] * G)
    if math.dist(sc, first) > 1e-6: seg(net, sc, first, width, 'F' if path[0][0] == 0 else 'B')
    for ly, ax, ay, bx, by in segs: seg(net, (ax, ay), (bx, by), width, ly)
    for vx, vy in vias: via(net, (vx, vy))
    last = (path[-1][1] * G, path[-1][2] * G)
    # talon vers le centre de la pastille atteinte, s'il y en a une (sinon on a touche une piste)
    hit = [q for q in dsts if P[q][0] - 0.05 <= last[0] <= P[q][2] + 0.05 and P[q][1] - 0.05 <= last[1] <= P[q][3] + 0.05]
    if hit:
        dc = ctr(*hit[0])
        if math.dist(dc, last) > 1e-6: seg(net, last, dc, width, 'F' if path[-1][0] == 0 else 'B')
    L = sum(math.dist((a[1], a[2]), (a[3], a[4])) for a in segs)
    print('  %-12s %s.%s -> %s.%s  %5.1f mm  %d vias  %.1fs' % (net, src[0], src[1], dst[0], dst[1], L, len(vias), time.time() - t0))
    return True


bynet = collections.defaultdict(list)
for r, n, *_, net, lys in pads:
    if net: bynet[net].append((r, n))
gnd = next((n for n in bynet if n in ('/GND', 'GND')), None)
order = [n for n in FIRST if n in bynet] + sorted(n for n in bynet if n in WIDE and n not in FIRST) + \
        sorted(n for n in bynet if n not in WIDE and n not in FIRST and n != gnd)
print('routage :')
# Les vias GND des pastilles CMS d'abord : courts, nombreux, ils trouvent toujours une case
# libre sur une carte vide ; poses apres les signaux ils echouaient sous un SOIC entoure de pistes (U1.4 de can_port).
# vias GND des pastilles CMS
if gnd:
    g, _ = build(pads, tracks, gnd, [], keepouts=keepouts)
    NX, NY = strip_grid.NX, strip_grid.NY
    def free_cell(x, y):
        ix, iy = int(round(x / G)), int(round(y / G))
        return 0 <= ix < NX and 0 <= iy < NY and not g.block[strip_grid.idx(0, ix, iy)]
    for r, n in sorted(bynet[gnd]):
        if 'B' in LAYERS[(r, n)]: continue
        px, py = ctr(r, n); spot = None
        for rad in [0.9 + 0.1 * k for k in range(30)]:
            for ang in range(0, 360, 10):
                ix, iy = int(round((px + rad * math.cos(math.radians(ang))) / G)), int(round((py + rad * math.sin(math.radians(ang))) / G))
                if not (0 <= ix < NX and 0 <= iy < NY) or g.novia[ix * NY + iy]: continue
                vx, vy = ix * G, iy * G
                if all(free_cell(px + (vx - px) * t, py + (vy - py) * t) for t in [k / 20 for k in range(21)]):
                    spot = (vx, vy); break
            if spot: break
        if not spot:
            print('  ECHEC via GND de %s.%s' % (r, n)); fails.append((gnd, r, n)); continue
        seg(gnd, (px, py), spot); via(gnd, spot)
        g, _ = build(pads, tracks, gnd, [], keepouts=keepouts)
for net in order:
    if net == gnd: continue
    members = list(bynet[net])
    root = next((q for q in members if q[0].startswith('J')), members[0])
    done, rest = [root], [q for q in members if q != root]
    while rest:      # Prim : la pastille la plus proche du reseau deja route, raccrochee a ce reseau
        nxt = min(rest, key=lambda q: min(math.dist(ctr(*q), ctr(*d)) for d in done))
        link(net, nxt, done, RAIL if net in WIDE else TRACK)
        done.append(nxt); rest.remove(nxt)
# couture GND : un via GND tous les STITCH mm la ou les deux faces sont libres. Les pistes posees au
# verso decoupent le plan en ilots ; sans couture un ilot qui contient une pastille GND reste
# « non connecte » au DRC (vecu sur can_port). Les ilots sans rien sont retires par la zone.
STITCH = float(args[args.index('--stitch') + 1]) if '--stitch' in args else 6.0
if gnd and STITCH > 0:
    g, _ = build(pads, tracks, gnd, [], keepouts=keepouts)
    NX, NY = strip_grid.NX, strip_grid.NY
    step = max(1, int(round(STITCH / G))); n_st = 0
    for ix in range(step, NX - step, step):
        for iy in range(step, NY - step, step):
            if g.novia[ix * NY + iy] or g.block[strip_grid.idx(0, ix, iy)] or g.block[strip_grid.idx(1, ix, iy)]: continue
            # une marge d'une demi-largeur de via autour, sur les deux faces
            r = int(round((VIA_D / 2 + 0.25) / G))
            if any(g.block[strip_grid.idx(L, ix + dx, iy + dy)] for L in (0, 1) for dx in range(-r, r + 1) for dy in range(-r, r + 1)): continue
            via(gnd, (ix * G, iy * G)); n_st += 1
    print('%d vias de couture GND (pas %.0f mm)' % (n_st, STITCH))
print('%d echec(s)' % len(fails))
for f in fails: print('   ', f)
pcbnew.ZONE_FILLER(bd).Fill(bd.Zones())
bd.Save(DST)
print('ecrit', DST)
sys.exit(1 if fails else 0)
