#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Amorce d'alimentation de moses_band_rgb : oriente les QFN et pose le cuivre
qui ne doit pas etre refait a la main. A lancer avec le Python de KiCad.

    KICAD_PYTHON seed_moses_rgb.py <pcb_place_non_route> <pcb_sortie>

Tout le cuivre pose ici est VERROUILLE : vias thermiques des QFN, vias d'anode des
36 LED, decouplage, R-EXT, reservoirs. Restent a tracer : les 108 canaux couleur,
SDA/SCL/SDB et les trois straps AD.
"""
import sys
from pathlib import Path
import pcbnew as p
SRC = Path(sys.argv[1]); OUT = Path(sys.argv[2])
b = p.LoadBoard(str(SRC))   # placement nu, non route
fps = {f.GetReference(): f for f in b.GetFootprints()}
nets = {n.GetNetname(): n for n in b.GetNetsByNetcode().values()}

def pt(xy): return p.VECTOR2I(*(p.FromMM(v) for v in xy))
def pad(ref, num): return next(q for q in fps[ref].Pads() if q.GetNumber() == str(num))
def pos(q): return tuple(p.ToMM(v) for v in q.GetPosition())

def trace(net, layer, width, points):
    for a, c in zip(points, points[1:]):
        if a == c: continue
        t = p.PCB_TRACK(b); t.SetStart(pt(a)); t.SetEnd(pt(c))
        t.SetWidth(p.FromMM(width)); t.SetLayer(layer); t.SetNet(nets[net])
        t.SetLocked(True); b.Add(t)

def via(net, xy, dia=.6, drill=.3):
    v = p.PCB_VIA(b); v.SetPosition(pt(xy))
    v.SetWidth(p.FromMM(dia)); v.SetDrill(p.FromMM(drill))
    v.SetViaType(p.VIATYPE_THROUGH); v.SetLayerPair(p.F_Cu, p.B_Cu)
    v.SetNet(nets[net]); v.SetLocked(True); b.Add(v)

AD_NET = {1: '/GND', 2: '/+5V', 3: '/SCL'}

for k in (1, 2, 3):
    u = fps[f'U{k}']
    u.SetOrientationDegrees(90)              # <-- le quart de tour mesure a -23 % de chevelu
    xc, yc = pos(u)
    # Les 7 broches alim/controle regardent maintenant vers le bas (y = yc+2.54).
    # GND 17 et 39 tombent sur l'axe vertical : liaison directe au pad expose.
    for n in (17, 39):
        trace('/GND', p.B_Cu, .15, [pos(pad(f'U{k}', n)), (xc, yc)])
    for dx, dy in ((-1.55, 0), (1.55, 0), (0, -1.55), (0, 1.55)):
        via('/GND', (xc + dx, yc + dy)); trace('/GND', p.B_Cu, .6, [(xc, yc), (xc + dx, yc + dy)])

    # R-EXT doit rester a l'EST des couloirs du bus. Les broches du bas, d'ouest en est :
    # 42=SCL (42,30)  41=SDA (42,70)  40=REXT (43,10)  39=GND  38=+5V  37=AD  36=SDB.
    # Si R_k est a l'ouest, REXT traverse SDA et SCL et il faut des vias sur l'un ou
    # l'autre. Place juste au sud de sa broche, REXT descend tout droit (43,10 -> 42,91)
    # et longe le bus sans jamais le croiser. C_k est donc pousse a l'est pour liberer
    # cette place -- le +5V y gagne un coude, ce qui est sans consequence sur un rail.
    r = fps[f'R{k}']; r.SetOrientationDegrees(180); r.SetPosition(pt((42.9, yc + 5.8)))   # decale a l'est : son via GND frolait la voie F.Cu de SCL
    a40 = pos(pad(f'U{k}', 40)); r1 = pos(pad(f'R{k}', 1))
    trace(f'/REXT_{k}', p.B_Cu, .15, [a40, (a40[0], r1[1]), r1])
    # Les pastilles LED occupent x=37,725 et 40,275 : un via doit rester a l'est de
    # 41,25 pour degager la colonne. L'ouest porte en plus le talon d'anode F.Cu.
    q = pos(pad(f'R{k}', 2)); v = (q[0], q[1] + .9)
    via('/GND', v); trace('/GND', p.B_Cu, .4, [q, v])

    c = fps[f'C{k}']; c.SetOrientationDegrees(0); c.SetPosition(pt((46.5, yc + 5.8)))
    a38 = pos(pad(f'U{k}', 38)); c1 = pos(pad(f'C{k}', 1))
    # Coude descendu a yc+4,5 et via reporte au sud de C_k : le bus SDB descend vers sa
    # broche dans la bande yc+2,5..yc+4,2, qu'il faut donc laisser libre.
    trace('/+5V', p.B_Cu, .15, [a38, (a38[0], yc + 4.5), (c1[0], yc + 4.5), c1])
    # Via au sud de C_k, decale a l'ouest : la voie F.Cu de SDB longe x = 46,00.
    vp = (c1[0] - .65, yc + 6.9)
    trace('/+5V', p.B_Cu, .3, [c1, (c1[0], yc + 6.9), vp]); via('/+5V', vp)
    # Colonne LED droite : pastilles en x=46,725 et 49,275 ; la bande 47,2..48,8 est
    # libre. Le corps de C_k peut chevaucher la colonne (B.Cu vs F.Cu), pas le via.
    q2 = pos(pad(f'C{k}', 2)); v2 = (48.0, q2[1] + .9)
    via('/GND', v2); trace('/GND', p.B_Cu, .5, [q2, v2])

    # AD (pad 37) laisse NON AMORCE sur les trois drivers. La rangee du bas porte
    # 11 broches au pas de 0,4 mm : il n'y a pas la place d'un via par couloir sans
    # eventail, et AD est un simple strap statique -- il part avec le bus.
    # U1 -> GND, U2 -> +5V, U3 -> SCL.

# Resistances de bus regroupees a l'entree : +3V3 arrive sur J1 broche 5 (31,04 . 74,30)
# et n'a AUCUN plan, donc la source doit rester proche. A leur place d'origine (x=49)
# elles etaient a l'oppose de J1 : 329 mm de liaisons cumulees contre 47 ici (-86 %),
# et elles encombraient la zone de la colonne LED droite.
# C7 est intercalee ENTRE les deux pull-ups. Le +3V3 n'alimente sur cette carte que
# R4, R5 et les cinq potentiometres -- les drivers n'y touchent pas -- et il n'a aucun
# plan. Les pull-ups sont sa seule charge alternative : c'est leur commutation a
# 400 kHz qui doit trouver du decouplage local, sinon le courant remonte la nappe.
# Posee pres des drivers, C7 ne decouplait rien et encombrait le sud de U1.
for ref, xy in (('R4', (38.5, 73.0)), ('C7', (38.5, 76.0)),
                ('R5', (38.5, 79.0)), ('R6', (38.5, 82.0))):
    q = fps[ref]; q.SetOrientationDegrees(0); q.SetPosition(pt(xy))

# Anodes des 36 LED vers le plan +5V (inchange).
for i in range(1, 37):
    a = pos(pad(f'D{i}', 2))
    if i <= 18:
        # Colonne gauche : l'anode est a l'EST de la pastille G, donc un via pose entre
        # les deux barre la seule ligne par laquelle G se rejoint (il ne restait que
        # 0,30 mm a l'est du via). On le descend dans l'intervalle inter-LED, en gardant
        # x = 39,2 : cet axe est deja a 1,0 mm a l'ouest des pastilles du QFN, alors que
        # l'axe de l'anode (40,275) viendrait s'y coller. Le couloir y-0,525 est degage.
        # La colonne droite n'a pas ce defaut : son via est deja hors de l'empreinte.
        v = (39.2, a[1] + 2.0)
    else:
        v = (50.4, a[1])
    via('/+5V', v)
    # Colonne gauche : aller a l'ouest AVANT de descendre, sinon le talon passe sur la
    # pastille B qui partage l'axe de l'anode. Ce coude reste sur F.Cu : les traces G
    # arrivent du QFN par B.Cu, ou seul le via faisait obstacle.
    trace('/+5V', p.F_Cu, .35, [a, (v[0], a[1]), v] if i <= 18 else [a, v])

# Les reservoirs s'ecartent des QFN : R_k/C_k viennent de descendre a yc+5,8 pour
# rouvrir la profondeur d'eventail sous la rangee sud, et butaient sur eux a yc+8.
for ref, y in (('C4', 46.5), ('C5', 22.5), ('C6', 50.5)):
    fps[ref].SetPosition(pt((43.5, y)))

# Reservoirs C4..C7.
for ref in ('C4', 'C5', 'C6', 'C7'):
    for q in fps[ref].Pads():
        if q.GetNetname() == '/+3V3': continue
        a = pos(q); v = (a[0], a[1] + 1.2)
        via(q.GetNetname(), v); trace(q.GetNetname(), p.B_Cu, .5, [a, v])

b.BuildConnectivity(); p.ZONE_FILLER(b).Fill(b.Zones())
p.SaveBoard(str(OUT), b)
print('amorce ecrite :', len(list(b.GetTracks())), 'elements')
