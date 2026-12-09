#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Etat de preparation a la fabrication de toutes les cartes filles, en un tableau.

    ~/Applications/KiCad/KiCad.app/Contents/Frameworks/Python.framework/Versions/3.9/bin/python3 \
        hardware/common/kicad/tools/check_fab_ready.py [--json] [carte ...]

Il ne modifie rien. Il repond a « qu'est-ce qui manque avant de commander », poste par
poste, pour ne pas redecouvrir a chaque carte ce qu'on a deja appris sur la precedente.

Ce qu'il regarde, et POURQUOI — chaque ligne vient d'un defaut reellement rencontre :

  remplissage perime   Un plan pas re-rempli depuis le dernier routage fait rendre au DRC
                       des dizaines de violations fantomes (pistes lues a 0,00 mm du plan).
                       Vu deux fois. On compare donc le remplissage enregistre a un
                       remplissage frais : s'il change, le fichier ment.
  masses non reliees   Sur ces cartes GND n'existe QUE par les plans. Une pastille de masse
                       que le plan n'atteint plus est une pastille morte -- J1.4 de
                       fx_returns_rgb l'a ete sans que rien ne le signale, parce qu'un
                       routage passait dans un entre-pastilles de 0,84 mm ou le plan ne
                       peut pas tenir.
  ilot flottant        Du cuivre de zone rattache a aucune pastille : une antenne.
  plan fragmente       Le plan de reference coupe en morceaux ne fait plus son travail.
  trous en BOM         Un percata de fixation dont l'attribut exclude_from_bom manque sort
                       dans la BOM comme une piece a poser. L'attribut ne s'herite pas
                       toujours de la bibliotheque -- constate sur LG1.
  CMS deux faces       Deux passes d'assemblage facturees. Souvent evitable.
  CMS polarise au dos  Le seul cas ou la convention d'angle de JLCPCB est ambigue (mesuree
                       vu de dessous ou vu de dessus a travers la carte, les outils ne
                       s'accordent pas). Un QFN tourne d'un quart de tour = carte morte.
  reperes masques      Serigraphie sans designateurs : rien pour se reperer en reprise.
  virages trop vifs    Regle du projet : une piste tourne a 45 degres, jamais a 90 ni plus
                       fort. Un angle droit, et pire un angle aigu, forme un piege a acide
                       en gravure -- le bain stagne dans le coin interieur et sur-grave la
                       piste. Les vias ne comptent pas, ils n'ont pas de direction. Les
                       coins dont un bras est plus court que la largeur de piste ne
                       comptent pas non plus : le cuivre y est un seul pate.
"""
import json
import os
import subprocess
import sys
import math
import tempfile

import pcbnew

mm = pcbnew.ToMM
ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..', '..', '..'))
PCBDIR = os.path.join(ROOT, 'hardware', 'main_module', 'pcb')
CLI = os.path.expanduser('~/Applications/KiCad/KiCad.app/Contents/MacOS/kicad-cli')

BOARDS = ['moses_band_rgb', 'vu_strip_rgb', 'input_strip_rgb', 'fx_returns_rgb',
          'eq_block', 'eq_block_2band', 'ctrl_motherboard_smd_reordered']


def zone_islands(bd):
    """-> {couche: [surfaces triees]} du remplissage TEL QU ENREGISTRE."""
    out = {}
    for z in bd.Zones():
        if not z.GetNetname():
            continue
        poly = z.GetFilledPolysList(z.GetLayer())
        areas = []
        for i in range(poly.OutlineCount()):
            o = poly.Outline(i)
            pts = [(mm(o.CPoint(k).x), mm(o.CPoint(k).y)) for k in range(o.PointCount())]
            areas.append(abs(sum(pts[k][0]*pts[(k+1) % len(pts)][1]
                                 - pts[(k+1) % len(pts)][0]*pts[k][1]
                                 for k in range(len(pts)))) / 2)
        areas.sort(reverse=True)
        out.setdefault((bd.GetLayerName(z.GetLayer()), z.GetNetname()), []).extend(areas)
    return out


def audit(name):
    path = os.path.join(PCBDIR, name, name + '.kicad_pcb')
    r = {'carte': name}
    if not os.path.exists(path):
        r['absente'] = True
        return r
    bd = pcbnew.LoadBoard(path)
    foots = list(bd.GetFootprints())
    r['contour'] = None
    xs = [mm(v) for d in bd.GetDrawings() if d.GetLayer() == pcbnew.Edge_Cuts
          for v in (d.GetStart().x, d.GetEnd().x)]
    ys = [mm(v) for d in bd.GetDrawings() if d.GetLayer() == pcbnew.Edge_Cuts
          for v in (d.GetStart().y, d.GetEnd().y)]
    if xs:
        r['contour'] = (round(max(xs)-min(xs), 2), round(max(ys)-min(ys), 2))
    r['couches'] = bd.GetCopperLayerCount()
    r['pistes'] = sum(1 for t in bd.GetTracks())

    # composants : faces CMS, polarise au dos, trous hors BOM, reperes visibles
    smd_faces, back_polar, holes_in_bom, refs_visibles = set(), [], [], 0
    for f in foots:
        at = f.GetAttributes()
        if at & pcbnew.FP_SMD:
            smd_faces.add('verso' if f.IsFlipped() else 'recto')
            npads = len(list(f.Pads()))
            if f.IsFlipped() and npads > 2:
                back_polar.append(f.GetReference())
        if 'Hole' in str(f.GetFPID().GetLibItemName()) and not f.IsExcludedFromBOM():
            holes_in_bom.append(f.GetReference())
        if f.Reference().IsVisible():
            refs_visibles += 1
    r['cms_faces'] = sorted(smd_faces)
    r['tout_traversant'] = not smd_faces and any(f.GetAttributes() & pcbnew.FP_THROUGH_HOLE
                                                 for f in foots)
    r['cms_polarise_au_dos'] = sorted(back_polar)
    r['trous_en_bom'] = sorted(holes_in_bom)
    r['reperes_visibles'] = '%d/%d' % (refs_visibles, len(foots))
    r['fiduciaires'] = sorted(f.GetReference() for f in foots
                              if f.GetReference().startswith('FID')
                              or 'iducial' in str(f.GetFPID().GetLibItemName()))

    # virages : angle ENTRE les deux segments. 180 = tout droit, 135 = virage a 45 deg,
    # 90 = angle droit, moins = aigu.
    ends = {}
    for t in bd.GetTracks():
        if isinstance(t, pcbnew.PCB_VIA):
            continue
        for u, v in ((t.GetStart(), t.GetEnd()), (t.GetEnd(), t.GetStart())):
            k = ((round(mm(u.x), 3), round(mm(u.y), 3)), t.GetLayer(), t.GetNetname())
            ends.setdefault(k, []).append((mm(v.x), mm(v.y)))
    droits = vifs = 0
    for (pt, _l, _n), nb in ends.items():
        if len(nb) != 2:
            continue
        v1 = (nb[0][0]-pt[0], nb[0][1]-pt[1]); v2 = (nb[1][0]-pt[0], nb[1][1]-pt[1])
        n1, n2 = math.hypot(*v1), math.hypot(*v2)
        if n1 < 1e-9 or n2 < 1e-9 or min(n1, n2) < 0.15:
            continue
        a = math.degrees(math.acos(max(-1, min(1, (v1[0]*v2[0]+v1[1]*v2[1])/(n1*n2)))))
        if 89 <= a <= 91:
            droits += 1
        elif a < 134:
            vifs += 1
    r['coins_droits'] = droits
    r['coins_vifs'] = vifs

    # plans : ilots, flottants, masses non reliees
    gnd_pads = []
    for f in foots:
        for p in f.Pads():
            if p.GetNetname().lstrip('/') == 'GND':
                bb = p.GetBoundingBox()
                gnd_pads.append((f.GetReference()+'.'+p.GetNumber(), mm(bb.GetLeft()),
                                 mm(bb.GetTop()), mm(bb.GetRight()), mm(bb.GetBottom())))
    flot, frag = [], []
    for z in bd.Zones():
        if z.GetNetname().lstrip('/') != 'GND':
            continue
        poly = z.GetFilledPolysList(z.GetLayer())
        ly = bd.GetLayerName(z.GetLayer())
        tot, big = 0.0, 0.0
        for i in range(poly.OutlineCount()):
            o = poly.Outline(i)
            pts = [(mm(o.CPoint(k).x), mm(o.CPoint(k).y)) for k in range(o.PointCount())]
            a = abs(sum(pts[k][0]*pts[(k+1) % len(pts)][1] - pts[(k+1) % len(pts)][0]*pts[k][1]
                        for k in range(len(pts)))) / 2
            tot += a
            big = max(big, a)
            tied = any(min(math.hypot(px-min(max(px, l), rr), py-min(max(py, t), b))
                           for px, py in pts) < 0.75 for _r, l, t, rr, b in gnd_pads)
            if not tied and a > 0.3:
                flot.append('%s %.1fmm2' % (ly, a))
        if tot:
            frag.append('%s %.0f%%' % (ly, 100*big/tot))
    r['plan_plus_grand_ilot'] = frag
    r['ilots_flottants'] = flot

    # remplissage perime : re-remplir une copie et comparer les surfaces
    before = zone_islands(bd)
    with tempfile.NamedTemporaryFile(suffix='.kicad_pcb', delete=False) as tf:
        tmp = tf.name
    bd.Save(tmp)
    bd2 = pcbnew.LoadBoard(tmp)
    pcbnew.ZONE_FILLER(bd2).Fill(bd2.Zones())
    after = zone_islands(bd2)
    r['remplissage_perime'] = any(
        abs(sum(before.get(k, [])) - sum(after.get(k, []))) > 0.5 for k in set(before) | set(after))
    os.unlink(tmp)

    # fichiers de fab
    d = os.path.join(PCBDIR, name)
    r['readme'] = os.path.exists(os.path.join(d, 'README.md'))
    r['bom'] = sorted(f for f in os.listdir(d) if f.startswith('bom') and f.endswith('.csv'))
    r['gerbers'] = os.path.isdir(os.path.join(d, 'gerbers'))
    return r


def drc(name):
    """-> (violations reelles, non-connectes, parite) via kicad-cli, ou None."""
    path = os.path.join(PCBDIR, name, name + '.kicad_pcb')
    sch = os.path.join(PCBDIR, name, name + '.kicad_sch')
    out = {}
    with tempfile.TemporaryDirectory() as td:
        j = os.path.join(td, 'drc.json')
        subprocess.run([CLI, 'pcb', 'drc', '--severity-error', '--severity-warning',
                        '--format', 'json', '-o', j, path],
                       capture_output=True, text=True)
        if os.path.exists(j):
            d = json.load(open(j))
            out['drc'] = len([v for v in d['violations'] if v['type'] != 'lib_footprint_issues'])
            out['non_connectes'] = len(d['unconnected_items'])
            out['parite'] = len(d['schematic_parity'])
        e = os.path.join(td, 'erc.json')
        if os.path.exists(sch):
            subprocess.run([CLI, 'sch', 'erc', '--severity-error', '--severity-warning',
                            '--format', 'json', '-o', e, sch], capture_output=True, text=True)
            if os.path.exists(e):
                d = json.load(open(e))
                out['erc'] = sum(len(s.get('violations', [])) for s in d.get('sheets', []))
    return out


def main():
    args = [a for a in sys.argv[1:] if not a.startswith('--')]
    boards = args or BOARDS
    rows = []
    for b in boards:
        r = audit(b)
        if not r.get('absente'):
            r.update(drc(b))
        rows.append(r)
    if '--json' in sys.argv:
        print(json.dumps(rows, indent=1, ensure_ascii=False))
        return
    for r in rows:
        print('=' * 78)
        if r.get('absente'):
            print('%s : ABSENTE' % r['carte']); continue
        c = r['contour']
        print('%-20s %s mm, %d couches, %d pistes'
              % (r['carte'], ('%.2f x %.2f' % c) if c else '?', r['couches'], r['pistes']))
        print('   ERC %-4s DRC %-4s non-connectes %-5s parite %s'
              % (r.get('erc', '?'), r.get('drc', '?'), r.get('non_connectes', '?'), r.get('parite', '?')))
        print('   plans %-22s ilots flottants : %s'
              % (', '.join(r['plan_plus_grand_ilot']) or '-', ', '.join(r['ilots_flottants']) or 'aucun'))
        print('   CMS %-14s polarise au dos : %-14s remplissage perime : %s'
              % ('+'.join(r['cms_faces']) or '-', ', '.join(r['cms_polarise_au_dos']) or 'aucun',
                 'OUI' if r['remplissage_perime'] else 'non'))
        print('   coins a 90 deg %-6s plus vifs que 45 deg %s'
              % (r['coins_droits'], r['coins_vifs']))
        print('   trous en BOM %-10s fiduciaires %-10s reperes visibles %s'
              % (', '.join(r['trous_en_bom']) or 'aucun', ', '.join(r['fiduciaires']) or 'aucun',
                 r['reperes_visibles']))
        bom = ', '.join(r['bom']) or ('sans objet (100 pourcent traversant)' if r['tout_traversant'] else 'NON')
        print('   README %-6s BOM %-30s gerbers %s'
              % ('oui' if r['readme'] else 'NON', bom, 'oui' if r['gerbers'] else 'non'))


main()
