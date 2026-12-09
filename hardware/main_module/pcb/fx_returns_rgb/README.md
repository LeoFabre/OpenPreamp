# FX return RGB-3 — carte passive, témoin adressable, routée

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
même light guide (LG1 à +6,00 mm), maillon de la **chaîne de statut** de la mère (après les
quatre Input, FX A puis FX B, dernier de la ligne GP15). J1 (2×6) : 1–3 pots · 4 GND · 5 +3V3 ·
6 +5V · **7 DIN · 8 DOUT · 9–12 GND**. Carte passive, CMS recto seul (D1, C1, C2).

**Cuivre** : `route_fx_returns_rgb.py` (topologie imposée : +5V en série par C1 vers D1.3,
DIN J1.7 → D1.2, DOUT D1.4 → J1.8, colonne +3V3, pots), A* guidé, couture GND sur C1, C2 et D1.1.

**État (2026-09-30)** : ERC 0, DRC 0, 0 non connecté, parité 0, plans recto 68 % / verso 100 %,
`check_strip_rgb.py` conforme. BOM/CPL JLCPCB régénérés : 3 CMS, XL-3210 à 0°.

## Régénération, routage et contrôles (RGB-3)

```sh
KPY=~/Applications/KiCad/KiCad.app/Contents/Frameworks/Python.framework/Versions/3.9/bin/python3
KCLI=~/Applications/KiCad/KiCad.app/Contents/MacOS/kicad-cli
T=hardware/common/kicad/tools ; D=hardware/main_module/pcb/fx_returns_rgb
python3 $T/gen_strip_rgb.py --board fx_returns_rgb --schematic                       # schéma, components.json, .kicad_pro
$KPY   $T/update_pcb_from_manifest.py fx_returns_rgb          # PCB existant : empreintes et nets au niveau du manifeste
$KCLI sch export netlist --format kicadxml -o $D/review/netlist.xml $D/fx_returns_rgb.kicad_sch
caffeinate -i $KPY $T/route_fx_returns_rgb.py
$KPY $T/fix_corners.py fx_returns_rgb ; $KPY $T/trim_antennas.py --par-drc $D/fx_returns_rgb.kicad_pcb
$KCLI pcb drc --schematic-parity --severity-error --severity-warning --format json -o $D/review/drc.json $D/fx_returns_rgb.kicad_pcb
python3 $T/check_strip_rgb.py
$KPY $T/check_fab_ready.py fx_returns_rgb ; $KPY $T/export_jlcpcb.py fx_returns_rgb ; $KPY $T/export_fab.py fx_returns_rgb
```

`gen_strip_rgb.py --board fx_returns_rgb --pcb` régénère un placement neuf (il refuse un PCB existant) ; les fiduciaires et le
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
| PCB 5 pcs (24 × 68,8, 2 couches) | 3,61 € |
| Assemblage | **aucun : soudure à la main** (3 CMS ; les pièces s'achètent à part, ≈ 0,8 $ pour 5 cartes) |
| Composants (prix JLCPCB unitaires, + 5 % d'attrition) | ≈ 0,8 $ |
| Port DHL Express DDP France (une fois pour toute la commande) | 20,19 € |

Part d'une commande groupée des sept cartes : voir [DAUGHTERS.md](../DAUGHTERS.md) pour le total TTC.

## Historique RGB-2 — ne décrit plus la carte

Les sections ci-dessous sont celles de la révision RGB-2 (LED à anode commune E6C1206RGBC3UDA, drivers IS31FL3236A / PCA9685, 4 couches, CMS deux faces), routée et chiffrée le 30 septembre 2026 mais jamais fabriquée. Elles restent parce que les mesures et les raisonnements (baffle, façade, pots, light guide, CPL, devis) valent encore ; les brochages, drivers, classes de nets et budgets qu'elles décrivent ne sont plus ceux de la carte.

### FX return RGB — carte passive, routée

Carte commune aux deux retours d'effet, **à monter en deux exemplaires** (Returns FX A et
Returns FX B). Trois potentiomètres, un témoin RGB, un connecteur — aucun circuit intégré,
donc rien à alimenter ni à séquencer.

- **24,00 × 68,80 mm**, deux couches, plans GND sur les deux faces.
- RV1 *Return*, RV2 *Tone*, RV3 *Level* : Alps RK09L 10 kΩ au recto, **broches au sud**,
  entraxe **26,40 mm**, axes locaux à y = 7,08 / 33,48 / 59,88 mm.
- D1 : témoin RGB 1206 à anode commune, au recto, à (−9,80 ; −5,66) mm de l'axe de RV1.
- J1 : IDC 2×6 au verso. LG1 : perçage Ø2,2 du light guide, à **6,00 mm sous le centre de
  la LED**.
- **ERC 0, DRC 0 violation, 0 connexion restante, 0 divergence schéma–PCB.**

### Le verso est le plan de référence

Sur une carte deux couches on ne peut pas avoir deux plans pleins **et** du routage : il
faut choisir une face. C'est le verso, parce que c'est lui qui passe sous les trois
curseurs de potentiomètre, les seuls signaux haute impédance de la carte. **Tout le
routage est donc au recto**, et le verso n'accueille que les traversées obligées.

| | plus grand îlot | îlots |
|---|---|---|
| plan **verso** | 1 333 mm² = **100 %** | 4 |
| plan recto | 650 mm² = 93 % | 5 |

Le recto perd la moitié de son remplissage et c'est normal : il porte 242 des 275 mm de
piste. Ce cuivre-là est surtout décoratif — **aucune liaison n'en dépend**, toutes les
masses du recto sont traversantes (broche 3 des pots, masses de J1) et rejoignent le plan
arrière par leur propre fût ; C1 et C2 ont chacun un via de couture. Les cinq îlots du
recto sont tous rattachés à une pastille de masse, il n'y a pas de cuivre flottant.

Carte routée par `hardware/common/kicad/tools/route_fx_returns_rgb.py`, qui rase et
reroute de bout en bout et rend le même résultat à chaque passe (143 pistes et vias).

### Trois contraintes que le DRC de KiCad ne voit pas

Elles sont codées dans le routeur, parce qu'aucune règle de KiCad ne les exprime.

1. **Le keepout du light guide.** Le perçage de LG1 n'est qu'un NPTH pour le DRC, mais une
   tête de vis M2 s'assoit dessus : rayon **2,20 mm** (tête bombée ISO 7045 Ø4,0 + 0,20 de
   marge), **sur les deux faces**, le sens de vissage n'étant pas arrêté. Cuivre le plus
   proche : 2,20 mm, soit la valeur visée.
2. **Les couloirs d'accès des masses.** L'entre-pastilles d'un IDC au pas de 2,54 avec des
   pastilles de 1,70 vaut 0,84 mm : avec 0,5 mm d'isolation de chaque côté, le plan ne peut
   pas y passer. Router dans un de ces chenaux **isole la masse voisine** — c'est ce qui
   avait rendu `J1.4` complètement flottante. `J1.4` est encerclée par trois pastilles
   étrangères et n'a qu'une voie, le sud ; `J1.10` ne tient que par son pont vers `J1.12`.
   Même chose pour la pastille 3 de chaque potentiomètre, qui est sa masse et que le plan
   n'atteint que par le nord et par l'est.
3. **Les keepouts internes des RK09L**, deux par pot, en F.Cu.

### Le +5V passe en série par C1

`J1.6 → C1.1 → via → D1.2`, pas en dérivation : en dérivation, l'inductance du moignon se
met en série avec le condensateur et lui fait mal faire son seul travail.

Mais attention au raisonnement : le réflexe « le condensateur d'abord » sert d'ordinaire à
garder la boucle de courant commuté locale, ce qui suppose que le retour est la masse. Ici
**la LED est à anode commune : son retour est la ligne STATUS**, tirée depuis la mère par
le PCA9685. La boucle se referme sur la mère et fait 24 mm de nappe quoi que fasse C1.

Ce que C1 achète réellement, c'est d'ôter le **pas de courant** du fil +5V de la nappe — le
fil STATUS le porte de toute façon — pour qu'il ne module pas la référence +3V3 que la mère
échantillonne, juste à côté des lignes de pot haute impédance. C'est pour la même raison
que le tronc +5V chemine **dans le même faisceau que les trois STATUS** sur toute la
remontée depuis J1, et que le brochage place le +5V en broche 6 collée aux 7/8/9 : aller et
retour voisins.

C2 tient la référence elle-même : 100 nF entre +3V3 et GND, à **2,29 mm** de la broche
d'arrivée `J1.5`. Le +3V3 n'alimente que des diviseurs ; ce qui compte est qu'il arrive
propre, pas qu'il soit soutenu au milieu de la carte.

### Brochage de J1

| Broche | Signal | Broche | Signal |
|---:|---|---:|---|
| 1 | POT_1 (Return) | 2 | POT_2 (Tone) |
| 3 | POT_3 (Level) | 4 | GND |
| 5 | +3V3 | 6 | +5V |
| 7 | STATUS_R | 8 | STATUS_G |
| 9 | STATUS_B | 10 | GND |
| 11 | GND | 12 | GND |

Le témoin est à **anode commune sur le +5V** : la mère *tire* vers la masse, piloter bas
allume. Inverse de l'ancien schéma MAX7219. Aucune résistance de limitation ici, elles sont
sur la mère (R201–R218, 330 Ω) ; le puits est un PCA9685, dont les entrées et sorties
tolèrent 5,5 V quelle que soit sa VDD. Le +5V et non le +3V3 parce que le Vf maximal du
vert et du bleu (3,30 V) **égale** un rail à 3,3 V.

### Assemblage

**Une seule face CMS.** Les trois composants CMS — D1, C1, C2 — sont tous au recto ; deux
faces, c'est une deuxième passe d'assemblage facturée pour trois pièces. D1 ne peut pas
bouger, il regarde la façade, donc ce sont C1 et C2 qui ont remonté.

Conséquence à connaître : **au verso leurs masses s'appuyaient sur le plan plein**, au recto
elles tombent sur la face découpée. Chacune a donc un **via de couture** collé à la
pastille, vers le plan arrière, et une **liaison pleine au plan sans frein thermique** — le
frein sert au soudage manuel d'un traversant, sur un 0805 refondu il n'ajoute que de
l'inductance entre le condensateur et sa référence.

Le reste est traversant et se soude à la main : les trois RK09L au recto, l'IDC au verso.

#### BOM et CPL

[`bom_jlcpcb.csv`](bom_jlcpcb.csv) ne liste que le CMS, c'est-à-dire ce que JLCPCB pose :

| Désignateur | Valeur | LCSC |
|---|---|---|
| D1 | RGB 1206 anode commune | `C375571` |
| C1, C2 | 100 n X7R 0805 | `C49678` |

Le schéma annote C1/C2 en **16 V**, `C49678` est un **50 V** — même pièce que sur les
autres cartes, la tenue en tension est un majorant. LG1 est exclu de la BOM *et* du CPL :
c'est un perçage, pas un composant. Vérifier cet attribut si l'empreinte est un jour
remplacée, il ne s'hérite pas toujours de la bibliothèque.

#### Rotations du CPL — vérifiées

`C375571` a été qualifiée contre l'empreinte réelle de JLCPCB (`LED-SMD_4P-L3.0-W1.5-TL-FD`)
lors du travail sur `moses_band_rgb` : **aucune correction de rotation à appliquer**. D1
tombe exactement dans le cas couvert — au recto, à 0°, avec les quatre quadrants conformes
à la fiche Ekinglux rév. 2.4 :

| | pastille 1 | 2 | 3 | 4 |
|---|---|---|---|---|
| position | haut-gauche | haut-droite | bas-gauche | bas-droite |
| fiche | `1G` | `2+` | `3R` | `4B` |
| net sur D1 | `/STATUS_G` | `/+5V` | `/STATUS_R` | `/STATUS_B` |

**L'inconnue qui subsiste sur Moses n'existe pas ici** : elle portait sur la convention
d'angle de JLCPCB pour une pièce montée **au verso**, et cette carte n'a plus rien de CMS au
verso. C1 et C2 sont des 0805 non polarisés.

#### Pas de fiduciaires — décidé

`vu_strip_rgb` en porte trois parce qu'elle aligne des QFN-44 au pas de 0,4 mm. Ici la pièce
la plus fine est un 1206 : JLCPCB ne les exige que pour du pas fin ou du BGA, et panélise
avec des rails qui portent les siens. Les ajouter coûterait trois pastilles et leurs
ouvertures de vernis dans un plan recto déjà mince, sans rien acheter.

#### Sérigraphie sans désignateurs

Le générateur masque les références et les valeurs : sur 24 mm de large elles débordaient du
contour. **La carte assemblée ne portera donc aucun marquage** — le CPL est la seule source
de placement, et il n'y aura rien pour se repérer en reprise. C'est assumé, pas un oubli.

### Light guide

Pièce **imprimée en 3D, commune aux trois cartes** qui portent un témoin seul à côté d'un
bouton (`input_strip_rgb`, `fx_returns_rgb`, `vu_strip_rgb`). La carte est la spécification :

```
ecart LED -> trou     +6,00 mm  (vertical, identique sur les trois)
percage               O2,2, non metallise, sans bague
fixation              vis M2, tete seule, SANS rondelle
enveloppe libre       lateral ±2,76 mm (borne par le fut du pot)
                      en Y  -1,4 .. +8,6 mm autour de l axe LED-trou
percage facade        O3,0 (gain_led_d)
```

**La seule contrainte de dessin qui compte : ne rien faire dépasser de plus de 1,4 mm
au-delà de la LED, du côté opposé au trou.** `vu_strip_rgb` a 15,8 mm de marge à cet
endroit, les deux strips ont le bord de carte — une pièce dessinée symétrique autour de la
LED tiendrait sur l'une et déborderait sur les autres.

Garder le Ø2,2 : en impression FDM un téton à cette cote n'est pas fiable en ajustement
serré, alors qu'une vis M2 dans un bossage imprimé l'est. La tolérance NPTH de JLCPCB
(±0,13) va dans le même sens.

### Contrôles

```sh
python3 hardware/common/kicad/tools/check_strip_rgb.py
```

Il vérifie, sur les trois cartes à témoin : hauteur de carte = hauteur de zone de façade,
chaque axe de pot contre sa rangée, l'écart du témoin à l'axe de RV1, la marge cuivre/bord,
l'écart du trou de light guide et son enveloppe de tête M2 — pistes et vias compris.

Le dossier `review/` porte les rapports ERC et DRC à jour. `gerbers/` est ignoré par git ;
le régénérer avec :

```sh
CLI=~/Applications/KiCad/KiCad.app/Contents/MacOS/kicad-cli
$CLI pcb export gerbers --layers "F.Cu,B.Cu,F.Mask,B.Mask,F.Paste,B.Paste,F.Silkscreen,B.Silkscreen,Edge.Cuts" \
    --no-protel-ext --subtract-soldermask -o gerbers/ fx_returns_rgb.kicad_pcb
$CLI pcb export drill --format excellon --drill-origin absolute --excellon-units mm \
    --excellon-separate-th --generate-map --map-format gerberx2 -o gerbers/ fx_returns_rgb.kicad_pcb
$CLI pcb export pos --format csv --units mm --side both --use-drill-file-origin \
    -o gerbers/fx_returns_rgb-cpl.csv fx_returns_rgb.kicad_pcb
```

### État avant commande

| | |
|---|---|
| ERC / DRC / parité | 0 / 0 / 0 |
| connexions restantes | 0 |
| plan verso | un seul îlot, 100 % |
| cuivre flottant | aucun |
| rotations CPL | vérifiées, aucune correction |
| BOM | 2 lignes, LCSC renseignés |
| gerbers + perçage + CPL | générés |
| light guide | pièce imprimée, cotes figées par la carte |

**Reste à confirmer sur un premier exemplaire** : la référence exacte et la hauteur des
RK09L, le faisceau de nappe, et l'ajustement du light guide imprimé — c'est la seule pièce
dont la carte fige les cotes sans qu'un exemplaire ait encore été essayé.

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
| PCB 5 pcs | 3,61 € (offre) | 5,00 $ |
| Assemblage économique (8,18 + 1,53 + 40 joints × 0,0016 + 1 étendu × 3,07) | ≈ 12,8 $ | 29 $ (forfait) |
| Composants (0,09 $/carte) | 0,45 $ | ≈ 1 $ |
| **Total HT hors port** | **≈ 15 €** | **≈ 35 $ ≈ 31 €** |

Trois CMS par carte (une LED 1206 à quatre pastilles et deux 0805) : **la soudure à la main coûte moins que
l'assemblage** et n'engage aucun frais de chargement. À assembler seulement si la commande groupée absorbe
le réglage.

## Révision CEM (1er octobre 2026)

Spec `docs/superpowers/specs/2026-09-30-cem-pots-can-port-design.md` (§1–§2). C3–C5 : 100 nF 0805 au ras de la broche 2 de RV1–RV3 ; pads `MP` à GND en liaison pleine ; R1 33 Ω entre `DOUT_LED` (D1.4) et `DOUT` (J1.8). **Retour en assemblage JLCPCB** (6 CMS), empreinte LED standard. PCB mis à jour en place par `update_pcb_from_manifest.py --add`.
ERC 0, DRC 0, non-connectés 0, parité 0 ; BOM/CPL et gerbers régénérés (`export_jlcpcb.py`, `export_fab.py`).
