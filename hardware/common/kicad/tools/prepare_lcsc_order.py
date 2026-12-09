#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Liste de commande LCSC des composants CMS de N preamplis, pour un montage A LA MAIN (pochoir + plaque).

    python3 hardware/common/kicad/tools/prepare_lcsc_order.py [N]        (N = 1 par defaut)

Additionne les bom_jlcpcb.csv des cartes (memes codes LCSC que pour l'assemblage JLCPCB) multipliees par le
nombre de cartes d'un instrument, ajoute une marge de casse, et ecrit
hardware/main_module/pcb/achats_lcsc_cms_<N>preampli.csv (Quantity, LCSC Part Number, Comment, Designators),
le format qu'accepte l'outil BOM de LCSC. LCSC arrondit chaque ligne a son minimum de vente (souvent 100 pour
les 0805 a quelques centimes) : c'est normal, et le cout reste negligeable.

Input et FX n'ont qu'une piece CMS (la LED D1, soudee a l'air chaud) : leur BOM ne contient qu'elle.
Prix indicatifs : table PRICES de quote_jlcpcb.py (catalogue JLCPCB/LCSC du 1er au 5 octobre 2026).
"""
import csv
import math
import os
import sys
from collections import OrderedDict

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from quote_jlcpcb import PRICES, PCBDIR          # noqa: E402

# cartes CMS d'un instrument
PER_INSTRUMENT = OrderedDict([
    ('ctrl_motherboard_smd_reordered', 1),
    ('moses_band_rgb', 4),
    ('vu_strip_rgb', 2),
    ('input_strip_rgb', 4),
    ('fx_returns_rgb', 2),
])


def margin(code, qty, comment):
    """Casse et pertes au montage a la main : 10 % sur les LED (au moins 10), 10 % (au moins 5) sur le passif
    a quelques centimes, une piece de plus sur le reste (CI, protections, selfs)."""
    if 'LED' in comment or 'WS2812' in comment:
        return max(10, math.ceil(qty * 0.10))
    if any(k in comment for k in ('0805', '1206', '0R')) or qty >= 20:
        return max(5, math.ceil(qty * 0.10))
    return 1


def main():
    n = int(sys.argv[1]) if len(sys.argv) > 1 else 1
    lines = OrderedDict()
    for board, per in PER_INSTRUMENT.items():
        for r in csv.DictReader(open(os.path.join(PCBDIR, board, 'bom_jlcpcb.csv'))):
            refs = [d.strip() for d in r['Designator'].split(',')]
            code = r['LCSC Part #']
            e = lines.setdefault(code, {'comment': r['Comment'], 'qty': 0, 'des': []})
            e['qty'] += len(refs) * per * n
            e['des'].append('%s x%d : %s' % (board, per * n, ','.join(refs)))
    out = os.path.join(PCBDIR, 'achats_lcsc_cms_%dpreampli.csv' % n)
    total = 0.0
    with open(out, 'w', newline='') as fh:
        w = csv.writer(fh)
        w.writerow(['Quantity', 'LCSC Part Number', 'Comment', 'Designators'])
        for code, e in sorted(lines.items(), key=lambda kv: -kv[1]['qty']):
            q = e['qty'] + margin(code, e['qty'], e['comment'])
            w.writerow([q, code, e['comment'], ' | '.join(e['des'])])
            price = PRICES.get(code, (0, False))[0]
            total += q * price
            print('%5d  %-10s %-60s %6.2f $' % (q, code, e['comment'][:60], q * price))
    print('-> %s : %d lignes, ~%.0f $ de composants (prix unitaires JLCPCB, avant minimums de vente LCSC)'
          % (out, len(lines), total))


if __name__ == '__main__':
    main()
