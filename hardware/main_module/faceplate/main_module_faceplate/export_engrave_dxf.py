#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Fichier de gravure laser de la facade : les marquages en contours vectoriels, dans le repere du DXF de decoupe.

    python3 hardware/main_module/faceplate/main_module_faceplate/export_engrave_dxf.py

Ecrit main_module_faceplate_engrave.dxf, en mm, origine au coin bas-gauche comme le DXF de decoupe :
- calque CUT     : la decoupe, recopiee de main_module_faceplate_cut.dxf (repere, a ne pas graver) ;
- calque ENGRAVE : les textes, contours fermes + hachure pleine (regle pair-impair : trous des « a », « o »...),
                   plus les deux marques verticales (brand_marks() : OpenPreamp centre en bas, dubplex/audio dans le coin bas gauche, Univox Dubplex).

Pourquoi un second fichier : main_module_labels.png sert l'impression UV (une image a 305 dpi), qu'un graveur
laser ne prend pas ; il lui faut des contours. Memes textes, memes positions que le PNG : les deux viennent de
label_items() / label_xy(), voir generate_labels_png.py.

Mise en page des labels = celle du modele Fusion (build_labels, mesuree sur renders/fusion_front.png) :
label_h = hauteur des MAJUSCULES (pas le corps), texte centre en largeur sur sa chasse et bande des
majuscules centree sur label_xy -- donc ligne de base commune a toute une rangee, quels que soient les
jambages (« high » et « low » ne sautent pas). Police : PARAMS['label_font'] (Manrope Light, choisie le
15/10 pour un trait plus fin qu'Arial, ~0,25 mm), versionnee dans hardware/common/fonts/ avec sa licence OFL.
Les courbes sont aplaties a ~0,01 mm.
"""
import os
import sys

import ezdxf
from fontTools.pens.basePen import BasePen
from fontTools.ttLib import TTFont

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import main_module_faceplate as fp                      # noqa: E402
from generate_labels_png import collect_labels          # noqa: E402

CUT = os.path.join(HERE, 'main_module_faceplate_cut.dxf')
OUT = os.path.join(HERE, 'main_module_faceplate_engrave.dxf')
FONT_DIR = os.path.abspath(os.path.join(HERE, '..', '..', '..', 'common', 'fonts'))
BRAND_DIRS = ('~/Library/Fonts', '/Library/Fonts', '~/.fonts', '/usr/share/fonts/truetype', 'C:/Windows/Fonts')
STEPS = 12


class FlatPen(BasePen):
    def __init__(self, gs):
        super().__init__(gs)
        self.contours, self.cur = [], []

    def _moveTo(self, p):
        self.cur = [p]

    def _lineTo(self, p):
        self.cur.append(p)

    def _curveToOne(self, p1, p2, p3):
        p0 = self.cur[-1]
        for i in range(1, STEPS + 1):
            t = i / STEPS
            u = 1 - t
            self.cur.append((u ** 3 * p0[0] + 3 * u * u * t * p1[0] + 3 * u * t * t * p2[0] + t ** 3 * p3[0],
                             u ** 3 * p0[1] + 3 * u * u * t * p1[1] + 3 * u * t * t * p2[1] + t ** 3 * p3[1]))

    def _qCurveToOne(self, p1, p2):
        p0 = self.cur[-1]
        for i in range(1, STEPS + 1):
            t = i / STEPS
            u = 1 - t
            self.cur.append((u * u * p0[0] + 2 * u * t * p1[0] + t * t * p2[0],
                             u * u * p0[1] + 2 * u * t * p1[1] + t * t * p2[1]))

    def _closePath(self):
        if len(self.cur) > 2:
            self.contours.append(self.cur)
        self.cur = []

    _endPath = _closePath


def text_contours(font, text, size_mm):
    """Contours du texte en mm, centres sur leur boite d'encre (y vers le haut)."""
    gs, cmap, hmtx = font.getGlyphSet(), font.getBestCmap(), font['hmtx']
    s = size_mm / font['head'].unitsPerEm
    x, out = 0.0, []
    for ch in text:
        name = cmap[ord(ch)]
        pen = FlatPen(gs)
        gs[name].draw(pen)
        out += [[((px + x) * s, py * s) for px, py in c] for c in pen.contours]
        x += hmtx[name][0]
    xs = [p[0] for c in out for p in c]
    ys = [p[1] for c in out for p in c]
    cx, cy = (min(xs) + max(xs)) / 2, (min(ys) + max(ys)) / 2
    return [[(px - cx, py - cy) for px, py in c] for c in out]


def cap_ratio(font):
    """Hauteur des majuscules / corps (Arial : 1467 / 2048)."""
    return font['OS/2'].sCapHeight / font['head'].unitsPerEm


def label_contours(font, text, cap_h):
    """Un label comme Fusion le pose : majuscules de cap_h, centre en largeur sur la chasse,
    ligne de base a -cap_h/2 (bande des majuscules centree sur l'origine)."""
    gs, cmap, hmtx = font.getGlyphSet(), font.getBestCmap(), font['hmtx']
    em = font['head'].unitsPerEm
    s = cap_h / cap_ratio(font) / em
    x, out = 0.0, []
    for ch in text:
        name = cmap[ord(ch)]
        pen = FlatPen(gs)
        gs[name].draw(pen)
        out += [[((px + x) * s, py * s) for px, py in c] for c in pen.contours]
        x += hmtx[name][0]
    return [[(px - x * s / 2.0, py - cap_h / 2.0) for px, py in c] for c in out]


def ink_size(font, text):
    """(longueur, hauteur) de la boite d'encre du texte, en unites de la police."""
    cs = text_contours(font, text, font['head'].unitsPerEm)
    xs = [q[0] for c in cs for q in c]
    ys = [q[1] for c in cs for q in c]
    return max(xs) - min(xs), max(ys) - min(ys)


def label_font(p=None):
    return TTFont(os.path.join(FONT_DIR, (p or fp.PARAMS)['label_font']))


def brand_font(p):
    """Univox Dubplex, installee sur le poste (la police n'est pas versionnee dans le depot)."""
    for d in BRAND_DIRS:
        f = os.path.join(os.path.expanduser(d), p['brand_font'])
        if os.path.exists(f):
            return TTFont(f)
    sys.exit('%s introuvable (%s) : installe la police, refus de graver les marques dans une autre'
             % (p['brand_font'], ', '.join(BRAND_DIRS)))


def brand_contours(p, font=None):
    """Les marques en contours, repere plaque. 'bottom' : centree, longueur d'encre brand_span ;
    'corner' : une ligne par mot, alignees a gauche sur brand_corner_x, corps brand_corner_cap, bas
    d'encre sur celui de la marque 'bottom'. Rend (contours par marque, hauteur d'encre de la
    marque 'bottom' en mm)."""
    font = font or brand_font(p)
    marks = fp.brand_marks(p)
    em = font['head'].unitsPerEm
    main = [m for m in marks if m['where'] == 'bottom']
    size = p['brand_span'] * em / max(ink_size(font, m['text'])[0] for m in main)
    ink_h = ink_size(font, main[0]['text'])[1] * size / em
    floor = p['brand_y'] - ink_h / 2.0
    out = []
    for m in marks:
        if m['where'] == 'bottom':
            cs = text_contours(font, m['text'], size)
            out.append([[(m['x'] + u, m['y'] + v) for u, v in c] for c in cs])
            continue
        csize = p['brand_corner_cap'] / cap_ratio(font)
        mark = []
        if m['where'] == 'corner':              # bas gauche : on empile depuis le bas
            y0 = floor
            for line in reversed(m['text'].split('\n')):
                cs = text_contours(font, line, csize)
                u0 = min(q[0] for c in cs for q in c)
                v0 = min(q[1] for c in cs for q in c)
                mark += [[(m['x'] + u - u0, y0 + v - v0) for u, v in c] for c in cs]
                y0 += max(q[1] for c in cs for q in c) - v0 + p['brand_line_gap']
        else:                                   # haut gauche : on empile depuis le haut
            y1 = p['plate_h'] - p['brand_top_margin']
            for line in m['text'].split('\n'):
                cs = text_contours(font, line, csize)
                u0 = min(q[0] for c in cs for q in c)
                v1 = max(q[1] for c in cs for q in c)
                mark += [[(m['x'] + u - u0, y1 + v - v1) for u, v in c] for c in cs]
                y1 -= v1 - min(q[1] for c in cs for q in c) + p['brand_line_gap']
        out.append(mark)
    return out, ink_h


def main():
    font = label_font()
    p = fp.PARAMS

    doc = ezdxf.new('R2010', setup=False)
    doc.units = ezdxf.units.MM
    msp = doc.modelspace()
    doc.layers.add('CUT', color=1)
    doc.layers.add('ENGRAVE', color=5)

    src = ezdxf.readfile(CUT)
    n_cut = 0
    for e in src.modelspace():
        c = e.copy()
        c.dxf.layer = 'CUT'
        msp.add_entity(c)
        n_cut += 1

    n_txt = n_poly = 0
    for x0, y0, text in collect_labels(p):
        cs = label_contours(font, text, p['label_h'])
        h = msp.add_hatch(color=5, dxfattribs={'layer': 'ENGRAVE'})
        h.dxf.hatch_style = ezdxf.const.HATCH_STYLE_NESTED
        for c in cs:
            pts = [(x0 + px, y0 + py) for px, py in c]
            msp.add_lwpolyline(pts, close=True, dxfattribs={'layer': 'ENGRAVE'})
            h.paths.add_polyline_path(pts, is_closed=True)
            n_poly += 1
        n_txt += 1

    marks, cap = brand_contours(p)
    for cs in marks:
        h = msp.add_hatch(color=5, dxfattribs={'layer': 'ENGRAVE'})
        h.dxf.hatch_style = ezdxf.const.HATCH_STYLE_NESTED
        for pts in cs:
            msp.add_lwpolyline(pts, close=True, dxfattribs={'layer': 'ENGRAVE'})
            h.paths.add_polyline_path(pts, is_closed=True)
            n_poly += 1

    doc.saveas(OUT)
    print('marques : %s, Univox Dubplex, hauteur %.2f mm, longueur %.0f mm max'
          % (' / '.join(m['text'] for m in fp.brand_marks(p)), cap, p['brand_span']))
    print('%s : %d entites de decoupe (calque CUT), %d marquages, %d contours (calque ENGRAVE), '
          '%s, majuscules %.1f mm' % (os.path.basename(OUT), n_cut, n_txt, n_poly, p['label_font'], p['label_h']))


if __name__ == '__main__':
    main()
