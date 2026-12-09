#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Supprime les virages a angle droit ou aigu, et les segments en double.

    ~/Applications/KiCad/KiCad.app/Contents/Frameworks/Python.framework/Versions/3.9/bin/python3 \
        hardware/common/kicad/tools/fix_corners.py [--dry-run] [carte ...]

REGLE DU PROJET : aucun virage a 90 degres, ni a plus fort. Une piste tourne a 45 degres.
Un angle droit, et pire un angle aigu, forme un PIEGE A ACIDE en gravure -- le bain stagne
dans le coin interieur et sur-grave la piste -- et concentre le champ en pointe. Les vias
ne sont pas concernes : ils n'ont pas de direction.

Convention de mesure : l'angle entre les DEUX segments qui se rejoignent.
    180 deg = tout droit        135 deg = virage a 45 deg, conforme
     90 deg = angle droit          45 deg = virage a 135 deg, aigu
      0 deg = segment double, ou piste qui revient sur elle-meme

Deux corrections, dans cet ordre :

  1. DEDOUBLONNAGE. Des segments rigoureusement identiques -- memes extremites, meme
     couche, meme net -- apparaissent en double sur les cartes routees a la main. Sans
     effet electrique, mais ils faussent tout comptage et alourdissent les gerbers.

  2. CHANFREIN. Chaque coin trop vif est remplace par deux segments raccourcis et une
     diagonale a 45 degres. Le retrait vaut au plus 40 % du bras le plus court, pour ne
     jamais manger un segment entier.

Les coins dont un bras est plus court que MIN_ARM ne sont PAS chanfreines : il n'y a pas
la place. Ils sont signales pour inspection.

⚠️ NE PAS « absorber » les segments courts. Essaye : sur une grille a 0,1 mm un pas
diagonal vaut 0,141 mm, donc une regle « plus court que sa largeur » avale des segments
de routage parfaitement legitimes -- 43 sur input_strip_rgb, qui etait deja propre. Les
quelques artefacts de raccord aux pastilles qui restent ne coutent rien : leurs bras sont
plus courts que la largeur de piste, donc le cuivre y est un seul pate et l'angle qu'ils
forment n'existe pas physiquement.
"""
import math
import os
import shutil
import sys
import time

import pcbnew

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from board_edit import remove as brd_remove

mm, FromMM = pcbnew.ToMM, pcbnew.FromMM
ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..', '..', '..'))
PCBDIR = os.path.join(ROOT, 'hardware', 'main_module', 'pcb')
BOARDS = ['moses_band_rgb', 'vu_strip_rgb', 'input_strip_rgb', 'fx_returns_rgb',
          'eq_block', 'eq_block_2band', 'ctrl_motherboard_smd_reordered']
DRY = '--dry-run' in sys.argv
SHARP = 134.0       # tout coin sous 134 deg entre segments = virage plus vif que 45 deg
MIN_ARM = 0.15      # en deca, pas la place de chanfreiner


def key(t):
    a = (round(mm(t.GetStart().x), 4), round(mm(t.GetStart().y), 4))
    b = (round(mm(t.GetEnd().x), 4), round(mm(t.GetEnd().y), 4))
    return (min(a, b), max(a, b), t.GetLayer(), t.GetNetname(), round(mm(t.GetWidth()), 4))


for name in ([a for a in sys.argv[1:] if not a.startswith('--')] or BOARDS):
    # On accepte le nom d'une carte du projet, ou un CHEMIN direct -- indispensable pour
    # travailler sur une copie avant de l'installer.
    path = (name if name.endswith('.kicad_pcb')
            else os.path.join(PCBDIR, name, name + '.kicad_pcb'))
    name = os.path.basename(path)[:-len('.kicad_pcb')]
    if not os.path.exists(path):
        print('%-22s absente' % name); continue
    bd = pcbnew.LoadBoard(path)

    # --- 1. doublons ---------------------------------------------------------
    seen, dups = set(), []
    for t in bd.GetTracks():
        if isinstance(t, pcbnew.PCB_VIA):
            continue
        k = key(t)
        if k in seen:
            dups.append(t)
        else:
            seen.add(k)

    # --- 2. coins trop vifs --------------------------------------------------
    segs = [t for t in bd.GetTracks() if not isinstance(t, pcbnew.PCB_VIA) and t not in dups]
    ends = {}
    for t in segs:
        for p, q in ((t.GetStart(), t.GetEnd()), (t.GetEnd(), t.GetStart())):
            k = ((round(mm(p.x), 3), round(mm(p.y), 3)), t.GetLayer(), t.GetNetname())
            ends.setdefault(k, []).append((t, (mm(q.x), mm(q.y))))
    sharp, tooshort = [], []
    for (pt, _ly, _net), nb in ends.items():
        if len(nb) != 2:
            continue
        (t1, p1), (t2, p2) = nb
        v1 = (p1[0]-pt[0], p1[1]-pt[1]); v2 = (p2[0]-pt[0], p2[1]-pt[1])
        n1, n2 = math.hypot(*v1), math.hypot(*v2)
        if n1 < 1e-9 or n2 < 1e-9:
            continue
        ang = math.degrees(math.acos(max(-1, min(1, (v1[0]*v2[0]+v1[1]*v2[1])/(n1*n2)))))
        if ang > SHARP:
            continue
        if min(n1, n2) < MIN_ARM:
            tooshort.append((round(ang), pt, min(n1, n2))); continue
        sharp.append((pt, t1, p1, n1, t2, p2, n2, ang))

    msg = []
    if dups: msg.append('%d doublons' % len(dups))
    if sharp: msg.append('%d coins chanfreines' % len(sharp))
    if tooshort: msg.append('%d coins trop courts pour un chanfrein' % len(tooshort))
    print('%-22s %s' % (name, ', '.join(msg) or 'rien a faire'))
    for a, pt, arm in sorted(tooshort)[:6]:
        print('      a inspecter : %3d deg en (%.3f,%.3f), bras %.2f mm' % (a, pt[0], pt[1], arm))
    if (not dups and not sharp) or DRY:
        continue

    # Le chanfrein rapproche du cuivre voisin : on le VERIFIE avant de l'accepter, et on
    # le retrecit tant qu'il ne passe pas. Deux chanfreins avaient sinon cree des
    # violations d'isolation a 0,1937 mm sur vu_strip_rgb.
    others = []
    for f in bd.GetFootprints():
        for q in f.Pads():
            bb = q.GetBoundingBox()
            others.append((q.GetNetname(), q.GetLayerSet(), mm(bb.GetLeft()), mm(bb.GetTop()),
                           mm(bb.GetRight()), mm(bb.GetBottom())))

    def chamfer_ok(a, b, layer, net, half):
        for n, lset, l, t, r, bt in others:
            if n == net or not lset.Contains(layer):
                continue
            for k in range(11):
                px = a[0] + (b[0]-a[0])*k/10.0; py = a[1] + (b[1]-a[1])*k/10.0
                # a EPS pres : un coin deja pile sur l isolation rendrait le chanfrein
                # impossible pour 1e-9, alors qu il ne rapproche rien.
                if math.hypot(px-min(max(px, l), r), py-min(max(py, t), bt)) < half + 0.2 - 1e-6:
                    return False
        return True

    # La sauvegarde va A COTE de la carte traitee, pas dans l'arborescence du projet :
    # sinon travailler sur une copie hors projet echoue au moment de sauvegarder.
    bak = os.path.join(os.path.dirname(os.path.abspath(path)), name + '-backups')
    os.makedirs(bak, exist_ok=True)
    shutil.copy(path, os.path.join(bak, '%s-%s-avant-chanfreins.kicad_pcb'
                                   % (name, time.strftime('%Y-%m-%d_%H%M%S'))))
    for t in dups:
        brd_remove(bd, t)

    bd.BuildConnectivity()
    baseline = bd.GetConnectivity().GetUnconnectedCount(True)

    # --- 1 bis. REBROUSSEMENTS ------------------------------------------------
    # Un « coin » a 0 degre n'est pas un virage : c'est une piste qui REPART SUR
    # ELLE-MEME. link() en produit en reutilisant du cuivre deja pose -- il va jusqu'a une
    # pastille et revient par le meme chemin. Le chanfrein n'a aucun sens dessus, et
    # essayer d'en poser un fait osciller fix_corners avec trim_antennas indefiniment :
    # l'un biseaute, l'autre retire le brin devenu pendant, et le coin revient.
    # Le remede est de retirer le brin COURT, qui est entierement recouvert par le long.
    replies = 0
    for pt, t1, p1, n1, t2, p2, n2, ang in list(sharp):
        if ang > 10.0:
            continue
        court, long_, nc, nl = ((t1, t2, n1, n2) if n1 <= n2 else (t2, t1, n2, n1))
        pc = p1 if court is t1 else p2
        pl = p2 if court is t1 else p1
        # le brin court est-il bien couche sur le long ?
        ux, uy = (pl[0]-pt[0])/nl, (pl[1]-pt[1])/nl
        proj = (pc[0]-pt[0])*ux + (pc[1]-pt[1])*uy
        ecart = math.hypot(pc[0]-(pt[0]+proj*ux), pc[1]-(pt[1]+proj*uy))
        if proj <= 0 or ecart > 0.05:
            continue
        sauve = ((court.GetStart().x, court.GetStart().y),
                 (court.GetEnd().x, court.GetEnd().y),
                 court.GetWidth(), court.GetLayer(), court.GetNetCode())
        brd_remove(bd, court)
        bd.BuildConnectivity()
        if bd.GetConnectivity().GetUnconnectedCount(True) > baseline:
            r = pcbnew.PCB_TRACK(bd)
            r.SetStart(pcbnew.VECTOR2I(sauve[0][0], sauve[0][1]))
            r.SetEnd(pcbnew.VECTOR2I(sauve[1][0], sauve[1][1]))
            r.SetWidth(sauve[2]); r.SetLayer(sauve[3]); r.SetNetCode(sauve[4])
            bd.Add(r); bd.BuildConnectivity()
        else:
            replies += 1
            sharp.remove((pt, t1, p1, n1, t2, p2, n2, ang))
    if replies:
        print('      %d rebroussements retires (piste couchee sur elle-meme)' % replies)

    posed = casses = 0
    for pt, t1, p1, n1, t2, p2, n2, _ang in sharp:
        half = mm(t1.GetWidth()) / 2.0
        a = b = None
        for frac in (0.4, 0.3, 0.22, 0.15, 0.1):
            d = min(0.5, frac * min(n1, n2))
            aa = (pt[0] + (p1[0]-pt[0])/n1*d, pt[1] + (p1[1]-pt[1])/n1*d)
            bb_ = (pt[0] + (p2[0]-pt[0])/n2*d, pt[1] + (p2[1]-pt[1])/n2*d)
            if chamfer_ok(aa, bb_, t1.GetLayer(), t1.GetNetname(), half):
                a, b = aa, bb_; break
        if a is None:
            continue
        posed += 1
        o1 = ((t1.GetStart().x, t1.GetStart().y), (t1.GetEnd().x, t1.GetEnd().y))
        o2 = ((t2.GetStart().x, t2.GetStart().y), (t2.GetEnd().x, t2.GetEnd().y))
        for t, new in ((t1, a), (t2, b)):
            s = (mm(t.GetStart().x), mm(t.GetStart().y))
            if math.dist(s, pt) < 1e-3:
                t.SetStart(pcbnew.VECTOR2I(FromMM(new[0]), FromMM(new[1])))
            else:
                t.SetEnd(pcbnew.VECTOR2I(FromMM(new[0]), FromMM(new[1])))
        ch = pcbnew.PCB_TRACK(bd)
        ch.SetStart(pcbnew.VECTOR2I(FromMM(a[0]), FromMM(a[1])))
        ch.SetEnd(pcbnew.VECTOR2I(FromMM(b[0]), FromMM(b[1])))
        ch.SetWidth(t1.GetWidth()); ch.SetLayer(t1.GetLayer()); ch.SetNet(t1.GetNet())
        bd.Add(ch)

        # ⚠️ ON VERIFIE CHAQUE CHANFREIN AUPRES DE LA CONNECTIVITE. Un coin peut reposer
        # sur une VIA ou une PASTILLE : raccourcir ses deux bras tire alors l'extremite
        # HORS du via, et la liaison tombe. Vecu sur la carte mere -- 52 chanfreins ont
        # fait passer les liaisons manquantes de 0 a 7, avec 19 talons et 7 vias
        # orphelines, sans que rien ne le signale. Le test d'isolation ne voit pas ca :
        # le cuivre reste legal, il ne se touche simplement plus.
        bd.BuildConnectivity()
        if bd.GetConnectivity().GetUnconnectedCount(True) > baseline:
            brd_remove(bd, ch)
            for t, (os_, oe_) in ((t1, o1), (t2, o2)):
                t.SetStart(pcbnew.VECTOR2I(os_[0], os_[1]))
                t.SetEnd(pcbnew.VECTOR2I(oe_[0], oe_[1]))
            bd.BuildConnectivity()
            posed -= 1; casses += 1
    if posed != len(sharp):
        print('      %d chanfreins refuses faute d isolation'
              % (len(sharp) - posed - casses))
    if casses:
        print('      %d chanfreins annules : le coin portait la liaison' % casses)
    bd.BuildConnectivity()
    final = bd.GetConnectivity().GetUnconnectedCount(True)
    assert final <= baseline, 'chanfreins : liaisons %d -> %d, carte NON enregistree' % (
        baseline, final)
    pcbnew.ZONE_FILLER(bd).Fill(bd.Zones())
    bd.Save(path)
