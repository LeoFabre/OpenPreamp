# SampleTower JUCE → DPF port — Design

**Date** : 2026-06-07
**Auteur** : leo.fabre.ext@ovhcloud.com
**Statut** : draft (en revue)

## 1. Contexte et objectifs

SampleTower est un **lecteur d'échantillons** VST3 écrit en JUCE 6.1.6, conçu pour piloter un sound system dub depuis une « control tower » : 11 boutons arcade déclenchent 11 samples chargés en RAM, plus un bouton Kill, un knob Speed (lecture à vitesse variable, façon platine vinyle) et un Low-Cut. Code source actuel : `~/src/SampleTower` (~700 LOC hors GUI).

Contrairement à Moses (effet) et DubwizeEcho (effet), SampleTower est un **instrument** : MIDI in → stéréo out, **pas d'entrée audio**. Les notes 60..70 déclenchent les slots 0..10 ; la note 59 coupe tout (kill-all).

Il doit tourner sur PocketBeagle2 / Bela (aarch64, Cortex-A53) chargé par Sushi (Elk Audio) en mode VST3 headless, comme `plugins/moses-dpf/`. Le runtime JUCE consomme une part disproportionnée du budget mémoire (~400 MB pour toute la config préampli), et JUCE embarque tout un sous-système de décodage de fichiers / resampling dont on n'a pas besoin sur cible.

**Objectif** : porter SampleTower vers DPF (DISTRHO Plugin Framework) pour supprimer le runtime JUCE, réduire l'empreinte mémoire et le poids binaire, tout en conservant un comportement audio fidèle.

Repo cible : `github.com/LeoFabre/sampletower-dpf`, ajouté comme submodule sous `plugins/sampletower-dpf/`. Le repo `nexus-preamp` héberge la toolchain de cross-build (`cross-build-dpf-plugin.sh`) et orchestre le déploiement Bela.

## 2. Décisions de design (arbitrées)

| Sujet | Décision | Raison |
|---|---|---|
| **Formats audio** | WAV + AIFF + FLAC + MP3 | Couvre la largeur de JUCE `registerBasicFormats`. dr_wav / dr_flac / dr_mp3 (header-only) + petit lecteur AIFF PCM maison (dr_libs n'a pas l'AIFF). |
| **Resampler (Speed)** | Cubique Catmull-Rom (4 points) | Bon compromis qualité/CPU sur Bela. Linéaire trop d'aliasing ; sinc trop lourd. |
| **Source des samples** | JSON config **uniquement** (`~/SampleTower/samples_config.json`) | Workflow tower headless. Pas de DPF state pour les chemins. |
| **Parser JSON** | Vendoré : `nlohmann/json` single-header (`json.hpp`) | Robuste, testé, header-only. Coût uniquement à la compilation, négligeable au runtime. |
| **UI** | Optionnelle NanoVG, gated `SAMPLETOWER_BUILD_UI` (OFF pour Bela) | Debug desktop ; param-backed only, pas de canal d'état. |

## 3. Critères de succès

1. **Fidélité DSP** : à `speed = 1.0`, LowCut OFF, gain 0 dB, déclencher un slot au sample 0 ⇒ la sortie du plugin reproduit le WAV source à l'échantillon près (l'interpolation cubique à phase entière est l'identité) ⇒ résidu ≤ **-120 dB** peak. Cf. §7 pour la justification du remplacement du null-test JUCE A/B.
2. **LowCut** : la chaîne high-pass cascadée reproduit la magnitude analytique des biquads RBJ (cf. §6.2), au point fc et en stopband.
3. **Empreinte mémoire** : delta RSS du process `sushi` après chargement (mesuré via `/proc/<pid>/status` VmRSS avant/après), SampleTower-DPF < 50 % de la version JUCE (hors mémoire des samples eux-mêmes, qui est identique).
4. **Toggle UI** : `-DSAMPLETOWER_BUILD_UI=OFF` produit un VST3 sans symbole OpenGL/X11 ; `=ON` charge dans un hôte desktop avec UI fonctionnelle.
5. **Compatibilité Bela** : le VST3 ARM64 est chargé par Sushi, déclenché par MIDI, et joue sans underrun dans les logs Sushi.
6. **Poids binaire** : VST3 headless < 1 MB (hors samples).

## 4. Architecture

### 4.1 Découpe en modules

```
sampletower-dpf/
├── dpf/                              # git submodule DISTRHO/DPF (pinned)
├── plugin/
│   ├── DistrhoPluginInfo.h           # métadonnées DPF + toggle UI
│   ├── SampleTowerPlugin.cpp         # façade DPF (run, parameters, MIDI)
│   ├── SampleTowerPlugin.hpp
│   ├── SampleTowerUI.cpp             # UI optionnelle (NanoVG basique)
│   ├── SampleTowerUI.hpp
│   └── ParameterDefs.hpp             # enum ParamId + ranges partagés plugin/UI
├── dsp/                              # pur C++17, zero dépendance DPF/JUCE
│   ├── DspMath.hpp                   # dbToGain, gainToDb, clamp
│   ├── HighPassChain.hpp             # 1..4 biquads RBJ high-pass cascadés (TDF2)
│   ├── SampleVoice.hpp               # une voix : buffer + lecture cubique Catmull-Rom
│   └── Sampler.hpp                   # 11 voix, mapping note→voix, kill-all, mix
├── io/
│   ├── AudioFile.hpp                 # décodage WAV/AIFF/FLAC/MP3 → float deinterleaved
│   └── SampleConfig.hpp             # parse ~/SampleTower/samples_config.json
├── third_party/
│   ├── dr_wav.h                      # vendoré
│   ├── dr_flac.h                     # vendoré
│   ├── dr_mp3.h                      # vendoré
│   └── json.hpp                      # nlohmann/json single-header vendoré
├── test/
│   ├── CMakeLists.txt
│   ├── test_dsp_math.cpp
│   ├── test_highpass.cpp
│   ├── test_resampler.cpp            # cubique : identité @ ratio 1, DC, pitch
│   ├── test_audiofile.cpp            # décode des fixtures WAV/AIFF/FLAC générées
│   ├── test_sample_voice.cpp         # trigger / loop-wrap / one-shot / speed
│   ├── test_sampler.cpp              # note→voix, note-59 kill, mono→stéréo
│   ├── test_plugin_offline.cpp       # null-test analytique (cf. §7)
│   └── fixtures/generate_fixtures.py # WAV/AIFF/FLAC déterministes (stdlib)
├── CMakeLists.txt
├── README.md
├── .gitignore
└── .gitmodules
```

`dsp/` est inline-only et testable sans linker DPF. `io/` dépend de `third_party/` mais reste sans DPF/JUCE. Toute allocation (décodage, resize buffers) se fait au chargement (constructeur / `activate()`), jamais dans `run()`.

### 4.2 Frontière entre couches

- **`dsp/`** : `process`/`render` en pointeurs bruts + nombre d'échantillons, allocation-free. Buffers internes alloués au `prepare`.
- **`io/`** : décodage fichier → `std::vector<std::vector<float>>` (un vecteur par canal) + sample rate natif. Hors temps réel.
- **`plugin/SampleTowerPlugin.cpp`** : convertit MIDI DPF → events de déclenchement échantillon-précis, orchestre `Sampler` → `HighPassChain` → gain, mappe paramètres DPF ↔ DSP.
- **`plugin/SampleTowerUI.cpp`** : DPF `UI` + NanoVG, lit/écrit les params via `setParameterValue`. Aucune logique DSP, aucun accès aux samples.

## 5. DistrhoPluginInfo.h

```c
#pragma once

#define DISTRHO_PLUGIN_BRAND        "Nexus"
#define DISTRHO_PLUGIN_NAME         "SampleTower"
#define DISTRHO_PLUGIN_URI          "https://github.com/LeoFabre/sampletower-dpf"
#define DISTRHO_PLUGIN_CLAP_ID      "fr.nexus.sampletower"

#define DISTRHO_PLUGIN_NUM_INPUTS   0      /* instrument : pas d'entrée audio */
#define DISTRHO_PLUGIN_NUM_OUTPUTS  2
#define DISTRHO_PLUGIN_WANT_MIDI_INPUT 1
#define DISTRHO_PLUGIN_IS_RT_SAFE   1
#ifndef DISTRHO_PLUGIN_HAS_UI
  #define DISTRHO_PLUGIN_HAS_UI     0      /* CMake override quand UI=ON */
#endif
#define DISTRHO_PLUGIN_WANT_PROGRAMS 0
#define DISTRHO_PLUGIN_WANT_STATE    0     /* samples via JSON, pas de state */

#define DISTRHO_UI_USE_NANOVG       1      /* obligatoire pour onNanoDisplay */
```

## 6. Détail des modules DSP

### 6.1 SampleVoice (lecture + resampling)

État : `std::vector<std::vector<float>> buffer_` (par canal, toujours forcé à 2 canaux), `double readPos_`, `double increment_`, `bool playing_`, `bool looping_`, `bool loopArmed_`, `double fileSampleRate_`.

- **Phase increment** : `increment_ = (fileSampleRate_ / hostSampleRate_) * speed_`. Reproduit la composition JUCE `AudioTransportSource` (correction fileSR→deviceSR) × `ResamplingAudioSource` (ratio `speed`).
- **Interpolation Catmull-Rom** : à `readPos_` entre échantillons `n-1, n, n+1, n+2`, coefficients cubiques standards. Aux bords (début/boucle) on clampe les indices.
- **`start()`** : `readPos_ = 0`, `playing_ = true`, `loopArmed_ = looping_`.
- **Rendu** (additif dans la sortie) : pour chaque frame de sortie, lire/interpoler, avancer `readPos_`. Si `readPos_ >= length` : si `loopArmed_` → `readPos_ -= length` (wrap, sans clic) sinon `playing_ = false` (one-shot stop).
- **`stopImmediately()`** : `playing_ = false`, `readPos_ = 0`.
- **`setLooping(bool)`** / **`setSpeed(float)`** mettent à jour l'état ; `setSpeed` recalcule `increment_`.

> Sémantique noteOff fidèle à JUCE : `noteOff` sur la note d'un slot → `loopArmed_ = false` (la voix finit sa passe en cours puis s'arrête ; elle ne reboucle plus). `stopSampleOnNoteOff` était toujours `false` dans l'original ⇒ non porté.

### 6.2 HighPassChain (LowCut)

- 4 biquads RBJ high-pass (Q Butterworth `1/√2`), forme TDF2, cascadés, **un jeu par canal**.
- `setParams(sampleRate, freq, slopeIdx)` : `slopeIdx ∈ [0..3]` ⇒ `activeStages = slopeIdx + 1` (1→12, 2→24, 3→36, 4→48 dB/oct). Recalcule les coeffs RBJ et marque les étages au-delà de `activeStages` comme bypass (gain unité). **`setParams` recompute toujours les coefficients** (gotcha #5 du skill).
- Coefficients RBJ high-pass identiques à `juce::dsp::IIR::Coefficients<float>::makeHighPass` (même formule, même normalisation a0) pour rester fidèle.
- `freq` clampée `[20, 1000]` Hz comme l'original.

### 6.3 Sampler (gestionnaire de voix)

- `std::array<SampleVoice, 11>`, `baseNote = 60`, `killNote = 59`.
- `noteOn(note)` : si `note == 59` → `killAll()` ; sinon si `note ∈ [60..70]` → `voice[note-60].start()`.
- `noteOff(note)` : si `note ∈ [60..70]` → `voice[note-60].disarmLoop()`.
- `render(float* L, float* R, uint32_t frames)` : clear puis somme additive de chaque voix active.
- `setSpeedAll(speed)`, `setLoopingForSlot(i, bool)`, `killAll()`.
- Chargement : `loadSlot(i, decodedBuffer, fileSR, loop)` appelé hors RT.

## 7. Tests

### 7.1 Unitaires (plain C++ / CTest, zéro dépendance)

Même pattern que moses-dpf (`EXPECT_NEAR` macro, `main()` autonome) :

- **test_dsp_math** : `dbToGain(gainToDb(x)) ≈ x` ; `dbToGain(0) == 1` ; `dbToGain(-60) ≈ 0.001`.
- **test_highpass** : magnitude au point fc, atténuation en stopband, pente cumulée croissante de slope 0→3 ; étage bypassé = gain unité.
- **test_resampler** : ratio 1.0 ⇒ identité (≤ -120 dB) ; DC préservé ; un sinus à f Hz relu à ratio r ressort à `f·r` (vérif par énergie de bin FFT ou comptage de passages à zéro) ; pas de NaN.
- **test_audiofile** : décode des fixtures WAV (PCM16/24/float32), AIFF (PCM16/24), FLAC générées par `generate_fixtures.py` ⇒ échantillons connus à ±1 LSB ; mono⇒stéréo dupliqué ; rejet propre d'un fichier corrompu.
- **test_sample_voice** : `start()` puis rendu reproduit le buffer (speed 1) ; loop wrap rejoue depuis 0 ; one-shot s'arrête (`playing_==false`) en fin ; `setSpeed(2)` ⇒ longueur de lecture / 2.
- **test_sampler** : note 60 déclenche voix 0 et pas les autres ; note 59 coupe toutes les voix en cours ; entrée mono d'un slot ressort dupliquée stéréo.

### 7.2 Null-test analytique (remplace le A/B JUCE)

Justification : SampleTower est un instrument **sans entrée audio**, donc le harnais null-test « render le même wav dans les deux plugins » de moses-dpf ne s'applique pas. De plus le resampler diffère par conception (Catmull-Rom vs interpolateur JUCE), un A/B à speed≠1 serait structurellement non-nul.

À la place, `test_plugin_offline.cpp` charge un WAV connu dans le slot 0, envoie un noteOn (note 60) à la frame 0, **speed = 1.0**, LowCut OFF, gain 0 dB, rend N frames, et compare à la **référence analytique** = le WAV source lui-même. Acceptance ≤ -120 dB peak (l'interpolation cubique à phase entière est l'identité bit-near). C'est une garantie plus forte qu'un A/B entre deux resamplers.

La chaîne LowCut est validée séparément (§7.1 test_highpass) contre la magnitude analytique des biquads.

### 7.3 Fixtures

`test/fixtures/generate_fixtures.py` (stdlib pure) génère des WAV/AIFF déterministes (sinus + impulsion, 1 s, 48 kHz, mono et stéréo). FLAC/MP3 : si un encodeur (`flac`, `lame`) est dispo on génère, sinon le test concerné est `SKIP` (loggé, pas silencieux — cf. principe « no silent caps »).

## 8. Façade DPF & paramètres

`ParameterDefs.hpp` partagé plugin/UI :

```cpp
enum ParamId {
    kParamSpeed = 0,      // 0.1 .. 2.0,   def 1.0   (x)
    kParamGain,           // -60 .. 0,     def 0.0   (dB)
    kParamLowCutEnabled,  // bool,         def 1
    kParamLowCutFreq,     // 20 .. 1000,   def 30    (Hz, logarithmic)
    kParamLowCutSlope,    // 0..3 (4 choix), def 0
    kParamLoop1,          // bool, def 0
    /* ... LOOP_2 .. LOOP_11 ... */
    kParamCount           // = 16
};
```

- `initParameter` mirroir des ranges JUCE. `kParamLowCutFreq` : flag `kParameterIsLogarithmic` (≈ le skew 0.5 de l'original). `kParamLowCutSlope` : `kParameterIsInteger`, hints d'énumération. `kParamLoopN` & `kParamLowCutEnabled` : `kParameterIsBoolean`.
- `kParamLoopN` initialisés depuis le JSON au chargement, puis modifiables live (propagés au `Sampler`).
- **Cycle de vie** : décodage des samples (config JSON) dans le **constructeur** (hors RT, mais `getSampleRate()` invalide ici — gotcha #8). Les ratios de resampling et `HighPassChain.prepare` sont (re)calculés dans **`activate()`** où `getSampleRate()` est valide.
- **`run(outputs, frames, midiEvents, midiEventCount)`** :
  1. appliquer les changements de params en attente (speed, lowcut, loops) ;
  2. itérer les `MidiEvent` triés par `event.frame`, découper le rendu en sous-blocs entre events (déclenchement échantillon-précis), router noteOn/noteOff vers `Sampler` ;
  3. `Sampler.render` (mix additif) ;
  4. `HighPassChain` par canal si enabled (post-sum) ;
  5. appliquer le gain master.
  Allocation-free.

## 9. UI optionnelle (NanoVG, `SAMPLETOWER_BUILD_UI`)

Minimaliste, **param-backed only** : knobs Speed & Gain, toggle LowCut + freq + slope, 11 toggles Loop. Slots affichés comme « Slot N » (pas de nom de fichier : ce serait de l'état non-paramétrique, exclu par le choix « JSON only / WANT_STATE 0 »). Le **déclenchement reste MIDI-only** (boutons arcade) — l'UI n'injecte pas de notes. `rangeFor(paramId)` hardcode les ranges (gotcha #4 : l'UI ne peut pas lire les métadonnées `Parameter`).

## 10. CMake & intégration

- `CMakeLists.txt` sur le modèle moses : option `SAMPLETOWER_BUILD_UI` (ON par défaut, OFF pour Bela), `SAMPLETOWER_BUILD_TESTS`. `dpf_add_plugin(SampleTower TARGETS vst3 lv2 ...)`, `target_compile_definitions(... DISTRHO_PLUGIN_HAS_UI=1)` quand UI ON (gotcha #3). Include dirs : `plugin`, `dsp`, `io`, `third_party`.
- Bootstrap : `gh repo create LeoFabre/sampletower-dpf`, submodule sous `plugins/`, puis `git submodule add DISTRHO/DPF dpf` + `git submodule update --init --recursive` (gotcha #1 : pugl).
- Cross-build : `./cross-build-dpf-plugin.sh plugins/sampletower-dpf`. **Note** : le script hardcode `MOSES_BUILD_UI` dans `docker/scripts/build-dpf-plugin.sh` ; on en profite pour le rendre générique (dériver `<PLUGIN>_BUILD_UI` du dossier, ou passer l'option en argument) — refactor prévu par le skill « à faire au 2e portage ».
- Sushi : `bela-project/sushi-config-sampletower.json` sur le modèle de `sushi-config-moses.json`, `uid`/`name` = `SampleTower`. Comme c'est un instrument MIDI, la track devra router le MIDI d'entrée (à valider côté config Sushi : keyboard/MIDI routing).
- Déploiement : `./deploy-plugin.sh SampleTower --config bela-project/sushi-config-sampletower.json`, mesure RSS avant/après.

## 11. Risques & points ouverts

1. **AIFF maison** : pas de décodeur header-only éprouvé ; on écrit un lecteur PCM AIFF/AIFF-C minimal (big-endian, 16/24/32-bit + float). Couvert par `test_audiofile`. Si trop fragile, on peut dégrader l'AIFF en « non supporté » (loggé) sans bloquer le reste.
2. **Routing MIDI sous Sushi** pour un instrument : à confirmer (le préampli existant utilise surtout des effets). Peut nécessiter une track de type instrument / un mapping clavier dans la config Sushi.
3. **Chargement des samples au démarrage** : si un chemin du JSON est absent sur Bela, le slot reste vide (loggé, pas de crash). Les samples doivent être présents sur la cible (déploiement séparé, hors scope de ce port).
4. **Empreinte** : le delta RSS « hors samples » dépend surtout de la suppression du runtime JUCE ; les buffers samples eux-mêmes sont identiques entre les deux versions.
