#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Pose le branding des cartes filles, dans le style de la carte mere, TOUT AU DOS (B.SilkS, miroir) :
la face avant d'une carte fille est contre la facade et sous les baffles. Un bloc « OpenPreamp »
(Univox Dubplex 1,5 gras) + « <CARTE> V1 » (1,0) alignes a gauche, et un bloc « Dubplex Audio »
(1,5 gras), sur une ou deux lignes selon la place. Si rien ne rentre, on reduit (SCALES) en gardant
le gras, jusqu'a 0,7 ; en dessous on passe a la police trait de KiCad (1,0 mm, trait 0,2) : c'est le
cas de FX et des deux EQ, que leur connecteur coupe en deux au dos.

    FONTCONFIG_FILE=<fonts.conf> <python KiCad> hardware/common/kicad/tools/add_branding.py [--dry]

Le placement est cherche, pas code en dur : pour chaque bloc, on balaie la carte (pas de 0,25 mm, a
plat puis a 90 deg) et on garde la premiere position, dans l'ordre de preference de la carte, ou
la boite d'encre reste a 1 mm du bord et a 0,3 mm de toute pastille, de toute courtyard et de toute
serigraphie de la meme face. Idempotent : les textes de branding deja poses sont retires d'abord.

La police doit etre trouvee par fontconfig (UnivoxDubplex-Regular.otf dans ~/Library/Fonts) : sans
FONTCONFIG_FILE, le Python de KiCad ne voit aucune police et KiCad dessinerait sa police trait.
Le texte de la carte mere sert de modele (police, epaisseurs) ; on ne la modifie pas.
"""
import os
import sys

import pcbnew

PCB = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', '..', 'main_module', 'pcb')
MOTHER = os.path.join(PCB, 'ctrl_motherboard_smd_reordered', 'ctrl_motherboard_smd_reordered.kicad_pcb')

# carte -> (nom en 2e ligne, preference de placement : 'bottom' | 'top' | 'left' | 'right')
BOARDS = {
    'input_strip_rgb': ('INPUT STRIP V1', 'right'),
    'fx_returns_rgb':  ('FX RETURNS V1', 'right'),
    'moses_band_rgb':  ('MOSES BAND V1', 'left'),
    'vu_strip_rgb':    ('VU STRIP V1', 'bottom'),
    'eq_block':        ('EQ 3 BAND V1', 'top'),
    'eq_block_2band':  ('EQ 2 BAND V1', 'top'),
}
BRAND = ('OpenPreamp', 'Dubplex Audio', 'Dubplex', 'Audio',
         'openpreamp', 'dubplex audio', 'dubplex', 'audio')   # minuscules : branding d'avant le 2026-10-16
EDGE, CLEAR, STEP, LEAD = 1.0, 0.3, 0.25, 0.5
SCREW_HEAD = 1.15       # autour du trou LG (regle DRC a 1,0999 mm, plus une marge)
MM = 1e6


def mm(v):
    return int(round(v * MM))


def templates():
    bd = pcbnew.LoadBoard(MOTHER)
    t = {d.GetText(): d for d in bd.GetDrawings() if isinstance(d, pcbnew.PCB_TEXT)}
    return bd, t['OpenPreamp'], t['CONTROL BOARD V1'], t['Dubplex Audio']


def new_text(board, tpl, text, layer, mirror):
    t = pcbnew.PCB_TEXT(board)
    t.SetText(text)
    t.SetLayer(layer)
    t.SetFont(tpl.GetFont())
    t.SetTextSize(tpl.GetTextSize())
    t.SetTextThickness(tpl.GetTextThickness())
    t.SetBold(tpl.IsBold())
    t.SetHorizJustify(pcbnew.GR_TEXT_H_ALIGN_LEFT)
    t.SetVertJustify(pcbnew.GR_TEXT_V_ALIGN_BOTTOM)
    t.SetMirrored(mirror)
    return t


def obstacles(board, side_f):
    """Rectangles (x0, y0, x1, y1) en mm a eviter sur une face."""
    silk = pcbnew.F_SilkS if side_f else pcbnew.B_SilkS
    crt = pcbnew.F_CrtYd if side_f else pcbnew.B_CrtYd
    cu = pcbnew.F_Cu if side_f else pcbnew.B_Cu
    out = []

    def add(b, grow=CLEAR):
        out.append((b.GetX() / MM - grow, b.GetY() / MM - grow, b.GetRight() / MM + grow, b.GetBottom() / MM + grow))
    for fp in board.GetFootprints():
        for p in fp.Pads():
            if fp.GetReference().startswith('LG'):
                # trou de fixation du guide de lumiere : la tete de la vis M2 couvre 1,1 mm autour (regle
                # « tete de vis M2 du guide de lumiere » des .kicad_dru) -- 0,3 a laisse passer « Dubplex Audio »
                add(p.GetBoundingBox(), SCREW_HEAD)
            elif p.IsOnLayer(cu) or p.GetAttribute() in (pcbnew.PAD_ATTRIB_NPTH, pcbnew.PAD_ATTRIB_PTH):
                add(p.GetBoundingBox())
        for it in list(fp.GraphicalItems()) + [fp.Reference(), fp.Value()] + list(fp.GetFields()):
            visible = it.IsVisible() if hasattr(it, 'IsVisible') else True
            if it.GetLayer() in (silk, crt) and visible:
                add(it.GetBoundingBox())
    for d in board.GetDrawings():
        if d.GetLayer() == silk:
            add(d.GetBoundingBox())
    return out


def place_block(board, texts, side_f, pref, obst):
    """texts: liste de PCB_TEXT deja dimensionnes, empiles de haut en bas (a plat). Cherche une
    position (et 0 ou 90 deg) libre ; rend True si posee."""
    edge = board.GetBoardEdgesBoundingBox()
    X0, Y0, X1, Y1 = edge.GetX() / MM + EDGE, edge.GetY() / MM + EDGE, edge.GetRight() / MM - EDGE, edge.GetBottom() / MM - EDGE
    # dimensions de chaque ligne, a plat
    for t in texts:
        t.SetTextAngle(pcbnew.EDA_ANGLE(0, pcbnew.DEGREES_T))
        t.SetPosition(pcbnew.VECTOR2I(0, 0))
    sizes = []
    for t in texts:
        b = t.GetBoundingBox()
        sizes.append((b.GetWidth() / MM, b.GetHeight() / MM))
    W = max(w for w, _ in sizes)
    H = sum(h for _, h in sizes) + LEAD * (len(sizes) - 1)
    long_axis_x = (X1 - X0) >= (Y1 - Y0)
    orients = [0, 90] if long_axis_x else [90, 0]
    for ang in orients:
        bw, bh = (W, H) if ang == 0 else (H, W)
        if bw > X1 - X0 or bh > Y1 - Y0:
            continue
        xs = [X0 + i * STEP for i in range(int((X1 - X0 - bw) / STEP) + 1)]
        ys = [Y0 + i * STEP for i in range(int((Y1 - Y0 - bh) / STEP) + 1)]
        cands = [(x, y) for x in xs for y in ys]
        key = {'bottom': lambda c: (-c[1], abs(c[0] + bw / 2 - (X0 + X1) / 2)),
               'top': lambda c: (c[1], abs(c[0] + bw / 2 - (X0 + X1) / 2)),
               'left': lambda c: (c[0], abs(c[1] + bh / 2 - (Y0 + Y1) / 2)),
               'right': lambda c: (-c[0], abs(c[1] + bh / 2 - (Y0 + Y1) / 2))}[pref]
        for x, y in sorted(cands, key=key):
            if any(not (x + bw <= o[0] or x >= o[2] or y + bh <= o[1] or y >= o[3]) for o in obst):
                continue
            put(texts, sizes, x, y, ang, side_f)
            return (round(x, 2), round(y, 2), ang)
    return None


def put(texts, sizes, x, y, ang, side_f):
    """Pose les lignes dans la boite (x, y) : a plat de haut en bas ; a 90 deg, lisibles de bas en
    haut, la 1re ligne a gauche. On recale ensuite chaque texte sur sa boite reelle."""
    off = 0.0
    for t, (w, h) in zip(texts, sizes):
        if ang == 0:
            tx, ty = x, y + off
            want = (tx, ty)
        else:
            tx, ty = x + off, y
            want = (tx, ty)
        t.SetTextAngle(pcbnew.EDA_ANGLE(ang, pcbnew.DEGREES_T))
        t.SetPosition(pcbnew.VECTOR2I(mm(tx), mm(ty)))
        b = t.GetBoundingBox()
        t.Move(pcbnew.VECTOR2I(mm(want[0]) - b.GetX(), mm(want[1]) - b.GetY()))
        off += h + LEAD


def strip(path, texts):
    """Retire du fichier les (gr_text "<texte>" ...) de branding deja poses. Fait sur le texte du
    fichier : BOARD.Remove() casse ensuite le typage SWIG des empreintes (KiCad 10)."""
    src = open(path, encoding='utf-8').read()
    out, i = [], 0
    while True:
        j = min([k for k in (src.find('\t(gr_text "%s"' % t, i) for t in texts) if k >= 0], default=-1)
        if j < 0:
            out.append(src[i:])
            break
        depth, k = 0, j + 1
        while True:
            c = src[k]
            if c == '"':
                k = src.index('"', k + 1)
            elif c == '(':
                depth += 1
            elif c == ')':
                depth -= 1
                if depth == 0:
                    break
            k += 1
        out.append(src[i:j])
        i = k + 2 if src[k + 1:k + 2] == '\n' else k + 1
    new = ''.join(out)
    if new != src:
        open(path, 'w', encoding='utf-8').write(new)


SCALES = (1.0, 0.85, 0.7)   # x la taille de la carte mere ; gras garde (trait >= 0,15). En dessous de
                            #   0,7 (majuscules ~0,7 mm) JLCPCB ne grave plus lisiblement : on renonce.
MIN_STROKE = 0.15


def scaled(t, k):
    t.SetTextSize(pcbnew.VECTOR2I(mm(t.GetTextSize().x / MM * k), mm(t.GetTextSize().y / MM * k)))
    t.SetTextThickness(mm(max(MIN_STROKE, t.GetTextThickness() / MM * k)))
    return t


def stroke(t):
    """Repli : police trait de KiCad (bien plus etroite que l'Univox), 1,0 mm, trait 0,2 (gras)."""
    t.SetFont(None)
    t.SetTextSize(pcbnew.VECTOR2I(mm(1.0), mm(1.0)))
    t.SetTextThickness(mm(0.2))
    return t


def place_scaled(bd, variants, pref, obst):
    """variants: [[(tpl, texte), ...] lignes, ...] essayees dans l'ordre a chaque echelle, de la plus
    grande a la plus petite. Tout au dos (B.SilkS, miroir). Rend (textes, resultat, echelle)."""
    for k in SCALES:
        for lines in variants:
            ts = [scaled(new_text(bd, tpl, txt, pcbnew.B_SilkS, True), k) for tpl, txt in lines]
            res = place_block(bd, ts, False, pref, obst)
            if res:
                return ts, res, k
    for lines in variants:              # l'Univox ne rentre pas lisiblement : police trait
        ts = [stroke(new_text(bd, tpl, txt, pcbnew.B_SilkS, True)) for tpl, txt in lines]
        res = place_block(bd, ts, False, pref, obst)
        if res:
            return ts, res, 'trait'
    return None, None, None


def main():
    dry = '--dry' in sys.argv
    _mb, t_op, t_name, t_dub = templates()
    for name, (label, pref) in BOARDS.items():
        path = os.path.join(PCB, name, name + '.kicad_pcb')
        strip(path, set(BRAND) | {label})
        bd = pcbnew.LoadBoard(path)
        # Tout au dos : la face avant des cartes filles est contre la facade (et sous les baffles).
        out = []
        ts, res, k = place_scaled(bd, [[(t_op, 'OpenPreamp'), (t_name, label)], [(t_op, 'OpenPreamp')]],
                                  pref, obstacles(bd, False))
        if k == 'trait':
            # en police trait, un seul bloc de trois lignes : poses separement, les deux blocs se
            # collaient et « FX RETURNS V1 dubplex audio » se lisait comme une seule phrase
            lines = [(t_op, 'OpenPreamp'), (t_name, label), (t_dub, 'Dubplex Audio')]
            ts = [stroke(new_text(bd, tpl, txt, pcbnew.B_SilkS, True)) for tpl, txt in lines]
            res = place_block(bd, ts, False, pref, obstacles(bd, False))
            if not res:                 # EQ : 18 mm de haut, trois lignes ne passent pas -> deux blocs
                ts = [stroke(new_text(bd, tpl, txt, pcbnew.B_SilkS, True)) for tpl, txt in lines[:2]]
                res = place_block(bd, ts, False, pref, obstacles(bd, False))
                for t in ts if res else []:
                    bd.Add(t)
                ts = [stroke(new_text(bd, t_dub, 'Dubplex Audio', pcbnew.B_SilkS, True))]
                res2 = place_block(bd, ts, False, pref, obstacles(bd, False))
                out.append(('2 blocs', (res, res2), k))
                res = res2
            else:
                out.append(('bloc', res, k))
            for t in ts if res else []:
                bd.Add(t)
        else:
            out.append(('OpenPreamp', res, k))
            for t in ts or []:
                bd.Add(t)
            ts, res, k = place_scaled(bd, [[(t_dub, 'Dubplex Audio')], [(t_dub, 'Dubplex'), (t_dub, 'Audio')]],
                                      pref, obstacles(bd, False))
            out.append(('dubplex', res, k))
            for t in ts or []:
                bd.Add(t)
        print('%-16s %s' % (name, '  '.join('%s %s x%s' % (n, r or 'PAS DE PLACE', k) for n, r, k in out)))
        if not dry:
            bd.Save(path)


if __name__ == '__main__':
    main()
