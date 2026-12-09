# Main Module faceplate — contraintes de placement (contrôles & PCB)

Contraintes de conception établies au fil des itérations (BMad Phase 4). Le générateur
paramétrique `main_module_faceplate.py` (dict `PARAMS`) est la source de vérité ; ce
document explique le **pourquoi** derrière les valeurs, pour ne pas les casser par accident.

Repère : `y = 0` au bord **bas** de la plaque. Plaque acier 480 × 176 × 2 mm, peinte noir.
Les positions miroir de l'UI webapp.

---

## 1. Contrainte de pli du boîtier (bandes interdites haut/bas)

- Le boîtier se **replie sur la façade** sur **12 mm en haut et 12 mm en bas** pour la visser.
- Fixation réelle (Sintron 4U, relevée sur la façade d'origine) : **4 vis M4 fraisées** (trous lisses Ø4,5 des flancs, écrou derrière ; compatibles avec les poignées d'origine) dans les flancs du
  boîtier, à **31,5 mm** des bords latéraux et **29,3 mm** des bords haut/bas (`box_screw_holes()`, dans les
  deadzones de §2). Test : `test_box_screw_countersinks_keep_a_web_to_every_other_cut`.
- → Zone utile = **150 mm centrés verticalement** : composants/trous autorisés uniquement
  pour **12 < y < 164**. Rien (perçage, LED, pot, connecteur) dans `y < 12` ou `y > 164`.
- Source dure : `PARAMS['fold_h']` (12) + `test_pcb_zones_clear_the_enclosure_folds`.
- Conséquence appliquée : les **pattes de vis des baffles VU** ont été basculées sur le bord
  **haut** (rotation 180° de la même pièce imprimée) pour dégager le pli du bas.

## 2. Deadzones horizontales (ouverture du boîtier)

Analogue horizontal de §1 : la tôle déborde le boîtier, et le boîtier a un cadre avant.

- La plaque fait **480 mm** de large ; le **boîtier** en fait **440** → **20 mm d'oreille de
  fixation de chaque côté** (`ear_w`). Le **cadre avant** du boîtier mord encore **20 mm** de
  chaque côté avant l'ouverture visible.
- → **Ouverture utile = 400 mm centrés : contrôles autorisés uniquement pour `40 < x < 440`.**
  Rien de visible (pot, LED, trou, connecteur) dans `x < 40` ni `x > 440`.
- **Deadzones = 40 mm à gauche + 40 mm à droite** (20 oreille + 20 cadre, chaque côté).

| Zone (x, origine bord gauche) | Largeur | Rôle |
|---|---|---|
| `[0, 20]` | 20 mm | Oreille de fixation gauche (480 plaque vs 440 boîtier) |
| `[20, 40]` | 20 mm | Cadre avant du boîtier (opaque) |
| **`[40, 440]`** | **400 mm** | **Ouverture utile** — contrôles ici uniquement |
| `[440, 460]` | 20 mm | Cadre avant droit |
| `[460, 480]` | 20 mm | Oreille de fixation droite |

- Conséquence appliquée : `left_x0` (43,5), `eq_pitch` (19) et `moses_band_pitch` (60,57) sont
  calés pour que la **1ʳᵉ colonne input**, le **dernier pot EQ** et le **cadre droit du baffle
  bande-4** tombent **flush** aux bords de l'ouverture (x=40 / x=440) → usage maximal des 400 mm.
- **Source dure** : `test_layout.py` (`OPEN_MIN, OPEN_MAX = 40.0, 440.0`), asserté sur pots, VU et
  knobs master/booth. ⚠️ `PARAMS['margin']` (25) n'est **PAS** cette borne — c'est l'inset visuel
  du render (`render_faceplate.py`), pas la contrainte physique.

### 2b. Contour PCB = COMPOSANT, jeu 1 mm (INVARIANT, non négociable)

- Le contour des cartes filles (`pcb_zones`) borne l'**empreinte du composant**, **pas le cap** —
  le knob est devant la tôle et déborde librement. Exception : **Moses & Master/Booth restent en
  cap** car leur IDC (34 mm) est plus gros que le pot → c'est le connecteur la dimension dominante,
  la zone cap le contient déjà.
- ⚠️ **`pot_body_w×pot_body_h` (12,5×9,4) décrit le pot COUCHÉ, broches sur le côté** — il ne borne
  plus rien sur input/returns/Moses, où les RK09L sont posés **broches au sud** (rotation 90
  uniforme, imposée par l'indexation des caps à vis). Portées réelles depuis l'axe, en cuivre :
  **sud 7,5 + 0,9**, **nord 1,0** (pastilles d'ergot, à la hauteur de l'axe), **x 4,75 + 1,5**,
  plus 0,5 mm de règle cuivre/bord. `_strip_zone()` et `MOSES_POT_PIN_REACH` appliquent ça.
  Sans ça la zone sous-estimait la hauteur de 3,14 mm et `_nudge_on_board()`
  (`gen_daughter_pcb.py`) rentrait le pot du bas de **2,50 mm** pour garder ses broches sur la
  carte — or `pot_hole_d` = 9,0 pour un fût **M9×0,75** : jeu radial **nul**, le pot ne rentre
  plus dans la plaque. Constaté sur `fx_returns_rgb` RV3 et `input_strip_rgb` RV6, corrigé
  2026-09-24.
- **Trou de pot = trou de serrure** (2026-10-02) : `pot_hole_d` passe à **9,5** (0,25 mm de jeu
  radial sur le M9 au lieu de zéro) et chaque trou porte une **encoche** de 2,4 mm de large qui
  descend à **6,6 mm sous l'axe** (`pot_hole_path()`, un seul contour). Elle laisse passer
  l'**ergot anti-rotation** du RK09L (languette du cadre 2,0 × 0,8 mm, à 5,6–6,4 mm de l'axe côté
  broches, qui dépasse de 0,8 mm la face d'appui : sans encoche il entrait de 0,9 mm dans la tôle).
  Valable parce que **tous les RK09L sont posés broches au sud** ; un pot tourné autrement
  remettrait son ergot contre la tôle. Vérifié en 3D sur les 65 pots : ergot à (0 ; −6,0),
  0,20 mm de jeu dans l'encoche ; 8,3 mm de tôle minimum entre une encoche et une autre découpe
  (`test_pot_lug_notches_keep_a_real_web_to_every_other_cut`).
- **`pcb_keepout_clear` = 1 mm** : chaque PCB garde ≥ 1 mm vers les keepouts (deadzone L/R + replis)
  ET ≥ 1 mm entre PCB voisins (assemblage). → cible réelle `[41,439] × [13,163]`.
- La **colonne A** est décalée (`left_x0` 43,5→54,8) car sa LED gain (bas-gauche) est l'élément le
  plus à gauche et doit dégager les 41 mm. Connecteurs **droits partout** (inputs debout, returns à
  plat — pots trop serrés pour le debout). Gaté par `test_pcb_zones_within_opening_and_clearance`.
- **LED gain : le contour borne l'EMPREINTE PCB, pas le trou Ø3** (`gain_led_d`, qui reste la cote
  de perçage façade/light-pipe). Sinon le board le plus serré (col-A) laisse dépasser les pads de
  la LED hors Edge.Cuts (~0,5 mm) — corrigé 2026-07-20.
- ⚠️ **`gain_led_body` (5 mm) décrit la RGB 3 mm TRAVERSANTE**, remplacée depuis par un 1206 CMS
  (Ekinglux E6C1206RGBC3UDA, LCSC C375571) dont les pastilles font **3,5 × 1,8 mm**. `_strip_zone()`
  borne sur ces cotes-là ; `gain_led_body` ne reste que pour le raisonnement sur `left_x0` (la LED
  est l'élément le plus à gauche de la colonne A) et n'est **plus** la borne du contour.

## 3. L'EQ 13 bandes est le plafond au-dessus de Moses (fixe)

**Marge de cuivre EQ (18 septembre 2026)** : `eq_pcb_side_margin = 0.6 mm`
s’ajoute à gauche et à droite des zones EQ. Avec les RK09L à 90°, les languettes
de fixation atteignent l’ancienne limite latérale du PCB ; le contour est élargi
sans déplacer les axes. Dimensions : **51 × 18 mm** (3 bandes), **32,35 × 18 mm**
(2 bandes). Les DXF de zones EQ sont synchronisés et les marges de boîtier vérifiées.


- Les 13 pots EQ forment **une rangée à y = 154** (cap Ø13 → PCB EQ de y ≈ 147,5 à 160,5),
  courant en x de **208 à 436** — donc au-dessus de **tout Moses ET de la section Master/Booth**.
- L'EQ **ne peut pas remonter** (cap top 160,5, pli à ~164 → ~3,5 mm de marge).
- → C'est **le bas des PCB EQ (~147,5)** qui plafonne la montée de Moses, **pas le pli**.
- Marge actuelle **Moses ↔ EQ ≈ 9,4 mm**.
- **Écart EQ uniforme (INVARIANT)** : les 13 pots EQ gardent un **pas unique `eq_pitch`** — tous
  équidistants, sans exception. Une reprise horizontale pour tenir dans les 400 mm (§2) ne doit
  **jamais** créer d'écarts inégaux entre pots EQ : on réduit `eq_pitch` **uniformément** (ou on
  décale `eq_x0`), jamais un pot au cas par cas. Le pot 1 reste calé sur Moses band-1
  (`moses_x0 = eq_x0 + 30,47`), donc décaler `eq_x0` déplace aussi le repère Moses.
- **EQ = même pot RK09L, petit cap** : l'EQ utilise le **même potentiomètre RK09L** que tout le
  reste (composant 12,5 mm → c'est LUI qui borne le PCB, `eq_pot_body_d`=12,5), avec un **cap plus
  petit** en façade (`eq_cap_d` = 10 mm, bouton devant la tôle, sans effet sur le PCB). Pour caser
  les 13 bandes dans l'ouverture avec le jeu 1 mm (§2b), `eq_pitch` est réduit **uniformément**
  19→18,65 (écarts toujours égaux). ⚠️ Un petit *cap* ne réduit PAS l'empreinte PCB — seul un vrai
  petit *pot* le ferait (pas de footprint dispo → on garde le RK09L).

## 4. Moses — VU 18 LED & centrage des contrôles

- **18 segments par barre VU** (au lieu de 20), pour **Moses ET Master/Booth**. Motif double :
  1. raccourcir la colonne VU de 8 mm au sommet → laisser monter le bloc Moses sans toucher l'EQ ;
  2. garder **un seul STL de baffle** valable partout (voir §6).
- **Plafond de zone Moses** : c'était le **cap du pot Release** (le plus haut) qui dépassait,
  pas la colonne VU. En recentrant les pots comp (ci-dessous) on a fait redescendre ce plafond.
- **Contrôles de compression centrés face au VU** : les 4 pots (Threshold / Ratio / Attack /
  Release, zigzag 18 mm) ont leur **centre de cluster aligné sur le centre de la colonne VU**
  (`vu_y0 + (vu_count-1)·pitch/2`). Décalés de −7 mm par rapport à l'origine.
- **Level + Kill** sur une **rangée basse séparée** (abaissée pour dégager les labels VU au-dessus) —
  volontairement sous le VU, hors du cluster comp. Le knob est sérigraphié `level` comme dans la
  webapp (le paramètre moteur, lui, s'appelle toujours `makeup`).
- Le **bloc Moses entier** est remonté via `moses_y_shift` (22,5 mm) pour ouvrir la section
  Master/Booth en dessous tout en gardant **3 mm de gap Moses ↔ boards du bas**.
- **L'EQ bell paramétrique par bande (freq / gain / Q) n'est PAS sur la façade — il est web-only.**
  Le zigzag n'occupe qu'un pot par rangée : la moitié droite de la grille est libre, et on a
  effectivement essayé de l'y loger (3 pots de plus par bande). Ça marche géométriquement, mais la
  zone devient dense, et l'aérer demande de la hauteur qui n'existe que **sous** Moses : il faut
  alors dégager les 10,5 mm empilés au-dessus des barres VU, ce qui coûte **§5** (le PCB
  Master/Booth réutilisable, fusionné en un grand PCB unique pour déporter l'IDC) **et §6** (le
  STL de baffle unique, dont les pattes doivent passer sur les petits côtés). Deux invariants
  perdus pour trois pots : arbitrage tranché contre. Si l'EQ devait un jour monter sur la tôle,
  c'est ce prix-là qu'il faudra ré-accepter.

## 5. Master / Booth — deux PCB identiques, symétrie autour du master

**Mise à jour du 17 septembre 2026 — proposition A retenue :** bouton Master Ø18 mm
(`master_cap_d`), autres boutons medium dont Booth Ø15 mm. Le composant Fusion
`Cap_Master` est indépendant de `Cap_Medium`. Les centres, VU, baffles et contours PCB
restent identiques : leur ancienne référence Ø15 est désormais `strip_layout_cap_d`.
Le bord inférieur du Master est à y=13 mm, soit 1 mm au-dessus du repli. Son label
remonte de 1,5 mm. Le passage électrique CMS/RGB reste à réaliser après sélection
des LED, de leur optique et des drivers ; cette modification ne le réalise pas.

- **PAS un seul gros PCB** : c'est **UN PCB réutilisable, utilisé deux fois** (Master + Booth),
  empreinte identique **96 × 28 mm** (`knob + 18 LED VU vers la gauche + emplacement LED statut +
  pattes de vis baffle`).
- **`master_x` = centre visuel du bloc Moses** (320,64) : bounding box de tout ce qui se **voit**
  (bord gauche = bord du cap du pot Attack, 204,28 ; bord droit = bord de la colonne VU de la bande 3,
  436,99). Ce n'est **pas** le centre des zones PCB Moses (321,14), qui déborde asymétriquement.
- **Symétrie autour du knob master** : `booth_x = master_x + 2·inner + (n-1)·pitch` de sorte que
  le knob master soit **équidistant (15,5 mm)** de sa VU à gauche et de la VU de booth à droite.
  Le knob booth se décale avec (419,64).
- **Jeu de 3 mm entre les deux boards** : réglé via `master_vu_gap` (7 mm) — écarte les VU du knob
  des deux côtés symétriquement, sans casser la symétrie ni la réutilisabilité du PCB.
- **Espacement VU uniforme** dans toute la séquence (VU · knob master · VU · knob booth · LED).

## 6. Baffle 3D unique (homogénéité d'impression)

- **Une seule pièce de baffle imprimée sert partout**. Pour ça :
  - l'espacement des 2 barres VU Moses = **9 mm** (= l'espacement Master/Booth `gr_y 17 / level_y 26`) ;
  - schéma de pattes de vis unifié : **2 lugs sur un bord long, aux 5ᵉ cellules depuis chaque bout** ;
  - grille Moses (cellules verticales) = grille Master **tournée 90°** → **STL identique**.
- Congruence vérifiée dans le générateur ; **Moses et Master/Booth doivent garder le même
  `vu_count` / `master_vu_count`** (18) sous peine de casser cette congruence.

## 7. Connectique — drivers centralisés, sous-PCB en périphériques IDC

- Les **MAX7219 (1 par bande Moses / par VU Master / par VU Booth)** vivent **tous sur le PCB mère**
  (avec le Pico), chaînés en SPI. Les sous-PCB LED/pots/switches sont des **périphériques** reliés
  par **nappes IDC**. Zéro composant actif sur les sous-PCB.
- **No-SMT** (story 4.1) : tout composant actif est DIP/breakout sur headers, sur le PCB mère.
- **IDC Master/Booth** : header **droit 2×7 (14 broches)** monté **à plat au-dessus du baffle VU**,
  dans le créneau **entre les deux vis** du board. Porte la matrice 40 LED (13 lignes + GND) vers
  le PCB mère. → réservé par `strip_idc_reserve` (4,5 mm) ajouté en haut du board.
  (Le montage à plat impose que le board soit assez haut ; d'où la montée de Moses au §4.)

## 8. Récap des marges verticales (état courant)

| Élément | valeur |
|---|---|
| Zone utile (pli) | 12 < y < 164 |
| Bas PCB EQ (plafond Moses) | ~147,5 |
| Haut zone Moses | ~138,1 |
| Gap Moses ↔ EQ | ~9,4 mm |
| Gap Moses ↔ boards Master/Booth | 3,0 mm |
| Boards Master/Booth (haut) | ~40,5 |
| Bas boards (dégage le pli bas) | 12,5 |
| Gap entre board Master et board Booth | 3,0 mm |
| Équidistance VU gauche/droite du knob master | 15,5 mm |
| `master_x` (centre visuel Moses) | 320,64 |
| Bords boards : master 235,14→331,14 · booth 334,14→430,14 | 96 × 28 mm chacun |

Pour l'horizontal (ouverture 400 mm, deadzones 40 mm), voir **§2**.

## 9. Boutons — tailles, quantités et fixation (source unique)

Deux jeux de diamètres dans le dict `PARAMS` du générateur, à ne pas confondre :

- `cap_small_d` / `cap_medium_d` / `master_cap_d` / `eq_cap_d` (13 / 15 / 18 / 10 mm) sont la **référence de
  placement** : `label_xy()` en déduit la position des étiquettes gravées et `pcb_zones()` la taille des zones
  Moses / Master. Tôles (JLCCNC, 15 octobre) et cartes (JLC, 16 octobre) sont fabriquées sur ces valeurs : **ne
  plus les modifier**, la gravure se décalerait par rapport à la découpe.
- `knob_eq_d` / `knob_small_d` / `knob_medium_d` / `knob_master_d` (9,5 / 12,5 / 14 / 14 mm) sont les **boutons
  réellement achetés** (24 octobre 2026), dessinés dans Fusion (`Cap_*`) et dans les rendus 2D.

Quantités comptées sur les fonctions de layout (`left_block`, `moses_bands`, `eq_row`, `master_bridge`,
`booth`) — 65 pots, soit exactement la commande de RK09L de `../../pcb/ACHATS_A_LA_MAIN.md`.

| Bouton (composant Fusion) | Bouton acheté | Ø | Qté | Pots |
|---|---|---|---|---|
| EQ (`Cap_EQ`) | trou en D, noir, trait blanc (AliExpress 1005008064138753) | **9,5 × 11** | **13** | les 13 bandes EQ |
| Small (`Cap_Small`) | Tongxuan alu moleté **à vis**, noir (1005008593688808) | **12,5 × 15** | **24** | strips Input A–D / Returns (High, Mid, Low, Send A, Send B ; Low cut, High cut × 2) |
| Small, réglages Moses | **les deux** : Tongxuan 12,5 à vis **et** trou en D 9,5, à comparer au premier montage | 12,5 ou 9,5 | **16** | Threshold, Attack, Ratio, Release × 4 bandes (dessinés en 12,5 pour l'instant) |
| Medium, or (`Cap_Medium`) | Tongxuan alu moleté **à vis**, doré (1005008593831454) | **14 × 14** | **11** | 4 Gain Input A–D, 2 FX A / FX B, 4 niveaux de bande Moses, 1 Booth |
| Master (`Cap_Master`) | idem | **14 × 14** | **1** | Master |

**Fixation : vis de serrage ou trou en D, sur le même RK09L partout.** L'axe est en métal Ø6 **à méplat** (seul
code d'axe du RK09L) : un bouton à insert moleté (« WH148 », « arbre moleté ») n'y tient pas. **Tous les pots de
toutes les cartes sont à 90°** (broches au sud) depuis le commit `6d3070f` du 20 septembre 2026 — Moses compris,
vérifié dans les `.kicad_pcb` le 24 octobre. Un bouton à trou en D pointe donc dans le même sens sur toutes les
cartes ; la vis reste préférable là où l'on veut pouvoir réindexer le trait.

**Cotes devant la tôle (fiche Alps RK09L, dessin n°4 = RK09L1140A2U et RK09L114001T à cran central, relue le
22 octobre 2026).** La « mounting surface » du dessin est le **PCB** ; depuis le PCB : base du
canon à 10 mm (= dos de la tôle, `pcb_gap`), canon M9 L_B = 7 → fin à **17 mm**, axe
L₁ = 20 compté depuis 10 → bout à **30 mm**, méplat ℓ₁ = 12 (profondeur 4,5 sur Ø6). Face
avant de la tôle à 13 mm. Donc, mesuré depuis la **face avant** :

| | depuis la face avant |
|---|---|
| Canon qui dépasse (rondelle + écrou M9) | **4 mm** |
| Axe qui dépasse | **17 mm** |
| Méplat | de **5 mm** à 17 mm (12 mm, commence 1 mm après le canon) |

⚠️ `ACHATS_A_LA_MAIN.md` parle d'un « canon de 12 mm » pour l'A2U : c'est ℓ₁ (la longueur du
méplat) lue à la place de L_B. Le canon fait 7 mm.

**Hauteur de bouton.** Un bouton sans lamage pose sa base sur l'écrou, soit ≈ 2,5 mm au-dessus
de la tôle (rondelle 0,5 + écrou ≈ 2) : il reste **14,5 mm d'axe à loger** dans le bouton. La
cote qui décide est donc la **profondeur du trou borgne ≥ 15 mm**, pas la hauteur totale. Si le
trou est moins profond, l'axe bute et le bouton flotte d'autant au-dessus de l'écrou. Avec
2–3 mm de paroi au sommet, la hauteur minimale sans flottement est **17–18 mm** ; **18–20 mm**
est la plage confortable. La vis peut être n'importe où entre 3 et 14 mm de la base du bouton,
elle tombe sur le méplat. Un bouton à jupe avec lamage pour l'écrou (Ø15 / Ø18 seulement, le
six-pans M9 fait ~11 mm) pose sa base sur la tôle et masque l'écrou : il faut alors ≥ 17 mm de
trou et ~20 mm de haut.

**⚠️ Conséquence pour les boutons achetés (24 octobre).** Ils sont plus bas que les 17–18 mm ci-dessus :
- **Tongxuan, 15 mm de haut** (trou probablement ≈ 12–13 mm) : il pose sur l'axe, **≈ 2–3 mm au-dessus de l'écrou**.
  Pour l'asseoir sur l'écrou, **raccourcir l'axe de 2–3 mm** (scie à métaux, puis ébavurer) ; le méplat reste
  largement assez long pour la vis.
- **Trou en D, 11 mm de haut** : le trou en D ne descend pas sur la partie ronde de l'axe, qui va de la tôle à
  **5 mm** devant elle (le méplat commence là). Sa base reste donc à ≥ 5 mm de la tôle, soit ≈ 2,5 mm au-dessus de
  l'écrou, et il faut **raccourcir l'axe d'environ 5 mm** pour qu'il ne dépasse pas du dessus.
- À mesurer sur les échantillons avant de couper les 65 axes : profondeur réelle du trou, et hauteur sous bouton
  qu'on accepte visuellement.

**Jeu entre boutons voisins** (vide bord à bord, layout courant). En dessous de 7–8 mm on ne pince plus un
bouton sans frôler le voisin.

| Endroit | Référence 13 / 15 / 18 / 10 | Boutons achetés |
|---|---|---|
| EQ, deux bandes (entraxe 18,65 mm) | 8,6 mm | **9,2 mm** (Ø9,5) — un Ø12,5 tomberait à 6,1 mm, trop serré |
| Gain Input ↔ High (entraxe 22 mm) | 8,0 mm | 8,5 mm |
| Moses, Threshold ↔ niveau de bande | 10,3 mm | 11,1 mm (Ø12,5) / 12,6 mm (Ø9,5) |
| Master ↔ niveau `mids` (entraxe 38,1 mm) | 21,6 mm | 24,1 mm |

Un plus gros bouton ne change **rien** au PCB (le knob est devant la tôle, §2), seulement
l'ergonomie et les collisions en façade.

---

*Voir aussi : `docs/superpowers/specs/2026-07-07-faceplate-led-driver-max7219-design.md`
(driver LED MAX7219 centralisés) et `hardware/main_module/faceplate/README.md`.*
