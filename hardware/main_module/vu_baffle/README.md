# Baffles VU — trois matériaux, un segment net par LED

Les segments VU des Moses et de Master/Booth sont éclairés par des **WS2812B-2020** (2,2 × 2,0 mm, 0,84 mm de
haut, émission vers le haut), **10 mm sous la tôle**. Jusqu'au 5 octobre 2026 c'étaient des XL-3210, qui se sont
révélées à **vue latérale** (couchées, dôme dans le plan de la carte) : elles éclairaient les murs et leur dôme
mordait dans les doublures. Sans rien, la fenêtre montre la puce comme un point au fond d'un puits ; avec un
diffuseur sous la tôle, la moitié d'une fenêtre disparaît vue à 45° (l'épaisseur de la tôle fait tunnel).
Chaque alvéole a donc des murs noirs, une doublure blanche **qui traverse la tôle**, et un plafond translucide
posé sur la doublure, à fleur de la façade.

![coupe](vu_baffle_coupe.png)

| matériau | rôle |
|---|---|
| **noir** | contour, murs de 1 mm entre alvéoles, pattes et trous de vis. **Rien que des murs**, posés sur le PCB. Opaque : **aucune lumière ne passe d'une alvéole à l'autre** |
| **blanc** | une plaque posée sur les murs, juste sous la tôle, d'où **pendent** les doublures de 0,42 mm sur les quatre parois de chaque alvéole ; elles s'arrêtent **au-dessus de la LED** et **montent à travers la fenêtre de la tôle** : la lumière que le noir absorberait est renvoyée vers le haut, et le blanc remplace le tunnel d'alu |
| **translucide** | **plafond de 1 mm** au sommet de chaque doublure, de sa taille extérieure, **à fleur de la face avant** : le segment s'allume à la surface de la façade, lisible sous tous les angles, puce invisible |

**Un seul modèle, imprimé 6 fois** : 4 Moses (2 colonnes × 18, pattes à gauche) et Master/Booth (le même tourné
de 90°, pattes en haut). `vu_baffles()` vérifie à chaque exécution que les six emplacements sont la même pièce.

## Le peigne est à l'envers : rien ne touche la LED

Depuis le 15 octobre 2026 (remarque de Clément, qui imprime). Avant, la plaque blanche était posée sur le PCB et
les doublures montaient de là ; la LED (2,0 mm) étant plus large que la cavité (1,56 mm), chaque doublure était
évidée au pied, et la LED **touchait le plastique** (mauvais thermiquement) sous un toit d'encoche d'**une seule
ligne** à ponter, sur une pièce déjà très fine.

Maintenant les doublures sont des **tubes simples, sans encoche**, qui s'arrêtent à **2,0 mm du PCB**
(`baffle_lining_z0`) : **1,16 mm d'air** au-dessus de la LED, et 0,5 mm jusqu'aux murs noirs de chaque côté. Sous
le pied des doublures, l'alvéole est ouverte entre les murs noirs. L'ancien peigne est sauvegardé dans
`archive/peigne_par_dessous_2026-10-15/` (tag git `vu-baffle-peigne-dessous`).

## Les fenêtres de la tôle sont taillées sur les doublures

Depuis le 3 octobre 2026 (Leo), la tôle fait **3 mm** (aluminium anodisé, **fraisé** en production, découpé au
laser seulement pour les prototypes), et ses fenêtres VU sont l'extérieur des doublures plus **0,15 mm par côté**
(`baffle_win_clear`, calculé par `vu_window_size()`) : **6,7 × 2,7 mm** sur Moses, 2,7 × 6,7 sur Master/Booth,
en **rectangles à coins de rayon 0,8** (`vu_win_r` : une fraise Ø1,6 sur 3 mm). Doublures et plafonds ont les
mêmes coins moins le jeu (rayon 0,65 dehors, 0,23 dedans).

Pourquoi 0,15 mm et pas plus : le pas des LED est de 4 mm (fixé par le PCB), donc chaque dixième de jeu se prend
sur l'alu entre deux fenêtres. À 0,15 il reste **1,3 mm d'alu** entre deux segments (1,1 à 0,25). Le jeu peut
être serré parce que le peigne flotte de 0,3 mm dans le cadre : c'est la tôle qui centre les doublures en se
posant, aidée par le chanfrein de 0,2 mm du plafond.

## Deux pièces qui s'emboîtent en une fois

Conseil de l'imprimeur de Leo (2 octobre 2026) : imprimer séparément et assembler, avec du jeu.

| pièce | matériaux | contenu |
|---|---|---|
| **cadre** | noir | contour, murs, pattes (trous pilotes des vis) ; ouvert en haut et en bas ; coins extérieurs arrondis à 1,5 mm (`baffle_corner_r`) pour la main |
| **peigne** | blanc + translucide, une impression bi-matière | une **plaque blanche** de 0,72 mm au ras des doublures, perforée à chaque cavité, qui porte les **36 doublures** ; au sommet de chaque doublure, son **plafond translucide** |

Le peigne se pose **par le haut** dans le cadre : les doublures descendent dans les alvéoles, la plaque se pose
sur les murs intérieurs, et la tôle la tient en place (0,2 mm au-dessus, `baffle_clear`). Une seule manipulation, aucune
pièce volante, aucune vis dans le peigne. Jeu d'emboîtement **0,3 mm** entre l'extérieur des doublures et les
murs (`baffle_fit_clear`, 0,2 à 0,4 selon l'imprimante), validé au premier essai.

Historique : la première version avait un couvercle noir et des bouchons translucides qui traversaient seuls la
tôle ; la deuxième, des murs seuls et un bloc translucide sur un rebord blanc ; la troisième, le peigne posé sur
le PCB avec une encoche de LED au pied de chaque doublure.

Le seul chemin de lumière d'une alvéole à l'autre passe par la plaque blanche au-dessus d'un mur noir (1,6 mm de
blanc entre deux doublures, sous l'alu), loin de la LED : négligeable.

## Fichiers

| fichier | rôle |
|---|---|
| `vu_baffle.step` | **les trois pièces dans un seul fichier, en position d'impression** : le cadre, et à côté le peigne retourné (blanc et translucide calés l'un sur l'autre). Un composant nommé et coloré par matériau ; les 36 plafonds sont les 36 corps du composant `peigne_diffuseur`. S'ouvre d'un coup dans Fusion |
| `vu_baffle_essai.step` | la même chose pour le bout d'essai (3 rangées) |
| `vu_baffle_cadre_noir.stl`, `vu_baffle_peigne_blanc.stl`, `vu_baffle_peigne_diffuseur.stl` | les mêmes corps en STL, **en position d'impression**, peigne blanc et translucide dans le même repère |
| `vu_baffle_essai_*.stl` | le bout d'essai en STL |
| `vu_baffle_monte.step` | les trois corps **montés** (PCB à z = 0), pour la CAO |
| `vu_baffle_coupe.png` | coupe verticale et horizontale (`render_coupe.py`) |
| `gen_vu_baffle.py` | la définition (CadQuery) ; régénère tout |

La géométrie (contour, alvéoles, fenêtres, pattes, vis) vient de `vu_baffles(PARAMS)` et les hauteurs de
`vu_baffle_stack(PARAMS)`, dans `../faceplate/main_module_faceplate/main_module_faceplate.py` : les mêmes
fonctions que lit le contrôle 3D et qui taillent les fenêtres de la tôle. Cotes réglables : `baffle_fit_clear`,
`baffle_win_clear`, `vu_win_r`, `baffle_comb_t`, `baffle_lining_t`, `baffle_lining_z0`, `baffle_ceiling_t`,
`baffle_ceiling_chamfer`, `baffle_clear`. Ne pas éditer les STL/STEP.

```sh
pip install cadquery            # une fois
python hardware/main_module/vu_baffle/gen_vu_baffle.py --test
python hardware/common/kicad/tools/check_faceplate_3d.py
```

## Impression

- **Cadre**, noir mat, une matière : à plat tel qu'exporté, les murs et les pattes montent à la verticale, sans
  support.
- **Peigne**, deux matières, **à l'envers** tel qu'exporté : les **plafonds translucides sur le plateau** (la face
  avant sort lisse, sans « ironing », et le chanfrein de 0,2 mm fait office d'anti patte d'éléphant), puis les
  doublures montent, la plaque blanche ponte **1,6 mm** entre elles, et les doublures continuent jusqu'à leur pied.
  **Aucun support** : la plaque s'arrête au ras des doublures (pas de rebord sur le mur extérieur ni sur les pattes),
  sa première couche ne fait que des ponts de 1,6 mm d'un tube à l'autre. Buse 0,4 mm (la doublure est une ligne d'extrusion), **remplissage
  100 %** pour le translucide, purge suffisante entre translucide et blanc.
- Translucide : PETG naturel ou PLA translucide blanc.
- **Calé sur la Bambu de Clément** (2026-10-12 : buse 0,4, largeur de ligne 0,42, couches 0,24) : doublures de
  **0,42** (une ligne), plaque du peigne de **0,72** (3 couches). Autre imprimante : ajuster `baffle_lining_t` et
  `baffle_comb_t` dans `main_module_faceplate.py` et régénérer.
- **Variante en trois impressions séparées** (Leo, X2D, 11/11/2026) : cadre en PETG noir, peigne blanc seul
  en PLA, plafonds en PETG transparent, assemblés à la main (plafonds collés sur le bout des doublures). Le
  STL `peigne_blanc` sort **à l'endroit** : le pied des doublures sur le plateau, la plaque en haut (12/11/2026 ;
  retourné, la première couche de la plaque était trouée entre les doublures extérieures, et à l'endroit les tenons
  entrent dans les dernières couches, propres, des doublures). Chaque plafond porte un **tenon**
  qui entre de 1 mm dans sa doublure (face avant sur le plateau, tenon vers le haut). Réglages qui ont donné un peigne
  impeccable (projet `../3d_printed_parts/vu_meters_baffle_white_comb.3mf`) : **hauteur de couche 0,24**, **largeur de
  ligne 0,42** partout, 1 paroi, sans support ni bordure, et :
  - **générateur de parois Arachne**. En « Classique », les espaces étroits de la plaque entre les doublures
    extérieures restent vides ;
  - **largeur de ligne de la première couche à 0,42**. Le défaut Bambu (0,5) est plus large que la doublure
    (0,42), et le slicer abandonne toute la première couche (« première couche vide ») ;
  - **compensation de la patte d'éléphant à 0**. Le défaut (0,15) ronge 0,15 par côté et efface aussi les
    doublures au premier niveau ;
  - les tubes ne touchent le plateau que par des anneaux de 0,42 : plateau lavé à l'eau et au liquide
    vaisselle, puis 3DLAC, sinon le PLA n'accroche pas.

  Plafonds : jeu de **0,05** par côté (`baffle_plug_clear`), choisi sur des essais de 0,01 à 0,30 (13/11/2026) imprimés
  avec le profil PETG transparent « ice » (hauteur de couche 0,1, largeur de ligne 0,5, débit 1,01, 265 °C, sans
  ventilateur, remplissage 100 % aligné, 18 mm/s ; projet `../3d_printed_parts/vu_meters_diffusers_ice_bambu_petg.3mf`),
  dans le peigne imprimé à l'endroit. Avec le peigne retourné il fallait 0,2. Le jeu ne vaut qu'avec ce profil et ce sens ; **un point de
  colle** par plafond (cyano gel, peu : en excès elle voile le PETG transparent).
- **Ce qui a été essayé et abandonné** (Leo, X2D, 11-12/11/2026), pour ne pas le refaire :
  - **peigne blanc + plafonds co-imprimés** (`baffle_ceiling_lock = True`, perles blanches et tête de tenon
    transparente, imprimés sans jeu) : **un** peigne tient parfaitement, mais **six** sur un plateau échouent. Les
    36 plafonds sont de minuscules îlots de PETG sur le plateau, qui se décollent dès qu'il ne reste plus que du
    PLA à imprimer, même avec une bordure et du 3DLAC. Retourné (tubes sur le plateau), le PETG se pose sur du PLA
    auquel il n'accroche pas et part en spaghettis. L'option reste dans le générateur, pour un peigne à la fois ;
  - **tenons à nervures écrasables, sans colle** (jeu 0,15, nervures dépassant de 0,05 à 0,15 dans la paroi) :
    aucun n'entre. Le tenon plein à 0,1 frotte déjà : l'impression ferme le jeu d'environ 0,1 par côté.
- **Bout d'essai d'abord** : `gen_vu_baffle.py --test` écrit `vu_baffle_essai.step` et `vu_baffle_essai_*.stl`, les
  mêmes pièces coupées aux 3 premières rangées (6 cellules). L'imprimer, le poser sur une vraie VU (le peigne doit
  reposer à plat sur les murs, les doublures ne doivent pas toucher les LED), puis seulement imprimer les six.

## Montage

1. Poser le cadre sur le recto de la carte, alvéoles sur les LED.
2. Visser par le **dessous** du PCB : **M2 × 8, tête cylindrique bombée (ISO 7045)**, à travers MH1/MH2, qui
   taraude son filet dans le trou pilote Ø2,2 (cote dessinée) de la patte du cadre. Serrer à la main. Aucune vis ne traverse la
   façade.
3. Poser le peigne dans le cadre **par le haut**, doublures dans les alvéoles, plaque sur les murs.
4. Poser la tôle : **chaque doublure s'engage dans sa fenêtre** (chanfrein de 0,2 mm sur le plafond, jeu de
   0,15 mm par côté ; le peigne flotte dans le cadre et se laisse centrer). La tôle retient le peigne, les
   plafonds sont à fleur de la face avant.

## Cotes et pourquoi

| cote | valeur | raison |
|---|---|---|
| alvéole (cadre) | 7 × 3 mm (Moses), 3 × 7 (Master), pas 4 mm | les murs restent où le contrôle 3D les a validés contre les composants |
| jeu d'emboîtement | 0,3 mm doublures / murs | validé au premier essai d'impression |
| murs noirs | de 0 à 9,08 mm | posés sur le PCB ; la plaque du peigne repose dessus |
| plaque du peigne | 0,72 mm, de 9,08 à 9,8 mm, au ras des doublures | relie les doublures, repose sur les murs intérieurs ; 0,2 mm sous la tôle (de 10 à 13 mm) ; sans rebord, donc sans porte-à-faux à l'envers |
| doublure blanche | 0,42 mm, 6,4 × 2,4 dehors, rayon 0,65, de 2,0 à 12,0 mm | une ligne d'extrusion ; s'arrête 1,16 mm au-dessus de la LED (0,84) ; traverse la tôle ; cavité 5,6 × 1,6 mm |
| plafond translucide | 1,0 mm, taille de la doublure, chanfrein 0,2, de 12,0 à 13,0 mm | affleure la face avant (tôle de 3 mm, de 10 à 13 mm) |
| tenon du plafond | 5,46 × 1,46 mm, 1,0 mm de haut (de 11,0 à 12,0), jeu 0,05 par côté dans la cavité | `baffle_plug_h`, `baffle_plug_clear` (11/11/2026, Leo) : imprimé à part, un plafond plat ne reposait que sur le bord de 0,42 de la doublure, tenu par la colle seule et centré par rien. Le tenon le centre et donne une paroi à la colle. Plein : au centre la lumière traverse 2 mm de translucide, plus diffus, un peu plus sombre |
| fenêtre de la tôle | 6,7 × 2,7, rayon 0,8 | doublure + 0,15 par côté ; 1,3 mm d'alu entre deux fenêtres |
| trou de patte | Ø2,2 dessiné dans le cadre | vis M2 auto-taraudée par le dessous du PCB ; choisi sur le bloc d'essai `gen_test_trous.py` (11/11/2026) : un petit trou vertical sort plus étroit qu'en CAO, et 1,7 dessiné ne laissait pas démarrer la vis. À refaire si l'imprimante ou la matière change |

## Contrôle

`gen_vu_baffle.py` vérifie que le cadre et le peigne ne se chevauchent nulle part, que le pied des doublures est
au moins 0,5 mm au-dessus de la LED, et que ni les doublures ni les plafonds ne touchent la tôle, coins arrondis
compris (contre-épreuve : des coins de fenêtre de rayon 1,3 font échouer). `check_faceplate_3d.py` pose les
cartes sous la façade avec leurs vrais modèles 3D et exige : aucun composant dans le cadre ni dans le peigne
(libres : l'alvéole entière sous le pied des doublures, puis la cavité de chaque doublure), et chaque fenêtre
découpée exactement à la taille attendue. Contre-épreuve : des doublures descendues à 0,5 mm mettent les 216 LED
dans la matière.

**À valider sur la première impression** : les ponts de la plaque imprimée à l'envers, l'emboîtement du
peigne dans le cadre (régler `baffle_fit_clear`), l'engagement des doublures dans les fenêtres découpées (le jeu
de 0,15 est serré pour une pièce imprimée : `baffle_win_clear` agrandit les fenêtres), le jeu vertical de 0,2 mm
sous la tôle (`baffle_clear` à réduire si le peigne cliquette), et la diffusion du plafond de 1 mm (si la puce se
devine encore, `baffle_ceiling_t` plus épais ; si c'est trop sombre, un translucide plus clair).

Le baffle de la maquette Fusion (`build_baffle_component`) reste la forme noire d'origine : il sert au rendu,
**pas** à la fabrication.
