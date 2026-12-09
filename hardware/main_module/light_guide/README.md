# Light guide — témoin de statut

Remonte la lumière de la LED adressable WS2812B-2020 (vue de dessus, 0,84 mm de haut, sur le PCB ; une
XL-3210 à vue latérale jusqu'au 5 octobre 2026) jusqu'au trou
Ø3,0 de la façade, 10 mm plus haut. **Deux pièces, 7 exemplaires par main module** :

| carte | LED | exemplaires |
|---|---|---|
| `input_strip_rgb` | D1 | 4 (Input A–D) |
| `fx_returns_rgb` | D1 | 2 (FX A, FX B) |
| `vu_strip_rgb` | D37 | 1 (Booth seulement : la façade n'a pas de trou au-dessus de Master) |

![coupe](light_guide.png)

- **Le jonc** : barre **PMMA extrudé Ø2,0 mm** du commerce, coupée à **12,1 mm** (tôle de 3 mm, LED de 0,84 mm), extrémités
  planes (poncer légèrement le haut pour un point diffus). C'est le guide d'onde : un PMMA
  extrudé est bien meilleur qu'une impression claire, et ne jaunit pas.
- **Le support**, imprimé **noir** : un fourreau qui tient le jonc, un pont, un bossage sur
  LG1. Il empêche la lumière de fuir sous la tôle et de sortir en halo autour du jonc.

Pourquoi pas une pièce toute en résine claire : le pont et le bossage s'illuminent sous la
façade, un halo sort par le jeu autour du jonc, et la résine claire imprimée guide mal.

## Fichiers

| fichier | rôle |
|---|---|
| `light_guide_holder.stl` | **support à imprimer** (×7) |
| `light_guide_holder.step` | support, pour la CAO |
| `light_guide.step` | assemblage support + jonc (maquette MCAD) |
| `gen_light_guide.py` | la définition ; régénère les trois (`python gen_light_guide.py`, CadQuery) |

Ne pas éditer les STL/STEP à la main : modifier `gen_light_guide.py` et relancer.

## Achats

- 7 × jonc PMMA Ø2,0 coupé à 12,1 mm (une barre de 100 mm suffit).
- 7 × vis **M2 × 6, tête cylindrique bombée (ISO 7045), sans rondelle**.

## Impression du support

- **Résine noire (SLA/MSLA)** : le fourreau a une paroi de 0,375 mm et un alésage de 2,05 mm,
  il faut la précision de la résine. Post-polymériser.
- Orientation : fourreau vertical, bossage sur le plateau (pas de support dans les trous).
- Le pied du bossage doit porter à plat sur le PCB : ébavurer s'il a un bourrelet.

## Variante FDM (imprimante sans résine)

`python gen_light_guide.py --fdm` écrit `light_guide_holder_fdm.stl` (2026-10-12, pour une buse 0,4, ligne 0,42,
couches 0,24) : fourreau de **deux lignes de 0,42** autour d'un alésage dessiné à **Ø2,2**
(sur l'X2D, 12/11/2026, un fourreau d'une seule ligne ne prenait pas le jonc Ø2,0, ni à 2,2 ni à 2,4, alors que le trou de
vis de 2,2, dans du plein, le prend), donc Ø3,88 ; il déborde de ~0,5 mm au-dessus du bord des strips, sans rien toucher
(`check_faceplate_3d.py` lancé avec `LG_VARIANT=fdm` : conforme). Butée de 2 couches (0,48) : **jonc coupé à 11,9 mm**
au lieu de 12,1. À surveiller : une paroi fine de filament noir peut laisser passer un peu de lumière (noir mat
couvrant, ou feutre noir sur l'extérieur du fourreau) ; alésage à reprendre au foret de 2 mm si le jonc force. La
résine reste la référence pour la série.

En FDM, le **trou de vis du bossage est dessiné à Ø2,1** (et non 1,7) : un petit trou vertical sort plus étroit qu'en
CAO et la M2 ne démarrait pas à 1,7 ; à 2,2, la valeur des pattes du baffle VU (bloc d'essai `vu_baffle/gen_test_trous.py`),
le trou du bossage laissait du jeu (le jonc Ø2,0 y glissait), d'où 2,1 (12/11/2026).

En FDM toujours (12/11/2026) : le fourreau **descend jusqu'au PCB** par une jupe autour de la LED (logement 2,4 × 2,4,
ouverte côté LG1), il est posé sur le plateau comme le bossage et s'imprime **sans support** ; la butée du jonc n'est plus un
anneau percé de Ø1,6 (pont en rond, qui filait) mais **deux barrettes droites** d'un bord à l'autre du logement, avec une
fente de 1,2 × 2,4 entre elles pour la lumière.

## Montage

1. Enfoncer le jonc dans le fourreau par le haut **jusqu'en butée** : un rebord de 0,3 mm au
   fond du fourreau l'arrête, et la lumière entre par sa fenêtre Ø1,6. Le jonc dépasse alors
   de 0,5 mm en façade, sans réglage. Une goutte de colle cyano si l'ajustement est lâche.
2. Poser le support sur le recto : fourreau au-dessus de la LED, bossage sur le perçage LG1.
3. Visser **par le verso** à travers LG1 : la vis taraude son filet dans le trou pilote Ø1,7
   du bossage (4,4 mm de prise). Serrer à la main.
4. Aligner le jonc sur la LED avant de poser la façade : une fois la tôle en place, c'est
   le trou Ø3 qui le tient.

## Cotes et pourquoi

| cote | valeur | raison |
|---|---|---|
| jeu du jonc dans le trou Ø3,0 | **0,5 mm** radial | la tôle flotte de 0,25 mm sur les pots (Ø9,5 sur M9), la vis de 0,1 dans LG1 Ø2,2, plus la tolérance d'impression |
| fourreau | Ø2,8, de 1,8 à 9,5 mm | ne dépasse pas 1,4 mm côté bord de carte (les strips ont leur bord à 1,42 mm de la LED) ; s'arrête 0,5 mm sous la tôle |
| butée | 0,3 mm, fenêtre Ø1,6 | jonc à 0,5 mm au-dessus de la lentille, hauteur fixée par la pièce |
| bossage | Ø4,4 × 6 mm | = la réserve cuivre r 2,20 autour de LG1 |
| pont | 2,8 mm de large, de 3 à 6 mm de haut | passe au-dessus de la LED (1,5) et de C1 (0805, 1,33) |

La carte est la spécification : voir `../pcb/fx_returns_rgb/README.md` (section *Light guide*),
vérifiée par `check_strip_rgb.py`.

## Contrôle

```sh
python hardware/common/kicad/tools/check_faceplate_3d.py
```

Pose support et jonc sur les 7 LED, sous la façade, avec les vrais modèles 3D des cartes :
jonc centré dans son trou (0,5 mm de jeu), aucun composant dans la pièce.

**À valider sur le premier tirage** : l'emmanchement du jonc dans le fourreau et la tenue du
filet taraudé dans la résine.
