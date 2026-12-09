# Input strip RGB-3 — carte passive, témoin adressable, routée

> **5 octobre 2026 — LED remplacée.** La XL-3210RGBC-WS2812B décrite plus bas est une LED à **vue
> latérale** : elle se pose couchée et éclaire parallèlement à la carte. Les LED sont maintenant des
> **Worldsemi WS2812B-2020-V6** (LCSC C52917434, 2,2 × 2,0 × 0,84 mm, émission vers le haut, 12 mA/canal,
> broches 1 DOUT 2 GND 3 DIN 4 VDD, empreinte KiCad `LED_SMD:LED_WS2812B-2020_PLCC4_2.0x2.0mm`), aux mêmes
> positions. Routage refait par `route_vu_chain.py` (Moses, VU : chaque LED tournée pour que DOUT soit en
> aval) ou par le routeur de la carte (Input, FX) ; ERC 0, DRC 0, parité schéma 0. Le reste de ce README
> parle de la XL-3210 : lire « WS2812B-2020 » pour la pièce, le motif de routage a changé.

Révision RGB-3 (spec `docs/superpowers/specs/2026-09-30-adressable-vu-status-leds-design.md`, plan
`docs/superpowers/plans/2026-09-30-adressable-vu-status-leds.md`). Contrat firmware :
[FIRMWARE_LED_CHAINS.md](../FIRMWARE_LED_CHAINS.md) et [`led_chains.json`](../led_chains.json).

**Ce qui change en RGB-3** : le témoin D1 est une XL-3210RGBC-WS2812B (LCSC C41413182) sous le
même light guide (LG1 à +6,00 mm, inchangé), maillon de la **chaîne de statut** de la mère :
Booth → Input A → B → C → D → FX A → FX B. J1 (2×6) : 1–6 pots · 7 GND · 8 +3V3 · 9 +5V ·
**10 DIN · 11 DOUT · 12 GND**. La carte reste passive (pots, une LED, C1 sur le +5V du témoin,
C2 sur le +3V3), CMS recto seul. J1 a désormais **deux masses** (7 et 12) au lieu d'une.

**Cuivre** : `route_input_strip_rgb.py` (topologie imposée : +5V en série par C1 vers D1.3,
DIN J1.10 → D1.2, DOUT D1.4 → J1.11, colonne +3V3, pots), A* guidé (`goal_pts`, plafond 2 M
nœuds : l'ancien plafond de 400 000 était plus petit que les 710 000 cellules de la carte).
Couloirs GND ajoutés au nord et à l'ouest de J1.12 et à l'ouest de J1.11 pour que la masse
du coin garde deux rayons thermiques sur le plan recto (DOUT sort par le sud).
Couture GND sur C1, C2 et **D1.1**.

**État (2026-09-30)** : ERC 0, DRC 0, 0 non connecté, parité 0, plans recto 49 % / verso 100 %,
`check_strip_rgb.py` conforme (façade, D1/J1 en netlist, LG1). BOM/CPL JLCPCB régénérés
(`export_jlcpcb.py`) : 3 CMS, XL-3210 à 0°.

## Régénération, routage et contrôles (RGB-3)

```sh
KPY=~/Applications/KiCad/KiCad.app/Contents/Frameworks/Python.framework/Versions/3.9/bin/python3
KCLI=~/Applications/KiCad/KiCad.app/Contents/MacOS/kicad-cli
T=hardware/common/kicad/tools ; D=hardware/main_module/pcb/input_strip_rgb
python3 $T/gen_strip_rgb.py --board input_strip_rgb --schematic                       # schéma, components.json, .kicad_pro
$KPY   $T/update_pcb_from_manifest.py input_strip_rgb          # PCB existant : empreintes et nets au niveau du manifeste
$KCLI sch export netlist --format kicadxml -o $D/review/netlist.xml $D/input_strip_rgb.kicad_sch
caffeinate -i $KPY $T/route_input_strip_rgb.py
$KPY $T/fix_corners.py input_strip_rgb ; $KPY $T/trim_antennas.py --par-drc $D/input_strip_rgb.kicad_pcb
$KCLI pcb drc --schematic-parity --severity-error --severity-warning --format json -o $D/review/drc.json $D/input_strip_rgb.kicad_pcb
python3 $T/check_strip_rgb.py
$KPY $T/check_fab_ready.py input_strip_rgb ; $KPY $T/export_jlcpcb.py input_strip_rgb ; $KPY $T/export_fab.py input_strip_rgb
```

`gen_strip_rgb.py --board input_strip_rgb --pcb` régénère un placement neuf (il refuse un PCB existant) ; les fiduciaires et le
percage de light guide sont hors schéma et se recopient depuis la révision précédente avec
`copy_footprints.py`. Le routeur repart de zéro à chaque lancement : la carte est reproductible.

## Soudure à la main (décision du 30 septembre 2026)

Cette carte ne passe pas par l'assemblage JLCPCB : trois CMS seulement, D1 (XL-3210) et deux 100 nF 0805,
soudés au fer. L'empreinte de D1 est la variante **`LED_RGB_1204_XL-3210RGBC-WS2812B_HandSolder`** : mêmes
centres optiques et mêmes bords intérieurs que l'empreinte fiche, mais les pastilles GND/DOUT sont allongées
de 0,5 mm vers l'extérieur et les pastilles DIN/VDD de 0,5 mm vers le bas, hors boîtier, pour poser le fer
et le flux sans toucher la LED. Le repère broche 1 (point de sérigraphie) est côté GND, à gauche vu de
dessus, comme sur le boîtier (coin coupé).

Méthode au fer : panne fine (≤ 1 mm), 320 °C, flux gel sur les quatre pastilles, étamer légèrement la
pastille GND, poser la LED avec une brucelle, refondre GND en la maintenant, puis DOUT, puis les deux
internes en apportant l'étain **sur le prolongement** de la pastille (pas sur le boîtier), et laisser le
flux tirer. Pic fiche : 260 °C, 10 s : ne pas insister. Vérifier à la loupe qu'il n'y a pas de pont entre
2 et 3 (0,29 mm), puis les deux 0805. À l'air chaud (station CMS, buse fine, 250–280 °C, débit faible,
pâte à braser) ça se fait aussi ; un décapeur thermique de bricolage est trop brutal.

## Devis JLCPCB RGB-3, 5 cartes, assemblage économique, port France DDP (2026-09-30)

| | JLCPCB |
|---|---|
| PCB 5 pcs (24 × 148, 2 couches) | 5,20 € |
| Assemblage | **aucun : soudure à la main** (3 CMS ; les pièces s'achètent à part, ≈ 0,8 $ pour 5 cartes) |
| Composants (prix JLCPCB unitaires, + 5 % d'attrition) | ≈ 0,8 $ |
| Port DHL Express DDP France (une fois pour toute la commande) | 20,19 € |

Part d'une commande groupée des sept cartes : voir [DAUGHTERS.md](../DAUGHTERS.md) pour le total TTC.

## Historique RGB-2 — ne décrit plus la carte

Les sections ci-dessous sont celles de la révision RGB-2 (LED à anode commune E6C1206RGBC3UDA, drivers IS31FL3236A / PCA9685, 4 couches, CMS deux faces), routée et chiffrée le 30 septembre 2026 mais jamais fabriquée. Elles restent parce que les mesures et les raisonnements (baffle, façade, pots, light guide, CPL, devis) valent encore ; les brochages, drivers, classes de nets et budgets qu'elles décrivent ne sont plus ceux de la carte.

### Input strip RGB — carte passive, routée

Carte commune aux quatre entrées, **à monter en quatre exemplaires** (A, B, C, D). Six
potentiomètres, un témoin RGB, un connecteur — aucun circuit intégré.

- **24,00 × 148,00 mm**, deux couches, plans GND sur les deux faces.
- RV1 *Gain*, RV2 *HP*, RV3 *Low*, RV4 *Mid*, RV5 *High*, RV6 *Level* : Alps RK09L 10 kΩ au
  recto, **broches au sud**, axes locaux à y = 7,08 / 29,08 / 51,08 / 73,08 / 106,08 /
  139,08 mm (pas 22 mm sur les quatre premiers, puis 33 mm).
- **Pots à cran central sur RV2, RV3 et RV4** (Alps **RK09L114001T**), qui sont les correcteurs **high / mid / low**
  (−12..+12 dB, 0 dB au milieu). RV1 (gain), RV5 et RV6 (send a / send b) restent des **RK09L1140A2U** sans cran. Même
  dessin Alps, donc même empreinte. ⚠️ Les valeurs du schéma (*HP*, *Low*, *Mid*, *High*, *Level*) sont d'anciens noms ;
  l'ordre réel, de haut en bas, est celui de la façade : gain, high, mid, low, send a, send b.
- D1 : témoin RGB 1206 à anode commune, au recto, à (−9,80 ; −5,66) mm de l'axe de RV1.
- J1 : IDC 2×6 au verso. LG1 : perçage Ø2,2 du light guide, **6,00 mm sous le centre de la
  LED**.
- **ERC 0, DRC 0 violation, 0 connexion restante, 0 divergence schéma–PCB.**

### J1 n'a qu'une seule masse, et c'est la contrainte dominante

Le connecteur 2×6 porte six potentiomètres, trois lignes de statut, le +3V3 et le +5V :
**il reste une broche pour GND**, `J1.7`, là où `fx_returns_rgb` en a quatre. Et elle est
encerclée — `J1.5` à l'est, `J1.9` à l'ouest, `J1.8` au nord, les trois à **0,84 mm**,
c'est-à-dire l'entre-pastilles d'un IDC au pas de 2,54 où le plan ne peut pas tenir
(0,5 mm d'isolation de chaque côté). **Sa seule voie vers le plan est le sud.**

Sur `fx_returns_rgb`, perdre `J1.4` coûtait un quart du retour. Ici ça coûterait **tout le
retour de la carte vers la mère**. Le couloir sud de `J1.7` est donc déclaré interdit au
routeur, au même titre que le keepout du light guide.

### Le verso est le plan de référence

Comme sur `fx_returns_rgb` : sur une carte deux couches il faut choisir une face comme
plan, et c'est le verso, parce que c'est lui qui passe sous les six curseurs — les seuls
signaux haute impédance. **Tout le routage est au recto.**

| | plus grand îlot | îlots |
|---|---|---|
| plan **verso** | 3 109 mm² = **100 %** | 2 |
| plan recto | 786 mm² = 58 % | 9 |

Le recto est nettement plus morcelé que sur `fx_returns_rgb` (58 % contre 94 %), et c'est
arithmétique : **976 mm de piste** au recto sur une carte de 24 mm de large. Ce cuivre-là
n'est pas porteur — toutes les masses du recto sont traversantes (broche 3 des six pots,
`J1.7`) et rejoignent le plan arrière par leur propre fût, C1 et C2 ont chacun un via de
couture, et **aucun des neuf îlots n'est flottant** : tous touchent une pastille de masse.
Le plan qui compte, celui qui court sous les curseurs, est d'un seul tenant.

`976 mm recto / 44 mm verso, 13 vias.`

Carte routée par `hardware/common/kicad/tools/route_input_strip_rgb.py`, qui rase et
reroute de bout en bout et rend le même résultat à chaque passe (185 pistes et vias).
La grille et la politique sont partagées avec `fx_returns_rgb` dans `strip_grid.py`.

### Brochage de J1

| Broche | Signal | Broche | Signal |
|---:|---|---:|---|
| 1 | POT_1 (Gain) | 2 | POT_2 (HP) |
| 3 | POT_3 (Low) | 4 | POT_4 (Mid) |
| 5 | POT_5 (High) | 6 | POT_6 (Level) |
| 7 | **GND — la seule** | 8 | +3V3 |
| 9 | +5V | 10 | STATUS_R |
| 11 | STATUS_G | 12 | STATUS_B |

Le témoin est à **anode commune sur le +5V** : la mère *tire* vers la masse, piloter bas
allume. Aucune résistance de limitation ici, elles sont sur la mère (R201–R218, 330 Ω) ; le
puits est un PCA9685, dont les sorties tolèrent 5,5 V quelle que soit sa VDD. Le +5V et non
le +3V3 parce que le Vf maximal du vert et du bleu (3,30 V) **égale** un rail à 3,3 V.

### Le +5V passe en série par C1

`J1.9 → C1.1 → D1.2`, pas en dérivation : en dérivation, l'inductance du moignon se met en
série avec le condensateur.

Attention au raisonnement, il n'est pas celui qu'on invoque d'habitude. Le réflexe « le
condensateur d'abord » sert à garder la boucle de courant commuté locale, ce qui suppose que
le retour est la masse. **Ici la LED est à anode commune : son retour est la ligne STATUS**,
tirée depuis la mère. La boucle se referme sur la mère et fait 124 mm de nappe quoi que
fasse C1.

Ce que C1 achète, c'est d'ôter le **pas de courant** du fil +5V de la nappe — le fil STATUS
le porte de toute façon — pour qu'il ne module pas la référence +3V3 que la mère
échantillonne à côté de six lignes de pot haute impédance. C2 tient cette référence
elle-même, à **2,30 mm** de la broche d'arrivée `J1.8`.

### Assemblage

**Une seule face CMS.** D1, C1 et C2 sont tous au recto ; deux faces, c'est une deuxième
passe d'assemblage facturée pour trois pièces, et D1 ne peut pas bouger, il regarde la
façade. C1 et C2 ont chacun un **via de couture** vers le plan arrière et une **liaison
pleine au plan sans frein thermique** — au recto leurs masses tombent sur la face découpée,
et le frein sert au soudage manuel d'un traversant, pas à un 0805 refondu.

Le reste est traversant et se soude à la main : les six RK09L au recto, l'IDC au verso.

#### BOM et CPL

[`bom_jlcpcb.csv`](bom_jlcpcb.csv) ne liste que le CMS :

| Désignateur | Valeur | LCSC |
|---|---|---|
| D1 | RGB 1206 anode commune | `C375571` |
| C1, C2 | 100 n X7R 0805 | `C49678` |

Le schéma annote C1/C2 en 16 V, `C49678` est un 50 V — même pièce que sur les autres
cartes, la tenue en tension est un majorant. LG1 est exclu de la BOM *et* du CPL : c'est un
perçage, pas un composant.

#### Rotations du CPL — vérifiées

`C375571` a été qualifiée contre l'empreinte réelle de JLCPCB lors du travail sur
`moses_band_rgb` : **aucune correction**. D1 est **au recto, à 0°**, quadrants conformes à
la fiche Ekinglux (`1G` haut-gauche, `2+` haut-droite, `3R` bas-gauche, `4B` bas-droite).
**Aucun CMS au verso**, donc pas d'ambiguïté sur la convention d'angle face arrière — c'est
l'inconnue qui subsiste sur Moses et vu_strip, elle n'existe pas ici. C1 et C2 sont des 0805
non polarisés.

#### Pas de fiduciaires, sérigraphie sans désignateurs

Pièce la plus fine : un 1206. JLCPCB n'exige des fiduciaires que pour du pas fin ou du BGA.
Et le générateur masque références et valeurs, qui débordaient du contour sur 24 mm de
large : **la carte assemblée ne portera aucun marquage**, le CPL est la seule source de
placement. Assumé, pas un oubli.

### Light guide

Pièce **imprimée en 3D, commune** à `input_strip_rgb`, `fx_returns_rgb` et `vu_strip_rgb`.
La carte est la spécification ; voir le README de `fx_returns_rgb` pour l'enveloppe
détaillée. En résumé : écart LED → trou **+6,00 mm**, perçage **Ø2,2 non métallisé**, vis
**M2 tête seule sans rondelle**, et **ne rien faire dépasser de plus de 1,4 mm au-delà de la
LED** du côté opposé au trou. Cuivre le plus proche du trou ici : **2,20 mm**, soit la
valeur visée (0,20 mm sous la plus grosse tête M2 courante).

### Contrôles

```sh
python3 hardware/common/kicad/tools/check_strip_rgb.py      # pas des pots, temoin, light guide
python3 hardware/common/kicad/tools/check_fab_ready.py      # etat de preparation a la fab
```

### État avant commande

| | |
|---|---|
| ERC / DRC / parité | 0 / 0 / 0 |
| connexions restantes | 0 |
| plan verso | un seul îlot utile, 100 % |
| cuivre flottant | aucun |
| `J1.7` (seule masse) | reliée au plan |
| rotations CPL | vérifiées, aucune correction |
| BOM | 2 lignes, LCSC renseignés |
| gerbers + perçage + CPL | générés |

**Reste à confirmer sur un premier exemplaire** : la référence exacte et la hauteur des
RK09L, le faisceau de nappe, et l'ajustement du light guide imprimé.

### Rotations du CPL pour JLCPCB (2026-09-30)

`cpl_jlcpcb.csv` est le fichier de placement à téléverser (le `-cpl.csv` des gerbers est l'export KiCad brut).
Règle appliquée, tirée du plugin officiel JLCPCB pour KiCad (Fabrication Toolkit, `process.py`) : face avant,
angle KiCad inchangé ; face arrière, **angle = 180° − angle KiCad**, puis correction d'empreinte. Les empreintes
de la LED C375571 et du driver C246443 sont identiques à celles de la bibliothèque JLCPCB (vérifié sur
`moses_band_rgb`, même méthode que la mère), donc correction nulle ; le motif `^QFN-` de la base du plugin ne
s'applique pas à notre nom d'empreinte `IS31FL3236A_QFN-44-1EP`. Les 0805/1206 sont non polarisés.

| Pièces | KiCad | CPL JLCPCB |
|---|---|---|
| D1 (LED, face avant) | 0° | 0° |
| C1, C2 (0805) | non polarisés | — |

### Devis, 5 cartes, port France DDP (2026-09-30)

| | JLCPCB | PCBWay |
|---|---|---|
| PCB 5 pcs | 5,20 € (24 × 148, hors offre 100 × 100 : 3,52 ingénierie + 1,59 carte) | 23,37 $ |
| Assemblage économique (8,18 + 1,53 + 40 joints × 0,0016 + 1 étendu × 3,07) | ≈ 12,8 $ | 29 $ (forfait) |
| Composants (0,09 $/carte) | 0,45 $ | ≈ 1 $ |
| **Total HT hors port** | **≈ 17 €** | **≈ 54 $ ≈ 47 €** |

Trois CMS par carte (une LED 1206 à quatre pastilles et deux 0805) : **la soudure à la main coûte moins que
l'assemblage** et n'engage aucun frais de chargement. À assembler seulement si la commande groupée absorbe
le réglage.

## Révision CEM (1er octobre 2026)

Spec `docs/superpowers/specs/2026-09-30-cem-pots-can-port-design.md` (§1–§2). C3–C8 : 100 nF 0805 (C49678) au ras de la broche 2 de RV1–RV6 ; pads `MP` des six pots à GND en liaison pleine ; R1 33 Ω entre `DOUT_LED` (D1.4) et `DOUT` (J1.11). **Retour en assemblage JLCPCB** (décision du 30 septembre, après l'ajout des 100 nF : 9 CMS) : D1 sur l'empreinte standard `LED_RGB_1204_XL-3210RGBC-WS2812B`, plus de variante soudure main. PCB mis à jour EN PLACE par `update_pcb_from_manifest.py --add` (la régénération décalait les pots).
ERC 0, DRC 0, non-connectés 0, parité 0 ; BOM/CPL et gerbers régénérés (`export_jlcpcb.py`, `export_fab.py`).
