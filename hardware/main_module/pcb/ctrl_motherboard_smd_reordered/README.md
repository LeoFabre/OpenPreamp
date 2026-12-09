# Carte mère CMS RGB-3 — implantation « reordered » (182 × 80,5 mm), routée

Révision RGB-3 (30 septembre 2026, spec `docs/superpowers/specs/2026-09-30-adressable-vu-status-leds-design.md`) :
les six VU et les six témoins de statut sont des chaînes WS2812B. La mère n'a plus de bus I²C d'affichage :
**six lignes de données du Pico à travers 100 Ω, une chaîne de statut, un pont de mesure du +5V.**
Contrat firmware : [FIRMWARE_LED_CHAINS.md](../FIRMWARE_LED_CHAINS.md), [`led_chains.json`](../led_chains.json).

## Révision CEM (1er octobre 2026) — entrée 5 V protégée, 1 nF aux mux, IDC port CAN

Spec `docs/superpowers/specs/2026-09-30-cem-pots-can-port-design.md` (§1–§3). Même contour, mêmes connecteurs de
filles, même ordre de scan ; ce qui change :

- **Entrée 5 V** : J1 → F1 fusible réarmable **5 A de maintien / 10 A** (2920L500/16V, C49318506 ; la relecture du
  1er octobre a écarté le 3 A du spec : le budget 5 V est 5,2 A avec les modules enfants alimentés par le port CAN,
  et un PTC « peut » déclencher entre maintien et déclenchement) → D2 TVS SMAJ5.0A (C10758, pastille 1 = bande =
  cathode sur le rail) → R608 0 Ω 1206 (C17888) en parallèle de L1 10 µH SRN8040 **non montée** (DNP, hors BOM/CPL) →
  `+5V`. C4 1000 µF / 10 V radial D10 P5 (traversant, soudé à la main) ancre `+5V` au plus près. Les pièces vivent dans
  une **poche du plan +5V** à droite de J1 (`POCKET_*` dans `motherboard_layout_reordered.py`, x < 96, y 75–94,6),
  reliée à la bande du bord gauche ; `+5V_IN` / `+5V_F` / `+5V` en pistes 1,5 mm posées par `tracks()`, trois vias
  +5V en plus. J1 ne tombe donc plus directement sur le plan.
- **1 nF X7R « base » (CL21B102KBCNNNC, C46653 ; le C0G était un code étendu)** C111–C118 au-dessus de la broche 3 (sortie commune) de chaque CD4051, C119 sur U109
  (POT_ADC0), C120 sous la broche 32 du Pico (POT_BOOTH) : réservoir d'échantillonnage de l'ADC, τ = 3,5 µs.
- **Port CAN façon DMX intégré** (feuille `can_port`, fonction `can_port_block()` du générateur — le bloc à recopier dans
  la mère de chaque module enfant ; décision KISS du 1er octobre, la carte séparée `can_port` a été retirée) :
  **J3 = CAN IN** et **J4 = CAN OUT**, JST XH 1×5 câblés sur des XLR5 de panneau à souder (Neutrik NC5FD-L-1 femelle,
  NC5MD-L-1 mâle), brochage 1 GND, 2 CAN_L, 3 CAN_H, 4 **+12V_OUT**, 5 PRESENCE. U302 → L301 self de mode commun ACT45B
  (enroulements 1-4 / 2-3) → bus des XLR, D301 NUP2105L. **Le câble porte du 12 V** (bloc externe Mean Well
  GST60A12-P1J, 12 V 60 W, par l'embase jack du boîtier ; il alimente aussi le SD-50A-5 qui
  fait le 5 V de J1) : J5 bornier 12 V → F301 2,5 A / 5 A (2920, 16 V) → +12V_OUT en 1,2 mm, D302 SMAJ15A en aval, C306 10 µF ;
  chaque module enfant prend son 5 V par un buck local. Présence par
  LM393 U303 (IN 10 k à +3V3 sur +A contre 2,5 V, OUT 10 k à GND sur −B contre 0,8 V, 1 k série, 2 × 1N4148W, 1 nF) ;
  sortie haute = port vide = 120 Ω enclenché par **BSS138** (Q301/Q302, ≈ 13 pF ouvert : une chaîne de 10 en met 20 sur
  le bus, l'AO3400A en aurait fait 3 nF), grille tirée à +5V sans pull-down ; Q303/Q304
  inversent vers `TERM_IN/TERM_OUT` (GP12/GP13, pull-ups R301/R302) : **bas = port vide = terminé**. `TERM_EN` (GP14)
  NC, Q301/R303/R304 d'origine supprimés. Le bloc occupe x 132–174, y 77–92 (trois rangées), J3/J4 le bandeau haut.
  Voir [FIRMWARE_LED_CHAINS.md](../FIRMWARE_LED_CHAINS.md).
- **H1–H4 à pastille GND** (`nexus:MountingHole_3.2mm_M3_Pad5.0`, pastille 5,0 mm : la 5,6 de DIN965 et la couronne
  de vias violaient l'isolation au contour dans le congé r 5 de H1) : liaison châssis par les vis.
- Déplacements : colonne SENSE_5V (R501/R502/C502) à x 229,5 (C118 occupe 227), C120 à y 88, R306/R307 sous J2.

Routage refait de zéro (`route_motherboard.py`, 220 liaisons, 0 échec, 720 s ; `--complete` 25 liaisons
d'alimentation, dont les +5V du bloc CAN hors plan). **Audit des pistes du 1er octobre** (rendus cuivre par couche +
`twin_vias.py`/statistiques) et ce qu'il a changé : le routeur connaît maintenant une largeur par net (`NET_WIDTH`,
`+5V_OUT` en 0,8 mm), des nets prioritaires routés d'abord avec un via quatre fois plus cher (`FIRST` : `+5V_OUT` et la
paire CAN, pour rester au recto) et des nets pré-câblés qu'il ne double plus (`PRE_WIRED` : `+5V_IN`, `+5V_F`) ; F301
(fusible 2 A du +5V exporté) est dans la poche +5V avec deux vias dédiés et D302 à côté de J3/J4 — le `--complete`
raccordait tout le +5V du bloc CAN, export compris, par une seule piste de 0,2 mm de 32 mm ; les deux vias de `+5V_OUT`
sont en 0,8 / 0,45 (pas de place pour les doubler). Le 12 V du câble (J5 → F301 → +12V_OUT) est routé en 1,2 mm, ses six vias en 0,8 / 0,45 ; `strip_grid` garde désormais la
marge au bord pour la largeur réelle d'un net large (une piste 1,2 mm passait à 0,4 mm du contour). Mesuré après : B.Cu ne porte que 17 % du cuivre routé, aucun cuivre à
moins de 0,5 mm du bord, aucun segment sur les couches internes, plan +3V3 d'un seul tenant. ; `strip_grid` interdit désormais un via à moins de marge + rayon du bord (deux vias CAN_RX étaient
à 0,3 mm du contour) ; `cleanup_tracks.py` rabat les décrochements de 0,1 mm ; `chamfer_at.py` pour le dernier coin
droit (POT_BOOTH). **DRC : 4 `starved_thermal`** (pastilles traversantes des IDC, même classe qu'en RGB-3), 0 non-connecté, parité 0,
ERC 0 ; `check_motherboard_smd.py` (111 composants, 145 nets, 17 interfaces, bloc CAN et 12 V contrôlés broche par broche) PASS,
`--schematic-only` pour l'étape schéma ; `check_fab_ready` : 0 coin à 90°. BOM JLCPCB : 82 CMS, 26 lignes,
**8 codes étendus** (CD4051BM96 et SN65HVD230DR relevés étendus le 1er octobre, SMAJ5.0A, fusibles 2920 et 1812,
100 µF, ACT45B, NUP2105L ; aucun n'a d'équivalent « base »). Devis groupé des sept cartes : [DAUGHTERS.md](../DAUGHTERS.md).

## Ce qui change (RGB-2 → RGB-3)

- **Supprimés** : U401 TCA9548A + R401/R402/C401, U402 74LVC1G125 + R403/C402, U501 TPS3808 + R503/R504/C501,
  U502 TPS22919 + C503/C504/R505, U201/U202 PCA9685 + C201/C202, R201–R218 (330 Ω), R404. Nets supprimés :
  RGB_SDA/SCL, VUn_SDA/SCL, VU_SDB(_CMD), +3V3_DISPLAY, DISPLAY_*, STATUS_OE_N, *_STATUS_*.
  Les feuilles `rgb_bus` et `status_pwm` n'existent plus (7 feuilles au lieu de 9).
- **Ajoutés** : R601–R606, 100 Ω 0805 (C17408) en série sur `VU0_DATA`…`VU5_DATA` → `VU0_DIN`…`VU5_DIN`,
  une par IDC VU, centrées dessus à y 93,5 (dans le flux Pico → connecteur). Pico : GP2/GP3/GP4/GP5
  (broches 4–7) → Moses 1–4 (J10–J13), GP9 (12) → Master (J14), GP15 (20) → Booth (J15), GP28/ADC2 (34)
  = `SENSE_5V` (R501 100 k / R502 10 k / C502 1 nF, conservés). 41 CMS, 13 lignes de BOM,
  **2 codes étendus** (électrolytiques C2992605, 1 nF NP0 C62774) au lieu de 9 : CD4051BM96 et SN65HVD230DR
  sont passés en bibliothèque de base chez JLCPCB (recherche du 30 septembre, à reconfirmer au panier).
- **Nappes** : J10–J15 broche 5 = **+3V3 permanent** (référence des pots, c'était +3V3_DISPLAY séquencé),
  7 = DIN, 8 = DOUT (seule J15.8 sert : `STATUS_DIN`), 9 = GND ; J14/J15 13–15 = GND. J20–J25 : DIN / DOUT /
  GND en 10/11/12 (Input, 6 pots) et 7/8/9 (FX, 3 pots), chaînés J15.8 → J20 → J21 → J22 → J23 → J24 → J25 → NC.
  `connector_map.csv`, `gpio_map.csv`, `pot_scan_map.csv` (ordre de scan des 64 pots inchangé).

## Routage (2026-09-30, RGB-3)

**`ctrl_motherboard_smd_reordered.kicad_pcb` : 169 liaisons de signal sur 169, 19 liaisons d'alimentation hors
plan (le +3V3 des 17 connecteurs de filles et de U101.16 en chaîne, raccroché au plan par un via ; deux résidus
+5V), 0 non connecté, parité 0, ERC 0.** Restent **5 `starved_thermal`** (pastilles J10.2, J12.1, J13.1, J14.1,
J15.3 cernées par les vias d'escape, reliées au plan par moins de rayons que la règle), sans effet électrique,
comme les 6 de RGB-2. `check_fab_ready` : CMS recto seul, plan In1 99 %, 0 coin à 90°, 0 coin plus vif que 45°,
trous H1–H4 hors BOM (symbole et empreinte), fiduciaires FID1–FID3 (FID2 déplacée en (166,7 ; 76,2), elle tombait
sur DETECT_R), 44/70 repères visibles (`show_refs.py --skip FID`).

Chaîne (Python de KiCad, `caffeinate -i`) :

```sh
R=hardware/common/kicad/tools/route_motherboard.py
B=hardware/main_module/pcb/ctrl_motherboard_smd_reordered/ctrl_motherboard_smd_reordered
python3 hardware/common/kicad/tools/gen_motherboard_smd.py --schematic
$KPY hardware/common/kicad/tools/gen_motherboard_smd.py --pcb ; mv $B.kicad_pcb $B.base.kicad_pcb
$KPY hardware/common/kicad/tools/stitch_power_motherboard.py $B.base.kicad_pcb --layout reordered   # 71 vias
$KPY $R --in $B.base.kicad_pcb --out $B.r1.kicad_pcb --via-cost 200            # 168/169 + rip-up cible : 169/169, 9 min
$KPY $R --in $B.base.kicad_pcb --complete $B.r1.kicad_pcb --out $B.r2.kicad_pcb --via-cost 200   # +3V3 / +5V hors plan
cp $B.r2.kicad_pcb $B.kicad_pcb
$KPY hardware/common/kicad/tools/fix_corners.py ctrl_motherboard_smd_reordered ; $KPY hardware/common/kicad/tools/trim_antennas.py --par-drc $B.kicad_pcb
$KPY hardware/common/kicad/tools/copy_footprints.py <RGB-2>.kicad_pcb $B.kicad_pcb FID1 FID2 FID3
$KPY hardware/common/kicad/tools/show_refs.py --skip FID $B.kicad_pcb
$KCLI pcb drc --refill-zones --save-board --schematic-parity --severity-error --severity-warning --format json -o review/drc.json $B.kicad_pcb
python3 hardware/common/kicad/tools/check_mother_led_lines.py ; (cd hardware/common/kicad/tools && python3 check_motherboard_smd.py)
python3 hardware/common/kicad/tools/check_led_chains.py ; $KPY hardware/common/kicad/tools/check_fab_ready.py ctrl_motherboard_smd_reordered
$KPY hardware/common/kicad/tools/export_jlcpcb.py ctrl_motherboard_smd_reordered ; $KPY hardware/common/kicad/tools/export_fab.py ctrl_motherboard_smd_reordered
```

Deux retouches locales après `--complete`, les mêmes qu'en RGB-2 : le résidu +5V de D1 poussé à x 243,6 pour
dégager le trou de H2, le cartouche déplacé hors du champ référence de U1.

Ce que ce routage a appris au routeur : `--complete` raccroche un rail hors plan **par un via posé n'importe où
dans la région du plan** (`hook_to_plane`, cible = toute cellule à 1 mm dans `plane_ok`) avant d'essayer une
pastille couverte — le +3V3 échouait par pastille, C101.1 étant enfermée derrière U101 ; `restore_escapes`
est définie avant le mode `--complete` qui l'appelle (NameError sinon).

## Contrôles

`check_mother_led_lines.py` (lignes, chaîne, SENSE_5V, +3V3 des nappes, anciens composants absents),
`check_motherboard_smd.py` (parité schéma/PCB, tables de broches Pico / D1 / pont / R60x, les 17 interfaces
filles par renommage des nets de leur J1, ERC), `check_led_chains.py` (longueurs 36/36/36/36/37/43 et
`led_chains.json`), `check_fab_ready.py`. Tous PASS le 30 septembre 2026.

## Fabrication

[`bom_jlcpcb.csv`](bom_jlcpcb.csv) et [`cpl_jlcpcb.csv`](cpl_jlcpcb.csv) (`export_jlcpcb.py`, rotations :
SOIC −90°, SOT-23 +180°, vérifiées contre EasyEDA en RGB-2), gerbers 4 couches `gerbers/`
(`export_fab.py`). Pico, connecteurs et bornier soudés à la main.

## Devis JLCPCB RGB-3, 5 cartes, assemblage économique, port France DDP (2026-09-30)

| | JLCPCB |
|---|---|
| PCB 5 pcs (182 × 80,5, 4 couches) | 30,03 € |
| Assemblage simple face économique (41 CMS, 215 joints, 2 étendus : électrolytiques, 1 nF NP0) | ≈ 17,2 $ (8 + 1,5 + joints × 5 × 0,0016 + 3 par code étendu) |
| Composants (prix JLCPCB unitaires, + 5 % d'attrition) | ≈ 19,0 $ |
| Port DHL Express DDP France (une fois pour toute la commande) | 20,19 € |

Part d'une commande groupée des sept cartes : voir [DAUGHTERS.md](../DAUGHTERS.md) pour le total TTC.

## Historique RGB-2 — ne décrit plus la carte

Les sections ci-dessous datent de la révision RGB-2 (bus I²C, PCA9685, séquenceur +3V3_DISPLAY), routée
241/241 et chiffrée le 30 septembre 2026, jamais fabriquée. Elles restent pour l'implantation, la méthode et
les mesures ; les composants, nets et chiffres de routage qu'elles citent ne sont plus ceux de la carte.

### Carte mère CMS / RGB — implantation « reordered » (182 × 80,5 mm)

Même schéma, mêmes nets, mêmes empreintes que l'ancienne `ctrl_motherboard_smd` (182 × 114, supprimée du dépôt le
2026-09-30, récupérable dans git) : **seule l'implantation change, et le contour avec elle.** Généré par
`gen_motherboard_smd.py --layout reordered`, placement dans
`hardware/common/kicad/tools/motherboard_layout_reordered.py` (le pourquoi de chaque choix y est
commenté). **`ctrl_motherboard_smd_reordered.kicad_pcb` est la carte routée et finie.** La `.base.kicad_pcb` (sortie du
générateur avec l'alimentation cousue, point de départ du routeur) n'est plus versionnée depuis le 8 octobre 2026 :
la carte routée a reçu des retouches qu'un routage complet effacerait (152 vias sortis des pastilles à la main,
pistes à 45° par `octilinear_cleanup.py`, logo OpenPreamp par `add_board_logo.py`, protection de présence
déplacée près de J3/J4 par `relocate_parts.py`). Les retouches locales passent par ces outils ; la base se
régénère avec les commandes ci-dessous si un routage complet redevenait nécessaire.

### Pourquoi

Le placement historique groupait les composants par type et donnait 2 409 croisements de chevalet
en lignes droites (chaîne plus-proche-voisin + 2-opt, celle du routeur) ; celui-ci en donne ~800 sur
une carte 26 % plus petite (114 → 80,5 mm de haut).

| | historique | reordered |
|---|---|---|
| contour | 182 × 114 | 182 × 80,5 |
| croisements de chevalet | 2 409 | ~800 |
| longueur de chevalet | 9,5 m | 6,8 m |

### Principes

- **17 connecteurs de filles sur une rangée**, alignés sur le bord bas, dans l'ordre de la façade :
  J20–J23 Input A–D, J24/J25 FX A/B, J26–J30 EQ (JST debout), J10 / J14 / J11 / J12 / J15 / J13
  (Moses 1, VU Master, Moses 2, Moses 3, VU Booth, Moses 4). Chaque connecteur porte en sérigraphie
  sa référence et la fille qu'il dessert.
- **Une rangée de CD4051** juste au-dessus, chaque mux au barycentre de ses connecteurs (ordre de scan
  conservé, `pot_scan_map.csv` identique). Rot 180 : SEL en haut, entrées en bas des deux flancs.
- **Les 18 résistances de statut entre PCA et connecteur** : une colonne de trois au-dessus de chaque
  IDC J20–J25, entre ses deux colonnes de broches.
- **Pico couché en haut à droite, USB au bord droit** ; ses charges principales (toggles, bus VU,
  U202, bus SEL) sont dessous. Bandeau haut y 61–77 réservé aux lignes qui partent vers l'ouest.
- **Bus VU dans la rangée** au-dessus de J14 : U502 (+3V3_DISPLAY) à l'ouest, U401 (rot 90, sa rangée
  sud porte VU0…VU3 dans l'ordre de J10…J13), U402 (SDB) entre U107 et U108.
- **In2 : +3V3 au nord de y 108,4, +5V au sud de 109,4, plus une bande +5V le long du bord gauche
  jusqu'à J1**, qui tombe ainsi directement sur son plan. C1/C2 sur le plan +5V à droite de J13.
- Fixations : H1 coin haut gauche, H3 bord gauche (y 90,5), H2 bord droit (y 106,5), H4 coin bas droit.

### Régénération

```sh
python3 hardware/common/kicad/tools/gen_motherboard_smd.py --schematic          # defauts : reordered, ce dossier
KPY=~/Applications/KiCad/KiCad.app/Contents/Frameworks/Python.framework/Versions/3.9/bin/python3
$KPY hardware/common/kicad/tools/gen_motherboard_smd.py --pcb                   # ecrit ctrl_motherboard_smd_reordered.kicad_pcb : renommer en .base avant de router
$KPY hardware/common/kicad/tools/stitch_power_motherboard.py hardware/main_module/pcb/ctrl_motherboard_smd_reordered/ctrl_motherboard_smd_reordered.base.kicad_pcb --layout reordered
```

`--pcb` refuse un PCB existant : il n'écrase jamais la carte routée. Pour régénérer, écarter `.kicad_pcb` et `.base.kicad_pcb`. État au 2026-09-29 :
DRC 0 violation, parité schéma 0, 118 vias de couture, 3 pastilles de rail orphelines à relier par
piste (U101.16 +3V3, R501.1 et D1.2 +5V), 233 connexions à router.

`check_motherboard_smd.py` ne s'applique pas ici : il vérifie les positions mécaniques de l'ancien
contour (Pico, J1–J4, J26–J30, H1–H4), toutes changées à dessein.

### Routage (2026-09-30)

`ctrl_motherboard_smd_reordered.kicad_pcb` (ex-`.routed`) : **241 liaisons de signal sur 241, 14 liaisons
d'alimentation hors plan posées, 0 non connecté, DRC 0 erreur.** Restent 6 avertissements
`starved_thermal` (pastilles GND/+5V de J10, J21, J22, J24, J11, J15 reliées au plan par moins
de spokes que la règle, cernées par les vias d'escape) — sans effet électrique.

Chaîne qui a produit la carte, avec le Python de KiCad et sous `caffeinate -i` :

```sh
R=hardware/common/kicad/tools/route_motherboard.py
B=hardware/main_module/pcb/ctrl_motherboard_smd_reordered/ctrl_motherboard_smd_reordered
$KPY $R --in $B.base.kicad_pcb --out $B.routed4.kicad_pcb --via-cost 200            # passe principale + rip-up : 240/241
$KPY $R --in $B.base.kicad_pcb --complete $B.routed4.kicad_pcb --out $B.routed4b.kicad_pcb --via-cost 200 \
        --zone-one VU0_SCL J10 8 U401 5 --zone-r 8 --accept-loss 1               # pose la derniere, en perd une
$KPY $R --in $B.base.kicad_pcb --complete $B.routed4b.kicad_pcb --out $B.routed4c.kicad_pcb --via-cost 200
                                                                                 # alimentations + reprise de la perdue : 241/241
$KPY hardware/common/kicad/tools/trim_antennas.py --par-drc $B.kicad_pcb  # vias d'escape inutilisees
```

Puis trois retouches locales (script de session) : vias GND/+5V pour deux pastilles isolées de
leur plan, I²C Bela remontée à 0,5 mm du bord haut (SCL y 63,00 / SDA 63,41), résidu +5V de D1
poussé à x 243,5 pour dégager le trou de H2, via CAN_TX décalé de 0,05 mm.

Ce que le routage de cette carte a appris au routeur (tous dans `route_motherboard.py`, commentés
sur place) : escapes ni pour les broches NC ni pour les rails ; escapes alternées dehors/dedans
sous le boîtier au lieu de deux rangées décalées ; via de sortie accepté comme cible quand la
pastille fine est en destination ; escapes reposées après `rip()` et chaînes conservées en mode
`--from-mainpass` ; sauvegarde `.mainpass.kicad_pcb` (KiCad 10 refuse une autre extension) ;
escapes relues sur la carte en mode `--complete` ; options `--in`, `--via-cost`, marge au bord
0,55. Via à 200 : à 100 le routeur sème des forêts de vias qui bouchent J11.

Rendu : `review/pcb_routed_top.png`, DRC : `review/drc_routed.json`.

### Fin de chaîne et dossier de fabrication (2026-09-30)

`fix_corners.py` : 1 doublon, 114 coins chanfreinés, 5 rebroussements retirés, 67 coins trop courts
laissés tels quels (bras plus courts que la largeur de piste, sans angle physique), 1 chanfrein annulé
parce qu'il portait la liaison. Puis `trim_antennas.py --par-drc` (3 tronçons). Un chanfrein de
POT_MOS2_5 était venu à 0,597 mm du via de VU5_SDA (règle 0,6) : `fix_corners` ne vérifie l'isolation
que contre les pistes, pas les vias ; coin déplacé à la main de 0,05 mm.

**État final : DRC 0 erreur, 0 non connecté, 6 avertissements `starved_thermal`.**

`export_fab.py` (à lancer avec le Python de KiCad, il importe `pcbnew`) : `gerbers/`, 18 fichiers —
F/In1/In2/B.Cu, masques, pâtes, sérigraphies, contour, perçages PTH/NPTH avec cartes, CPL face avant,
job et archive `ctrl_motherboard_smd_reordered.routed-gerbers.zip`. Le BOM (`bom.csv`) n'a pas de
références LCSC, comme la carte historique.

### Audit de préparation à la fab (2026-09-30)

`check_fab_ready.py` sur la carte routée : ERC 0, DRC 6 (les `starved_thermal`), 0 non connecté, parité 0,
plan In1 à 99 %, aucun îlot, CMS recto seul, 0 coin à 90°, 1 coin plus vif que 45° (il porte une
liaison, `fix_corners` refuse d'y toucher), trous H1–H4 hors BOM (le générateur les exclut désormais),
**3 fiduciaires** FID1–FID3 (`Fiducial_1mm_Mask2mm`, à (99,8 ; 90,9), (165,3 ; 72,4), (239,8 ; 95,9),
hors BOM, dans le CPL), gerbers et CPL à jour. Repères visibles 21/99 : les connecteurs portent une
étiquette à la place de leur référence, les passifs sont volontairement muets, comme sur l'historique.

### BOM JLCPCB (2026-09-30)

`bom_jlcpcb.csv` : 21 lignes, 12 codes de la bibliothèque de base, 9 étendus (frais de chargement ~3 $ chacun).
Choix : résistances Uniroyal 0805 1 % de base pour toutes les valeurs (les « 10k / 1% » et « 100k / 1% » du schéma
tombent sur les mêmes codes), 100 nF/1 µF/10 µF de base, 1 nF gardé en NP0 (le schéma dit C0G ; C46653 X7R serait de base),
électrolytique 100 µF 16 V 6,3 × 7,7 KNSCHA (aucun 6,3 × 7,7 de base), circuits TI/NXP d'origine. Le Pico, les connecteurs et
les trous ne sont pas dans cette BOM (traversants, soudés à la main). Les 73 CMS sont sur la face avant.

| Code | Pièce | Empreinte | Désignateurs |
|---|---|---|---|
| C21379 | CD4051BM96 SOIC-16 (etendu) | SOIC-16_3.9x9.9mm_P1.27mm | U101, U102, U103, U104, U105, U106 … (9) |
| C49678 | 100nF 50V X7R 0805 (base) | C_0805_2012Metric | C101, C102, C103, C104, C105, C106 … (15) |
| C12084 | SN65HVD230DR SOIC-8 (etendu) | SOIC-8_3.9x4.9mm_P1.27mm | U302 |
| C8545 | 2N7002 SOT-23 (base) | SOT-23 | Q301 |
| C17414 | 10k 0805 1% (base) | R_0805_2012Metric | R301, R302, R305, R502, R503, R504, R404 |
| C17437 | 120R 0805 1% (base) | R_0805_2012Metric | R303 |
| C149504 | 100k 0805 1% (base) | R_0805_2012Metric | R304, R501, R403 |
| C17673 | 4.7k 0805 1% (base) | R_0805_2012Metric | R306, R307 |
| C2992605 | 100uF 16V 6.3x7.7 KNSCHA (etendu) | CP_Elec_6.3x7.7 | C1, C2 |
| C13585 | 10uF 50V X5R 1206 (base) | C_1206_3216Metric | C3 |
| C2480 | SS14 SMA (base) | D_SMA | D1 |
| C19653 | TPS3808G01DBVR SOT-23-6 (etendu) | SOT-23-6 | U501 |
| C62774 | 1nF 50V NP0 0805 (etendu) | C_0805_2012Metric | C502 |
| C2149796 | TPS22919DCKR SC-70-6 (etendu) | SOT-363_SC-70-6 | U502 |
| C17714 | 47R 0805 1% (base) | R_0805_2012Metric | R505 |
| C28323 | 1uF 50V X7R 0805 (base) | C_0805_2012Metric | C503, C504 |
| C130026 | TCA9548APWR TSSOP-24 (etendu) | TSSOP-24_4.4x7.8mm_P0.65mm | U401 |
| C17520 | 2.2k 0805 1% (base) | R_0805_2012Metric | R401, R402 |
| C23654 | SN74LVC1G125DBVR SOT-23-5 (etendu) | SOT-23-5 | U402 |
| C17630 | 330R 0805 1% (base) | R_0805_2012Metric | R201, R202, R203, R204, R205, R206 … (18) |
| C2678753 | PCA9685PW,118 TSSOP-28 (etendu) | TSSOP-28_4.4x9.7mm_P0.65mm | U201, U202 |

**À vérifier sur la prévisualisation PCBA de JLCPCB avant de valider** : l'orientation de D1 (SMA), C1/C2 (électrolytiques polarisés) et des huit boîtiers à broche 1 (SOIC, TSSOP, SOT). Le CPL vient de KiCad ; la convention d'angle diffère parfois de celle de JLCPCB sur ces empreintes.

### Sérigraphie des désignateurs (2026-09-30)

`show_refs.py --skip J,H,FID` : 45 références affichées à 0,8 mm (tous les CI, D1, et les passifs qui ont la
place), 12 laissées masquées faute de place sans chevauchement (C1, C101, C102, C103, C106, C107, C108, C302,
C502, Q301, R502, R504). Les connecteurs gardent leur étiquette « Jxx FILLE » à la place de la référence. DRC
inchangé (6 avertissements thermiques). Même passe sur vu_strip_rgb (22, dont 18 au verso en miroir),
input_strip_rgb (10), fx_returns_rgb (7), moses_band_rgb (8), DRC 0 sur les quatre.

### Rotations du CPL — vérifiées contre la bibliothèque JLCPCB (2026-09-30)

Même méthode que sur `moses_band_rgb` : les empreintes réelles de JLCPCB/EasyEDA des codes choisis
(`easyeda.com/api/products/<LCSC>/components`) comparées aux nôtres à 0°. Contrairement aux filles,
**sept boîtiers sur dix ont un 0° différent** ; `cpl_jlcpcb.csv` porte les angles corrigés, c'est LUI
qu'il faut téléverser (pas le `-cpl.csv` brut des gerbers). Les 0805/1206 sont non polarisés.

| Empreinte KiCad | Empreinte JLCPCB | Broche 1 KiCad 0° | Broche 1 JLC 0° | Correction | Pièces |
|---|---|---|---|---|---|
| SOIC-16 | `SOIC-16_L9.9-W3.9-P1.27-LS6.0-BL` | haut-gauche, colonne | bas-gauche, rangée | −90° | U101–U109 : 180 → 90 |
| SOIC-8 | `SOIC-8_L4.9-W3.9-P1.27-LS6.0-BL` | idem | idem | −90° | U302 : −90 → 180 |
| TSSOP-24 | `TSSOP-24_L7.8-W4.4-P0.65-LS6.4-BL` | idem | idem | −90° | U401 : 90 → 0 |
| TSSOP-28 | `TSSOP-28_L9.7-W4.4-P0.65-LS6.4-TL` | haut-gauche, colonne | haut-gauche, colonne | 0 | U201, U202 : 0 |
| SOT-23 | `SOT-23-3_..-BR` | haut-gauche | bas-droite | 180° | Q301 : 0 → 180 |
| SOT-23-5 | `SOT-23-5_..-BL` | haut-gauche, colonne | bas-gauche, rangée | −90° | U402 : 180 → 90 |
| SOT-23-6 | `SOT-23-6_..-BR` | haut-gauche | bas-droite | 180° | U501 : 180 → 0 |
| SC-70-6 | `SC-70-6_..-BR` | haut-gauche | bas-droite | 180° | U502 : 180 → 0 |
| D_SMA | `SMA_L4.2-W2.6-LS5.0-RD_1` | pad 1 à gauche | pad 1 à gauche | 0 | D1 : 0 |
| CP_Elec 6.3×7.7 | `CAP-SMD_BD6.3-L6.6-W6.6-LS7.3-FD` | pad 1 à gauche | pad 1 à gauche | 0 | C1, C2 : 90 |

Convention : angle JLC = angle KiCad + correction, modulo 360. D1 et C1/C2 ont la même géométrie des deux
côtés ; leur polarité repose sur « pad 1 = cathode / pad 1 = + » dans les deux bibliothèques, à confirmer
d'un coup d'œil sur la prévisualisation PCBA (bande de la SMA, marque « + » de l'électrolytique). Tout
est en face avant, donc pas d'ambiguïté de convention verso.

### Devis avec assemblage, port France DDP (2026-09-30)

| | JLCPCB (assemblage économique) | PCBWay (turnkey) |
|---|---|---|
| PCB 5 pcs | 29,96 € | 87,21 $ |
| Assemblage (main d'œuvre) | 8 + 1,5 + 364 joints × 5 × 0,0016 ≈ 12,4 $ | 29 $ (5,8 $/pièce, configurateur) |
| Chargement des 9 codes étendus | 27 $ | — |
| Composants (prix LCSC, 11,06 $/carte) | ≈ 55 $ + casse | ≈ 60–70 $ (sourcing PCBWay, prix final après revue) |
| Port DDP France | 19,42 € DHL Express (DDP) | 29,58 $ DHL (DTP) |
| **Total HT estimé** | **≈ 135 €** | **≈ 205 $ ≈ 180 €** |
| TTC (TVA 20 % collectée à la commande) | ≈ 160 € | ≈ 215 € |

Hypothèses : 5 cartes, CMS face avant seulement (73 pièces, 364 joints), le Pico, les connecteurs et le bornier
soudés à la main, tarif JLCPCB économique (8 $ de réglage, 1,5 $ de pochoir, 0,0016 $/joint, 3 $/code étendu),
composants au prix unitaire LCSC du 30 septembre. Les coupons JLCPCB (jusqu'à 30 $) ne sont pas déduits.
