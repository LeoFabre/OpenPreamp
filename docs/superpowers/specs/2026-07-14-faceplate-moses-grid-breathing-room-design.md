# Faceplate — aérer la grille Moses (pitch 20 → 25)

> **ABANDONNÉ le 2026-07-14 — implémenté puis annulé (revert).**
> L'EQ bell paramétrique passe **web-only** : plus de pots freq/gain/Q sur la façade, donc plus rien
> à aérer. La grille Moses revient au zigzag 4 pots (pitch 18), et les deux invariants que ce design
> sacrifiait — **§4** (PCB Master/Booth réutilisable ×2) et **§5** (STL de baffle unique) — sont
> **récupérés**.
>
> Le document reste ici pour ce qu'il chiffre : **le prix exact de l'EQ physique**, soit 10,5 mm de
> hauteur payés par §4 (4,5 mm, créneau IDC) + §5 (6 mm, pattes de vis). Si l'EQ devait remonter sur
> la tôle, c'est ce prix-là qu'il faudra ré-accepter — l'analyse ci-dessous tient toujours.

*Design validé le 2026-07-14.*

## Problème

L'ajout de l'EQ bell paramétrique (freq / gain / q) a rempli la moitié inutilisée de la grille
Moses : chaque bande porte désormais **7 pots** (4 compression + 3 EQ) là où elle en portait 4.
Le remplissage était gratuit horizontalement (cf. `2026-07-14-moses-per-band-parametric-eq-design.md`),
mais **verticalement la zone est devenue dense** : à `m_row_pitch = 20` et cap Ø13, il ne reste que
**7 mm de jour** entre deux caps consécutifs d'une colonne, labels 3 mm compris.

On veut écarter les rangées. Il faut donc trouver de la hauteur.

## Où est la hauteur (état des lieux mesuré)

Le cluster Moses est pris en étau :

| Frontière | y | Nature |
|---|---|---|
| Bas des PCB EQ | 147,50 | **Plafond dur** — l'EQ ne peut pas remonter (pli à 164) |
| Haut zone Moses (cap compression le plus haut) | 138,61 | → garde de **8,89 mm** |
| Bas zone Moses (cap du knob `level`) | 43,50 | |
| Haut des boards Master/Booth | 40,50 | → garde de **3,00 mm** |
| Bas des boards Master/Booth | 12,50 | **Plancher dur** — pli du boîtier à 12,00 |

Le haut des boards Master/Booth (40,50) est fait de **deux couches empilées au-dessus de la barre
de VU**, et ce sont elles la vraie réserve :

- **pattes de vis du baffle** : **+6,00 mm** (`baffle_lug` 6, posé sur le bord haut) — c'est la
  couche dominante ; sans elle le board s'arrêterait à la barre de VU (+8,00 au-dessus du knob) ;
- **créneau IDC à plat** (`strip_idc_reserve`) : **+4,50 mm**.

Le bas, lui, ne bouge pas : la barre de gain-reduction descend déjà à 13,50 et le pli est à 12,00.
**La seule marge est de retirer ces deux couches du dessus.**

### Pourquoi les pattes sont en haut, et pourquoi c'est bloquant

`PLACEMENT_CONSTRAINTS.md` §1 : les pattes ont été basculées sur le bord **haut** précisément pour
dégager le pli du bas. Elles ne peuvent pas redescendre.

§5 : **un seul STL de baffle** sert partout — le baffle Moses est le baffle Master **tourné à 90°**,
avec les pattes sur un **long côté**. Pour une barre horizontale (Master/Booth), le long côté est le
bord haut ; pour une colonne verticale (Moses), c'est le côté — d'où le coût vertical côté Master
seulement. Donner des pattes en bout au baffle Master **casse cette congruence**.

### Pourquoi l'IDC ne peut pas se déporter aujourd'hui

§4 : Master et Booth sont **deux exemplaires du même PCB 96 × 28**, posés **bord à bord** (master
235,14→331,14, booth 334,14→430,14, couture de 3 mm). Il n'existe **aucune place latérale** pour un
header : le bout gauche du board Booth touche le bord droit du board Master.

## Décisions

Les deux verrous sont **indépendants**, et chacun se lève en abandonnant un invariant :

| Verrou | Levée | Invariant retiré | Gain |
|---|---|---|---|
| Pattes de vis en haut | Baffle Master/Booth dédié, **pattes sur les petits côtés** (en X) | **§5** (STL de baffle unique) | 6,00 mm |
| Créneau IDC | **PCB unique** en bas → header aux extrémités extérieures | **§4** (PCB réutilisable ×2) | 4,50 mm |

→ **Haut des boards : 40,50 → 30,00 mm.** 10,50 mm libérés sous Moses.

Les deux invariants sont **retirés en connaissance de cause** (arbitrage validé) : l'ergonomie prime
sur la réutilisabilité. On passe de 1 à **2 STL de baffle** : celui de Moses (**inchangé**, pattes
latérales) et le nouveau Master/Booth (pattes en bout, **imprimé deux fois**).

## Le bandeau Master/Booth

### PCB unique

Master VU et Booth VU fusionnent en **un seul board** (~x 227 → 432, y 12,50 → 30,00). La symétrie
autour du knob master et l'espacement uniforme de la séquence (VU · knob master · VU · knob booth ·
LED) sont **conservés** — seul le découpage en deux cartes disparaît.

`strip_idc_reserve` → **0**. Les headers IDC (sortie matrice LED → PCB mère) passent aux **extrémités
extérieures** du board : 41 mm de libre à gauche (le voisin le plus proche, Returns FX B, s'arrête à
x = 186) et ~28 mm à droite avant l'oreille de fixation. Largement suffisant pour un 2×7 (~18 × 5 mm).

### Baffle Master/Booth (nouveau STL)

Barre horizontale 2 × 18 cellules, **pattes de vis sur les petits côtés**, à **y = 21,5** (à
mi-hauteur entre la barre `gr` à 17 et la barre `level` à 26) :

- **patte extérieure** : au-delà de la cellule la plus éloignée du knob — place à revendre ;
- **patte intérieure** : dans le créneau entre la dernière cellule et le cap du knob.

**Le créneau intérieur est le point critique.** Il ne vaut pas `master_vu_gap` mais
`master_vu_gap − 1,5` (une fois retirés la demi-largeur de LED, le jeu de cellule `baffle_cell_mx` et
le cadre `baffle_frame_t`) — soit **5,5 mm** aujourd'hui. Une patte de 6 mm n'y rentre pas.

→ **`master_vu_gap` : 7 → 9.** Le créneau passe à **7,5 mm** et la patte de 6 mm garde 0,75 mm de jeu
de chaque côté. C'est gratuit : `master_vu_gap` valait 7 **uniquement** pour élargir à 3 mm la couture
entre les deux boards (§4) — contrainte qui disparaît avec le PCB unique. `booth_x` suit
mécaniquement (`master_x + 2·inner + (n−1)·pitch` → 423,64).

Rétention : les vis du baffle tiennent le PCB contre la plaque, comme aujourd'hui — seule leur
position change (latérale au lieu de haute).

## La grille Moses

`m_row_pitch` ne déplace **que la colonne compression**, centrée sur le centre de la colonne VU
(`m_rows_center`). La colonne VU, le knob `level` et le Kill sont **indépendants du pitch**. Aérer la
grille demande donc **trois réglages coordonnés**, pas un seul :

| Paramètre | Avant | Après | Rôle |
|---|---|---|---|
| `m_row_pitch` | 20,0 | **25,0** | écarte les rangées (±1,5·Δ autour du centre VU) |
| `moses_y_shift` | 22,5 | **19,5** | descend le bloc de 3 mm (rend de la garde à l'EQ) |
| `m_makeup_y` / `m_toggle_y` | 28,5 | **21,0** | descend level/kill de 7,5 mm (suit la colonne comp) |

Sans le 3ᵉ réglage, la colonne compression en grandissant vers le bas écraserait le knob `level`.

### Résultat

- **Jour entre caps : 7 → 12 mm** (+71 %), labels 3 mm bien plus au large.
- Jeu diagonal entre colonnes en quinconce : 20,10 → **21,51 mm** (√(17,5² + 12,5²)).
- Cap compression le plus haut : 143,11 → **garde EQ 4,39 mm** (était 8,89).
- Bas zone Moses : 33,00 → **garde bandeau 3,00 mm** (inchangée).
- Gap sous le pot de compression le plus bas → knob `level` : **7,11 mm, préservé**.

Le pitch 25 consomme délibérément la moitié de la garde sous l'EQ (arbitrage validé). Le budget
théorique maximal est 25,4 ; **25 laisse 0,4 mm de réserve** pour un ajustement ultérieur.

## Hors périmètre

- **La webapp ne suit pas.** Son espacement (88 px, constant depuis le fix du 2026-07-14) convient et
  n'est pas contraint par l'acier. Le miroir façade/écran reste qualitatif, pas au pixel.
- **Pas d'édition manuelle du modèle Fusion.** Le script paramétrique reste la source de vérité ; la
  validation se fait sur **renders** (voir ci-dessous).
- `vu_count` / `master_vu_count` restent à **18**. La congruence §5 qui les liait n'existe plus, mais
  rien ne justifie de les changer.

## Vérification

1. **`test_layout.py`** (assertions, pas de pytest) — étendre avec :
   - haut des boards Master/Booth = 30,00 (plus aucune patte ni réserve IDC au-dessus) ;
   - bas des boards ≥ 12,00 (pli) ;
   - garde Moses ↔ PCB EQ ≥ 3 mm et garde Moses ↔ bandeau ≥ 3 mm ;
   - jour entre caps d'une colonne ≥ 10 mm ;
   - créneau de la patte intérieure du baffle ≥ patte + 0,5 mm de jeu de chaque côté ;
   - le board unique ne recouvre aucune zone voisine (Returns FX B à gauche, oreille à droite).
2. **Script de render commité** — aucun script du repo ne génère aujourd'hui
   `renders/faceplate_beauty.png` (les PNG versionnés ont été produits à la volée). On en écrit un,
   pour pouvoir itérer sur le layout **sans ouvrir Fusion**. C'est le support de validation visuelle.
3. **Œil humain sur le render** : densité de la zone Moses, lisibilité des labels, allure du bandeau.

## Risque connu

Les labels de sérigraphie sont à 10,5 mm au-dessus de leur pot. À pitch 20, les glyphes
(`pot_y+9 … pot_y+12`) passaient à **1,5 mm** du cap de la rangée du dessus (`pot_y+13,5`). Le pitch 25
porte ce dégagement à **6,5 mm** — le passage à 25 **résout** ce risque au lieu de l'aggraver.
