#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Deplace quelques composants d'une carte DEJA routee et ne refait que ce qui les concerne.

    KPY=~/Applications/KiCad/KiCad.app/Contents/Frameworks/Python.framework/Versions/3.9/bin/python3
    $KPY hardware/common/kicad/tools/relocate_parts.py <spec.json>

Le reste de la carte n'est PAS touche : pas de rip-up de voisins (route_motherboard.py --zone-one, lui, defait et
refait une vingtaine de nets autour de la liaison, donc perdrait les retouches a la main et le redressement a 45 deg).

spec.json :
  board        carte a modifier ; out : fichier ecrit (peut etre le meme)
  window       [x0, y0, x1, y1] mm : la seule region ou l'on route (grille A* de strip_grid, pas 0,1 mm)
  rip_nets     nets de signal entierement retires puis reroutes (aucun plan ni zone sur ces nets)
  planes       {net: couche interne} : une pastille de ce net est reliee par un via a cote d'elle
  moves        dans l'ordre : {"ref", "anchors": [[pastille, ref_cible, pastille_cible], ...], "radius"}
               la position retenue minimise la somme des distances pastille -> pastille cible, sous contraintes :
               aucun chevauchement de courtyard, aucun cuivre etranger au recto sous une pastille (isolation
               0,2 mm), aucun via sous une pastille (regle via-in-pad), pastilles a 0,5 mm du bord.
  route_order  {net: [[ref, pastille], ...]} ordre de raccordement (sinon : plus proche voisin)
Ensuite : zones remplies, enregistrement. La DRC et octilinear_cleanup.py se lancent a part.
"""
import json
import math
import os
import sys

import pcbnew

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from board_edit import remove as brd_remove  # noqa: E402  (jamais board.Remove : voir board_edit.py)

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import strip_grid as SG  # noqa: E402

mm, MM = pcbnew.ToMM, pcbnew.FromMM
CLR = 0.2
TAP_W = 0.3


def V(x, y):
    return pcbnew.VECTOR2I(MM(x), MM(y))


class Ctx:
    def __init__(self, spec):
        self.spec = spec
        self.b = pcbnew.LoadBoard(spec['board'])
        self.edge = self.b.GetBoardEdgesBoundingBox()
        self.netinfo = {n.GetNetname(): n for n in self.b.GetNetInfo().NetsByName().values()}

    def fp(self, ref):
        # pas FindFootprintByReference : il rend un SwigPyObject brut sur KiCad 10 (meme fragilite SWIG que
        # route_motherboard.py) ; GetFootprints() rend des proxies types
        for f in self.b.GetFootprints():
            if f.GetReference() == ref:
                return f
        raise KeyError(ref)

    def pad(self, ref, num):
        for p in self.fp(ref).Pads():
            if p.GetNumber() == num:
                return p
        raise KeyError((ref, num))


# ── 1. arrachage ─────────────────────────────────────────────────────────────
def rip(ctx):
    b, rip_nets = ctx.b, set(ctx.spec['rip_nets'])
    ctx.old_pads = [p.GetPosition() for mv in ctx.spec['moves'] for p in ctx.fp(mv['ref']).Pads()]
    gone = 0
    for t in list(b.GetTracks()):
        if t.GetNetname() in rip_nets:
            brd_remove(b, t)
            gone += 1
    # bouts d'alimentation des pieces deplacees : de la pastille jusqu'au premier via ou embranchement
    for mv in ctx.spec['moves']:
        for p in ctx.fp(mv['ref']).Pads():
            net = p.GetNetname()
            if net in rip_nets or not net:
                continue
            gone += strip_stub(ctx, p)
    print('arrachage : %d pistes et vias retires' % gone)


def strip_stub(ctx, pad):
    b, net = ctx.b, pad.GetNetname()
    tr = [t for t in b.GetTracks() if t.GetNetname() == net]
    segs = [t for t in tr if t.GetClass() == 'PCB_TRACK']
    vias = [t for t in tr if t.GetClass() == 'PCB_VIA']
    other_pads = [q for f in b.GetFootprints() for q in f.Pads() if q.GetNetname() == net and q is not pad
                  and not (q.GetParentFootprint().GetReference() == pad.GetParentFootprint().GetReference()
                           and q.GetNumber() == pad.GetNumber())]

    def at_pad(pt, p):
        return p.HitTest(pcbnew.VECTOR2I(*pt))

    def ends(s):
        return [(s.GetStart().x, s.GetStart().y), (s.GetEnd().x, s.GetEnd().y)]
    removed, frontier = 0, [pt for s in segs for pt in ends(s) if at_pad(pt, pad)]
    seen = set()
    while frontier:
        pt = frontier.pop()
        if pt in seen:
            continue
        seen.add(pt)
        touching = [s for s in segs if pt in ends(s)]
        for s in touching:
            other = [e for e in ends(s) if e != pt]
            o = other[0] if other else pt
            brd_remove(b, s)
            segs.remove(s)
            removed += 1
            via = [v for v in vias if (v.GetPosition().x, v.GetPosition().y) == o]
            deg = sum(1 for q in segs if o in ends(q))
            if via:
                if deg == 0:            # prise de plan qui ne servait qu'a cette pastille
                    brd_remove(b, via[0])
                    vias.remove(via[0])
                    removed += 1
                continue
            if any(at_pad(o, q) for q in other_pads) or deg != 1:
                continue                # autre pastille ou embranchement : on s'arrete
            frontier.append(o)
    return removed


# ── 2. placement ─────────────────────────────────────────────────────────────
def obstacles_near(ctx, x, y, r, ref):
    b = ctx.b
    box = pcbnew.BOX2I(V(x - r, y - r), pcbnew.VECTOR2L(MM(2 * r), MM(2 * r)))
    tracks = [t for t in b.GetTracks() if t.GetBoundingBox().Intersects(box)]
    pads = [p for f in b.GetFootprints() if f.GetReference() != ref for p in f.Pads()
            if p.GetBoundingBox().Intersects(box)]
    crts = []
    for f in b.GetFootprints():
        if f.GetReference() == ref:
            continue
        c = f.GetCourtyard(pcbnew.F_CrtYd)
        if c.OutlineCount() and c.BBox().Intersects(box):
            crts.append(c)
    return tracks, pads, crts


def placement_ok(ctx, f, tracks, pads, crts, overhang=0.0):
    my = f.GetCourtyard(pcbnew.F_CrtYd)
    for c in crts:
        if my.Collide(c.Outline(0), 0) if my.OutlineCount() and c.OutlineCount() else False:
            return False
    e = ctx.edge
    if my.OutlineCount():               # le corps de la piece reste sur la carte (vecu : J5 qui debordait de 3 mm)
        cb, oh = my.BBox(), MM(overhang)
        if cb.GetLeft() < e.GetLeft() - oh or cb.GetRight() > e.GetRight() + oh or cb.GetTop() < e.GetTop() - oh \
                or cb.GetBottom() > e.GetBottom() + oh:
            return False
    for p in f.Pads():
        bb = p.GetBoundingBox()
        if (mm(bb.GetLeft() - e.GetLeft()) < 0.5 or mm(e.GetRight() - bb.GetRight()) < 0.5
                or mm(bb.GetTop() - e.GetTop()) < 0.5 or mm(e.GetBottom() - bb.GetBottom()) < 0.5):
            return False
        sh = p.GetEffectiveShape(pcbnew.F_Cu)
        th = p.GetAttribute() == pcbnew.PAD_ATTRIB_PTH
        for t in tracks:
            if th and t.GetClass() != 'PCB_VIA' and t.GetLayer() == pcbnew.B_Cu and t.GetNetname() != p.GetNetname():
                # pastille traversante : le cuivre du verso compte autant que celui du recto
                if p.GetEffectiveShape(pcbnew.B_Cu).Collide(t.GetEffectiveShape(pcbnew.B_Cu), MM(CLR)):
                    return False
            if t.GetClass() == 'PCB_VIA':
                # aucun via sous une pastille, quel que soit le net (regle via-in-pad) ; cuivre etranger a 0,2
                clr = MM(CLR) if t.GetNetname() != p.GetNetname() else MM(0.05)
                if sh.Collide(t.GetEffectiveShape(pcbnew.F_Cu), clr):
                    return False
            elif t.GetLayer() == pcbnew.F_Cu and t.GetNetname() != p.GetNetname():
                if sh.Collide(t.GetEffectiveShape(pcbnew.F_Cu), MM(CLR)):
                    return False
        for q in pads:
            if q.IsOnLayer(pcbnew.F_Cu) and q.GetNetname() != p.GetNetname():
                if sh.Collide(q.GetEffectiveShape(pcbnew.F_Cu), MM(CLR)):
                    return False
            if th and q.IsOnLayer(pcbnew.B_Cu) and q.GetNetname() != p.GetNetname():
                if p.GetEffectiveShape(pcbnew.B_Cu).Collide(q.GetEffectiveShape(pcbnew.B_Cu), MM(CLR)):
                    return False
    return True


def place(ctx):
    for i, ref in enumerate(ctx.spec.get('park', [])):     # libere une place occupee par une piece qui part
        ctx.fp(ref).SetPosition(V(400 + 30 * i, 400))
    for mv in ctx.spec['moves']:
        f = ctx.fp(mv['ref'])
        anchors = [(a[0], V(a[1], a[2]) if isinstance(a[1], (int, float)) else ctx.pad(a[1], a[2]).GetPosition())
                   for a in mv['anchors']]
        tx = sum(mm(a[1].x) for a in anchors) / len(anchors)
        ty = sum(mm(a[1].y) for a in anchors) / len(anchors)
        R = mv.get('radius', 6.0)
        tracks, pads, crts = obstacles_near(ctx, tx, ty, R + 4, mv['ref'])
        old = (f.GetPosition(), f.GetOrientationDegrees())
        best = None
        cands = []
        st = mv.get('step', 0.25)
        steps = int(R / st)
        reg = mv.get('region')          # [x0, y0, x1, y1] : centres de piece admis
        for ix in range(-steps, steps + 1):
            for iy in range(-steps, steps + 1):
                x, y = tx + ix * st, ty + iy * st
                if math.hypot(ix, iy) * st > R:
                    continue
                if reg and not (reg[0] <= x <= reg[2] and reg[1] <= y <= reg[3]):
                    continue
                for rot in mv.get('rots', (0, 90, 180, 270)):
                    f.SetPosition(V(x, y))
                    f.SetOrientationDegrees(rot)
                    score = 0.0
                    for num, tgt in anchors:
                        pp = [p for p in f.Pads() if p.GetNumber() == num][0].GetPosition()
                        score += math.hypot(mm(pp.x - tgt.x), mm(pp.y - tgt.y))
                    if best and score >= best[0] and 'route_check' not in mv:
                        continue
                    if placement_ok(ctx, f, tracks, pads, crts, mv.get('edge_overhang', 0.0)):
                        best = (score, x, y, rot)
                        cands.append(best)
        if not best:
            f.SetPosition(old[0])
            f.SetOrientationDegrees(old[1])
            raise SystemExit('PLACEMENT IMPOSSIBLE : %s dans un rayon de %.1f mm' % (mv['ref'], R))
        if 'route_check' in mv:
            # la distance a vol d'oiseau ne suffit pas : C305 a 3,3 mm de U303.8 se reliait par 34 mm et 4 vias,
            # des pistes d'autres nets passant entre les deux. On garde la meilleure position dont la liaison est courte.
            pad_num, (tref, tpad), lmax = mv['route_check']['pad'], mv['route_check']['to'], mv['route_check']['max']
            ok = None
            for score, x, y, rot in sorted(set(cands))[:80]:
                f.SetPosition(V(x, y))
                f.SetOrientationDegrees(rot)
                p = [q for q in f.Pads() if q.GetNumber() == pad_num][0]
                tp = ctx.pad(tref, tpad)
                cx, cy = mm(tp.GetPosition().x), mm(tp.GetPosition().y)
                r = route_link(ctx, p.GetNetname(), p, {(tref, tpad)}, local_copper(ctx, tp),
                               [cx - 9, cy - 9, cx + 9, cy + 9], commit=False)
                if r and r[0] + 1.5 * r[1] <= lmax:
                    ok = (score, x, y, rot)
                    print('   %s : liaison %.1f mm, %d via(s) en (%.2f, %.2f) rot %d' % (mv['ref'], r[0], r[1], x, y, rot))
                    break
            if not ok:
                f.SetPosition(old[0])
                f.SetOrientationDegrees(old[1])
                raise SystemExit('PLACEMENT IMPOSSIBLE : %s, aucune position avec une liaison <= %.1f mm' % (mv['ref'], lmax))
            best = ok
        f.SetPosition(V(best[1], best[2]))
        f.SetOrientationDegrees(best[3])
        print('place %-5s en (%.2f, %.2f) rot %d -- somme des distances aux cibles %.2f mm'
              % (mv['ref'], best[1], best[2], best[3], best[0]))


# ── 3. prises de plan ────────────────────────────────────────────────────────
def plane_taps(ctx):
    b = ctx.b
    pcbnew.ZONE_FILLER(b).Fill(b.Zones())
    planes = ctx.spec.get('planes', {})
    for mv in ctx.spec['moves']:
        for p in ctx.fp(mv['ref']).Pads():
            net = p.GetNetname()
            if net not in planes or p.GetAttribute() == pcbnew.PAD_ATTRIB_PTH:
                continue
            layer = b.GetLayerID(planes[net])
            c = p.GetPosition()
            cx, cy = mm(c.x), mm(c.y)
            tracks, pads, _ = obstacles_near(ctx, cx, cy, 4, None)
            done = False
            for d in [x / 10 for x in range(8, 31)]:
                for k in range(8):
                    a = k * math.pi / 4
                    vx, vy = cx + d * math.cos(a), cy + d * math.sin(a)
                    via = pcbnew.PCB_VIA(b)
                    via.SetPosition(V(vx, vy))
                    via.SetWidth(pcbnew.F_Cu, MM(SG.VIA_D))
                    via.SetDrill(MM(SG.VIA_DRILL))
                    via.SetLayerPair(pcbnew.F_Cu, pcbnew.B_Cu)
                    via.SetNet(p.GetNet())
                    seg = pcbnew.PCB_TRACK(b)
                    seg.SetStart(c)
                    seg.SetEnd(V(vx, vy))
                    seg.SetWidth(MM(mv.get('tap_w', TAP_W)))
                    seg.SetLayer(pcbnew.F_Cu)
                    seg.SetNet(p.GetNet())
                    if tap_ok(ctx, b, via, seg, p, tracks, pads, layer, net):
                        b.Add(via)
                        b.Add(seg)
                        tracks.append(via)
                        tracks.append(seg)
                        print('prise %-5s.%s %-5s : via a %.1f mm vers %s' % (mv['ref'], p.GetNumber(), net, d,
                                                                       planes[net]))
                        done = True
                        break
                if done:
                    break
            if not done:
                print('PAS DE PRISE %s.%s %s : a router' % (mv['ref'], p.GetNumber(), net))


def tap_ok(ctx, b, via, seg, pad, tracks, pads, layer, net):
    vsh = via.GetEffectiveShape(pcbnew.F_Cu)
    hole = pcbnew.SHAPE_CIRCLE(via.GetPosition(), MM(SG.VIA_DRILL / 2))
    for q in pads:
        if q.GetNetname() != net:
            for L in (pcbnew.F_Cu, pcbnew.B_Cu):
                if q.IsOnLayer(L) and q.GetEffectiveShape(L).Collide(via.GetEffectiveShape(L), MM(CLR)):
                    return False
            if q.IsOnLayer(pcbnew.F_Cu) and q.GetEffectiveShape(pcbnew.F_Cu).Collide(seg.GetEffectiveShape(pcbnew.F_Cu), MM(CLR)):
                return False
        # regle via-in-pad : le trou a 0,05 mm de toute pastille CMS, meme du meme net (y compris la sienne)
        if q.GetAttribute() == pcbnew.PAD_ATTRIB_SMD and q.GetEffectiveShape(pcbnew.F_Cu).Collide(hole, MM(0.06)):
            return False
        if q.GetAttribute() == pcbnew.PAD_ATTRIB_PTH and q.GetEffectiveShape(pcbnew.F_Cu).Collide(hole, MM(0.3)):
            return False
    for t in tracks:
        same = t.GetNetname() == net
        if t.GetClass() == 'PCB_VIA':
            d = math.hypot(mm(t.GetPosition().x - via.GetPosition().x), mm(t.GetPosition().y - via.GetPosition().y))
            if d < SG.VIA_DRILL + 0.25 or (not same and d < SG.VIA_D + CLR):
                return False
            if not same and t.GetEffectiveShape(pcbnew.F_Cu).Collide(seg.GetEffectiveShape(pcbnew.F_Cu), MM(CLR)):
                return False
            continue
        if same:
            continue
        L = t.GetLayer()
        if L in (pcbnew.F_Cu, pcbnew.B_Cu) and t.GetEffectiveShape(L).Collide(via.GetEffectiveShape(L), MM(CLR)):
            return False
        if L == pcbnew.F_Cu and t.GetEffectiveShape(L).Collide(seg.GetEffectiveShape(L), MM(CLR)):
            return False
    # le plan du net doit couvrir le via sur sa couche interne (zone remplie)
    for z in b.Zones():
        if not z.GetIsRuleArea() and z.GetNetname() == net and z.IsOnLayer(layer) and \
                z.HitTestFilledArea(layer, via.GetPosition(), 0):
            return True
    return False


# ── 4. routage A* local ──────────────────────────────────────────────────────
def grid_lists(ctx, net, wx0, wy0):
    b = ctx.b
    pads, tracks = [], []
    for f in b.GetFootprints():
        for p in f.Pads():
            bb = p.GetBoundingBox()
            th = p.GetAttribute() in (pcbnew.PAD_ATTRIB_PTH, pcbnew.PAD_ATTRIB_NPTH)
            lys = ('F', 'B') if th else (('B',) if f.IsFlipped() else ('F',))
            pads.append((f.GetReference(), p.GetNumber(), mm(bb.GetLeft()) - wx0, mm(bb.GetTop()) - wy0,
                         mm(bb.GetRight()) - wx0, mm(bb.GetBottom()) - wy0, p.GetNetname(), lys))
    for t in b.GetTracks():
        n = t.GetNetname()
        if t.GetClass() == 'PCB_VIA':
            x, y, w = mm(t.GetPosition().x) - wx0, mm(t.GetPosition().y) - wy0, mm(t.GetWidth(pcbnew.F_Cu))
            tracks += [('F', x, y, x, y, w, n), ('B', x, y, x, y, w, n)]
        elif t.GetLayer() in (pcbnew.F_Cu, pcbnew.B_Cu):
            tracks.append(('F' if t.GetLayer() == pcbnew.F_Cu else 'B',
                           mm(t.GetStart().x) - wx0, mm(t.GetStart().y) - wy0,
                           mm(t.GetEnd().x) - wx0, mm(t.GetEnd().y) - wy0, mm(t.GetWidth()), n))
    return pads, tracks


def local_copper(ctx, pad, radius=3.0):
    """Cuivre du meme net relie a la pastille et a moins de `radius` mm d'elle : pour un condensateur de
    decouplage, se raccorder au via d'alimentation colle a la broche vaut se raccorder a la broche ; se raccorder
    a n'importe quel bout du net +5V, non."""
    _, tracks = island(ctx, pad.GetNetname(), pad)
    c = pad.GetPosition()
    near = pcbnew.BOX2I(pcbnew.VECTOR2I(c.x - MM(radius), c.y - MM(radius)), pcbnew.VECTOR2L(MM(2 * radius), MM(2 * radius)))
    return [t for t in tracks if near.Contains(t.GetPosition() if t.GetClass() == 'PCB_VIA' else t.GetStart())
            and near.Contains(t.GetPosition() if t.GetClass() == 'PCB_VIA' else t.GetEnd())]


def island(ctx, net, seed):
    """Tout le cuivre deja relie a la pastille `seed` sur ce net (pastilles, pistes, vias), par contact geometrique
    -- les zones ne comptent pas. GetConnectedPads() de KiCad ne rend que les contacts DIRECTS : s'y fier faisait
    reconnaitre une pastille deja raccordee comme isolee et repartir la relier a l'autre bout de la carte."""
    b = ctx.b
    items = [q for f in b.GetFootprints() for q in f.Pads() if q.GetNetname() == net] + \
            [t for t in b.GetTracks() if t.GetNetname() == net]

    def layers(it):
        if it.GetClass() == 'PCB_VIA':
            return (pcbnew.F_Cu, pcbnew.B_Cu)
        if it.GetClass() in ('PCB_TRACK', 'PCB_ARC'):
            return (it.GetLayer(),)
        return tuple(L for L in (pcbnew.F_Cu, pcbnew.B_Cu) if it.IsOnLayer(L))
    boxes = [it.GetBoundingBox() for it in items]
    lys = [layers(it) for it in items]
    key = (seed.GetParentFootprint().GetReference(), seed.GetNumber())
    start = [i for i, it in enumerate(items) if it.GetClass() == 'PAD'
             and (it.GetParentFootprint().GetReference(), it.GetNumber()) == key]
    seen, todo = set(start), list(start)
    while todo:
        i = todo.pop()
        for j, it in enumerate(items):
            if j in seen or not boxes[i].Intersects(boxes[j]):
                continue
            if any(L in lys[j] and items[i].GetEffectiveShape(L).Collide(it.GetEffectiveShape(L), 0) for L in lys[i]):
                seen.add(j)
                todo.append(j)
    pads = {(items[i].GetParentFootprint().GetReference(), items[i].GetNumber()) for i in seen
            if items[i].GetClass() == 'PAD'}
    tracks = [items[i] for i in seen if items[i].GetClass() != 'PAD']
    return pads, tracks


def tkey(ly, ax, ay, bx, by):
    return (ly, round(ax, 3), round(ay, 3), round(bx, 3), round(by, 3))


def route_link(ctx, net, p, tgt_pads, tgt_tracks, window, commit=True):
    """A* de la pastille p vers l'ilot cible (pastilles + leur cuivre). Rend (longueur mm, nb vias) ou None.
    Largeur et via du net : spec 'net_widths' / 'net_vias' (le +12V du cable est en 1,2 mm, vias 0,8 / 0,45)."""
    saved = (SG.TRACK, SG.VIA_D, SG.VIA_DRILL)
    SG.TRACK = ctx.spec.get('net_widths', {}).get(net, 0.2)
    SG.VIA_D, SG.VIA_DRILL = ctx.spec.get('net_vias', {}).get(net, (0.6, 0.3))
    try:
        return _route_link(ctx, net, p, tgt_pads, tgt_tracks, window, commit)
    finally:
        SG.TRACK, SG.VIA_D, SG.VIA_DRILL = saved


def _route_link(ctx, net, p, tgt_pads, tgt_tracks, window, commit):
    b = ctx.b
    wx0, wy0, wx1, wy1 = window
    SG.configure(wx1 - wx0, wy1 - wy0, (-50.0, -50.0), [], lg_r=0.0, dir_cost=0, diag_cost=14,
                 back_cost=0, via_cost=100, edge=0.5)
    pads, tracks = grid_lists(ctx, net, wx0, wy0)
    keys = set()
    gp = []
    for t in tgt_tracks:
        if t.GetClass() == 'PCB_VIA':
            x, y = mm(t.GetPosition().x) - wx0, mm(t.GetPosition().y) - wy0
            keys |= {tkey('F', x, y, x, y), tkey('B', x, y, x, y)}
            gp.append((x, y))
        else:
            ly = 'F' if t.GetLayer() == pcbnew.F_Cu else 'B'
            ax, ay = mm(t.GetStart().x) - wx0, mm(t.GetStart().y) - wy0
            bx, by = mm(t.GetEnd().x) - wx0, mm(t.GetEnd().y) - wy0
            keys.add(tkey(ly, ax, ay, bx, by))
            gp += [(ax, ay), (bx, by)]
    g, goal = SG.build(pads, tracks, net, list(tgt_pads), use_existing=True,
                       goal_filter=lambda tr: tkey(*tr[:5]) in keys)
    # aucun via au-dessus d'une pastille CMS, quel que soit son net (regle DRC « via dans pastille CMS ») :
    # strip_grid ne l'interdit que sur les pastilles traversantes du meme net
    for ref, num, x0, y0, x1, y1, n, ls in pads:
        if len(ls) == 1:
            g.stamp_box(g.novia, 0, x0, y0, x1, y1, SG.VIA_DRILL / 2 + 0.07, off=1)
    c = p.GetPosition()
    sx, sy = mm(c.x) - wx0, mm(c.y) - wy0
    th = p.GetAttribute() == pcbnew.PAD_ATTRIB_PTH
    starts = [(0, sx, sy)] + ([(1, sx, sy)] if th else [])
    gp += [(mm(ctx.pad(*m).GetPosition().x) - wx0, mm(ctx.pad(*m).GetPosition().y) - wy0) for m in tgt_pads]
    path = SG.astar(g, goal, starts, goal_pts=gp, max_pops=3_000_000)
    if path is None:
        path = SG.astar(g, goal, starts, goal_pts=gp, max_pops=3_000_000, hw=2)
    if path is None:
        return None
    segs, vias = SG.to_tracks(path)
    L = sum(math.dist(s[1:3], s[3:5]) for s in segs)
    if not commit:
        return L, len(vias)
    ni = p.GetNet()

    def add(ly, a, z):
        if a == z:
            return
        t = pcbnew.PCB_TRACK(b)
        t.SetStart(a)
        t.SetEnd(z)
        t.SetWidth(MM(SG.TRACK))
        t.SetLayer(pcbnew.F_Cu if ly == 'F' else pcbnew.B_Cu)
        t.SetNet(ni)
        b.Add(t)
    for ly, ax, ay, bx, by in segs:
        add(ly, V(ax + wx0, ay + wy0), V(bx + wx0, by + wy0))
    # raccords : le centre des pastilles n'est pas sur la grille de 0,1 mm, et une case cible peut tomber dans le
    # rectangle englobant d'une pastille ronde sans toucher son cuivre (vecu : J3.5 non raccordee)
    L0, ix0, iy0 = path[0]
    add('F' if L0 == 0 else 'B', c, V(ix0 * SG.G + wx0, iy0 * SG.G + wy0))
    L1, ix1, iy1 = path[-1]
    end = (ix1 * SG.G + wx0, iy1 * SG.G + wy0)
    for m in tgt_pads:
        q = ctx.pad(*m)
        if q.GetBoundingBox().Contains(V(*end)) and q.IsOnLayer(pcbnew.F_Cu if L1 == 0 else pcbnew.B_Cu):
            add('F' if L1 == 0 else 'B', V(*end), q.GetPosition())
            break
    for vx, vy in vias:
        v = pcbnew.PCB_VIA(b)
        v.SetPosition(V(vx + wx0, vy + wy0))
        v.SetWidth(pcbnew.F_Cu, MM(SG.VIA_D))
        v.SetDrill(MM(SG.VIA_DRILL))
        v.SetLayerPair(pcbnew.F_Cu, pcbnew.B_Cu)
        v.SetNet(ni)
        b.Add(v)
    return L, len(vias)


def route(ctx):
    b = ctx.b
    window = ctx.spec['window']
    order = ctx.spec.get('route_order', {})
    nets = list(ctx.spec['rip_nets']) + [n for n in ctx.spec.get('extra_route', [])]
    failed = []
    for net in nets:
        members = [tuple(m) for m in order.get(net, [])] or \
            [(f.GetReference(), q.GetNumber()) for f in b.GetFootprints() for q in f.Pads() if q.GetNetname() == net]
        for i, (ref, num) in enumerate(members):
            if i == 0:
                continue
            p = ctx.pad(ref, num)
            mine, _ = island(ctx, net, p)
            targets = [m for m in members[:i] if m not in mine]
            if not targets:
                continue
            tgt_pads, tgt_tracks = island(ctx, net, ctx.pad(*targets[0]))
            if net in ctx.spec.get('local_target_nets', []):     # decouplage : viser la broche, pas tout le net
                tgt_pads = {targets[0]}
                tgt_tracks = local_copper(ctx, ctx.pad(*targets[0]))
            r = route_link(ctx, net, p, tgt_pads, tgt_tracks, window)
            if r is None:
                failed.append((net, ref, num))
                print('ECHEC   %-12s %s.%s' % (net, ref, num))
                continue
            print('route   %-12s %s.%s -> ilot de %s.%s : %.1f mm, %d via(s)' % (net, ref, num, targets[0][0],
                                                                              targets[0][1], r[0], r[1]))
    return failed


def move_labels(ctx):
    """Etiquettes de carte (texte de serigraphie hors empreinte) qui suivent une piece deplacee : spec 'labels'
    {texte: [ref, dx, dy]} -- posees a (dx, dy) mm du centre de la piece."""
    for d in ctx.b.GetDrawings():
        if d.GetClass() == 'PCB_TEXT' and d.GetText() in ctx.spec.get('labels', {}):
            ref, dx, dy = ctx.spec['labels'][d.GetText()]
            c = ctx.fp(ref).GetPosition()
            d.SetPosition(V(mm(c.x) + dx, mm(c.y) + dy))
            d.SetTextAngleDegrees(0)
            print('etiquette « %s » posee pres de %s' % (d.GetText(), ref))


def drop_orphan_taps(ctx):
    """Via d'un net de plan, sans plus aucune piste, a moins de 4 mm de l'ANCIEN emplacement d'une piece deplacee :
    c'etait sa prise de plan. Il ne tient plus qu'au plan interne, d'ou « via_dangling » (vecu : GND de D305/D306)."""
    b, planes = ctx.b, ctx.spec.get('planes', {})
    segs = [t for t in b.GetTracks() if t.GetClass() == 'PCB_TRACK']
    for v in [t for t in b.GetTracks() if t.GetClass() == 'PCB_VIA' and t.GetNetname() in planes]:
        pos = v.GetPosition()
        if not any(math.hypot(mm(pos.x - o.x), mm(pos.y - o.y)) < 4 for o in ctx.old_pads):
            continue
        sh = v.GetEffectiveShape(pcbnew.F_Cu)
        if any(s.GetNetname() == v.GetNetname() and s.GetEffectiveShape(s.GetLayer()).Collide(sh, 0) for s in segs):
            continue
        print('via %s orphelin retire en (%.2f, %.2f)' % (v.GetNetname(), mm(pos.x), mm(pos.y)))
        brd_remove(b, v)


def hide_clashing_refs(ctx):
    """Reference des pieces deplacees masquee si elle chevauche un autre texte ou une pastille (comme les 12
    deja masquees faute de place sur cette carte)."""
    b = ctx.b
    others = [d.GetBoundingBox() for d in b.GetDrawings() if d.GetLayer() == pcbnew.F_SilkS]
    for f in b.GetFootprints():
        others += [f.Reference().GetBoundingBox()] if f.Reference().IsVisible() else []
        others += [q.GetBoundingBox() for q in f.Pads()]
    moved = [q.GetBoundingBox() for mv in ctx.spec['moves'] for q in ctx.fp(mv['ref']).Pads()]
    names = {mv['ref'] for mv in ctx.spec['moves']}
    for f in b.GetFootprints():
        r = f.Reference()
        if f.GetReference() not in names and r.IsVisible() and any(m.Intersects(r.GetBoundingBox()) for m in moved):
            r.SetVisible(False)
            print('reference %s masquee (deborde sur une piece deplacee)' % f.GetReference())
    for mv in ctx.spec['moves']:
        f = ctx.fp(mv['ref'])
        r = f.Reference()
        if not r.IsVisible():
            continue
        bb = r.GetBoundingBox()
        own = [q.GetBoundingBox() for q in f.Pads()]
        if any(o.Intersects(bb) and not any(o == m for m in own) and o != bb for o in others):
            r.SetVisible(False)
            print('reference %s masquee (chevauchement)' % mv['ref'])


def main():
    spec = json.load(open(sys.argv[1]))
    ctx = Ctx(spec)
    rip(ctx)
    place(ctx)
    plane_taps(ctx)
    failed = route(ctx)
    drop_orphan_taps(ctx)
    move_labels(ctx)
    hide_clashing_refs(ctx)
    pcbnew.ZONE_FILLER(ctx.b).Fill(ctx.b.Zones())
    ctx.b.Save(spec['out'])
    print('ecrit', spec['out'], '-- %d liaison(s) en echec' % len(failed))
    sys.exit(1 if failed else 0)


if __name__ == '__main__':
    main()
