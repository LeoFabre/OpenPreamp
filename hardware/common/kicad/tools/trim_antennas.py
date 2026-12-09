#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Retire les vias inutilisees et les talons de piste laisses par le routage.

    ~/Applications/KiCad/KiCad.app/Contents/Frameworks/Python.framework/Versions/3.9/bin/python3 \
        hardware/common/kicad/tools/trim_antennas.py [--dry-run] [--par-drc] carte.kicad_pcb

--par-drc : au lieu de proposer les candidats par la geometrie, on DEMANDE A KICAD. Son
rapport DRC donne la position de chaque bout de cuivre qu'il juge en l'air, on retire
exactement ceux-la, et on recommence jusqu'a ce qu'il n'en signale plus -- chaque retrait en
decouvrant d'autres. Indispensable apres fix_corners : le chanfreinage laisse des talons que
le test geometrique ne voit pas, parce que leur extremite libre frole le corps d'une autre
piste. L'oracle de connectivite garde son droit de veto, donc un talon qui porte en fait la
liaison reste en place et le tour s'arrete.

Deux residus apparaissent sur une carte routee automatiquement :

  1. VIAS ORPHELINES. route_motherboard.py reserve une via de sortie sous chaque broche de
     boitier a pas fin, AVANT de router, parce qu'une fois les pistes posees plus rien ne
     passe entre deux pattes a 0,65 mm. A* n'en emprunte qu'une partie : les autres restent
     sur la carte, percees et payees, reliees a du cuivre d'un seul cote. Sans effet
     electrique, mais c'est un percage pour rien et KiCad les signale (via_dangling).

  2. TALONS. Le rip-up retire tout le cuivre d'un net victime puis le refait ; la
     reconstruction repart parfois de la via de sortie sans reposer le troncon pad -> via.
     Il reste un bout de piste rattache a une seule extremite (track_dangling).

⚠️ LA GEOMETRIE NE DECIDE PAS, ELLE PROPOSE. Une premiere version jugeait un bout de cuivre
sur ses seules extremites. Elle a retire 48 vias et 72 troncons, fait tomber le DRC de 61 a
18 -- et CASSE trois nets au passage (BOOTH_STATUS_B, VU4_SCL, MASTER_STATUS_R), qui
avaient un chemin complet EN PLUS de leur antenne. Un test geometrique ne voit pas qu'un
bout de cuivre porte la liaison ; seule la connectivite le sait.

Donc : la geometrie propose un candidat, on le retire, on demande son compte de liaisons
manquantes a KiCad, et on le REMET si le compte a monte. BuildConnectivity coute 40 ms sur
la carte mere -- verifier chaque candidat un par un est largement abordable.

⚠️ LES VIAS DES NETS A PLAN sont hors sujet. Une via de couture (GND, +3V3, +5V) ne touche
legitimement AUCUNE piste : elle relie deux zones. La juger sur ses pistes la declarerait
orpheline et decoudrait les plans. Les nets a zone sont releves sur la carte, jamais codes
en dur.

LEURS PISTES NON PLUS -- et pour une raison qui n'a rien d'evident. Sur un net a plan, la
connectivite passe TOUJOURS : c'est le plan qui assure la liaison. L'oracle ne sait donc
plus distinguer une antenne d'une piste simplement redondante avec le plan, et il approuve
tout. Essaye : 491 troncons retires, 0 liaison perdue... et le DRC passe de 21 a 113, avec
86 vias laissees en l'air. NE PAS REESSAYER.

Deux exceptions bornees, qui ne peuvent pas partir en cascade :

  - les segments de LONGUEUR NULLE, quel que soit leur net : ils ne relient rien par
    construction, l'oracle n'a pas a en juger. Le chanfreinage en produit quand il ramene
    les deux bouts d'un segment au meme point ;
  - les pistes de net a plan qui pendaient DES LE PREMIER TOUR. Une antenne existe des
    l'etat initial ; la cascade, elle, est un artefact du filet. On les propose donc au
    premier tour seulement -- et l'oracle garde son droit de veto.
"""
import sys, os, math, collections

sys.path.insert(0, os.path.expanduser(
    '~/Applications/KiCad/KiCad.app/Contents/Frameworks/'
    'Python.framework/Versions/3.9/lib/python3.9/site-packages'))
import pcbnew

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from board_edit import remove as brd_remove

mm = pcbnew.ToMM
FromMM = pcbnew.FromMM
TOL = 0.06          # mm -- tolerance de coincidence bout a bout


def key(p):
    return (round(mm(p.x), 3), round(mm(p.y), 3))


def touches(a, b):
    return abs(a[0] - b[0]) <= TOL and abs(a[1] - b[1]) <= TOL


def on_segment(pt, a, b):
    """pt tombe-t-il SUR le corps du segment a->b, extremites comprises ?

    link() reutilise le cuivre deja pose, donc une piste peut demarrer au MILIEU d'une
    autre (jonction en T). Cette extremite-la ne coincide avec aucune autre extremite."""
    ux, uy = b[0] - a[0], b[1] - a[1]
    l2 = ux * ux + uy * uy
    if l2 == 0:
        return touches(pt, a)
    u = max(0.0, min(1.0, ((pt[0] - a[0]) * ux + (pt[1] - a[1]) * uy) / l2))
    dx, dy = pt[0] - (a[0] + u * ux), pt[1] - (a[1] + u * uy)
    return dx * dx + dy * dy <= TOL * TOL


def descriptor(t):
    """De quoi refaire le bout de cuivre a l'identique s'il faut le remettre."""
    if isinstance(t, pcbnew.PCB_VIA):
        p = t.GetPosition()
        return ('V', p.x, p.y, t.GetWidth(pcbnew.F_Cu), t.GetDrill(),
                t.TopLayer(), t.BottomLayer(), t.GetNetCode())
    return ('T', t.GetStart().x, t.GetStart().y, t.GetEnd().x, t.GetEnd().y,
            t.GetWidth(), t.GetLayer(), t.GetNetCode())


def restore(bd, d):
    if d[0] == 'V':
        v = pcbnew.PCB_VIA(bd)
        v.SetPosition(pcbnew.VECTOR2I(d[1], d[2]))
        v.SetWidth(pcbnew.F_Cu, d[3]); v.SetDrill(d[4])
        v.SetLayerPair(d[5], d[6]); v.SetNetCode(d[7]); bd.Add(v)
    else:
        t = pcbnew.PCB_TRACK(bd)
        t.SetStart(pcbnew.VECTOR2I(d[1], d[2])); t.SetEnd(pcbnew.VECTOR2I(d[3], d[4]))
        t.SetWidth(d[5]); t.SetLayer(d[6]); t.SetNetCode(d[7]); bd.Add(t)


def candidates(bd, planes, pads, protected, premier_tour=False):
    """Les bouts de cuivre rattaches par une seule extremite. Proposition, pas verdict.

    ⚠️ DEUX ROLES A NE PAS CONFONDRE. TOUT le cuivre sert d'ANCRAGE -- y compris celui des
    nets a plan -- parce qu'une piste d'alimentation se termine justement sur une via de
    couture. Seule la SELECTION DES CANDIDATS est restreinte. Avoir exclu les vias de plan
    de l'ancrage faisait paraitre pendantes presque toutes les pistes d'alimentation : 294
    troncons retires et le DRC a 124.
    """
    segs, vias = [], []
    for t in bd.GetTracks():
        (vias if isinstance(t, pcbnew.PCB_VIA) else segs).append(t)

    hits = collections.defaultdict(lambda: collections.defaultdict(int))
    bodies = collections.defaultdict(list)
    for s in segs:
        n, ly = s.GetNetname(), s.GetLayer()
        for p in (s.GetStart(), s.GetEnd()):
            hits[n][(key(p), ly)] += 1
        bodies[(n, ly)].append((key(s.GetStart()), key(s.GetEnd()), s))

    out = [s for s in segs if key(s.GetStart()) == key(s.GetEnd())]

    for v in vias:
        n, k = v.GetNetname(), key(v.GetPosition())
        if n in planes or (n, k, 'V') in protected:
            continue
        layers = {ly for (pt, ly), c in hits[n].items() if c and touches(pt, k)}
        if len(layers) < 2 and not any(touches(pk, k) for pk, _ls in pads[n]):
            out.append(v)

    for s in segs:
        n, ly = s.GetNetname(), s.GetLayer()
        if key(s.GetStart()) == key(s.GetEnd()):
            continue
        if n in planes and not premier_tour:
            continue
        if (n, key(s.GetStart()), key(s.GetEnd()), 'T') in protected:
            continue
        for p in (s.GetStart(), s.GetEnd()):
            k = key(p)
            if hits[n][(k, ly)] - 1:
                continue
            if any(touches(pk, k) and ls.Contains(ly) for pk, ls in pads[n]):
                continue
            if any(touches(key(v.GetPosition()), k) for v in vias if v.GetNetname() == n):
                continue
            if any(on_segment(k, a, b) for a, b, q in bodies[(n, ly)] if q is not s):
                continue
            out.append(s)
            break
    return out


def trim(path, dry_run=False):
    bd = pcbnew.LoadBoard(path)
    planes = {z.GetNetname() for z in bd.Zones()}
    pads = collections.defaultdict(list)
    for fp in bd.GetFootprints():
        for p in fp.Pads():
            pads[p.GetNetname()].append((key(p.GetPosition()), p.GetLayerSet()))

    bd.BuildConnectivity()
    baseline = bd.GetConnectivity().GetUnconnectedCount(True)
    start = baseline

    protected = set()
    nv = nt = kept = 0
    for tour in range(20):                   # point fixe ; 20 tours est tres large
        cands = candidates(bd, planes, pads, protected, premier_tour=(tour == 0))
        if not cands:
            break
        moved = False
        for t in cands:
            d = descriptor(t)
            is_via = d[0] == 'V'
            tag = ((t.GetNetname(), key(t.GetPosition()), 'V') if is_via else
                   (t.GetNetname(), key(t.GetStart()), key(t.GetEnd()), 'T'))
            brd_remove(bd, t)
            bd.BuildConnectivity()
            if bd.GetConnectivity().GetUnconnectedCount(True) > baseline:
                restore(bd, d)               # il PORTAIT la liaison -- on le remet
                bd.BuildConnectivity()
                protected.add(tag)
                kept += 1
            else:
                nv, nt = nv + is_via, nt + (not is_via)
                moved = True
        if not moved:
            break

    bd.BuildConnectivity()
    final = bd.GetConnectivity().GetUnconnectedCount(True)
    print('%-28s  %3d vias, %3d troncons retires | %d gardes | liaisons manquantes %d -> %d%s'
          % (os.path.basename(path), nv, nt, kept, start, final,
             '  (essai a blanc)' if dry_run else ''))
    assert final <= start, 'le nettoyage a casse une liaison -- carte NON enregistree'
    if not dry_run and (nv or nt):
        pcbnew.ZONE_FILLER(bd).Fill(bd.Zones())
        bd.Save(path)
    return nv + nt


def trim_par_drc(path, dry_run=False):
    """Retire ce que le DRC de KiCad designe comme en l'air, jusqu'a stabilite."""
    import subprocess, json, tempfile
    cli = os.path.expanduser('~/Applications/KiCad/KiCad.app/Contents/MacOS/kicad-cli')
    rap = os.path.join(tempfile.gettempdir(), 'trim_par_drc.json')
    total = 0
    for tour in range(10):
        subprocess.run([cli, 'pcb', 'drc', '--format', 'json', '-o', rap, path],
                       capture_output=True)
        # ⚠️ ON REPERE PAR UUID, PAS PAR POSITION. Un bout en l'air tombe souvent sur un
        # point ou d'autres pistes se rejoignent legitimement : sur la mere, 17 bouts
        # signales correspondaient a 45 pistes. Les retirer toutes cassait la carte, et la
        # garde refusait alors la totalite du tour -- l'outil ne retirait plus rien du tout.
        # Le rapport DRC donne l'uuid de l'element fautif : c'est exact, et insensible a la
        # langue de l'interface.
        # On prend aussi les VIAS que le DRC declare en l'air. Les vias d'alimentation sont
        # hors de portee du test geometrique (une via de couture ne touche legitimement
        # aucune piste), mais KiCad, lui, sait distinguer : il ne signale pas une via qui
        # relie deux zones. Sa designation est donc sure la ou la geometrie ne l'est pas.
        cibles = {v['items'][0]['uuid'] for v in json.load(open(rap))['violations']
                  if v['type'] in ('track_dangling', 'via_dangling')
                  and v['items'][0].get('uuid')}
        if not cibles:
            break
        # position du bout en l'air, pour pouvoir TRONQUER plutot que supprimer
        bouts = {v['items'][0]['uuid']: (v['items'][0]['pos']['x'], v['items'][0]['pos']['y'])
                 for v in json.load(open(rap))['violations']
                 if v['items'][0].get('uuid') and v['items'][0].get('pos')}
        bd = pcbnew.LoadBoard(path)
        bd.BuildConnectivity()
        base = bd.GetConnectivity().GetUnconnectedCount(True)
        n = 0
        for t in list(bd.GetTracks()):
            if t.m_Uuid.AsString() not in cibles:
                continue
            uid = t.m_Uuid.AsString()
            via = isinstance(t, pcbnew.PCB_VIA)
            sauve = (None if via else ((t.GetStart().x, t.GetStart().y),
                                       (t.GetEnd().x, t.GetEnd().y),
                                       t.GetWidth(), t.GetLayer(), t.GetNetCode()))
            brd_remove(bd, t)
            bd.BuildConnectivity()
            if bd.GetConnectivity().GetUnconnectedCount(True) <= base:
                n += 1
                continue
            # Supprimer casserait : c'est qu'une autre piste s'accroche EN PLEIN MILIEU de
            # celle-ci. On la remet, puis on la TRONQUE jusqu'a son dernier point d'accroche
            # -- l'antenne part, la liaison reste.
            r = pcbnew.PCB_TRACK(bd)
            r.SetStart(pcbnew.VECTOR2I(sauve[0][0], sauve[0][1]))
            r.SetEnd(pcbnew.VECTOR2I(sauve[1][0], sauve[1][1]))
            r.SetWidth(sauve[2]); r.SetLayer(sauve[3]); r.SetNetCode(sauve[4])
            bd.Add(r); bd.BuildConnectivity()
            if via:
                continue
            a, b_ = (mm(r.GetStart().x), mm(r.GetStart().y)), (mm(r.GetEnd().x), mm(r.GetEnd().y))
            ancres = []
            for q in bd.GetTracks():
                if q.GetNetCode() != r.GetNetCode() or q.m_Uuid.AsString() == uid:
                    continue
                pts = ([(mm(q.GetPosition().x), mm(q.GetPosition().y))] if isinstance(q, pcbnew.PCB_VIA)
                       else [(mm(q.GetStart().x), mm(q.GetStart().y)),
                             (mm(q.GetEnd().x), mm(q.GetEnd().y))])
                if not isinstance(q, pcbnew.PCB_VIA) and q.GetLayer() != r.GetLayer():
                    continue
                for pp in pts:
                    if on_segment(pp, a, b_):
                        ancres.append(pp)
            if not ancres:
                continue
            # ⚠️ LE BOUT LIBRE SE DEDUIT DE LA GEOMETRIE, PAS DU RAPPORT. La position que
            # donne le DRC designe l'element, pas forcement son extremite fautive : sur la
            # mere elle pointait le bout BIEN ACCROCHE, et tronquer d'apres elle ne faisait
            # rien. Le bout libre est celui qu'aucune ancre ne touche.
            def accroche(bout):
                return any(touches(pp, bout) for pp in ancres)
            if accroche(a) and not accroche(b_):
                loin, libre = a, b_
            elif accroche(b_) and not accroche(a):
                loin, libre = b_, a
            else:
                continue
            # on coupe a l'ancre la plus proche du bout libre, sans l'atteindre
            best = min((pp for pp in ancres
                        if math.hypot(pp[0]-libre[0], pp[1]-libre[1]) > 0.05),
                       key=lambda pp: math.hypot(pp[0]-libre[0], pp[1]-libre[1]),
                       default=None)
            if best is None:
                continue
            (r.SetStart if loin is b_ else r.SetEnd)(
                pcbnew.VECTOR2I(pcbnew.FromMM(loin[0]), pcbnew.FromMM(loin[1])))
            (r.SetEnd if loin is b_ else r.SetStart)(
                pcbnew.VECTOR2I(pcbnew.FromMM(best[0]), pcbnew.FromMM(best[1])))
            bd.BuildConnectivity()
            if bd.GetConnectivity().GetUnconnectedCount(True) > base:
                r.SetStart(pcbnew.VECTOR2I(sauve[0][0], sauve[0][1]))
                r.SetEnd(pcbnew.VECTOR2I(sauve[1][0], sauve[1][1]))
                bd.BuildConnectivity()
            else:
                n += 1
        if not n:
            break
        total += n
        if not dry_run:
            pcbnew.ZONE_FILLER(bd).Fill(bd.Zones())
            bd.Save(path)
    print('%-28s  %3d troncons retires en %d tour(s), designes par le DRC%s'
          % (os.path.basename(path), total, tour, '  (essai a blanc)' if dry_run else ''))


if __name__ == '__main__':
    args = [a for a in sys.argv[1:] if not a.startswith('--')]
    dry = '--dry-run' in sys.argv
    for p in args:
        if '--par-drc' in sys.argv:
            trim_par_drc(p, dry)
        else:
            trim(p, dry)
