#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Coud les pastilles CMS des rails d'alimentation aux plans internes.

    python3(KiCad) stitch_power_motherboard.py [carte.kicad_pcb] [--layout reordered]

Les plans sont sur In1.Cu (GND) et In2.Cu (+5V au sud, +3V3 au nord). Les 121 pastilles
CMS de ces rails sont sur F.Cu : sans via elles ne touchent aucun plan. C'est la cause de
266 des 352 non-connectes.
"""
import math, sys, os, collections
import pcbnew
mm, FromMM = pcbnew.ToMM, pcbnew.FromMM
args = [a for a in sys.argv[1:] if not a.startswith('--')]
if not args:     # plus de carte .base versionnee depuis le 2026-10-08 : chemin explicite
    sys.exit('stitch_power_motherboard.py <carte .kicad_pcb> [--layout reordered]')
P = args[0]
VIA_D, VIA_DRILL, TRACK, CLR = 0.6, 0.3, 0.25, 0.2
CUT_N, CUT_S = 104.50, 105.50
bd = pcbnew.LoadBoard(P)
foots = list(bd.GetFootprints())
# contour lu sur Edge.Cuts (la mere reordered n'a pas le meme que l'historique)
_xs = [mm(v) for d in bd.GetDrawings() if d.GetLayer() == pcbnew.Edge_Cuts for v in (d.GetStart().x, d.GetEnd().x)]
_ys = [mm(v) for d in bd.GetDrawings() if d.GetLayer() == pcbnew.Edge_Cuts for v in (d.GetStart().y, d.GetEnd().y)]
X0, X1, Y0, Y1 = min(_xs) + 0.25, max(_xs) - 0.25, min(_ys) + 0.25, max(_ys) - 0.25
# --layout reordered : coupe et bande +5V de J1 definies par motherboard_layout_reordered.plane_ok
LAYOUT_OK = None
if '--layout' in sys.argv:
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    import motherboard_layout_reordered as L
    LAYOUT_OK = L.plane_ok

pads = []           # (ref, num, net, cx, cy, l, t, r, b, est_cms)
for f in foots:
    for p in f.Pads():
        bb = p.GetBoundingBox()
        th = p.GetAttribute() in (pcbnew.PAD_ATTRIB_PTH, pcbnew.PAD_ATTRIB_NPTH)
        pads.append((f.GetReference(), p.GetNumber(), p.GetNetname(),
                     mm(p.GetPosition().x), mm(p.GetPosition().y),
                     mm(bb.GetLeft()), mm(bb.GetTop()), mm(bb.GetRight()), mm(bb.GetBottom()),
                     not th))
# le plan que chaque rail offre, selon l'endroit
def plane_ok(net, y, x=None):
    if LAYOUT_OK is not None: return LAYOUT_OK(net, x, y)
    if net == 'GND':  return True
    if net == '+3V3': return y < CUT_N
    if net == '+5V':  return y > CUT_S
    return False

todo = [q for q in pads if q[9] and q[2] in ('GND', '+3V3', '+5V') and plane_ok(q[2], q[4], q[3])]
orphan = [q for q in pads if q[9] and q[2] in ('+3V3', '+5V') and not plane_ok(q[2], q[4], q[3])]
print('%d pastilles CMS a coudre, %d du mauvais cote de la coupure' % (len(todo), len(orphan)))

placed = []
def free(vx, vy, net):
    r = VIA_D/2
    if vx < X0+r+0.3 or vy < Y0+r+0.3 or vx > X1-r-0.3 or vy > Y1-r-0.3: return False
    for _r, _n, n, cx, cy, l, t, rr, b, _s in pads:
        if n == net: continue
        if math.hypot(vx-min(max(vx, l), rr), vy-min(max(vy, t), b)) < r+CLR: return False
    for px, py, pn in placed:
        d = math.hypot(vx-px, vy-py)
        # percage a percage : la regle vaut QUEL QUE SOIT le net (0,25 mm exige ici,
        # plus une marge). Sauter le controle entre vias de meme net avait pose deux
        # GND a 0,22 mm l'un de l'autre.
        if d < VIA_DRILL + 0.30: return False
        # cuivre a cuivre : seulement entre nets differents
        if pn != net and d < VIA_D + CLR: return False
    return True

gnd = {}
for n in ('GND', '+3V3', '+5V'):
    gnd[n] = bd.FindNet(n)
ok = fail = 0
for ref, num, net, cx, cy, l, t, r, b, _s in todo:
    spot = None
    for rad in [0.75 + 0.05*k for k in range(26)]:
        for ang in range(0, 360, 10):
            vx, vy = cx + rad*math.cos(math.radians(ang)), cy + rad*math.sin(math.radians(ang))
            if plane_ok(net, vy, vx) and free(vx, vy, net):
                spot = (vx, vy); break
        if spot: break
    if not spot:
        print('   ECHEC %s.%s (%s)' % (ref, num, net)); fail += 1; continue
    vx, vy = spot
    v = pcbnew.PCB_VIA(bd); v.SetPosition(pcbnew.VECTOR2I(FromMM(vx), FromMM(vy)))
    v.SetWidth(pcbnew.F_Cu, FromMM(VIA_D)); v.SetDrill(FromMM(VIA_DRILL))
    v.SetLayerPair(pcbnew.F_Cu, pcbnew.B_Cu); v.SetNet(gnd[net]); bd.Add(v)
    tr = pcbnew.PCB_TRACK(bd); tr.SetStart(pcbnew.VECTOR2I(FromMM(cx), FromMM(cy)))
    tr.SetEnd(pcbnew.VECTOR2I(FromMM(vx), FromMM(vy))); tr.SetWidth(FromMM(TRACK))
    tr.SetLayer(pcbnew.F_Cu); tr.SetNet(gnd[net]); bd.Add(tr)
    placed.append((vx, vy, net)); ok += 1
print('%d vias de couture poses, %d echecs' % (ok, fail))
print('orphelines (a relier par piste a travers la coupure) :',
      ', '.join('%s.%s(%s)' % (q[0], q[1], q[2]) for q in orphan))
bd.Save(P)
