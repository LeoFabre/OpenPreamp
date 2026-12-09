#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Route fx_returns_rgb de bout en bout. A lancer avec le Python de KiCad :

    ~/Applications/KiCad/KiCad.app/Contents/Frameworks/Python.framework/Versions/3.9/bin/python3 \\
        hardware/common/kicad/tools/route_fx_returns_rgb.py [--out fichier.kicad_pcb]

Il RASE tout le routage existant et repart de zero. Deterministe, donc relancable ; sans
--out il ecrit dans la carte du projet, alors sauvegarde d'abord (`*-backups/` est
gitignore). La grille et le A* sont dans fx_returns_grid.py, qui porte la politique.

Resultat obtenu le 2026-09-28, contre le routage manuel qu'il remplace :

                              manuel      routeur
    plan VERSO, plus grand     55 %        100 %      <- l'objet de la reprise
    plan recto, plus grand    100 %         97 %
    piste recto / verso    110 / 116    232 / 32 mm
    vias                          3            7
    DRC                 0 violation  0 violation
    non-connectes                 4            0

TOPOLOGIE IMPOSEE A LA MAIN, parce qu'un routeur ne peut pas la deviner :

  - le +5V passe EN SERIE par C1 (J1.6 -> C1.1 -> via -> D1.2) et non en derivation.
    En derivation, l'inductance du moignon se met en serie avec le condensateur et lui
    fait mal faire son seul travail. Les deux tronçons sont donc routes separement.
  - la colonne +3V3 se construit du sud vers le nord (RV3.1 -> RV2.1 -> RV1.1) : les
    trois pastilles 1 des pots sont alignees a x = 11,00 et J1.5 tombe dessus, donc la
    colonne l'enfile sans detour. C2 s'y raccroche ensuite.

PIEGE SWIG : les proxies d'empreintes se PERIMENT des qu'on modifie un conteneur de la
carte. On lit donc pastilles et keepouts AVANT le moindre Remove(), et on redemande les
nets par FindNet() au lieu d'en garder un dictionnaire.
"""
import os
import subprocess
import sys
import math
import time

import pcbnew

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import strip_grid
from strip_grid import (build, astar, to_tracks, configure,
                        TRACK, VIA_D, VIA_DRILL, G, CLR)

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..', '..', '..'))
SRC = os.path.join(ROOT, 'hardware', 'main_module', 'pcb', 'fx_returns_rgb',
                   'fx_returns_rgb.kicad_pcb')
# argparse volontairement evite ici : la carte se choisit par un seul argument.
DST = sys.argv[sys.argv.index('--out') + 1] if '--out' in sys.argv else SRC
mm, FromMM = pcbnew.ToMM, pcbnew.FromMM

# ── geometrie de fx_returns_rgb ─────────────────────────────────────────────
BW, BH = 24.00, 68.80
LG, LG_R = (3.70, 7.42), 2.20
CORRIDORS = [
    (7.00, 27.90, 9.60, 30.60),     # acces sud de J1.4
    (16.60, 23.20, 17.64, 28.20),   # pont J1.10 <-> J1.12
    (19.34, 23.20, 23.60, 28.20),   # acces est de J1.11 / J1.12
]
# Les pots ont eux aussi une masse : leur pastille 3, la plus a l'est de la rangee de
# broches (x 15,10..16,90). Le plan l'atteint par le nord et par l'est ; une piste qui
# descend a x ~15,7 juste au-dessus lui mange ses bras thermiques. Constate sur RV3 des
# que POT_3 s'est mis a arriver par l'est. Rangees a y = 14,58 / 40,98 / 67,38.
for _y in (14.58, 40.98, 67.38):
    CORRIDORS.append((14.90, _y - 2.80, 17.10, _y - 0.90))   # acces nord
    CORRIDORS.append((16.90, _y - 1.20, 18.60, _y + 1.20))   # acces est
configure(BW, BH, LG, CORRIDORS, LG_R)



def stitch_gnd(path):
    """Ajoute un via de couture GND a cote des masses de C1 et C2, et met ces pastilles
    en liaison PLEINE au plan.

    C1 et C2 sont au RECTO, pour n'avoir qu'une seule face d'assemblage CMS (D1 ne peut
    pas bouger, il regarde la facade). Au verso leurs masses s'appuyaient sur le plan
    plein ; au recto elles tombent sur la face decoupee et leurs bras thermiques meurent.
    Le via les rattache au plan arriere -- c'est de toute facon ce qu'on fait sous un
    condensateur de decouplage. Et le frein thermique saute : il sert au soudage manuel
    d'un traversant, sur un 0805 refondu il n'ajoute que de l'inductance entre le
    condensateur et sa reference.

    S'EXECUTE DANS UN PROCESSUS NEUF (--stitch-only). Apres la centaine de bd.Add() du
    routage, le proxie SWIG de la carte ne repond plus -- ni GetTracks(), ni
    FindFootprintByReference(), ni meme FindNet() apres relecture. Seul un interpreteur
    frais s'en sort.
    """
    bd = pcbnew.LoadBoard(path)
    gnd = bd.FindNet('/GND')
    pads_box, trk_box = [], []
    for f in bd.GetFootprints():
        for q in f.Pads():
            bb = q.GetBoundingBox()
            pads_box.append((q.GetNetname(), mm(bb.GetLeft()), mm(bb.GetTop()),
                             mm(bb.GetRight()), mm(bb.GetBottom())))
    for t in bd.GetTracks():
        if isinstance(t, pcbnew.PCB_VIA):
            x, y = mm(t.GetPosition().x), mm(t.GetPosition().y)
            trk_box.append((t.GetNetname(), x, y, x, y, mm(t.GetWidth(pcbnew.F_Cu))))
        else:
            trk_box.append((t.GetNetname(), mm(t.GetStart().x), mm(t.GetStart().y),
                            mm(t.GetEnd().x), mm(t.GetEnd().y), mm(t.GetWidth())))
    r = VIA_D / 2.0
    def ok(vx, vy):
        if vx < r + 0.2 or vy < r + 0.2 or vx > BW - r - 0.2 or vy > BH - r - 0.2:
            return False
        if math.hypot(vx - LG[0], vy - LG[1]) < LG_R + r:
            return False
        for n, l, t_, rr, b in pads_box:
            if n == '/GND': continue
            if math.hypot(vx - min(max(vx, l), rr), vy - min(max(vy, t_), b)) < r + CLR:
                return False
        for n, ax, ay, bx, by, w in trk_box:
            if n == '/GND': continue
            ux, uy = bx - ax, by - ay
            l2 = ux * ux + uy * uy
            u = 0 if l2 == 0 else max(0, min(1, ((vx - ax) * ux + (vy - ay) * uy) / l2))
            if math.hypot(vx - (ax + u * ux), vy - (ay + u * uy)) < r + CLR + w / 2:
                return False
        return True
    for ref in ('C1', 'C2', 'C3', 'C4', 'C5', 'D1'):
        f = bd.FindFootprintByReference(ref)
        p = next(q for q in f.Pads() if q.GetNetname() == '/GND')
        p.SetLocalZoneConnection(pcbnew.ZONE_CONNECTION_FULL)
        px, py = mm(p.GetPosition().x), mm(p.GetPosition().y)
        spot = None
        for rad in [0.9 + 0.05 * k for k in range(30)]:
            for ang in range(0, 360, 5):
                vx = px + rad * math.cos(math.radians(ang))
                vy = py + rad * math.sin(math.radians(ang))
                if ok(vx, vy):
                    spot = (vx, vy, rad); break
            if spot: break
        assert spot, 'aucune place pour le via de couture de ' + ref
        vx, vy, rad = spot
        v = pcbnew.PCB_VIA(bd); v.SetPosition(pcbnew.VECTOR2I(FromMM(vx), FromMM(vy)))
        v.SetWidth(pcbnew.F_Cu, FromMM(VIA_D)); v.SetDrill(FromMM(VIA_DRILL))
        v.SetLayerPair(pcbnew.F_Cu, pcbnew.B_Cu); v.SetNet(gnd); bd.Add(v)
        s_ = pcbnew.PCB_TRACK(bd); s_.SetStart(pcbnew.VECTOR2I(FromMM(px), FromMM(py)))
        s_.SetEnd(pcbnew.VECTOR2I(FromMM(vx), FromMM(vy))); s_.SetWidth(FromMM(TRACK))
        s_.SetLayer(pcbnew.F_Cu); s_.SetNet(gnd); bd.Add(s_)
        print('  %s : couture GND a (%.2f,%.2f), %.2f mm de la pastille, liaison pleine'
              % (ref, vx, vy, rad))
    pcbnew.ZONE_FILLER(bd).Fill(bd.Zones())
    bd.Save(path)


if '--stitch-only' in sys.argv:
    stitch_gnd(DST)
    raise SystemExit(0)


bd = pcbnew.LoadBoard(SRC)

# Lire les pastilles AVANT tout Remove() : re-interroger GetFootprints() apres avoir
# modifie un conteneur rend des proxies SWIG perimes, qui ont perdu leurs methodes.
# Meme piege que dans gen_vu_rgb.pcb() et gen_strip_rgb.pcb().
foots = list(bd.GetFootprints())
pads = []
for f in foots:
    for p in f.Pads():
        bb = p.GetBoundingBox()
        th = p.GetAttribute() in (pcbnew.PAD_ATTRIB_PTH, pcbnew.PAD_ATTRIB_NPTH)
        lys = ('F','B') if th else (('B',) if f.IsFlipped() else ('F',))
        pads.append((f.GetReference(), p.GetNumber(), mm(bb.GetLeft()), mm(bb.GetTop()),
                     mm(bb.GetRight()), mm(bb.GetBottom()), p.GetNetname(), lys))
keepouts = []
for f in foots:
    for z in f.Zones():
        if not z.GetIsRuleArea(): continue
        bb = z.GetBoundingBox()
        ls = z.GetLayerSet()
        lset = tuple(l for l, k in (('F', pcbnew.F_Cu), ('B', pcbnew.B_Cu)) if ls.Contains(k))
        keepouts.append((lset, mm(bb.GetLeft()), mm(bb.GetTop()), mm(bb.GetRight()), mm(bb.GetBottom())))
print('%d keepouts d empreinte pris en compte' % len(keepouts))

for t in list(bd.GetTracks()):          # on repart de zero
    bd.Remove(t)


P = {(r,n):(x0,y0,x1,y1) for r,n,x0,y0,x1,y1,_,_ in pads}
def ctr(ref,num):
    x0,y0,x1,y1 = P[(ref,num)]; return ((x0+x1)/2, (y0+y1)/2)

# idem : on redemande le net a la carte a chaque usage plutot que de garder
# un dictionnaire de proxies qui se perimeraient.
nets = lambda name: bd.FindNet(name)
tracks = []

def emit(path, net, stubs=()):
    segs, vias = to_tracks(path)
    segs = list(stubs) + segs
    for ly, ax, ay, bx, by in segs:
        t = pcbnew.PCB_TRACK(bd)
        t.SetStart(pcbnew.VECTOR2I(FromMM(ax), FromMM(ay)))
        t.SetEnd(pcbnew.VECTOR2I(FromMM(bx), FromMM(by)))
        t.SetWidth(FromMM(TRACK)); t.SetLayer(pcbnew.F_Cu if ly=='F' else pcbnew.B_Cu)
        t.SetNet(nets(net)); bd.Add(t)
        tracks.append((ly, ax, ay, bx, by, TRACK, net))
    for vx, vy in vias:
        v = pcbnew.PCB_VIA(bd)
        v.SetPosition(pcbnew.VECTOR2I(FromMM(vx), FromMM(vy)))
        v.SetWidth(pcbnew.F_Cu, FromMM(VIA_D)); v.SetDrill(FromMM(VIA_DRILL))
        v.SetLayerPair(pcbnew.F_Cu, pcbnew.B_Cu); v.SetNet(nets(net)); bd.Add(v)
        tracks.append(('F', vx, vy, vx, vy, VIA_D, net))
        tracks.append(('B', vx, vy, vx, vy, VIA_D, net))
    return segs, vias

def link(net, src, dsts, label, use_existing=False):
    """route depuis src (ref,num) vers les pastilles dsts, et seulement celles-la."""
    g, goal = build(pads, tracks, net, dsts, use_existing=use_existing, keepouts=keepouts)
    x0,y0,x1,y1 = P[src]
    starts = []
    lys = next(l for r,n,_,_,_,_,_,l in pads if (r,n)==src)
    for ix in range(int(x0/G), int(x1/G)+1):
        for iy in range(int(y0/G), int(y1/G)+1):
            for ly in lys: starts.append((0 if ly=='F' else 1, ix*G, iy*G))
    t0 = time.time()
    # Avec goal_pts : A* guide. Sans eux c'est Dijkstra, et le plafond d'exploration
    # ajoute depuis pour la mere (400 000 noeuds) est plus petit que les 710 000 cellules
    # de l'input_strip : les cinq liaisons longues echouaient sans raison geometrique.
    path = astar(g, goal, starts, [ctr(*d) for d in dsts], max_pops=2000000)
    if not path:
        print('  ECHEC %-28s' % label); return False
    stubs = []
    sc = ctr(*src)
    if math.dist(sc, (path[0][1]*G, path[0][2]*G)) > 1e-6:
        stubs.append(('F' if path[0][0]==0 else 'B', sc[0], sc[1], path[0][1]*G, path[0][2]*G))
    if dsts:
        dc = ctr(*dsts[0])
        if math.dist(dc, (path[-1][1]*G, path[-1][2]*G)) > 1e-6:
            stubs.append(('F' if path[-1][0]==0 else 'B', path[-1][1]*G, path[-1][2]*G, dc[0], dc[1]))
    segs, vias = emit(path, net, stubs)
    L = sum(math.dist((s[1],s[2]),(s[3],s[4])) for s in segs)
    back = sum(math.dist((s[1],s[2]),(s[3],s[4])) for s in segs if s[0]=='B')
    print('  %-28s %5.1f mm  (%.1f au verso)  %d vias  %.1fs' % (label, L, back, len(vias), time.time()-t0))
    return True

print('routage :')
link('/+5V', ('J1','6'), [('C1','1')], '+5V  J1.6 -> C1.1')
link('/+5V', ('C1','1'), [('D1','4')], '+5V  C1.1 -> D1.VDD')
# RGB-3 : le temoin est une WS2812B-2020 adressable (1 DOUT, 2 GND, 3 DIN, 4 VDD ; XL-3210 jusqu'au 2026-10-05). Deux lignes
# de donnees au lieu de trois de couleur ; la masse de D1 rejoint le plan par la couture.
for net, src, dst in (('/DIN', ('J1','7'), ('D1','3')),
                      ('/DOUT_LED', ('D1','1'), ('R1','1')),            # 33 R serie (spec CEM)
                      ('/DOUT', ('R1','2'), ('J1','8'))):
    link(net, src, [dst], '%-10s %s.%s -> %s.%s' % (net[1:], src[0],src[1],dst[0],dst[1]))
link('/+3V3', ('RV3','1'), [('RV2','1')], '+3V3 RV3.1 -> RV2.1')
link('/+3V3', ('RV2','1'), [('RV1','1')], '+3V3 RV2.1 -> RV1.1')
link('/+3V3', ('J1','5'), [], '+3V3 J1.5 -> colonne', use_existing=True)
link('/+3V3', ('C2','1'), [], '+3V3 C2.1 -> colonne', use_existing=True)
for _i in (1, 2, 3):
    link('/POT_%d' % _i, ('J1', str(_i)), [('RV%d' % _i, '2')], 'POT_%d J1.%d -> RV%d.2' % (_i, _i, _i))
    # 100 nF de curseur (spec CEM) : du curseur au condensateur, au ras du pot
    link('/POT_%d' % _i, ('RV%d' % _i, '2'), [('C%d' % (2 + _i), '1')], 'POT_%d RV%d.2 -> C%d.1' % (_i, _i, 2 + _i))

pcbnew.ZONE_FILLER(bd).Fill(bd.Zones())
bd.Save(DST)
subprocess.run([sys.executable, os.path.abspath(__file__), '--out', DST, '--stitch-only'],
               check=True)
print('\necrit dans', DST)
