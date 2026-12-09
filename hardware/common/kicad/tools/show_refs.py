#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Rend visibles les designateurs de serigraphie la ou il y a la place, sans rien chevaucher.

    ~/Applications/KiCad/KiCad.app/Contents/Frameworks/Python.framework/Versions/3.9/bin/python3 \
        hardware/common/kicad/tools/show_refs.py [--dry-run] [--size 0.8] [--skip D] carte.kicad_pcb

Pourquoi : check_fab_ready signale « reperes masques » (0/67 sur vu_strip_rgb, 0/11 sur
input_strip_rgb, 21/102 sur la mere). Sans designateur sur la carte, rien pour se reperer en
reprise ou en depannage. Mais afficher tous les champs Reference a leur position par defaut
donne des dizaines de chevauchements de serigraphie (texte sur pastille, sur contour voisin,
sur un autre texte) que le DRC refuse.

Methode : pour chaque empreinte dont la reference est masquee, on essaie huit positions
autour de son courtyard (au-dessus, en dessous, a gauche, a droite, puis les coins), a la
taille minimale des regles du projet (0,8 mm / 0,15 mm), et on garde la premiere ou le
rectangle du texte ne touche ni pastille, ni serigraphie, ni courtyard d'une autre
empreinte, ni texte deja pose, ni bord de carte. Faute de place, la reference reste masquee
et l'empreinte est listee : c'est un choix, pas une erreur.

--skip D : ne pas tenter les prefixes donnes (par exemple les 36 LED d'une matrice, qui
n'ont ni la place ni l'interet d'un designateur chacune). Vias et pistes ne comptent pas :
la serigraphie peut les recouvrir, seul le cuivre a nu (pastilles) est interdit.
"""
import sys, os, math
import pcbnew
mm, FromMM = pcbnew.ToMM, pcbnew.FromMM

args = [a for a in sys.argv[1:] if not a.startswith('--')]
DRY = '--dry-run' in sys.argv
SIZE = float(sys.argv[sys.argv.index('--size') + 1]) if '--size' in sys.argv else 0.8
SKIP = tuple(sys.argv[sys.argv.index('--skip') + 1].split(',')) if '--skip' in sys.argv else ()
RESET = '--reset' in sys.argv       # masquer d'abord toutes les references : les repositionne toutes
GAP = 0.25          # jeu texte <-> tout le reste, mm
P = [a for a in args if a.endswith('.kicad_pcb')][0]
bd = pcbnew.LoadBoard(P)
if RESET:
    # une reference deja visible n'est pas re-examinee : apres l'ajout de composants (100 nF de
    # curseur) elle peut se retrouver sur une pastille (silk_over_copper vecu). On repart de zero.
    for f in bd.GetFootprints():
        if not f.GetReference().startswith(SKIP):
            f.Reference().SetVisible(False)

def box(b):
    return (mm(b.GetLeft()), mm(b.GetTop()), mm(b.GetRight()), mm(b.GetBottom()))
def overlap(a, b, gap=GAP):
    return a[0] < b[2] + gap and b[0] < a[2] + gap and a[1] < b[3] + gap and b[1] < a[3] + gap

edge = None
for d in bd.GetDrawings():
    if d.GetLayer() == pcbnew.Edge_Cuts:
        bb = box(d.GetBoundingBox())
        edge = bb if edge is None else (min(edge[0], bb[0]), min(edge[1], bb[1]), max(edge[2], bb[2]), max(edge[3], bb[3]))

# obstacles PAR FACE : pastilles, serigraphie (empreintes + textes libres), courtyards, textes
# deja visibles. Une empreinte retournee (drivers au verso des cartes VU) recoit sa reference
# sur B.SilkS, en miroir, et ne se bat qu'avec ce qui est au verso.
SIDES = {'F': (pcbnew.F_Cu, pcbnew.F_Mask, pcbnew.F_SilkS, pcbnew.F_CrtYd),
         'B': (pcbnew.B_Cu, pcbnew.B_Mask, pcbnew.B_SilkS, pcbnew.B_CrtYd)}
obstacles = {'F': [], 'B': []}
for side, (cu, mask, silk, crt) in SIDES.items():
    for f in bd.GetFootprints():
        for p in f.Pads():
            if p.IsOnLayer(cu) or p.IsOnLayer(mask):
                obstacles[side].append(('pad %s.%s' % (f.GetReference(), p.GetNumber()), box(p.GetBoundingBox())))
        for g in f.GraphicalItems():
            if g.GetLayer() == silk:
                obstacles[side].append(('silk %s' % f.GetReference(), box(g.GetBoundingBox())))
        cy = f.GetCourtyard(crt)
        if cy.OutlineCount():
            obstacles[side].append(('crtyd %s' % f.GetReference(), box(cy.BBox())))
        for t in (f.Reference(), f.Value()):
            if t.IsVisible() and t.GetLayer() == silk:
                obstacles[side].append(('text %s' % f.GetReference(), box(t.GetBoundingBox())))
    for d in bd.GetDrawings():
        if d.GetLayer() == silk:
            obstacles[side].append(('gr %s' % d.GetClass(), box(d.GetBoundingBox())))

placed, kept_hidden = [], []
for f in sorted(bd.GetFootprints(), key=lambda q: q.GetReference()):
    ref = f.GetReference()
    if f.Reference().IsVisible() or ref.startswith(SKIP):
        continue
    side = 'B' if f.IsFlipped() else 'F'
    t = f.Reference()
    t.SetLayer(SIDES[side][2]); t.SetMirrored(side == 'B')
    t.SetTextSize(pcbnew.VECTOR2I(FromMM(SIZE), FromMM(SIZE))); t.SetTextThickness(FromMM(0.15))
    t.SetTextAngleDegrees(0)
    cy = f.GetCourtyard(SIDES[side][3])
    body = box(cy.BBox()) if cy.OutlineCount() else box(f.GetBoundingBox(False, False))
    t.SetVisible(True)
    tw, th = (lambda b: (b[2]-b[0], b[3]-b[1]))(box(t.GetBoundingBox()))
    cx, cyy = (body[0]+body[2])/2, (body[1]+body[3])/2
    cands = [(cx, body[1]-GAP-th/2), (cx, body[3]+GAP+th/2), (body[0]-GAP-tw/2, cyy), (body[2]+GAP+tw/2, cyy),
             (body[0]+tw/2, body[1]-GAP-th/2), (body[2]-tw/2, body[1]-GAP-th/2),
             (body[0]+tw/2, body[3]+GAP+th/2), (body[2]-tw/2, body[3]+GAP+th/2)]
    ok = None
    own = {'pad %s.' % ref, 'silk %s' % ref, 'crtyd %s' % ref}
    for (x, y) in cands:
        t.SetPosition(pcbnew.VECTOR2I(FromMM(x), FromMM(y)))
        tb = box(t.GetBoundingBox())
        if edge and (tb[0] < edge[0] + 0.5 or tb[1] < edge[1] + 0.5 or tb[2] > edge[2] - 0.5 or tb[3] > edge[3] - 0.5):
            continue
        hit = False
        for name, ob in obstacles[side]:
            if name.startswith('crtyd %s' % ref) or name == 'silk %s' % ref:
                continue          # son propre contour ne compte pas, on est dehors par construction
            if name.startswith('pad %s.' % ref):
                if overlap(tb, ob, 0.15): hit = True; break
                continue
            if overlap(tb, ob):
                hit = True; break
        if not hit:
            ok = (x, y); break
    if ok:
        obstacles[side].append(('text %s' % ref, box(t.GetBoundingBox())))
        placed.append(ref + ('*' if side == 'B' else ''))
    else:
        t.SetVisible(False); kept_hidden.append(ref)
print('%s : %d references affichees (%d au verso, marquees *), %d laissees masquees%s' % (os.path.basename(P), len(placed), sum(1 for r in placed if r.endswith('*')), len(kept_hidden), ' (a blanc)' if DRY else ''))
if kept_hidden:
    print('   masquees faute de place : ' + ', '.join(kept_hidden))
if not DRY:
    bd.Save(P)
