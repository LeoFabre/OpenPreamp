# Baffles VU — trois matériaux, un segment net par LED

Les segments VU des Moses et de Master/Booth sont éclairés par des **WS2812B-2020** (2,2 × 2,0 mm, 0,84 mm de
haut, émission vers le haut), **9 mm sous la tôle**. Jusqu'au 5 octobre 2026 c'étaient des XL-3210, qui se sont
révélées à **vue latérale** (couchées, dôme dans le plan de la carte) : elles éclairaient les murs et leur dôme
mordait dans les doublures. Sans rien, la fenêtre montre la puce comme un point au fond d'un puits ; avec un
diffuseur sous la tôle, la moitié d'une fenêtre disparaît vue à 45° (l'épaisseur de la tôle fait tunnel).
Chaque alvéole a donc des murs noirs, une doublure blanche **qui traverse la tôle**, et un plafond translucide
posé sur la doublure, à fleur de la façade.

![coupe](vu_baffle_coupe.png)

| matériau | rôle |
|---|---|
| **noir** | contour, murs de 1 mm entre alvéoles, pattes et trous de vis. **Rien que des murs**, qui s'arrêtent 0,2 mm sous la tôle. Opaque : **aucune lumière ne passe d'une alvéole à l'autre** |
| **blanc** | doublure de 0,4 mm sur les quatre parois de chaque alvéole, qui **monte à travers la fenêtre de la tôle** jusqu'à 1 mm sous la face avant : la lumière que le noir absorberait est renvoyée vers le haut, et le blanc remplace le tunnel d'alu |
| **translucide** | **plafond de 1 mm** au sommet de chaque doublure, de sa taille extérieure, **à fleur de la face avant** : le segment s'allume à la surface de la façade, lisible sous tous les angles, puce invisible |

**Un seul modèle, imprimé 6 fois** : 4 Moses (2 colonnes × 18, pattes à gauche) et Master/Booth (le même tourné
de 90°, pattes en haut). `vu_baffles()` vérifie à chaque exécution que les six emplacements sont la même pièce.

## Les fenêtres de la tôle sont taillées sur les doublures

Depuis le 3 octobre 2026 (Leo), la tôle fait **3 mm** (aluminium anodisé, **fraisé** en production, découpé au
laser seulement pour les prototypes), et ses fenêtres VU sont l'extérieur des doublures plus **0,15 mm par côté**
(`baffle_win_clear`, calculé par `vu_window_size()`) : **6,7 × 2,7 mm** sur Moses, 2,7 × 6,7 sur Master/Booth,
en **rectangles à coins de rayon 0,8** (`vu_win_r` : une fraise Ø1,6 sur 3 mm). Doublures et plafonds ont les
mêmes coins moins le jeu (rayon 0,65 dehors, 0,25 dedans).

Pourquoi 0,15 mm et pas plus : le pas des LED est de 4 mm (fixé par le PCB), donc chaque dixième de jeu se prend
sur l'alu entre deux fenêtres. À 0,15 il reste **1,3 mm d'alu** entre deux segments (1,1 à 0,25). Le jeu peut
être serré parce que le peigne flotte de 0,3 mm dans le cadre : c'est la tôle qui centre les doublures en se
posant, aidée par le chanfrein de 0,2 mm du plafond.

## Encoche de la LED

La WS2812B-2020 fait 2,0 mm de large, la cavité 1,6. Chaque doublure (et la plaque du peigne) est donc
**évidée au pied, au-dessus de la LED** : 2,5 mm le long de la cellule (`led_body_w` + 2 × `baffle_led_clear`),
toute l'épaisseur de la doublure en travers, jusqu'à 1,09 mm de haut (`led_body_z` + 0,25). La doublure fait
une petite voûte au-dessus de la LED et reste tenue à la plaque par le reste de sa longueur ; la LED garde 0,5 mm
jusqu'aux murs noirs. Géométrie dans `vu_led_notch()` de la façade, lue par le générateur et par le contrôle 3D
(contre-épreuve : sans encoche, les 216 LED sont dans la matière).

## Deux pièces qui s'emboîtent en une fois

Conseil de l'imprimeur de Leo (2 octobre 2026) : imprimer séparément et assembler, avec du jeu.

| pièce | matériaux | contenu |
|---|---|---|
| **cadre** | noir | contour, murs, pattes (trous pilotes des vis) ; ouvert en haut |
| **peigne** | blanc + translucide, une impression bi-matière | une **plaque blanche** de 0,6 mm perforée à chaque cavité et à chaque vis, qui porte les **36 doublures** ; au sommet de chaque doublure, son **plafond translucide** |

Le peigne s'enfile **par le dessous** dans le cadre : les doublures montent dans les alvéoles et dépassent du
cadre de 3,2 mm, de quoi traverser la tôle. Une seule manipulation, aucune pièce volante. Jeu d'emboîtement
**0,3 mm** entre l'extérieur des doublures et les murs (`baffle_fit_clear`, 0,2 à 0,4 selon l'imprimante),
validé au premier essai.

Historique : la première version avait un couvercle noir et des bouchons translucides qui traversaient seuls la
tôle (et un épaulement à 0,1 mm de jeu dans le couvercle) ; la deuxième, des murs seuls et un bloc translucide sur
un rebord blanc. Depuis que les doublures traversent la tôle, le translucide n'est plus qu'un plafond.

Le seul chemin de lumière d'une alvéole à l'autre passe par la plaque blanche sous un mur noir (descendre une
doublure, traverser la plaque, remonter) : négligeable. Dans la tôle, entre deux doublures, il y a l'alu.

## Fichiers

| fichier | rôle |
|---|---|
| `vu_baffle_cadre_noir.stl` | le cadre, à imprimer en noir |
| `vu_baffle_peigne_blanc.stl`, `vu_baffle_peigne_diffuseur.stl` | les deux corps du peigne, **dans le même repère** |
| `vu_baffle.step` | assemblage coloré des trois corps, pour la CAO |
| `vu_baffle_coupe.png` | coupe verticale et horizontale (`render_coupe.py`) |
| `gen_vu_baffle.py` | la définition (CadQuery) ; régénère tout |

La géométrie (contour, alvéoles, fenêtres, pattes, vis) vient de `vu_baffles(PARAMS)` et les hauteurs de
`vu_baffle_stack(PARAMS)`, dans `../faceplate/main_module_faceplate/main_module_faceplate.py` : les mêmes
fonctions que lit le contrôle 3D et qui taillent les fenêtres de la tôle. Cotes réglables : `baffle_fit_clear`,
`baffle_win_clear`, `vu_win_r`, `baffle_comb_t`, `baffle_lining_t`, `baffle_ceiling_t`, `baffle_ceiling_chamfer`,
`baffle_clear`. Ne pas éditer les STL/STEP.

```sh
pip install cadquery            # une fois
python hardware/main_module/vu_baffle/gen_vu_baffle.py
python hardware/common/kicad/tools/check_faceplate_3d.py
```

## Impression

- **Cadre**, noir mat, une matière : à plat tel qu'exporté, les murs et les pattes montent à la verticale, sans
  support.
- **Peigne**, deux matières : importer `vu_baffle_peigne_blanc.stl` et `vu_baffle_peigne_diffuseur.stl`
  **ensemble**, en un objet à deux parties ; **plaque sur le plateau**, telle qu'exportée. Les doublures montent,
  puis le plafond translucide ponte au-dessus de chaque cavité (5,6 mm au plus). Buse 0,4 mm (la doublure est une
  ligne d'extrusion), **remplissage 100 %** pour le translucide, « ironing » sur le dessus des plafonds,
  purge suffisante entre blanc et translucide.
- Translucide : PETG naturel ou PLA translucide blanc.
- **Calé sur la Bambu de Clément** (2026-10-12 : buse 0,4, largeur de ligne 0,42, couches 0,24) : doublures de
  **0,42** (une ligne), plaque du peigne de **0,72** (3 couches), toit d'encoche à 1,2 (5 couches). Autre
  imprimante : ajuster `baffle_lining_t` et `baffle_comb_t` dans `main_module_faceplate.py` et régénérer.
- **Encoche de LED** (2026-10-09) : au pied de chaque doublure, les deux grands côtés sont ouverts sur 2,5 mm
  (LED 2,2 + 0,15 de jeu par côté) jusqu'à **1,2 mm** du PCB (LED 0,84 mm), puis la doublure ponte au-dessus,
  sur une seule ligne de 0,4 mm. 1,2 est un multiple de 0,2 : en couches de 0,2 le trancheur ne referme pas le
  toit à 1,0, et les 0,36 mm de marge couvrent l'affaissement de la première couche du pont (0,1 à 0,2 mm). Dans le
  trancheur : activer la détection des ponts sur les périmètres, vérifier à l'aperçu couche par couche que les
  72 encoches sont ouvertes.
- **Bout d'essai d'abord** : `gen_vu_baffle.py --test` écrit `vu_baffle_essai_*.stl`, les trois mêmes pièces
  coupées aux 3 premières rangées (6 cellules, 12 encoches). L'imprimer, le poser sur une vraie VU (la LED ne doit
  pas toucher le toit, le peigne doit reposer à plat sur le PCB), puis seulement imprimer les six.

## Montage

1. Enfiler le peigne dans le cadre par le dessous, jusqu'à ce que la plaque touche le cadre.
2. Poser l'ensemble sur le recto de la carte, cavités sur les LED, trous de la plaque sur MH1/MH2.
3. Visser par le **dessous** du PCB : **M2 × 8, tête cylindrique bombée (ISO 7045)**, à travers MH1/MH2 et la
   plaque, qui taraude son filet dans le trou pilote Ø1,7 de la patte du cadre. Serrer à la main. Aucune vis ne
   traverse la façade.
4. Poser la tôle : **chaque doublure s'engage dans sa fenêtre** (chanfrein de 0,2 mm sur le plafond, jeu de
   0,15 mm par côté ; le peigne flotte dans le cadre et se laisse centrer). Les murs noirs restent à 0,2 mm sous
   la tôle, les plafonds à fleur de la face avant.

## Cotes et pourquoi

| cote | valeur | raison |
|---|---|---|
| alvéole (cadre) | 7 × 3 mm (Moses), 3 × 7 (Master), pas 4 mm | les murs restent où le contrôle 3D les a validés contre les composants |
| jeu d'emboîtement | 0,3 mm doublures / murs | validé au premier essai d'impression |
| plaque du peigne | 0,6 mm, de 0 à 0,6 mm | relie les doublures ; le cadre repose dessus |
| murs noirs | de 0,6 à 9,8 mm | 0,2 mm sous la tôle |
| doublure blanche | 0,4 mm, 6,4 × 2,4 dehors, rayon 0,65, de 0,6 à 12,0 mm | une ligne d'extrusion ; traverse la tôle ; cavité 5,6 × 1,6 mm autour de pastilles LED de ±2,0 × ±0,48 |
| plafond translucide | 1,0 mm, taille de la doublure, chanfrein 0,2, de 12,0 à 13,0 mm | affleure la face avant (tôle de 3 mm, de 10 à 13 mm) |
| fenêtre de la tôle | 6,7 × 2,7, rayon 0,8 | doublure + 0,15 par côté ; 1,3 mm d'alu entre deux fenêtres |
| trou de patte | Ø1,7 pilote dans le cadre, Ø2,4 dans la plaque | vis M2 auto-taraudée par le dessous du PCB |

## Contrôle

`gen_vu_baffle.py` vérifie que le cadre et le peigne ne se touchent nulle part. `check_faceplate_3d.py` pose les
cartes sous la façade avec leurs vrais modèles 3D et exige : aucun composant dans le cadre ni dans le peigne
(seule la cavité de chaque alvéole est libre), et chaque fenêtre découpée exactement à la taille attendue.
`gen_vu_baffle.py` vérifie en plus que ni les doublures ni les plafonds ne touchent la tôle, coins arrondis
compris (contre-épreuve : des coins de fenêtre de rayon 1,3 font échouer). Contre-épreuve faite : une doublure de 1,2 mm fait échouer les 216 LED.

**À valider sur la première impression** : l'emboîtement du peigne dans le cadre (régler `baffle_fit_clear`),
l'engagement des doublures dans les fenêtres découpées (le jeu de 0,15 est serré pour une pièce imprimée :
`baffle_win_clear` agrandit les fenêtres), la ligne unique de la doublure, et la diffusion du plafond de 1 mm
(si la puce se devine encore, `baffle_ceiling_t` plus épais ; si c'est trop sombre, un translucide plus clair).

Le baffle de la maquette Fusion (`build_baffle_component`) reste la forme noire d'origine : il sert au rendu,
**pas** à la fabrication.
