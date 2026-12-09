# Pots physiques vs webUI : politique anti-saut ("pot takeover")

Date : 2026-06-11
Statut : design validé, **implémenté le 2026-11-05 dans le moteur** (`native-preamp/surface/SurfaceIngest.h`),
pas encore validé sur la façade. La politique ci-dessous est inchangée, mais **la machine à états tourne dans le
moteur, pas dans la couche qui lit les pots** comme le dit la section « Exigences » (écrite avant le mapping et
l'acquisition) : le Pico envoie ses positions, le moteur détient les valeurs. Pas de `SubscribeToParameterUpdates` :
une écriture étrangère se détecte en comparant la valeur courante à la dernière écriture du thread.

## Problème

Le produit final aura des potentiomètres physiques en façade, en parallèle de la
webUI (multi-clients, synchro temps réel via les notifications sushi). Les pots sont
**absolus** : si la webUI change une valeur, la position du pot ne correspond plus —
le tourner provoque un **saut** de paramètre, potentiellement +20 dB sur un outil de
dub joué en live.

État des lieux au moment du design : aucun code de lecture de pots n'existe
(les analog ins de la Bela sont des canaux audio, le `CvGateController` de sushi est
un stub vide). Couches de smoothing existantes : `ValueSmoother` sushi (20 ms,
sends/gains internes seulement), `SmoothParam` DPF (10 ms, opt-in par paramètre,
Hamburger), aucun ramp dans `SetParameterValue` (IMMEDIATE_PROCESS).

## Constat structurel

Un saut ne peut se produire **qu'après une écriture distante** (webUI, autre client,
preset). Tant que le pot est le dernier écrivain de son paramètre, sa position EST la
valeur : aucune logique nécessaire, feel 1:1 natif.

Le takeover n'est donc pas un mode permanent mais une **machine à états par pot** :

```
            écriture distante sur le paramètre
   SYNCED ────────────────────────────────────▶ DIVERGED(valeur ≠ pot)
   (1:1)                                            │
     ▲          |pot − valeur| < ε (snap)           │ mouvement pot :
     └──────────────────────────────────────────────┘ convergence
```

Le feel normal du pot n'est jamais altéré ; la logique ne s'active que dans la
fenêtre post-divergence.

## Options analysées

| # | Option | Saut | Zone morte | BOM | Verdict |
|---|--------|------|-----------|-----|---------|
| 1 | Pickup strict (reprise au croisement) | non | **oui** (frustrant à l'aveugle) | 0 | seulement avec feedback visuel |
| 2 | Jump + lerp 0,3 s | **oui** (étalé) | non | 0 | insuffisant seul pour les gains |
| 3 | Encodeurs + LED ring partout | non | non | **$$$** | idéal mais trop cher en full |
| 4 | **Value scaling convergent** (Ableton/Logic) | non | non | 0 | **retenu** |
| 5 | Pickup à fenêtre (ε ≈ 2 %) | ≤ ε | réduite | 0 | retenu en complément de 4 |
| 6 | Ghost UI (position pot en fantôme sur les knobs web) | — | — | 0 | retenu (feedback) |
| 7 | Politique par type de paramètre | — | — | 0 | retenu |
| 8 | Encodeurs partiels (4-6 knobs de perf) | non | non | $ | option budget ultérieure |
| 9 | Touch-sense (highlight webUI au toucher) | — | — | ~0 | optionnel |
| — | Pots motorisés | non | non | $$$$ | écarté |
| — | Mode delta pur | non | non | 0 | écarté (butées, position sans signification) |
| — | webUI lecture seule | — | — | 0 | écarté (tue le multi-user) |

### Value scaling convergent (option 4, le cœur de la politique)

En état `DIVERGED`, le mouvement du pot est appliqué en relatif, **rescalé sur la
course restante** :

- pot monte : `[pot..max] → [valeur..max]`, soit `valeur += Δpot · (max−valeur)/(max−pot)`
- pot descend : symétrique sur `[min..pot] → [min..valeur]`

Propriétés : le son bouge dès le premier degré de rotation, dans le sens du geste ;
aucun saut ; convergence garantie aux butées ; retour au 1:1 dès que
`|pot − valeur| < ε` (option 5, ε ≈ 2 %, micro-discontinuité absorbée par le
smoothing DSP).

## Politique retenue (en couches)

1. **Base DSP** (indépendante des pots) : smoothing court 10-20 ms sur tous les
   paramètres audibles (déjà : ValueSmoother sushi sur sends/gains internes,
   SmoothParam sur les params critiques des plugins DPF). Tue le zipper noise,
   pas les sauts — les deux couches sont complémentaires, pas substituables.
2. **Takeover logiciel** : machine à états par pot ; `SYNCED` → passthrough 1:1 ;
   `DIVERGED` → value scaling convergent + snap à ε ≈ 2 %.
   Par type de paramètre :
   - gains / sends / volumes : convergent (aucun saut toléré) ;
   - fréquences / tones / temps : convergent ;
   - switches / enums / steps (kill, type, beat multiply…) : **jump immédiat**
     (le saut est l'intention de l'utilisateur).
3. **Feedback** : la télémétrie du futur protocole d'acquisition doit exposer la
   **position brute de chaque pot** en plus des valeurs, pour : (a) la **ghost UI**
   webapp (aiguille fantôme sur le knob quand pot ≠ valeur), (b) une éventuelle LED
   bicolore par pot (au-dessus/en-dessous de la cible). À spécifier dès la
   conception du protocole, le coût marginal est nul.
4. **Hardware, si budget plus tard** : encodeurs + LED ring uniquement sur les
   4-6 knobs de performance (input gains, sends maîtres) ; pots + takeover
   convergent pour le reste.

## Exigences pour la future couche d'acquisition

Quelle que soit l'implémentation (MCU → MIDI/serial, ADC I2C lu par un thread
core 0…), la logique de takeover vit **dans la couche qui lit les pots** — jamais
dans les plugins ni dans sushi. Elle a besoin de :

- la **valeur courante** de chaque paramètre mappé : s'abonner à
  `NotificationController.SubscribeToParameterUpdates` (fonctionnel depuis le patch
  steady-clock du 2026-06-10) pour détecter les écritures distantes → `DIVERGED` ;
- la **position brute du pot** (débouncée/filtrée, deadband ~0,3 % contre le bruit
  ADC pour ne pas réveiller l'état `DIVERGED` à tort) ;
- d'écrire via `ParameterController.SetParameterValue` (normalisé 0..1) ;
- de publier la position brute des pots (télémétrie ghost UI).

## Suites

- [ ] Choisir le chemin d'acquisition des pots (MCU vs ADC I2C) — décision hardware.
- [ ] Implémenter la machine à états (module portable + tests : transitions,
      convergence scaling, snap, deadband bruit).
- [ ] Ghost UI webapp (aiguille fantôme sur `KnobBaseThumb`, données via bridge).
