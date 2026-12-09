# LED adressables pour les VU et les statuts — spec de conception

> **Révision du 5 octobre 2026 :** la XL-3210RGBC-WS2812B est une LED à vue latérale ; remplacée par la
> Worldsemi WS2812B-2020-V6 (C52917434, émission vers le haut, 12 mA/canal). Voir `hardware/main_module/pcb/DAUGHTERS.md`.

Date : 2026-09-30. Décision de Leo : « le design c'est gratuit, la fabrication ne l'est pas ».
Périmètre validé : **VU (Moses ×4, Master/Booth ×2) et statut (Input A–D, FX A/B, Booth)**.

## 1. Problème

Les cartes VU actuelles (`moses_band_rgb`, `vu_strip_rgb`) portent 36 LED RGB à anode commune au
recto et 3 drivers IS31FL3236A (QFN-44, pas 0,4) plus 13 passifs au verso. Les drivers sont au verso
parce que le baffle imprimé pose ses cloisons et ses oreilles de vis sur le recto. Conséquence : CMS
double face, donc assemblage JLCPCB « standard » (51 $ de réglage + 16 $ de pochoir par type) au lieu
d'« économique » simple face (8 $ + 1,5 $). Soit **+118 $ par lot de 5 + 5 cartes**, pour toujours.

Sur la mère, le pilotage de ces LED coûte un TCA9548A (mux I²C 8 voies), un tampon SDB, un commutateur
d'alimentation d'affichage TPS22919, un superviseur TPS3808, deux PCA9685 pour les 24 canaux de statut,
18 résistances de limitation, et une séquence de démarrage +5V → +3V3_DISPLAY → reset du mux.

## 2. Décision

**Remplacer les LED à anode commune par des LED RGB adressables à IC intégré (protocole WS2812B),
en 1204, sur les VU et sur les statuts.** Plus aucun driver ni passif au verso des filles ; plus de
bus I²C d'affichage, de mux, de séquence d'affichage ni de PCA9685 sur la mère. Un fil de données par
fille VU, chaîne de statut en queue de la dernière chaîne VU.

### 2.1 La LED

**XINGLIGHT XL-3210RGBC-WS2812B, LCSC C41413182** (étendu, 100 k en stock, 0,107 $).

| | XL-3210 | notre E6C1206RGBC3UDA actuelle |
|---|---|---|
| corps | 3,2 × 1,0 × 1,5 mm, dôme | 3,2 × 1,6 × 0,9 mm |
| alimentation | 4–5 V (abs. 5,5) | anode 5 V via driver |
| entrée DIN | VIH = 0,5 × VDD = 2,5 V à 5 V → **3,3 V direct** | — |
| courant | 5 mA/canal, constant, 15 mA blanc | 5,07 mA/canal via REXT 15k |
| luminosité R/G/B | 80 / 280 / 60 mcd à 5 mA | 70–150 / 400–800 / 70–150 mcd à 20 mA |
| PWM | 4,5 kHz | ~3 kHz (IS31) |
| broches | 1 GND, 2 DIN, 3 VDD, 4 DOUT | 1 G, 2 anode, 3 R, 4 B |

Il n'existe pas d'adressable en 1206 exact (3,2 × 1,6) chez JLCPCB. Le 1204 tient dans les mêmes
cellules de baffle (fenêtre 6 × 2 mm, jeu 0,5 mm par côté, 10 mm de profondeur) sur le même axe :
**façade et baffle inchangés**. À 5 mA par canal, le rendu est celui du design actuel (le budget de
3,45 A pour six VU blancs correspondait déjà à ~5 mA par canal).

Alternative écartée : SK6805-EC3210R (OPSCO, C5378735), même corps, plus lumineux (200–385 mcd vert)
mais VIH = 0,65 × VDD = 3,25 V, donc adaptateur de niveau obligatoire, et brochage différent (DIN/DOUT
inversés). Empreinte et brochage de ce spec sont ceux de la XL-3210 ; passer à la SK6805 demande une
autre empreinte et 7 tampons 74AHCT1G125.

Empreinte : nouvelle `nexus:LED_RGB_1204_XL-3210RGBC-WS2812B`, motif recommandé de la fiche
(4,0 × 0,9 mm : pastilles externes 1,0 × 0,7 à ±1,5, internes 0,55 × 0,5 à ±0,42), broche 1 = GND
marquée, orientation identique à la LED actuelle (grand axe selon la barre).

### 2.2 Chaînes et ordre des LED

Une LED reçoit 24 bits (G, R, B, poids fort en tête) et transmet le reste. L'ordre physique de la
chaîne est libre ; **`channel_map.csv` de chaque fille fait foi** pour le firmware (index → barre,
segment). Choix retenus, qui minimisent les longueurs :

- **Moses** (36) : LEVEL de bas en haut (D1…D18, segment 0 en bas), puis GR de haut en bas
  (D19 = segment 17 … D36 = segment 0). La table publie `index, bar, segment`.
- **Master/Booth** (37) : barre A de gauche à droite (18), barre B de droite à gauche (18), puis
  **D37 (statut) en dernier**. Une seule BOM, D37 montée partout ; sur le Master le firmware la laisse
  éteinte.
- **Input A–D, FX A/B** (1) : D1 seule, DIN par la nappe, DOUT renvoyé sur la nappe.
- **Chaîne de statut** : la sortie DOUT de la chaîne Booth revient sur la mère et repart vers
  Input A → B → C → D → FX A → FX B. **Une ligne de données porte donc Booth (37) + 6 statuts = 43
  LED.** Prix accepté : si Booth est débranchée, les statuts sont éteints. Toutes les filles sont
  toujours présentes dans l'instrument.

### 2.3 Brochage des nappes (types et tailles de connecteurs inchangés)

IDC 2×8 des six VU (J10–J15 sur la mère, J1 sur la fille) :

| broche | avant | après |
|---|---|---|
| 1, 3 | +5V | +5V |
| 2, 4, 6, 10 | GND | GND |
| 5 | +3V3_DISPLAY | **GND** |
| 7 | VUn_SDA | **DIN** |
| 8 | VUn_SCL | **DOUT** |
| 9 | VU_SDB | **GND** |
| 11–15 | pots (Moses) / pot, GND, statut R G B (VU) | pots (Moses) / **pot, GND, GND, GND, GND** (VU) |
| 16 | toggle (Moses) / GND (VU) | inchangé |

DIN et DOUT gardent un GND de chaque côté (6, 9/10). IDC 2×6 des Input/FX (J20–J25) :

| broche | avant | après |
|---|---|---|
| 1–6 | pots (Input) / 3 pots + 3 GND (FX) | inchangé |
| 7, 8, 9 | GND, +3V3, +5V | inchangé |
| 10, 11, 12 | statut R, G, B | **DIN, DOUT, GND** |

Le +3V3 reste sur toutes les nappes : c'est la référence des potentiomètres.

### 2.4 Mère (`ctrl_motherboard_smd_reordered`)

Supprimé : U401 + R401/R402/C401 (TCA9548A), U402 + R403/C402 (tampon SDB), U502 + C503/C504/R505
(TPS22919), U501 + R503/R504/C501/C502 (TPS3808), U201/U202 + C201/C202 + R201–R218 (PCA9685 et
limitation), R404. Nets supprimés : RGB_SDA/SCL, VUn_SDA/SCL, VU_SDB(_CMD), +3V3_DISPLAY,
DISPLAY_RESET_N, DISPLAY_POWER_GOOD, DISPLAY_DISCHARGE, STATUS_OE_N, *_STATUS_*.

Ajouté : 6 lignes de données et un retour de chaîne :

| net | Pico | vers |
|---|---|---|
| VU0_DIN … VU3_DIN | GP2, GP3, GP4, GP5 | J10, J11, J12, J13 broche 7 (Moses 1–4) |
| VU4_DIN | GP9 | J14.7 (Master) |
| VU5_DIN | GP15 | J15.7 (Booth) |
| STATUS_DIN | — | J15.8 (DOUT Booth) → J20.10 ; puis J20.11 → J21.10 … J25.10 |
| SENSE_5V | GP28 / ADC2 | pont R501 100k / R502 10k conservé (0,45 V à 5 V) |

Chaque ligne de données sort du Pico par une **résistance série de 100 Ω** (0805, base) placée près du
Pico ; le DOUT des filles VU non chaînées (J10–J14 broche 8) reste sans connexion sur la mère (réserve).
Le pont SENSE_5V remplace le superviseur : le firmware ne transmet rien tant que le 5 V n'est pas
établi. Les 100 Ω limitent le courant dans les diodes d'entrée si une fille est alimentée par ses
données seules.

Le reste de la mère ne change pas : Pico, CD4051 ×9, CAN, J1/C1/C2/C3/D1, connecteurs, plans In1/In2
et coupe, bande +5V de J1. Réimplantation et reroutage nécessaires (nets différents), avec les mêmes
outils (`motherboard_layout_reordered.py`, `route_motherboard.py`). Codes étendus restants : CD4051,
SN65HVD230, 1 nF NP0, électrolytique (4 au lieu de 9).

### 2.5 Filles

- **moses_band_rgb** : 36 × XL-3210 aux positions façade actuelles, **6 × 100 nF 0805** (une par
  six LED) dans la bande libre du recto x 27–30 mm entre les corps des pots et les oreilles du
  baffle, J1 IDC 2×8 au verso (traversant, comme aujourd'hui), 5 pots, toggle, 2 MH, 3 fiduciaires.
  Plus rien de CMS au verso. Le 22 µF (C4) reste, au recto, dans la même bande.
- **vu_strip_rgb** : 37 × XL-3210, 6 × 100 nF + 22 µF dans la bande haute du recto (y 1–13 mm,
  hors trous M2), J1 au verso. R7–R9 supprimées (plus de limitation), une seule BOM.
- **input_strip_rgb, fx_returns_rgb** : D1 → XL-3210 sous le même light pipe (Ø 3 mm, +6 mm vers
  LG1, inchangés), C1/C2 conservés (découplage +5V / +3V3), J1 rebroché (10 DIN, 11 DOUT, 12 GND).
- **eq_block, eq_block_2band** : inchangées.

Toutes les filles deviennent **CMS simple face recto** (LED + condensateurs), assemblage économique.
Le baffle et la façade ne bougent pas : les centres de LED sont ceux du générateur de façade, vérifiés
par `check_moses_rgb` (36 centres) et `check_strip_rgb`.

### 2.6 Contrat firmware (RP2040, à implémenter — aucun code VU n'existe encore)

- Un programme PIO WS2812 par ligne, **6 machines d'état** (2 blocs × 4 disponibles = 8), DMA.
  800 kbit/s : période 1,25 µs. **Timing de la fiche XINGLIGHT p. 7, pas celui du WS2812B Worldsemi**
  (corrigé en revue le 30 septembre) : T0H ≥ 0,3 µs, T1H ≥ 0,9 µs, T0L ≥ 0,9 µs, T1L ≥ 0,3 µs, période
  ≥ 1,2 µs, reset ≥ 280 µs (prendre 300). Bornes publiées dans `led_chains.json` (`timing_us`).
- Trame par LED : **G7…G0 R7…R0 B7…B0**, poids fort en tête. Longueurs : 36 (Moses), 37 (Master :
  D37 reçoit 0), 43 (Booth + statuts, dans l'ordre Booth 1–36, D37, INA, INB, INC, IND, FXA, FXB).
- Rafraîchissement ≤ 100 Hz (43 LED × 30 µs = 1,3 ms par trame).
- Table gamma 8 bits et **plafond global de luminosité** : 15 mA par LED blanche, 0,54 A par carte VU,
  3,2 A pour les six plus 0,1 A de statuts. Le firmware borne la somme des consignes si le budget de
  l'alimentation 5 V est plus faible.
- Démarrage : lignes de données maintenues basses jusqu'à SENSE_5V > seuil (ADC2), puis une trame
  noire, puis exploitation. Perte du 5 V : retour aux lignes basses.
- `channel_map.csv` de chaque fille donne `index, bar, segment` ; le firmware ne code aucun ordre
  physique.

### 2.7 Coût, pour un jeu de 5 + 5 VU et la mère (ordre de grandeur, prix LCSC du 30 septembre)

| | avant | après |
|---|---|---|
| assemblage Moses + VU (JLCPCB) | 2 × 73 $ (standard double face) | 2 × 14 $ (économique) |
| composants Moses + VU par carte | 4,11 $ (36 LED + 3 drivers + passifs) | ~4,6 $ (36 × 0,107 + passifs) |
| mère, codes étendus | 9 (27 $ de chargement) | 4 (12 $) |
| mère, composants par carte | 11,06 $ | ~5 $ |

**≈ −135 $ par lot**, et un seul passage four partout.

## 3. Alternatives écartées

- **Drivers IS31 au recto** : la place existe (bande de 11 mm sur Moses, bande haute sur VU) mais le
  baffle y pose ses cloisons et ses oreilles ; il faudrait le retoucher et rerouter 108 lignes par
  carte à travers la bande. Gain 118 $, schéma et firmware inchangés — c'était l'option de repli si
  aucune LED adressable en 1206 n'existait.
- **Drivers sur la mère, matrice balayée par nappe** : 24 lignes par fille, luminosité / 6,
  scintillement, EMI de balayage, 144 lignes à entrer sur la mère. C'est l'architecture THT abandonnée.
- **LED adressable en 1206 exact** : n'existe pas en stock chez JLCPCB (deux références « reverse
  mount » à stock nul).

## 4. Risques et parades

| risque | parade |
|---|---|
| une seule source (XINGLIGHT) | SK6805-EC3210R en repli, avec empreinte dédiée + 74AHCT1G125 |
| intégrité du signal sur 30 cm de nappe à 800 kbit/s | 100 Ω série, DIN/DOUT encadrés de GND, chaque LED remet en forme ; à mesurer sur le premier proto |
| flash à la mise sous tension | trame noire immédiate après SENSE_5V ; à vérifier, la fiche XL ne documente pas de POR |
| Booth débranchée → statuts éteints | accepté, documenté ; réserve : DOUT des autres VU câblé sur les nappes |
| luminosité perçue | identique au budget actuel (5 mA/canal) ; le firmware peut monter à 8 bits pleins si le 5 V le permet |
| dérive thermique / vieillissement | 5 mA constant, sous le nominal ; JIS7021 du fabricant |

## 5. Ce que le changement touche

| fichier / outil | changement |
|---|---|
| `nexus.pretty` | nouvelle empreinte LED 1204 |
| `gen_moses_rgb.py`, `gen_vu_rgb.py`, `gen_strip_rgb.py` | LED, chaînes, condensateurs, brochage J1, `channel_map.csv`, budget de puissance |
| `gen_daughter_pcb.py` / placements | LED aux positions façade, condensateurs dans les bandes libres, plus rien au verso |
| `route_*_rgb.py`, `seed_moses_rgb.py`, `route_pots_moses_rgb.py`, `route_i2c_moses_rgb.py` | reroutage ; les scripts I²C/QFN deviennent sans objet |
| `gen_motherboard_smd.py` (`components()`), `motherboard_layout_reordered.py` | retrait des groupes rgb_bus / status_pwm / power_sequence (sauf pont SENSE), ajout des 6 lignes + 100 Ω, GPIO map |
| `route_motherboard.py`, `stitch_power_motherboard.py` | rejoués tels quels |
| `check_moses_rgb.py`, `check_strip_rgb.py`, `check_vu_sheet.py`, `check_eq_*` | interfaces et structure mises à jour |
| READMEs, `DAUGHTERS.md`, `MIGRATION_CMS_RGB.md`, BOM/CPL JLCPCB | régénérés |
| façade, baffle, light pipe | **rien** |

## 6. Vérification

1. Par carte : ERC 0, DRC 0, non connecté 0, parité 0, `check_fab_ready` : CMS recto seul, plans
   100 %, fiduciaires, BOM/CPL présents.
2. `check_moses_rgb` : 36 centres LED = façade ; `check_strip_rgb` : LED, light pipe, axes de pots.
3. Mère : 241 liaisons → nouveau compte, routée à 100 %, DRC 0 ; `gpio_map.csv` et
   `connector_map.csv` cohérents avec les `channel_map.csv` des filles (script de cohérence
   d'interface mis à jour).
4. Budget 5 V régénéré par `interface()` : ≤ 3,3 A à blanc plein.
5. Banc : un Pico + une Moses sur 30 cm de nappe, trames à 800 kbit/s, mesure de l'œil sur DIN à
   l'entrée de la fille, mise sous tension 20 fois sans flash, chaîne Booth + 6 statuts sur 1 m de
   nappes cumulées.
