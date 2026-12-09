# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Placement « reordered » de la carte mere CMS (projet ctrl_motherboard_smd_reordered).

Meme schema, memes nets, memes empreintes que l'ancienne ctrl_motherboard_smd (182 x 114,
supprimee du depot le 2026-09-30, dans git) ; SEULE l'implantation change, et le contour avec elle. Consomme par gen_motherboard_smd.py --layout reordered.

Pourquoi (2026-09-29, Leo) : le placement historique groupait les composants par type
(les CI ensemble, les connecteurs ensemble, dans l'ordre de l'ancienne mere) et donnait
2 409 croisements de chevalet en lignes droites ; le routeur n'en sortait pas. Celui-ci
en donne ~780, sur une carte de 182 x 80,5 mm au lieu de 182 x 114.

Principes, par ordre d'importance :
  1. Les 17 connecteurs des filles sur UNE rangee alignee sur le bord bas, dans l'ordre
     de la facade : Input A-D, Returns A/B, EQ 31-50 -> 8k-16k, Moses 1 / Master / Moses 2 /
     Moses 3 / Booth / Moses 4. L'entrelacement JST/IDC de l'ancienne mere n'etait pas un
     miroir de la facade (les EQ y sont sous les Moses), c'etait un heritage.
  2. Une rangee unique de CD4051 juste au-dessus, chaque mux au barycentre des connecteurs
     qu'il sert (ordre de scan conserve). Rot 180 : SEL 9/10/11 en haut a gauche, entrees
     en bas des deux flancs, VDD en bas a gauche. Le 100n est dans le trou a droite du
     boitier, cote bas, pour laisser un couloir vertical entre deux mux.
  3. RGB-3 (2026-09-30) : plus de PCA9685 ni de TCA9548, les VU et les temoins de statut
     sont des chaines WS2812B. Les six 100 R serie (R601-R606) sont ENTRE le Pico et leur
     connecteur VU, dans le flux : une rangee a y 93,5 (sous C3, au-dessus des mux),
     chacune centree sur son IDC J10-J15, verticale, la ligne descend tout droit sur la
     broche 7. Les 18 resistances de statut et la colonne de 3 au-dessus de J20-J25 ont
     disparu, comme la seconde rangee U201/U202 (seul U109 y reste).
  4. Le Pico couche en haut a droite, USB au bord droit (rot 270 : la rangee 21-40 -- toggles,
     Booth, MUX2/ADC0, POWER_GOOD -- regarde la carte ; la rangee 1-20 sort par-dessous le
     module, entre les deux rangees de pastilles). Ses charges principales sont dessous.
  5. Discipline de couches du routeur : F.Cu horizontal, B.Cu vertical. Les bandes
     horizontales sont le couloir sous la rangee des mux (y 106,2..113,4), la bande A entre
     la seconde rangee et les mux (y ~87,7..95,8) et le bandeau haut (y 61..77) pour les
     lignes du Pico qui partent vers l'ouest. La colonne x 165..190 au-dessus du bus VU est
     laissee vide pour les descentes.
  6. J1 (5 V) reste au bord gauche, cote +3V3 de la coupe In2 : la zone +5V d'In2 remonte
     par une bande le long du bord gauche jusqu'a J1. C1/C2 vont sur le plan +5V a droite de J13.
  7. CEM (2026-09-30) : J1 ne tombe plus sur le plan, l'entree passe par F1 (fusible
     rearmable) puis D2 (TVS) puis R608 0 R // L1 (DNP) avant de rejoindre +5V. Ces pieces
     vivent dans une POCHE du plan +5V a droite de J1 (x < POCKET_X, y POCKET_N..POCKET_S),
     reliee a la bande du bord gauche ; +5V_IN et +5V_F sont deux pistes larges (1,5 mm)
     posees par tracks() en F.Cu, et C4 (1000 uF radial, traversant) ancre +5V dans la
     poche au plus pres. Un 1 nF (C111-C119) est pose au-dessus de la broche 3 (sortie
     commune) de chaque CD4051, dans le meme trou que le 100 n, cote haut ; C120 sous la
     broche 32 du Pico (POT_BOOTH). J3 est l'IDC 2x5 hote de la carte port CAN, dans le
     bandeau haut a la place des deux JST ; R306/R307 (pull-ups I2C) descendent sous J2.

Coordonnees en mm, repere KiCad (y vers le bas). ref -> (x, y, rotation).
Rotations des CI choisies par recherche locale sur le nombre de croisements du chevalet.
"""

# ── contour et zones ──────────────────────────────────────────────────────────
X0, X1 = 63.81, 245.81
Y0, Y1 = 62.39, 142.89          # 182,0 x 80,5 mm, coins r 5 comme l'original
CORNER_R = 5.0
BOT = 142.4                     # courtyard bas des connecteurs (bord - 0,49)

CUT_N, CUT_S = 108.4, 109.4     # coupe In2 : +3V3 au nord, +5V au sud (1 mm d'isolation)
STRIP_X = 73.5                  # bande +5V le long du bord gauche, de J1 a la coupe
STRIP_Y = 68.0                  # haut de la bande (haut des pastilles de J1 - marge)
POCKET_X, POCKET_N, POCKET_S = 96.0, 75.0, 94.6   # poche +5V de l'entree protegee (principe 7)
POWER_TRACK = 1.5               # largeur des pistes +5V_IN / +5V_F / +5V de l'entree (mm)
ZONE_INSET = 0.25               # retrait des zones par rapport au contour

ROW = 101.0                     # centre de la rangee des mux (courtyard 95,8..106,2)
ROW2 = 82.5                     # centre de la seconde rangee
TOP = 66.0                      # centre des JST J2-J4 du bandeau haut

def _mux(x): return (x, ROW, 180)
def _cap(x): return (x + 4.9, ROW + 3.3, 90)


def placement():
    p = {}
    # ── connecteurs des filles, bord bas, ordre facade ─────────────────────
    # J20 part a 70,5 pour que sa serigraphie sorte du conge du coin (r 5). Pas 10,8 : le
    # contour serigraphie de l'IDC 2x6 fait 10,51 de large, plus large que son courtyard.
    for k in range(6):                                   # IDC 2x6
        p[f'J{20 + k}'] = (70.5 + 10.8 * k, BOT - 18.3, 0)
    for k in range(5):                                   # JST 1x5 debout (rot 270 : pots en haut), pas 7,15
        p[f'J{26 + k}'] = (135.1 + 7.15 * k, BOT - 12.95, 270)
    for k, ref in enumerate(('J10', 'J14', 'J11', 'J12', 'J15', 'J13')):   # IDC 2x8, +1,5 mm sur l'ancienne mere
        p[ref] = (170.81 + 12 * k, BOT - 23.38, 0)
    # ── fixations ────────────────────────────────────────────────────────
    p.update({'H1': (67.6, 66.1, 0), 'H3': (67.6, 90.5, 0), 'H2': (241.3, 106.5, 0), 'H4': (240.6, 137.01, 0)})
    # ── Pico couche, USB bord droit ───────────────────────────────────────
    p['U1'] = (242.0, 65.5, 270)
    # ── prises externes ──────────────────────────────────────────────────
    # Port CAN integre (2026-10-01) : J3 CAN IN et J4 CAN OUT = JST XH 1x5 (fils vers les XLR5 de
    # panneau), dans le bandeau haut a la place de l'IDC ; J2 (Bela I2C) recule a x 76.
    p.update({'J1': (69.5, 76.5, -90), 'J2': (76.0, TOP, 0), 'J3': (89.5, TOP, 0), 'J4': (106.0, TOP, 0)})
    # Bloc du port CAN sous le bandeau, a droite de U109 : trois rangees, x 132..174, y 79,5 / 85 / 90.
    # F301 (fusible 2 A du +5V exporte) vit dans la POCHE +5V, sur le plan, avec deux vias en plus (vias()) : le
    # 2 A ne traverse pas le bloc en 0,2 mm (audit du 2026-10-01 : le --complete avait raccorde tout le +5V du
    # bloc par une piste de 0,2 mm de 32 mm). D302 (TVS du +5V_OUT) va pres de J3/J4, ses consommateurs.
    # 12 V du cable (RD-65A, 2026-10-01) : J5 bornier dans le bandeau haut a droite du transceiver, F301 2920 et
    # D302 SMAJ15A a sa droite, C306 sous F301 ; +12V_OUT part en 1,2 mm vers J4.4 / J3.4.
    p.update({'J5': (140.0, 69.0, 180), 'F301': (148.5, 67.0, 0), 'D302': (156.0, 67.5, -90), 'C306': (147.0, 72.3, 0)})
    p.update({'L301': (135.5, 79.5, 0), 'D301': (141.5, 79.5, 0), 'U303': (149.0, 79.8, 0),
              'Q301': (134.5, 85.0, 0), 'Q302': (139.0, 85.0, 0), 'Q303': (143.5, 85.0, 0), 'Q304': (148.0, 85.0, 0),
              'R308': (151.5, 85.0, 90), 'R309': (154.5, 85.0, 90), 'R320': (157.5, 85.0, 90), 'R321': (160.5, 85.0, 90),
              'C305': (163.5, 85.0, 90), 'R310': (166.5, 85.0, 90), 'R311': (169.5, 85.0, 90), 'D306': (172.4, 85.0, 90),
              'R312': (133.6, 90.0, 90), 'R313': (136.6, 90.0, 90), 'R314': (139.6, 90.0, 90), 'R315': (142.6, 90.0, 90),
              'R316': (145.6, 90.0, 90), 'R317': (148.6, 90.0, 90), 'R318': (151.6, 90.0, 90), 'R319': (154.6, 90.0, 90),
              'C303': (157.6, 90.0, 90), 'C304': (160.6, 90.0, 90), 'D303': (163.6, 90.0, 90), 'D304': (166.4, 90.0, 90), 'D305': (169.2, 90.0, 90)})
    # ── entree 5 V protegee, dans la poche du plan +5V (principe 7) ──────────
    # F1 (2920) a droite de J1 ; bus +5V_F horizontal a la hauteur de F1.2, de F1.2 a R608.1, D2 et L1 y
    # sont suspendus (broche 1 en haut) ; R608 et L1 empiles, meme x ; C4 sous J1.
    p.update({'F1': (80.5, 74.6, 0), 'D2': (84.8, 81.3, -90), 'R608': (91.5, 76.5, 0),
              'L1': (91.5, 82.5, 0), 'C4': (83.0, 90.2, 180)})   # C4 : broche + a droite, vers L1/R608 ; F1 en 2920 (5 A)
    # ── seconde rangee : U109 seul depuis RGB-3 ───────────────────────────
    p.update({'U109': (126.0, ROW2, 180), 'C109': (131.5, 88.3, 90)})
    # ── CAN dans le bandeau haut, a droite de J4 ──────────────────────────
    p.update({'U302': (123.0, 67.0, 270), 'C302': (128.5, 65.5, 90), 'R305': (128.5, 70.0, 90),
              'R301': (119.5, 73.8, 0), 'R302': (124.0, 73.8, 0), 'R306': (110.5, 73.8, 0), 'R307': (115.0, 73.8, 0)})   # sous J3, hors poche
    # ── rangee des mux ───────────────────────────────────────────────────
    for r, x in (('U101', 76.0), ('U102', 87.0), ('U103', 100.0), ('U104', 113.0),
                 ('U105', 142.0), ('U106', 160.0), ('U107', 199.0), ('U108', 222.0)):
        p[r] = _mux(x); p['C' + r[1:]] = _cap(x)
    # ── 1 nF de sortie de mux (CEM) : meme colonne que le 100 n, cote haut, broche 1 vers la broche 3 ──
    for k in range(8):
        x = p[f'U{101 + k}'][0]; p[f'C{111 + k}'] = (x + 4.9, ROW - 1.9, 90)
    p['C119'] = (126.0 + 4.9, ROW2 - 1.9, 90)
    p['C120'] = (221.68, 88.0, 0)            # POT_BOOTH, sous la broche 32 du Pico (courtyard du module : 85,97)
    # ── 100 R serie des six lignes WS2812B : une par IDC VU, centree dessus, verticale ──
    for k, ref in enumerate(('J10', 'J11', 'J12', 'J13', 'J14', 'J15')):
        p[f'R60{k + 1}'] = (p[ref][0] + 1.27, 93.5, 90)
    # ── VSYS / pont SENSE_5V : colonne droite sous le Pico ; C1/C2 sur le plan +5V a droite de J13
    p.update({'D1': (240.5, 89.0, 0), 'C3': (233.0, 89.0, 0),
              'R501': (229.5, 92.5, 90), 'R502': (229.5, 96.5, 90), 'C502': (229.5, 100.5, 90),   # x 229,5 : entre C118 (U108, x 226,9) et R604 (x 232,1)
              'C1': (241.0, 116.0, 90), 'C2': (241.0, 126.0, 90)})
    return p


# ── serigraphie : quelle fille derriere chaque connecteur ────────────────────
# (texte, x, y, taille) ; les etiquettes des IDC sont juste au-dessus du courtyard,
# celles des JST debout juste au-dessus, celles des prises externes en dessous.
# Les etiquettes portent la reference : le champ Reference des connecteurs est masque
# (HIDDEN_REFS), sinon il se superpose a l'etiquette ou au voisin.
HIDDEN_REFS = tuple(f'J{i}' for i in (1, 2, 3, 4, 5, *range(10, 16), *range(20, 31))) + ('H1', 'H2', 'H3', 'H4')   # H1 : le champ sort du conge
TEXT_SIZE, TEXT_THICKNESS = 0.8, 0.15      # minima des regles du projet

def labels():
    p = placement()
    out = []
    for ref, txt in (('J20', 'INPUT A'), ('J21', 'INPUT B'), ('J22', 'INPUT C'), ('J23', 'INPUT D'),
                     ('J24', 'FX A'), ('J25', 'FX B')):
        x, y, _ = p[ref]; out.append((f'{ref} {txt}', x + 1.27, y - 6.3, TEXT_SIZE))
    for ref, txt in (('J26', 'EQ 31-50'), ('J27', 'EQ 63-125'), ('J28', 'EQ 250-1k'), ('J29', 'EQ 2k-4k'), ('J30', 'EQ 8k-16k')):
        x, y, _ = p[ref]; out.append((ref, x - 0.5, y - 5.3, TEXT_SIZE)); out.append((txt, x - 0.5, y - 4.0, TEXT_SIZE))
    for ref, txt in (('J10', 'MOSES 1'), ('J14', 'VU MASTER'), ('J11', 'MOSES 2'), ('J12', 'MOSES 3'),
                     ('J15', 'VU BOOTH'), ('J13', 'MOSES 4')):
        x, y, _ = p[ref]; out.append((f'{ref} {txt}', x + 1.27, y - 6.3, TEXT_SIZE))
    out.append(('J1 5V IN', p['J1'][0], p['J1'][1] + 8.8, TEXT_SIZE))
    for ref, txt in (('J2', 'BELA I2C'), ('J3', 'CAN IN'), ('J4', 'CAN OUT')):
        x, y, _ = p[ref]; out.append((f'{ref} {txt}', x + 3.75, y + 5.0, TEXT_SIZE))
    out.append(('J5 12V IN', p['J5'][0] - 2.5, p['J5'][1] + 7.0, TEXT_SIZE))
    out.append(('U1 PICO / USB >', 183.0, 64.8, TEXT_SIZE))
    out.append(('NEXUS / CTRL CMS RGB-3 / 4L', 115.0, 91.5, 1.0))   # le bloc CAN occupe x 132..174
    return out


def zones():
    """(net, layer, polygone) ; In1 = GND partout, In2 = +3V3 au nord, +5V au sud + bande J1."""
    xi0, xi1, yi0, yi1 = X0 + ZONE_INSET, X1 - ZONE_INSET, Y0 + ZONE_INSET, Y1 - ZONE_INSET
    gnd = [(xi0, yi0), (xi1, yi0), (xi1, yi1), (xi0, yi1)]
    v33 = [(xi0, yi0), (xi1, yi0), (xi1, CUT_N), (STRIP_X + 1.0, CUT_N), (STRIP_X + 1.0, POCKET_S + 1.0),
           (POCKET_X + 1.0, POCKET_S + 1.0), (POCKET_X + 1.0, POCKET_N - 1.0), (STRIP_X + 1.0, POCKET_N - 1.0),
           (STRIP_X + 1.0, STRIP_Y - 1.0), (xi0, STRIP_Y - 1.0)]
    v5 = [(xi0, STRIP_Y), (STRIP_X, STRIP_Y), (STRIP_X, POCKET_N), (POCKET_X, POCKET_N), (POCKET_X, POCKET_S),
          (STRIP_X, POCKET_S), (STRIP_X, CUT_S), (xi1, CUT_S), (xi1, yi1), (xi0, yi1)]
    return [('GND', 'In1.Cu', gnd), ('+3V3', 'In2.Cu', v33), ('+5V', 'In2.Cu', v5)]


def tracks(pad):
    """Pistes de l'entree 5 V, F.Cu, largeur POWER_TRACK ; pad[(ref, num)] = (x, y).
    (net, [(x, y), ...]) : J1.1 -> F1.1 (+5V_IN) ; bus +5V_F de F1.2 a R608.1 avec les
    descentes vers D2.1 et L1.1 ; +5V de R608.2 et L1.2 a l'ancre C4.1 par y 87,5."""
    j1, f1a, f1b = pad['J1', '1'], pad['F1', '1'], pad['F1', '2']
    d2, r1, r2, l1, l2, c4 = pad['D2', '1'], pad['R608', '1'], pad['R608', '2'], pad['L1', '1'], pad['L1', '2'], pad['C4', '1']
    y = f1b[1]
    return [('+5V_IN', [j1, (f1a[0], j1[1]), f1a]),
            ('+5V_F', [f1b, (r1[0], y), r1]), ('+5V_F', [(d2[0], y), d2]), ('+5V_F', [(l1[0], y), l1]),
            ('+5V', [r2, (l2[0], y), l2]), ('+5V', [l2, (l2[0], 88.0), (c4[0] + 2.0, 88.0), c4])]


def vias(pad):
    """Vias +5V supplementaires sur la piste de retour vers la poche (courant des VU)."""
    return [('+5V', x, 88.0) for x in (86.5, 89.0, 91.5)]


def plane_ok(net, x, y):
    """Meme regle que zones(), pour la couture d'alimentation."""
    if net == 'GND':
        return True
    if net == '+3V3':
        return y < CUT_N and not (x < STRIP_X + 1.0 and y > STRIP_Y - 1.0) and not (x < POCKET_X + 1.0 and POCKET_N - 1.0 < y < POCKET_S + 1.0)
    if net == '+5V':
        return y > CUT_S or (x < STRIP_X and y > STRIP_Y) or (x < POCKET_X and POCKET_N < y < POCKET_S)
    return False
