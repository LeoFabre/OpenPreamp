# Moses RGB-3 — 36 LED adressables en chaîne, CMS simple face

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

**Ce que porte la carte** : 36 XINGLIGHT **XL-3210RGBC-WS2812B** (LCSC C41413182, 3,2 × 1,0 mm, RGB
adressable à IC intégré, 5 mA/canal constant) aux centres exacts des fenêtres de la façade (mêmes
positions que RGB-2, baffle et façade inchangés), 6 × 100 nF 0805 (C49678) + 22 µF 1206 (C12891)
au recto, 5 pots RK09L, le toggle KILL, J1 IDC 2×8 au verso (traversant), 2 trous M2 de baffle,
3 fiduciaires. **Plus aucun driver, plus rien de CMS au verso** : assemblage économique simple face.

**Chaîne** : `DIN` (J1.7) → D1 … D18 (barre LEVEL, du bas vers le haut de la façade) → D19 … D36
(barre GR, du haut vers le bas) → `DOUT` (J1.8). `channel_map.csv` (`index, led, bar, segment`)
est le contrat firmware ; `power_budget.json` donne 0,553 A à 5 V pour 36 LED blanches.

**J1** (2×8, mate J10–J13 de la mère) : 1/3 +5V · 2/4/6/9/10 GND · **5 +3V3** (référence des
pots, permanent) · **7 DIN** · **8 DOUT** · 11–15 POT_MOS_1..5 · 16 TOGGLE. DIN et DOUT ont un
GND de chaque côté. Le +3V3 ne sert qu'aux pots ; les LED vivent sur le +5V seul.

**Cuivre** : 2 couches. Recto = LED, condensateurs, toutes les pistes ; verso = plan GND (et J1).
Le motif des LED est tracé à la règle par `route_vu_chain.py` — liaison Dk.4 → Dk+1.2 vers
l'aval, sortie +5V de la pastille 3 vers l'amont jusqu'à une épine de 0,5 mm à 2,5 mm du centre
côté DOUT, via GND à 1,7 mm sous la pastille 1 — parce que le brochage en ligne GND/DIN/VDD/DOUT
force cette topologie. L'A* de `strip_grid` route le reste (épines depuis J1.1/J1.3, condensateurs,
DIN/DOUT, pots, +3V3, toggle). Les condensateurs sont dans la bande libre x 31–34,5 mm entre les
pots et le corps du baffle (C1–C5) et sous les LED du bas (C6, C7). Règles 0,2 / 0,2 mm, via
0,6 / 0,3, bord cuivre 0,2 (les pattes MP des pots RV2/RV4 sont à 0,25 mm du bord par géométrie
de façade, comme en RGB-2).

**État (2026-09-30)** : ERC 0, DRC 0 (erreurs et avertissements), 0 non connecté, parité 0, plan
verso 100 %, `check_moses_rgb.py` PASS (chaîne de 36 lue dans le PCB = `channel_map.csv`,
36 centres de façade vérifiés), `check_fab_ready.py` : CMS recto seul, aucun polarisé au dos.
BOM/CPL JLCPCB : [`bom_jlcpcb.csv`](bom_jlcpcb.csv) (3 lignes, 1 étendue : la LED),
[`cpl_jlcpcb.csv`](cpl_jlcpcb.csv) — rotation 0° pour la XL-3210, dont l'empreinte JLCPCB
(EasyEDA C41413182) a les pastilles 1..4 de gauche à droite comme `nexus.pretty`.

## Régénération, routage et contrôles (RGB-3)

```sh
KPY=~/Applications/KiCad/KiCad.app/Contents/Frameworks/Python.framework/Versions/3.9/bin/python3
KCLI=~/Applications/KiCad/KiCad.app/Contents/MacOS/kicad-cli
T=hardware/common/kicad/tools ; D=hardware/main_module/pcb/moses_band_rgb
python3 $T/gen_moses_rgb.py --schematic                       # schéma, components.json, channel_map.csv, power_budget.json, .kicad_pro
$KPY   $T/update_pcb_from_manifest.py moses_band_rgb          # PCB existant : empreintes et nets au niveau du manifeste
$KCLI sch export netlist --format kicadxml -o $D/review/netlist.xml $D/moses_band_rgb.kicad_sch
caffeinate -i $KPY $T/route_vu_chain.py $D/moses_band_rgb.kicad_pcb
$KPY $T/fix_corners.py moses_band_rgb ; $KPY $T/trim_antennas.py --par-drc $D/moses_band_rgb.kicad_pcb
$KCLI pcb drc --schematic-parity --severity-error --severity-warning --format json -o $D/review/drc.json $D/moses_band_rgb.kicad_pcb
(cd $T && python3 check_moses_rgb.py)
$KPY $T/check_fab_ready.py moses_band_rgb ; $KPY $T/export_jlcpcb.py moses_band_rgb ; $KPY $T/export_fab.py moses_band_rgb
```

`gen_moses_rgb.py --pcb` régénère un placement neuf (il refuse un PCB existant) ; les fiduciaires et le
percage de light guide sont hors schéma et se recopient depuis la révision précédente avec
`copy_footprints.py`. Le routeur repart de zéro à chaque lancement : la carte est reproductible.

## Devis JLCPCB RGB-3, 5 cartes, assemblage économique, port France DDP (2026-09-30)

| | JLCPCB |
|---|---|
| PCB 5 pcs (52 × 94,6, 2 couches) | 3,52 € (7,04 € relevé à tort sur un zip à couches internes périmées, corrigé le 2026-10-05) |
| Assemblage simple face économique (43 CMS, 158 joints, 1 étendu (la LED)) | ≈ 13,8 $ (8 + 1,5 + joints × 5 × 0,0016 + 3 par code étendu) |
| Composants (prix JLCPCB unitaires, + 5 % d'attrition) | ≈ 21,7 $ |
| Port DHL Express DDP France (une fois pour toute la commande) | 20,19 € |

Part d'une commande groupée des sept cartes : voir [DAUGHTERS.md](../DAUGHTERS.md) pour le total TTC.

## Historique RGB-2 — ne décrit plus la carte

Les sections ci-dessous sont celles de la révision RGB-2 (LED à anode commune E6C1206RGBC3UDA, drivers IS31FL3236A / PCA9685, 4 couches, CMS deux faces), routée et chiffrée le 30 septembre 2026 mais jamais fabriquée. Elles restent parce que les mesures et les raisonnements (baffle, façade, pots, light guide, CPL, devis) valent encore ; les brochages, drivers, classes de nets et budgets qu'elles décrivent ne sont plus ceux de la carte.

### Moses RGB-2 — schéma, placement et routage

Révision active séparée de `../moses_band/`. Façade et axes mécaniques conservés.
36 LED EKINGLUX E6C1206RGBC3UDA, trois IS31FL3236A-QFLS2, quatre couches.
LEVEL = colonne gauche (D1–D18), GR = droite (D19–D36), conformément à la façade.
Drivers et passifs au verso pour dégager les cloisons du baffle au recto.
**Ne pas brancher sur la carte mère THT : J1 a un nouveau brochage.**

### Fichiers de revue

- [Schéma PDF](review/schematic.pdf), [recto](review/pcb_front.svg), [verso](review/pcb_back.svg).
- [ERC](review/erc.json) : zéro erreur/avertissement activé.
- [DRC](review/drc.json) : **zéro violation, zéro élément non connecté, zéro divergence
  schéma–PCB** après remplissage des zones. Routage terminé, pots re-routés après leur
  mise à 90° (2026-09-20, voir « Orientation des pots — pins au sud ») :
  **1031 segments (516 F.Cu, 515 B.Cu), 205 vias, 1592,4 mm de cuivre**. Les 108 canaux
  couleur, le bus I²C, les trois straps AD et l'alimentation sont tracés.
  La passe autoroutée qui a servi de point de départ (1304 segments, 19 nets non routés)
  est conservée pour mémoire dans
  [review/autoroute-reference.kicad_pcb](review/autoroute-reference.kicad_pcb).
  Le séquencement des rails, le courant de nappe, la thermique, l'ondulation du rail et
  les rotations du CPL ont été qualifiés ; voir « État avant commande ».
- [Contrôle structurel](review/structure.json) : 61 composants, 338 broches, 123 nets,
  108 canaux couleur, 36 centres de LED alignés sur la façade.
- [Table des canaux](channel_map.csv) : source d'intégration firmware, segment 0 en bas.
- [Budget calculé](power_budget.json) et [décisions / limites](../MIGRATION_CMS_RGB.md).

### J1 — IDC 2×8

Numéros de broches du symbole et de l'empreinte ; vérifier le repère de broche 1
sur le connecteur monté au verso avant de préparer la nappe.

| Broche | Signal | Broche | Signal |
|---:|---|---:|---|
| 1 | +5V | 2 | GND |
| 3 | +5V | 4 | GND |
| 5 | +3V3 | 6 | GND |
| 7 | SDA | 8 | SCL |
| 9 | SDB | 10 | GND |
| 11 | POT_MOS_1 (Release) | 12 | POT_MOS_2 (Attack) |
| 13 | POT_MOS_3 (Ratio) | 14 | POT_MOS_4 (Threshold) |
| 15 | POT_MOS_5 (Level) | 16 | TOGGLE (KILL vers GND) |

SDA/SCL : pull-ups locaux 2.2 kΩ vers +3V3. SDB : pull-down local 100 kΩ.
TOGGLE nécessite un pull-up côté mère. Les cinq potentiomètres de 10 kΩ sont
alimentés entre +3V3 et GND, leurs curseurs reviennent à la mère.
Les trois signaux numériques sont groupés, sans masse entre chaque signal.

Les anodes et VCC partagent +5V. **Contraintes encore à implémenter sur la mère** :
ne pas appliquer +3V3/SDA/SCL/SDB à un driver sans son +5V ; tenir compte des
démarrages, arrêts et alimentation USB seule. Les broches sont limitées à VCC+0.3V.
La présence d'un mux I²C ne protège pas automatiquement les autres signaux.

### Courant et couleurs

La fiche LED donne 1=G, 2=A, 3=R, 4=B (rév. 2.4 p.4, bloc de marquage `A13`, confirmé
par le symbole EasyEDA de `C375571` où seule la broche 2 est un « + »). Les triplets de
sorties sont donc **G/R/B**, pas R/G/B. Le CSV expose les couleurs pour éviter cette
confusion.
R1–R3 = **15 kΩ, 1 %** : 5.07 mA nominaux par couleur. Le blanc intégral donne
environ **0.575 A sous 5 V**, drivers compris (ICC typique). Le budget provisionné
est 0.691 A à 5.25 V ; ce n'est pas un maximum garanti, voir les hypothèses JSON.
La limite de la LED est **25 mA continus par puce** (rév. 2.4, Ta = 25 °C), avec une
dissipation plafonnée à 60 mW en rouge et 85 mW en vert et bleu — à 5,07 mA on est à
~10 mW et ~15 mW, soit un facteur 5. **Ne pas rétablir les anciens 3,3 kΩ** : ils
placeraient chaque puce autour de 23 mA, au ras de la limite absolue et sans marge
thermique une fois 36 LED allumées côte à côte.

### Contrat firmware à intégrer

| Circuit | Adresse 7 bits | Broche AD |
|---|---|---|
| U1 | 0x3C | GND |
| U2 | 0x3F | VCC |
| U3 | 0x3D | SCL |

Une branche de mux par afficheur, **une seule sélectionnée à la fois**. Les pull-ups
locaux des branches actives se retrouveraient sinon en parallèle et les mêmes
adresses répondraient ensemble. Dimensionner aussi les pull-ups en amont du mux.

Séquence prévue, à implémenter et tester dans le firmware :

1. Établir les alimentations dans l'ordre compatible avec les limites des broches,
   SDB bas ; sélectionner la branche, puis mettre SDB haut.
2. Pour chaque driver, écrire `0x00` au registre reset `0x4F`.
3. Écrire `0x01` au registre fréquence `0x4B` pour **22 kHz** (3 kHz par défaut).
4. Écrire 36 zéros à partir de `0x01` pour le PWM, et 36 valeurs `0x01` à partir
   de `0x26` pour activer les canaux au courant réglé par R-EXT.
5. Écrire `0x00` dans `0x25` pour transférer PWM et contrôle, puis `0x00` dans
   `0x4A` (autorisation globale) et `0x01` dans `0x00` (sortie du shutdown logiciel).
6. À chaque trame, écrire les 36 PWM depuis `0x01`, puis `0x00` dans `0x25`.
   Contrôler les ACK et laisser/replacer SDB bas en cas d'échec d'initialisation.

Le registre de transfert ne synchronise pas les trois circuits entre eux.
Le front montant SDB réinitialise l'interface I²C, **pas tous les registres**.
Ces circuits sont accessibles en écriture seulement : ne pas prévoir de lecture
de vérification des registres.

À 400 kHz, une trame complète des six cartes demande au minimum environ 17 ms
(PWM, transferts et sélection des branches, hors délais logiciels). À 50 Hz, le bus
serait donc occupé une grande partie du temps. Mesurer le bruit audio dans ce cas,
et limiter les écritures aux valeurs changées lorsque possible.

Source du contrat : [IS31FL3236A Rev. I](https://www.lumissil.com/assets/pdf/core/IS31FL3236A_DS.pdf).

### Règles de conception — dégagement en sortie de QFN

Le QFN-44 de l'IS31FL3236A porte des pastilles de **0,2 x 0,9 mm au pas de 0,4 mm** :
deux pastilles voisines sont donc distantes de **exactement 0,2 mm**. La règle de
dégagement de 0,2 mm commune à toutes les cartes du projet ne laisse alors
**aucune marge** dans la zone de sortie : chaque paire de pastilles et chaque piste
d'échappement tombe pile sur la règle, et c'est l'arrondi sous le micron qui décide
du verdict DRC. Freerouting l'interprète comme des violations insolubles dans une
géométrie verrouillée — elles restaient **constantes à 31 à chaque passe de chaque
configuration** — et n'ouvrait pas de canal de sortie hors des QFN.

Deux causes cumulées, mesurées et corrigées le 2026-09-18 :

1. **L'empreinte elle-même n'était pas sur une grille exacte.** Les pastilles étaient
   posées au pas de 0,3998 / 0,4001 mm au lieu de 0,4000, soit un écart de 0,1 µm —
   une résolution de règle DSN. 27 coordonnées étaient concernées. Toute la géométrie
   de l'empreinte est désormais alignée sur une grille de 1 µm, pas exact 0,4000 mm.
   Les constantes `.3999` / `.0001` que l'on trouvait dans les scripts d'amorce ne
   faisaient que recopier ce bruit : ne pas les réintroduire.
2. **Les nets fins n'avaient pas leur propre classe.** La classe `RGB signals`
   (108 canaux couleur + SDA/SCL/SDB + REXT) passe à **0,15 mm de dégagement,
   0,15 mm de piste, via 0,5/0,3 mm** : 0,15 + 0,15 = 0,30 mm dans un pas de 0,40 mm,
   soit 0,10 mm de marge réelle. L'alimentation et les lignes de potentiomètre
   gardent la règle maison 0,2 / 0,2 / via 0,6.

Les talons d'échappement de GND et +5V qui traversent le champ de pastilles sont
tracés à **0,15 mm** : à 0,2 mm leur écart à une pastille voisine valait exactement
la règle de 0,2 mm, donc ne passait que par égalité stricte.

`gen_moses_rgb.py` **réécrit désormais les règles du `.kicad_pro` à chaque exécution**
(`design_rules()`, idempotent), contrairement au PCB qu'il refuse d'écraser : sans cela
le dégagement de sortie reviendrait silencieusement aux 0,2 mm hérités du gabarit THT.

**Reste ouvert** : 16 paires restent *exactement* sur la règle de 0,2 mm — une pastille
GND ou +5V voisine d'une pastille de signal à l'intérieur du QFN. Le DRC passe (la
violation est stricte), mais la marge est nulle. Passer la classe `Default` à 0,15 mm
donnerait 0,05 mm de marge ; c'est un écart à la règle maison du projet, donc une
décision à prendre, pas un réglage à faire en passant.

### Orientation des drivers — quart de tour (2026-09-18)

Les trois QFN sont posés à **90°**. Les broches 36→44 (SDB, AD, +5 V, GND, R-EXT, SDA,
SCL) sont toutes groupées sur un seul côté du boîtier : l'orientation décide donc quel
paquet de sorties fait face à quelle colonne de LED. Mesure de la longueur de chevelu
totale (Manhattan, pastille driver → pastille LED, les 108 canaux) :

| rotation | longueur totale | moyenne / net | pire net |
|---|---|---|---|
| 0° | 1184,5 mm | 10,97 mm | 19,39 mm |
| **90°** | **911,6 mm** | **8,44 mm** | **17,64 mm** |
| 180° | 1122,0 mm | 10,39 mm | 20,04 mm |
| 270° | 1357,9 mm | 12,57 mm | 20,69 mm |

**−23 % à 90°.** Le raisonnement « à l'envers » (270°, pour mettre les sorties basses
face à la colonne gauche) donne le **pire** résultat : mesurer, ne pas déduire.

Effet secondaire utile : les broches d'alimentation et de contrôle regardent désormais
**vers le bas**, et les deux GND (17 et 39) tombent sur l'axe vertical du boîtier, d'où
une liaison directe au pad exposé. Comme les trois drivers sont empilés verticalement,
le bus monte de J1 vers U1, U2 puis U3 en prenant chaque circuit par en dessous.

Conséquence sur le placement : **R1–R3 se placent juste au sud de leur broche 40**, et
C1–C3 sont poussés à l'est pour leur laisser la place. La raison est le bus : les broches
du bas, d'ouest en est, sont `42=SCL (42,30) · 41=SDA (42,70) · 40=REXT (43,10) · 39=GND
· 38=+5V · 37=AD · 36=SDB`. Une résistance R-EXT placée à l'ouest oblige sa piste à
traverser SDA et SCL, donc à mettre des vias sur l'un ou sur l'autre. Placée au sud, la
piste descend tout droit et n'occupe que `x = 43,10..43,41` — elle **longe** le bus sans
jamais le croiser. R-EXT y gagne aussi en longueur : **5,75 → 2,78 mm**, ce qui est bon
pour une référence de courant. Le +5 V récupère un coude, sans conséquence sur un rail. **Le strap AD (broche 37) n'est pas amorcé**
sur les trois drivers : après rotation la rangée basse porte 11 broches au pas de
0,4 mm — 7 de contrôle plus les sorties 34, 35, 43 et 44 — et il n'y a pas la place d'un
via par couloir sans éventail. AD est un strap statique, il part avec le bus
(U1 → GND, U2 → +5 V, U3 → SCL).

### Affectation des canaux — colonne GR inversée (2026-09-18)

Le côté droit du QFN tourné à 90° parcourt la colonne GR **à l'envers** : le haut du
boîtier fait face à la LED la plus basse. Affecter les canaux dans l'ordre physique y
faisait donc se croiser les onze nets du côté. Mesure des paires en inversion, par côté
de boîtier, avant correction :

    GAUCHE   6/55      DROITE  46/55      HAUT  4/45      BAS  1/6

La colonne GR reçoit donc ses canaux dans l'ordre inverse (`slot = 5 - slot` pour
`column == 1`). Les quatre combinaisons ont été mesurées :

| LEVEL | GR | chevelu | croisements |
|---|---|---|---|
| normal | normal | 911,6 mm | 171 |
| **normal** | **inversé** | **739,7 mm** | **33** |
| inversé | normal | 1082,7 mm | 309 |
| inversé | inversé | 910,8 mm | 171 |

**−81 % de croisements, −19 % de chevelu.** La colonne LEVEL est déjà monotone :
l'inverser aussi dégrade nettement. Cumulé avec le quart de tour des drivers, le chevelu
passe de 1184,5 mm à 739,7 mm, soit **−37,6 %**.

⚠️ **`channel_map.csv` a changé** — c'est le contrat d'intégration firmware, et les
numéros de canal de la colonne GR ne sont plus dans l'ordre des indices de LED
(D31 → 34, D32 → 31, … D36 → 19 sur U3). Le firmware doit lire le CSV, pas déduire.

### Classes de nets

| classe | nets | isolation / piste | via | couleur |
|---|---|---|---|---|
| `Default` | alimentation, potentiomètres, TOGGLE | 0,2 / 0,2 mm | 0,6 / 0,3 | — |
| `RGB signals` | les 108 canaux couleur + R-EXT | 0,15 / 0,15 mm | 0,5 / 0,2 | — |
| `Bus I2C` | `SDA`, `SCL`, `SDB` | 0,15 / 0,15 mm | 0,5 / 0,2 | orange |

**Les quatre composants du +3V3 sont empilés à l'entrée du bus**, en x = 38,5 :
`R4 (y=72) · C7 (75) · R5 (78) · R6 (81)`.

Sur cette carte le **+3V3 n'alimente que J1 broche 5, R4, R5 et les cinq
potentiomètres — les drivers n'y touchent pas** — et il **n'a aucun plan**. Ses
consommateurs doivent donc rester près de la source.

R4/R5/R6 étaient à l'origine en x = 49, à l'opposé de J1 et dans la zone de la colonne
LED droite : 329 mm de liaisons cumulées vers J1, contre **47 mm** ici (−86 %).

**C7 est intercalée entre les deux pull-ups**, à 3,0 mm de chacune au lieu de 7,8 mm.
Elle était posée près des drivers, qui n'utilisent pas le +3V3 : elle n'y découplait
rien et encombrait le couloir au sud de U1. Les pull-ups sont la **seule charge
alternative** du rail — c'est leur commutation à 400 kHz qui a besoin de découplage
local, faute de quoi le courant remonte la nappe, qui est inductive. Les
potentiomètres, eux, sont des victimes et non des agresseurs : tout bruit sur le +3V3
se retrouve sur la tension de leurs curseurs, donc dans les valeurs lues par l'ADC.

Le bus a les mêmes règles électriques que les canaux couleur ; sa classe existe pour
l'**isoler à l'affichage** dans KiCad. Il dessert les trois drivers et se route en
premier, d'où l'intérêt de pouvoir le voir seul.

### Vias d'anode — colonne gauche (audit pré-routage, 2026-09-19)

Les deux colonnes ne sont **pas symétriques**. Sur la colonne GR (droite) la pastille
d'anode est côté extérieur, donc son via tombe hors de l'empreinte et ne gêne rien. Sur
la colonne LEVEL (gauche) l'anode est côté intérieur : un via posé à son ouest tombe
**entre l'anode et la pastille G**, et barre la seule ligne par laquelle G se rejoint.

    pastille G  x = 37,725   (bord est 38,20)
    via anode   x = 39,20    -> il ne restait que 0,30 mm a l'est
    anode       x = 40,275   (bord ouest 39,80)

**18 lignes d'accès à G sur 18 étaient obstruées.** Le via reste à x = 39,2 — cet axe est
à 1,0 mm à l'ouest des pastilles du QFN, alors que l'axe de l'anode viendrait s'y coller —
mais il descend de 2 mm dans l'intervalle inter-LED. Le talon part vers l'ouest **avant**
de descendre, sinon il passerait sur la pastille B qui partage l'axe de l'anode ; ce coude
est sur F.Cu, donc sans effet sur les traces G qui arrivent du QFN par B.Cu.

Résultat : **0 ligne obstruée sur 18**. La pile +3V3 descend de 1 mm (R4 y=73, C7 76,
R5 79, R6 82) pour laisser passer le via de D1.

#### Bus I²C — routé (2026-09-19)

    /SDA   81,4 mm   13 segments   0 via    B.Cu seul
    /SCL   86,9 mm   14 segments   4 vias   F.Cu + B.Cu
    /SDB   95,1 mm   16 segments   4 vias   F.Cu + B.Cu

Reproductible : `hardware/common/kicad/tools/route_i2c_moses_rgb.py`.

La topologie est dictée par deux mesures. Le **couloir ouest** (entre le bord est des
vias d'anode à 39,50 et les pastilles ouest du QFN à 40,51) ne fait que **0,56 mm
utiles** : il porte **une seule** piste large de 0,15 avec ses gardes, et surtout il ne
peut pas contenir à la fois un via de 0,5 mm et une piste qui passe à côté. SDA l'occupe
seul, d'où ses zéro via.

SCL et SDB passent donc sur **F.Cu dans le couloir central**. Là, les fenêtres libres
sont étroites : les vias thermiques (41,95 / 43,50 / 45,05) **et** les pastilles des
réservoirs (42,55 / 44,45) bloquent tout l'intervalle 41,4–45,6. Il ne reste que
`x < 41,4` et `x > 45,6`, d'où les voies retenues à **41,20 et 46,00**.

Les dérivations vers les broches sont étagées en y pour qu'aucune ne croise la descente
d'une autre : SCL rejoint sa broche par le nord (yc+3,6), SDA par le sud (yc+4,5).

**Les trois straps AD sont routés** (U1 → GND, U2 → +5 V, U3 → SCL). La broche 37 sort
dans un couloir de **0,4 mm** entre la descente du +5 V (43,90) et celle de SDB : le via
ne tient qu'en `x = 44,55`, et en **0,5 mm** — c'est une entrée d'adressage qui ne
véhicule aucun courant, le via signal suffit. Pour dégager cette place, la descente de
SDB part droit vers le sud avant d'obliquer : en diagonale directe elle coupait la
pastille 35.

#### Potentiomètres, +3V3 et TOGGLE — routés (2026-09-19)

Reproductible : `hardware/common/kicad/tools/route_pots_moses_rgb.py`.

Les cinq pots et J1 sont **traversants** : seules leurs pastilles font obstacle, pas
leurs corps — une piste passe sous un potentiomètre. En revanche chaque pot porte deux
**pastilles de fixation de 2 × 3 mm** sans net, faciles à oublier, et ce sont elles qui
bornent le couloir des curseurs : celle de RV5 à x = 20,00 et celle de RV3 à x = 24,00.

Le couloir n'est cependant étroit **qu'à leur hauteur**. Entre y 63 et 80, là où quatre
voies coexistent, il va jusqu'à J1. Les voies tiennent donc au **pas de 0,50 mm** —
0,30 mm d'écart pour des pistes de 0,20, quand la classe `Default` en exige 0,20. À
0,30 de pas il n'en restait que 0,10 et tout était en violation.

La voie qui bifurque le plus au **nord** est la plus à l'**est**, sinon elle couperait
celles qui continuent vers le sud. **RV5 ne prend pas de voie** : sa source est déjà à
hauteur de J1 et sa propre fixation barre la bande libre entre les deux dernières
rangées, il contourne donc par le sud.

L'épine **+3V3** passait à l'ouest de tous les pots (x = 3,5) et les alimentait par
l'est ; elle franchissait les cinq voies de curseur par un saut sur F.Cu. **TOGGLE était
sur F.Cu**, parce que sur le cuivre arrière il croisait la remontée de RV5 vers la
pastille 15 de J1.

⚠️ **Ces deux choix décrivent le routage d'avant la mise à 90° et sont à re-décider.**
Les cinq pots présentent désormais leurs trois broches au sud, sur une seule ligne
chacun : ils s'abordent donc tous par le sud, et la géométrie qui justifiait l'épine à
l'ouest comme le passage de TOGGLE en face avant n'existe plus. Le paragraphe est
conservé parce qu'il documente les contraintes de largeur de couloir, qui, elles,
restent vraies.

#### État du routage à ce jalon

Instantané **historique**, pris une fois l'infrastructure routée et avant les canaux
couleur — conservé parce qu'il documente l'ordre de travail. Pour l'état actuel, voir
l'en-tête du document et « État avant commande ».

    197 segments · 81 vias · 884 mm de cuivre
    DRC 0 violation · parité schéma 0 · 108 non-connectés

**Les 108 non-connectés étaient exactement les 108 canaux couleur.** Tout le reste — bus
I²C, straps AD, alimentations, potentiomètres, TOGGLE — était routé.

Les deux réserves ouvertes à ce jalon ont été traitées depuis :

- ~~**Aucun fiduciaire sur la carte.**~~ **Fait** — six fiduciaires 1 mm / ouverture
  2 mm, indispensables pour placer trois QFN au pas de 0,4 mm en automatique.
- **Les vias thermiques des QFN sont à côté du pad exposé, pas dedans** (pad ±1,225 mm,
  vias à ±1,55 mm). Toujours vrai et toujours volontaire — un via dans le pad exige
  d'être bouché et recouvert, sinon l'étain s'écoule à la refusion. Le calcul a été fait
  depuis et conclut que c'est suffisant : voir « Thermique des drivers ».

### Méthode de routage — une bande, puis réplication

Les trois bandes étant la même figure à 24 mm près et partageant le mappage de canaux
(indices de LED décalés de 6), seule la bande du **milieu (U2)** a été routée à la main.
Les deux autres en sont la copie translatée, par
`hardware/common/kicad/tools/replicate_band_moses_rgb.py` (+24 mm et indices −6 pour U1,
−24 mm et +6 pour U3), 336 éléments par bande.

**La bande U2 est donc la référence.** Toute retouche qui y sera faite devra être
répliquée de la même façon, sinon les trois bandes divergent.

Trois familles d'éléments ne sont **pas** périodiques et ont dû être reprises à la main
après réplication :

- **Le bus SDA/SCL/SDB**, qui monte tout droit devant les trois drivers. Il concentrait
  l'essentiel des conflits (`/SCL` 23 implications, `/SDA` 11).
- **Les straps AD**, qui fixent l'adresse I²C : `U1 → GND (0x3C)`, `U2 → +5 V (0x3F)`,
  `U3 → SCL (0x3D)`. ⚠️ Répliquer le +5 V copie le strap AD→+5V de U2 dans les deux autres
  bandes et crée un court-circuit +5 V/masse sur U1 et +5 V/SCL sur U3 — U3 prendrait
  l'adresse de U2. Piège associé : la broche 38 (+5 V) est à **x = 43,90** et le strap AD
  à **x = 44,30** ; ne supprimer que le second, sinon on coupe l'alimentation du driver.
- **C6**, condensateur de réservoir présent dans la seule bande U1.

Sur U3, **les deux broches du net `/SCL` sont obligatoires** : la 42 est l'entrée d'horloge
I²C, la 37 est AD straplée sur SCL pour obtenir l'adresse 0x3D. Elles sont reliées par un
pontage sur F.Cu à y = 15,80 qui passe sous les autres échappements. Ne pas le supprimer :
sans lui AD flotte, l'adresse devient indéterminée et peut entrer en collision avec un
autre driver sur la même branche du mux.

### Thermique des drivers

Le pad exposé des QFN fait 2,45 × 2,45 mm et **ne contient aucun via** : les vias
thermiques sont posés autour, dans l'anneau libre de 1,086 mm qui sépare le pad du bord
interne des pastilles périphériques. C'est délibéré — un via dans le pad exigerait un
bouchage résine avec recouvrement cuivré (option payante), et non bouché il ferait fuir
l'étain du pad à la refusion, ce qui assoit le boîtier de travers.

La chaleur passe donc par des bras de 0,6 mm puis les vias, ce qui ajoute une
constriction au chemin thermique :

| | vias | constriction |
|---|---|---|
| 4 vias droits seuls | 4 | 19,1 K/W |
| **U1 et U2** (4 droits + 3 diagonaux) | 7 | **11,7 K/W** |
| **U3** (4 droits + 2 diagonaux) | 6 | **13,5 K/W** |

U3 n'en a que deux parce que le bus SCL occupe une de ses diagonales. Le bras diagonal
est aussi un peu moins efficace que le droit (0,460 mm contre 0,325 mm de cuivre hors
du pad).

Températures de jonction estimées, ambiant 40 °C, limite typique 125 °C :

| scénario | avant | après |
|---|---|---|
| marge de planification, estimé (0,641 W) | 73 °C | **68 °C** |
| marge + enveloppe zéro-VF (1,209 W) | 103 °C | **94 °C** (U3 : 96 °C) |

Le second cas cumule deux hypothèses volontairement pessimistes — la marge de
planification **et** l'enveloppe zéro-VF, où toute la tension de sortie serait dissipée
dans le driver. Ce n'est pas une qualification thermique de la carte : θJA = 32,65 °C/W
vient d'un PCB d'essai JEDEC.

### Séquencement des rails — obligation de la carte mère

**Cette carte ne peut rien séquencer elle-même** : +5 V et +3V3 arrivent tous deux par J1.
Le mécanisme existe côté mère : un superviseur TPS3808G01 surveille le 5 V externe (pont
100 k/10 k, seuil 4,455 V, retard 20 ms) et maintient le TCA9548A en reset tant qu'il est
absent, donc les pull-ups des filles ne sont alimentés qu'après validation. Le README de
la carte mère précise toutefois que **cela ne vaut que pour le cas statique** : les
transitoires rapides de 5 V restent à mesurer.

Le cas fautif est **+3V3 présent, +5 V absent**. `SDA` et `SCL` sont alors tirés à 3,3 V
par R4/R5 alors que VCC = 0, ce qui fait conduire les diodes de protection vers VCC ;
sur U3, `AD` est straplé sur SCL et subit la même chose. `SDB` est tiré bas par R6, ce
qui est favorable (shutdown par défaut).

Le courant injecté est **borné par les pull-ups** : (3,3 − 0,7) / 2200 ≈ 1,2 mA par
ligne, soit ~2,4 mA dans le rail VCC commun — deux ordres de grandeur sous les seuils de
latch-up. L'I²C étant à drain ouvert, la carte mère ne peut pas forcer ces lignes haut :
les pull-ups sont la seule source.

C'est donc une violation formelle de la limite VCC+0,3 V, **bornée et non destructrice** ;
le driver se retrouve dans un état indéterminé, pas endommagé. ⚠️ **Ce sont les 2,2 kΩ
qui bornent le défaut** — les remplacer par des valeurs plus faibles augmenterait
proportionnellement le courant injecté.

### Conformité fabricant (JLCPCB, 4 couches / 1 oz)

Les règles « fab » du projet KiCad encodent désormais le plancher JLCPCB, séparément
des isolations de classe de nets qui restent notre intention de conception, plus stricte :

| Paramètre | JLCPCB | Carte | |
|---|---|---|---|
| Largeur de piste | 0,09 mm | 0,15 mm | ✅ |
| Isolation | 0,09 mm | 0,15 mm (4 points à 0,135) | ✅ |
| Perçage de via | 0,15 mm | 0,2 / 0,3 mm | ✅ |
| Bague annulaire | 0,15 mm | 0,15 mm | ✅ |
| Trou-à-trou | 0,2 mm | 0,2 mm | ✅ |
| Cuivre / bord | 0,2 mm | 0,5 mm | ✅ |

**Le dimensionnement des vias découle directement de cette contrainte.** Un via signal
0,5 / 0,3 ne donne qu'une bague de 0,10 mm et serait refusé : le perçage est donc à
**0,2 mm**, ce qui porte la bague à 0,15 mm sans agrandir la pastille — donc sans
re-router. Ce perçage reste au **tarif standard** parce que la pastille fait 0,5 mm :
JLCPCB ne surfacture un trou de 0,2 mm qu'en dessous de 0,45 mm de pastille. Les vias
d'alimentation gardent 0,6 / 0,3, soit la même bague de 0,15 mm sur un foret plus courant.

Le routage terminé ne présente **aucune violation** : toutes les isolations respectent la
règle de classe (0,15 mm sur les canaux et le bus, 0,2 mm sur l'alimentation), donc a
fortiori le plancher JLCPCB de 0,09 mm.

### Revue avant commande (2026-09-19)

Relecture critique du layout, sans modification. Ce qui a été vérifié et tient :

- **Plans intacts.** 4260 mm² d'un seul tenant sur In1 (GND) et In2 (+5 V), plus quelques
  îlots de 1 à 1,7 mm². Malgré 206 vias traversants, aucune fragmentation : les courants
  de retour ne détournent nulle part.
- **Brochage J1 sain.** Le groupe numérique (SDA 7, SCL 8, SDB 9) est encadré par des
  masses en 6 et 10, ce qui l'isole du +3V3 (5) et des cinq lignes de potentiomètre (11-15).
- Thermique et courant de nappe : voir les sections dédiées.

#### ⚠️ Ondulation du +5 V à 22 kHz

Les sinks sont commutés en PWM à 22 kHz, **et les canaux commutent bien en phase** : le
rail voit donc un créneau de 0,575 A. Ce n'est plus une hypothèse, c'est écrit dans la
fiche du composant (voir « Décalage de phase PWM » ci-dessous).

| réservoir | ondulation crête-à-crête |
|---|---|
| **22,6 µF (actuel)** — C4 22 µ + 6 × 100 n | **~289 mV**, soit 6 % du rail |
| +22 µF | 147 mV |
| +47 µF | 94 mV |
| +100 µF | 53 mV |

Fonctionnellement ce n'est pas bloquant : les sinks sont à courant constant, la luminosité
n'en dépend pas, et les drivers tiennent jusqu'à 2,7 V.

**Ce n'est pas un problème de bruit audio.** Cet ensemble est un contrôleur MIDI USB : le
5 V des VU est une alimentation externe régulée dédiée (voir le README de la carte mère,
« J1 reçoit le 5 V externe régulé »), sans masse commune avec un étage audio. La
conséquence réelle est un couplage possible vers les **cinq lignes analogiques de
potentiomètre** de la même nappe, donc une lecture ADC bruitée. C'est faible — le +5 V est
sur les broches 1 et 3, les potentiomètres sur 11 à 15, aux deux extrémités du connecteur,
avec une masse en 10 — et un filtre RC ou une moyenne en firmware l'absorbe.

La capacité inter-plans In1/In2 ne sauve rien : **156 pF**, négligeable à 22 kHz.

⚠️ **Le sujet redeviendra pertinent avec la future carte audio** si elle partage
l'alimentation ou la masse de ce contrôleur. Le créneau de 0,575 A à 22 kHz est alors une
contrainte d'entrée de sa conception, pas un défaut de celle-ci.

##### Décalage de phase PWM — tranché par la fiche (2026-09-19)

Il n'y en a pas. IS31FL3236A, rév. I du 14/10/2024, page 12, section « PWM FREQUENCY
SELECT », mot pour mot :

> *Because all the OUTx channels are synchronized, the DC supply will experience large
> instantaneous current surges when the OUTx channels turn ON. These current surges will
> generate an AC ripple on the power supply which cause stress to the decoupling
> capacitors.*

Les 36 sorties d'un driver montent donc **ensemble**. L'estimation de 289 mV reste valide
telle quelle — elle supposait déjà le pire cas, qui se trouve être le cas nominal. Le
lissage espéré n'existe pas : il n'y a rien à vérifier de plus, et si l'ondulation devient
gênante la seule voie est le réservoir.

##### ⚠️ Effet secondaire : bourdonnement piézoélectrique des MLCC

La même page enchaîne sur une conséquence qui n'avait pas été envisagée :

> *When the AC ripple is applied to a monolithic ceramic capacitor chip (MLCC) it will
> expand and contract causing the PCB to flex and generate audible hum in the range of
> between 20Hz to 20kHz.*

Les diélectriques de classe 2 — X5R et X7R — sont ferroélectriques, donc
piézoélectriques : le créneau de 0,575 A les fait vibrer mécaniquement et la carte
rayonne. **C4 est en X5R et C1–C3/C5–C7 en X7R**, exactement les types visés. Sur un
contrôleur posé sur scène à côté d'un micro, ce serait un vrai sifflement, pas une
curiosité de fiche technique.

Deux parades sont citées ; la carte en applique déjà une :

1. **Sortir la fondamentale de la bande audible** — registre `4Bh`, bit `D0` à 1, ce qui
   fait passer le PWM de 3 kHz (défaut) à 22 kHz. **C'est déjà le réglage retenu** : c'est
   l'étape 3 du « Contrat firmware à intégrer » ci-dessus, et c'est ce qui justifie les
   22 kHz de toute cette section. ⚠️ Cette étape n'est donc pas une optimisation de
   confort dont on pourrait faire l'économie : **sans elle la carte chante**, au sens
   propre, et le défaut est acoustique donc invisible à tout test électrique. Le
   composant repart à 3 kHz à chaque reset.
2. Choisir un type de condensateur qui ne fléchit pas (C0G/NP0, film, ou MLCC à
   terminaisons souples). Non retenu : à 22 µF, C0G n'existe pas en 1206, et le
   problème est déjà déplacé hors bande.

Réserve : la figure 8 de la même page donne la fréquence PWM réelle en fonction de VCC et
de la température — elle n'est pas fixe. À 5 V et 25 °C elle est bien autour de 22 kHz,
mais elle chute quand VCC baisse. Le rail des VU étant une alimentation régulée dédiée à
5 V, le cas est couvert ; ce serait à revoir si la carte devait tourner sur un rail mou.

#### Retours de signaux sur le plan +5 V

L'empilage est `F.Cu / In1 GND / In2 +5V / B.Cu`. Les **519 segments de B.Cu**, soit la
moitié du routage, ont donc In2 juste au-dessus : leur courant de retour circule dans le
plan **+5 V**, celui-là même qui porte la commutation des LED.

Ce n'est pas une erreur, c'est la conséquence normale de cet empilage. Mais retours de
signaux et commutation LED partagent un conducteur : combiné au point précédent, c'est le
mécanisme de couplage le plus plausible si les lectures de potentiomètre s'avèrent
instables.

#### Points de vigilance

- **MH1 et MH2 sont isolés** (aucun net). Pour un appareil audio c'est le choix
  conservateur — relier la carte au châssis par ses fixations créerait une boucle de
  masse. Signalé pour que ce soit un choix assumé, pas un oubli.
- **R1–R3 en 1 %** fixent le courant des LED via R-EXT. Une tolérance 5 % décalerait la
  luminosité entre les trois bandes, visible sur un vumètre. Ne pas laisser un
  approvisionnement « équivalent » les remplacer.

### Sorties de fabrication

Elles ne sont **pas versionnées** (`hardware/.gitignore`) : elles se régénèrent depuis le
`.kicad_pcb`, qui est la source. Depuis ce répertoire, avec `kicad-cli` dans le PATH :

```sh
mkdir -p gerbers
kicad-cli pcb export gerbers \
  --layers F.Cu,In1.Cu,In2.Cu,B.Cu,F.Mask,B.Mask,F.Silkscreen,B.Silkscreen,F.Paste,B.Paste,Edge.Cuts \
  --subtract-soldermask --no-protel-ext -o gerbers/ moses_band_rgb.kicad_pcb
kicad-cli pcb export drill --format excellon --excellon-separate-th \
  --generate-map --map-format gerberx2 -o gerbers/ moses_band_rgb.kicad_pcb
kicad-cli pcb export pos --format csv --units mm --side both \
  --use-drill-file-origin -o gerbers/moses_band_rgb-all-pos.csv moses_band_rgb.kicad_pcb
cd gerbers && zip moses_band_rgb-gerbers.zip *.gbr *.drl *.gbrjob
```

#### Périmètre de l'assemblage

**52 composants CMS** partent en assemblage automatique : 36 LED en face avant, 3 drivers
et 13 passifs au verso — donc du PCBA **double face**.

**7 pièces sont exclues du CPL** et se montent à la main : `RV1`–`RV5`, `SW1` et `J1`.
Les potentiomètres et l'inverseur doivent s'aligner avec les perçages de la façade, ce
qui se règle au montage final, pas par une machine.

#### Nomenclature — références LCSC (2026-09-19)

Le BOM est complet et versionné : [`bom_jlcpcb.csv`](bom_jlcpcb.csv). C'est lui la source
— `gerbers/` n'est pas suivi par git, donc une régénération des sorties de fab ne doit
pas emporter les références avec elle.

| repères | valeur | boîtier | LCSC | biblio | stock | PU |
|---|---|---|---|---|---|---|
| D1–D36 | LED RGB anode commune | 3,2 × 1,6 | `C375571` EKINGLUX E6C1206RGBC3UDA | **Extended** | 7 672 | $0,0607 |
| U1–U3 | IS31FL3236A-QFLS2-TR | QFN-44 5×5 | `C246443` Lumissil | **Extended** | 8 815 | $0,519 |
| C1–C3, C5–C7 | 100 n 50 V X7R ±10 % | 0805 | `C49678` YAGEO CC0805KRX7R9BB104 | Basic | 7,3 M | $0,015 |
| C4 | 22 µ **25 V** X5R ±10 % | 1206 | `C12891` Samsung CL31A226KAHNNNE | Basic | 574 k | $0,180 |
| R1–R3 | 15 k **±1 %** R-EXT | 0805 | `C17475` Uniroyal 0805W8F1502T5E | Basic | 341 k | $0,0028 |
| R4, R5 | 2k2 ±1 % pull-up I²C | 0805 | `C17520` Uniroyal 0805W8F2201T5E | Basic | 936 k | $0,0029 |
| R6 | 100 k ±1 % pull-down SDB | 0805 | `C149504` Uniroyal 0805W8F1003T5E | Basic | 2,5 M | $0,0033 |

**$4,03 de composants par carte**, soit ~$24 pour les six, hors PCB, assemblage et les
deux frais de référence Extended. Stock et prix relevés le 2026-09-19 et donc périmables ;
la bibliothèque Basic/Extended de JLCPCB bouge, à reconfirmer dans le panier.

Trois choses à savoir sur ces choix :

- **Tous les passifs sont Basic**, y compris le 22 µF 1206 — pas de frais de référence
  supplémentaire. Seuls la LED et le driver sont Extended, ce qui était inévitable.
- **C4 est en 25 V alors que le schéma annote 16 V.** C'est volontaire et sans risque :
  la pièce Basic est une 25 V, et une classe de tension supérieure sur un rail 5 V ne fait
  que réduire le déclassement en tension continue — on y gagne de la capacité utile. La
  valeur du schéma reste l'exigence minimale.
- **R1–R3 sont explicitement en ±1 %** : elles fixent le courant des LED via R-EXT. Une
  substitution « équivalente » en 5 % décalerait la luminosité d'une bande à l'autre, ce
  qui se voit immédiatement sur un vumètre. Ne pas laisser l'approvisionnement les
  remplacer.

⚠️ **Le stock LED est le point faible** : 7 672 pièces pour 36 par carte. C'est large pour
cette série, mais c'est une référence Extended peu profonde chez un fabricant unique. Pour
une deuxième série, revérifier la disponibilité avant de figer quoi que ce soit — et si
elle disparaît, c'est le boîtier *et* l'ordre des broches qu'il faut re-qualifier, pas
seulement la valeur.

#### Rotations du CPL — vérifiées (2026-09-19)

Le piège habituel est que la bibliothèque de JLCPCB oriente un boîtier autrement que
l'empreinte locale, et que l'écart ne se voit qu'après assemblage. Il a été levé en
comparant nos empreintes aux empreintes réelles de la bibliothèque JLCPCB/EasyEDA, tirées
de `easyeda.com/api/products/<LCSC>/components` — c'est-à-dire la donnée que la machine
utilise, pas une table de correction tierce.

**`C246443` (driver, QFN-44).** Empreinte JLC `QFN-44_L5.0-W5.0-P0.40-BL-EP`, 45 pastilles.
Les **45 positions sont identiques au micron près** aux nôtres, pad exposé compris —
comparaison exhaustive, pas un échantillon :

| pastille | JLCPCB | nexus.pretty |
|---|---|---|
| 1 | −2,000 / +2,386 | −2,000 / +2,386 |
| 11 | +2,000 / +2,386 | +2,000 / +2,386 |
| 12 | +2,386 / +2,000 | +2,386 / +2,000 |
| 22 | +2,386 / −2,000 | +2,386 / −2,000 |
| 33 | −2,000 / −2,386 | −2,000 / −2,386 |
| 44 | −2,386 / +2,000 | −2,386 / +2,000 |
| 45 (EP) | 0 / 0, 2,45 × 2,45 | 0 / 0, 2,45 × 2,45 |

Seule différence, et elle ne porte pas sur l'orientation : **les 8 pastilles d'angle**
(1, 11, 12, 22, 23, 33, 34, 44) sont chez nous des polygones entaillés là où JLCPCB pose
un rectangle 0,2 × 0,85. C'est sans conséquence — JLCPCB grave la carte et découpe le
pochoir à partir de **nos** gerbers ; son empreinte à elle ne sert qu'à orienter la pièce.

**`C375571` (LED RGB).** Empreinte JLC `LED-SMD_4P-L3.0-W1.5-TL-FD`. Les centres diffèrent
de 25 µm (±1,300/±0,550 chez JLC contre ±1,275/±0,525 chez nous — la nôtre suit à la
lettre le « Recommended Soldering Pad Design » d'Ekinglux : pastilles 0,95 × 0,75, pas
1,05, entrefer 1,60) mais **la numérotation occupe les mêmes quadrants** :

| | pastille 1 | 2 | 3 | 4 |
|---|---|---|---|---|
| position | haut-gauche | haut-droite | bas-gauche | bas-droite |
| fiche Ekinglux | `1G` | `2+` | `3R` | `4B` |
| net sur D1 | `/D1_G` | `/+5V` | `/D1_R` | `/D1_B` |

La fiche Ekinglux rév. 2.4 donne le brochage `1G · 2+ · 3R · 4B` en vue de dessus ; le
symbole EasyEDA confirme indépendamment que **seule la broche 2 est un « + »** et que les
1/3/4 sont des cathodes. Notre schéma est donc juste : anode commune sur la 2, et les
couleurs dans le bon ordre.

**Conclusion : aucune correction de rotation à appliquer**, ni sur la LED ni sur le
driver. L'écart de bibliothèque qui coûte cher est nul ici, parce que les deux empreintes
descendent de la même source. Le CPL exporté par KiCad part tel quel.

Deux précisions qui bornent ce que cette vérification couvre :

- **Les 36 LED sont toutes en face avant, à 0°.** C'est le cas sans ambiguïté possible :
  côté Top, la convention KiCad et celle de JLCPCB coïncident. Ce sont aussi les pièces
  les plus nombreuses et celles dont l'erreur ne se verrait qu'à l'allumage — elles sont
  donc hors de danger.
- ⚠️ **Il reste une inconnue sur les trois QFN, qui sont au verso à 90°.** Ce qui est
  vérifié, c'est que l'empreinte n'introduit aucun décalage ; ce qui ne peut pas l'être
  depuis ici, c'est la convention de JLCPCB pour l'angle d'une pièce **face arrière**
  (mesuré vu de dessous ou vu de dessus à travers la carte — les outils ne s'accordent
  pas). Les 13 passifs du verso sont non polarisés, donc indifférents ; seuls les QFN
  sont concernés, et un QFN-44 tourné d'un quart de tour met 44 broches sur de mauvais
  nets — carte morte, pas carte dégradée.

  **Cela se règle gratuitement et sans pari** : la prévisualisation du CPL dans le tunnel
  de commande JLCPCB affiche chaque pièce orientée sur le dessin de la carte, **avant tout
  paiement**, et on y fait pivoter une pièce à la souris sans rien re-téléverser. La revue
  DFM gratuite signale également ce type d'écart avant lancement.

  Planche de comparaison : [`review/rotation_check_qfn.svg`](review/rotation_check_qfn.svg)
  — la carte vue de dessus et vue du verso, plus U1 en gros plan dans les deux sens, avec
  la broche 1 en rouge et la rangée `SCL/SDA/REXT/GND` en orange. Elle est générée depuis
  le `.kicad_pcb`, donc elle suit la carte.

  Voici la cible, mesurée sur le `.kicad_pcb` — la broche 1 doit tomber à :

  | | centre du boîtier | **broche 1** |
  |---|---|---|
  | U1 | 43,500 / 60,000 | **41,114 / 62,000** |
  | U2 | 43,500 / 36,000 | **41,114 / 38,000** |
  | U3 | 43,500 / 12,000 | **41,114 / 14,000** |

  (coordonnées KiCad en mm, y vers le bas ; le CPL utilise l'origine du fichier de
  perçage et donne donc ces mêmes y en négatif.)

  Repère visuel équivalent : la broche 1 est **la première du côté ouest en partant du
  coin sud-ouest**, c'est-à-dire juste après la broche 44 en tournant le coin depuis la
  rangée sud qui porte `42=SCL · 41=SDA · 40=REXT · 39=GND` (voir « Orientation des
  drivers »). Elle est exactement à l'opposé diagonal de la broche 23. ⚠️ **Attention au
  sens de vue** : en vue de dessus cela met la broche 1 en bas-gauche du boîtier, mais
  vue du verso — celle sous laquelle on regarde naturellement une pièce montée au verso —
  le x est miroité et la même broche apparaît en bas-**droite**. Se fier aux coordonnées
  du tableau, qui ne se retournent pas. Ne pas lancer la production sans avoir regardé
  ces trois pièces.

### Reproduction des contrôles

Depuis la racine du dépôt, avec `kicad-cli` dans PATH et KiCad Python disponible
dans la variable `KICAD_PYTHON` :

```sh
python3 hardware/common/kicad/tools/gen_moses_rgb.py --schematic
"$KICAD_PYTHON" hardware/common/kicad/tools/gen_moses_rgb.py --pcb
cd hardware/main_module/pcb/moses_band_rgb
kicad-cli sch erc --severity-error --severity-warning --exit-code-violations --format json -o review/erc.json moses_band_rgb.kicad_sch
kicad-cli sch export netlist --format kicadxml -o review/netlist.xml moses_band_rgb.kicad_sch
kicad-cli pcb drc --severity-error --severity-warning --schematic-parity --refill-zones --format json -o review/drc.json moses_band_rgb.kicad_pcb
kicad-cli sch export pdf -o review/schematic.pdf moses_band_rgb.kicad_sch
python3 ../../../common/kicad/tools/check_moses_rgb.py
```

Exécuter les commandes KiCad séquentiellement pour éviter les conflits de verrou CLI.
Le DRC ici conserve volontairement les non-connexions dans son rapport ; son code de
sortie ne valide pas un état fabricable. Les règles ignorées sont listées dans les JSON.
Le contrôle structurel échoue si la netlist exportée et les broches du PCB divergent,
si un canal/couleur est mal affecté ou si un centre LED quitte sa fenêtre.

Le générateur `--pcb` reconstruit le placement depuis la carte THT et refuse désormais
d'écraser **tout PCB existant**, même sans pistes : le déplacement manuel de J1 est
ainsi protégé. Utiliser la mise à jour PCB depuis le schéma dans KiCad pour la carte
en cours. Pour une reconstruction de contrôle, donner `--output CHEMIN_NEUF` aux
deux étapes de génération, puis exécuter les contrôles dans ce nouveau répertoire.

### Orientation des pots — pins au sud (2026-09-20)

**Les cinq pots sont à 90°, c'est-à-dire leurs trois broches vers le sud.** C'est une
contrainte de façade, pas de routage. Ne pas la re-dériver depuis
`gen_daughter_pcb._choose_pot_rotation()`, dont les critères — « pastilles sur la carte »,
« broches loin du connecteur » — ignorent le bouton.

#### Pourquoi uniforme

Sur un bouton à **trou en D emmanché**, le trait indicateur est solidaire du méplat, lui
même solidaire du corps du pot : deux pots orientés différemment donnent deux traits qui
ne pointent pas pareil. Et l'échappatoire du bouton **à vis** n'en est pas une — la vis
est à un angle fixe du trait, donc selon l'orientation du corps elle tombe sur le méplat
ou sur le rond. Le méplat d'un axe Ø6 ne couvre qu'environ ±40° d'arc. Seul un bouton
**à collet** (serrage 360°) serait indifférent à l'orientation.

Cette carte était la seule du Main Module à déroger : `eq_block`, `eq_block_2band`,
`fx_returns`, `input_strip`, `vu_strip`, `vu_strip_rgb` et même la révision THT
`moses_band` sont toutes à 90°. La dérive venait d'une table d'angles en dur dans
`gen_moses_rgb.py` (90/180/0/180/270), aujourd'hui remplacée par un 90° constant.

#### Ce que ça a coûté : rien sur la carte

⚠️ **RV5 (Level) ne rentrait pas.** Ses trois pastilles tombaient exactement sur le bord
sud, avec 0,90 mm de débord. Pas un quasi-échec, une **égalité** : le bord était défini
par le rayon du cap medium (7,5 mm) et la rangée de broches du RK09L est elle aussi à
7,5 mm de l'axe.

La correction n'est **pas** d'agrandir la carte, mais de changer la règle de zone.
`pcb_zones()` bornait le sud des bandes Moses sur le **cap**, avec la justification
« leur IDC est plus large que le pot ». Cette justification tombe dès que le pot est
tourné broches au sud : ses pastilles sortent sous le bouton. C'est donc l'**empattement
du pot** qui borne la carte (`MOSES_POT_PIN_REACH` = 7,5 + 0,9 + 0,5 = 8,9 mm), et
Makeup/Kill remontent ensemble de 1,40 mm (`m_makeup_y` et `m_toggle_y` : 28,5 → 29,9).

Les deux effets se compensent exactement. Résultat vérifié :

| | avant | après |
|---|---|---|
| carte | 52,00 × 94,61 | **52,00 × 94,61** |
| jeu aux cartes Master/Booth VU | 2,00 mm | **2,00 mm** |
| jeu à la rangée EQ | 2,14 mm | **2,14 mm** |
| alignement Level / Kill | aligné | **aligné** (tous deux y = 85,71) |

#### Positions — attention à l'ancre

⚠️ **Ne pas faire ce déplacement en éditant le `.kicad_pcb` à la main.** L'empreinte
RK09L embarque **deux zones d'interdiction de cuivre**, et une zone interne d'empreinte
stocke son polygone en coordonnées **absolues** : changer le `(at ...)` en texte déplace
les pastilles mais laisse les zones sur place. Le symptôme est six `items_not_allowed`
(« zone interdite Copper Keep Out ») plus quatre `lib_footprint_mismatch` — vécu le
2026-09-20. Passer par `pcbnew` (`SetOrientationDegrees()` puis `SetPosition()`), qui
fait suivre toute la géométrie interne. L'interpréteur est
`~/Applications/KiCad/KiCad.app/Contents/Frameworks/Python.framework/Versions/3.9/bin/python3`.

⚠️ **L'ancre de `Potentiometer_Alps_RK09L_Single_Vertical` est la pastille 1, pas l'axe**
(l'axe est à +7,5 / +2,5 de l'ancre). Une rotation seule déplace donc l'axe du bouton :
il faut recalculer la position pour le figer. Le générateur le fait via
`place_footprint(..., ref_point='shaft')` ; à la main, `ancre = axe + (−2,5 ; +7,5)` à 90°.
`Toggle_NKK_MN11` n'a pas ce piège : son ancre **est** son axe (cercle F.Fab en 0,0).

| | axe (façade) | ancre à 90° | marge cuivre/bord |
|---|---|---|---|
| RV1 Release | 24,00 / 9,00 | 21,50 / 16,50 | +7,50 |
| RV2 Attack | 6,50 / 27,00 | 4,00 / 34,50 | +0,75 |
| RV3 Ratio | 24,00 / 45,00 | 21,50 / 52,50 | +18,25 |
| RV4 Threshold | 6,50 / 63,00 | 4,00 / 70,50 | +0,75 |
| RV5 Level | 15,25 / **85,71** | 12,75 / **93,21** | **+0,50** |
| SW1 Kill | 43,50 / **85,71** | 43,50 / 85,71 | +3,99 |

RV2 et RV4 à 0,75 mm du bord ouest, c'est leur patte de fixation ; ça passe la règle
maison de 0,5 mm, et la façade a un paramètre nommé pour ce cas (`eq_pcb_side_margin`).
RV5 est à 0,50 mm pile — **ne pas descendre son ancre sous 93,21** : à 93,25 on tombe à
0,46 mm et le DRC maison refuse (le plancher JLCPCB, lui, est à 0,2 mm).

### État avant commande (2026-09-19)

Fait : routage complet (DRC 0/0/0, parité schéma), vias thermiques, fiduciaires,
repères au verso, séquencement des rails, courant de nappe, thermique, ondulation du
rail, nomenclature LCSC complète, rotations du CPL vérifiées contre la bibliothèque
JLCPCB.

Reste avant de lancer la production :

0. ⚠️ **Re-router `+3V3`, `TOGGLE` et `POT_MOS_1..5`**, vidés par la mise à 90° des pots
   (2026-09-20). Puis refaire le remplissage des zones et relancer DRC + parité schéma :
   les rapports de `review/` datent d'avant. Les contraintes de couloir de la section
   « Voies de curseur » restent valables, mais les cinq pots s'abordent désormais tous
   par le sud.
1. **Regarder l'orientation de U1/U2/U3 dans la prévisualisation CPL** de JLCPCB — seul
   point non vérifiable depuis le dépôt (voir « Rotations du CPL »).
2. **Larmes de goutte** (`Édition → Larmes de goutte` dans KiCad) : action manuelle, non
   scriptable en ligne de commande.
3. **Reconfirmer stock et statut Basic/Extended** dans le panier — les relevés du BOM
   datent du 2026-09-19.
4. Régénérer les sorties de fabrication après 2., et y recopier
   [`bom_jlcpcb.csv`](bom_jlcpcb.csv).

Non qualifiés et assumés comme tels : la diffusion optique et le couplage vers l'audio,
qui dépendent de la façade et de la future carte audio, pas de ce PCB.

### Rotations du CPL pour JLCPCB (2026-09-30)

`cpl_jlcpcb.csv` est le fichier de placement à téléverser (le `-cpl.csv` des gerbers est l'export KiCad brut).
Règle appliquée, tirée du plugin officiel JLCPCB pour KiCad (Fabrication Toolkit, `process.py`) : face avant,
angle KiCad inchangé ; face arrière, **angle = 180° − angle KiCad**, puis correction d'empreinte. Les empreintes
de la LED C375571 et du driver C246443 sont identiques à celles de la bibliothèque JLCPCB (vérifié sur
`moses_band_rgb`, même méthode que la mère), donc correction nulle ; le motif `^QFN-` de la base du plugin ne
s'applique pas à notre nom d'empreinte `IS31FL3236A_QFN-44-1EP`. Les 0805/1206 sont non polarisés.

| Pièces | KiCad | CPL JLCPCB |
|---|---|---|
| D1–D36 (LED, face avant) | 0° | 0° |
| U1–U3 (QFN-44, face arrière) | 90° | **90°** (180 − 90) |

Cela lève l'inconnue laissée ouverte plus haut sur la convention face arrière ; la prévisualisation PCBA
reste le contrôle final, gratuit, avant paiement.

### Devis, 5 cartes, port France DDP (2026-09-30)

| | JLCPCB | PCBWay |
|---|---|---|
| PCB 5 pcs (52 × 94,6, 4 couches) | 7,04 € (offre 4 couches ≤ 100 × 100) | 31,16 $ |
| Assemblage **double face → standard** : 51,12 + 16,42 + 1 525 joints × 0,0016 + 2 étendus × 1,53 | ≈ 73 $ | 29 $ (forfait configurateur, prix final après revue) |
| Composants (4,11 $/carte au prix LCSC, 36 LED + 3 drivers) | ≈ 21 $ + casse | ≈ 25 $ |
| **Total HT hors port** | **≈ 90 €** | **≈ 85 $ ≈ 75 €** |

Le poste dominant est le réglage double face de JLCPCB (67,5 $). Une seule commande groupée avec la mère et
les autres filles partage le port (19,46 € DHL Express DDP par commande) ; le PCB seul, sans assemblage, revient
à 7,04 €.

## Révision CEM (1er octobre 2026)

Spec `docs/superpowers/specs/2026-09-30-cem-pots-can-port-design.md` (§1–§2). C8–C12 : 100 nF 0805 (C49678) au ras de la broche 2 de chaque pot (RV1–RV5), placés par `place_free.Placer` ; pattes de fixation des pots (pads `MP`, symbole `nexus:R_Potentiometer_MP`) à GND en liaison pleine ; R1 33 Ω (C17634) entre `DOUT_LED` (broche 4 de la dernière LED) et `DOUT` de J1. `route_vu_chain.py` route les nets à plusieurs membres en plus-proche-voisin depuis J1 et ponte les épines +5V.
ERC 0, DRC 0, non-connectés 0, parité 0 ; BOM/CPL et gerbers régénérés (`export_jlcpcb.py`, `export_fab.py`).
