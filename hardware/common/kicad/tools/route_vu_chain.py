#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Route une fille VU RGB-3 (moses_band_rgb, vu_strip_rgb) : chaine WS2812B + 5 V + pots.

    ~/Applications/KiCad/KiCad.app/Contents/Frameworks/Python.framework/Versions/3.9/bin/python3 \\
        hardware/common/kicad/tools/route_vu_chain.py <carte.kicad_pcb> [--out fichier.kicad_pcb]

Il RASE tout le routage existant et repart de zero. Deterministe, donc relancable.

POLITIQUE : TOUT au recto, le verso est le plan GND. Un via par pastille GND CMS.

1. LE MOTIF DES LED est trace a la regle, pas par le routeur. LED : WS2812B-2020 (top view,
   broches aux coins : 1 DOUT, 2 GND, 3 DIN, 4 VDD ; empreinte KiCad LED_SMD, pastilles a
   (+-0,915, +-0,55)). Pour une file au pas de 4 mm, u = sens de la chaine, v = travers :
     - ORIENTATION : chaque LED est tournee (0/90/180/270) pour que DOUT soit en aval et DIN en
       amont, l'axe des 0,55 le long de la file (le cote 2,0 mm du boitier en travers de la
       cellule du baffle, ou il mord le moins sur la doublure). DOUT et GND tombent alors du
       meme cote v, DIN et VDD de l'autre ;
     - liaison Dk.DOUT -> Dk+1.DIN : avance jusqu'a mi-pas, traverse en v, finit sur DIN (0,2 mm) ;
     - +5V : VDD sort en v vers l'EPINE +5V a 2,5 mm du centre, cote VDD (0,5 mm) ;
     - GND : sort en v de l'autre cote, via a 1,8 mm du centre.
   Les trois familles ne se croisent pas : la liaison ne traverse qu'a mi-pas, les sorties
   VDD et GND sont au niveau de leur propre LED. Puis le DRC.
   (Jusqu'au 2026-10-05 : XL-3210 a broches en ligne, LED a vue laterale abandonnee.)

2. LE RESTE passe par l'A* de strip_grid : les deux epines +5V depuis J1 (0,5 mm), les
   condensateurs vers l'epine la plus proche, DIN et DOUT entre J1 et les extremites de la
   chaine, le raccord entre deux files (D18 -> D19, D36 -> D37), les pots, le +3V3, le
   toggle. Une liaison qui echoue est listee, pas contournee a la main.

Meme piege SWIG que les autres routeurs : pastilles et keepouts lus AVANT tout retrait,
retraits par board_edit.remove, nets redemandes par FindNet().
"""
import collections
import math
import os
import sys
import time

import pcbnew

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import strip_grid
from strip_grid import build, astar, to_tracks, configure, VIA_D, VIA_DRILL, G, CLR
from board_edit import remove as brd_remove

SRC = [a for a in sys.argv[1:] if a.endswith('.kicad_pcb') and not a.startswith('--')][0]
DST = sys.argv[sys.argv.index('--out') + 1] if '--out' in sys.argv else SRC
mm, FromMM = pcbnew.ToMM, pcbnew.FromMM
TRACK, SPINE, EXIT = 0.2, 0.5, 0.3

bd = pcbnew.LoadBoard(SRC)
xs, ys = [], []
for d in bd.GetDrawings():
    if d.GetLayer() == pcbnew.Edge_Cuts:
        for v in (d.GetStart(), d.GetEnd()):
            xs.append(mm(v.x)); ys.append(mm(v.y))
assert abs(min(xs)) < 1e-3 and abs(min(ys)) < 1e-3, 'contour attendu a l origine'
BW, BH = round(max(xs), 3), round(max(ys), 3)

PIN = {'DOUT': '1', 'GND': '2', 'DIN': '3', 'VDD': '4'}       # WS2812B-2020


def orient_leds():
    """Tourne chaque LED de la chaine : DOUT en aval, DIN en amont, axe des 0,55 le long de la file."""
    L = {f.GetReference(): f for f in bd.GetFootprints()
         if f.GetReference().startswith('D') and 'WS2812B-2020' in f.GetFPIDAsString()}
    net = lambda r, k: next(p.GetNetname() for p in L[r].Pads() if p.GetNumber() == PIN[k])
    first = [r for r in L if net(r, 'DIN') == '/DIN']
    assert len(first) == 1, 'une seule LED doit recevoir DIN'
    order = first
    while net(order[-1], 'DOUT') != '/DOUT_LED':
        nxt = [r for r in L if net(r, 'DIN') == net(order[-1], 'DOUT')]
        assert len(nxt) == 1, order[-1]
        order.append(nxt[0])
    pos = {r: (mm(L[r].GetPosition().x), mm(L[r].GetPosition().y)) for r in order}
    for i, r in enumerate(order):
        nb = order[i + 1] if i + 1 < len(order) else None
        pv = order[i - 1] if i else None
        if nb and math.dist(pos[r], pos[nb]) < 4.1:
            u = (pos[nb][0] - pos[r][0], pos[nb][1] - pos[r][1])
        elif pv and math.dist(pos[r], pos[pv]) < 4.1:
            u = (pos[r][0] - pos[pv][0], pos[r][1] - pos[pv][1])
        else:
            # LED isolee (D37, le temoin en queue de chaine VU) : entree vers la LED precedente,
            # sortie vers ce que DOUT alimente (R1), la masse s'eloigne du light guide
            tgt = next((f for f in bd.GetFootprints() for p in f.Pads()
                        if p.GetNetname() == net(r, 'DOUT') and f.GetReference() != r), None)
            if not (pv and tgt):
                continue
            tp = (mm(tgt.GetPosition().x), mm(tgt.GetPosition().y))
            u = (tp[0] - pos[pv][0], tp[1] - pos[pv][1])
        n = math.hypot(*u); u = (u[0] / n, u[1] / n)
        cand = []
        for th in (0, 90, 180, 270):
            L[r].SetOrientationDegrees(th)
            pp = {p.GetNumber(): (mm(p.GetPosition().x), mm(p.GetPosition().y)) for p in L[r].Pads()}
            along = (pp[PIN['DOUT']][0] - pp[PIN['DIN']][0]) * u[0] + (pp[PIN['DOUT']][1] - pp[PIN['DIN']][1]) * u[1]
            x_across = abs((pp[PIN['VDD']][0] - pp[PIN['DOUT']][0]) * u[0] + (pp[PIN['VDD']][1] - pp[PIN['DOUT']][1]) * u[1])
            cand.append((x_across < 0.1, along, th))
        ok = [c for c in cand if c[1] > 0 and c[0]] or [max(cand, key=lambda c: c[1])]
        L[r].SetOrientationDegrees(max(ok, key=lambda c: c[1])[2])


orient_leds()
foots = list(bd.GetFootprints())
pads = []
for f in foots:
    for p in f.Pads():
        bb = p.GetBoundingBox()
        th = p.GetAttribute() in (pcbnew.PAD_ATTRIB_PTH, pcbnew.PAD_ATTRIB_NPTH)
        lys = ('F', 'B') if th else (('B',) if f.IsFlipped() else ('F',))
        pads.append((f.GetReference(), p.GetNumber(), mm(bb.GetLeft()), mm(bb.GetTop()),
                     mm(bb.GetRight()), mm(bb.GetBottom()), p.GetNetname(), lys))
keepouts = []
for f in foots:
    for z in f.Zones():
        if not z.GetIsRuleArea(): continue
        bb = z.GetBoundingBox(); ls = z.GetLayerSet()
        lset = tuple(l for l, k in (('F', pcbnew.F_Cu), ('B', pcbnew.B_Cu)) if ls.Contains(k))
        keepouts.append((lset, mm(bb.GetLeft()), mm(bb.GetTop()), mm(bb.GetRight()), mm(bb.GetBottom())))
# Fiduciaires : leur pastille sans net porte une isolation propre (0,6 mm) que la grille ne
# connait pas -- l'A* frolait FID3 de la VU a 0,25 mm (vecu 2026-10-05). Zone interdite F.Cu.
for f in foots:
    if f.GetReference().startswith('FID'):
        for p in f.Pads():
            bb = p.GetBoundingBox(); g = mm(p.GetOwnClearance(pcbnew.F_Cu)) + 0.15
            keepouts.append((('F',), mm(bb.GetLeft()) - g, mm(bb.GetTop()) - g, mm(bb.GetRight()) + g, mm(bb.GetBottom()) + g))
lg = next(((mm(f.GetPosition().x), mm(f.GetPosition().y)) for f in foots if f.GetReference() == 'LG1'), None)
# Couloirs d'acces au plan pour les masses de J1 : sur un IDC au pas de 2,54 l'entre-pastilles
# (0,84 mm) ne laisse pas passer le plan, donc chaque pastille GND ne le rejoint que par le
# cote EXTERIEUR du connecteur. Une piste qui y passe (les deux faces comptent : un via
# aussi) tue le frein thermique -- vecu : J1.6 de Moses a 1 rayon. On interdit donc la
# bande qui va du bord de la pastille a 1,4 mm dehors, perpendiculairement au connecteur.
j1 = [(x0, y0, x1, y1, net) for r, n, x0, y0, x1, y1, net, _ in pads if r == 'J1']
jcx = sum((a + c) / 2 for a, b, c, d, _ in j1) / len(j1); jcy = sum((b + d) / 2 for a, b, c, d, _ in j1) / len(j1)
spread_x = max(c for a, b, c, d, _ in j1) - min(a for a, b, c, d, _ in j1)
spread_y = max(d for a, b, c, d, _ in j1) - min(b for a, b, c, d, _ in j1)
corridors = []
for x0, y0, x1, y1, net in j1:
    if net != '/GND': continue
    if spread_x > spread_y:      # rangees horizontales : on sort par le nord ou le sud
        if (y0 + y1) / 2 < jcy: corridors.append((x0, y0 - 1.4, x1, y0))
        else:                    corridors.append((x0, y1, x1, y1 + 1.4))
    else:                        # colonnes verticales : on sort par l'ouest ou l'est
        if (x0 + x1) / 2 < jcx: corridors.append((x0 - 1.4, y0, x0, y1))
        else:                    corridors.append((x1, y0, x1 + 1.4, y1))
configure(BW, BH, lg or (-99.0, -99.0), corridors, 2.20 if lg else 0.0, via_cost=400, edge=0.35)
strip_grid.KEEPOUT_MARGIN = 0.35     # fix_corners chanfreine apres nous, voir strip_grid.build()
print('%s : %.2f x %.2f mm, %d pastilles, %d keepouts, %d couloirs GND de J1, light guide %s'
      % (os.path.basename(SRC), BW, BH, len(pads), len(keepouts), len(corridors), lg))

for t in list(bd.GetTracks()):
    brd_remove(bd, t)

P = {(r, n): (x0, y0, x1, y1) for r, n, x0, y0, x1, y1, _, _ in pads}
LAYERS = {(r, n): l for r, n, _, _, _, _, _, l in pads}
def ctr(ref, num):
    x0, y0, x1, y1 = P[(ref, num)]; return ((x0 + x1) / 2, (y0 + y1) / 2)
nets = lambda name: bd.FindNet(name)
tracks = []          # (layer, ax, ay, bx, by, width, net) -- ce que strip_grid.build() lit
fails = []


def seg(net, a, b, width=TRACK, layer='F'):
    if math.dist(a, b) < 1e-6:
        return
    t = pcbnew.PCB_TRACK(bd)
    t.SetStart(pcbnew.VECTOR2I(FromMM(a[0]), FromMM(a[1]))); t.SetEnd(pcbnew.VECTOR2I(FromMM(b[0]), FromMM(b[1])))
    t.SetWidth(FromMM(width)); t.SetLayer(pcbnew.F_Cu if layer == 'F' else pcbnew.B_Cu)
    t.SetNet(nets(net)); bd.Add(t)
    tracks.append((layer, a[0], a[1], b[0], b[1], width, net))
    return tracks[-1]


def via(net, xy):
    v = pcbnew.PCB_VIA(bd); v.SetPosition(pcbnew.VECTOR2I(FromMM(xy[0]), FromMM(xy[1])))
    v.SetWidth(pcbnew.F_Cu, FromMM(VIA_D)); v.SetDrill(FromMM(VIA_DRILL))
    v.SetLayerPair(pcbnew.F_Cu, pcbnew.B_Cu); v.SetNet(nets(net)); bd.Add(v)
    tracks.append(('F', xy[0], xy[1], xy[0], xy[1], VIA_D, net))
    tracks.append(('B', xy[0], xy[1], xy[0], xy[1], VIA_D, net))


def polyline(net, pts, width=TRACK):
    for a, b in zip(pts, pts[1:]):
        seg(net, a, b, width)


# ── 1. le motif des LED ───────────────────────────────────────────────────────
leds = sorted({r for r, n, *_ in pads if r.startswith('D') and (r, PIN['VDD']) in P}, key=lambda r: int(r[1:]))
netof = {(r, n): net for r, n, _, _, _, _, net, _ in pads}
chain = [r for r in leds if netof[(r, PIN['DIN'])] == '/DIN']
assert len(chain) == 1, 'une seule LED doit recevoir DIN'
while netof[(chain[-1], PIN['DOUT'])] != '/DOUT_LED':          # R1 (33 R) fait DOUT_LED -> DOUT
    nxt = [r for r in leds if netof[(r, PIN['DIN'])] == netof[(chain[-1], PIN['DOUT'])]]
    assert len(nxt) == 1, chain[-1]
    chain.append(nxt[0])
assert len(chain) == len(leds), 'chaine incomplete'

def vec(a, b): return (b[0] - a[0], b[1] - a[1])
def add(a, v, k=1.0): return (a[0] + k * v[0], a[1] + k * v[1])
def dot(a, b): return a[0] * b[0] + a[1] * b[1]
def centre(r):
    pts = [ctr(r, PIN[k]) for k in ('DOUT', 'GND', 'DIN', 'VDD')]
    return (sum(p[0] for p in pts) / 4, sum(p[1] for p in pts) / 4)

# files : suites de LED consecutives de la chaine au meme pas de 4 mm
runs, cur = [], [chain[0]]
for a, b in zip(chain, chain[1:]):
    s = vec(centre(a), centre(b))
    aligned = abs(math.hypot(*s) - 4.0) < 0.05 and (abs(s[0]) < 0.05 or abs(s[1]) < 0.05)
    if aligned and (len(cur) == 1 or math.dist(s, runs_s) < 0.05):
        cur.append(b); runs_s = s
    else:
        runs.append(cur); cur = [b]
runs.append(cur)
print('chaine %s, %d files : %s' % (' -> '.join(chain[:2]) + ' ... ' + chain[-1], len(runs),
                                    ', '.join('%s..%s' % (r[0], r[-1]) for r in runs)))

SPINE_V, GND_V = 2.5, 1.8
spine_tracks = {}
gnd_done = set()
for ri, run in enumerate(runs):
    if len(run) < 2:
        continue
    s = vec(centre(run[0]), centre(run[1])); sn = math.hypot(*s); u = (s[0] / sn, s[1] / sn)
    ends = []
    for k, r in enumerate(run):
        c = centre(r)
        pdout, pdin, pvdd, pgnd = (ctr(r, PIN[x]) for x in ('DOUT', 'DIN', 'VDD', 'GND'))
        vside = vec(c, pvdd); vside = add(vside, u, -dot(vside, u)); vn = math.hypot(*vside)
        vv = (vside[0] / vn, vside[1] / vn)                       # unitaire, cote VDD
        # liaison vers l'aval : mi-pas, travers, DIN suivante
        if k + 1 < len(run):
            nd = ctr(run[k + 1], PIN['DIN'])
            A = add(pdout, u, dot(vec(pdout, c), u) + sn / 2)
            B = add(A, vv, dot(vec(A, nd), vv))
            polyline(netof[(r, PIN['DOUT'])], [pdout, A, B, nd])
        # +5V : VDD sort en v vers l'epine
        F = add(pvdd, vv, SPINE_V - dot(vec(c, pvdd), vv))
        polyline('/+5V', [pvdd, F], EXIT)
        ends.append(F)
        # GND : sort en v de l'autre cote, via
        V = add(pgnd, vv, -GND_V - dot(vec(c, pgnd), vv))
        seg('/GND', pgnd, V)
        via('/GND', V)
        gnd_done.add(r)
    spine_tracks[ri] = seg('/+5V', ends[0], ends[-1], SPINE)
print('motif : %d LED, %d epines' % (len(leds), len(spine_tracks)))


# ── 2. le reste, par A* ───────────────────────────────────────────────────────
def link(net, src, dsts, label, width=TRACK, use_existing=False, goal_filter=None, hw=1):
    strip_grid.TRACK = width
    g, goal = build(pads, tracks, net, dsts, use_existing=use_existing, keepouts=keepouts, goal_filter=goal_filter)
    strip_grid.TRACK = 0.2
    x0, y0, x1, y1 = P[src]
    starts = [(0 if ly == 'F' else 1, ix * G, iy * G)
              for ix in range(int(x0 / G), int(x1 / G) + 1)
              for iy in range(int(y0 / G), int(y1 / G) + 1) for ly in LAYERS[src]]
    t0 = time.time()
    goal_pts = [ctr(*q) for q in dsts]
    path = astar(g, goal, starts, goal_pts, max_pops=1500000, hw=hw)
    if not path:
        print('  ECHEC %-34s %.1fs' % (label, time.time() - t0)); fails.append(label); return False
    segs, vias = to_tracks(path)
    sc = ctr(*src)
    first = (path[0][1] * G, path[0][2] * G)
    if math.dist(sc, first) > 1e-6:
        seg(net, sc, first, width, 'F' if path[0][0] == 0 else 'B')
    for ly, ax, ay, bx, by in segs:
        seg(net, (ax, ay), (bx, by), width, ly)
    for vx, vy in vias:
        via(net, (vx, vy))
    if dsts:
        dc = ctr(*dsts[0]); last = (path[-1][1] * G, path[-1][2] * G)
        if math.dist(dc, last) > 1e-6:
            seg(net, last, dc, width, 'F' if path[-1][0] == 0 else 'B')
    L = sum(math.dist((a[1], a[2]), (a[3], a[4])) for a in segs)
    back = sum(math.dist((a[1], a[2]), (a[3], a[4])) for a in segs if a[0] == 'B')
    print('  %-34s %5.1f mm  (%.1f au verso)  %d vias  %.1fs' % (label, L, back, len(vias), time.time() - t0))
    return True


bynet = collections.defaultdict(list)
for r, n, *_, net, lys in pads:
    if net: bynet[net].append((r, n))
j1_5v = [q for q in bynet['/+5V'] if q[0] == 'J1']
print('routage :')
# les epines, l'une apres l'autre, chacune depuis sa propre broche +5V de J1
for k, (ri, spine) in enumerate(sorted(spine_tracks.items())):
    src = j1_5v[min(k, len(j1_5v) - 1)]
    link('/+5V', src, [], '+5V %s.%s -> epine %d' % (src[0], src[1], ri), SPINE,
         use_existing=True, goal_filter=lambda t, sp=spine: t == sp)
# les epines entre elles : J1.1 et J1.3 sont deux pastilles du meme net sans plan pour les
# joindre, chaque epine partait de la sienne et le net restait en deux ilots (vecu sur Moses :
# 1 non connecte). Un pont depuis la premiere LED de l'epine i vers l'epine i+1.
spines = sorted(spine_tracks.items())
for (ri, spine), (rj, spine_next) in zip(spines, spines[1:]):
    link('/+5V', (runs[ri][0], PIN['VDD']), [], '+5V epine %d -> epine %d' % (ri, rj), SPINE,
         use_existing=True, goal_filter=lambda t, sp=spine_next: t == sp)
# condensateurs : sur le +5V deja pose le plus proche, puis via GND
for r, n in sorted(q for q in bynet['/+5V'] if q[0].startswith('C')):
    link('/+5V', (r, n), [], '+5V %s.%s -> epine' % (r, n), EXIT, use_existing=True)
# DIN / DOUT / raccords entre files
link('/DIN', ('J1', next(n for r, n in bynet['/DIN'] if r == 'J1')), [(chain[0], PIN['DIN'])], 'DIN  J1 -> %s.DIN' % chain[0])
for a, b in zip(runs, runs[1:]):
    net = netof[(a[-1], PIN['DOUT'])]
    link(net, (a[-1], PIN['DOUT']), [(b[0], PIN['DIN'])], '%s %s.DOUT -> %s.DIN' % (net[1:], a[-1], b[0]))
    if len(b) == 1:                      # LED isolee (D37) : son +5V et sa masse
        link('/+5V', (b[0], PIN['VDD']), [], '+5V %s.VDD -> epine' % b[0], EXIT, use_existing=True)
link('/DOUT_LED', (chain[-1], PIN['DOUT']), [('R1', '1')], 'DOUT_LED %s.DOUT -> R1.1' % chain[-1])
link('/DOUT', ('R1', '2'), [('J1', next(n for r, n in bynet['/DOUT'] if r == 'J1'))], 'DOUT R1.2 -> J1')
# pots (J1 -> curseur -> son 100 nF, en chaine plus-proche-voisin depuis J1), toggle, +3V3
pots = sorted({r for r, n in bynet['/+3V3'] if r.startswith('RV')}, key=lambda r: int(r[2:]))
for net, members in sorted(bynet.items()):
    if not net.startswith('/POT_') and net != '/TOGGLE': continue
    cur = next(q for q in members if q[0] == 'J1'); rest = [q for q in members if q[0] != 'J1']
    while rest:
        nxt = min(rest, key=lambda q: math.dist(ctr(*cur), ctr(*q)))
        link(net, cur, [nxt], '%s %s.%s -> %s.%s' % (net[1:], cur[0], cur[1], nxt[0], nxt[1]))
        cur = nxt; rest.remove(nxt)
for a, b in zip(pots, pots[1:]):
    link('/+3V3', (a, '1'), [(b, '1')], '+3V3 %s.1 -> %s.1' % (a, b))
j3v3 = [q for q in bynet['/+3V3'] if q[0] == 'J1']
if j3v3:
    link('/+3V3', j3v3[0], [(pots[0], '1')] if len(pots) == 1 else [], '+3V3 J1.%s -> pots' % j3v3[0][1], use_existing=len(pots) > 1)

# vias GND des condensateurs (et de toute pastille GND CMS restee sans via)
g, _ = build(pads, tracks, '/GND', [], keepouts=keepouts)
NX, NY = strip_grid.NX, strip_grid.NY
def free_cell(x, y, layer=0):
    ix, iy = int(round(x / G)), int(round(y / G))
    return 0 <= ix < NX and 0 <= iy < NY and not g.block[strip_grid.idx(layer, ix, iy)]
for r, n in sorted(bynet['/GND']):
    if 'B' in LAYERS[(r, n)] or r in gnd_done:
        continue
    px, py = ctr(r, n)
    spot = None
    for rad in [0.9 + 0.1 * k for k in range(30)]:
        for ang in range(0, 360, 10):
            vx, vy = px + rad * math.cos(math.radians(ang)), py + rad * math.sin(math.radians(ang))
            ix, iy = int(round(vx / G)), int(round(vy / G))
            if not (0 <= ix < NX and 0 <= iy < NY) or g.novia[ix * NY + iy]:
                continue
            vx, vy = ix * G, iy * G          # sur la grille : c'est la que l'isolation a ete verifiee
            if all(free_cell(px + (vx - px) * t, py + (vy - py) * t) for t in [k / 20 for k in range(21)]):
                spot = (vx, vy); break
        if spot: break
    if not spot:
        print('  ECHEC via GND de %s.%s' % (r, n)); fails.append('GND ' + r); continue
    seg('/GND', (px, py), spot); via('/GND', spot)
    g, _ = build(pads, tracks, '/GND', [], keepouts=keepouts)
print('%d echec(s)' % len(fails))
for f in fails: print('   ', f)
pcbnew.ZONE_FILLER(bd).Fill(bd.Zones())
bd.Save(DST)
print('ecrit', DST)
