# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Banc de test des cartes filles en modules sur perfboard : la géométrie, les plans SVG et les tables de câblage.

Une seule source : les plans (figures/banc_*.svg) et les tableaux des étapes du guide sont tirés des mêmes données.

Repérage : plaque vue côté composants, coin marqué en haut à gauche ; trou (colonne, rangée), les deux comptés à
partir de 1. Les liaisons se font au verso en fil isolé (elles peuvent se croiser), sauf les « ponts », une goutte
de soudure ou une patte repliée entre deux pastilles voisines.

Position des broches de J1 sur les cartes : relevée dans les .kicad_pcb (vue de dessus, carte posée LED vers le
haut) ; chaque poste est placé pour que sa carte repose sur la plaque sans couvrir la barrette d'entrée.

Interface commune base -> postes (barrette 1×7, même ordre partout) :
  1 +5 V (après la 33 ohms fusible), 2 GND, 3 DIN (après la 33 ohms), 4 +3V3, 5 ADC0 (GP26), 6 ADC1 (GP27),
  7 ADC2 (GP28). Les postes Input et FX n'utilisent que 1 à 3.
"""
import math
import os

PITCH = 2.54
IFACE = ['+5 V', 'GND', 'DIN', '+3V3', 'ADC0', 'ADC1', 'ADC2']
# Couleurs des fils : les cinq que Leo a en stock (rouge, noir, jaune, bleu, vert). Les trois ADC partagent le bleu :
# les intervertir ne fait que mélanger les curseurs lus, sans risque électrique.
WIRE = {'+5 V': 'rouge', 'GND': 'noir', 'DIN': 'jaune', '+3V3': 'vert', 'ADC0': 'bleu', 'ADC1': 'bleu', 'ADC2': 'bleu',
        'contact': 'vert', 'LED': 'bleu'}  # contact et LED : boutons de la base
HEX = {'rouge': '#e0302a', 'noir': '#111111', 'jaune': '#ffd23f', 'vert': '#2fb350', 'bleu': '#2f7bff'}
COLORS = {sig: HEX[c] for sig, c in WIRE.items()}
DARK = {'#111111', '#2f7bff'}  # fond foncé : numéro en blanc, et contour clair pour le noir


def hole_xy(m, c, r):
    """Centre du trou (c, r) en mm depuis le coin haut gauche de la plaque."""
    ox = (m['w'] - (m['cols'] - 1) * PITCH) / 2
    oy = (m['h'] - (m['rows'] - 1) * PITCH) / 2
    return ox + (c - 1) * PITCH, oy + (r - 1) * PITCH


# ---------------------------------------------------------------- base Pico (plaque 50 × 70, 18 × 24 trous)
# Pico H vu de dessus, USB en haut : broche n à gauche en (2, 2+n), broche p à droite en (9, 43-p).
def pico(p):
    return (2, 2 + p) if p <= 20 else (9, 43 - p)


BASE = dict(
    key='base', title='Base Pico', size='50 × 70 mm', w=50, h=70, cols=18, rows=24,
    sockets=[((2, 3), (2, 22)), ((9, 3), (9, 22))],
    pico=True,
    headers=[dict(name='Sortie vers les postes', at=[(17, 8 + k) for k in range(7)], labels=IFACE)],
    resistors=[dict(name='33 Ω fusible 5 V', a=(12, 8), b=(16, 8)), dict(name='33 Ω DIN', a=(12, 10), b=(16, 10))],
    bridges=[((16, 8), (17, 8), '+5 V'), ((16, 10), (17, 10), 'DIN')],
    wires=[(pico(40), (12, 8), '+5 V', 'broche 40 du Pico (VBUS) → 33 Ω fusible'),
           (pico(38), (17, 9), 'GND', 'broche 38 du Pico (GND) → sortie 2'),
           (pico(1), (12, 10), 'DIN', 'broche 1 du Pico (GP0) → 33 Ω DIN'),
           (pico(36), (17, 11), '+3V3', 'broche 36 du Pico (3V3 OUT) → sortie 4'),
           (pico(31), (17, 12), 'ADC0', 'broche 31 du Pico (GP26) → sortie 5'),
           (pico(32), (17, 13), 'ADC1', 'broche 32 du Pico (GP27) → sortie 6'),
           (pico(34), (17, 14), 'ADC2', 'broche 34 du Pico (GP28) → sortie 7')],
    marks=[(pico(1), '1'), (pico(40), '40'), (pico(38), '38'), (pico(36), '36'), (pico(31), '31'),
           (pico(32), '32'), (pico(34), '34'), (pico(21), '21'), (pico(22), '22'), (pico(23), '23'),
           (pico(24), '24'), (pico(25), '25'), (pico(27), '27'), (pico(29), '29')],
    # Boutons TL1240 (6 × 6 mm, LED jaune), pour main.py : centre du bouton ; il couvre les 3 × 3 trous autour.
    # Contact : deux pattes EN DIAGONALE, l'une au GPIO (pull-up interne), l'autre au GND. LED : patte longue (+)
    # par une 330 Ω soudée sur elle, au GPIO ; patte courte (−) au GND.
    buttons=[dict(name='● lancer', at=(16, 3), sw=(22, 29), led=(21, 27), gnd=38),
             dict(name='▶ suivant', at=(16, 18), sw=(18, 24), led=(19, 25), gnd=23),
             dict(name='◀ précédent', at=(16, 22), sw=(16, 21), led=(17, 22), gnd=23)],
)


# ---------------------------------------------------------------- postes
def idc(pins):
    """{numéro de broche J1: (col, rangée)}"""
    return pins


# Moses / VU, plaque 70 × 90 (24 × 30 trous). Sur la Moses, J1 est vertical : impaires en x = 31,09 mm, paires
# en x = 28,55 (à gauche), broches 1-2 en y = 69,27 puis vers le bas. Carte posée bord gauche contre le bord gauche
# de la plaque, dépassant de 7,8 mm en haut : impaires colonne 11, paires colonne 10, rangées 22 à 29.
MOSES_J1 = {2 * k + 1: (11, 22 + k) for k in range(8)} | {2 * k + 2: (10, 22 + k) for k in range(8)}
POST_MV = dict(
    key='moses', title='Poste Moses / VU', size='70 × 90 mm', w=70, h=90, cols=24, rows=30,
    idc=dict(name='J1 2×8 (picots debout)', pins=MOSES_J1, rows=8),
    headers=[dict(name='Entrée (depuis la base)', at=[(23, 22 + k) for k in range(7)], labels=IFACE)],
    wires=[((23, 22), MOSES_J1[1], '+5 V', 'entrée 1 → J1-1 (+5 V)'),
           ((23, 23), MOSES_J1[9], 'GND', 'entrée 2 → J1-9 (GND)'),
           ((23, 24), MOSES_J1[7], 'DIN', 'entrée 3 → J1-7 (DIN)'),
           ((23, 25), MOSES_J1[5], '+3V3', 'entrée 4 → J1-5 (+3V3 des pots)'),
           ((23, 26), MOSES_J1[11], 'ADC0', 'entrée 5 → J1-11 (curseur RV1)'),
           ((23, 27), MOSES_J1[13], 'ADC1', 'entrée 6 → J1-13 (curseur RV3 ; GND sur la VU)'),
           ((23, 28), MOSES_J1[15], 'ADC2', 'entrée 7 → J1-15 (curseur RV5 ; GND sur la VU)')],
    used={1: '+5 V', 5: '+3V3', 7: 'DIN', 9: 'GND', 11: 'ADC0', 13: 'ADC1', 15: 'ADC2'},
    # contours des cartes posées, en mm plaque (Moses : 52,1 × 94,7, décalée de -7,76 en y)
    cards=[dict(name='Moses', rect=(0.0, -7.76, 52.1, 94.71 - 7.76))],
    pin1=(11, 22),
)

# Input, plaque 30 × 70 (10 × 24 trous). J1 horizontal : impaires en y = 126,32, paires 2,54 au-dessus, broche 1 en
# x = 18,40 puis vers la gauche. Carte décalée de 0,41 mm : impaires rangée 5, paires rangée 4, broche 1 colonne 7.
# La carte (148 mm) dépasse largement en haut ; son bord bas tombe vers la rangée 13.
INPUT_J1 = {2 * k + 1: (7 - k, 5) for k in range(6)} | {2 * k + 2: (7 - k, 4) for k in range(6)}
POST_IN = dict(
    key='input', title='Poste Input', size='30 × 70 mm', w=30, h=70, cols=10, rows=24,
    idc=dict(name='J1 2×6 (picots debout)', pins=INPUT_J1, rows=6),
    headers=[dict(name='Entrée', at=[(5, 18), (5, 19), (5, 20)], labels=IFACE[:3])],
    wires=[((5, 18), INPUT_J1[9], '+5 V', 'entrée 1 → J1-9 (+5 V)'),
           ((5, 19), INPUT_J1[12], 'GND', 'entrée 2 → J1-12 (GND)'),
           ((5, 20), INPUT_J1[10], 'DIN', 'entrée 3 → J1-10 (DIN)')],
    used={9: '+5 V', 12: 'GND', 10: 'DIN'},
    cards=[dict(name='Input', rect=(0.41, 15.95 - 126.32, 0.41 + 24.1, 15.95 - 126.32 + 148.1))],
    pin1=(7, 5),
)

# FX, plaque 30 × 70. J1 horizontal : impaires en y = 24,44, paires 2,54 en dessous, broche 1 en x = 5,74 puis vers
# la droite. Carte dépassant de 2,2 mm à gauche : impaires rangée 8 colonnes 1 à 6, paires rangée 9. La carte couvre
# presque toute la plaque : l'entrée va en colonne 10, à 3 mm de son bord.
FX_J1 = {2 * k + 1: (1 + k, 8) for k in range(6)} | {2 * k + 2: (1 + k, 9) for k in range(6)}
POST_FX = dict(
    key='fx', title='Poste FX', size='30 × 70 mm', w=30, h=70, cols=10, rows=24,
    idc=dict(name='J1 2×6 (picots debout)', pins=FX_J1, rows=6),
    headers=[dict(name='Entrée', at=[(10, 8), (10, 9), (10, 10)], labels=IFACE[:3])],
    wires=[((10, 8), FX_J1[6], '+5 V', 'entrée 1 → J1-6 (+5 V)'),
           ((10, 9), FX_J1[9], 'GND', 'entrée 2 → J1-9 (GND)'),
           ((10, 10), FX_J1[7], 'DIN', 'entrée 3 → J1-7 (DIN)')],
    used={6: '+5 V', 9: 'GND', 7: 'DIN'},
    cards=[dict(name='FX', rect=(3.57 - 5.74, 23.57 - 24.44, 3.57 - 5.74 + 24.1, 23.57 - 24.44 + 68.9))],
    pin1=(1, 8),
)

MODULES = [BASE, POST_MV, POST_IN, POST_FX]


def check():
    """Rien ne tombe hors plaque, deux pièces ne partagent pas un trou, l'entrée n'est pas sous la carte."""
    for m in MODULES:
        used = {}
        def take(h, what):
            c, r = h
            assert 1 <= c <= m['cols'] and 1 <= r <= m['rows'], (m['key'], what, h)
            assert h not in used, (m['key'], what, used.get(h), h)
            used[h] = what
        for a, b in m.get('sockets', []):
            for r in range(a[1], b[1] + 1):
                take((a[0], r), 'support')
        for h in m['headers']:
            for p in h['at']:
                take(p, h['name'])
        for res in m.get('resistors', []):
            take(res['a'], res['name']); take(res['b'], res['name'])
        for b in m.get('buttons', []):
            for dc in (-1, 0, 1):
                for dr in (-1, 0, 1):
                    take((b['at'][0] + dc, b['at'][1] + dr), b['name'])
        if 'idc' in m:
            for n, p in m['idc']['pins'].items():
                take(p, f'J1-{n}')
        for card in m.get('cards', []):
            x0, y0, x1, y1 = card['rect']
            for h in m['headers']:
                for p in h['at']:
                    x, y = hole_xy(m, *p)
                    assert not (x0 - 1.3 < x < x1 + 1.3 and y0 - 1.3 < y < y1 + 1.3), (m['key'], 'entrée sous la carte', p)


# ---------------------------------------------------------------- dessin
S = 7.0  # px par mm


def svg(m):
    W, H = max(m['w'] * S + 150, 330), m['h'] * S + 190
    X0, Y0 = 60, 80
    def P(c, r):
        x, y = hole_xy(m, c, r)
        return X0 + x * S, Y0 + y * S
    o = [f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {W:.0f} {H:.0f}" class="fig" role="img" '
         f'aria-label="Plan de la plaque : {m["title"]}">',
         '<style>.fig text{font-family:"IBM Plex Mono",monospace;fill:#c9d2cb;font-size:10px}'
         '.fig .t{font-family:"Archivo",sans-serif;font-size:15px;font-weight:700;letter-spacing:.06em;fill:#e8ece6}'
         '.fig .ax{fill:#7f8a83;font-size:9px;text-anchor:middle}'
         '.fig .pn{font-size:8.5px;font-weight:600;fill:#121a15;text-anchor:middle;dominant-baseline:central}'
         '.fig .w{fill:none;stroke-width:2.6;stroke-linecap:round;stroke-dasharray:7 4;opacity:.9}</style>']
    # plaque et trous
    o.append(f'<rect x="{X0}" y="{Y0}" width="{m["w"]*S}" height="{m["h"]*S}" rx="6" fill="#2f5a3a"/>')
    o.append(f'<text class="t" x="{X0}" y="{30}">{m["title"].upper()} · {m["size"]}</text>')
    for c in range(1, m['cols'] + 1):
        for r in range(1, m['rows'] + 1):
            x, y = P(c, r)
            o.append(f'<circle cx="{x:.1f}" cy="{y:.1f}" r="5" fill="#c9a24a" opacity=".55"/>'
                     f'<circle cx="{x:.1f}" cy="{y:.1f}" r="2" fill="#16241a"/>')
    for c in range(1, m['cols'] + 1):
        if c == 1 or c % 5 == 0:
            x, _ = P(c, 1)
            o.append(f'<text class="ax" x="{x:.1f}" y="{Y0-10}">{c}</text>')
    for r in range(1, m['rows'] + 1):
        if r == 1 or r % 5 == 0:
            _, y = P(1, r)
            o.append(f'<text class="ax" x="{X0-14}" y="{y+3:.1f}">{r}</text>')
    x, y = P(1, 1)
    o.append(f'<circle cx="{x:.1f}" cy="{y:.1f}" r="7.5" fill="none" stroke="#ff9a2e" stroke-width="2"/>')

    # fils du verso, dessinés sous les pièces ; ils sont isolés et peuvent se croiser
    for a, b, sig, _ in m['wires']:
        (xa, ya), (xb, yb) = P(*a), P(*b)
        if WIRE[sig] == 'noir':  # liseré clair, sinon le fil noir disparaît sur la plaque sombre
            o.append(f'<line class="w" stroke="#c9d2cb" style="stroke-width:4.6" x1="{xa}" y1="{ya}" x2="{xb}" y2="{yb}"/>')
        o.append(f'<line class="w" stroke="{COLORS[sig]}" x1="{xa}" y1="{ya}" x2="{xb}" y2="{yb}"/>')
    for b in m.get('buttons', []):
        bx, by = P(*b['at'])
        for (gp, pin), sig, dx in ((b['sw'], 'contact', -5), (b['led'], 'LED', 5)):
            xa, ya = P(*pico(pin))
            o.append(f'<line class="w" stroke="{COLORS[sig]}" x1="{xa}" y1="{ya}" x2="{bx+dx}" y2="{by}"/>')
        xa, ya = P(*pico(b['gnd']))
        o.append(f'<line class="w" stroke="#c9d2cb" style="stroke-width:4.6" x1="{xa}" y1="{ya}" x2="{bx}" y2="{by+5}"/>'
                 f'<line class="w" stroke="{COLORS["GND"]}" x1="{xa}" y1="{ya}" x2="{bx}" y2="{by+5}"/>')
    for a, b, sig in m.get('bridges', []):
        (xa, ya), (xb, yb) = P(*a), P(*b)
        o.append(f'<line x1="{xa}" y1="{ya}" x2="{xb}" y2="{yb}" stroke="{COLORS[sig]}" stroke-width="5" stroke-linecap="round"/>')

    # Pico (contour) et supports
    if m.get('pico'):
        (xa, ya), (xb, yb) = P(2, 3), P(9, 22)
        o.append(f'<rect x="{xa-1.6*S:.1f}" y="{ya-1.9*S:.1f}" width="{xb-xa+3.2*S:.1f}" height="{yb-ya+3.8*S:.1f}" rx="5" '
                 'fill="none" stroke="#e8ece6" stroke-dasharray="4 3" opacity=".6"/>')
        o.append(f'<rect x="{(xa+xb)/2-4*S:.1f}" y="{ya-3.2*S:.1f}" width="{8*S}" height="{2.6*S}" rx="2" fill="#b8bec0" opacity=".8"/>')
        o.append(f'<text x="{(xa+xb)/2:.1f}" y="{ya-3.8*S:.1f}" text-anchor="middle">USB vers le haut</text>')
        o.append(f'<text class="t" x="{(xa+xb)/2:.1f}" y="{(ya+yb)/2:.1f}" text-anchor="middle" opacity=".7">PICO H</text>')
    for a, b in m.get('sockets', []):
        (xa, ya), (xb, yb) = P(*a), P(*b)
        o.append(f'<rect x="{xa-6}" y="{ya-6}" width="12" height="{yb-ya+12}" rx="2" fill="#151515" opacity=".85"/>')
        for r in range(a[1], b[1] + 1):
            x, y = P(a[0], r)
            o.append(f'<rect x="{x-2.5}" y="{y-2.5}" width="5" height="5" fill="#555"/>')

    # contour des cartes posées
    for card in m.get('cards', []):
        x0, y0, x1, y1 = card['rect']
        cx0, cy0 = max(x0, -2), max(y0, 0)
        cx1, cy1 = min(x1, m['w'] + 2), min(y1, m['h'])
        o.append(f'<rect x="{X0+cx0*S:.1f}" y="{Y0+cy0*S:.1f}" width="{(cx1-cx0)*S:.1f}" height="{(cy1-cy0)*S:.1f}" '
                 'fill="#e8ece6" fill-opacity=".06" stroke="#e8ece6" stroke-dasharray="6 4" stroke-width="1.5"/>')
        more = []
        lines = [f'{card["name"]} posée ici']
        if y0 < -1: lines.append(f'↑ dépasse de {-y0:.0f} mm en haut')
        if y1 > m['h'] + 1: lines.append(f'↓ dépasse de {y1 - m["h"]:.0f} mm en bas')
        for k, t in enumerate(lines):
            o.append(f'<text x="{X0+(cx0+3)*S:.1f}" y="{Y0+(cy0+6)*S+k*13:.1f}" style="fill:#e8ece6">{t}</text>')

    # embase J1
    if 'idc' in m:
        pins = m['idc']['pins']
        xs = [P(*p)[0] for p in pins.values()]; ys = [P(*p)[1] for p in pins.values()]
        o.append(f'<rect x="{min(xs)-8}" y="{min(ys)-8}" width="{max(xs)-min(xs)+16}" height="{max(ys)-min(ys)+16}" '
                 'rx="2" fill="#151515"/>')
        for n, p in pins.items():
            x, y = P(*p)
            col = COLORS.get(m['used'].get(n), '#8a8a8a')
            if n == 1:
                o.append(f'<rect x="{x-6}" y="{y-6}" width="12" height="12" fill="{col}" stroke="#c9d2cb" stroke-width=".8"/>')
            else:
                o.append(f'<circle cx="{x}" cy="{y}" r="6" fill="{col}" stroke="#c9d2cb" stroke-width=".8"/>')
            o.append(f'<text class="pn" x="{x}" y="{y}"{" style=\"fill:#fff\"" if col in DARK else ""}>{n}</text>')
        x, y = P(*m['pin1'])
        o.append(f'<circle cx="{x}" cy="{y}" r="10" fill="none" stroke="#fff" stroke-width="1.5"/>')

    # résistances
    for res in m.get('resistors', []):
        (xa, ya), (xb, yb) = P(*res['a']), P(*res['b'])
        o.append(f'<line x1="{xa}" y1="{ya}" x2="{xb}" y2="{yb}" stroke="#b9c2bb" stroke-width="2"/>')
        mx, my = (xa + xb) / 2, (ya + yb) / 2
        o.append(f'<rect x="{mx-13}" y="{my-5}" width="26" height="10" rx="4" fill="#cdb38a"/>'
                 f'<rect x="{mx-8}" y="{my-5}" width="3" height="10" fill="#ff8a00"/>'
                 f'<rect x="{mx-3}" y="{my-5}" width="3" height="10" fill="#ff8a00"/>'
                 f'<rect x="{mx+2}" y="{my-5}" width="3" height="10" fill="#111"/>')
        for x, y in ((xa, ya), (xb, yb)):
            o.append(f'<circle cx="{x}" cy="{y}" r="3.5" fill="#d9b44a"/>')
    # boutons : corps 6 × 6 mm, lentille de la LED au centre
    for b in m.get('buttons', []):
        x, y = P(*b['at'])
        o.append(f'<rect x="{x-3*S:.1f}" y="{y-3*S:.1f}" width="{6*S}" height="{6*S}" rx="3" fill="#ecebe6" stroke="#151515"/>'
                 f'<rect x="{x-1.6*S:.1f}" y="{y-1.6*S:.1f}" width="{3.2*S:.1f}" height="{3.2*S:.1f}" rx="2" fill="#ffd23f" opacity=".85"/>'
                 f'<text x="{x+3.6*S:.1f}" y="{y+4}" style="font-weight:600;fill:#e8ece6">{b["name"]}</text>')
    # barrettes
    for h in m['headers']:
        pts = [P(*p) for p in h['at']]
        xs = [p[0] for p in pts]; ys = [p[1] for p in pts]
        o.append(f'<rect x="{min(xs)-7}" y="{min(ys)-7}" width="{max(xs)-min(xs)+14}" height="{max(ys)-min(ys)+14}" rx="2" fill="#151515"/>')
        for (x, y), lab in zip(pts, h['labels']):
            o.append(f'<rect x="{x-3}" y="{y-3}" width="6" height="6" fill="{COLORS[lab]}" stroke="#c9d2cb" stroke-width=".8"/>')
        vertical = len(set(xs)) == 1
        for k, ((x, y), lab) in enumerate(zip(pts, h['labels'])):
            if vertical:
                o.append(f'<text x="{x+12}" y="{y+3.5}">{k+1} {lab}</text>')
            else:
                o.append(f'<text x="{x}" y="{y+20+(k%2)*11}" text-anchor="middle">{k+1} {lab}</text>')
    # ponts et fils (verso)
    for p, lab in m.get('marks', []):
        x, y = P(*p)
        o.append(f'<text x="{x + (-9 if p[0] < 5 else 9)}" y="{y+3.5}" text-anchor="{"end" if p[0] < 5 else "start"}" '
                 f'style="font-weight:600;fill:#e8ece6">{lab}</text>')
    leg = ['Vu côté composants.', 'Cercle orange : trou (1, 1), au feutre.', 'Pointillés : fils isolés, au verso.']
    if 'idc' in m:
        leg.append('Cercle blanc : J1-1 (pastille carrée).')
    for k, t in enumerate(leg):
        o.append(f'<text x="{X0}" y="{Y0+m["h"]*S+26+k*15}">{t}</text>')
    o.append('</svg>')
    return '\n'.join(o)


def write_svgs(outdir):
    check()
    for m in MODULES:
        with open(os.path.join(outdir, f'banc_{m["key"]}.svg'), 'w') as fh:
            fh.write(svg(m))


def wiring_table(m):
    """Tableau HTML des liaisons d'un module, pour les étapes du guide."""
    sw = lambda s: (f'<span style="display:inline-block;width:.8em;height:.8em;border:1px solid #c9d2cb;'
                    f'background:{COLORS[s]}"></span> {s} <small>({WIRE[s]})</small>')
    rows = ''.join(f'<tr><td>{sw(s)}</td><td>{a[0]}, {a[1]}</td>'
                   f'<td>{b[0]}, {b[1]}</td><td>{d}</td></tr>' for a, b, s, d in m['wires'])
    rows += ''.join(f'<tr><td>{sw(s)}</td><td>{a[0]}, {a[1]}</td>'
                    f'<td>{b[0]}, {b[1]}</td><td>pont de soudure</td></tr>' for a, b, s in m.get('bridges', []))
    return ('<table><tr><th>signal</th><th>de (col, rang)</th><th>à (col, rang)</th><th>liaison</th></tr>'
            + rows + '</table>')


def button_table(m):
    """Tableau HTML du câblage des boutons de la base."""
    sw = lambda s: (f'<span style="display:inline-block;width:.8em;height:.8em;border:1px solid #c9d2cb;'
                    f'background:{COLORS[s]}"></span>')
    rows = ''.join(f'<tr><td>{b["name"]}</td><td>{sw("contact")} GP{b["sw"][0]} (broche {b["sw"][1]})</td>'
                   f'<td>{sw("LED")} GP{b["led"][0]} (broche {b["led"][1]}) → 330 Ω → patte longue</td>'
                   f'<td>{sw("GND")} broche {b["gnd"]}</td></tr>' for b in m.get('buttons', []))
    return ('<table><tr><th>bouton</th><th>une patte de contact (vert)</th><th>LED (+) (bleu)</th>'
            '<th>GND (noir) : l\'autre patte de contact, en diagonale, et la patte courte de la LED</th></tr>'
            + rows + '</table>')


def placements(m):
    """Liste HTML de où poser chaque pièce."""
    out = []
    for a, b in m.get('sockets', []):
        out.append(f'Barrette femelle 1×20 : colonne {a[0]}, rangées {a[1]} à {b[1]}')
    for res in m.get('resistors', []):
        out.append(f'{res["name"]} : couchée de ({res["a"][0]}, {res["a"][1]}) à ({res["b"][0]}, {res["b"][1]})')
    if 'idc' in m:
        p = m['idc']['pins']
        cs = sorted({v[0] for v in p.values()}); rs = sorted({v[1] for v in p.values()})
        out.append(f'{m["idc"]["name"]} : colonnes {cs[0]} à {cs[-1]}, rangées {rs[0]} à {rs[-1]} ; '
                   f'<strong>J1-1 en ({p[1][0]}, {p[1][1]})</strong>')
    for b in m.get('buttons', []):
        out.append(f'Bouton {b["name"]} : centré sur ({b["at"][0]}, {b["at"][1]}) ; pattes légèrement écartées pour '
                   'entrer au pas de 2,54')
    for h in m['headers']:
        a, b = h['at'][0], h['at'][-1]
        out.append(f'Barrette mâle 1×{len(h["at"])} ({h["name"].lower()}) : de ({a[0]}, {a[1]}) à ({b[0]}, {b[1]}), '
                   f'broche 1 = {h["labels"][0]} en ({a[0]}, {a[1]})')
    return out


if __name__ == '__main__':
    write_svgs(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'figures'))
    print('ok')
