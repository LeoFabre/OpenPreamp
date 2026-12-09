# Moses — EQ bell paramétrique par bande (design)

**Date** : 2026-07-14
**Statut** : spec validée, prêt pour plan d'implémentation
**Scope** : moteur natif + bridge + webapp + façade physique (les 4 couches)

---

## 1. Intention

Ajouter un **EQ bell (peaking) paramétrique sur chacune des 4 bandes de Moses**, inséré
**après la compression de la bande** et **avant le mix** des bandes. Trois contrôles par
bande : **freq / gain / Q**.

Objectif : sculpter le timbre de chaque bande après l'avoir compressée, sans passer par
l'EQ 13 bandes global (qui agit sur la somme).

## 2. Le déclencheur : la grille à moitié vide

Le point de départ était un problème de place sur la façade. Il s'est dissous en
regardant le code existant.

Les 4 pots de compression de chaque bande Moses forment un **zigzag sur 2 colonnes ×
4 niveaux, avec un seul pot par niveau** — la moitié de la grille est vide. C'est vrai
**dans les deux couches** :

- Façade (`main_module_faceplate.py`, `moses_bands()`) : `release` (col. droite),
  `attack` (col. gauche), `ratio` (col. droite), `threshold` (col. gauche).
- Webapp (`MosesControls.tsx`, `MosesBandControls`) : grille CSS 2 colonnes —
  Release `c2r1`, Attack `c1r2`, Ratio `c2r3`, Threshold `c1r4`.

**4 emplacements de pots sont donc déjà disponibles par bande, à coût géométrique nul.**
Il en faut 3 (freq/gain/Q). **Le 4ᵉ reste volontairement vide** (cf. §6.1) : le knob de
sortie de la bande garde sa rangée basse et son cap doré.

### Conséquence : rien d'autre n'est sacrifié

Les alternatives envisagées puis écartées :

- *Rangée d'EQ sous Moses* : ne tient pas. La zone sous Moses fait x 204→440 (236 mm) ;
  4 clusters EQ alignés sous leurs bandes ne laissent que ~14 mm de jour, alors que le
  cluster master/booth compact en réclame ~60. À droite l'ouverture du boîtier s'arrête
  à x=440 (bande 4 finit à 437 → 3 mm) ; à gauche le corridor Returns↔EQ fait ~17 mm.
  **Out of bounds des deux côtés.**
- *Deux rangées en bas* : exigerait de monter Moses de ~8 mm **et** de raccourcir la VU
  Moses 18→16 LED (perte de la congruence baffle + 2 segments de résolution) pour un
  résultat inférieur.

Le layout **master/booth n'est pas touché** par ce chantier. La refonte du metering
master/booth (VU 5 LED compact + 2 LED RGB limit/soft-clip) reste **souhaitable pour ses
mérites propres** mais devient un chantier **indépendant** — plus un prérequis de place.
Les invariants de `PLACEMENT_CONSTRAINTS.md` §4 (2 PCB réutilisables) et §5 (baffle STL
unique) **sont préservés**.

---

## 3. Couche DSP — `native-preamp/dsp/`

### 3.1 Réutilisation : `eq13::BiquadPeakEQ`

`native-preamp/dsp/Eq13Biquad.hpp` contient déjà exactement ce qu'il faut :
`setCoeffs(fc, Q, gainDb, fs)` — un peaking EQ RBJ standard. **Aucun DSP nouveau à écrire.**

### 3.2 BUG À CORRIGER (bloquant)

`BiquadPeakEQ::setCoeffs` a un dirty-check incomplet :

```cpp
if (gainDb == lastGainDb && fc == lastFc) return;   // Q absent !
```

Pour l'EQ 13 bandes le Q est **constant** → jamais vu. Ici le Q devient un **param live** :
**tourner le knob Q n'aurait aucun effet, silencieusement.**

**Fix** : ajouter `lastQ` au dirty-check et à l'état.

> Vérifier que le fix ne change pas le comportement de l'EQ 13 bandes (il ne doit pas :
> le Q y est fixe, donc la condition supplémentaire est toujours vraie).

### 3.3 Insertion dans `MultibandCompressor::process()`

`process()` est en 4 étapes : (1) split, (2) enveloppe + compression SIMD/SoA,
(3) mix avec masque kill/listen, (4) mesure des peaks.

Le bell s'insère **entre (2) et (3)**, sur `bandBuf_[b][s][c]` — post-compression,
pré-kill/listen. Le chemin SIMD/SoA de la compression **n'est pas touché**.

- **8 instances** : 4 bandes × 2 canaux (`kNumBands` × `kMaxChannels`), scalaires.
- Coût : ~40 flops/sample. Négligeable devant l'existant.
- **Skip de bande neutre** : `gain == 0 dB` rend le peaking mathématiquement transparent
  (A = 1 → coefs b = a). La décision est **loop-invariante** → la hisser hors de la boucle
  par sample, comme le fait déjà `bandEnable[]` à l'étape (3). Une bande sans EQ coûte zéro.
- **Pas de param bypass** : le gain à 0 dB *est* le bypass.

### 3.4 Chemin de contrôle

Nouveaux setters sur `MultibandCompressor` :

```cpp
void setBandEqFreqNorm(int b, float norm) noexcept;  // 0..1, stocké
void setBandEqGainDb  (int b, float db)   noexcept;
void setBandEqQ       (int b, float q)    noexcept;
```

Ils recalculent les coefficients (`pow`/`sin`/`cos`) sur le **chemin param**, jamais par
sample. C'est le **pattern existant** : `EnvelopeFollower::setAttackTimeMs()` appelle déjà
`exp()` au même endroit. Cohérent, pas de régression RT.

### 3.5 Bornes de fréquence asservies aux bandes

**La freq du bell est bornée par la bande elle-même**, pas par un range global.

Motif : sur une **façade physique**, un knob dont la course utile représente 5 % du
débattement est un knob raté. Le bell de la bande sub doit balayer 20–75 Hz, pas
20 Hz–20 kHz. Les crossovers sont un **réglage de setup**, pas un contrôle de jeu live —
il est donc acceptable que les bornes en dépendent.

| Bande | `lo` | `hi` | Domaine par défaut |
|---|---|---|---|
| 0 (sub bass) | `20 Hz` (plancher) | `xoB` | 20 – 75 Hz |
| 1 (bass) | `xoB` | `xoA` | 75 – 250 Hz |
| 2 (mediums) | `xoA` | `xoC` | 250 – 5 000 Hz |
| 3 (highs) | `xoC` | `20 kHz` (plafond) | 5 k – 20 kHz |

Mapping log dans la bande : **`hz = lo · (hi/lo)^norm`**.

**Conséquences (toutes voulues) :**

1. **La freq est stockée en `norm`, pas en Hz** — `eqFreqNorm_[b]`. Sans ça, un
   déplacement de crossover ne peut pas re-dériver le bell.
2. **`setCrossoverA/B/C()` re-dérive les coefficients des bandes affectées.** Nouveau
   couplage, contenu. Comportement obtenu : **le bell suit sa bande** — élargir les
   mediums garde le bell au milieu, proportionnellement. C'est le comportement sain.
3. **Défauts par bande supprimés.** `norm = 0.5` = **centre géométrique de la bande**,
   quelle qu'elle soit. Un seul défaut pour les quatre, et il reste juste quand un
   crossover bouge. (Défauts actuels : 38,7 / 137 / 1118 / 10 000 Hz.)

**Garde-fou bande dégénérée** : le range des crossovers est 20..15000 Hz, donc `xoB` peut
descendre à 20 → bande 0 = `[20, 20]` → `log(hi/lo)` explose. Clamp obligatoire :

```cpp
hi = std::max(hi, lo * 1.01f);
```

Les bandes 1–2 sont déjà protégées par le clamp anti-overlap existant
(`B·1.25 ≤ A`, `A·1.25 ≤ C`) ; la bande 3 l'est par le plafond 20 kHz (`xoC` max 15 k).

### 3.6 Ranges des trois params

| Param | Domaine | Loi | Défaut (norm) |
|---|---|---|---|
| `EQ Freq` | `lo`..`hi` de la bande (§3.5) | log | **0.5** (centre géométrique) |
| `EQ Gain` | −12 … +12 dB | linéaire | **0.5** (0 dB — aligné sur MasterEq) |
| `EQ Q` | 0,3 … 10 | log | **0.244** (≈ 0,707) |

### 3.7 Metering — changement de comportement assumé

`levelOut_[b][c]` (étape 4) est mesuré sur `bandBuf_`, donc il devient **post-EQ**.

C'est **correct et voulu** : le VU de bande lit ce qui **sort réellement** de la bande.
Slot shm 0, `values[0..3]` (peak post-comp par bande) — la sémantique passe de
« post-comp » à « post-comp + post-EQ ». Les `values[4..7]` (gain reduction) sont
inchangées (mesurées dans le gain computer, en amont du bell).

À refléter dans le commentaire du contrat `MeterShm.hpp` et dans `CLAUDE.md`
(section « Meters »).

### 3.8 Lissage des coefficients — explicitement PAS fait

Un sweep rapide du knob freq **zippera** (saut de coefficients, pas de crossfade).

**Décision : on ne lisse pas.** Motifs :
- L'EQ 13 bandes (`eq13::BiquadPeakEQ`, même classe) a **déjà exactement** ce
  comportement, en production, sans plainte.
- Le bell est un outil de **sculpture** (on le règle), pas un knob de **performance**
  (on ne le balaye pas en live).
- Une incohérence de comportement entre les deux EQ du produit serait pire que le zipper.

Si ça devient un problème à l'usage, c'est un chantier séparé — et il devra alors traiter
**les deux** EQ, pas seulement celui-ci.

---

## 4. Couche params — `native-preamp/Params.h`

**12 nouveaux `ParamId`**, appendés **après `MOSES_BYPASS`** (dernier avant `_COUNT`).

Le fichier le dit explicitement pour `MOSES_BYPASS` : *« Appended at the end so every
existing ordinal (and the bridge u16 reverse-map) holds »*. Même règle ici : **aucun
ordinal existant ne bouge**, le reverse-map u16 du bridge reste valide.

```
MOSES_BAND1_EQ_FREQ .. MOSES_BAND4_EQ_FREQ   (4)
MOSES_BAND1_EQ_GAIN .. MOSES_BAND4_EQ_GAIN   (4)
MOSES_BAND1_EQ_Q    .. MOSES_BAND4_EQ_Q      (4)
```

- `InputCore.h` : ajouter les `case` de **défaut** (freq 0.5 / gain 0.5 / Q 0.244) et les
  `case` d'**application** (→ `moses_.setBandEqFreqNorm/GainDb/Q`).
- `param_conv` : ajouter `toMosesEqGainDb` (lerp −12..+12) et `toMosesEqQ` (log 0,3..10).
  **Pas** de `toMosesEqFreqHz` — la conversion dépend des crossovers, elle vit dans
  `MultibandCompressor` (qui les possède), pas dans `param_conv` (sans état).

---

## 5. Couche bridge — `webapp/backend/src/graph_model.rs`

- Moses passe de **28 → 40 params**. Le test `moses_full_control_set` **assert 28 en dur**
  (~ligne 1010) : à mettre à jour, message inclus.
- Noms d'affichage : **`Band N EQ Freq`** / **`Band N EQ Gain`** / **`Band N EQ Q`**
  (N = 1..4), cohérents avec `Band N Threshold` / `Band N Makeup` existants.
- **`EQ Freq` est exposé en 0..1 brut** (pas de dénormalisation côté bridge) : la loi
  dépend des crossovers courants, or `graph_model.rs` n'a que des ranges **statiques**.
  `EQ Gain` et `EQ Q` ont des lois statiques normales.

Ce n'est **pas** de la dette : `graph_model.rs` **duplique déjà** toutes les lois de
`Params.h` — c'est l'architecture existante. On déplace juste une de ces duplications
d'un cran, vers le client qui possède les crossovers.

---

## 6. Couche webapp — `MosesControls.tsx`

### 6.1 Remplir la grille

**Colonne gauche = compression. Colonne droite = EQ.**

| | Colonne 1 (gauche) | Colonne 2 (droite) |
|---|---|---|
| **r1** | Release | EQ Freq |
| **r2** | Attack | EQ Gain |
| **r3** | Ratio | EQ Q |
| **r4** | Threshold | *(vide)* |

Release et Ratio **migrent** de la colonne droite vers la gauche (changement de
`col-start`). La colonne droite jouxte le `BandLevelMeter` — l'EQ est donc adjacent au
mètre qu'il influence.

Le **4ᵉ slot de la colonne droite reste vide** : le knob de sortie garde sa rangée basse
et son cap doré. Y remonter le makeup mettrait un « gain » d'EQ et un « gain » de sortie
côte à côte, et casserait la lecture visuelle du knob de sortie.

Rangée du bas (inchangée) : knob de sortie **`Level`** (medium, doré) + **Kill switch**.

### 6.2 Libellé Hz calculé côté client

Le knob `EQ Freq` reçoit du bridge une valeur **0..1**. La webapp calcule l'affichage Hz :

```ts
const hz = lo * Math.pow(hi / lo, norm);   // lo/hi dérivés des crossovers courants
```

Elle possède déjà les crossovers (`CrossoverGrid` les pilote). Réutiliser le même clamp
anti-bande-dégénérée que le moteur (`hi = max(hi, lo*1.01)`).

### 6.3 Collision de libellé « gain » — renommage en `Level`

Le makeup est affiché **`Gain`** dans la webapp et sérigraphié **`gain`** sur la façade.
Le bell introduit **aussi** un gain. Collision.

**→ Le knob de makeup est réétiqueté `Level`** (webapp) / `level` (sérigraphie façade).

`Level` plutôt que `Makeup` : l'étiquette décrit ce que le knob **fait pour l'utilisateur**
(le niveau de sortie de la bande) et non son mécanisme interne. « Makeup » est un terme de
compresseur ; ici le knob est simplement le fader de la bande.

**Le nom de param ne change pas** — il reste `Band N Makeup` côté moteur, `ParamId`
`MOSES_BANDn_MAKEUP`, et `graph_model.rs`. **Seule l'étiquette d'affichage change.**
Aucun param id, aucun ordinal, aucun mapping bridge n'est touché.

---

## 7. Couche façade — `main_module_faceplate.py`

### 7.1 Ce qui ne bouge pas

- **Horizontal : rien.** Les deux colonnes de pots sont déjà à `m_dx_left = -27.97` et
  `m_dx_right = -10.47` (17,5 mm d'entraxe, caps Ø13 → 4,5 mm de jour). `moses_band_pitch`,
  `moses_x0`, les colonnes VU (`vu_dx_a/b`), les baffles : **intacts**.
- `master_x` / `booth_x` / les 2 PCB master-booth : **intacts**.
- `vu_count = 18` : **intact** → congruence baffle STL préservée
  (`PLACEMENT_CONSTRAINTS.md` §5).

### 7.2 Ce qui change

**Pitch de rangée 18 → 20 mm**, cluster recentré sur le centre de la colonne VU
(invariant existant, `PLACEMENT_CONSTRAINTS.md` §3).

Remplacer les 4 `y` codés en dur (`m_y_rel` / `m_y_atk` / `m_y_rat` / `m_y_thr`) par une
grille paramétrique : **`m_row_pitch` (20,0) + `m_rows_center`** (= centre de la colonne VU),
4 rangées dérivées. Plus de valeurs magiques à re-synchroniser à la main.

Rangées résultantes (avec `moses_y_shift` = 22,5) : **y = 132,1 / 112,1 / 92,1 / 72,1**.

| Contrôle | Colonne | Rangée |
|---|---|---|
| release | gauche (`m_dx_left`) | 132,1 |
| attack | gauche | 112,1 |
| ratio | gauche | 92,1 |
| threshold | gauche | 72,1 |
| eq freq | droite (`m_dx_right`) | 132,1 |
| eq gain | droite | 112,1 |
| eq q | droite | 92,1 |
| *(vide)* | droite | 72,1 |
| level + kill | rangée basse (inchangée) | 51,0 |

### 7.3 Marges vérifiées

| Contrainte | Valeur | Verdict |
|---|---|---|
| Cap du haut (release/eq freq) | 132,1 + 6,5 = **138,6** | |
| Plafond = bas des PCB EQ 13 bandes | 147,5 | **8,9 mm de marge** ✓ (était 9,4) |
| Cap du bas (threshold) | 72,1 − 6,5 = **65,6** | |
| Haut du cap makeup (Ø15) | 51,0 + 7,5 = 58,5 | **7,1 mm** pour le label ✓ |
| Jour vertical entre caps | 20 − 13 = **7 mm** | ✓ **mieux qu'avant** (5 mm) |
| Jour horizontal entre colonnes | 17,5 − 13 = **4,5 mm** | ✓ inchangé |
| Label « threshold » (~16 mm) vs « freq » (~7 mm) | ~6 mm de jour | ✓ |

Le pitch 20 mm **améliore** la respiration des labels par rapport au zigzag actuel (7 mm
de jour contre 5), tout en gardant 8,9 mm sous le plafond EQ.

### 7.4 Libellés (sérigraphie)

Colonne gauche : `release` / `attack` / `ratio` / `threshold`.
Colonne droite : `freq` / `gain` / `q`.
Rangée basse : **`level`** (réétiqueté, cf. §6.3 — le param reste `Band N Makeup`)
+ nom de bande sur le kill.

### 7.5 Zones PCB

`pcb_zones()` — la zone `Moses N` doit refléter la nouvelle étendue verticale des pots
(`all_ys` recalculé depuis la grille). Les lugs de baffle (`moses_baffle_lug_ys`) sont
indexés sur la **colonne VU**, pas sur les pots → **inchangés**.

---

## 8. Ordre d'implémentation

Séquentiel — la façade est le **miroir** de l'UI web ; graver l'acier avant que le param
existe produirait des knobs orphelins.

1. **DSP + params** : fix `lastQ` → `MultibandCompressor` (bell, bornes de bande,
   re-dérivation sur crossover, clamp) → `ParamId` + `InputCore` défauts/application.
2. **Bridge** : `graph_model.rs` (12 params, test 28→40).
3. **Webapp** : grille remplie, libellé Hz client-side, réétiquetage `Gain` → `Level`
   (étiquette seule — le param reste `Band N Makeup`).
4. **Façade** : grille paramétrique, pitch 20 mm, libellés, zones PCB.

Chaque étape est vérifiable indépendamment (1 : bench + écoute ; 2 : `cargo test` ;
3 : UI ; 4 : rebuild Fusion + contrôle des marges).

## 9. Documentation à mettre à jour

- `CLAUDE.md` — section « Meters » : `values[0..3]` devient post-comp **et post-EQ**.
- `hardware/main_module/faceplate/main_module_faceplate/PLACEMENT_CONSTRAINTS.md` — §3 :
  la grille des pots comp devient une grille 2×4 pleine (comp + EQ), pitch 20 mm ;
  noter que §4 et §5 sont **préservés**.
- `native-preamp/dsp/MeterShm.hpp` — commentaire du contrat de slot 0.
