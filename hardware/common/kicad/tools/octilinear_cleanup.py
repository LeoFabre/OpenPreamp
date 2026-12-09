#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Redresse les pistes : supprime les crans en escalier laisses par le routeur A* et ramene chaque segment a un
multiple de 45 degres, sans toucher ni aux pastilles, ni aux vias, ni aux jonctions.

    KPY=~/Applications/KiCad/KiCad.app/Contents/Frameworks/Python.framework/Versions/3.9/bin/python3
    $KPY hardware/common/kicad/tools/octilinear_cleanup.py <carte>.kicad_pcb [--out <copie>.kicad_pcb]

Methode, chaine par chaine (une chaine = suite de segments d'un meme net, d'une meme couche et d'une meme largeur
entre deux noeuds fixes : pastille, via, jonction a 3 branches ou plus, bout de piste) :
  1. simplification Ramer-Douglas-Peucker (tolerance du niveau) : les crans de quelques dixiemes disparaissent ;
  2. chaque segment hors 45 degres devient un coude diagonale + droite (ou droite + diagonale), points en nm entiers,
     donc angles exacts ;
  3. fusion des segments alignes.
Le resultat n'est garde que s'il passe la DRC : la boucle exterieure (`--drc`) lance kicad-cli, retrouve les
chaines fautives par l'uuid de leurs segments et les fait descendre d'un niveau (simplification plus fine,
autre sens de coude, puis original). Les zones sont remplies avant chaque DRC et dans le fichier final.
"""
import json
import math
import os
import subprocess
import sys
import tempfile
from collections import defaultdict

import pcbnew

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from board_edit import remove as brd_remove  # noqa: E402  (jamais board.Remove : voir board_edit.py)

CLI = os.path.expanduser('~/Applications/KiCad/KiCad.app/Contents/MacOS/kicad-cli')
MM = 1_000_000
# (tolerance RDP en mm, sens du coude) ; le dernier niveau rend la chaine d'origine
LEVELS = [(0.30, 0), (0.30, 1), (0.12, 0), (0.12, 1), (0.0, 0), (0.0, 1), None]


def is45(a, b):
    dx, dy = b[0] - a[0], b[1] - a[1]
    return dx == 0 or dy == 0 or abs(dx) == abs(dy)


def rdp(pts, tol):
    if tol <= 0 or len(pts) < 3:
        return list(pts)
    (x0, y0), (x1, y1) = pts[0], pts[-1]
    L = math.hypot(x1 - x0, y1 - y0)
    best, idx = -1, 0
    for i in range(1, len(pts) - 1):
        px, py = pts[i]
        d = (abs((x1 - x0) * (y0 - py) - (x0 - px) * (y1 - y0)) / L) if L else math.hypot(px - x0, py - y0)
        if d > best:
            best, idx = d, i
    if best > tol:
        return rdp(pts[:idx + 1], tol)[:-1] + rdp(pts[idx:], tol)
    return [pts[0], pts[-1]]


def octi(pts, sense):
    out = [pts[0]]
    for a, b in zip(pts, pts[1:]):
        if not is45(a, b):
            dx, dy = b[0] - a[0], b[1] - a[1]
            m = min(abs(dx), abs(dy))
            sx, sy = (1 if dx > 0 else -1), (1 if dy > 0 else -1)
            c = (a[0] + sx * m, a[1] + sy * m) if sense == 0 else (b[0] - sx * m, b[1] - sy * m)
            out.append(c)
        out.append(b)
    # fusion : points doubles et points alignes
    res = [out[0]]
    for p in out[1:]:
        if p == res[-1]:
            continue
        if len(res) >= 2:
            a, b = res[-2], res[-1]
            if (b[0] - a[0]) * (p[1] - b[1]) - (b[1] - a[1]) * (p[0] - b[0]) == 0 and \
                    (b[0] - a[0]) * (p[0] - b[0]) + (b[1] - a[1]) * (p[1] - b[1]) > 0:
                res[-1] = p
                continue
        res.append(p)
    return res


def chains(board):
    segs = [t for t in board.GetTracks() if t.GetClass() == 'PCB_TRACK']
    fixed = set()
    for t in board.GetTracks():
        if t.GetClass() == 'PCB_VIA':
            fixed.add((t.GetPosition().x, t.GetPosition().y))
    for fp in board.GetFootprints():
        for p in fp.Pads():
            fixed.add((p.GetPosition().x, p.GetPosition().y))
    groups = defaultdict(list)
    for s in segs:
        groups[(s.GetNetCode(), s.GetLayer())].append(s)
    out = []
    for (net, lay), L in groups.items():
        adj = defaultdict(list)
        for s in L:
            a, b = (s.GetStart().x, s.GetStart().y), (s.GetEnd().x, s.GetEnd().y)
            if a != b:
                adj[a].append((b, s))
                adj[b].append((a, s))

        def node(p):
            return len(adj[p]) != 2 or p in fixed or adj[p][0][1].GetWidth() != adj[p][1][1].GetWidth()
        used = set()
        for p0 in [p for p in adj if node(p)]:
            for p1, s in adj[p0]:
                if s.m_Uuid.AsString() in used:
                    continue
                pts, ss, cur = [p0, p1], [s], p1
                used.add(s.m_Uuid.AsString())
                while not node(cur):
                    nxt = [(q, t) for q, t in adj[cur] if t.m_Uuid.AsString() not in used]
                    if not nxt:
                        break
                    q, t = nxt[0]
                    used.add(t.m_Uuid.AsString())
                    pts.append(q)
                    ss.append(t)
                    cur = q
                out.append(dict(net=net, layer=lay, width=s.GetWidth(), pts=pts, segs=ss))
    return out


def t_touches(board):
    """uuid des segments qui forment une jonction en T hors extremite : un bout de piste pose sur le CORPS d'une
    autre piste du meme net et de la meme couche. Le chainage ne voit pas ce contact ; deplacer l'une ou l'autre
    chaine laisserait un bout en l'air (constate sur FX, +3V3 de C2, 2026-10-07). Ces chaines restent intactes."""
    segs = [t for t in board.GetTracks() if t.GetClass() == 'PCB_TRACK']
    by = defaultdict(list)
    for s in segs:
        by[(s.GetNetCode(), s.GetLayer())].append(s)
    hit = set()
    for L in by.values():
        ends = [((e.x, e.y), s) for s in L for e in (s.GetStart(), s.GetEnd())]
        for s in L:
            a, b = (s.GetStart().x, s.GetStart().y), (s.GetEnd().x, s.GetEnd().y)
            dx, dy = b[0] - a[0], b[1] - a[1]
            L2 = dx * dx + dy * dy
            if not L2:
                continue
            for p, o in ends:
                if o is s or p == a or p == b:
                    continue
                u = ((p[0] - a[0]) * dx + (p[1] - a[1]) * dy) / L2
                if not 0 < u < 1:
                    continue
                d = math.hypot(a[0] + u * dx - p[0], a[1] + u * dy - p[1])
                if d <= (s.GetWidth() + o.GetWidth()) / 2:
                    hit.add(s.m_Uuid.AsString())
                    hit.add(o.m_Uuid.AsString())
    return hit


def split_t(board):
    """Transforme chaque jonction en T sur le corps d'une piste en vraie jonction : le segment touche est coupe
    au pied de la perpendiculaire, et le bout qui le touchait y est ramene (deplacement <= demi-largeur). Un bout
    qui est lui-meme une pastille ou un via ne bouge pas : le segment est alors coupe exactement sous lui."""
    fixed = {(t.GetPosition().x, t.GetPosition().y) for t in board.GetTracks() if t.GetClass() == 'PCB_VIA'}
    fixed |= {(p.GetPosition().x, p.GetPosition().y) for fp in board.GetFootprints() for p in fp.Pads()}
    anchors = [p for fp in board.GetFootprints() for p in fp.Pads()] + \
              [t for t in board.GetTracks() if t.GetClass() == 'PCB_VIA']

    def held(pt):
        """Une extremite posee DANS une pastille ou un via (pas forcement au centre) ne bouge pas : la deplacer
        de quelques dixiemes la fait sortir du cuivre qui la tenait (vecu : +12V en 1,2 mm, 4 bouts en l'air)."""
        v = pcbnew.VECTOR2I(*pt)
        return pt in fixed or any(a.HitTest(v) for a in anchors)
    n = 0
    done = set()            # contacts deja traites : sans cela un meme contact etait repris 5000 fois
    for _ in range(5000):
        segs = [t for t in board.GetTracks() if t.GetClass() == 'PCB_TRACK']
        by = defaultdict(list)
        for s in segs:
            by[(s.GetNetCode(), s.GetLayer())].append(s)
        found = None
        for L in by.values():
            ends = [(e, s, i) for s in L for i, e in enumerate((s.GetStart(), s.GetEnd()))]
            for s in L:
                a, b = (s.GetStart().x, s.GetStart().y), (s.GetEnd().x, s.GetEnd().y)
                dx, dy = b[0] - a[0], b[1] - a[1]
                L2 = dx * dx + dy * dy
                if not L2:
                    continue
                for e, o, i in ends:
                    p = (e.x, e.y)
                    if o is s or p == a or p == b:
                        continue
                    u = ((p[0] - a[0]) * dx + (p[1] - a[1]) * dy) / L2
                    if not 0 < u < 1:
                        continue
                    q = (round(a[0] + u * dx), round(a[1] + u * dy))
                    if math.hypot(q[0] - p[0], q[1] - p[1]) > (s.GetWidth() + o.GetWidth()) / 2:
                        continue
                    if held(p):
                        q = p
                    for end in (a, b):      # contact a moins de 1 um d'une extremite : pas de coupe, on s'y rattache
                        if math.hypot(q[0] - end[0], q[1] - end[1]) < 1000:
                            q = end
                    k = (p, a, b)
                    if k in done:
                        continue
                    if q not in (a, b) or not held(p):
                        done.add(k)
                        found = (s, o, i, q, held(p))
                        break
                if found:
                    break
            if found:
                break
        if not found:
            break
        s, o, i, q, pfixed = found
        a, b = (s.GetStart().x, s.GetStart().y), (s.GetEnd().x, s.GetEnd().y)
        if q in (a, b):         # simple rattachement a l'extremite, sans coupe
            e0 = o.GetStart() if i == 0 else o.GetEnd()
            p0 = (e0.x, e0.y)
            for u in board.GetTracks():
                if u.GetClass() == 'PCB_TRACK' and u.GetNetCode() == o.GetNetCode() and u.GetLayer() == o.GetLayer():
                    if (u.GetStart().x, u.GetStart().y) == p0:
                        u.SetStart(pcbnew.VECTOR2I(*q))
                    if (u.GetEnd().x, u.GetEnd().y) == p0:
                        u.SetEnd(pcbnew.VECTOR2I(*q))
            n += 1
            continue
        t = pcbnew.PCB_TRACK(board)
        t.SetStart(pcbnew.VECTOR2I(*q))
        t.SetEnd(s.GetEnd())
        t.SetWidth(s.GetWidth())
        t.SetLayer(s.GetLayer())
        t.SetNetCode(s.GetNetCode())
        s.SetEnd(pcbnew.VECTOR2I(*q))
        board.Add(t)
        if not pfixed:       # tous les bouts poses en p (meme net, meme couche) suivent, sinon l'un d'eux decroche
            e0 = o.GetStart() if i == 0 else o.GetEnd()
            p0 = (e0.x, e0.y)
            for u in board.GetTracks():
                if u.GetClass() != 'PCB_TRACK' or u.GetNetCode() != o.GetNetCode() or u.GetLayer() != o.GetLayer():
                    continue
                if (u.GetStart().x, u.GetStart().y) == p0:
                    u.SetStart(pcbnew.VECTOR2I(*q))
                if (u.GetEnd().x, u.GetEnd().y) == p0:
                    u.SetEnd(pcbnew.VECTOR2I(*q))
        n += 1
    return n


def needs_work(c):
    p = c['pts']
    if len(p) >= 3 and rdp(p, 0.12 * MM) != p:
        return True
    return any(not is45(a, b) for a, b in zip(p, p[1:]))


def apply(board, chain, level):
    """Remplace les segments de la chaine ; renvoie les uuid des nouveaux segments."""
    if level is None:
        new = chain['pts']
    else:
        tol, sense = level
        new = octi(rdp(chain['pts'], tol * MM), sense)
    for s in chain['live']:
        brd_remove(board, s)
    live, ids = [], []
    for a, b in zip(new, new[1:]):
        t = pcbnew.PCB_TRACK(board)
        t.SetStart(pcbnew.VECTOR2I(*a))
        t.SetEnd(pcbnew.VECTOR2I(*b))
        t.SetWidth(chain['width'])
        t.SetLayer(chain['layer'])
        t.SetNetCode(chain['net'])
        board.Add(t)
        live.append(t)
        ids.append(t.m_Uuid.AsString())
    chain['live'] = live
    return ids


def fill_and_save(board, path):
    # segments de longueur nulle : un rattachement de jonction peut ramener les deux bouts au meme point (vecu :
    # deux segments +5V nuls, « track_dangling ») ; ils ne relient rien, on les retire
    for t in [t for t in board.GetTracks() if t.GetClass() == 'PCB_TRACK' and t.GetStart() == t.GetEnd()]:
        brd_remove(board, t)
    pcbnew.ZONE_FILLER(board).Fill(board.Zones())
    board.Save(path)


def drc(path):
    out = path + '.drc.json'
    subprocess.run([CLI, 'pcb', 'drc', '--schematic-parity', '--format', 'json', '-o', out, path],
                   capture_output=True)
    return json.load(open(out))


def stats(board):
    segs = [t for t in board.GetTracks() if t.GetClass() == 'PCB_TRACK']
    bad = sum(1 for t in segs if not is45((t.GetStart().x, t.GetStart().y), (t.GetEnd().x, t.GetEnd().y)))
    return len(segs), bad


def main():
    src = sys.argv[1]
    final = sys.argv[sys.argv.index('--out') + 1] if '--out' in sys.argv else src
    # on travaille sur une copie a cote (meme dossier : projet, schema et regles DRC servent a la DRC) ; le
    # fichier vise n'est remplace qu'en cas de succes -- un echec laissait sinon une carte cassee sur place
    import glob
    import shutil
    work = tempfile.mkdtemp(prefix='octi_')
    srcdir = os.path.dirname(os.path.abspath(src))
    # meme nom de fichier, projet/schemas/regles a cote : la DRC les retrouve par le nom (regles .kicad_dru, parite)
    for f in glob.glob(os.path.join(srcdir, '*')):
        if f.endswith(('.kicad_pro', '.kicad_dru', '.kicad_sch', '.kicad_sym')) or os.path.basename(f) in (
                'fp-lib-table', 'sym-lib-table'):
            shutil.copy(f, work)
    out = os.path.join(work, os.path.basename(final))
    board = pcbnew.LoadBoard(src)
    n0, bad0 = stats(board)
    base = drc(src) if out == src else None
    if out != src:
        board.Save(out)
        base = drc(out)
    ignore = {'lib_footprint_issues'}
    base_ids = {i.get('uuid') for v in base['violations'] if v['type'] not in ignore for i in v['items']}
    base_count = len([v for v in base['violations'] if v['type'] not in ignore])
    base_parity = len(base['schematic_parity'])     # ecarts schema/PCB deja la au depart (ex. trous ajoutes au PCB)
    print('%d jonctions en T sur le corps d une piste transformees en vraies jonctions' % split_t(board))
    frozen = t_touches(board)
    todo = [c for c in chains(board) if needs_work(c) and not any(s.m_Uuid.AsString() in frozen for s in c['segs'])]
    print('%d chaines figees (jonction en T sur le corps d une piste)'
          % sum(1 for c in chains(board) if any(s.m_Uuid.AsString() in frozen for s in c['segs'])))
    for c in todo:
        c['live'] = c['segs']
        c['lvl'] = 0
        c['ids'] = set(apply(board, c, LEVELS[0]))
    for it in range(len(LEVELS)):
        fill_and_save(board, out)
        r = drc(out)
        viol = [v for v in r['violations'] if v['type'] not in ignore]
        bad_ids = {i.get('uuid') for v in viol for i in v['items']} - base_ids
        guilty = [c for c in todo if c['ids'] & bad_ids]
        print('passe %d : %d violations (avant : %d), %d non connectes, parite %d, %d chaines a reprendre'
              % (it, len(viol), base_count, len(r['unconnected_items']), len(r['schematic_parity']), len(guilty)))
        if not guilty and len(viol) <= base_count and not r['unconnected_items'] \
                and len(r['schematic_parity']) <= base_parity:
            break
        if not guilty:      # violation qu'aucune chaine retouchee n'explique : on s'arrete, rien n'est remplace
            print('ECHEC : violation non attribuable, %s laisse intact' % os.path.basename(final))
            for v in viol:
                print('   %s %s' % (v['type'], ' / '.join('%s @(%.2f, %.2f)' % (i['description'][:50], i['pos']['x'], i['pos']['y'])
                                                     for i in v['items'])))
            for f in (out, out + '.drc.json'):
                if os.path.exists(f):
                    os.remove(f)
            sys.exit(2)
        for c in guilty:
            c['lvl'] = min(c['lvl'] + 1, len(LEVELS) - 1)
            c['ids'] = set(apply(board, c, LEVELS[c['lvl']]))
    fill_and_save(board, out)
    os.replace(out, final)
    if os.path.exists(out + '.drc.json'):
        os.remove(out + '.drc.json')
    n1, bad1 = stats(board)
    kept = sum(1 for c in todo if LEVELS[c['lvl']] is not None)
    print('%s : %d chaines retouchees sur %d candidates ; segments %d -> %d ; hors 45 deg %d -> %d'
          % (os.path.basename(src), kept, len(todo), n0, n1, bad0, bad1))


if __name__ == '__main__':
    main()
