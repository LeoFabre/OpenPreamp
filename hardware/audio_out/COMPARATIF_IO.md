# Carte d'E/S audio — comparatif version THAT / version économique

**Date** : 2026-10-24 · **Statut** : comparatif pour décider, rien n'est dessiné.
Complète `NOTES.md` (exploration du 19 septembre), qui reste la référence sur le Gem Multi lui-même.

## Ce qui ne change pas d'une version à l'autre

- **8 entrées + 8 sorties** sur les voies **2 à 9** du Gem Multi (ADC TLV320ADC3140 ×2, DAC ES9080Q, couplées en
  continu). Les voies 0/1 (codec AIC3106) restent hors de cette carte : casque / cue et paire auxiliaire.
- **Pleine échelle visée ≈ +20 dBu** en entrée comme en sortie (nominal +4 dBu, 16 dB de marge).
- **Alimentation externe 12 V** (décision du 23 octobre, `../../docs/superpowers/specs/2026-10-23-piste-alim-externe.md`) :
  il n'y a plus de 230 V dans le boîtier, donc **plus de transformateur torique** pour un ±15 V linéaire. Les
  rails analogiques viennent d'un **convertisseur DC/DC isolé 12 V → ±12 V**, filtré (LC + découplage).
- Protection 48 V fantôme et RFI sur chaque sortie, liaison capacitive en entrée d'ADC (`NOTES.md` §3 bis).

## Les deux versions

### A — version « pro » (THAT, `NOTES.md` du 19/09)

```
entrée  XLR/jack combo -> THAT1206 (-6 dB) -> atténuateur -> OPA1637 (diff.) -> C -> ADC (diff.)
sortie  DAC OUTn -> C -> ampli op (gain) -> THAT1646 (OutSmarts, flottant) -> XLR
```

- **CMRR ≈ 90 dB** en entrée, tenu même avec une source déséquilibrée (bootstrap du THAT1206).
- **Sortie flottante** (OutSmarts) : attaque une entrée asymétrique sans ronflement ni perte de 6 dB.
- 16 circuits spécialisés + 8 amplis op, carte 4 couches.

### B — version économique

```
entrée  jack TRS -> [OPA1678 A : récepteur différentiel atténuateur, résistances 0,1 %]
                 -> [OPA1678 B : inverseur]  => paire différentielle -> C -> ADC (diff.)
sortie  DAC OUTn -> C -> 1/2 NE5532 (gain) -> 47 Ω -> pointe (chaud)
                                     masse -> 47 Ω -> bague (froid)   « symétrie par impédance »
```

- **Entrée** : un seul ampli op double par voie. La moitié A est le récepteur différentiel classique (4 résistances
  appariées à 0,1 %), réglé en atténuateur pour ramener +20 dBu à la pleine échelle de l'ADC (+8,2 dBu) ; la moitié
  B l'inverse, ce qui rend à l'ADC une **attaque différentielle** : on garde ses 106 dB au lieu de ≈ 100 dB en
  asymétrique. **CMRR ≈ 50–60 dB**, fixé par l'appariement des résistances (pas de bootstrap).
- **Sortie** : symétrie par impédance, la technique de la plupart des tables et cartes son. Seul le point chaud est
  piloté ; le froid présente la même impédance (47 Ω) vers la masse, et l'entrée symétrique d'en face rejette le
  bruit de mode commun. Pas de sortie flottante : sur une entrée asymétrique, ça marche, mais sans la protection
  contre les boucles de masse qu'offre le 1646.
- Excursion sur ±12 V : ≈ 10 V crête, soit **≈ +19 dBu** en sortie. Suffisant pour la cible.
- Carte **2 couches**, amplis op CMS posés par JLC.

## Prix relevés (Mouser France, 24 octobre 2026, HT, palier 10 à 25 pièces)

| Composant | Rôle | Prix |
|---|---|---|
| THAT 1206S08-U | récepteur d'entrée (A) | 6,32 € (palier 10) |
| THAT 1646S08-U | driver de sortie (A) | 4,14 € (palier 10) |
| TI OPA1637DGKR | ampli entièrement différentiel (A) | 2,46 € (palier 10), **en réapprovisionnement (février 2027)** |
| TI OPA1678IDR | ampli op double audio (B, entrée) | 0,59 € (palier 10) |
| TI NE5532DR | ampli op double (A et B, gain de sortie) | 0,30 € (palier 10) |
| Neutrik NCJ9FI-H | combo XLR / jack femelle | 4,20 € |
| Neutrik NC3MAAH | XLR mâle de châssis | 1,36 € |
| Neutrik NRJ6HF-1 | jack 6,35 TRS de châssis | 0,88 € |
| Traco TMA 1212D | DC/DC isolé 12 → ±12 V, 1 W (±42 mA) | 4,55 € |
| Traco TMR 3-1222 | DC/DC isolé 12 → ±12 V, 3 W (±125 mA) | 18,56 € |

## Chiffrage 8 entrées + 8 sorties (hors carte nue et assemblage)

| Poste | A (THAT) | B (économique) |
|---|---|---|
| Entrées, actifs | 8 × (6,32 + 2,46) = 70,2 € | 8 × 0,59 = 4,7 € |
| Sorties, actifs | 8 × (4,14 + 0,15) = 34,3 € | 8 × 0,15 = 1,2 € |
| Passifs (résistances 0,1 %, liaisons, protections, RFI) | ≈ 25 € | ≈ 15 € |
| Connecteurs | 8 combos + 8 XLR mâles = 44,5 € | 8 jacks (entrées) + 4 jacks + 4 XLR mâles (sorties) = 15,0 € |
| Alim ±12 V | TMR 3-1222 + filtre ≈ 21 € (≈ 100 mA par rail) | 2 × TMA 1212D + filtre ≈ 11 € (≈ 50 mA par rail) |
| **Composants** | **≈ 195 €** | **≈ 47 €** |
| Carte + assemblage JLC (1 à 2 ex.) | 4 couches, ≈ 50–100 € | 2 couches, ≈ 30–50 € |
| **Total** | **≈ 245–295 € HT** | **≈ 80–100 € HT** |

Le « 350–700 € » de `NOTES.md` comptait un transformateur, un module ±15 V linéaire et des prix estimés à la louche ;
avec l'alim externe et les prix relevés, **la version A tombe à ≈ 250–300 €**.

Les 4 XLR de la version B vont sur les sorties Master et Booth ; les sends FX et toutes les entrées sont en jack TRS.

## Ce qu'on perd avec B, concrètement

| | A | B | Quand ça se voit |
|---|---|---|---|
| Réjection de mode commun en entrée | ≈ 90 dB, même avec source déséquilibrée | ≈ 50–60 dB, se dégrade si la source est déséquilibrée | longs câbles près d'alims ou d'éclairages, sources asymétriques sur jack TRS |
| Sortie sur entrée asymétrique | flottante : pas de ronflement, pas de perte | marche, mais la boucle de masse passe | sorties vers du matériel grand public ou des pédales |
| Excursion max | ≈ +24 dBu | ≈ +19 dBu | uniquement si l'on vise du +24 dBu |
| Bruit, distorsion | limités par les convertisseurs du Gem | **idem** : l'OPA1678 est à ≈ 26 dB sous le plancher de l'ADC | — |
| Connectique | XLR partout | jacks, XLR seulement sur Master/Booth | robustesse sur scène, verrouillage |

## Une voie intermédiaire

Les postes ne sont pas liés : on peut mixer.

- **A pour Master/Booth, B pour le reste** : THAT1646 sur les 4 sorties qui partent vers une sono (là où une boucle
  de masse coûte le plus cher), symétrie par impédance sur les 4 sends FX, entrées en version B. ≈ 100–120 € HT.
- **Entrées B avec résistances de 0,01 %** (réseaux appariés) : CMRR ≈ 70–80 dB pour quelques euros de plus.

## Recommandation

**B, avec les 4 sorties Master/Booth en THAT1646** (la voie intermédiaire). La qualité audio est fixée par le Gem,
pas par ces étages ; les 30 dB de CMRR en moins ne se paient qu'en environnement électriquement hostile, et le
point qui fait vraiment mal sur scène — une boucle de masse vers la sono — reste traité là où il compte. Coût
≈ 100–120 € HT au lieu de ≈ 250–300 €.

À trancher par Leo avant de dessiner. Pour la suite : schéma d'une voie d'entrée et d'une voie de sortie, simulation
du gain et de l'excursion, puis carte.
