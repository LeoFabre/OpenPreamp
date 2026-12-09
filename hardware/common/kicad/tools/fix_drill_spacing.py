#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Ecarte les percages trop proches, en retirant la via redondante.

    ~/Applications/KiCad/KiCad.app/Contents/Frameworks/Python.framework/Versions/3.9/bin/python3 \
        hardware/common/kicad/tools/fix_drill_spacing.py [--dry-run] carte.kicad_pcb [...]

Deux forets qui se croisent arrachent le cuivre entre eux : le fabricant refuse, ou pire,
accepte et livre un trou ovalise. La contrainte est une distance BORD A BORD entre percages,
et elle s'applique QUEL QUE SOIT LE NET -- deux vias de masse a 0,17 mm sont tout aussi
impossibles a percer que deux vias de nets differents. C'est l'erreur que j'avais faite une
premiere fois en sautant le test pour les vias de meme net.

Ces paires viennent de la couture des plans, ou une via de couture tombe a cote d'une via
posee par le routeur. Deux remedes, dans cet ordre :

  1. RETRAIT, quand l'une des deux ne porte aucune piste : elle est redondante.
  2. FUSION, quand les deux portent du cuivre. Les paires observees sont TOUJOURS sur un
     meme net -- deux vias de masse a 0,17 mm relient les memes couches, donc les confondre
     en une seule ne change rien electriquement. On retire la seconde et on ramene sur la
     premiere les extremites de piste qui s'appuyaient dessus (0,5 mm au plus).

Une paire de nets DIFFERENTS ne se fusionne pas : on la signale pour la main humaine.

⚠️ La contrainte s'applique QUEL QUE SOIT LE NET -- deux vias de masse a 0,17 mm sont tout
aussi impossibles a percer que deux vias de nets differents. C'est l'erreur que j'avais
faite une premiere fois en sautant le test pour les vias de meme net.

A relancer jusqu'a stabilite : fusionner une paire peut rapprocher la survivante d'une
troisieme via.
"""
import sys, os, math, itertools, collections

sys.path.insert(0, os.path.expanduser(
    '~/Applications/KiCad/KiCad.app/Contents/Frameworks/'
    'Python.framework/Versions/3.9/lib/python3.9/site-packages'))
import pcbnew

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from board_edit import remove as brd_remove

mm = pcbnew.ToMM


TOL = 0.06          # mm -- tolerance de coincidence bout a bout


def fix(path, dry_run=False):
    bd = pcbnew.LoadBoard(path)
    try:
        mini = mm(bd.GetDesignSettings().m_HoleToHoleMin)
    except AttributeError:
        mini = 0.25

    bd.BuildConnectivity()
    baseline = bd.GetConnectivity().GetUnconnectedCount(True)

    # ── 1. releve, sans rien toucher ────────────────────────────────────────────────
    # Tout est converti en donnees pures des maintenant : des qu'on retire ou ajoute un
    # element, les proxies SWIG deja en main pointent dans le vide.
    vias, ends = [], collections.defaultdict(list)
    for t in bd.GetTracks():
        if isinstance(t, pcbnew.PCB_VIA):
            p_ = t.GetPosition()
            vias.append([p_.x, p_.y, t.GetWidth(pcbnew.F_Cu), t.GetDrill(),
                         t.TopLayer(), t.BottomLayer(), t.GetNetCode(), t.GetNetname()])
        else:
            for q in (t.GetStart(), t.GetEnd()):
                ends[t.GetNetname()].append((mm(q.x), mm(q.y)))

    def anchored(v):
        """une piste s'appuie-t-elle sur cette via ?"""
        x, y = mm(v[0]), mm(v[1])
        return any(abs(ex - x) <= TOL and abs(ey - y) <= TOL for ex, ey in ends[v[7]])

    doomed, moves, merged, manual = [], {}, 0, 0
    for a, b in itertools.combinations(vias, 2):
        gap = (math.hypot(mm(a[0] - b[0]), mm(a[1] - b[1]))
               - mm(a[3]) / 2.0 - mm(b[3]) / 2.0)
        if gap >= mini - 1e-6:
            continue
        if id(a) in doomed or id(b) in doomed:
            continue
        # 1. l'une des deux ne porte aucune piste : elle est redondante, on la retire.
        pick = b if not anchored(b) else (a if not anchored(a) else None)
        if pick is not None:
            doomed.append(id(pick))
            continue
        # 2. les deux portent du cuivre : meme net, donc on les confond.
        if a[6] != b[6]:
            print('   A LA MAIN  deux vias a %.3f mm en %.2f, %.2f -- nets differents'
                  ' (%s / %s)' % (gap, mm(a[0]), mm(a[1]), a[7], b[7]))
            manual += 1
            continue
        doomed.append(id(b))
        moves[(round(mm(b[0]), 3), round(mm(b[1]), 3), b[6])] = (a[0], a[1])
        merged += 1

    # ── 2. une seule phase de mutation ─────────────────────────────────────────────
    kill = {(v[0], v[1], v[6]) for v in vias if id(v) in doomed}
    victims = [t for t in bd.GetTracks()
               if isinstance(t, pcbnew.PCB_VIA)
               and (t.GetPosition().x, t.GetPosition().y, t.GetNetCode()) in kill]
    for t in victims:
        brd_remove(bd, t)

    # les extremites qui s'appuyaient sur la via fusionnee suivent la survivante
    if moves:
        for t in bd.GetTracks():
            if isinstance(t, pcbnew.PCB_VIA):
                continue
            nc = t.GetNetCode()
            for get, set_ in ((t.GetStart, t.SetStart), (t.GetEnd, t.SetEnd)):
                q = get()
                tgt = moves.get((round(mm(q.x), 3), round(mm(q.y), 3), nc))
                if tgt:
                    set_(pcbnew.VECTOR2I(tgt[0], tgt[1]))

    bd.BuildConnectivity()
    final = bd.GetConnectivity().GetUnconnectedCount(True)
    print('%-28s  %2d vias retirees (%d fusions, %d a la main) | liaisons manquantes'
          ' %d -> %d%s' % (
        os.path.basename(path), len(victims), merged, manual, baseline, final,
        '  (essai a blanc)' if dry_run else ''))
    assert final <= baseline, 'une liaison a ete cassee -- carte NON enregistree'
    if not dry_run and victims:
        pcbnew.ZONE_FILLER(bd).Fill(bd.Zones())
        bd.Save(path)
    return len(victims)


if __name__ == '__main__':
    args = [a for a in sys.argv[1:] if not a.startswith('--')]
    for p in args:
        fix(p, '--dry-run' in sys.argv)
