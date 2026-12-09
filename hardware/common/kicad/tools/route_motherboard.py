#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Route les signaux de la mere CMS (ctrl_motherboard_smd_reordered). Grille et A* partages : strip_grid.py.

    ~/Applications/KiCad/KiCad.app/Contents/Frameworks/Python.framework/Versions/3.9/bin/python3 \
        hardware/common/kicad/tools/route_motherboard.py [--in carte.kicad_pcb] [--out fichier.kicad_pcb] [--via-cost N]

CE QUI DIFFERE DES CARTES FILLES :

  Quatre couches. In1.Cu porte GND, In2.Cu porte +3V3 au nord et +5V au sud (voir le
  commit de la coupe). Le routeur ne modelise que F.Cu et B.Cu : c'est exact, les plans
  internes ne recoivent aucune piste et gardent leur isolation tout seuls au remplissage.
  L'alimentation est deja cousue (stitch_power_motherboard.py), donc on ne route ICI que
  les signaux et les quatre residus de +5V a travers la coupure.

  Le contour N'EST PAS a l'origine : x 63,81..245,81, y 28,89..142,89. Tout est donc
  translate avant d'entrer dans la grille et retranslate a la sortie. L'oublier fait
  chercher hors carte et echouer sans rien dire.

  2,08 M cellules par couche : l'heuristique octile de strip_grid est INDISPENSABLE ici
  (voir sa docstring). Sans elle une seule liaison ne se termine pas.
"""
import os
import sys
import math
import time
import collections

import pcbnew

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from strip_grid import build, astar, to_tracks, configure, TRACK, VIA_D, VIA_DRILL, G
from board_edit import remove as brd_remove

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..', '..', '..'))
# --in <carte> OBLIGATOIRE depuis le 2026-10-08 : la carte de depart (.base, sortie du generateur avec
# l'alimentation cousue) n'est plus versionnee. La carte routee a recu depuis des retouches que ce routage
# complet effacerait (vias hors pastilles, pistes a 45 deg, logo, protection de presence pres de J3/J4) ;
# regenerer la base : README de ctrl_motherboard_smd_reordered. Le contour est lu sur Edge.Cuts.
if '--in' not in sys.argv:
    sys.exit('route_motherboard.py : --in <carte de depart .kicad_pcb> obligatoire (voir le README de la mere)')
SRC = sys.argv[sys.argv.index('--in') + 1]
DST = sys.argv[sys.argv.index('--out') + 1] if '--out' in sys.argv else SRC
# Sauvegarde de la passe principale. L'extension .kicad_pcb est OBLIGATOIRE : depuis
# KiCad 10, LoadBoard() rend None sur un fichier nomme autrement, sans message.
MAINPASS = DST[:-len('.kicad_pcb')] + '.mainpass.kicad_pcb' if DST.endswith('.kicad_pcb') else DST + '.mainpass.kicad_pcb'
# --via-cost N : cout d'un via dans l'A* (400 par defaut, voir strip_grid.configure).
VIA_COST_ARG = (int(sys.argv[sys.argv.index('--via-cost') + 1])
                if '--via-cost' in sys.argv else None)
# --complete <carte> : on ne route AUCUN signal. On reprend une carte deja routee et on ne
# comble que les liaisons d'alimentation qu'un plan coupe ne peut pas servir.
COMPLETE = (sys.argv[sys.argv.index('--complete') + 1]
            if '--complete' in sys.argv else None)
# --zone-one NET Aref Apad Bref Bpad : UNE seule liaison, dans SON PROPRE PROCESSUS.
#
# ⚠️ POURQUOI UN PROCESSUS PAR LIAISON. Le rip-up de zone defait et refait une vingtaine de
# nets d'un coup. Au bout d'un moment -- pas toujours au meme endroit -- le proxy SWIG de la
# CARTE perd son type : bd.GetTracks() rend un objet brut non iterable, et meme un
# pcbnew.LoadBoard() neuf dans le meme processus revient casse. J'ai essaye de recharger la
# carte entre deux liaisons : ca deplace le plantage, ca ne l'enleve pas. C'est la meme
# fragilite qui oblige deja stitch_power_motherboard.py a tourner a part. On ne la contourne
# pas, on la rend hors sujet : chaque tentative vit et meurt dans son propre processus.
# --diag NET Aref Apad Bref Bpad : aucune ecriture. Repond a UNE question, celle qu'un echec
# d'A* ne distingue pas : la liaison est-elle IMPOSSIBLE (aucun chemin dans la grille) ou
# seulement TROP CHERE (plafond d'exploration atteint) ? astar rend None dans les deux cas.
# Un parcours en largeur, sans couts ni tas, tranche en quelques secondes.
DIAG = None
if '--diag' in sys.argv:
    i = sys.argv.index('--diag')
    n, ar, ap, br, bp = sys.argv[i+1:i+6]
    DIAG = (n, (ar, ap), (br, bp))

ZONE_ONE = None
if '--zone-one' in sys.argv:
    i = sys.argv.index('--zone-one')
    n, ar, ap, br, bp = sys.argv[i+1:i+6]
    ZONE_ONE = (n, (ar, ap), (br, bp))
mm, FromMM = pcbnew.ToMM, pcbnew.FromMM

bd = pcbnew.LoadBoard(COMPLETE or SRC)
foots = list(bd.GetFootprints())
xs = [mm(v) for d in bd.GetDrawings() if d.GetLayer() == pcbnew.Edge_Cuts
      for v in (d.GetStart().x, d.GetEnd().x)]
ys = [mm(v) for d in bd.GetDrawings() if d.GetLayer() == pcbnew.Edge_Cuts
      for v in (d.GetStart().y, d.GetEnd().y)]
OX, OY = min(xs), min(ys)
BW, BH = max(xs) - OX, max(ys) - OY

pads = []
for f in foots:
    for p in f.Pads():
        bb = p.GetBoundingBox()
        th = p.GetAttribute() in (pcbnew.PAD_ATTRIB_PTH, pcbnew.PAD_ATTRIB_NPTH)
        lys = ('F', 'B') if th else (('B',) if f.IsFlipped() else ('F',))
        pads.append((f.GetReference(), p.GetNumber(), mm(bb.GetLeft()) - OX, mm(bb.GetTop()) - OY,
                     mm(bb.GetRight()) - OX, mm(bb.GetBottom()) - OY, p.GetNetname(), lys))
keepouts = []
for f in foots:
    for z in f.Zones():
        if not z.GetIsRuleArea():
            continue
        bb = z.GetBoundingBox()
        ls = z.GetLayerSet()
        lset = tuple(l for l, k in (('F', pcbnew.F_Cu), ('B', pcbnew.B_Cu)) if ls.Contains(k))
        keepouts.append((lset, mm(bb.GetLeft()) - OX, mm(bb.GetTop()) - OY,
                         mm(bb.GetRight()) - OX, mm(bb.GetBottom()) - OY))
print('%d keepouts d empreinte pris en compte' % len(keepouts))

P = {(r, n): (x0, y0, x1, y1) for r, n, x0, y0, x1, y1, _, _ in pads}
ESCAPE = {}
def ctr(ref, num):
    if (ref, num) in ESCAPE:
        return ESCAPE[(ref, num)]
    x0, y0, x1, y1 = P[(ref, num)]
    return ((x0 + x1) / 2, (y0 + y1) / 2)

# le cuivre deja pose (la couture d'alimentation) est un obstacle, pas un point de depart
tracks = []
for t in bd.GetTracks():
    if isinstance(t, pcbnew.PCB_VIA):
        x, y = mm(t.GetPosition().x) - OX, mm(t.GetPosition().y) - OY
        tracks.append(('F', x, y, x, y, mm(t.GetWidth(pcbnew.F_Cu)), t.GetNetname()))
        tracks.append(('B', x, y, x, y, mm(t.GetWidth(pcbnew.F_Cu)), t.GetNetname()))
    else:
        ly = 'F' if t.GetLayer() == pcbnew.F_Cu else 'B'
        tracks.append((ly, mm(t.GetStart().x) - OX, mm(t.GetStart().y) - OY,
                       mm(t.GetEnd().x) - OX, mm(t.GetEnd().y) - OY, mm(t.GetWidth()), t.GetNetname()))

def reread_tracks(board):
    """Le modele de cuivre, relu depuis une carte fraichement chargee."""
    out = []
    for t in board.GetTracks():
        if isinstance(t, pcbnew.PCB_VIA):
            x, y = mm(t.GetPosition().x) - OX, mm(t.GetPosition().y) - OY
            out.append(('F', x, y, x, y, mm(t.GetWidth(pcbnew.F_Cu)), t.GetNetname()))
            out.append(('B', x, y, x, y, mm(t.GetWidth(pcbnew.F_Cu)), t.GetNetname()))
        else:
            ly = 'F' if t.GetLayer() == pcbnew.F_Cu else 'B'
            out.append((ly, mm(t.GetStart().x) - OX, mm(t.GetStart().y) - OY,
                        mm(t.GetEnd().x) - OX, mm(t.GetEnd().y) - OY,
                        mm(t.GetWidth()), t.GetNetname()))
    return out


# dir_cost = 6 : un pas a contresens coute 60 % de plus qu un pas dans le bon sens
configure(BW, BH, (-99.0, -99.0), [], 0.1, dir_cost=6, diag_cost=18, via_cost=VIA_COST_ARG, edge=0.55)
nets = lambda name: bd.FindNet(name)

# Audit du 2026-10-01 : (1) +5V_OUT porte jusqu'a 2 A vers les XLR -> 0,8 mm, et son raccord au
# plan (F301.1) aussi ; (2) les nets PRIORITAIRES sont routes en premier avec un via quatre fois
# plus cher, pour rester au recto (paire CAN sans vias inutiles, +5V_OUT sans via de 0,3 mm a
# 2 A) ; (3) +5V_IN / +5V_F sont deja cables par les pistes larges de l'implantation : le
# routeur les doublait d'une piste de 0,2 mm.
NET_WIDTH = {'+12V_IN': 1.2, '+12V_OUT': 1.2}      # 12 V du cable : jusqu'a 2,5 A (fusible F301)
HOOK_WIDTH = {}
FIRST = ['+12V_IN', '+12V_OUT', 'CAN_H', 'CAN_L', 'CAN_H_BUS', 'CAN_L_BUS']
PRE_WIRED = {'+5V_IN', '+5V_F'}


def emit(path, net, stubs=(), width=None):
    w = width or NET_WIDTH.get(net, TRACK)
    segs, vias = to_tracks(path)
    segs = list(stubs) + segs
    for ly, ax, ay, bx, by in segs:
        t = pcbnew.PCB_TRACK(bd)
        t.SetStart(pcbnew.VECTOR2I(FromMM(ax + OX), FromMM(ay + OY)))
        t.SetEnd(pcbnew.VECTOR2I(FromMM(bx + OX), FromMM(by + OY)))
        t.SetWidth(FromMM(w)); t.SetLayer(pcbnew.F_Cu if ly == 'F' else pcbnew.B_Cu)
        t.SetNet(nets(net)); bd.Add(t)
        tracks.append((ly, ax, ay, bx, by, w, net))
    for vx, vy in vias:
        v = pcbnew.PCB_VIA(bd)
        v.SetPosition(pcbnew.VECTOR2I(FromMM(vx + OX), FromMM(vy + OY)))
        v.SetWidth(pcbnew.F_Cu, FromMM(VIA_D)); v.SetDrill(FromMM(VIA_DRILL))
        v.SetLayerPair(pcbnew.F_Cu, pcbnew.B_Cu); v.SetNet(nets(net)); bd.Add(v)
        tracks.append(('F', vx, vy, vx, vy, VIA_D, net))
        tracks.append(('B', vx, vy, vx, vy, VIA_D, net))
    return segs, vias

def link(net, src, dsts, use_existing=False):
    import strip_grid as SG
    SG.TRACK = NET_WIDTH.get(net, TRACK)               # isolation calculee pour la largeur du net
    base_via_cost = SG.VIA_COST
    if net in FIRST: SG.VIA_COST = base_via_cost * 4
    try:
        return _link(net, src, dsts, use_existing)
    finally:
        SG.TRACK = TRACK; SG.VIA_COST = base_via_cost


def _link(net, src, dsts, use_existing=False):
    g, goal = build(pads, tracks, net, dsts, use_existing=use_existing, keepouts=keepouts)
    # ⚠️ Une pastille a pas fin visee en DESTINATION doit etre atteinte par son via de sortie,
    # pas par la pastille : celle-ci est scellee par les vias d'escape de ses deux voisines
    # (fente de 0,3 mm entre eux, une piste isolee en demande 0,6). Mesure sur la mere
    # reordered (--diag) : les trois liaisons irrecuperables (U401.15, U401.16, U201.12)
    # avaient toutes la pastille TSSOP en destination -- le depart, lui, partait bien du
    # via. Le via devient donc une cible sur les deux faces ; le talon vers ctr(dst), qui
    # rend deja la position du via, referme la liaison.
    for d in dsts:
        if d in ESCAPE:
            ex, ey = ESCAPE[d]
            for L in (0, 1):
                g.stamp_box(goal, L, ex, ey, ex, ey, VIA_D / 2)
    if src in ESCAPE:
        ex, ey = ESCAPE[src]
        starts = [(0, ex, ey), (1, ex, ey)]      # le via de sortie donne les deux faces
    else:
        x0, y0, x1, y1 = P[src]
        lys = next(l for r, n, _a, _b, _c, _d, _e, l in pads if (r, n) == src)
        starts = [(0 if ly == 'F' else 1, ix * G, iy * G)
                  for ix in range(int(x0 / G), int(x1 / G) + 1)
                  for iy in range(int(y0 / G), int(y1 / G) + 1) for ly in lys]
    # Plafond PROPORTIONNEL a la distance. Mesure sur cette carte : une liaison routable
    # consomme environ 6 600 noeuds par millimetre -- 1 891 pour 5 mm, 941 023 pour
    # 141,8 mm. Un plafond fixe est donc soit inutile, soit meurtrier : a 400 000 il
    # tuait tout ce qui depassait 55 mm et rendait 60 echecs. A 20 000 par mm on garde
    # un facteur 3 de marge sur la mesure, tout en bornant une recherche vaine a une
    # quarantaine de secondes au lieu de l'infini.
    if dsts:
        span = max(math.dist(ctr(*src), ctr(*d)) for d in dsts)
    else:
        span = BW + BH
    cap = max(100_000, int(20_000 * span))
    pts = [ctr(*d) for d in dsts] if dsts else ()
    path = astar(g, goal, starts, pts, max_pops=cap)
    if not path:
        # REPLI : heuristique ponderee. Mesure au parcours en largeur, quatre liaisons de
        # cette carte ont un chemin qu'A* optimal n'atteint pas dans son plafond. On les
        # cherche alors sans exiger le meilleur chemin -- un chemin suffit.
        for hw in (3, 8):
            path = astar(g, goal, starts, pts, max_pops=cap, hw=hw)
            if path:
                print('      (trouve en repli, heuristique x%d)' % hw)
                break
    if not path:
        return False
    stubs = []
    sc = ctr(*src)
    if math.dist(sc, (path[0][1] * G, path[0][2] * G)) > 1e-6:
        stubs.append(('F' if path[0][0] == 0 else 'B', sc[0], sc[1], path[0][1] * G, path[0][2] * G))
    if dsts:
        dc = ctr(*dsts[0])
        if math.dist(dc, (path[-1][1] * G, path[-1][2] * G)) > 1e-6:
            stubs.append(('F' if path[-1][0] == 0 else 'B',
                          path[-1][1] * G, path[-1][2] * G, dc[0], dc[1]))
    emit(path, net, stubs)
    return True

# nets a router : tout sauf GND et les rails deja cousus, plus les quatre residus de +5V
bynet = collections.defaultdict(list)
for r, n, x0, y0, x1, y1, net, l in pads:
    if net and net not in ('GND', '+3V3') and net not in PRE_WIRED:
        bynet[net].append((r, n))
# ── sortie des boitiers a pas fin (escape routing) ───────────────────────────
# U201, U202 et U401 sont des TSSOP au pas de 0,65 : 0,25 mm entre pastilles, alors
# qu'une piste de 0,20 avec son isolation en demande 0,60. AUCUNE piste ne peut donc
# passer entre deux pastilles voisines -- chaque broche n'a qu'une sortie, vers
# l'exterieur du boitier, et un seul couloir pour la prendre.
#
# Si on route les nets dans un ordre quelconque, les premiers prennent les couloirs et
# les derniers n'ont plus de sortie : c'est exactement d'ou venaient les 9 echecs
# restants. On RESERVE donc les sorties d'abord, avant tout le reste.
#
# Ou mettre le via de sortie. A 0,65 de pas, deux vias de 0,60 cote a cote seraient a 0,65
# l'un de l'autre alors qu'il en faut 0,80 : on ne peut pas aligner tous les vias sur une
# rangee. La premiere version les DECALAIT en deux rangees vers l'exterieur (proche /
# lointaine). Mesure sur la mere reordered : la rangee PROCHE ne peut pas sortir droit --
# entre deux vias de la rangee lointaine il reste 0,70 mm pour une piste qui en demande
# 0,60 + 2 x 0,20 -- et doit repasser sous le boitier en B.Cu ; c'est ce qui a coince VU1.
#
# D'ou l'alternance DEHORS / DEDANS : une broche sur deux sort vers l'exterieur, l'autre vers
# l'interieur, SOUS le boitier, la ou un TSSOP a 2,7 a 5,7 mm libres entre ses deux rangees
# de pastilles. Chaque rangee de vias est alors a 1,30 de pas, sans rien devant elle : les
# vias exterieurs ont le couloir, les vias interieurs continuent sous le boitier en B.Cu et
# ressortent par les bouts. Le SC-70 (0,66 mm entre rangees) garde le decalage.
#
# Le via est REFUSE s'il tombe sur un via deja pose (la couture d'alimentation passe
# avant) ou sur une pastille d'un autre net ; on essaie alors l'autre cote, et sans cote
# libre la broche est routee directement.
FINE_PITCH = 0.80
ESCAPE_CLEAR = 0.45          # au-dela du bout de la pastille
ESCAPE_STAGGER = 0.80        # decalage de la seconde rangee (SC-70 seulement)
INNER_MIN = 2 * (ESCAPE_CLEAR + VIA_D / 2) + 0.20    # place minimale entre rangees pour sortir dedans

def via_free(x, y, net):
    """le via (x, y) ne touche ni un via/piste deja pose d'un autre net, ni une pastille."""
    for ly, ax, ay, bx, by, w, n in tracks:
        if n == net:
            continue
        ux, uy = bx - ax, by - ay
        l2 = ux * ux + uy * uy
        u = 0 if l2 == 0 else max(0, min(1, ((x - ax) * ux + (y - ay) * uy) / l2))
        if math.hypot(x - (ax + u * ux), y - (ay + u * uy)) < VIA_D / 2 + w / 2 + 0.25:
            return False
    for r, nu, x0, y0, x1, y1, n, lys in pads:
        if n == net:
            continue
        if math.hypot(max(x0 - x, 0, x - x1), max(y0 - y, 0, y - y1)) < VIA_D / 2 + 0.25:
            return False
    return True

def place_escapes():
    out = {}
    for f in foots:
        # ⚠️ Une broche NC porte un net « unconnected-(...) » : non vide, donc jusqu'ici elle
        # recevait une sortie avec son via. Mesure sur la mere reordered (--diag) : les
        # escapes de U401.17-20 formaient le mur qui enfermait U401.16 (VU5_SCL).
        # Ni les rails : ils sont deja cousus au plan par stitch_power_motherboard.py, et une
        # sortie de plus ne faisait qu'un via pendant (48 au DRC de l'essai 1).
        ps = [q for q in f.Pads() if q.GetNetname() and not q.GetNetname().startswith('unconnected-')
              and q.GetNetname() not in ('GND', '+3V3', '+5V')]
        # 6 et non 8 : le SC-70-6 (U502) est au pas de 0,65 avec des pastilles de 0,35 ; sa
        # broche 5 s'est retrouvee scellee entre ses deux voisines (essai 2, DISPLAY_DISCHARGE).
        if len(ps) < 3 or len(f.Pads()) < 6:
            continue
        cs = [(mm(q.GetPosition().x) - OX, mm(q.GetPosition().y) - OY) for q in f.Pads()]
        pitch = min((math.dist(a, b) for i, a in enumerate(cs) for b in cs[i+1:]), default=9)
        if pitch >= FINE_PITCH:
            continue
        fc = (mm(f.GetPosition().x) - OX, mm(f.GetPosition().y) - OY)
        n = 0
        for q in sorted(ps, key=lambda z: int(z.GetNumber()) if z.GetNumber().isdigit() else 0):
            bb = q.GetBoundingBox()
            px, py = mm(q.GetPosition().x) - OX, mm(q.GetPosition().y) - OY
            w, h = mm(bb.GetRight()-bb.GetLeft()), mm(bb.GetBottom()-bb.GetTop())
            # sortie perpendiculaire au flanc : suivant le grand axe de la pastille
            if w >= h:
                d = (1.0 if px >= fc[0] else -1.0, 0.0); reach = w/2
            else:
                d = (0.0, 1.0 if py >= fc[1] else -1.0); reach = h/2
            n += 1
            inner = 2 * abs((px - fc[0]) * d[0] + (py - fc[1]) * d[1]) - 2 * reach
            L_out = reach + ESCAPE_CLEAR
            if inner >= INNER_MIN:
                first_in = (n % 2 == 0)
                cands = [-(L_out), L_out] if first_in else [L_out, -(L_out)]
            else:
                cands = [L_out + (ESCAPE_STAGGER if n % 2 == 0 else 0.0)]
            for L in cands:
                ex, ey = px + d[0]*L, py + d[1]*L
                if via_free(ex, ey, q.GetNetname()):
                    emit_escape(q.GetNetname(), (px, py), (ex, ey))
                    out[(f.GetReference(), q.GetNumber())] = (ex, ey)
                    break
            else:
                print('   pas de sortie libre pour %s.%s, routage direct' % (f.GetReference(), q.GetNumber()))
    return out


def emit_escape(net, a, b):
    t = pcbnew.PCB_TRACK(bd)
    t.SetStart(pcbnew.VECTOR2I(FromMM(a[0] + OX), FromMM(a[1] + OY)))
    t.SetEnd(pcbnew.VECTOR2I(FromMM(b[0] + OX), FromMM(b[1] + OY)))
    t.SetWidth(FromMM(TRACK)); t.SetLayer(pcbnew.F_Cu); t.SetNet(nets(net)); bd.Add(t)
    tracks.append(('F', a[0], a[1], b[0], b[1], TRACK, net))
    v = pcbnew.PCB_VIA(bd)
    v.SetPosition(pcbnew.VECTOR2I(FromMM(b[0] + OX), FromMM(b[1] + OY)))
    v.SetWidth(pcbnew.F_Cu, FromMM(VIA_D)); v.SetDrill(FromMM(VIA_DRILL))
    v.SetLayerPair(pcbnew.F_Cu, pcbnew.B_Cu); v.SetNet(nets(net)); bd.Add(v)
    tracks.append(('F', b[0], b[1], b[0], b[1], VIA_D, net))
    tracks.append(('B', b[0], b[1], b[0], b[1], VIA_D, net))


def chain_order(members):
    """Un net a N pastilles est un CHEMIN, pas une etoile. L'ordre de decouverte des
    pastilles est arbitraire : sur MUX_SEL_A il donnait une chaine de 447 mm la ou le
    parcours geometrique en fait 166 -- les trois bus MUX_SEL traversaient la carte en
    zigzag, saturaient les passages, et finissaient par echouer eux-memes.

    Plus proche voisin depuis CHAQUE depart possible (on garde le meilleur), puis 2-opt.
    Sur neuf points c'est instantane et ca suffit largement."""
    if len(members) < 3:
        return members
    pts = {m: ctr(*m) for m in members}
    best, best_len = None, float('inf')
    for start in members:
        rem = [m for m in members if m != start]
        cur, path, L = start, [start], 0.0
        while rem:
            nxt = min(rem, key=lambda q: math.dist(pts[cur], pts[q]))
            L += math.dist(pts[cur], pts[nxt]); rem.remove(nxt); cur = nxt; path.append(cur)
        if L < best_len:
            best, best_len = path, L
    improved = True
    while improved:
        improved = False
        for i in range(len(best) - 2):
            for j in range(i + 2, len(best)):
                a, b = best[i], best[i+1]
                c = best[j]; d = best[j+1] if j + 1 < len(best) else None
                old_l = math.dist(pts[a], pts[b]) + (math.dist(pts[c], pts[d]) if d else 0)
                new_l = math.dist(pts[a], pts[c]) + (math.dist(pts[b], pts[d]) if d else 0)
                if new_l < old_l - 1e-9:
                    best[i+1:j+1] = reversed(best[i+1:j+1]); improved = True
    return best


# Ordre de routage : les LONGS d'abord. Trier par nombre de pastilles croissant mettait
# les trois bus MUX_SEL -- neuf pastilles chacun, d'un bout a l'autre de la carte -- en
# DERNIER, quand il ne reste plus de passage : 11 des 22 echecs de l'essai 3 etaient eux.
# Un net qui traverse la carte a besoin de l'espace libre ; une liaison courte et locale
# sait se faufiler ensuite.
def chain_len(ms):
    return sum(math.dist(ctr(*ms[i]), ctr(*ms[i+1])) for i in range(len(ms)-1))

ordered = [(net, chain_order(members)) for net, members in bynet.items()]
ordered.sort(key=lambda kv: FIRST.index(kv[0]) if kv[0] in FIRST else len(FIRST))   # prioritaires d'abord, le reste dans l'ordre
ordered.sort(key=lambda kv: -chain_len(kv[1]))
def escapes_from_board():
    """Mode --complete : les escapes sont deja sur la carte. On les RELIT plutot que de les
    recalculer -- via_free() tranche differemment quand tout le cuivre est pose, et une
    broche sans escape connue se route depuis sa pastille, scellee par ses voisines.
    L'escape d'une pastille = le via de son net a moins de 2 mm de son centre."""
    out = {}
    vias = [(x, y, n) for ly, x, y, bx, by, w, n in tracks if ly == 'F' and (x, y) == (bx, by) and w >= VIA_D - 1e-6]
    for f in foots:
        cs = [(mm(q.GetPosition().x) - OX, mm(q.GetPosition().y) - OY) for q in f.Pads()]
        pitch = min((math.dist(a, b) for i, a in enumerate(cs) for b in cs[i+1:]), default=9)
        if pitch >= FINE_PITCH or len(f.Pads()) < 6:
            continue
        for q in f.Pads():
            n = q.GetNetname()
            if not n or n.startswith('unconnected-') or n in ('GND', '+3V3', '+5V'):
                continue
            c = (mm(q.GetPosition().x) - OX, mm(q.GetPosition().y) - OY)
            near = [(math.dist(c, (x, y)), x, y) for x, y, vn in vias if vn == n and math.dist(c, (x, y)) < 2.0]
            if near:
                _d, x, y = min(near)
                out[(f.GetReference(), q.GetNumber())] = (x, y)
    return out

if not COMPLETE:
    ESCAPE.update(place_escapes())
    print('%d sorties de boitier a pas fin reservees' % len(ESCAPE))
else:
    ESCAPE.update(escapes_from_board())
    print('%d sorties de boitier a pas fin relues sur la carte' % len(ESCAPE))
print('%d nets a router, %d liaisons' % (len(ordered), sum(len(v) - 1 for _k, v in ordered)))
t0 = time.time(); ok = fail = 0
failures = []
if '--from-mainpass' in sys.argv:
    import json as _json
    bd = pcbnew.LoadBoard(MAINPASS)
    failures = [(n, tuple(a), tuple(b)) for n, a, b in _json.load(open(DST + '.failures.json'))]
    tracks = []
    for t in bd.GetTracks():
        if isinstance(t, pcbnew.PCB_VIA):
            x, y = mm(t.GetPosition().x) - OX, mm(t.GetPosition().y) - OY
            tracks.append(('F', x, y, x, y, mm(t.GetWidth(pcbnew.F_Cu)), t.GetNetname()))
            tracks.append(('B', x, y, x, y, mm(t.GetWidth(pcbnew.F_Cu)), t.GetNetname()))
        else:
            ly = 'F' if t.GetLayer() == pcbnew.F_Cu else 'B'
            tracks.append((ly, mm(t.GetStart().x)-OX, mm(t.GetStart().y)-OY,
                           mm(t.GetEnd().x)-OX, mm(t.GetEnd().y)-OY, mm(t.GetWidth()), t.GetNetname()))
    print('reprise depuis la passe principale : %d echecs a reprendre' % len(failures))
    # ⚠️ NE PAS vider `ordered` : le rip-up rejoue les nets ecartes d'apres `chains =
    # dict(ordered)`. Vide, il ne rejouait rien, annoncait « 0 perdue au rejeu » et
    # laissait 27 nets en l'air (mesure : 16 -> 73 manquantes, essai 3b). Le routage des
    # signaux est deja saute par SIGNALS.
SIGNALS = '--from-mainpass' not in sys.argv and not COMPLETE
for net, members in (ordered if SIGNALS else []):
    if len(members) < 2:
        continue
    done = [members[0]]
    for m in members[1:]:
        if link(net, done[-1], [m]):
            ok += 1; done.append(m)
        else:
            fail += 1
            failures.append((net, done[-1], m))
            print('   ECHEC %-18s %s.%s -> %s.%s' % (net, done[-1][0], done[-1][1], m[0], m[1]))
print('%d liaisons routees, %d echecs, %.0f s' % (ok, fail, time.time() - t0))

# ── complement d'alimentation ───────────────────────────────────────────────
# Le plan interne est COUPE : +3V3 au nord, +5V au sud. Une pastille d'alimentation qui
# tombe du mauvais cote de la coupe n'a aucun plan sous elle et reste orpheline. Sur cette
# carte ce sont les 11 broches +3V3 des connecteurs de potentiometres, toutes au sud : elles
# alimentent le HAUT des pots (6 x 10 kOhm par connecteur, ~2 mA), donc la largeur de piste
# ordinaire suffit -- la chute vaut quelques millivolts sur 3,3 V.
#
# On les enchaine, puis on raccroche la chaine a la pastille du MEME net la plus proche qui,
# elle, est couverte par le plan : la remontee se fait par son propre via de couture.
if DIAG:
    import collections as _c
    from strip_grid import NX, NY, idx as _idx
    net, a, b = DIAG
    g, goal = build(pads, tracks, net, [b], keepouts=keepouts)
    x0, y0, x1, y1 = P[a]
    lys = next(l for r, nu, _a, _b, _c2, _d, _e, l in pads if (r, nu) == a)
    starts = [(0 if ly == 'F' else 1, ix, iy)
              for ix in range(int(x0 / G), int(x1 / G) + 1)
              for iy in range(int(y0 / G), int(y1 / G) + 1) for ly in lys]
    seen = set(starts); q = _c.deque(starts); hit = False
    while q:
        L, ix, iy = q.popleft()
        if goal[_idx(L, ix, iy)]:
            hit = True; break
        for dx, dy in ((1,0),(-1,0),(0,1),(0,-1),(1,1),(1,-1),(-1,1),(-1,-1)):
            jx, jy = ix+dx, iy+dy
            if not (0 <= jx < NX and 0 <= jy < NY): continue
            m = (L, jx, jy)
            if m in seen: continue
            if g.block[_idx(L, jx, jy)] and not goal[_idx(L, jx, jy)]: continue
            if dx and dy and (g.block[_idx(L, ix+dx, iy)] or g.block[_idx(L, ix, iy+dy)]):
                continue
            seen.add(m); q.append(m)
        m = (1-L, ix, iy)
        if not g.novia[ix*NY+iy] and m not in seen and (
                not g.block[_idx(1-L, ix, iy)] or goal[_idx(1-L, ix, iy)]):
            seen.add(m); q.append(m)
    print('%s  %s.%s -> %s.%s : %s  (%d cases atteintes sur %d)'
          % (net, a[0], a[1], b[0], b[1],
             'UN CHEMIN EXISTE -- c est le plafond d exploration qui bloque' if hit
             else 'AUCUN CHEMIN -- la grille est reellement fermee',
             len(seen), 2*NX*NY))
    if not hit:
        # Flot inverse : depuis la pastille visee. Sa taille dit si elle est muree de pres
        # ou enfermee dans une POCHE d'espace libre isolee du reste de la carte.
        gx0, gy0, gx1, gy1 = P[b]
        blys = next(l for r, nu, _a, _b, _c2, _d, _e, l in pads if (r, nu) == b)
        bstarts = [(0 if ly == 'F' else 1, ix, iy)
                   for ix in range(int(gx0 / G), int(gx1 / G) + 1)
                   for iy in range(int(gy0 / G), int(gy1 / G) + 1) for ly in blys]
        seen2 = set(bstarts); q2 = _c.deque(bstarts)
        while q2:
            L, ix, iy = q2.popleft()
            for dx, dy in ((1,0),(-1,0),(0,1),(0,-1),(1,1),(1,-1),(-1,1),(-1,-1)):
                jx, jy = ix+dx, iy+dy
                if not (0 <= jx < NX and 0 <= jy < NY): continue
                m = (L, jx, jy)
                if m in seen2: continue
                if g.block[_idx(L, jx, jy)] and not goal[_idx(L, jx, jy)]: continue
                if dx and dy and (g.block[_idx(L, ix+dx, iy)] or g.block[_idx(L, ix, iy+dy)]):
                    continue
                seen2.add(m); q2.append(m)
            m = (1-L, ix, iy)
            if not g.novia[ix*NY+iy] and m not in seen2 and (
                    not g.block[_idx(1-L, ix, iy)] or goal[_idx(1-L, ix, iy)]):
                seen2.add(m); q2.append(m)
        xs = [ix for _L, ix, _iy in seen2]; ys = [iy for _L, _ix, iy in seen2]
        lays = {L for L, _ix, _iy in seen2}
        print('   poche autour de %s.%s : %d cases, x %.1f..%.1f mm, y %.1f..%.1f mm,'
              ' couches %s' % (b[0], b[1], len(seen2), min(xs)*G + OX, max(xs)*G + OX,
                               min(ys)*G + OY, max(ys)*G + OY,
                               ','.join('F.Cu' if L == 0 else 'B.Cu' for L in sorted(lays))))

        # DE QUOI est fait le mur ? Sans cela on rip-up a l'aveugle : sur cette carte le
        # mur s'est revele fait de choses que le rip-up ne retire JAMAIS (alimentation,
        # pastilles d'autres composants), d'ou 53 nets ecartes pour rien.
        wall = _c.Counter()
        seg = [(ly, ax, ay, bx, by, w, n) for ly, ax, ay, bx, by, w, n in tracks]
        for L, ix, iy in seen2:
            for dx, dy in ((1,0),(-1,0),(0,1),(0,-1)):
                jx, jy = ix+dx, iy+dy
                if not (0 <= jx < NX and 0 <= jy < NY): continue
                if (L, jx, jy) in seen2 or not g.block[_idx(L, jx, jy)]:
                    continue
                px, py = jx*G, jy*G
                best, who = 1e9, '?'
                for r, nu, qx0, qy0, qx1, qy1, qn, qlys in pads:
                    if ('F' if L == 0 else 'B') not in qlys: continue
                    d = math.hypot(max(qx0-px, 0, px-qx1), max(qy0-py, 0, py-qy1))
                    if d < best: best, who = d, 'pastille %s.%s [%s]' % (r, nu, qn)
                for ly, ax, ay, bx2, by2, w, n2 in seg:
                    if ly != ('F' if L == 0 else 'B'): continue
                    ux, uy = bx2-ax, by2-ay
                    l2 = ux*ux + uy*uy
                    u = 0 if l2 == 0 else max(0, min(1, ((px-ax)*ux + (py-ay)*uy)/l2))
                    d = math.hypot(px-(ax+u*ux), py-(ay+u*uy)) - w/2
                    if d < best: best, who = d, 'cuivre [%s]' % n2
                wall[who] += 1
        print('   le mur, par ce qui le forme :')
        for who, c in wall.most_common(12):
            print('      %-40s %5d cases' % (who, c))
        # Carte du voisinage de la pastille visee, pour VOIR ce qui la scelle.
        #   #  case interdite      .  case libre      O  la pastille visee
        #   o  case atteinte par le parcours depuis l autre bout
        cx, cy = int((gx0+gx1)/2/G), int((gy0+gy1)/2/G)
        for L, nom in ((0, 'F.Cu'), (1, 'B.Cu')):
            print('\n   %s autour de %s.%s (1 caractere = %.1f mm)' % (nom, b[0], b[1], G))
            for iy in range(cy-16, cy+17):
                row = ''
                for ix in range(cx-30, cx+31):
                    if not (0 <= ix < NX and 0 <= iy < NY):
                        row += ' '; continue
                    if goal[_idx(L, ix, iy)]:      row += 'O'
                    elif (L, ix, iy) in seen:      row += 'o'
                    elif g.block[_idx(L, ix, iy)]: row += '#'
                    else:                          row += '.'
                print('   ' + row)
    sys.exit(0)

# (definie ici, avant le mode --complete qui l'appelle : NameError vecu le 2026-09-30)
def restore_escapes(net):
    """Repose le talon pastille -> via de sortie de chaque broche a pas fin du net.

    rip() retire TOUT le cuivre d'un net, escapes comprises ; or le rejeu repart de la
    position du via (link() prend ESCAPE comme depart) et ne repose jamais le talon. Mesure
    sur l'essai 3 de la mere reordered : « 25 nets rejoues, 0 perdue au rejeu » et pourtant
    8 manquantes de plus -- les pastilles etaient en l'air. D'ou ce rappel dans rip()."""
    for (ref, num), (ex, ey) in ESCAPE.items():
        if any(r == ref and nu == num and n == net for r, nu, _a, _b, _c, _d, n, _l in pads):
            x0, y0, x1, y1 = P[(ref, num)]
            emit_escape(net, ((x0 + x1) / 2, (y0 + y1) / 2), (ex, ey))


def hook_to_plane(net, src):
    """Relie src au plan interne de `net` par un via pose dans la region du plan.

    La cible n'est pas une pastille mais TOUTE cellule a plus de 1 mm a l'interieur de la
    region du plan (plane_ok de l'implantation), ou un via est permis et ou rien ne bloque
    sur les deux faces. Dijkstra (sans heuristique) s'arrete a la premiere atteinte, donc
    la plus proche. Le via est pose a l'arrivee ; un via traversant touche In2."""
    import strip_grid as SG
    import motherboard_layout_reordered as LAY
    width = HOOK_WIDTH.get(src)
    SG.TRACK = width or TRACK
    g, goal = build(pads, tracks, net, [], keepouts=keepouts)
    SG.TRACK = TRACK
    NX, NY = SG.NX, SG.NY
    n_goal = 0
    for ix in range(NX):
        x = ix * G + OX
        for iy in range(NY):
            y = iy * G + OY
            if not all(LAY.plane_ok(net, x + dx, y + dy) for dx in (-1.0, 1.0) for dy in (-1.0, 1.0)):
                continue
            if g.novia[ix * NY + iy] or g.block[SG.idx(0, ix, iy)] or g.block[SG.idx(1, ix, iy)]:
                continue
            goal[SG.idx(0, ix, iy)] = 1; goal[SG.idx(1, ix, iy)] = 1; n_goal += 1
    if not n_goal:
        return False
    if src in ESCAPE:
        ex, ey = ESCAPE[src]; starts = [(0, ex, ey), (1, ex, ey)]
    else:
        x0, y0, x1, y1 = P[src]
        lys = next(l for r, n_, _a, _b, _c, _d, _e, l in pads if (r, n_) == src)
        starts = [(0 if ly == 'F' else 1, ix * G, iy * G)
                  for ix in range(int(x0 / G), int(x1 / G) + 1)
                  for iy in range(int(y0 / G), int(y1 / G) + 1) for ly in lys]
    path = astar(g, goal, starts, (), max_pops=1_500_000)
    if not path:
        return False
    stubs = []
    sc = ctr(*src)
    if math.dist(sc, (path[0][1] * G, path[0][2] * G)) > 1e-6:
        stubs.append(('F' if path[0][0] == 0 else 'B', sc[0], sc[1], path[0][1] * G, path[0][2] * G))
    emit(path, net, stubs, width=width)
    vx, vy = path[-1][1] * G, path[-1][2] * G
    v = pcbnew.PCB_VIA(bd); v.SetPosition(pcbnew.VECTOR2I(FromMM(vx + OX), FromMM(vy + OY)))
    v.SetWidth(pcbnew.F_Cu, FromMM(VIA_D)); v.SetDrill(FromMM(VIA_DRILL))
    v.SetLayerPair(pcbnew.F_Cu, pcbnew.B_Cu); v.SetNet(nets(net)); bd.Add(v)
    tracks.append(('F', vx, vy, vx, vy, VIA_D, net)); tracks.append(('B', vx, vy, vx, vy, VIA_D, net))
    return True


if COMPLETE and not ZONE_ONE:
    zones = [(z.GetNetname(), z.Outline()) for z in bd.Zones()]
    plane_nets = {n for n, _o in zones}
    covered, orphan = collections.defaultdict(list), collections.defaultdict(list)
    for f in foots:
        for pd in f.Pads():
            n = pd.GetNetname()
            if n not in plane_nets:
                continue
            pos = pd.GetPosition()
            inside = any(zn == n and o.Contains(pos) for zn, o in zones)
            (covered if inside else orphan)[n].append((f.GetReference(), pd.GetNumber()))

    t0 = time.time(); ok = fail = 0
    for n, orphans in sorted(orphan.items()):
        if not covered[n]:
            print('   %s : %d pastilles orphelines et AUCUNE couverte -- rien a quoi'
                  ' raccrocher' % (n, len(orphans)))
            continue
        print('%s : %d pastilles hors plan, %d couvertes' % (n, len(orphans), len(covered[n])))
        chain = chain_order(orphans)
        for i in range(len(chain) - 1):
            if link(n, chain[i], [chain[i+1]]):
                ok += 1
            else:
                fail += 1
                print('   ECHEC %-10s %s.%s -> %s.%s'
                      % (n, chain[i][0], chain[i][1], chain[i+1][0], chain[i+1][1]))
        # raccroche au plan : d'abord par un via pose N'IMPORTE OU dans la region du plan
        # (le plus court chemin, sans dependre d'une pastille precise), sinon par la
        # pastille couverte la plus proche d'un bout de chaine. Le +3V3 de RGB-3 (18
        # pastilles sur la rangee des connecteurs, plan au nord de la coupe) echouait par
        # pastille : le seul candidat proche, C101.1, est enferme derriere U101.
        hooked = None
        for e in sorted((chain[0], chain[-1]), key=lambda q: ctr(*q)[1]):
            if hook_to_plane(n, e):
                hooked = e; break
        if hooked:
            ok += 1
            print('   raccroche au plan par un via depuis %s.%s' % hooked)
        else:
            end, anchor = min(((e, c) for e in (chain[0], chain[-1]) for c in covered[n]),
                              key=lambda p: math.dist(ctr(*p[0]), ctr(*p[1])))
            if link(n, end, [anchor]):
                ok += 1
                print('   raccroche au plan par %s.%s' % (anchor[0], anchor[1]))
            else:
                fail += 1
                print('   ECHEC du raccrochement au plan pour %s' % n)
    print('%d liaisons d alimentation posees, %d echecs, %.0f s' % (ok, fail, time.time() - t0))

    # ── reprise des liaisons de signal encore manquantes ──────────────────────────
    # L'elagage des vias inutilisees a libere de la place ; une liaison qui echouait peut
    # passer maintenant. On demande a KiCad CE QUI MANQUE plutot que de le deduire : son
    # rapport DRC donne, pour chaque liaison absente, la position des deux pastilles.
    import subprocess, json as _j, tempfile
    tmp = os.path.join(tempfile.gettempdir(), 'complement_drc')
    bd.Save(tmp + '.kicad_pcb')
    cli = os.path.expanduser('~/Applications/KiCad/KiCad.app/Contents/MacOS/kicad-cli')
    subprocess.run([cli, 'pcb', 'drc', '--format', 'json', '-o', tmp + '.json',
                    tmp + '.kicad_pcb'], capture_output=True)
    bypos = {}
    for f in foots:
        for pd in f.Pads():
            q = pd.GetPosition()
            bypos[(round(mm(q.x), 2), round(mm(q.y), 2))] = (f.GetReference(), pd.GetNumber())
    netof = {(r, nu): n for r, nu, _a, _b, _c, _d, n, _l in pads}
    missing, whole = [], set()
    for it in _j.load(open(tmp + '.json')).get('unconnected_items', []):
        ends = [bypos.get((round(x['pos']['x'], 2), round(x['pos']['y'], 2)))
                for x in it.get('items', [])]
        got = [e for e in ends if e and e in P]
        if len(got) == 2:
            missing.append((netof[got[0]], got[0], got[1]))
        elif len(got) == 1:
            # ⚠️ Un item de DRC ne designe pas toujours une pastille : il peut nommer une
            # PISTE ( « Piste [VU5_SCL] ... | Pad 16 de U401 » ). Chercher deux pastilles et
            # renoncer sinon avait SILENCIEUSEMENT saute VU5_SCL. Ce net-la, on le refait
            # entierement -- c'est de toute facon ce dont un net a moitie pose a besoin.
            whole.add(netof[got[0]])

    chains0 = dict(ordered)
    if whole:
        print('%d net(s) a refaire en entier : %s' % (len(whole), ', '.join(sorted(whole))))
        for n in sorted(whole):
            for t in [q for q in bd.GetTracks() if q.GetNetname() == n]:
                brd_remove(bd, t)
            tracks = [q for q in tracks if q[6] != n]
            restore_escapes(n)
            m = chains0.get(n, [])
            for i in range(len(m) - 1):
                if not link(n, m[i], [m[i+1]]):
                    failures.append((n, m[i], m[i+1]))

    print('%d liaisons de signal encore manquantes' % len(missing))
    for net, a, b in missing:
        if link(net, a, [b]):
            print('   REPRISE OK %-16s %s.%s -> %s.%s' % (net, a[0], a[1], b[0], b[1]))
        else:
            failures.append((net, a, b))


# La passe principale coute 48 minutes. On la sauve, avec ses echecs, pour pouvoir
# retravailler le rip-up sans la repayer : --from-mainpass repart de la.
import json as _json
if not COMPLETE:
    bd.Save(MAINPASS)
    _json.dump([[n, list(a), list(b)] for n, a, b in failures],
               open(DST + '.failures.json', 'w'))

# ── rip-up cible ────────────────────────────────────────────────────────────
# Mon A* route SEQUENTIELLEMENT : une piste posee ne bouge plus. Un echec veut donc dire
# « le passage etait libre quand un autre net est passe, plus maintenant ». La reponse
# classique est de RETIRER les nets qui bouchent, router celui qui a echoue, puis remettre
# les autres. On se limite aux trois nets dont le cuivre est le plus proche de la liaison
# manquante : au-dela, on defait plus qu'on ne repare.

def net_tracks(net):
    return [t for t in bd.GetTracks() if t.GetNetname() == net]

def rip(net):
    """retire du modele ET de la carte tout le cuivre d'un net ; rend de quoi le refaire"""
    global tracks
    saved = [t for t in bd.GetTracks() if t.GetNetname() == net]
    for t in saved:
        brd_remove(bd, t)
    tracks = [q for q in tracks if q[6] != net]
    restore_escapes(net)
    return saved

# Le rip-up defait pour refaire : plus on autorise de victimes, plus on repare, mais plus
# on risque de casser autre chose. Trois suffisent quand la carte sort du routeur ; on va
# plus loin en mode complement, ou il ne reste qu'une poignee de liaisons a sauver.
# --zone-only : on saute le rip-up cible pour aller droit au rip-up de zone. Utile pour
# reprendre une carte ou le cible a DEJA echoue sur les memes liaisons -- le repayer coute
# quarante minutes pour rien.
DEPTH = 0 if '--zone-only' in sys.argv else (6 if COMPLETE else 3)
# Rayon du couloir vide par le rip-up de zone. Le regler trop court est inefficace ET
# invisible : a 6 mm on vidait l'INTERIEUR de la poche qui enferme U104.13 sans jamais
# toucher les pistes qui la referment, a 8-10 mm de la pastille. Le diagnostic --diag
# mesure la poche ; prendre un rayon plus grand qu'elle.
ZONE_R = float(sys.argv[sys.argv.index('--zone-r') + 1]) if '--zone-r' in sys.argv else 6.0

# --accept-loss N : tolere que le rip-up de zone rende la carte momentanement MOINS bonne,
# de N liaisons au plus, quand la liaison visee, elle, est passee.
#
# Par defaut 0, et c'est le bon reglage : sans cela on echangerait une liaison manquante
# contre une autre, indefiniment. Mais mesure sur POT_FXA_1 : la liaison passait, et l'essai
# etait jete parce que le rejeu des 53 nets ecartes en perdait 2 -- or ces 2-la, le rip-up
# CIBLE sait les rattraper, lui qui ne touche que trois voisins. Refuser en bloc revenait
# donc a jeter une reparation reussie a cause d'un degat reparable.
#
# A n'employer qu'en enchainant une passe de recuperation derriere, et a garder petit : la
# regression est reelle tant que cette passe n'a pas tourne.
ACCEPT_LOSS = (int(sys.argv[sys.argv.index('--accept-loss') + 1])
               if '--accept-loss' in sys.argv else 0)
if failures or ZONE_ONE:
    print('rip-up cible sur %d liaisons (jusqu a %d victimes) :' % (len(failures), DEPTH))
    t1 = time.time(); recovered = 0; stubborn = []
    bd.BuildConnectivity()
    missing_now = bd.GetConnectivity().GetUnconnectedCount(True)

    def tkey(t):
        """Cle GEOMETRIQUE d'un bout de cuivre. Pas l'identite de l'objet : GetTracks()
        rend de NOUVEAUX proxies SWIG a chaque appel, donc id() ne repere rien, et
        PCB_TRACK n'est meme pas hachable."""
        if isinstance(t, pcbnew.PCB_VIA):
            return ('V', round(mm(t.GetPosition().x), 4), round(mm(t.GetPosition().y), 4),
                    round(mm(t.GetWidth(pcbnew.F_Cu)), 3), t.GetNetname())
        return ('T', t.GetLayer(), round(mm(t.GetStart().x), 4), round(mm(t.GetStart().y), 4),
                round(mm(t.GetEnd().x), 4), round(mm(t.GetEnd().y), 4),
                round(mm(t.GetWidth()), 3), t.GetNetname())

    def rebuild(k):
        if k[0] == 'V':
            v = pcbnew.PCB_VIA(bd)
            v.SetPosition(pcbnew.VECTOR2I(FromMM(k[1]), FromMM(k[2])))
            v.SetWidth(pcbnew.F_Cu, FromMM(k[3])); v.SetDrill(FromMM(VIA_DRILL))
            v.SetLayerPair(pcbnew.F_Cu, pcbnew.B_Cu); v.SetNet(nets(k[4])); bd.Add(v)
        else:
            t = pcbnew.PCB_TRACK(bd)
            t.SetStart(pcbnew.VECTOR2I(FromMM(k[2]), FromMM(k[3])))
            t.SetEnd(pcbnew.VECTOR2I(FromMM(k[4]), FromMM(k[5])))
            t.SetWidth(FromMM(k[6])); t.SetLayer(k[1]); t.SetNet(nets(k[7])); bd.Add(t)

    def snapshot():
        return {tkey(t) for t in bd.GetTracks()}, list(tracks)

    def rollback(snap):
        """RETIRE d'abord tout ce que la tentative a pose, PUIS remet ce qui manque.
        Ne pas retirer d'abord etait le bug de l'essai 5 : le cuivre de la tentative et
        celui restaure se superposaient, d'ou 199 courts-circuits et 164 croisements."""
        global tracks
        keep, saved_tracks = snap
        for t in list(bd.GetTracks()):
            if tkey(t) not in keep:
                brd_remove(bd, t)
        present = {tkey(t) for t in bd.GetTracks()}
        for k in keep - present:
            rebuild(k)
        tracks = list(saved_tracks)

    def rip(net):
        global tracks
        for t in [q for q in bd.GetTracks() if q.GetNetname() == net]:
            brd_remove(bd, t)
        tracks = [q for q in tracks if q[6] != net]
        restore_escapes(net)

    chains = dict(ordered)
    for net, a, b in list(failures):
        ca, cb = ctr(*a), ctr(*b)
        near = {}
        for ly, ax, ay, bx, by, w, n in tracks:
            if n in (net, 'GND', '+3V3', '+5V'):
                continue
            for px, py in (ca, cb, ((ca[0]+cb[0])/2, (ca[1]+cb[1])/2)):
                ux, uy = bx-ax, by-ay
                l2 = ux*ux + uy*uy
                u = 0 if l2 == 0 else max(0, min(1, ((px-ax)*ux + (py-ay)*uy)/l2))
                near[n] = min(near.get(n, 9e9), math.hypot(px-(ax+u*ux), py-(ay+u*uy)))
        order = [n for n, _d in sorted(near.items(), key=lambda kv: kv[1])][:DEPTH]
        done = False
        for k in range(1, len(order) + 1):
            snap = snapshot()
            victims = order[:k]
            for v in victims:
                rip(v)
            if link(net, a, [b]):
                ms = [chains.get(v, []) for v in victims]
                for v, m in zip(victims, ms):
                    for i in range(len(m) - 1):
                        link(v, m[i], [m[i+1]])
                # ⚠️ C'EST LA CONNECTIVITE QUI TRANCHE, PAS LA VALEUR DE RETOUR DE link().
                # Juger la reparation sur link() a laisse VU5_SCL a moitie reconstruit :
                # link() rendait vrai en repartant de la via de sortie du net victime, sans
                # jamais reposer le troncon pastille -> via. Le net comptait comme refait et
                # la liaison manquait quand meme.
                bd.BuildConnectivity()
                if bd.GetConnectivity().GetUnconnectedCount(True) < missing_now:
                    missing_now = bd.GetConnectivity().GetUnconnectedCount(True)
                    print('   RECUPERE %-18s en retirant %s' % (net, ', '.join(victims)))
                    recovered += 1; done = True; break
            rollback(snap)
        if not done:
            stubborn.append((net, a, b))
    print('%d liaisons recuperees par rip-up cible, %.0f s' % (recovered, time.time() - t1))

    # ── rip-up de ZONE ────────────────────────────────────────────────────────────
    # Ce qui resiste au rip-up cible n'est pas bloque par TROIS nets en particulier : c'est
    # une congestion LOCALE. Ecarter les voisins un a un ne la defait pas, parce qu'il faut
    # les deplacer TOUS ENSEMBLE pour degager un passage. On vide donc tout un couloir
    # autour de la liaison, on pose d'abord celle qui manquait -- elle a le choix en
    # premier, c'est tout l'interet -- puis on refait le reste, les longs d'abord.
    targets = [ZONE_ONE] if ZONE_ONE else stubborn
    if targets:
        t2 = time.time(); zrec = 0
        print('rip-up de zone sur %d liaison(s) (rayon %.0f mm) :' % (len(targets), ZONE_R))
        for net, a, b in targets:
            ca, cb = ctr(*a), ctr(*b)
            victims = set()
            for ly, ax, ay, bx, by, w, n in tracks:
                if n in (net, 'GND', '+3V3', '+5V'):
                    continue
                for px, py in (ca, cb, ((ca[0]+cb[0])/2, (ca[1]+cb[1])/2)):
                    ux, uy = bx-ax, by-ay
                    l2 = ux*ux + uy*uy
                    u = 0 if l2 == 0 else max(0, min(1, ((px-ax)*ux + (py-ay)*uy)/l2))
                    if math.hypot(px-(ax+u*ux), py-(ay+u*uy)) <= ZONE_R:
                        victims.add(n); break
            if not victims:
                print('   IRRECUPERABLE %-18s %s.%s -> %s.%s -- rien a ecarter'
                      % (net, a[0], a[1], b[0], b[1]))
                continue
            try:
                snap = snapshot()
                for v in victims:
                    rip(v)
                link(net, a, [b])
                perdus = 0
                for v in sorted(victims, key=lambda n: -chain_len(chains.get(n, []))):
                    m = chains.get(v, [])
                    for i in range(len(m) - 1):
                        if not link(v, m[i], [m[i+1]]):
                            perdus += 1
                bd.BuildConnectivity()
                now = bd.GetConnectivity().GetUnconnectedCount(True)
                if now < missing_now or (ACCEPT_LOSS and perdus
                                         and now <= missing_now + ACCEPT_LOSS):
                    mot = ('RECUPERE' if now < missing_now else 'POSEE, a recuperer')
                    print('   %-18s %-18s en rejouant %d nets (manquantes %d -> %d,'
                          ' %d perdue(s) au rejeu)'
                          % (mot, net, len(victims), missing_now, now, perdus))
                    missing_now = now; zrec += 1
                else:
                    rollback(snap)
                    print('   IRRECUPERABLE %-18s %s.%s -> %s.%s -- %d nets rejoues,'
                          ' %d liaison(s) perdue(s) au rejeu, manquantes %d -> %d'
                          % (net, a[0], a[1], b[0], b[1], len(victims), perdus,
                             missing_now, now))
            except Exception as exc:
                # Le processus est perdu, mais la carte sur le disque, elle, est intacte :
                # le pilote enchaine sur la liaison suivante avec un processus neuf.
                import traceback
                print('   ABANDON %-18s -- %s' % (net, exc))
                traceback.print_exc()
                sys.exit(3)
        print('%d liaison(s) recuperee(s) par rip-up de zone, %.0f s' % (zrec, time.time() - t2))
pcbnew.ZONE_FILLER(bd).Fill(bd.Zones())
bd.Save(DST)
print('ecrit dans', DST)
