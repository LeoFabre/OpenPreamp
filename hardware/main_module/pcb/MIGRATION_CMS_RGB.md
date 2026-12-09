# Migration CMS / VU RGB — reprise du 17 septembre 2026

## Direction utilisateur

- Façade A conservée ; bouton Master Ø18 mm, centres inchangés.
- CMS pour les LED et circuits intégrés lorsque pertinent ; composants mécaniques THT.
- Tous les VU passent au RGB : 6 cartes × 36 pixels = 216 pixels, 648 canaux de couleur.
- Réduction des PCB possible, à démontrer avec les empreintes, connecteurs et optiques réels.

Ces choix remplacent l'ancienne contrainte « no SMT ». Ils ne signifient pas que les
schémas ou cartes actuels implémentent déjà le RGB.

## Base contrôlée dans KiCad 10.0.6

ERC relancé sur les fichiers réels, avant modification électrique :

| Projet | Erreurs | Avertissements hors grille |
|---|---:|---:|
| moses_band | 2 alimentations non pilotées | 57 |
| vu_strip | 2 alimentations non pilotées | 35 |
| ctrl_motherboard | 1 conflit power-output GND/AGND sur U1 | 784 |

Les erreurs d'alimentation des filles doivent être traitées en déclarant correctement
leur alimentation par connecteur ; le conflit Pico demande de vérifier les types des
broches du symbole. Aucun ERC n'a été désactivé pour masquer ces résultats.

Les trois contrôles structurels de la sous-feuille VU et des deux parentes passent.
Le schéma partagé contenait 36 empreintes LED Ø5 alors que les PCB utilisent des
LED_D1.8mm_W3.3mm_H2.4mm. Les références du schéma et de son générateur sont maintenant
alignées sur les PCB existants, sans déplacer les composants. Cette réparation de la
base THT n'est pas la migration RGB.

Les scripts de génération retrouvent maintenant les bibliothèques installées via les
variables KiCad ou les emplacements standards, sans chemin personnel codé en dur.
Les schémas parents ont des placements manuels : ne pas les régénérer intégralement.

## Révision RGB-1 (WS2812B-2020) — abandonnée le 17 septembre 2026

Une première révision adressable a été générée et vérifiée (ERC 0, DRC 0) avant d'être
écartée sur retour utilisateur : « 2020 c'est pas le format le plus adapté, on veut des
LED rectangulaires pour le vumètre ». Le reproche est fondé — la fenêtre de façade fait
6 × 2 mm et un émetteur carré de 2 × 2 mm n'en remplit qu'un sixième.

Les références rectangulaires adressables examinées dans cette session n'ont pas été
retenues pour l'émission derrière la façade. Ce résultat porte sur ces candidats ;
il ne démontre pas l'absence de tout composant adressable rectangulaire top-view —
et de fait il en existait une : la XL-3210 (1204, 3,2 × 1,0 mm), trouvée le 30 septembre,
voir la révision RGB-3 ci-dessous.

Le pas de 4 mm et la cloison de 1 mm laissent une cellule de 3 mm en Y.
La voie choisie est donc une LED RGB rectangulaire à anode commune et des drivers
séparés, en conservant les centres de la façade.

## Révision RGB-2 — carte fille ACTIVE (remplacée par RGB-3 le 30 septembre 2026)

### Composants et corrections de la reprise

- **LED : EKINGLUX E6C1206RGBC3UDA**, LCSC C375571. La fiche fabricant V2.2 du
  25 mars 2022, page 5, donne **1 = vert, 2 = anode commune, 3 = rouge, 4 = bleu**.
  Le dessin coté fait **3.2 × 1.6 × 0.9 mm**, malgré l'en-tête « 3.0 × 1.5 ».
  Jeu nominal dans la cellule de 3 mm : 0.7 mm par côté, 0.6 mm avec la tolérance
  positive de 0.2 mm. L'empreinte suit maintenant les plages recommandées :
  0.95 × 0.75 mm, centres (±1.275, ±0.525), encombrement cuivre 3.5 × 1.8 mm.
- **Driver : 3 × IS31FL3236A-QFLS2**, LCSC C246443, QFN-44 avec pad thermique GND.
  Le brochage est celui du QFN, pas du symbole KiCad TQFP-48.
- **R-EXT : 15 kΩ, 1 %**, soit **5.07 mA nominaux par couleur** avec la formule
  `I = 58.5 × 1.3 / REXT`. L'ancienne valeur 3.3 kΩ donnait **23 mA**, au-delà du
  maximum continu LED de **20 mA à 25 °C**. Le calcul précédent à 10 mA ne décrivait
  donc pas le circuit. La luminosité finale reste à mesurer avec le diffuseur.

Sources : [fiche LED fabricant V2.2, pages 2 et 5](https://cdn.semikey.com/upload/pdfs/6d/6d/6d6d148b952d51cc448b6617232379a9.pdf),
[fiche IS31FL3236A Rev. I, pages 3, 5, 7–11 et 14](https://www.lumissil.com/assets/pdf/core/IS31FL3236A_DS.pdf).

L'oscillateur PWM interne évite de distribuer une horloge de gradation continue sur
la nappe. Le firmware devra sélectionner **22 kHz** (registre 0x4B = 0x01), car la
valeur au démarrage est 3 kHz. Cela ne constitue pas une validation du bruit audio :
retours de courant, routage, découplage et mesures restent nécessaires.

### Alimentation et budget

Anodes LED et VCC des drivers partagent +5 V. Les tirages I²C vont au +3V3 ; le seuil
VIH du driver est 1.4 V. SDB est tiré au 0 V par 100 kΩ.

**Le séquencement reste une contrainte pour la mère** : SDA/SCL/SDB/AD sont limités à
VCC + 0.3 V. Le +3V3 et les signaux ne doivent pas rester hauts quand le +5 V des
drivers est absent. Le tirage SDB et le partage du +5 V entre VCC et LED ne résolvent
pas, à eux seuls, les démarrages/arrêts décalés, l'alimentation USB seule ou le branchement
à chaud. La mère THT n'implémente pas cette interface ; une révision CMS séparée est désormais disponible (voir plus bas).

Budget calculé par le générateur dans [power_budget.json](moses_band_rgb/power_budget.json),
avec 108 couleurs au courant plein et 9 mA typiques de consommation par driver :

| Cas | Courant / couleur | Courant +5 V / carte | Puissance entrée / carte | Courant pour 6 cartes |
|---|---:|---:|---:|---:|
| Nominal, 5 V | 5.07 mA | 0.575 A | 2.87 W | 3.45 A |
| Provision : 5.25 V, R −1 %, courant +20 % | 6.15 mA | 0.691 A | 3.63 W | 4.14 A |

La marge de 20 % est une hypothèse d'ingénierie, pas une tolérance garantie fabricant.
Les valeurs excluent la mère et le rail +3V3. À 5 V, les trois drivers dissiperaient
chacun environ 0.489 W avec les Vf minimaux spécifiés **à 20 mA**. Ces Vf ne sont pas
une borne garantie à 5 mA : l'enveloppe de calcul à Vf nul donne 0.958 W par driver,
ou 1.209 W dans le cas provisionné. La résistance thermique JEDEC n'est pas celle de
cette carte ; pads thermiques, vias, cuivre et température réelle restent à qualifier.
Le cas blanc intégral doit être pris en compte, même si l'affichage normal est coloré.

### Affectation et interface

Chaque driver dessert six segments de chaque colonne :

| Driver | LED GR | LED LEVEL | AD | Adresse I²C 7 bits |
|---|---|---|---|---|
| U1 | D19–D24 | D1–D6 | GND | 0x3C |
| U2 | D25–D30 | D7–D12 | VCC | 0x3F |
| U3 | D31–D36 | D13–D18 | SCL | 0x3D |

La colonne gauche (`a`, D1–D18) est **LEVEL**, la droite (`b`, D19–D36) est **GR**,
conformément au générateur de façade. Les noms étaient inversés dans la première
version RGB-2 ; les positions physiques des LED n'ont pas changé.

Le segment 0 est en bas de façade. L'ordre électrique de chaque triplet est **G, R, B**.
[channel_map.csv](moses_band_rgb/channel_map.csv) donne les 108 correspondances entre
couleur, broche LED, sortie QFN et registre PWM. Ce fichier est destiné à l'intégration
firmware ; le firmware existant n'a pas été migré.

J1 reste un IDC 2×8 au brochage propre à RGB-2, incompatible avec la mère THT.
Contrairement à la note précédente, **SDA, SCL et SDB ne sont pas individuellement
encadrés de masse** : ils sont groupés entre les broches GND 6 et 10. Le détail et la
séquence d'initialisation figurent dans le [README de la carte](moses_band_rgb/README.md).

Les six afficheurs (quatre Moses, Master et Booth) réutiliseraient les mêmes adresses.
La mère doit isoler leurs bus, par exemple avec un mux à six branches utilisées.
Un seul canal doit être sélectionné à la fois avec les pull-ups locaux actuels.
Le mux est désormais présent dans la mère CMS (`ctrl_motherboard_smd_reordered`, TCA9548A à 0x74). L'adaptation Master/Booth est dans
`vu_strip_rgb`, avec une branche de bus par exemplaire.

### État vérifié et limites

Le projet RGB contient 61 composants, 123 nets et quatre couches : signaux externes,
In1 GND, In2 +5 V. Le contour reste celui de Moses THT ; aucun gain de surface n'est
revendiqué. Les zones internes sont remplies et sauvegardées.
Les six résistances ont été déplacées au verso : la cloison centrale du baffle
descend jusqu'au PCB et entrait en collision avec leur ancien placement au recto.
Tous les drivers, résistances et condensateurs sont maintenant au verso.

- ERC : **0 violation** parmi erreurs et avertissements activés.
- DRC : **0 violation géométrique**, **0 divergence schéma–PCB**, mais
  **205 éléments non connectés** après remplissage des zones (215 avant remplissage).
  **Aucune piste n'est routée** ; cette diminution ne constitue pas un routage.
- Contrôle indépendant des artefacts : 338 broches connectées, 108 canaux couleur,
  36 centres de LED alignés sur la façade, brochages et empreinte LED contrôlés.

Les rapports, le schéma PDF et les vues recto/verso sont dans `moses_band_rgb/review/`.
Le générateur refuse maintenant d'écraser tout PCB RGB existant, même sans pistes, et
conserve les réglages du projet existant.

Restent à réaliser : routage (avec vias thermiques et découplage local), alimentation
et bus de la mère à router/qualifier, adaptation du firmware, puis mesures de température,
bruit audio, luminosité et diffusion. L'écart entre la LED CMS et la façade impose
un essai optique. **Ce projet n'est pas prêt pour fabrication.**

## Extension Master / Booth — `vu_strip_rgb`

Le [projet commun Master/Booth](vu_strip_rgb/README.md) reprend le circuit électrique
RGB de Moses, sur le contour 94 × 30.5 mm de `vu_strip`. Les LED sont orientées à 90°,
LEVEL en haut et GR en bas ; le segment 0 est près du bouton. Les 72 positions des
deux exemplaires et leurs axes mécaniques ont été contrôlés contre la façade.

La LED de statut Booth reste traversante, avec trois résistances série locales de
1 kΩ et trois commandes 3.3 V dédiées. D37 et R7–R9 sont non montés sur Master.
J1 conserve les broches 1–10 de Moses RGB, mais 11–16 sont propres à Master/Booth.
Le brochage générique de D37 reste à confirmer avec une référence réelle.

État : 60 composants, 124 nets, ERC 0, DRC géométrique 0, parité schéma–PCB 0,
**202 éléments non connectés**, aucune piste routée. Les fichiers Moses et la carte
THT Master/Booth n'ont pas été régénérés ; le déplacement utilisateur de J1 Moses est
conservé. Les vues et rapports de Moses précèdent ce déplacement manuel de J1.

## Carte mère CMS / RGB — `ctrl_motherboard_smd`, remplacée par `ctrl_motherboard_smd_reordered` (18 septembre 2026, dossier supprimé le 30)

La révision séparée de la mère (dossier `ctrl_motherboard_smd`, supprimé le 2026-09-30, voir git ; sa remplaçante est [ctrl_motherboard_smd_reordered](ctrl_motherboard_smd_reordered/README.md)) conservait le contour,
les quatre fixations et le Pico sur supports. Les neuf CD4051 passent en SOIC,
le CAN reçoit son empreinte SOIC réelle et les passifs passent en CMS.
Les sept MAX7219 et le buffer SPI disparaissent : TCA9548A pour les six filles VU,
deux PCA9685 pour les voyants RGB à cathode commune. Les 17 connecteurs de filles
sont comparés aux netlists actuelles ; l'ordre des 64 entrées multiplexées est conservé.

La mère ajoute une diode d'isolement USB/VSYS, la supervision du 5 V et une alimentation
3,3 V commutée pour les filles VU. Les transitoires restent à mesurer ; la terminaison
CAN commutée héritée reste à corriger ou qualifier avant fabrication.

État : **99 empreintes, ERC 0, DRC géométrique 0, parité schéma–PCB 0**,
**351 éléments non connectés**, aucune piste routée. La migration firmware est à faire.
Les PCB Moses, Master/Booth et mère THT ont été préservés.

## EQ deux bandes — routé (18 septembre 2026)

Le [PCB EQ deux bandes](eq_block_2band/README.md) est créé : 32,35 × 18 mm, deux
couches, deux RK09L et un JST-PH au verso. Les axes restent identiques dans les deux
emplacements de façade. Les marges latérales EQ passent à 0,60 mm autour des
languettes de fixation ; les cinq DXF EQ ont été synchronisés, sans déplacer les trous.
ERC/DRC/parité : 0 ; connexions restantes : 0 ; 15 segments, aucun via.
Les 20 tests de façade passent. Input/FX/EQ trois bandes restent à reprendre.

## EQ trois bandes — routé (18 septembre 2026)

Le [PCB EQ trois bandes](eq_block/README.md) est routé dans le projet `eq_block`
existant : contour 51 × 18 mm et connecteur conservés, trois axes recalés sur la façade.
Les trois instances et les connecteurs mère J26/J27/J28 sont vérifiés.
ERC/DRC/parité : 0 ; connexions restantes : 0 ; 17 segments, aucun via.
Les autres PCB, dont l’EQ deux bandes, restent inchangés.

## Révision RGB-3 — LED adressables (30 septembre 2026, état courant)

Spec : `docs/superpowers/specs/2026-09-30-adressable-vu-status-leds-design.md`. Déclencheur : le
devis JLCPCB de RGB-2 — les drivers au verso des VU imposaient un assemblage double face,
+118 $ par lot, alors que « le design c'est gratuit et le coût de fabrication ne l'est pas ».

- **LED** : XINGLIGHT XL-3210RGBC-WS2812B (LCSC C41413182), RGB adressable à IC intégré, corps
  **rectangulaire 3,2 × 1,0 × 1,5 mm** (1204), 5 mA/canal. C'est la LED rectangulaire adressable
  que RGB-1 n'avait pas trouvée ; elle tient dans la fenêtre 6 × 2 mm du baffle, aux mêmes centres.
  Empreinte `nexus:LED_RGB_1204_XL-3210RGBC-WS2812B`, symbole `nexus:XL-3210RGBC-WS2812B`.
- **Filles VU** : une chaîne WS2812B par carte (36 sur Moses, 37 sur Master/Booth avec D37 en
  queue), plus de driver, 2 couches, tout le CMS au recto, 7 condensateurs. Routées par
  `route_vu_chain.py` (motif à la règle + A*). Une seule BOM Master/Booth.
- **Input / FX** : témoin XL-3210, J1 rebroché DIN/DOUT/GND (10/11/12 sur les Input, 7/8/9 sur
  les FX). Les six témoins sont enchaînés derrière la Booth (43 LED sur GP15).
- **Mère** : six lignes de données GP2–GP5, GP9, GP15 à travers 100 Ω (R601–R606), chaîne de
  statut J15.8 → J20…J25, +3V3 permanent sur les nappes VU, SENSE_5V sur GP28 (pont 100k/10k).
  Supprimés : TCA9548A, 74LVC1G125, TPS3808, TPS22919, 2 × PCA9685, 18 × 330 Ω et leurs
  passifs. Codes étendus restants : CD4051, SN65HVD230, 1 nF NP0, électrolytique.
- **Contrat firmware** : [FIRMWARE_LED_CHAINS.md](FIRMWARE_LED_CHAINS.md), `led_chains.json`
  généré depuis les netlists réelles par `check_led_chains.py`, `channel_map.csv` par carte.
- **Contrôles** : `check_led_xl3210_lib.py`, `check_moses_rgb.py` (Moses et VU),
  `check_strip_rgb.py`, `check_mother_led_lines.py`, `check_motherboard_smd.py`,
  `check_led_chains.py`, `check_fab_ready.py`.
