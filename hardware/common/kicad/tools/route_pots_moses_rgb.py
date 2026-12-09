# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Potentiometres, +3V3 et TOGGLE de moses_band_rgb.

    KICAD_PYTHON route_pots_moses_rgb.py <pcb> <pcb_sortie>

Les cinq pots et J1 sont TRAVERSANTS : leurs pastilles existent sur les deux faces.
Seules les PASTILLES font obstacle, pas les corps : une piste passe sous un pot.

Le couloir des curseurs est borne par deux pastilles de fixation (2 x 3 mm) :
celle de RV5 a x = 20,00 (bord est 21,00) et celle de RV3 a x = 24,00 (bord ouest
23,00). Mais ces fixations ne sont basses QU'A LEUR HAUTEUR : entre y 63 et 80, ou
quatre voies coexistent, le couloir va jusqu'a J1 (24,80). Les voies tiennent donc au
pas de 0,50 mm -- 0,30 mm d'ecart pour des pistes de 0,20, la classe Default en exige
0,20. A 0,30 de pas il n'en restait que 0,10 et tout etait en violation.

Ordre : la source la plus au SUD prend la voie la plus a l'OUEST, sinon son trajet vers
l'est couperait les voies des pots situes au nord. L'epine +3V3 passe a l'ouest de tous
les pots (x = 3,5) et les alimente par l'est ; elle franchit les cinq voies de curseur
par un saut sur F.Cu.
"""
import sys
import pcbnew as p

b = p.LoadBoard(sys.argv[1])
fps = {f.GetReference(): f for f in b.GetFootprints()}
nets = {n.GetNetname(): n for n in b.GetNetsByNetcode().values()}

def pt(xy): return p.VECTOR2I(*(p.FromMM(v) for v in xy))
def pos(q): return tuple(p.ToMM(v) for v in q.GetPosition())
def pad(r, n): return next(q for q in fps[r].Pads() if q.GetNumber() == str(n))

def run(net, pts, layer=p.B_Cu, w=.2):
    for a, c in zip(pts, pts[1:]):
        if a == c: continue
        t = p.PCB_TRACK(b); t.SetStart(pt(a)); t.SetEnd(pt(c))
        t.SetWidth(p.FromMM(w)); t.SetLayer(layer); t.SetNet(nets[net]); b.Add(t)

def via(net, xy, dia=.6, drill=.3):
    v = p.PCB_VIA(b); v.SetPosition(pt(xy))
    v.SetWidth(p.FromMM(dia)); v.SetDrill(p.FromMM(drill))
    v.SetViaType(p.VIATYPE_THROUGH); v.SetLayerPair(p.F_Cu, p.B_Cu)
    v.SetNet(nets[net]); b.Add(v)

# --- GND manquants : R6 et SW1 vers le plan
for ref, n, dx in (('R6', 2, 1.1), ('SW1', 2, 1.6)):
    q = pos(pad(ref, n)); v = (q[0] + dx, q[1])
    run('/GND', [q, v], w=.4); via('/GND', v)

# --- TOGGLE : passe au SUD de la derniere rangee de J1
run('/TOGGLE', [pos(pad('SW1', 1)), (39.89, 88.3), (28.50, 88.3), pos(pad('J1', 16))],
    layer=p.F_Cu)

# --- +3V3, groupe est (R4/C7/R5 sont CMS face arriere, pastille 1 alignee a x=37,55)
run('/+3V3', [pos(pad('J1', 5)), (33.0, 74.30)])
via('/+3V3', (33.0, 74.30)); via('/+3V3', (35.0, 74.30))
run('/+3V3', [(33.0, 74.30), (35.0, 74.30)], layer=p.F_Cu)   # saut par-dessus SDA
run('/+3V3', [(35.0, 74.30), (37.55, 74.30), (37.55, 79.0)])  # pastilles 1 alignees
run('/+3V3', [(37.55, 74.30), pos(pad('R4', 1))])

# --- +3V3, epine ouest. Saut F.Cu pour franchir les cinq voies de curseur.
run('/+3V3', [pos(pad('J1', 5)), (31.04, 73.03), (23.6, 73.03)])
via('/+3V3', (23.6, 73.03)); via('/+3V3', (20.6, 73.03))
run('/+3V3', [(23.6, 73.03), (20.6, 73.03)], layer=p.F_Cu)
SP = 3.5
run('/+3V3', [(20.6, 73.03), (SP, 73.03), (SP, 77.0)])
run('/+3V3', [(SP, 73.03), (SP, 16.50), pos(pad('RV1', 1))])
run('/+3V3', [(SP, 29.50), pos(pad('RV2', 1))])
run('/+3V3', [(SP, 42.50), pos(pad('RV3', 1))])
run('/+3V3', [(SP, 65.50), pos(pad('RV4', 1))])
# RV5 : ses trois pastilles sont sur la meme ligne, on l'aborde donc par le nord
run('/+3V3', [(SP, 77.0), (17.75, 77.0), pos(pad('RV5', 1))])

# --- curseurs : couloir 21,3..22,7 ; source la plus au sud a l'ouest
# La voie qui bifurque le plus au NORD doit etre la plus a l'EST, sinon elle coupe
# celles qui continuent vers le sud. RV5 s'arrete a y=85,0 : sa propre fixation
# commence a 85,61.
LANES = [('RV4', 14, 21.2, 84.46), ('RV3', 13, 21.7, 83.19),
         ('RV2', 12, 22.2, 81.92), ('RV1', 11, 22.7, 80.65)]
for ref, jp, x, ey in LANES:
    src = pos(pad(ref, 2)); dst = pos(pad('J1', jp))
    run(f'/POT_MOS_{ref[2]}', [src, (x, src[1]), (x, ey), (dst[0], ey), dst])

# RV5 : sa source est deja a hauteur de J1 et sa propre fixation (x 19..21, y 85,6..88,6)
# barre la bande libre entre les deux dernieres rangees. Il contourne donc par le sud.
run('/POT_MOS_5', [pos(pad('RV5', 2)), (15.25, 84.9), (22.2, 84.9), (22.2, 89.6),
                   (31.04, 89.6), pos(pad('J1', 15))])

b.BuildConnectivity(); p.ZONE_FILLER(b).Fill(b.Zones()); p.SaveBoard(sys.argv[2], b)
