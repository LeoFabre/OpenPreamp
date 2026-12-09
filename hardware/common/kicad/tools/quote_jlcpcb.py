#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Devis groupe JLCPCB des sept cartes, 5 exemplaires chacune, TTC livre en France DDP.

    python3 hardware/common/kicad/tools/quote_jlcpcb.py [--markdown]

Meme methode que DAUGHTERS.md (2026-09-30) : prix PCB lus sur la page de devis JLCPCB (gerbers reels,
France, EUR, 5 pieces), assemblage economique simple face = 8 $ de reglage + 1,5 $ de pochoir +
0,0016 $ par joint + 3 $ par code etendu, composants = prix unitaire JLCPCB x quantite x 5 cartes
x 1,05 d'attrition. Prix unitaires et statut base/etendu releves sur jlcpcb.com le 2026-10-01
(CD4051BM96 et SN65HVD230DR y sont ETENDUS ce jour-la, contrairement au releve du 30/09).
1 $ = 0,86 EUR. Coupons non deduits.
"""
import csv
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[4]
PCBDIR = ROOT / 'hardware/main_module/pcb'
USD_EUR = 0.86
QTY = 5
# code -> (prix unitaire $, etendu ?)
PRICES = {
    'C21379': (0.2577, True), 'C12084': (0.6339, True), 'C17408': (0.0042, False), 'C12891': (0.1732, False),
    'C13585': (0.2655, False), 'C2480': (0.0191, False), 'C2992605': (0.0491, True), 'C17673': (0.0050, False),
    'C52917434': (0.0909, True), 'C17414': (0.0033, False), 'C17621': (0.0047, False), 'C49678': (0.0189, False),
    'C62774': (0.0096, True), 'C17888': (0.0085, False), 'C17634': (0.0047, False), 'C17437': (0.0065, False),
    'C17513': (0.0040, False), 'C17514': (0.0043, False), 'C149504': (0.0059, False), 'C8545': (0.0178, False),
    'C8592': (0.0231, True), 'C14486': (0.0834, True), 'C7955': (0.0660, False), 'C10758': (0.0688, True),
    'C2892439': (0.0616, True), 'C88056': (0.4438, True), 'C127824': (0.1356, True), 'C49318506': (0.2146, True), 'C52895': (0.0623, True), 'C46653': (0.0146, False), 'C86819': (0.0488, True), 'C20826': (0.1720, True), 'C20917': (0.0888, False), 'C81598': (0.0123, False),
}
# carte -> (dimensions, couches, prix PCB EUR pour 5, assemblee chez JLCPCB ?)
# Finitions (2026-10-05) : ENIG sur Moses et VU (pastilles fines des LED WS2812B-2020), LeadFree HASL ailleurs (RoHS).
# Releve page de devis en USD le 2026-10-05, x 0,88 (rapport FR/US mesure sur FX : 3,61 EUR / 4,10 $).
BOARDS = [
    ('ctrl_motherboard_smd_reordered', '182 × 80,5', 4, 34.76, True),   # 39,50 $ LeadFree HASL
    ('moses_band_rgb', '52 × 94,6', 2, 18.66, True),                    # 21,20 $ ENIG
    ('vu_strip_rgb', '94 × 30,5', 2, 18.39, True),                      # 20,90 $ ENIG
    ('input_strip_rgb', '24 × 148', 2, 6.25, False),     # nue depuis le 2026-10-05                     # 7,10 $ LeadFree HASL
    ('fx_returns_rgb', '24 × 68,8', 2, 4.58, False),     # nue depuis le 2026-10-05                     # 5,20 $ LeadFree HASL
    ('eq_block', '51 × 18', 2, 4.58, False),                            # 5,20 $ LeadFree HASL
    ('eq_block_2band', '32,4 × 18', 2, 4.58, False),                    # 5,20 $ LeadFree HASL
]
# Cuisson (bake) des pieces sensibles a l'humidite : JLCPCB l'imposait pour la XL-3210 (MSL 5, constate sur un devis
# le 2026-10-05) ; la WS2812B-2020 qui la remplace est MSL 5a (plus sensible encore). ~8 $ par cuisson de 48 h et
# +2 jours, comptee une fois par commande d'assemblage qui porte la LED.
BAKE = {'C52917434': 8.0}
SHIPPING = 20.19      # DHL Express DDP France, lu sur la page de devis (2026-10-01)


def board(name):
    bom = list(csv.DictReader((PCBDIR / name / 'bom_jlcpcb.csv').open()))
    cpl = list(csv.DictReader((PCBDIR / name / 'cpl_jlcpcb.csv').open()))
    joints = 0
    for r in cpl:
        p = r['Package']
        joints += 16 if 'SOIC-16' in p else 8 if 'SOIC-8' in p else 3 if 'SOT-23' in p else 4 if ('WS2812B' in p or 'CommonMode' in p) else 2
    ext, comp = set(), 0.0
    missing = []
    for r in bom:
        code = r['LCSC Part #']; n = len(r['Designator'].split(','))
        if code not in PRICES: missing.append(code); continue
        price, extended = PRICES[code]
        comp += price * n
        if extended: ext.add(code)
    codes = {r['LCSC Part #'] for r in bom}
    assembly = 8 + 1.5 + 0.0016 * joints * QTY + 3 * len(ext) + sum(v for k, v in BAKE.items() if k in codes)
    return dict(cms=len(cpl), lines=len(bom), ext=len(ext), assembly=assembly, components=comp * QTY * 1.05, missing=missing)


def main():
    rows = []; pcb_total = 0; asm_total = 0; comp_total = 0
    for name, dims, layers, pcb, assembled in BOARDS:
        pcb_total += pcb
        if assembled:
            b = board(name)
            if b['missing']: raise SystemExit('%s : prix inconnu pour %s' % (name, b['missing']))
            asm_total += b['assembly']; comp_total += b['components']
            rows.append((name, dims, layers, pcb, '%.1f $ (%d étendu%s)' % (b['assembly'], b['ext'], 's' if b['ext'] > 1 else ''), '%.1f $' % b['components'], b['cms']))
        else:
            rows.append((name, dims, layers, pcb, '—', '—', 0))
    usd = asm_total + comp_total
    ht = pcb_total + usd * USD_EUR + SHIPPING
    print('| carte (× %d) | PCB | assemblage | composants |' % QTY); print('|---|---|---|---|')
    for name, dims, layers, pcb, a, c, cms in rows:
        print('| %s (%s%s) | %.2f € | %s | %s |' % (name, dims, ', 4 couches' if layers == 4 else '', pcb, a, c))
    print('| **sous-totaux** | **%.2f €** | **%.1f $** | **%.1f $** |' % (pcb_total, asm_total, comp_total))
    print()
    print('| | |'); print('|---|---|')
    print('| PCB | %.2f € |' % pcb_total)
    print('| assemblage + composants | %.1f $ ≈ %.1f € |' % (usd, usd * USD_EUR))
    print('| port DHL Express DDP France | %.2f € |' % SHIPPING)
    print('| **total HT** | **≈ %.0f €** |' % ht)
    print('| TVA 20 %% (collectée à la commande, DDP : rien à payer à la livraison) | ≈ %.0f € |' % (ht * 0.2))
    print('| **total TTC** | **≈ %.0f €** |' % (ht * 1.2))


if __name__ == '__main__':
    main()
