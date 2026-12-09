# Master / Booth RGB-3 — une carte, une BOM, 37 LED adressables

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

**Ce que porte la carte** : 36 XL-3210RGBC-WS2812B (LCSC C41413182) sur les deux rangées LEVEL / GR
plus **D37, le témoin de statut Booth, monté sur toutes les cartes** (une seule BOM ; le firmware
Master la laisse éteinte), 6 × 100 nF 0805 + 22 µF 1206 dans la bande haute du recto (y 4–8 mm,
hors trous M2), 1 pot RK09L, J1 IDC 2×8 au verso, LG1 (light guide, perçage seul), 3 fiduciaires.
**Plus aucun driver, plus de R7–R9, plus rien de CMS au verso.**

**Chaîne** : `DIN` (J1.7) → D1 … D18 (LEVEL, segment 0 près du bouton → 17) → D19 … D36 (GR,
17 → 0, retour vers le bouton) → **D37** (statut) → `DOUT` (J1.8). Sur Booth, DOUT continue vers la
chaîne de statut de la mère (Input A–D, FX A–B) : **43 LED sur la ligne GP15**. `channel_map.csv`
a 37 lignes, la dernière `bar = status`. `assembly_variants.json` : rien de non-monté ;
`visual_index` reste `17 - segment` sur Booth (affaire de firmware).

**J1** : 1/3 +5V · 2/4/6/9/10/12–16 GND · **5 +3V3** (pot) · **7 DIN** · **8 DOUT** · 11 POT_VU_1.

**Cuivre** : 2 couches, recto tout, verso plan GND. Motif à la règle (`route_vu_chain.py`) : LED à
90°, épine +5V à 2,5 mm au-dessus de chaque rangée (y 15 et y 24), liaisons de chaîne entre les
LED, via GND sous chaque pastille 1 ; D37 et les raccords D18→D19, D36→D37, DIN, DOUT, +5V des
condensateurs et du pot par A*. Le light guide garde son keepout Ø 4,4 mm.

**État (2026-09-30)** : ERC 0, DRC 0, 0 non connecté, parité 0, plan verso 99 %,
`check_moses_rgb.py --board vu_strip_rgb` PASS (chaîne de 37, D37 en queue, 2 × 36 centres de
façade Master et Booth, axe du pot, LG1, trous, contour), `check_strip_rgb.py` (LG1 à +6,00 de
D37, jeu tête M2) conforme, `check_fab_ready.py` : CMS recto seul. BOM/CPL JLCPCB :
[`bom_jlcpcb.csv`](bom_jlcpcb.csv) (3 lignes, 1 étendue), [`cpl_jlcpcb.csv`](cpl_jlcpcb.csv)
(XL-3210 à 90°, aucune correction : l'empreinte JLCPCB a les pastilles 1..4 dans notre sens).

## Régénération, routage et contrôles (RGB-3)

```sh
KPY=~/Applications/KiCad/KiCad.app/Contents/Frameworks/Python.framework/Versions/3.9/bin/python3
KCLI=~/Applications/KiCad/KiCad.app/Contents/MacOS/kicad-cli
T=hardware/common/kicad/tools ; D=hardware/main_module/pcb/vu_strip_rgb
python3 $T/gen_vu_rgb.py --schematic                       # schéma, components.json, channel_map.csv, assembly_variants.json, .kicad_pro
$KPY   $T/update_pcb_from_manifest.py vu_strip_rgb          # PCB existant : empreintes et nets au niveau du manifeste
$KCLI sch export netlist --format kicadxml -o $D/review/netlist.xml $D/vu_strip_rgb.kicad_sch
caffeinate -i $KPY $T/route_vu_chain.py $D/vu_strip_rgb.kicad_pcb
$KPY $T/fix_corners.py vu_strip_rgb ; $KPY $T/trim_antennas.py --par-drc $D/vu_strip_rgb.kicad_pcb
$KCLI pcb drc --schematic-parity --severity-error --severity-warning --format json -o $D/review/drc.json $D/vu_strip_rgb.kicad_pcb
(cd $T && python3 check_moses_rgb.py --board vu_strip_rgb) ; python3 $T/check_strip_rgb.py
$KPY $T/check_fab_ready.py vu_strip_rgb ; $KPY $T/export_jlcpcb.py vu_strip_rgb ; $KPY $T/export_fab.py vu_strip_rgb
```

`gen_vu_rgb.py --pcb` régénère un placement neuf (il refuse un PCB existant) ; les fiduciaires et le
percage de light guide sont hors schéma et se recopient depuis la révision précédente avec
`copy_footprints.py`. Le routeur repart de zéro à chaque lancement : la carte est reproductible.

## Devis JLCPCB RGB-3, 5 cartes, assemblage économique, port France DDP (2026-09-30)

| | JLCPCB |
|---|---|
| PCB 5 pcs (94 × 30,5, 2 couches) | 3,52 € (7,04 € relevé à tort sur un zip à couches internes périmées, corrigé le 2026-10-05) |
| Assemblage simple face économique (44 CMS, 162 joints, 1 étendu (la LED)) | ≈ 13,8 $ (8 + 1,5 + joints × 5 × 0,0016 + 3 par code étendu) |
| Composants (prix JLCPCB unitaires, + 5 % d'attrition) | ≈ 22,2 $ |
| Port DHL Express DDP France (une fois pour toute la commande) | 20,19 € |

Part d'une commande groupée des sept cartes : voir [DAUGHTERS.md](../DAUGHTERS.md) pour le total TTC.

## Historique RGB-2 — ne décrit plus la carte

Les sections ci-dessous sont celles de la révision RGB-2 (LED à anode commune E6C1206RGBC3UDA, drivers IS31FL3236A / PCA9685, 4 couches, CMS deux faces), routée et chiffrée le 30 septembre 2026 mais jamais fabriquée. Elles restent parce que les mesures et les raisonnements (baffle, façade, pots, light guide, CPL, devis) valent encore ; les brochages, drivers, classes de nets et budgets qu'elles décrivent ne sont plus ceux de la carte.

### Master / Booth RGB-2 — une carte commune, deux exemplaires

Projet KiCad : `vu_strip_rgb.kicad_pro`. Schéma et placement vérifiés, **routée** (1 154 pistes, ERC 0, DRC 0, 0 non connecté au 2026-09-30 ; la mention « non routé » ci-dessous dans « Préparation du routage » décrit l'état antérieur).
La carte THT `../vu_strip/` reste la référence historique ; elle n'est pas écrasée.

### Implantation

- Contour **94 × 30.5 mm**, conservé et vérifié dans les zones Master et Booth.
- Deux rangées de 18 LED RGB rectangulaires EKINGLUX E6C1206RGBC3UDA, orientées
  à 90° dans les fenêtres verticales de 2 × 6 mm. Leurs centres viennent de la façade.
- D1–D18 = LEVEL, rangée haute ; D19–D36 = GR, rangée basse.
- Potentiomètre RV1 et deux fixations M2 alignés dans les deux emplacements.
- Trois IS31FL3236A et tous les passifs au verso, pour laisser le baffle libre au recto.
- Quatre couches : F.Cu/B.Cu pour les signaux, In1 GND, In2 +5V. Zones remplies.
- J1 : IDC 2×8 au verso, dans la réserve supérieure existante.

[Schéma PDF](review/schematic.pdf) · [Recto](review/pcb_front.svg) · [Verso](review/pcb_back.svg)

### Bloc VU partagé avec Moses

Le générateur réutilise le bloc électrique de `gen_moses_rgb.py` : mêmes LED,
drivers, R-EXT 15 kΩ / 1 %, découplage, adresses et limites d'alimentation.
La fonction commune d'export reçoit explicitement le chemin de sortie ; elle
n'écrit pas dans `moses_band_rgb` pendant la génération de Master/Booth.

| Circuit | Segments par rangée | LEVEL | GR | Adresse I²C 7 bits |
|---|---|---|---|---|
| U1 | 0–5, près du bouton | D1–D6 | D19–D24 | 0x3C |
| U2 | 6–11 | D7–D12 | D25–D30 | 0x3F |
| U3 | 12–17, loin du bouton | D13–D18 | D31–D36 | 0x3D |

L'index physique **0 est près du bouton** dans les deux exemplaires, 17 à gauche.
La direction visuelle des couleurs de la façade Booth est inversée : utiliser
`17 - segment` pour son dégradé, contre `segment` sur Master. Le câblage reste identique.
Les correspondances exactes sont dans [channel_map.csv](channel_map.csv).
Brochage LED : 1=G, 2=anode commune +5V, 3=R, 4=B. Triplets de sorties en **G/R/B**.

### LED de statut Booth

**D37 est la même LED que les 36 segments VU** — `C375571`, EKINGLUX E6C1206RGBC3UDA en
1206 CMS (changement du 2026-09-21, elle était en RGB 3 mm traversant).

La raison : **aucun RGB traversant 4 broches en 3 mm n'existe en pièce documentée.**
Kingbright, LCSC, Mouser et Digi-Key ne catalguent que du 5 mm (T-1 ¾) ; les « 3 mm RGB
4 broches » sont des pièces de marché sans fabricant ni fiche. L'empreinte reposait donc
sur un brochage supposé, et la vérification l'avait trouvé **faux** (le commun est sur le
deuxième fil, pas le quatrième). Réutiliser la LED déjà sourcée supprime le problème à la
racine : **une seule référence de LED pour toute la carte**, rotation CPL et brochage déjà
vérifiés contre la fiche Ekinglux, et un frais de référence Extended en moins.

Mécaniquement c'est cohérent — la carte pose déjà 36 LED CMS derrière une ouverture de
façade. Le perçage Ø3 devient une lucarne au lieu d'un passage de light-pipe.
⚠️ **À vérifier au montage** : il n'y a plus de dôme qui vient affleurer la plaque, la LED
est à plat sur le PCB. Il faudra sans doute la même logique de baffle que les segments VU,
sinon le témoin paraîtra terne et diffus.

#### Conséquence : le sens de pilotage s'inverse

`C375571` est à **anode commune**. L'anode part sur **+3V3** — pas +5V : une ligne de J1
qui remonterait à 5 V au repos n'est pas sûre pour un RP2040. Les trois cathodes vont aux
résistances série, et **la mère TIRE vers la masse au lieu de fournir** (niveau bas =
allumé). C'est l'inverse de la note précédente sur J1 13–15.

| | pastille | net |
|---|---|---|
| anode commune | 2 | `+3V3` |
| vert | 1 | `STATUS_LED_G` → R8 → `STATUS_G` |
| rouge | 3 | `STATUS_LED_R` → R7 → `STATUS_R` |
| bleu | 4 | `STATUS_LED_B` → R9 → `STATUS_B` |

#### ⚠️ R7–R9 à 220 Ω, et une limite qui ne se contourne pas

Avec les Vf de la fiche Ekinglux et un rail de 3,3 V :

| | Vf min/typ/max | courant min/typ/max |
|---|---|---|
| rouge | 1,80 / 2,00 / 2,40 V | 4,1 / **5,9** / 6,8 mA |
| vert | 2,70 / 2,90 / 3,30 V | **0,0** / 1,8 / 2,7 mA |
| bleu | 2,70 / 2,90 / 3,30 V | **0,0** / 1,8 / 2,7 mA |

**Le Vf maximum du vert et du bleu égale le rail.** Au pire cas de tri ils ne s'allument
pas, et *aucune valeur de résistance n'y change quoi que ce soit* — c'est une limite du
3,3 V, pas du composant ni du dimensionnement. Le problème existait déjà avec la 3 mm
traversante (tout bleu/vert InGaN a un Vf de 2,7 à 3,4 V) ; il n'avait simplement jamais
été chiffré. Les 1 kΩ d'origine donnaient 0,40 mA typique en vert et bleu, soit 2 % du
courant nominal : 220 Ω rend le témoin réellement visible au cas typique.

L'équilibre des couleurs se règle **en PWM côté mère** : à courant égal le vert de cette
LED est 5 à 7 fois plus lumineux que le rouge et le bleu (800–1500 mcd contre 100–200).

| Montage | Population |
|---|---|
| Booth | Tous les composants, D37 et R7–R9 compris |
| Master | D37 et R7–R9 non montés |

[assembly_variants.json](assembly_variants.json) décrit ces options d'assemblage.
Le schéma standard représente **Booth entièrement peuplé** ; les exclusions Master
doivent être appliquées au BOM/placement d'assemblage. Ce JSON ne configure pas à lui
seul les variantes natives de KiCad.

### J1 — nouveau brochage, incompatible THT

Les dix premières broches sont communes à Moses RGB ; les six suivantes sont
propres à Master/Booth. **Une nappe Moses complète n'est pas interchangeable.**

| Broche | Signal | Broche | Signal |
|---:|---|---:|---|
| 1 | +5V | 2 | GND |
| 3 | +5V | 4 | GND |
| 5 | +3V3 | 6 | GND |
| 7 | SDA | 8 | SCL |
| 9 | SDB | 10 | GND |
| 11 | POT_VU_1 | 12 | GND |
| 13 | STATUS_R | 14 | STATUS_G |
| 15 | STATUS_B | 16 | GND |

Le budget +5V est celui du VU : environ 0.575 A nominal par carte au blanc intégral,
0.691 A dans le scénario provisionné (non garanti), voir [power_budget.json](power_budget.json).
Sur +3V3, ajouter le potentiomètre de 10 kΩ et la LED de statut sur Booth.
Le budget partagé exclut ce rail et les circuits de la mère.

La mère doit encore fournir les deux branches de mux I²C, le séquencement des rails,
la lecture du potentiomètre et les commandes de statut Booth. Les règles de mise
sous tension et d'initialisation 22 kHz figurent dans le
[contrat commun documenté sur Moses](../moses_band_rgb/README.md).
Ne pas connecter cette carte à J14/J15 de la mère THT actuelle.

### Préparation du routage (2026-09-20)

Terrain préparé avant de tracer le moindre segment, en reprenant ce que le routage de
`../moses_band_rgb/` a coûté à apprendre. État actuel : **0 segment, 0 via**, DRC
**0 violation, 0 divergence schéma–PCB**, 202 non-connectés (= la carte entière).

#### Les deux pièges de Moses, et où ils en sont ici

1. ✅ **Empreinte QFN hors grille — corrigé.** Les pastilles étaient au pas de
   0,3998 / 0,4001 mm au lieu de 0,4000. Cet écart de 0,1 µm, à la résolution d'une règle
   DSN, rendait les sorties de QFN insolubles pour Freerouting, bloqué à 31 violations
   constantes. Les empreintes ont été mises à jour depuis la bibliothèque : **pas mesuré
   0,4000 exact**, et les 3 `lib_footprint_mismatch` ont disparu.
2. ✅ **Classes de nets absentes — corrigé.** Le projet n'avait que `Default` à
   0,2 / 0,2 mm, soit exactement zéro marge dans un pas de 0,4 mm (deux pastilles voisines
   sont distantes de 0,2 mm pile). `design_rules()` de `gen_moses_rgb.py` a été appliqué :

   | classe | nets | dégagement | piste | via |
   |---|---|---|---|---|
   | `RGB signals` | **111** (108 canaux + 3 REXT) | 0,15 | 0,15 | 0,5 / 0,2 |
   | `Bus I2C` | 3 (SDA, SCL, SDB) | 0,15 | 0,15 | 0,5 / 0,2 |
   | `Default` | 10 (alim, pot, statut) | 0,2 | 0,2 | 0,6 / 0,3 |

   Plus le plancher de fabrication JLCPCB (`min_clearance` 0,09, bague 0,15,
   perçage 0,2, trou-à-trou 0,2, cuivre/bord 0,2), distinct des dégagements de classe
   qui restent notre intention de conception, plus stricte.

   ⚠️ `gen_vu_rgb.schematic()` passe par `rgb.write_schematic()`, qui réapplique
   `design_rules()` à chaque exécution : la correction ne peut plus se perdre. Le projet
   datait simplement d'avant son ajout.

   Les six nets `STATUS_*` **restent en `Default` à dessein** : ils ne sortent pas d'un
   QFN mais vont de J1 aux résistances R7–R9 puis à D37. Vérifié broche par broche.

#### Orientation des drivers — 0°, appliqué

Même méthode que sur Moses : longueur de Manhattan cumulée des 108 canaux, pastille
driver → pastille LED, en faisant tourner les trois QFN autour de leur centre.

| rotation | rangée 2 normale | rangée 2 inversée |
|---:|---|---|
| **0°** *(retenue)* | **911,6 mm** | 1082,7 mm |
| 90° *(d'origine)* | 1184,5 mm | 1153,3 mm |
| 180° | 1357,9 mm | 1186,0 mm |
| 270° | 1122,0 mm | 1153,3 mm |

**Les trois drivers sont passés de 90° à 0°**, ce qui retire **23 %** de longueur de canal
(1184,5 → 911,6 mm) avant même d'avoir tracé un segment. Rotation pure autour de l'ancre,
qui est le centre du boîtier (pad exposé à 0,0) : les trois centres restent en
(12 / 36 / 60 ; 22). Vérifié après coup — longueur mesurée 911,6 mm, DRC 0 violation,
parité schéma 0, pastilles de QFN à 5,51 mm du bord le plus proche.

Contrairement au RK09L, cette empreinte **ne porte aucune zone interne**, donc la rotation
en texte aurait été sans danger ; elle a quand même été faite avec `pcbnew`, par principe.

La méthode est validée : appliquée à Moses terminé, elle retrouve 739,7 mm à 90°, qui est
bien la rotation retenue et son minimum.

**En revanche l'inversion de la rangée 2 n'aide pas ici** — elle dégrade même l'optimum
(911,6 → 1082,7). C'est une différence réelle avec Moses, où la même astuce faisait
911,6 → 739,7 mm et ramenait les croisements de 171 à 33 : cette carte est la figure de
Moses tournée d'un quart de tour, et la symétrie qui rendait l'inversion payante ne se
transpose pas. **Ne pas recopier `channel_map.csv` de Moses en espérant le même gain.**

Contrepartie assumée : à 0° les broches de contrôle
(SDA/SCL/REXT/GND/+5V) regardent toutes vers l'**ouest**, alors que le bus arrive de J1
au nord-est et chaîne U1 → U2 → U3 vers l'ouest. À 180° elles regarderaient l'est, face
au bus. Mais ça ne concerne que 3 nets contre 108 canaux, et 180° coûte 446 mm de plus :
l'arbitrage n'est pas serré.

#### Affectation des canaux — réorganisée (2026-09-20)

L'affectation héritée de Moses comptait **267 croisements de chevelu, dont 219 sur la
seule rangée NORD**. La rangée SUD, à 48, était déjà au niveau de Moses. Ce déséquilibre
n'est pas géométrique — les 36 LED sont toutes à 90°, comme les 36 de Moses sont toutes
à 0°, et les deux cartes ont la même asymétrie entre leurs deux rangées. La cause est que
l'affectation suit l'**indice des LED**, qui court d'est en ouest (D13 en x = 22, D18 en
x = 2) : au sud ce sens coïncide par hasard avec le balayage des sorties autour du
boîtier, au nord il est à contresens et chaque canal traverse le faisceau entier.

`VU_CHANNELS` dans `gen_vu_rgb.py` remplace la formule de Moses. Résultat mesuré :

| | total | rangée HAUT | rangée BAS | chevelu |
|---|---:|---:|---:|---:|
| héritée de Moses | 267 | **219** | 48 | 911,6 mm |
| **réorganisée** | **21** | **9** | **12** | 814,0 mm |

**−92 % de croisements.** Les trois drivers reçoivent la **même** table, la figure étant
invariante par translation — chaque driver est au barycentre exact de ses douze LED.

Deux leviers, et le second vaut les deux tiers du gain à lui seul :

1. **Le sens de parcours de la rangée nord**, inversé par rapport à l'indice des LED.
   C'est l'équivalent du `slot = SEGMENTS_PER_BAND - 1 - slot` de Moses, transposé de la
   colonne GR à la rangée nord.
2. **L'ordre des couleurs dans chaque triplet**, laissé libre. Les trois pastilles d'une
   LED sont à des positions fixes ; si l'ordre ne suit pas, les trois fils d'une même LED
   se croisent entre eux. Sans ce levier on plafonne à 69 croisements au lieu de 21.
   Aucune conséquence firmware : `channel_map.csv` expose déjà les couleurs explicitement.

⚠️ **Les deux rangées tournent en sens opposés, et c'est la solution, pas le problème.**
Forcer le même sens aux deux fait passer de 7 à **57 croisements par driver** (21 → 171).
Les sorties font le tour du boîtier dans un sens cyclique unique et les deux rangées sont
de part et d'autre : un parcours cyclique en traverse forcément une d'ouest en est et
l'autre d'est en ouest. Aucun effet visuel — le sens de lecture du vumètre est porté par
la numérotation des LED (D1 et D19 tous deux en x = 70, côté bouton), pas par l'ordre des
sorties, et le firmware lit `channel_map.csv` sans rien supposer.

⚠️ **`channel_map.csv` a changé** — c'est le contrat d'intégration firmware. `D1_G` passe
du canal 1 (registre PWM 0x01) au canal 14 (0x0E), et ainsi de suite pour les 108.

Contrôles après application : **DRC 0 violation, parité schéma 0, ERC 0**, 108 pastilles
de driver réaffectées, chaque driver utilisant OUT1–OUT36 exactement une fois.

#### Placement des passifs — audit (2026-09-21)

| | mesure | verdict |
|---|---|---|
| C1/C2/C3 → pastille VCC du driver | 2,52 mm | bon |
| R1–R3 → broche R-EXT du driver | 7,65 mm | acceptable : nœud continu, aucun courant commuté n'y circule |
| R7–R9 → D37 | 3,3 / 5,7 / 6,8 mm | bon : limitation série, position non critique |
| **C7 → pull-ups I²C** | **était à 33–38 mm** | ❌ **corrigé** |

⚠️ **C7 était à l'autre bout de la carte** — (82,0 ; 13,5), près de J1 et du bloc statut,
alors que R4 et R5 sont en (45 ; 5) et (50 ; 5). À 33–38 mm elle ne découplait rien.

C'est exactement le défaut que Moses avait corrigé chez lui : *« Elle était posée près des
drivers, qui n'utilisent pas le +3V3 : elle n'y découplait rien. Les pull-ups sont la
seule charge alternative du rail — c'est leur commutation à 400 kHz qui a besoin de
découplage local, faute de quoi le courant remonte la nappe, qui est inductive. »* Le
raisonnement vaut ici à l'identique, et RV1 est en plus sur ce rail : tout bruit du +3V3
se retrouve sur la tension de son curseur, donc dans la lecture ADC.

**C7 déplacée en (47,5 ; 2,5)** : 3,54 mm de R4 et 3,54 mm de R5, symétrique. Moses est à
3,00 mm, mais ses trois boîtiers sont empilés **latéralement** ; ici R4/R5/R6 forment une
rangée bout à bout, et un 0805 intercalé à 2,5 mm dans l'axe fait se chevaucher pastilles
et courtyards — vérifié, 6 violations. Le décalage perpendiculaire est la bonne réponse.

### Sorties de fabrication

Non versionnées (`hardware/.gitignore`) : elles se régénèrent depuis le `.kicad_pcb`.
Depuis ce répertoire, avec `kicad-cli` dans le PATH :

```sh
mkdir -p gerbers
kicad-cli pcb export gerbers \
  --layers F.Cu,In1.Cu,In2.Cu,B.Cu,F.Mask,B.Mask,F.Silkscreen,B.Silkscreen,F.Paste,B.Paste,Edge.Cuts \
  --subtract-soldermask --no-protel-ext -o gerbers/ vu_strip_rgb.kicad_pcb
kicad-cli pcb export drill --format excellon --excellon-separate-th \
  --generate-map --map-format gerberx2 -o gerbers/ vu_strip_rgb.kicad_pcb
kicad-cli pcb export pos --format csv --units mm --side both \
  --use-drill-file-origin -o gerbers/vu_strip_rgb-all-pos.csv vu_strip_rgb.kicad_pcb
cd gerbers && zip vu_strip_rgb-gerbers.zip *.gbr *.drl *.gbrjob
```

Les CPL se dérivent de `all-pos.csv` en retirant RV1, J1 et les trous de fixation
(traversants, montés à la main), et pour la variante Master D37 et R7–R9 :
**56 composants CMS pour Booth, 52 pour Master**. Recopier aussi les deux BOM.

#### Reste à faire avant de router

- ~~Aucun fiduciaire sur la carte.~~ **Fait (2026-09-20) — six, trois par face.**
  Une machine de placement ne sait pas où est la carte : elle connaît son plateau, mais
  la carte y est posée à ±0,3 mm près et le PCB sort de gravure avec sa propre tolérance.
  Le fiduciaire est une pastille de cuivre nu Ø1 mm sans net, ouverture de masque Ø2 mm,
  que la caméra cherche pour en déduire translation, rotation et dilatation réelles. Deux
  suffisent pour la rotation et l'échelle, trois lèvent l'ambiguïté de retournement — et
  il en faut de chaque côté assemblé, la carte étant retournée entre les deux passes.
  Sur un pas de 0,4 mm c'est ce qui sépare un QFN posé droit d'un QFN décalé d'une
  demi-pastille.

  | | recto (F.Cu) | verso (B.Cu) |
  |---|---|---|
  | FID1 / FID4 | 3,5 / 3,5 | 3,5 / 3,5 |
  | FID2 / FID5 | 90,5 / 3,5 | 90,5 / 12,5 |
  | FID3 / FID6 | 3,5 / 23,0 | 3,5 / 26,5 |

  Triangles d'aire 848 et 1000 mm², **non symétriques par rotation de 180°** : un panneau
  posé à l'envers est détecté. Les positions **diffèrent entre les deux faces**, comme sur
  Moses : le troisième point doit fuir J1 au verso et D36 au recto. Elles sortent d'une
  recherche sur grille de 0,5 mm maximisant l'aire du triangle, avec les courtyards réels
  lus par `pcbnew` — un parseur de texte en rate (ceux de J1 et D36 notamment), et les
  deux premières tentatives ont produit des `courtyards_overlap`.

  Attributs `board_only exclude_from_pos_files exclude_from_bom` : ils ne sortent ni dans
  le CPL ni dans la BOM, rien n'étant posé dessus. `check_moses_rgb.py` les ignore aussi,
  d'où 60 composants au lieu de 66.
- ~~Vias thermiques~~ et ~~découplage~~ : **faits (2026-09-20)**, voir ci-dessous.

### Vias thermiques et découplage (2026-09-20)

#### Vias thermiques — 8 par QFN, autour du pad, jamais dedans

⚠️ **Aucun via ne traverse le pad exposé.** Un via dans le pad exige un bouchage résine
avec recouvrement cuivré (option payante) ; non bouché, il fait fuir l'étain à la
refusion et le boîtier s'assoit de travers. Les vias sont donc posés dans l'anneau libre
entre le pad exposé (2,45 × 2,45 mm, demi-côté 1,225 mm) et le bord interne des pastilles
périphériques (2,086 mm du centre).

Motif repris de Moses : huit vias **0,6 / 0,3 mm** sur `/GND` à **1,55 mm du centre** —
quatre au milieu des côtés, quatre en diagonale — chacun relié au pad exposé par un
**bras de 0,6 mm** sur B.Cu. Le bord de via tombe à 1,25 mm du centre, soit 0,025 mm du
bord du pad, et à 0,236 mm des pastilles périphériques : au-dessus de la règle de 0,2 mm.

**Huit par QFN ici contre six ou sept sur Moses**, où les échappements avaient pris deux
coins. C'est possible parce qu'au pas de 0,4 mm **aucune piste ne passe entre deux
pastilles** (0,15 + 0,15 + 0,15 = 0,45 > 0,40) : tous les échappements sortent vers
l'extérieur et l'anneau intérieur reste libre. Si le routage finit par réclamer un coin,
supprimer le via concerné — c'est ce qui est arrivé sur Moses.

#### Découplage — la boucle, pas seulement le condensateur

Les sept condensateurs existaient déjà, hérités de `rgb.components()`, et leur placement
était bon : **C1/C2/C3 sont à 2,52 mm de la pastille VCC de leur driver**. Ce qui manquait
était leur liaison aux plans — un condensateur non relié ne découple rien.

| | |
|---|---|
| C1, C2, C3 | 100 n, un par driver, à 2,52 mm de la pastille VCC |
| C4 | réservoir 22 µF |
| C5, C6 | 100 n répartis, à 6,49 mm |
| C7 | 100 n sur `/+3V3`, près des pull-ups I²C |

Posé : **deux vias 0,6/0,3 par condensateur** (C1–C6), sortant dans l'axe du boîtier à
1,2 mm de la pastille, qui rejoignent In1 (`GND`) et In2 (`+5V`). Puis la boucle locale :

- **VCC du driver → 100 n : 3,81 mm de piste**, sortie plein ouest à la hauteur de la
  pastille 38 puis descente sur le condensateur. L'ouest est la face libre du boîtier à
  0° — zéro canal, seulement les cinq broches de contrôle.
- **GND du driver → plan** : les pastilles 39 (ouest) et 17 (est) tombent exactement à la
  hauteur des vias thermiques médians, à 0,99 mm. Une piste droite de 0,99 mm suffit, et
  le retour se fait par le plan In1 — la boucle la plus courte possible.

C7 reste à router : `/+3V3` n'est pas un plan sur cette carte, il faut le tirer depuis J1.

Bilan : **36 vias, 48 segments, 51,46 mm de cuivre**. Non-connectés 202 → 178.
DRC 0 violation, parité schéma 0, contrôle structurel PASS.

⚠️ FID3 a dû être déplacé de (3,5 ; 23,0) à **(73,0 ; 26,5)** : le via `+5V` de C6 tombait
à 0,454 mm de lui, sous la règle de 0,6 mm des fiduciaires, avec en prime un pont de
masque de soudure. Le triangle du recto y gagne — 848 → 1000 mm².

### Nomenclature LCSC (2026-09-24)

Deux fichiers, parce que Master et Booth ne se peuplent pas pareil :
[`bom_jlcpcb_booth.csv`](bom_jlcpcb_booth.csv) (tout) et
[`bom_jlcpcb_master.csv`](bom_jlcpcb_master.csv) (sans D37 ni R7–R9).

| repères | valeur | LCSC | biblio | PU |
|---|---|---|---|---|
| **D1–D37** | RGB 1206 anode commune | `C375571` EKINGLUX E6C1206RGBC3UDA | Extended | $0,0607 |
| U1–U3 | IS31FL3236A-QFLS2 | `C246443` Lumissil | Extended | $0,519 |
| C1–C3, C5–C7 | 100 n 50 V X7R | `C49678` YAGEO | Basic | $0,015 |
| C4 | 22 µ 25 V X5R 1206 | `C12891` Samsung | Basic | $0,180 |
| R1–R3 | 15 k ±1 % R-EXT | `C17475` Uniroyal | Basic | $0,0028 |
| R4, R5 | 2k2 ±1 % pull-up I²C | `C17520` Uniroyal | Basic | $0,0029 |
| R6 | 100 k ±1 % pull-down SDB | `C149504` Uniroyal | Basic | $0,0033 |
| R7–R9 | 330 Ω ±1 % série statut | `C17630` Uniroyal | Basic | $0,0028 |

**$4,10 par carte Booth** (56 placements), $4,03 par Master (52). Huit références, dont
**deux seulement en Extended** — les mêmes que Moses, donc aucun frais supplémentaire si
les deux cartes partent ensemble.

**D37 partage la référence des 36 segments** depuis son passage en CMS : 37 LED d'une
seule référence. RV1 (RK09L) et J1 (IDC 2×8) sont traversants, montés à la main, hors
assemblage CMS. Les **rotations CPL se transposent de Moses** — mêmes empreintes LED et
QFN, déjà vérifiées contre la bibliothèque JLCPCB.

### Thermique — recalculée pour cette géométrie (2026-09-24)

Le `power_budget.json` vient de Moses : même circuit, mêmes 108 canaux, même dissipation.
Mais la carte fait **2867 mm² contre 4920** — 58 % de la surface pour la même chaleur.
Le calcul a donc été refait.

#### Bonne surprise : la constriction est meilleure ici

Cette carte porte **plus** de vias thermiques que Moses, les échappements ayant moins
mordu sur les coins. En interpolant les trois points mesurés sur Moses (4 vias → 19,1 K/W,
6 → 13,5, 7 → 11,7, qui suivent bien θ ≈ 79,8/n) :

| | vias | constriction | Tj à 0,641 W | Tj à 1,209 W |
|---|---|---|---|---|
| U1 | 9 | 8,9 K/W | 67 °C | 90 °C |
| U2 | 8 | 10,0 K/W | 67 °C | 92 °C |
| U3 | 7 | 11,4 K/W | 68 °C | 93 °C |
| *Moses U3* | *6* | *13,5* | *70 °C* | *96 °C* |

Et la fiche donne **TJMAX = 150 °C**, pas 125 : le README de Moses retenait une limite
plus prudente que le constructeur. Le seuil de coupure thermique est à 160 °C.

#### ⚠️ Mais θJA ne se transpose pas, et c'est là que ça se joue

Les 32,65 °C/W de la fiche valent sur un **PCB d'essai JEDEC 4 couches** de 8710 mm².

```
JEDEC 2s2p   8710 mm²   100 %
Moses        4920 mm²    56 %
VU           2867 mm²    33 %
```

Le chiffre était déjà optimiste pour Moses ; il l'est deux fois plus ici. En prenant la
borne **pessimiste** où θJA varierait en 1/surface :

| | θJA borné | Tj à 0,641 W | Tj à 1,209 W |
|---|---|---|---|
| Moses | 57,8 K/W | 84 °C | 124 °C |
| **VU** | **99,2 K/W** | **111 °C** | **174 °C** ⚠️ |

Autrement dit : **au cas réaliste la carte est confortable, et seule la combinaison
triplement pessimiste dépasse TJMAX.** Ces trois pessimismes sont la marge de
planification (+20 % de courant), l'enveloppe zéro-VF (toute la tension tombée dans le
driver, ce qui n'arrive jamais) et une mise à l'échelle de θJA en 1/surface qui ignore
la conduction vers la façade métallique par les vis M2 et le baffle.

Reformulé par la marge, ce qui est plus parlant : à la marge de planification, θJA total
pourrait atteindre **172 K/W** avant d'atteindre 150 °C, alors même la borne pessimiste
n'en donne que 111. À l'enveloppe zéro-VF l'admissible tombe à 91 K/W, et là c'est juste.

#### Ce qu'il faut en faire

⚠️ **Ce n'est pas une qualification thermique**, pas plus ici que sur Moses. Mais la
mesure est triviale sur le premier exemplaire : un thermocouple ou une caméra IR sur un
QFN, blanc plein sur les 36 segments, pendant dix minutes. Ça remplace tout ce tableau.

Si la mesure sortait haute, le levier est **R-EXT** : 15 kΩ donnent 5,07 mA par puce, et
la dissipation du driver y est proportionnelle. Passer à 18 kΩ retirerait 17 % de chaleur
pour une perte de luminosité à peine visible.

### Contrôles et reproduction

- [ERC](review/erc.json) : **0 violation** parmi erreurs/avertissements activés.
- [DRC](review/drc.json) : **0 violation géométrique**, **0 divergence schéma–PCB**,
  **202 éléments non connectés**. Aucune piste n'est routée.
- [Contrôle structurel](review/structure.json) : 60 composants, 334 broches connectées,
  124 nets, 108 canaux couleur, **72 centres LED contrôlés** (Master et Booth),
  axes mécaniques, contour, pinout J1 et résistances de statut vérifiés.

Depuis la racine du dépôt, avec `kicad-cli` dans PATH :

```sh
kicad-cli sch export netlist --format kicadxml -o hardware/main_module/pcb/vu_strip_rgb/review/netlist.xml hardware/main_module/pcb/vu_strip_rgb/vu_strip_rgb.kicad_sch
python3 hardware/common/kicad/tools/check_moses_rgb.py --board vu_strip_rgb
kicad-cli sch erc --severity-error --severity-warning --exit-code-violations --format json -o hardware/main_module/pcb/vu_strip_rgb/review/erc.json hardware/main_module/pcb/vu_strip_rgb/vu_strip_rgb.kicad_sch
kicad-cli pcb drc --severity-error --severity-warning --schematic-parity --refill-zones --format json -o hardware/main_module/pcb/vu_strip_rgb/review/drc.json hardware/main_module/pcb/vu_strip_rgb/vu_strip_rgb.kicad_pcb
```

La création initiale utilise `gen_vu_rgb.py --schematic`, puis `--pcb` avec le Python
fourni par KiCad. Le générateur refuse d'écraser **tout PCB existant**, même sans
routage, pour préserver les déplacements manuels. Pour un nouvel essai, fournir
`--output CHEMIN_NEUF` aux deux commandes. Pour modifier la carte actuelle, utiliser
la mise à jour PCB depuis le schéma dans KiCad.

Restent : routage avec vias thermiques et découplage local, intégration mère/firmware,
validation de D37, essais thermiques, de diffusion et de bruit audio.

### Rotations du CPL pour JLCPCB (2026-09-30)

`cpl_jlcpcb.csv` est le fichier de placement à téléverser (le `-cpl.csv` des gerbers est l'export KiCad brut).
Règle appliquée, tirée du plugin officiel JLCPCB pour KiCad (Fabrication Toolkit, `process.py`) : face avant,
angle KiCad inchangé ; face arrière, **angle = 180° − angle KiCad**, puis correction d'empreinte. Les empreintes
de la LED C375571 et du driver C246443 sont identiques à celles de la bibliothèque JLCPCB (vérifié sur
`moses_band_rgb`, même méthode que la mère), donc correction nulle ; le motif `^QFN-` de la base du plugin ne
s'applique pas à notre nom d'empreinte `IS31FL3236A_QFN-44-1EP`. Les 0805/1206 sont non polarisés.

| Pièces | KiCad | CPL JLCPCB |
|---|---|---|
| D1–D36, D37 (LED, face avant) | 90° | 90° |
| U1–U3 (QFN-44, face arrière) | 0° | **180°** (180 − 0) |

### Devis, 5 cartes, port France DDP (2026-09-30)

| | JLCPCB | PCBWay |
|---|---|---|
| PCB 5 pcs (94 × 30,5, 4 couches) | 7,04 € | 31,16 $ |
| Assemblage double face standard (1 575 joints, 2 étendus) | ≈ 73 $ **par BOM** | 29 $ (forfait) |
| Composants (Booth 4,17 $/carte, Master 4,11) | ≈ 21 $ | ≈ 25 $ |
| **Total HT hors port, une seule BOM** | **≈ 90 €** | **≈ 75 €** |

**Assembler les 5 cartes en variante Booth** (D37 et R7–R9 montés) : deux BOM sur le même PCB, c'est deux
commandes d'assemblage chez JLCPCB, soit 67,5 $ de réglage en plus pour économiser une LED à 5 centimes ; le
firmware laisse le témoin éteint sur le Master.

### Décision d'assemblage : une seule BOM, variante Booth (2026-09-30)

Les 5 cartes sont assemblées **en variante Booth** : D37 et R7–R9 montés sur toutes, Master compris.
`bom_jlcpcb.csv` est cette BOM unique (l'ancienne `bom_jlcpcb_master.csv`, sans D37/R7–R9, est supprimée ;
dans git si besoin). Raison : deux BOM sur un même PCB font deux commandes d'assemblage chez JLCPCB, soit
67,5 $ de réglage double face en plus pour économiser une LED à 5 centimes. Sur le Master, le firmware laisse
le témoin éteint ; le câblage du statut Master existe déjà sur la mère (J14 broches 13–15).

## Révision CEM (1er octobre 2026)

Spec `docs/superpowers/specs/2026-09-30-cem-pots-can-port-design.md` (§1–§2). C8 : 100 nF 0805 au ras de la broche 2 de RV1 ; pads `MP` de RV1 à GND ; R1 33 Ω entre `DOUT_LED` et `DOUT` (Booth : vers la chaîne de statut ; Master : NC côté mère). Une seule BOM Master/Booth, inchangée dans son principe.
ERC 0, DRC 0, non-connectés 0, parité 0 ; BOM/CPL et gerbers régénérés (`export_jlcpcb.py`, `export_fab.py`).

## Baffle unique (2 octobre 2026)

MH1 et MH2 (trous M2 des pattes du baffle) passent de x 18,0 / 54,0 à **x 15,3 / 51,3** (y 10,0 inchangé) : les
pattes Master/Booth prennent le décalage de 2,7 mm des pattes Moses, et le baffle VU devient une seule pièce pour
les six emplacements (`../../vu_baffle/`). La vis vient désormais du dessous de la carte (M2 × 8 auto-taraudée dans
la patte), plus à travers la tôle. Placement inchangé ailleurs ; la carte a été re-routée en place
(`route_vu_chain.py`, l'épine +5V passait à 0,1 mm des nouveaux trous), fix_corners, trim_antennas. DRC 0,
non-connectés 0, parité 0, `check_moses_rgb.py --board vu_strip_rgb` et `check_led_chains.py` PASS, contrôle 3D
façade/cartes conforme.

