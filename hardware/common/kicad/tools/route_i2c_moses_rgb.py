# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Bus I2C de moses_band_rgb : J1 -> pull-ups -> U1 -> U2 -> U3, plus les straps AD.

    KICAD_PYTHON route_i2c_moses_rgb.py <pcb_amorce> <pcb_sortie>

Topologie dictee par deux mesures :

 - le COULOIR OUEST, entre le bord est des vias d'anode (39,50) et les pastilles ouest
   du QFN (40,51), ne fait que 0,56 mm utiles. Il ne peut pas contenir a la fois un via
   de 0,5 mm et une piste qui passe a cote : SDA l'occupe seul, d'ou ses zero via.
 - le COULOIR CENTRAL sur F.Cu est bloque de 41,4 a 45,6 par les vias thermiques
   (41,95 / 43,50 / 45,05) ET les pastilles des reservoirs (42,55 / 44,45). Seules
   restent les fenetres x < 41,4 et x > 45,6 : SCL passe a 41,20 et SDB a 46,00.

Les derivations sont etagees en y pour qu'aucune ne croise la descente d'une autre.
"""
import sys
import pcbnew as p

b = p.LoadBoard(sys.argv[1])
fps = {f.GetReference(): f for f in b.GetFootprints()}
nets = {n.GetNetname(): n for n in b.GetNetsByNetcode().values()}

def pt(xy): return p.VECTOR2I(*(p.FromMM(v) for v in xy))
def pos(q): return tuple(p.ToMM(v) for v in q.GetPosition())
def pad(r, n): return next(q for q in fps[r].Pads() if q.GetNumber() == str(n))

def run(net, pts, layer=p.B_Cu, w=.15):
    for a, c in zip(pts, pts[1:]):
        if a == c: continue
        t = p.PCB_TRACK(b); t.SetStart(pt(a)); t.SetEnd(pt(c))
        t.SetWidth(p.FromMM(w)); t.SetLayer(layer); t.SetNet(nets[net]); b.Add(t)

def via(net, xy):
    v = p.PCB_VIA(b); v.SetPosition(pt(xy))
    v.SetWidth(p.FromMM(.5)); v.SetDrill(p.FromMM(.2))
    v.SetViaType(p.VIATYPE_THROUGH); v.SetLayerPair(p.F_Cu, p.B_Cu)
    v.SetNet(nets[net]); b.Add(v)

YC = [60.0, 36.0, 12.0]
X_SDA = 40.00                  # seul occupant du couloir ouest
X_SCL, X_SDB = 41.20, 46.00    # voies F.Cu, dans les deux seules fenetres libres

# --- J1 -> pull-ups. Pad 8 est sur la colonne interne : il contourne la rangee de
#     pad 7, puis aborde R5 par le SUD pour ne pas traverser sa propre pastille +3V3.
run('/SCL', [pos(pad('J1', 8)), (29.8, 78.2), (34.8, 78.2), (36.2, 80.4), (39.41, 80.4),
             pos(pad('R5', 2))])
run('/SDA', [pos(pad('J1', 7)), (34.0, 76.84), (34.0, 70.5), (40.2, 70.5),
             (40.2, 73.0), pos(pad('R4', 2))])
run('/SDB', [pos(pad('J1', 9)), (33.4, 79.38), (34.8, 81.2), (36.4, 81.2), pos(pad('R6', 1))])

# --- SDA descend tout du long sur B.Cu
run('/SDA', [pos(pad('R4', 2)), (X_SDA, 73.0), (X_SDA, YC[2] + 4.5)])

# --- SCL et SDB rejoignent leurs voies F.Cu au sud de tout
run('/SCL', [pos(pad('R5', 2)), (41.5, 79.0), (X_SCL, 78.0)])
via('/SCL', (X_SCL, 78.0))
run('/SCL', [(X_SCL, 78.0), (X_SCL, YC[2] + 3.0)], layer=p.F_Cu)
run('/SDB', [pos(pad('R6', 1)), (36.6, 84.6), (X_SDB, 84.6)])
via('/SDB', (X_SDB, 84.6))
run('/SDB', [(X_SDB, 84.6), (X_SDB, YC[2] + 3.5)], layer=p.F_Cu)

AD = {0: '/GND', 1: '/+5V', 2: '/SCL'}     # U1 -> GND, U2 -> +5V, U3 -> SCL
for i, yc in enumerate(YC):
    run('/SCL', [(X_SCL, yc + 3.0), (42.20, yc + 3.6)], layer=p.F_Cu)
    via('/SCL', (42.20, yc + 3.6))
    run('/SCL', [(42.20, yc + 3.6), (42.30, yc + 2.54)])

    run('/SDA', [(X_SDA, yc + 4.5), (42.70, yc + 4.5), (42.70, yc + 2.54)])

    # SDB descend droit avant d'obliquer : en diagonale directe il coupait la pastille 35.
    run('/SDB', [(X_SDB, yc + 3.5), (45.30, yc + 3.5)], layer=p.F_Cu)
    via('/SDB', (45.30, yc + 3.5))
    run('/SDB', [(45.30, yc + 3.5), (44.70, yc + 3.1), (44.70, yc + 2.54)])

    # Strap AD. La broche 37 sort dans un couloir de 0,4 mm entre la descente du +5V
    # (43,90) et celle de SDB : le via ne tient qu'a l'est, en 44,55. Via signal 0,5 mm,
    # c'est une entree d'adressage qui ne vehicule aucun courant.
    v = (44.55, yc + 3.8)
    run(AD[i], [pos(pad(f'U{i+1}', 37)), (44.30, yc + 3.2), v])
    via(AD[i], v)
    if i == 2:
        run('/SCL', [v, (42.20, yc + 3.6)], layer=p.F_Cu)

b.BuildConnectivity(); p.ZONE_FILLER(b).Fill(b.Zones()); p.SaveBoard(sys.argv[2], b)
