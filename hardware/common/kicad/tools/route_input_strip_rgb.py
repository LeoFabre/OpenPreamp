#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Route input_strip_rgb de bout en bout. Meme politique et meme grille que le routeur
de fx_returns_rgb (voir strip_grid.py) : TOUT au recto, le verso reste un plan.

    ~/Applications/KiCad/KiCad.app/Contents/Frameworks/Python.framework/Versions/3.9/bin/python3 \\
        hardware/common/kicad/tools/route_input_strip_rgb.py [--out fichier.kicad_pcb]

Il RASE tout le routage existant et repart de zero. Deterministe, donc relancable.

CE QUI DIFFERE DE fx_returns_rgb, ET QUI EST PLUS DUR :

  J1 N'A QUE DEUX BROCHES DE MASSE, J1.7 et J1.12 (RGB-3 : DIN/DOUT ont rendu une broche
  aux masses). Le connecteur 2x6 porte six pots, DIN, DOUT, le +3V3 et le +5V. Et J1.7 est encerclee -- J1.5 a l'est, J1.9 a l'ouest, J1.8 au nord, les
  trois a 0,84 mm, c'est-a-dire l'entre-pastilles d'un IDC au pas de 2,54 ou le plan ne
  peut pas tenir (0,5 mm d'isolation de chaque cote). SA SEULE VOIE VERS LE PLAN EST LE
  SUD. Sur fx_returns_rgb, perdre J1.4 coutait un quart du retour ; ici ca couterait TOUT
  le retour de la carte vers la mere. Le couloir sud lui est donc reserve.

  Six pots au lieu de trois, et RV6 est AU SUD de J1 : la colonne +3V3 et POT_6 doivent
  contourner le connecteur, alors que tout le reste monte vers le nord.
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
SRC = os.path.join(ROOT, 'hardware', 'main_module', 'pcb', 'input_strip_rgb',
                   'input_strip_rgb.kicad_pcb')
# argparse volontairement evite ici : la carte se choisit par un seul argument.
DST = sys.argv[sys.argv.index('--out') + 1] if '--out' in sys.argv else SRC
mm, FromMM = pcbnew.ToMM, pcbnew.FromMM

# ── geometrie de input_strip_rgb ─────────────────────────────────
BW, BH = 24.00, 148.00
LG, LG_R = (3.70, 7.42), 2.20

# Acces sud de J1.7, la SEULE masse du connecteur.
CORRIDORS = [(9.40, 127.20, 12.10, 130.40),
             # J1.12 est une masse depuis RGB-3 (coin NW). Deux rayons de frein thermique,
             # nord et ouest. Profondeur 1,6 mm : bord de pastille + 0,5 d'isolation de zone
             # + 0,25 d'epaisseur mini + 0,5 de gap thermique + la demi-piste, sinon le plan
             # n'a pas la place d'exister entre la piste et la pastille (vecu a 1,2 mm).
             (4.80, 121.20, 6.50, 122.90),      # acces nord
             (3.20, 122.90, 4.80, 124.60),      # acces ouest
             (3.20, 124.60, 4.80, 127.20)]      # ...et l'ouest de J1.11 : DOUT sort par le sud, sinon
                                                # il longe J1.12 et coupe son rayon ouest (vecu)
# Pastille 3 de chaque pot : c'est sa masse, la plus a l'est de la rangee de broches
# (x 15,10..16,90). Le plan ne l'atteint que par le nord et par l'est.
for _y in (14.58, 36.58, 58.58, 80.58, 113.58, 146.58):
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
    for ref in ('C1', 'C2', 'C3', 'C4', 'C5', 'C6', 'C7', 'C8', 'D1'):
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
# Le +5V passe EN SERIE par C1, pas en derivation : en derivation l'inductance du moignon
# se met en serie avec le condensateur et lui fait mal faire son seul travail.
link('/+5V', ('J1', '9'), [('C1', '1')], '+5V  J1.9 -> C1.1')
link('/+5V', ('C1', '1'), [('D1', '4')], '+5V  C1.1 -> D1.VDD')
# RGB-3 : le temoin est une WS2812B-2020 adressable (1 DOUT, 2 GND, 3 DIN, 4 VDD ; XL-3210 jusqu'au 2026-10-05). Deux lignes
# de donnees au lieu de trois de couleur ; la masse de D1 rejoint le plan par la couture.
for _net, _s, _d in (('/DIN', ('J1', '10'), ('D1', '3')),
                     ('/DOUT_LED', ('D1', '1'), ('R1', '1')),          # 33 R serie (spec CEM)
                     ('/DOUT', ('R1', '2'), ('J1', '11'))):
    link(_net, _s, [_d], '%-10s %s.%s -> %s.%s' % (_net[1:], _s[0], _s[1], _d[0], _d[1]))
# Colonne +3V3 : les six pastilles 1 des pots sont alignees a x = 11,00 et J1.8 tombe
# dessus. On la construit du nord vers le sud ; RV6, qui est de l'AUTRE cote de J1, s'y
# raccroche ensuite en contournant le connecteur, et C2 en dernier.
for _a, _b in (('RV1', 'RV2'), ('RV2', 'RV3'), ('RV3', 'RV4'), ('RV4', 'RV5')):
    link('/+3V3', (_a, '1'), [(_b, '1')], '+3V3 %s.1 -> %s.1' % (_a, _b))
link('/+3V3', ('J1', '8'), [], '+3V3 J1.8 -> colonne', use_existing=True)
link('/+3V3', ('RV6', '1'), [], '+3V3 RV6.1 -> colonne', use_existing=True)
link('/+3V3', ('C2', '1'), [], '+3V3 C2.1 -> colonne', use_existing=True)
for _i in range(1, 7):
    link('/POT_%d' % _i, ('J1', str(_i)), [('RV%d' % _i, '2')],
         'POT_%d J1.%d -> RV%d.2' % (_i, _i, _i))
    # 100 nF de curseur (spec CEM) : du curseur au condensateur, au ras du pot
    link('/POT_%d' % _i, ('RV%d' % _i, '2'), [('C%d' % (2 + _i), '1')],
         'POT_%d RV%d.2 -> C%d.1' % (_i, _i, 2 + _i))

pcbnew.ZONE_FILLER(bd).Fill(bd.Zones())
bd.Save(DST)
subprocess.run([sys.executable, os.path.abspath(__file__), '--out', DST, '--stitch-only'],
               check=True)
print('\necrit dans', DST)
