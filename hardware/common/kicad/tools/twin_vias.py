#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Double les vias d'un net de puissance : un second via a cote de chacun, relie par un troncon.

    python3(KiCad) twin_vias.py carte.kicad_pcb NET [largeur_piste]

Un via 0,6/0,3 porte ~1 A proprement ; +5V_OUT en porte jusqu'a 2 A vers les XLR. On cherche, a 1,0 mm
du via d'origine (16 directions), une position libre de tout cuivre d'un autre net (isolation 0,3) et
de toute pastille, et on y pose le jumeau avec un troncon de la largeur donnee sur les deux faces.
"""
import math, sys
import pcbnew
mm, F = pcbnew.ToMM, pcbnew.FromMM
path, net = sys.argv[1], sys.argv[2]
W = float(sys.argv[3]) if len(sys.argv) > 3 else 0.8
bd = pcbnew.LoadBoard(path)
VIA_D, VIA_DRILL, CLR = 0.6, 0.3, 0.3
items = []     # (x0,y0,x1,y1,net,width) segments et vias ; pastilles en boites
for t in bd.GetTracks():
    if isinstance(t, pcbnew.PCB_VIA):
        p = t.GetPosition(); items.append((mm(p.x), mm(p.y), mm(p.x), mm(p.y), t.GetNetname(), mm(t.GetWidth(pcbnew.F_Cu))))
    else:
        items.append((mm(t.GetStart().x), mm(t.GetStart().y), mm(t.GetEnd().x), mm(t.GetEnd().y), t.GetNetname(), mm(t.GetWidth())))
pads = []
for f in bd.GetFootprints():
    for pd in f.Pads():
        bb = pd.GetBoundingBox(); pads.append((mm(bb.GetLeft()), mm(bb.GetTop()), mm(bb.GetRight()), mm(bb.GetBottom()), pd.GetNetname()))
def dseg(p, a, c):
    ax, ay = a; cx, cy = c; px, py = p; dx, dy = cx - ax, cy - ay; L2 = dx*dx + dy*dy
    t = 0 if L2 == 0 else max(0, min(1, ((px-ax)*dx + (py-ay)*dy) / L2)); return math.hypot(px - (ax + t*dx), py - (ay + t*dy))
def free(p, origin):
    for x0, y0, x1, y1, n, w in items:
        if n == net: continue
        if dseg(p, (x0, y0), (x1, y1)) < VIA_D/2 + w/2 + CLR: return False
    for x0, y0, x1, y1, n in pads:
        if x0 - VIA_D/2 - CLR < p[0] < x1 + VIA_D/2 + CLR and y0 - VIA_D/2 - CLR < p[1] < y1 + VIA_D/2 + CLR: return False
    # le troncon origine -> jumeau ne doit rien croiser non plus
    for x0, y0, x1, y1, n, w in items:
        if n == net: continue
        for k in range(1, 10):
            q = (origin[0] + (p[0]-origin[0]) * k/10, origin[1] + (p[1]-origin[1]) * k/10)
            if dseg(q, (x0, y0), (x1, y1)) < W/2 + w/2 + CLR: return False
    return True
done = 0
for v in [t for t in bd.GetTracks() if isinstance(t, pcbnew.PCB_VIA) and t.GetNetname() == net]:
    o = (mm(v.GetPosition().x), mm(v.GetPosition().y)); spot = None
    for ang in range(0, 360, 22):
        p = (o[0] + 1.0*math.cos(math.radians(ang)), o[1] + 1.0*math.sin(math.radians(ang)))
        if free(p, o): spot = p; break
    if not spot: print('  pas de place pour doubler le via a', o); continue
    nv = pcbnew.PCB_VIA(bd); nv.SetPosition(pcbnew.VECTOR2I(F(spot[0]), F(spot[1]))); nv.SetWidth(pcbnew.F_Cu, F(VIA_D)); nv.SetDrill(F(VIA_DRILL))
    nv.SetLayerPair(pcbnew.F_Cu, pcbnew.B_Cu); nv.SetNet(v.GetNet()); bd.Add(nv)
    for layer in (pcbnew.F_Cu, pcbnew.B_Cu):
        t = pcbnew.PCB_TRACK(bd); t.SetStart(v.GetPosition()); t.SetEnd(nv.GetPosition()); t.SetWidth(F(W)); t.SetLayer(layer); t.SetNet(v.GetNet()); bd.Add(t)
    items.append((spot[0], spot[1], spot[0], spot[1], net, VIA_D)); done += 1
    print('  via %s double en (%.2f, %.2f)' % (net, spot[0], spot[1]))
bd.Save(path); print('%d via(s) double(s)' % done)
