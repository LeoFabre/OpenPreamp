# Faceplate — main module

CAO matériel de la façade avant du **main module**. Les autres modules auront leur propre
`hardware/<module>/faceplate/`. Les maquettes Fusion partagées (caps, toggles, LEDs, baffles)
vivent dans [`../../common/build_mockups/`](../../common/build_mockups/).

Contraintes de placement (pli du boîtier, plafond EQ, symétrie Master/Booth, baffle unique) :
[`main_module_faceplate/PLACEMENT_CONSTRAINTS.md`](main_module_faceplate/PLACEMENT_CONSTRAINTS.md).

## `main_module_faceplate/` — générateur Fusion 360

Script Python paramétrique qui construit la plaque **480 × 176 × 3 mm** (`plate_t`, aluminium
anodisé noir en production ; 2 mm acier peint jusqu'au 3 octobre 2026) avec tous les contrôles du main module (miroir de l'UI webapp) + double VU LED par
bande Moses. Connectique à l'arrière → la façade ne porte que des contrôles.

Spec : [`../../../docs/superpowers/specs/2026-06-28-main-module-faceplate-design.md`](../../../docs/superpowers/specs/2026-06-28-main-module-faceplate-design.md)

### Artefacts générés — ne PAS les exporter à la main

`PARAMS` est la source de vérité. Tous les livrables en dérivent par script, **sans Fusion**, et
`test_layout.py` les régénère et les compare à chaque exécution :

| Produit | Par | Rôle |
|---|---|---|
| `main_module_faceplate_cut.dxf` | `export_cut_dxf.py` | **le fichier de fabrication** — la tôle de 3 mm se découpe là-dessus |
| `pcb_dxf/*.dxf` (17) | `export_pcb_dxf.py` | une carte par zone, pour le fabricant de PCB |
| `main_module_labels.png` + `.json` | `generate_labels_png.py` | le décalque de sérigraphie (+ un sidecar de positions, seul vérifiable) |
| `renders/faceplate_{beauty,layout,zones}.png` | `common/render/render_faceplate.py` (`--zones` pour l'overlay connecteurs) | validation visuelle du layout sans ouvrir Fusion |
| `../faceplate_plate.stl` | `export_plate_stl.py` (le DXF de découpe extrudé de `plate_t`, CadQuery) | maquette 3D (**pas** le chemin de fabrication) |

```
python -m pip install -r main_module_faceplate/requirements.txt
python main_module_faceplate/test_layout.py      # doit dire ALL OK
```

### Envoi en fabrication

Ce qui part chez le découpeur, et rien d'autre :

| fichier | pour | notes |
|---|---|---|
| `main_module_faceplate/main_module_faceplate_cut.dxf` | **découpe**, aluminium 3 mm (anodisé noir) | en mm, origine au coin bas-gauche, un calque par famille (`Outline`, `Pots`, `Toggles`, `LEDs`, `Screws`, `VU`). Contour unique fermé, aucun trait croisé |
| `main_module_faceplate/main_module_labels.png` | **impression des marquages** (UV blanc sur la peinture noire) | 5760 × 2112 px = 480 × 176 mm à 12 px/mm (305 dpi), fond transparent, **même cadre que le DXF** : poser l'image sur la plaque entière, bord à bord |

À dire au fournisseur :
- **52 trous de pot en trou de serrure** (Ø9,5 + encoche de 2,4 mm de large descendant à 6,6 mm sous l'axe) : ce n'est
  pas une erreur de dessin, l'encoche laisse passer l'ergot anti-rotation des potentiomètres
  Alps RK09L. Tolérance de découpe souhaitée ±0,1 mm. Les **13 pots EQ ont un trou rond Ø9,5 sans encoche**
  (`eq_lug_notch` à False) : leur bouton de 10 mm laissait voir 1,6 mm d'encoche ; on **coupe leur ergot** au montage.
- Ébavurer les trous côté face avant (le modèle Fusion porte un chanfrein de 0,3 mm,
  `hole_front_cham`, que le DXF ne peut pas exprimer).
- **Aluminium 3 mm, fraisé en production** (depuis le 3 octobre 2026, pour l'anodisation ; le laser ne sert
  plus qu'aux prototypes). Les 216 fenêtres VU sont des **rectangles 6,7 × 2,7 mm à coins de rayon 0,8**
  (fraise Ø1,6, 3 mm de profondeur), taillés sur les doublures blanches des baffles qui les traversent
  (`vu_window_size()`). Il reste **1,3 mm d'alu** entre deux fenêtres (pas des LED : 4 mm) : à signaler au
  fournisseur. L'encoche des trous de serrure (2,4 mm, fond carré) aura des coins arrondis par la fraise : à
  faire confirmer avec l'ergot des pots. Demander le **masquage de l'anodisation** autour des vis de fixation
  (l'anodisation isole : la façade doit rester reliée au châssis).
- **4 vis de fixation au boîtier** (Sintron 4U, Reichelt « SIN 4 HE SW ») : **M4 tête fraisée** (DIN 7991 /
  ISO 10642), trou Ø4,5 fraisé à 90° jusqu'à Ø9,2 sur la face avant, à 31,5 mm des bords gauche/droit et
  29,3 mm des bords bas/haut (`box_screw_holes()`, cote relevée sur la façade d'origine). Le DXF porte le trou
  (calque `Box`), seul le STEP porte le fraisage : le signaler au fournisseur.
  **M4 et pas M3 (23 octobre 2026)** : les flancs du boîtier ont des trous **lisses de Ø4,5** (pas de filet) et
  la façade d'origine était tenue par les **poignées** du Sintron, dont les goujons filetés font 3,7–3,8 mm
  (M4). Le trou de 4,5 garde la façade compatible avec ces poignées ; sans poignée : DIN 7991 M4 par l'avant,
  rondelle éventail + écrou M4 derrière le flanc. Les deux premières tôles (JLCCNC, 15 octobre) ont été
  coupées à Ø3,4 / Ø6,9 pour du M3 : les **repercer à 4,5 mm et refraiser à Ø9,2** à la main.
- **Marque** : un seul « OpenPreamp » horizontal en Univox Dubplex (lettres 3,9 mm, 175 mm de long), centré
  sur la plaque à 7 mm du bas, sous les contrôles (`brand_marks()`, gravure laser). Plus de « dubplex audio » en face avant.
- 7 trous Ø3,0 reçoivent les light guides imprimés (`../light_guide/`), 4 trous Ø12,5 les
  toggles NKK. Aucune vis de baffle ne traverse la tôle (depuis le 2 octobre : elles viennent du dessous des cartes).

Pièces imprimées qui vont avec la tôle (pas chez le découpeur) : les 7 light guides
(`../light_guide/`) et les **6 baffles VU trois matériaux** (`../vu_baffle/`, une seule pièce : 4 Moses + 2 Master/Booth),
dont les doublures blanches traversent les 216 fenêtres VU, coiffées d'un plafond translucide à fleur de la face avant.

Avant d'envoyer, les deux contrôles doivent passer :

```sh
python main_module_faceplate/test_layout.py                       # géométrie de la tôle, DXF à jour
python ../../common/kicad/tools/check_faceplate_3d.py             # la tôle contre les cartes, en 3D
```

`faceplate_plate.stl` est une **maquette**, pas un fichier de fabrication. Depuis le 2 octobre elle
est produite par `export_plate_stl.py`, qui extrude le DXF de découpe : elle ne peut plus retarder sur
lui (l'export Fusion du 15 juillet n'avait ni les trous de serrure ni les fenêtres actuelles). Seul le
chanfrein d'ébavurage de 0,3 mm manque, que le DXF n'exprime pas non plus. À relancer après chaque
`export_cut_dxf.py` :

```sh
python export_plate_stl.py        # pip install cadquery
```

> **Pourquoi le fichier de découpe est un script et pas un export Fusion.** Deux raisons, et
> aucune n'est esthétique. D'abord, **c'est du matériel source-available** : exiger une licence Fusion
> (propriétaire, Windows/Mac) pour produire le fichier qui découpe la tôle fermerait la porte au
> maker qui veut juste faire fabriquer une plaque — et ça ne tourne pas en CI. Ensuite, **un
> export manuel ne peut pas être gardé** : aucun test ne peut relancer Fusion pour comparer. Le
> DXF de découpe *était* un export manuel, et il a pourri en silence — il portait encore des
> perçages Ø7 alors que les pots étaient passés en Ø9 (Alps RK09L). Découpée telle quelle, la
> plaque n'aurait pas accepté ses potentiomètres.
>
> Le STL, lui, **ne mérite pas ce prix** : ce n'est qu'une maquette, Fusion a déjà le solide exact,
> et le lui faire écrire coûte une ligne et zéro duplication. Le scripter demandait de
> reconstruire le contour à la main — une deuxième implémentation de la géométrie, exactement le
> bug qu'on passe son temps à corriger.
>
> **Aucune géométrie n'est écrite deux fois.** `cut_features()`, `plate_boundary()`,
> `open_slot_path()`, `label_items()` / `label_xy()` sont les définitions ; Fusion et les
> exporteurs ne font que les **traduire** dans leurs primitives respectives. Si tu modifies
> `PARAMS`, relance les scripts ci-dessus — les tests te diront lequel tu as oublié.

### Lancer dans Fusion 360

1. *Design workspace* → ouvre/crée un document.
2. *Utilities → ADD-INS → Scripts and Add-Ins* (`Shift+S`).
3. Onglet **Scripts** → **+** (Add) → sélectionne le dossier `main_module_faceplate/`.
4. Sélectionne `main_module_faceplate` → **Run**.

Le script (re)construit le composant `MainModuleFaceplate` (plaque + perçages + labels)
et les maquettes. Le relancer supprime l'ancien build et reconstruit.

### Caps instanciés (éditer une fois → partout)

Les caps, toggles et lentilles VU sont des **composants instanciés** : 4 définitions
(`Cap_Small`, `Cap_Medium`, `Toggle`, `VU_Lens`) posées en occurrences liées (53 / 10 /
4 / 8), toutes regroupées sous un composant parent **`MainModuleFaceplate_Mockups`** (la
racine porte donc 3 composants : la plaque, ce groupe de mockups, et `MainModuleFaceplate_Labels`). Modifier la géométrie, la taille ou la
couleur d'une définition met à jour **toutes** ses instances d'un coup. Les apparences sont
posées au niveau composant via le dict `APPEARANCES` en haut du `.py` (tôle noir mat, caps
small noir brillant, caps Gain or poli, toggles alu satiné, lentilles VU jaune-ambre
translucide) — édite-le pour recolorer tout l'ensemble en une fois.

Détails maquette : les caps ont un **chanfrein** et un **curseur creusé** (rainure) en
argent brillant qui **court jusqu'à l'anneau extérieur** (il traverse le chanfrein). Les
cotes du relief sont dans `PARAMS` : `cap_cham_dist` (largeur du chanfrein), `cap_cursor_w`
(largeur du curseur), `cap_cursor_depth` (profondeur), `cap_cursor_inset` (retrait par
rapport au bord — `0` = rejoint l'anneau). Le **toggle** est réaliste — base **hexagonale** (écrou) + poignée
**conico-sphérique** (cône évasé : fin à la base près de l'écrou, plus large vers le
sommet, surmonté d'un dôme), fusionnés en un seul corps. La poignée est **penchée vers le
haut** (`toggle_tilt_deg`, 25° — pivote autour du haut de l'écrou) comme un kill activé ;
`0` = levier droit.

### LED indicateurs de gain

Une **LED Ø5 rouge** (dôme hémisphérique translucide, composant instancié `Gain_LED`) est posée
en **bas-à-droite** de chacun des 6 knobs Gain du bloc gauche (Input A-D Gain + Returns FX A/FX B
Gain) — perçage Ø5 dans la plaque + mockup dôme. Position réglable via `gain_led_dx` / `gain_led_dy`
(offset depuis le centre du knob), diamètre `gain_led_d`. Désactivable avec `build_gain_leds: False`.

### Labels = front web (1:1)

Les labels vivent dans leur **propre composant** `MainModuleFaceplate_Labels` (frère de la
plaque et des mockups sous la racine — la racine porte donc 3 composants). Deux modes via
`label_fast` :

- **joli mais lent** (défaut, `label_fast: False`) : labels **embossés en blanc** (texte extrudé
  `label_emboss` mm en relief sur la face avant, apparence `Plastique - Mat (blanc)`) ; l'esquisse
  source et son plan sont masqués → texte blanc, sans encadré orange. ~380 corps → rebuild lent.
- **moche mais rapide** (`label_fast: True`) : le texte d'esquisse plat reste visible, aucune
  géométrie extrudée → rebuild quasi instantané pour itérer la disposition.

Mettre `label_emboss: 0` (en mode lent) revient à de simples esquisses sans relief.

Règle des libellés : **un bouton doré porte le nom du signal dont il règle le niveau** (`input a…d`,
`fx a`/`fx b` pour les retours, `master`, `booth`, et le niveau de chaque bande Moses : `sub bass/bass/mids/highs`).
Les envois des tranches s'appellent `send a`/`send b` (les retours restent `fx a`/`fx b`), les toggles Moses
`kill`. Le reste : `high/mid/low`, `low cut/high cut`, EQ `31Hz…16kHz`, Moses `release/attack/ratio/threshold`.
Depuis le 15 octobre 2026, la façade s'écarte donc du webapp (`MainModule/`) sur ces points. Source : les fonctions de layout (`left_block`,
`block_headers`, `eq_row`, `moses_bands`) — alignées sur les composants React.

### Master + Booth (bandeau de sortie, sous Moses)

Un **bandeau de sortie** occupe le bas de la plaque, sous Moses (qui est remonté de `moses_y_shift`
pour dégager la place) :

- **Master** : knob Ø18 (`Cap_Master`, or poli — `master_cap_d` définit son diamètre ;
  `strip_layout_cap_d` conserve la géométrie des VU et PCB à sa référence Ø15), centré sous Moses (`master_x`, `master_y`, ligne abaissée au plus bas
  praticable). De part et d'autre, **2 barres VU horizontales
  empilées par côté** (niveau + réduction de gain) — colonne gauche = canal **L**, droite = **R**,
  `master_vu_count` segments chacune (fenêtres fines/hautes `master_vu_w`×`master_vu_h`, pitch
  `master_vu_pitch`). Remplissage **center-out** : silence près du knob, montée vers l'extérieur ;
  vert (près du knob) → ambre → rouge (bord), via `master_vu_red_count` / `master_vu_amber_count`.
  Les blocs-lentilles translucides du mockup (`Master_VU_{Amber,Red,Green}`) sont désactivables par
  `build_master_vu_mockup: False`.
- **Booth** : knob Ø15 (`Cap_Medium`, or) en bas-à-droite **dans l'ouverture** (`booth_x`,
  `booth_y` = `master_y`) + une **LED Ø5** (`Gain_LED`) — sortie cabine DJ.

Données de métrage déjà exposées : shm **slot 7** (master limiter) porte `peak L` / `peak R` / `GR`
(le câblage des LED sur ces champs est en aval, hors CAO).

### Finitions d'arêtes (sécurité)

Pour ne pas se couper sur la tôle 2 mm brute, le générateur casse les arêtes vives (dict `PARAMS`) :

- `corner_r` : congé sur les 4 coins extérieurs de la plaque (arêtes verticales) — fait dans l'esquisse d'outline.
- `slot_mouth_r` : congé sur les coins rentrants (les « dents ») à la bouche de chaque encoche d'oreille — feature fillet 3D (8 arêtes).
- `vu_win_r` : rayon aux coins des lucarnes VU (colle au rendu laser) — fait dans l'esquisse de perçage.
- `hole_front_cham` : micro-chanfrein sur le pourtour **avant** de **chaque trou rond** (pots/toggles/LED/PCB — toutes les boucles internes circulaires de la face avant) — ébavurage + assise propre écrou/rondelle.
- `edge_break` (défaut `False`) : chanfrein sur tout le périmètre avant+arrière (ébavurage global). Lourd dans le modèle + normalement une étape de finition physique → opt-in (`edge_break_size`).

Les traitements 3D (fillet/chamfer) sont sautés en `fast_iter` (itération de layout).

### Régler la disposition

Tout est dans le dict `PARAMS` en haut du `.py` (millimètres). Édite une valeur, sauvegarde,
relance → toute la plaque se réagence. Les valeurs sont aussi recopiées en *User Parameters*
Fusion (`fp_*`) pour référence.

| Paramètre | Effet |
|-----------|-------|
| `col_pitch` / `row_pitch` | espacement des pots du bloc gauche (entrées + returns) |
| `eq_pitch` / `eq_zigzag` | espacement EQ13 ; `eq_zigzag>0` remonte un bouton sur deux |
| `moses_band_pitch` | largeur d'une bande Moses (zone serrée — voir spec) |
| `pot_hole_d` / `toggle_hole_d` / `mount_hole_d` | Ø des perçages |
| `cap_small_d` / `cap_medium_d` / `cap_h` | taille des boutons (visuel/maquette) |
| `vu_led_w/h/pitch` / `vu_count` | lucarnes des VU |
| `master_x` / `master_y` / `master_cap_d` | position + Ø du knob Master |
| `master_vu_count` / `master_vu_w/h/pitch` / `master_vu_gap` | barres VU Master (segments, géométrie, jour au knob) |
| `master_vu_level_y` / `master_vu_gr_y` | hauteur des barres niveau / réduction de gain |
| `master_vu_red_count` / `master_vu_amber_count` | dégradé couleur center-out |
| `booth_x` / `booth_y` | position du knob Booth (dans l'ouverture, ligne du Master) |
| `moses_y_shift` | remontée du bloc Moses pour dégager le bandeau Master |
| `pcb_mount_holes` / `pcb_mount_hole_d` | trous de fixation PCB (M3), motif imposé par la façade |
| `build_mockups` / `build_labels` / `engrave_depth` | maquettes 3D / sérigraphie / gravure |
| `label_fast` | `True` = labels esquisse plats (moche/rapide) ; `False` = embossés blancs (joli/lent) |

### Inventaire produit

63 perçages pot Ø7 + 4 toggles Ø12 + 6 trous de fixation Ø4,5 + 8 VU × 20 lucarnes (160)
+ 6 LED Ø5 (indicateurs de gain). **Bandeau de sortie** : +2 perçages pot Ø7 (Master + Booth)
+ 80 lucarnes VU Master (2 côtés × 2 barres × 20) + 1 LED Ø5 (Booth). **Fixation PCB** : 6 trous
Ø3,2 (M3, positions à finaliser contre le PCB routé).
