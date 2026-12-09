# Moses JUCE → DPF port — Design

**Date** : 2026-06-07
**Auteur** : leo.fabre.ext@ovhcloud.com
**Statut** : draft (en revue)

## 1. Contexte et objectifs

Moses est un plugin VST3 « multiband compressor / 4-band crossover » écrit en JUCE 6.1.6, dérivé de la MultiBandComp de Jacob Curtis (IEM Plugin Suite). Code source actuel : `~/Moses` (~2 100 LOC dont ~1 500 de GUI).

Il doit tourner sur PocketBeagle2 / Bela (aarch64, Cortex-A53) chargé par Sushi (Elk Audio) en mode VST3 headless, comme le fait déjà `plugins/HelloSine/` dans `nexus-preamp`. Le budget mémoire total pour **tous** les plugins de la config préampli est d'environ **400 MB**, et le runtime JUCE consomme une part disproportionnée de ce budget.

**Objectif** : porter Moses vers le framework DPF (DISTRHO Plugin Framework) pour supprimer le runtime JUCE et réduire l'empreinte mémoire et le poids binaire, tout en conservant un comportement audio fidèle à 1:1.

Repo cible : `~/moses-dpf` (actuellement vide, juste `.git`). Le repo `nexus-preamp` héberge la toolchain de cross-build et orchestre le déploiement Bela ; il sera complété d'un nouveau script `cross-build-dpf-plugin.sh`.

## 2. Critères de succès

1. **Fidélité DSP 1:1** : null-test entre Moses-JUCE et Moses-DPF avec paramètres identiques (defaults + un preset de stress-test), sur un fichier stéréo 48 kHz ≥10 s contenant du bruit rose + du contenu musical large bande ⇒ résidu < -80 dB peak (relâchable à -60 dB si les implémentations TPT vs DF divergent — voir Risques).
2. **Empreinte mémoire** : delta RSS du process `sushi` après chargement du plugin (mesuré via `pmap -x $(pidof sushi)` ou `cat /proc/<pid>/status | grep VmRSS` avant/après), Moses-DPF < 50 % de Moses-JUCE.
3. **Toggle UI** : `cmake -DMOSES_BUILD_UI=OFF` produit un VST3 sans symbole OpenGL/X11 ; `-DMOSES_BUILD_UI=ON` produit un VST3 chargeable dans n'importe quel hôte desktop avec UI fonctionnelle.
4. **Compatibilité Bela** : le VST3 ARM64 est chargé par Sushi sur la cible et passe l'audio sans glitch (mesure subjective + absence d'underrun dans les logs Sushi).

## 3. Architecture

### 3.1 Découpe en modules

Chaque unité DSP est un fichier `.hpp` self-contained sous `dsp/`, sans dépendance DPF ni JUCE, compilable et testable en standalone avec un `g++` natif.

```
moses-dpf/
├── dpf/                              # git submodule DISTRHO/DPF (pinned)
├── plugin/
│   ├── DistrhoPluginInfo.h           # métadonnées DPF + toggle UI
│   ├── MosesPlugin.cpp               # façade DPF (run, parameters, state)
│   ├── MosesPlugin.hpp
│   ├── MosesUI.cpp                   # UI optionnelle (NanoVG basique)
│   └── MosesUI.hpp
├── dsp/                              # pur C++17, zero dependency
│   ├── LinkwitzRileyFilter.hpp       # LR4 = 2× Butterworth 2nd order biquads
│   ├── BandSplitter.hpp              # stage 1 + stage 2 → 4 bandes phase-cohérentes
│   ├── EnvelopeFollower.hpp          # attack/release hystérésis (Floisand)
│   ├── BandCompressor.hpp            # threshold/ratio/makeup, expose GR
│   └── MultibandCompressor.hpp       # orchestrateur split → env → comp → mix
├── test/
│   ├── CMakeLists.txt
│   ├── test_lr_filter.cpp            # magnitude/phase response sur sinus
│   ├── test_envelope.cpp             # step response, attack/release timing
│   ├── test_compressor.cpp           # ratio, threshold, makeup
│   └── test_null_vs_juce.cpp         # null-test full chain (fichier wav)
├── CMakeLists.txt
├── README.md
└── .gitmodules
```

### 3.2 Frontière entre les couches

- **`dsp/`** : tout est inline-able, templated quand utile, `process(const float* in, float* out, int n)` style. Pas de mémoire dynamique dans `process()`. Les buffers internes sont alloués dans `prepare(sampleRate, maxBlockSize)`.
- **`plugin/MosesPlugin.cpp`** : convertit les buffers DPF (`const float** in, float** out, uint32_t frames`) vers les buffers internes du `MultibandCompressor`, gère le mapping paramètre DPF ↔ paramètre DSP, expose les meters via les paramètres `kParameterIsOutput`.
- **`plugin/MosesUI.cpp`** : DPF `UI` + NanoVG, lit/écrit les params via `setParameterValue`. Aucune logique DSP.

### 3.3 Signal flow (identique à Moses JUCE)

```
                                          ┌── xoC HPF → band4 ──┐
       ┌── xoA HPF → xoB APF ──────────────┤                    │
       │                                  └── xoC LPF → band3 ──┤
in ────┤                                                        ├──→ mix
       │                                  ┌── xoB HPF → band2 ──┤
       └── xoA LPF → xoC APF ──────────────┤                    │
                                          └── xoB LPF → band1 ──┘
```
Anti-overlap des crossovers (B → A → C) conservé.

## 4. Mapping JUCE → C++ standard

| JUCE | Remplacement DPF / std |
|---|---|
| `juce::AudioBuffer<float>` | `float* const*` (buffers DPF natifs) ; côté DSP, buffers stockés en `std::vector<float>` par canal, taille fixée dans `prepare()` |
| `juce::dsp::LinkwitzRileyFilter<float>` | `LinkwitzRileyFilter` maison : cascade de 2 biquads TPT 2nd order Butterworth (LP/HP/AP), state par canal. ≈40 LOC. |
| `juce::dsp::ProcessorChain<...>` | Appels séquentiels explicites (`stage1.process(...); stage2.process(...);`) |
| `juce::dsp::AudioBlock` / `ProcessContextReplacing` | Pointeurs raw + nombre d'échantillons |
| `juce::AudioProcessorValueTreeState` | Tableau privé `float params_[NumParams]` + énum `enum ParamId { kCrossA, kCrossB, … }` ; `setParameterValue`/`getParameterValue` DPF |
| `juce::NormalisableRange<float>` (skew 0.25 log) | DPF `ParameterRanges` + courbe log côté UI ; la valeur DSP reste linéaire en Hz |
| `juce::AudioParameterBool` | DPF param `0..1` avec `kParameterIsBoolean` |
| `juce::Decibels::gainToDecibels` | `inline float gainToDb(float x) { return 20.f * std::log10(std::max(x, 1e-9f)); }` |
| `juce::String` | `const char*` (DPF accepte `const char*` pour les noms) |
| `getStateInformation` / `setStateInformation` XML | DPF gère le state via les paramètres (default behavior) ; pas de state custom |
| `JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR` | `Plugin` non-copyable trivialement (delete copy ctor/assign) |
| `DBG(...)` | `#ifndef NDEBUG` + `std::fprintf(stderr, ...)` ou supprimé |

## 5. Paramètres

Identique à Moses JUCE : 32 paramètres contrôle + 8 sortie meters (read-only).

| Index | Nom | Type | Range | Default | Skew |
|---|---|---|---|---|---|
| 0 | crossoverFreqB | float Hz | 20–15000 | 75 | log |
| 1 | crossoverFreqA | float Hz | 20–15000 | 250 | log |
| 2 | crossoverFreqC | float Hz | 20–15000 | 5000 | log |
| 3 | stereo | bool | 0/1 | 1 | — |
| 4..10 | band1: listen, kill, threshold, attack, release, ratio, makeUp | mixte | voir Moses JUCE | idem | — |
| 11..17 | band2: idem | | | | |
| 18..24 | band3: idem | | | | |
| 25..31 | band4: idem | | | | |
| 32..35 | GR band1..4 (output) | float dB | 0–40 | 0 | — |
| 36..39 | OUT band1..4 (output) | float dB | -60–1 | 0 | — |

Plages exactes par bande (conservées de Moses JUCE) :
- threshold : -40 → 0 dB, step 0.1
- attack : 0.5 → 100 ms, step 0.5
- release : 1 → 1100 ms, step 1
- ratio : 1 → 16, step 1
- makeUp : -10 → 20 dB, step 0.1

Logique anti-overlap des crossovers (`A > B*1.25`, `B < A*0.8`, `A < C*0.8`, `C > A*1.25`) conservée — exécutée à chaque appel `run()` avant le DSP. Les valeurs corrigées sont **renvoyées à l'hôte** via `setParameterValue` interne DPF si la correction modifie la valeur.

## 6. UI optionnelle (DPF NanoVG)

Compilée si `MOSES_BUILD_UI=ON` (default ON pour desktop, OFF pour Bela).

**Layout** : grille 4 colonnes (1 par bande) × 5 lignes (threshold, attack, release, ratio, makeUp) de knobs basiques. En haut : 3 knobs crossover. À droite de chaque colonne : meters verticaux GR + OUT. En bas : toggle `Stereo`, ligne de toggles `Listen 1..4`, ligne de toggles `Kill 1..4`.

- Pas d'image de fond, pas de fonts custom, pas de presets visuels.
- Knobs et meters : primitives NanoVG (circles, arcs, rects) sans image.
- ~300–400 LOC. Objectif : utile pour debug desktop et validation visuelle, pas une UI « produit ».
- Polices : un seul `.ttf` minimaliste embarqué via `bin2c` (ex. Inter Light ou DejaVu Sans, ≤80 KB compilé en symbole). Présent uniquement dans le binaire UI ON.

Quand UI = OFF :
- `MosesUI.cpp` n'est pas passé à `dpf_add_plugin()`.
- `DISTRHO_PLUGIN_HAS_UI` est positionné à 0 par DPF automatiquement.
- Le VST3 ne lie aucune lib OpenGL / X11 / freetype côté ARM64 ⇒ taille binaire et footprint runtime minimaux.

## 7. Build system

### 7.1 Repo `moses-dpf` (CMake)

```cmake
cmake_minimum_required(VERSION 3.22)
project(Moses VERSION 0.1.0 LANGUAGES C CXX)

option(MOSES_BUILD_UI    "Build the optional NanoVG UI" ON)
option(MOSES_BUILD_TESTS "Build offline DSP tests"      ON)

add_subdirectory(dpf)

if(MOSES_BUILD_UI)
    dpf_add_plugin(Moses
        TARGETS vst3 lv2
        UI_TYPE opengl
        FILES_DSP plugin/MosesPlugin.cpp
        FILES_UI  plugin/MosesUI.cpp)
else()
    dpf_add_plugin(Moses
        TARGETS vst3 lv2
        FILES_DSP plugin/MosesPlugin.cpp)
endif()

target_include_directories(Moses PUBLIC dsp plugin)

if(MOSES_BUILD_TESTS)
    enable_testing()
    add_subdirectory(test)
endif()
```

DPF est un **git submodule** pinné sur un commit stable connu (sélection lors de l'implémentation, pas de tag stable formel chez DISTRHO).

### 7.2 Repo `nexus-preamp` (cross-build)

Nouveau script `cross-build-dpf-plugin.sh`, calqué sur `cross-build-plugin.sh` JUCE :

```bash
./cross-build-dpf-plugin.sh /path/to/moses-dpf
# → invoque Docker avec le toolchain aarch64
# → cmake -B build-arm64 -DMOSES_BUILD_UI=OFF \
#         -DCMAKE_TOOLCHAIN_FILE=/workspace/toolchain-aarch64-elk.cmake \
#         -DCMAKE_BUILD_TYPE=Release
# → cmake --build build-arm64 --target Moses-vst3
# → extrait bin/Moses.vst3/ vers nexus-preamp/build-arm64/Moses/
```

Le script Docker interne (`docker/scripts/build-dpf-plugin.sh`) est nouveau mais simple — DPF + CMake + toolchain existant suffisent, pas de patch JUCE-juceaide à appliquer comme pour JUCE.

`deploy-plugin.sh` fonctionne tel quel (générique sur les `.vst3`).

Nouvelle config Sushi : `bela-project/sushi-config-moses.json` calquée sur `sushi-config-hellosine.json`, avec :
```json
"plugins": [{
    "uid": "Moses",
    "path": "/usr/lib/vst3/Moses.vst3",
    "name": "moses",
    "type": "vst3x"
}]
```

## 8. Tests

### 8.1 Offline (CI-able sur x86_64)

| Test | Vérifie |
|---|---|
| `test_lr_filter` | Magnitude LP/HP à fc = -6 dB, somme LP+HP plate ±0.05 dB, phase response monotone |
| `test_envelope` | Step input → t63 ≈ attack_ms, decay → t63 ≈ release_ms (à 1 % près) |
| `test_compressor` | Tone test à -10 dB threshold + ratio 4:1 + makeup 0 dB → sortie attendue calculée analytiquement |
| `test_null_vs_juce` | Lit `test/fixtures/input.wav` (existant ou généré), traite via les deux plugins en mode offline standalone (hôte minimal écrit pour ça), soustrait les sorties, asserte peak résiduel < -80 dB |

Le test null nécessite de pouvoir charger les VST3 hors-DAW. Trois options à arbitrer dans le plan d'implémentation :
- **(a)** Utiliser `carla-single` en ligne de commande (Carla est packagé sur la plupart des distros) ; le plus simple.
- **(b)** Écrire un mini-host basé sur le SDK VST3 (~150 LOC) — pas de dep externe mais plus de code à maintenir.
- **(c)** Compiler directement le `MultibandCompressor` (la classe DSP) en lib statique et invoquer le même code DSP qui tourne aussi dans Moses-DPF, et utiliser une lib auxiliaire pour piloter Moses-JUCE en mode standalone (JUCE expose un mode standalone). Le test compare alors « DSP isolé DPF » vs « plugin standalone JUCE », ce qui suffit pour valider la fidélité algo.

Recommandation par défaut : **(a)** Carla pour la simplicité, sauf si Carla n'est pas installé sur la machine de dev.

### 8.2 On-device

- Vérification manuelle : le plugin charge dans Sushi sans erreur, traite un signal de test (sinus 1 kHz) sans glitch.
- Mesure mémoire : `pmap $(pidof sushi)` avant/après chargement de Moses-JUCE puis Moses-DPF dans deux runs séparés. Comparaison RSS différentielle.

## 9. Plan de déploiement

1. Initialiser `moses-dpf` avec submodule DPF, CMakeLists, squelette de fichiers (vides ou hello-world DPF).
2. Implémenter `LinkwitzRileyFilter` + test unitaire.
3. Implémenter `BandSplitter` + test (signal flow stage 1 + stage 2, vérifier que la somme des 4 bandes ≈ signal d'entrée à phase coherence près).
4. Implémenter `EnvelopeFollower` + test step response.
5. Implémenter `BandCompressor` + test analytique.
6. Implémenter `MultibandCompressor` (orchestrateur).
7. Implémenter `MosesPlugin` (façade DPF) + paramètres.
8. Build desktop (UI ON) et null-test contre Moses-JUCE.
9. Implémenter `MosesUI` (NanoVG basique).
10. Ajouter `cross-build-dpf-plugin.sh` dans `nexus-preamp` + config Sushi.
11. Build ARM64 (UI OFF), déploiement Bela, mesure mémoire.

L'ordre est conçu pour qu'un null-test progressif soit possible : à chaque étape un module DSP est validé isolément, puis intégré. Si la fidélité 1:1 casse à un module donné, on sait exactement où chercher.

## 10. Hors scope

- OSC / MIDI control / presets / automation (pas de besoin dans la config préampli actuelle).
- UI « produit » (design soigné, themes, animation) — la UI sert au debug.
- Autres formats DPF (CLAP, AU, JACK standalone) — LV2 vient gratuitement avec le `TARGETS vst3 lv2`, mais c'est un effet de bord, pas un objectif.
- Refonte DSP (oversampling, FIR linear phase, lookahead, sidechain externe).
- Compatibilité avec versions antérieures du state Moses-JUCE (XML) — repart de zéro.

## 11. Risques connus

1. **Empreinte mémoire Sushi vs DPF** : si le gros du runtime « JUCE » est en réalité du runtime Sushi/VST3 SDK partagé, le gain mémoire pourrait être plus faible qu'espéré. Le critère de succès (-50 %) reste à valider empiriquement ; si on tombe à -20 %, c'est déjà bénéfique mais à arbitrer.
2. **Comportement LR4 JUCE vs maison** : la formulation TPT vs DF1/DF2 peut donner des différences de phase sub-dB. Le critère null à -80 dB est strict ; on pourrait devoir le relâcher à -60 dB si l'implémentation TPT s'avère plus stable mais légèrement différente.
3. **DPF VST3 + Sushi** : le support VST3 de DPF est récent ; il faut vérifier qu'un plugin DPF VST3 minimal charge correctement dans Sushi avant de tout porter. Étape 1 du plan d'implémentation : un « hello world » DPF VST3 chargé dans Sushi.
