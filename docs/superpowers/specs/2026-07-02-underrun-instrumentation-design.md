# Instrumenter les underruns du moteur natif — quand & pourquoi

**Date:** 2026-07-02
**Statut:** notes de conception / options (pas encore implémenté)
**Contexte:** après le déploiement des nouveaux défauts Graindr, le log moteur a
montré `underrunCount=2` (stable blocs 13000→14000) puis la Bela est tombée du
réseau avant qu'on puisse trancher : transitoire de démarrage ou charge soutenue ?
Ce doc décrit comment instrumenter pour répondre.

## Pourquoi le log actuel ne suffit pas

`native-preamp/render.cpp:57` logue le compteur **de Bela** (`ctx->underrunCount`,
pas le nôtre) **tous les 1000 blocs** :

```cpp
if (++gBlocks % 1000 == 0)
    rt_printf("underrunCount=%u blocks=%u\n", ctx->underrunCount, gBlocks);
```

On sait donc seulement « entre le bloc N et N+1000, le compteur est passé de X à
Y ». Jamais **quel bloc**, **à quel instant mural**, ni **ce qui tournait**.
`ctx->underrunCount` est incrémenté par la couche audio de Bela quand un bloc rate
sa deadline — le moteur ne fait que le lire.

## Les deux signaux à capturer

1. **QUAND** — edge-detecter `ctx->underrunCount` **à chaque bloc** : dès qu'il
   incrémente, capturer `{index de bloc, temps mural, delta}`. Épingle l'instant exact.
2. **POURQUOI** — mesurer la **durée de `render()` par bloc**. Budget à `-p16` /
   44.1 kHz = `16 / 44100 ≈ 363 µs`. Au moment de l'underrun :
   - bloc **court** → ce n'est PAS notre calcul : stall bus mémoire / couche Bela
     (cohérent avec la mémoire `underrun-baseline-characterization` : épisodes bus
     AM62 ~100 ms, spikes WCET ×3-4, intrinsèques et load-dependent) ;
   - bloc **qui explose** → c'est notre charge DSP → alléger (budget ÷ 4 par worker).

## Contraintes RT (non négociables)

- Aucun `malloc` / lock / syscall dans le thread audio (`render()` / `process()`).
- **Jamais** de log RT vers la carte SD (a causé une boucle d'underruns
  auto-entretenue sur l'ère sushi). tmpfs uniquement (`/dev/shm/…`), comme le
  moteur le fait déjà.
- `rt_printf` (Bela) est RT-safe (il pousse vers un thread non-RT) **pour des
  événements rares** (par underrun). Jamais par bloc.
- Horloge : lire le timer générique ARM `cntvct_el0` (lecture de registre, ni vDSO
  ni syscall → strictement RT-safe). Le moteur lit déjà `fpcr` en inline asm
  (`render.cpp:43`), même idiome. Éviter `clock_gettime` par prudence sur EVL/dovetail.

## Options

### A — Hook minimal dans `render.cpp` (recommandé pour démarrer)

~15 lignes, toujours actif (coût : 2 lectures de registre/bloc + un `rt_printf`
seulement quand un underrun survient) :

```cpp
static inline uint64_t rt_cyc(){ uint64_t v; asm volatile("mrs %0, cntvct_el0":"=r"(v)); return v; }

// globals
static uint64_t gFreq = 0, gMaxUs = 0;
static unsigned gLastUR = 0;

// setup():
asm volatile("mrs %0, cntfrq_el0" : "=r"(gFreq));   // ticks/s

// render(), autour du process():
uint64_t t0 = rt_cyc();
gCore.process(in, out, F);
uint64_t us = (rt_cyc() - t0) * 1000000ull / gFreq;
if (us > gMaxUs) gMaxUs = us;

if (ctx->underrunCount != gLastUR) {                // edge: underrun sur ~ce bloc
    rt_printf("UNDERRUN blk=%u t=%.3fs dt=%lluus max=%lluus dUR=%u\n",
              gBlocks, gBlocks * (double)F / ctx->audioSampleRate,
              us, gMaxUs, ctx->underrunCount - gLastUR);
    gLastUR = ctx->underrunCount;
}
```

Optionnel : ajouter un mini-contexte au log (wet Graindr, nb de voix sampler
actives, compteur de params drainés ce bloc) via des accesseurs de debug sur
`InputCore` — pour corréler « underrun coïncide avec X ».

Réponse immédiate à la question courante : les 2 underruns sont-ils tous < bloc
~13000 et jamais après (transitoire de démarrage, ex. burst du snapshot de params
initial) ? Et `dt` était-il gros (notre calcul) ou petit (stall) ?

### B — Ring shm de timing (réutilise le pipeline `nxmeter`)

Pour une **timeline live** sans spam de log. Le projet a déjà `dsp/MeterShm.hpp`
(segment POSIX shm 4 KiB lock-free, écrit RT-safe, lu par le bridge en
`/ws/meters` ; contrat header 'NXMT'). Deux variantes :

- **Léger** : publier des stats roulantes dans un slot (`values[]` = dernier µs,
  max µs depuis reset, underruns) — visibles direct dans les meters du webapp.
- **Complet** : un segment dédié en anneau des N derniers blocs au-dessus d'un
  seuil `{bloc, t, µs, masque actif}` → courbe/timeline. Écriture = stores atomic
  relaxed + incrément release d'un frame_counter (même protocole que `publish()`).

### C — Monitoring CPU intégré Bela

Le scope / l'IDE Bela expose la charge CPU par bloc sans code custom. Mais le
daemon IDE est **coupé en prod** (RAM borderline, cf. CLAUDE.md / mémoire). Utile
en diagnostic ponctuel (rallumer le daemon), pas en permanence.

### D — Reproduction déterministe

Pour **provoquer** les underruns pendant qu'on instrumente au lieu d'attendre en
live :
- `nexus-utils/bench-native.sh` + `soak-matrix.sh` (validity-gated ; mémoire
  `device-underrun-soak-harness`).
- Env `NATIVE_SOAK_STRESS` (déjà géré dans `render.cpp:27` du `setup()`) :
  déclenche une voix sampler bouclée par slot chargé, pour charger le graphe.

## Recommandation

Commencer par **A** (répond directement à « quand + est-ce notre calcul », coût
quasi nul, toujours actif — aide même en prod). Ajouter **B** ensuite si on veut du
live/continu. **A** est orthogonal aux features DSP → branche dédiée
(`feat/underrun-trace`), pas mélangé au travail Graindr.

## Application immédiate (affaire Graindr)

Les nouveaux défauts (shimmer 70 %, pitch +5, tone digital) font travailler Graindr
davantage dès le boot. Le hook **A** dirait tout de suite si les 2 underruns
observés sont :
- le **burst du snapshot de params initial** (le bridge applique tous les params
  d'un coup à la connexion → `grainDirty_` → `setPs1Parameters` recompute en
  rafale) → transitoire de démarrage bénin ; ou
- une **hausse de charge permanente** → visible comme `dt` proche/au-dessus du
  budget sur des blocs récurrents → il faudrait alléger.

À câbler et utiliser dès que la Bela est de nouveau joignable
(`192.168.1.26` ou `bela.local` ; noter que le mDNS a lâché — utiliser l'IP).
