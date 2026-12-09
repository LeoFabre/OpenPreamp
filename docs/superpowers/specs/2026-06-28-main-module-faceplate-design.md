# Main Module — faceplate physique (CAO Fusion 360)

**Date:** 2026-06-28
**Status:** design (brainstorming validé, spec en relecture)
**Area:** matériel — façade avant du *main module*. Livrable : script Python Fusion 360
(`adsk` API) générant un modèle **paramétrique** de la plaque + composants d'exemple.

## Objectif

Produire la faceplate avant du main module : **plaque de tôle acier 2 mm peinte en noir**,
portant **tous** les contrôles du main module en physique (miroir de l'UI webapp), avec un
double VU à LEDs par bande Moses. Connectique audio/alim **entièrement à l'arrière** — la
façade ne porte que des contrôles.

Le livrable est un **script Fusion 360** que l'utilisateur lance via *Utilities → Scripts
and Add-Ins*. Il crée la plaque percée/découpée et des composants d'exemple (caps, toggles,
lentilles VU) pour valider visuellement les espacements. **Tout est piloté par des User
Parameters** : changer un chiffre réagence toute la plaque.

## Dimensions générales (fixes)

- Faceplate : **480 (L) × 176 (H) × 2 (ép.) mm**.
- Boîtier : 440 × 176 mm. La faceplate déborde de **20 mm de chaque côté** (oreilles de
  fixation). Hauteur identique au boîtier → **pas de débord vertical** ; la fixation se fait
  uniquement par les oreilles latérales.
- Repère : origine **bas-gauche** (0,0), X→droite, Y→haut. Centre (240, 88).

## Inventaire des contrôles (depuis le code webapp `MainModule/`)

| Zone | Contenu | Perçages |
|------|---------|----------|
| 4 entrées A/B/C/D | Gain (medium) + EQ High/Mid/Low + send FX A + send FX B | 24 × Ø7 |
| Returns FX | FX B (Gain medium + Low cut + High cut) + FX A (idem) | 6 × Ø7 |
| Moses ×4 bandes (Sub/Bass/Med/High) | Attack + Release + Ratio + Threshold (small) + Makeup (medium) + Kill (toggle Ø12) + 2 VU (niveau + gain reduction) | 20 × Ø7, 4 × Ø12, 8 VU |
| EQ 13 bandes | 13 pots small | 13 × Ø7 |
| **Total** | | **63 × Ø7 + 4 × Ø12 + 8 VU (160 lucarnes)** |

Tous les perçages de potentiomètre sont **Ø7 mm** (bushing 6 mm), quelle que soit la taille
du bouton. La taille du cap (small/medium) ne joue que sur le visuel 3D + l'anneau de
sérigraphie, pas sur le trou.

## Agencement « Console » (miroir de l'UI webapp)

```
480 x 176 mm — tôle 2 mm. Oreilles x[0..20] et x[460..480]. Zone contrôles x[25..455].

┌─ear─┬──────────── GAUCHE (entrées + returns) ──────────┬──────── DROITE ────────────────┐
│ o   │  A    B    C    D    Ret                          │  EQ13 — 1 rangée (13 × Ø7)     │ ~y156
│     │  ◎    ◎    ◎    ◎    ◎   row0 Gain (medium)        │  o o o o o o o o o o o o o      │
│ o   │  o    o    o    o    o   row1                      ├────────────────────────────────┤
│     │  o    o    o    o    o   row2                      │ Moses  B1   B2   B3   B4        │
│     │  o    o    o    o    ◎   row3 (Ret = FX A Gain)     │ pots + toggle + 2 VU(20 lucarnes)│
│ o   │  o    o    o    o    o   row4                      │ ▮▮  ▮▮  ▮▮  ▮▮                  │
│     │  o    o    o    o    o   row5                      │                                 │
└─────┴──────────────────────────────────────────────────┴─────────────────────────────────┘
```

### Bloc GAUCHE — entrées + returns (5 colonnes × 6 rangées = 30 pots)

- 5 colonnes : A, B, C, D, Returns. **Entraxe colonnes 25 mm**, 1ʳᵉ colonne centrée x=38
  → centres x = 38, 63, 88, 113, 138.
- 6 rangées. **Entraxe rangées 24 mm**, rangée 0 (haut) y=156 → y = 156, 132, 108, 84, 60, 36.
- Mapping (aligné rang-pour-rang sur l'UI) :
  - Entrées A–D : row0 Gain (medium), row1 EQ High, row2 EQ Mid, row3 EQ Low, row4 FX A send,
    row5 FX B send.
  - Returns : row0 FX B Gain (medium), row1 FX B Low cut, row2 FX B High cut, row3 FX A Gain
    (medium), row4 FX A Low cut, row5 FX A High cut.
- Caps **medium** sur les 5 Gain de row0 + le FX A Gain (row3, col Returns) → 6 medium ;
  les 24 autres en **small**.

### Bloc DROITE-HAUT — EQ 13 bandes (1 rangée)

- 13 pots small alignés sur une rangée, y=156 (même hauteur que la rangée 0 gauche).
- Zone droite x[165..455] (≈290 mm). **Entraxe EQ ≈ 22,5 mm**, 1ᵉʳ centré x=176 → 13ᵉ à
  x=446. Tient sans zig-zag. *(Repli paramétrable : si l'entraxe doit descendre sous ~20 mm,
  option zig-zag — un bouton sur deux remonté — désactivée par défaut.)*

### Bloc DROITE-BAS — Moses 4 bandes

- 4 bandes réparties sur x[165..455]. **Entraxe bandes ≈ 72,5 mm** → centres x ≈ 201, 274,
  346, 419. Région verticale y≈[12..140].
- Disposition **par bande** (local, relatif au centre xc de la bande) :
  - Pots (2 colonnes, entraxe ~20 mm, à gauche de la bande) :
    - Release (small) : (xc−10, 130)
    - Attack (small) : (xc−30, 112)
    - Ratio (small) : (xc−10, 94)
    - Threshold (small) : (xc−30, 76)
    - Makeup (medium) : (xc−30, 40)
    - Kill (toggle Ø12) : (xc−10, 40)
  - 2 VU (à droite de la bande), colonnes x = xc+14 (niveau) et xc+26 (gain reduction) :
    chacun **20 lucarnes** rectangulaires, lucarne **6 × 2 mm**, **pas 4 mm**, bas à y≈28
    → haut à y≈104 (hauteur totale ~80 mm).

> **Zone serrée (assumée)** : avec band_pitch 72,5 mm, les anneaux de cap medium (Ø22) des
> Makeup peuvent mordre de ~2–5 mm sur la bande voisine. Les **perçages** (Ø7) restent
> dégagés ; seul le visuel/sérigraphie est concerné. C'est le paramètre le plus probable à
> ajuster (élargir band_pitch en réduisant l'entraxe gauche, ou réduire la largeur VU).

## Oreilles de fixation

- 2 oreilles latérales (débord 20 mm). **3 trous M4 par côté** (Ø perçage 4,5 mm) :
  x = 10 (gauche) / 470 (droite) ; y = 28, 88, 148. Positions et nombre paramétrables.

## Gravure / sérigraphie

- Labels en **texte sketch** (police paramétrable, hauteur ~3 mm) : libellé sous chaque pot
  (Gain, High, Mid, Low, FX A, FX B, Attack…, Threshold, Makeup, Kill, bandes EQ, Sub/Bass/
  Med/High), titres de zones. Fournis comme esquisses (gravure laser ou sérigraphie) — non
  extrudés par défaut, option `engrave_depth` pour graver.

## Composants d'exemple (caps réalistes)

Composants séparés dans l'assemblage (désactivables via un paramètre `build_mockups`) :
- **Caps boutons** : jupe cylindrique + chanfrein + trait repère, posés sur chaque perçage
  de pot. ⚠️ *Périmé* : les « small Ø16 / medium Ø22 » à trou D de cette version de juin
  ne sont plus les valeurs retenues. La référence de placement (Ø13 / Ø15 / Ø18 / Ø10), les
  boutons réellement achetés le 24 octobre 2026 (EQ Ø9,5 à trou en D, petits Ø12,5 et niveaux /
  master Ø14 à vis), leur fixation sur l'axe Ø6 à méplat et les jeux entre boutons sont dans
  `hardware/main_module/faceplate/main_module_faceplate/PLACEMENT_CONSTRAINTS.md` §9,
  la seule source à jour.
- **Toggles** : corps + levier incliné, sur chaque trou Ø12.
- **VU** : lentille/diffuseur derrière les lucarnes (bloc translucide), optionnellement par
  bande.

## User Parameters exposés (Fusion)

`plate_w`, `plate_h`, `plate_t`, `ear_w`, `margin`, `col_pitch`, `row_pitch`, `eq_pitch`,
`moses_band_pitch`, `pot_hole_d`, `cap_small_d`, `cap_medium_d`, `cap_h`, `toggle_hole_d`,
`vu_led_w`, `vu_led_h`, `vu_led_pitch`, `vu_count` (=20), `mount_hole_d`, `engrave_depth`,
`build_mockups`. Chaque coordonnée du script dérive de ces paramètres.

## Architecture du script

1. Crée/maj les User Parameters.
2. Composant racine `Faceplate` : esquisse contour 480×176 → extrude 2 mm (corps `plate`).
3. Esquisse de perçage sur la face avant : place tous les cercles Ø7 (gauche + EQ + Moses),
   Ø12 (toggles), Ø4,5 (fixation), et les rectangles VU (160) — coordonnées calculées par
   les fonctions de layout (`left_block()`, `eq_row()`, `moses_bands()`, `mounting()`).
4. Cut-extrude traversant de tous les profils.
5. Si `build_mockups` : composants `Caps`, `Toggles`, `VU` placés aux mêmes coordonnées.
6. Esquisses de texte (labels) ; gravure si `engrave_depth>0`.

Le code est organisé en fonctions de layout pures retournant des listes de
`(x, y, type, taille)`, de sorte que la géométrie et le placement soient testables/lisibles
indépendamment de l'API Fusion.

## Vérification

- Le script s'exécute dans Fusion 360 sans erreur et produit la plaque + (si activé) les
  maquettes.
- Décompte des perçages : 63 Ø7 + 4 Ø12 + 6 fixation + 160 lucarnes VU.
- Aucun chevauchement de **trous** (les anneaux de cap medium en zone Moses peuvent se
  toucher — documenté, ajustable par paramètre).
- Modifier `col_pitch`/`eq_pitch`/`moses_band_pitch` réagence proprement sans casser le modèle.

## Hors périmètre

- Panneau arrière, connectique, électronique, PCB des VU.
- Pliage/flasques (plaque plate uniquement).
- Façade des autres modules (sampler, echo, grain, reverb, siren, subroar, bigknob).
