# Driver LED de la façade : MAX7219 centralisés sur le PCB mère

Statut : design validé (2026-07-07, révisé 2026-07-09 : VU **18 segments**, Master/Booth = deux PCB
identiques séparés). Révise le driving LED de la **story 4.1** et de
`2026-07-05-control-connectivity-can-bus-design.md` : on remplace les **3× HT16K33 centraux**
(I2C) par **7× MAX7219** montés **tous sur le PCB mère** (celui qui porte le Pico), en daisy-chain
SPI. Les sous-PCB porteurs de LED/pots/switches deviennent des **périphériques** du PCB mère,
reliés par **câbles IDC** (nappe). Abandonne le peak-hold blanc RGB (VU **monochrome**).

## Contexte & décision

Le plan initial (story 4.1) drivait les LED de niveau via **3× HT16K33** centraux : chaque
LED devait être ramenée par un fil jusqu'au PCB des drivers. Sur une façade 480 mm à 6 sous-PCB
VU distincts, ça fait des centaines de fils longs.

Décisions prises en session brainstorming :

1. **VU monochrome** — on renonce au repère peak-hold **blanc** (qui aurait imposé des LED RGB,
   720 dies, hors budget driver et hors sourcing THT rectangulaire). Le peak-hold est rendu par
   **flash / pop d'intensité** du segment de tête (le MAX7219 a une intensité globale 16 niveaux).
2. **Drivers centralisés sur le PCB mère, tout MAX7219** — les **7 MAX7219 vivent sur le PCB mère**
   (avec le Pico), chaînés en **daisy-chain SPI** (DIN→DOUT). On garde **1 MAX par bande Moses et
   par VU Master/Booth** (1 MAX ⇒ 36 LED) — pas pour une contrainte de densité mais pour un
   **câblage propre et lisible** : chaque sortie MAX ↔ un connecteur IDC ↔ un sous-PCB. Les
   sous-PCB LED/pots/switches sont désormais traités comme des **périphériques** du PCB mère,
   reliés par nappes IDC. Zéro composant actif sur les sous-PCB.

Le MAX7219 est retenu en **DIP-24** (~31,7 × 15,2 mm), conforme à la règle **no-SMT** de la
story 4.1 (tout part DIP/breakout sur headers, fabricable sans assemblage SMT). Comme tous les
DIP sont désormais regroupés sur le PCB mère, **aucune contrainte mécanique de placement DIP ne
pèse plus sur les sous-PCB VU** (ils reprennent leur empreinte compacte d'origine).

## Plan de driver (7× MAX7219 sur le PCB mère, une chaîne SPI)

| PCB | LED | Driver | Matrice utilisée |
|-----|-----|--------|------------------|
| Moses band 0 (sub bass) | 36 (col A niveau 18 + col B GR 18) | 1× MAX7219 | 36 / 64 (5 digits × 8) |
| Moses band 1 (bass) | 36 | 1× MAX7219 | 36 / 64 |
| Moses band 2 (mediums) | 36 | 1× MAX7219 | 36 / 64 |
| Moses band 3 (highs) | 36 | 1× MAX7219 | 36 / 64 |
| Master VU | 36 (2 barres × 18) | 1× MAX7219 | 36 / 64 |
| Booth VU | 36 (2 barres × 18) | 1× MAX7219 | 36 / 64 |
| **PCB mère (Pico)** | 7 LED de statut (6 gain + booth) | 1× MAX7219 | 7 / 64 |

**Total : 7× MAX7219**, tous montés sur le **PCB mère** et sur la même chaîne SPI. Chaque driver
pilote ≤ 36 LED sur les 64 disponibles (8 digits × 8 segments) — marge confortable. Chaque driver
sort vers **un connecteur IDC** relié à son sous-PCB périphérique (1 MAX ↔ 1 nappe ↔ 1 board),
d'où un câblage propre et traçable.

**Total LED VU : 216** (Moses 4 × 36 = 144, Master/Booth 2 × 36 = 72). Le passage de 20 à
**18 segments par barre** a été imposé par la mécanique : il fallait raccourcir la colonne VU pour
loger l'IDC des boards Master/Booth sans que le bloc Moses ne vienne toucher la rangée EQ (voir
`hardware/main_module/faceplate/main_module_faceplate/PLACEMENT_CONSTRAINTS.md`). 18 partout maintient aussi la
congruence du baffle unique (§ Baffle 3D unique).

### LED de statut (inputs + booth)

Les 7 LED de statut (indicateurs de gain sur les 4 PCB Input + 2 PCB Returns, + LED Booth) sont
isolées, 1 par PCB. Elles sont pilotées par le **7ᵉ MAX7219** du PCB mère et ramenées via les
mêmes nappes IDC que le reste de chaque sous-PCB. *(Variante possible : la LED Booth peut aussi
rider le MAX7219 du Booth VU, qui a 24 positions libres — à trancher au routage.)*

### Mapping matriciel 36 LED → 8×8

Une bande = 18 LED niveau (col A) + 18 LED GR (col B). Mapping proposé : **5 digits × 8 segments**
(40 positions, 36 utilisées ; digits 0–2 = col A sur 18 positions, digits 2–4 = col B sur 18
positions ; répartition exacte figée au routage pour minimiser les croisements). Le MAX7219
multiplexe 1 digit / 8 ; pas de PWM par LED (inutile pour un bargraph on/off). L'intensité est
**globale** (registre Intensity, 16 niveaux) — c'est ce qui sert au **flash peak-hold**.

Côté nappe, une matrice 5 digits × 8 segments = **13 lignes + GND → connecteur IDC 2×7 (14 broches)**
par sous-PCB VU.

## Mécanique — DIP regroupés sur le PCB mère, sous-PCB compacts

Les 7 DIP-24 sont **tous sur le PCB mère**, donc **aucune contrainte de placement DIP ne pèse sur
les sous-PCB** VU. Ils reprennent leur **empreinte compacte d'origine** :

- **Moses (52 × 94,6 mm)** — pas de DIP à loger, aucune bande libre à réserver. La hauteur est
  descendue de 102,6 à 94,6 mm avec le passage à 18 segments ; le bloc est remonté
  (`moses_y_shift` = 22,5) pour dégager la section basse.
- **Master/Booth : DEUX PCB physiquement séparés, empreinte identique (96 × 28 mm)** — c'est **un
  seul PCB réutilisable, posé deux fois**, et non une barrette unique. `master_y`/`booth_y` = 22,
  barres VU à `level_y` 26 / `gr_y` 17, `master_dip_lane` supprimé (aucun DIP embarqué). La hauteur
  passe de 23 à 28 mm à cause de `strip_idc_reserve` = 4,5 mm, la bande réservée **au-dessus du
  baffle VU** pour l'IDC 2×7 monté **à plat**, dans le créneau entre les deux vis du board.
  Le knob master est **équidistant (15,5 mm)** de sa propre VU et de celle du Booth
  (`booth_x = master_x + 2·inner + (n-1)·pitch`), et les deux boards laissent un **joint de 3 mm**.

**Interface**: chaque sous-PCB expose un connecteur IDC (nappe) qui remonte au PCB mère — LED
(vers son MAX7219), pots (vers l'ADC/scan), switches. Le PCB mère centralise Pico + 7× MAX7219 +
connectique IDC.

### Baffle 3D unique (homogénéité)

Décision couplée : **une seule pièce de baffle imprimée sert partout**. Pour cela l'espacement des
2 barres VU Moses a été ramené de 12 → **9 mm** (= l'espacement Master/Booth), et le schéma de
pattes de vis unifié (**2 lugs sur un bord long, aux 5ᵉ cellules depuis chaque bout**). Résultat :
la grille Moses (cellules 7×3, 18 × 2) = la grille Master tournée 90° (3×7), corps **18 × 74 mm**
des deux côtés → **STL identique**, congruence vérifiée dans le générateur.

**Contrainte dure** : `vu_count` (Moses) et `master_vu_count` (Master/Booth) doivent rester **égaux
(18)**. Les désynchroniser casse la congruence et impose deux STL de baffle distincts.

## Delta BOM (électronique de contrôle façade)

Ajout par rapport à la BOM composants existante :

| Réf. | Composant | Qté | Note |
|------|-----------|-----|------|
| **HGSEMI MAX7219N** (DIP-24) | Driver LED matriciel 8×8, SPI | **7** | 6 VU + 1 statut ; no-SMT. LCSC `C492111`, ~0,96 $. Voir § Sourcing |
| Support DIP-24 (tulipe) | Socket | 7 | option, réparabilité |
| Condo découplage 100 nF + 10 µF | par MAX7219 | 14 | proche VDD/GND |
| R_SET (≈ 10–28 kΩ) | fixe I_LED par MAX7219 | 7 | ajuster à la couleur/luminosité LED |

### Sourcing du driver (arbitré 2026-07-16)

Le MAX7219 est **le dernier driver LED matriciel encore disponible en DIP** — tous ses concurrents
(HT16K33, TM1640, AS1130, HT1632) ont migré en SOP/SSOP. C'est ce qui explique son prix, et c'est
le prix de la règle **no-SMT**, qu'on assume : les makers doivent pouvoir s'approvisionner et
souder sans commander d'assemblage SMT.

Ce prix ne se paie qu'au mauvais distributeur. Trois références, par ordre de préférence :

| Réf. | Boîtier | Prix | Statut |
|---|---|---|---|
| **HGSEMI MAX7219N** (LCSC `C492111`) | DIP-24 | **0,96 $** | **retenu** |
| Maxim MAX7219CNG+ (LCSC `C29160`) | DIP-24 | 8,73 $ | repli « silicium d'origine » |
| Maxim MAX7219CNG+ (Mouser/Farnell EU) | DIP-24 | ~20 € | à éviter (prix EU + TVA) |

**Pourquoi HGSEMI** : fondeur chinois publiant son **propre datasheet** sous sa marque — seconde
source assumée et référençable, pas une puce remarquée de marketplace. Distinction qui compte pour
une BOM source-available que d'autres doivent pouvoir recommander dans 3 ans.

**⚠ À vérifier sur échantillon avant de figer la BOM** : l'**appariement du courant de segment**
entre puces et le comportement du **R_SET**. Un défaut de matching est invisible sur un afficheur
7-segments mais saute aux yeux sur un bargraph VU de 216 LED — c'est le risque n°1 de cette
substitution. Commander ~15 pièces (~15 $) et mesurer avant de valider.

**Note DigiKey** : le MAX7219CNG+ y apparaît en rupture/backorder et le MAX7219CNG (sans `+`)
obsolète — c'est un problème de canal, pas une fin de vie : LCSC avait 119 pièces authentiques en
stock au 2026-07-16.

**Plan B long terme** (non retenu, à garder en réserve) : **TPIC6B595N** (TI, DIP-20, statut
ACTIVE, ~1 $) — registre à décalage 8 bits, sorties open-drain 150 mA prévues pour du LED,
multi-sourcé, garanti disponible très longtemps. Coût : multiplexage à faire côté Pico en **PIO**
+ résistances série, donc un vrai chantier firmware (story 4.2). À n'activer que si le MAX7219
disparaît réellement du DIP.

Rappel BOM contrôles déjà actée (session 2026-07-04, commit `c99bf5a`) — conservée telle quelle :

| Réf. fabricant | Composant | Qté |
|----------------|-----------|-----|
| Alps RK09L114001E | Pot 9 mm, center detent, M9×0.75 | 41 |
| Alps RK09L1140A5L | Pot 9 mm, sans detent, M9×0.75 | 24 |
| NKK MN11B2B1W03 | Toggle SPST ON-OFF, bat ronde 17,5 mm, M12×1 | 4 |
| LED 3 mm THT (Kingbright ou équiv.) | Indicateurs de gain / statut | 7 |
| LED rect. THT (VU) | lucarnes VU (Moses 4×36 = 144 + Master/Booth 2×36 = 72) | 216 |

## Conséquences sur les specs existantes

- **Story 4.1** — remplacer « 3× HT16K33 LED-driver breakouts sur l'I2C1 du Pico » par
  « 7× MAX7219 sur le PCB mère (6 VU + 1 statut), daisy-chain SPI ; sous-PCB LED/pots/switches en
  périphériques IDC ». Les **216** LED de niveau restent **monochromes THT rectangulaires**.
- **Story 4.2** (firmware Pico) — le framebuffer 60–100 Hz sort désormais via **SPI** (chaîne de 7
  MAX7219) au lieu de l'I2C HT16K33. Le peak-hold se rend via le registre Intensity (flash du
  segment de tête). Budget PIO/SPI à documenter sur core1 aux côtés de `can2040`.
- **`2026-07-05-control-connectivity-can-bus-design.md`** — mettre à jour « LED en PIO » /
  références HT16K33 : le driving LED est SPI-MAX7219, drivers centralisés sur le PCB mère.
- **`hardware/main_module/faceplate/README.md`** — noter : baffle 3D **unique** (Moses espacement 9 mm, lugs
  unifiés, VU 18 segments partout) ; Master/Booth = **deux PCB identiques 96×28** séparés de 3 mm
  (pas de DIP embarqué, réserve IDC de 4,5 mm) ; drivers MAX7219 sur le PCB mère, sous-PCB reliés
  en IDC. Générateur déjà modifié (`main_module_faceplate.py`), DXF `pcb_dxf/` regénérés
  (`Master_VU.dxf` + `Booth_VU.dxf`, l'ancien `Output_Strip.dxf` supprimé).
- **`hardware/main_module/faceplate/main_module_faceplate/PLACEMENT_CONSTRAINTS.md`** — source des invariants de
  placement (pli, plafond EQ, symétrie Master/Booth, baffle unique).

## Points ouverts (au routage KiCad)

- Placement des 7 DIP-24 sur le PCB mère (à côté du Pico) et brochage des connecteurs IDC vers
  chaque sous-PCB.
- Répartition fine des 36 LED sur la matrice 8×8 (minimiser croisements dans la nappe 2×7).
- LED Booth : sur le MAX7219 dédié aux statuts ou sur celui du Booth VU.
- R_SET par driver selon la couleur/luminosité finale des LED VU (ambre chaud pressenti).
- Ordre de la daisy-chain SPI (proximité physique sur le PCB mère vs ordre logique des slots méters).
