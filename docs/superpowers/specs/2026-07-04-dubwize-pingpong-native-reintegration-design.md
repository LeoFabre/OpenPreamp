# Dubwize ping-pong / double echo stéréo — réintégration dans le moteur natif — design

**Date:** 2026-07-04
**Cible:** `native-preamp/` (moteur Bela natif) + `webapp/` (bridge + SPA)
**Référence:** `../DubwizeEcho` (JUCE original), `plugins/dubwize-echo-dpf/` (port DPF, référence seulement)

---

## 1. Contexte & objectif

Lors du portage JUCE → DPF (stack Sushi), la feature **double echo stéréo (ping-pong)** a été
simplifiée pour optimiser le CPU : le commit DPF `d50727b` ("3 engines → 1") a remplacé les trois
`DelayProcessor` parallèles par un **morph** sur un seul engine. Ce morph est bit-identique à JUCE
**à pingPong=0** mais **pas iso à pingPong>0** (il perd le second tap `time2` et le blend
`0.5·(ppA+ppB)`).

La stack a depuis basculé sur le **moteur Bela natif** (sushi + les plugins DPF sont hors stack,
gardés en référence). Or le natif n'a **jamais** eu le ping-pong — ni la version JUCE 3-engines, ni
même le morph DPF. Le paramètre `pingPong` n'existe pas côté natif ; seule une constante orpheline
`DEFAULT_PING_PONG_PCT = 0.0f` traîne dans `DubwizeConstants.h`.

Le moteur natif tournant maintenant sur un cœur isolé sans contrainte CPU, l'objectif est de
**réintégrer la version fidèle 3-engines de JUCE** (pas le morph DPF), pour être **iso** avec le VST
original.

### État des lieux (les 3 codebases)

| Codebase | Ping-pong |
|---|---|
| **JUCE** `../DubwizeEcho` | 3 engines : `delayProcessor` (stéréo full) + `ppDelayA` (mono→L, cf=100 %, timeLink=true, **time1**) + `ppDelayB` (mono→L, cf=100 %, timeLink=true, **time2**). Blend `out = (1-pp)·normal + pp·0.5·(ppA+ppB)` (`PluginProcessor.cpp:243-253`). |
| **DPF** `plugins/dubwize-echo-dpf` | 1 engine + morph (mono-sum input + crossFeed lerp). Bit-identique à pp=0, **non iso** à pp>0 (perd le 2e tap). Réf. seulement. |
| **Natif** `native-preamp` | 1 seul `dubwize_.process()`. **Aucun ping-pong** (pas de ParamId). DSP de la voix déjà iso JUCE (dual-time par canal + crossFeed). |

Le DSP de la voix (`native-preamp/dsp/dubwize/DubwizeEngine.hpp`) est de la même lignée que le JUCE
`DelayProcessor` — il gère déjà le dual-time par canal (`delay[NUM_CHANNELS] = {time_smpls,
time2_smpls}`, `DubwizeEngine.hpp:191`) et la matrice crossFeed self/cross. **Seule la couche
d'orchestration 3-engines manque.**

---

## 2. Décisions (validées)

- **Approche : 3-engines fidèle** (iso JUCE), pas le morph DPF.
- **Périmètre : DSP natif + webapp** (bout-en-bout, avec le knob).
- **Knob Ping-Pong dans la section "Echo"** de la vue principale (près de Cross Feed / Time 2).
- **Correction de la divergence time2 × beatMultiply** pour être vraiment iso (cf. §6).
- **Engines pp toujours processés** chaque bloc (comme JUCE, inconditionnel) — pas de gate à pp=0.

---

## 3. Nouveau paramètre `DUBWIZE_PING_PONG`

- **`native-preamp/Params.h`** : ajouter `DUBWIZE_PING_PONG` **à la toute fin de l'enum `ParamId`**
  (juste avant `_COUNT`, après `MASTER_CLIP_CEILING`) — **PAS** au milieu après `DUBWIZE_EFFECTS_ROUTING`,
  sinon tous les ordinaux Moses/FX (u16≥192) se décalent. C'est la convention des params récents
  (`FX_BIGKNOB_BYPASS`, `MOSES_BYPASS`, `METER_TAP_PRE`…) : « appended at the end so existing ordinals
  hold ». Le bridge régénère ses u16 depuis cet enum via `build.rs` (single source of truth).
- Mapping : `inline float toDubwizePingPong(float n) { return n * 100.f; }  // 0..100 %`.
- **`defaultNorm()` switch** : ajouter `case P::DUBWIZE_PING_PONG: return 0.0f;` (= `DEFAULT_PING_PONG_PCT`,
  off par défaut, comme JUCE). Le switch est `-Wswitch`-protégé : tout nouveau ParamId doit y avoir un case.
- **`setParam`** : `case P::DUBWIZE_PING_PONG: dubPpValue_ = norm01; break;` — stocké **0..1**, lu par
  bloc pour le poids de blend. **Pas de dirty flag** (ne modifie pas les params des engines).

---

## 4. Deux engines supplémentaires (`InputCore`)

- Membres : `dubwize::DubwizeEngine dubPpA_, dubPpB_;` (à côté de `dubwize_`).
- `prepare()` (~ligne 150) : `dubPpA_.prepare(...)` et `dubPpB_.prepare(...)` avec les mêmes
  arguments que `dubwize_.prepare((double)fs, (int)kMaxBlock)`.
- Buffers scratch (membres, pas d'alloc RT) :
  `float dubPpAL_[kMaxBlock], dubPpAR_[kMaxBlock], dubPpBL_[kMaxBlock], dubPpBR_[kMaxBlock];`
- **Membre** `float dubPpValue_ = 0.f;` (0..1) + raw time2 `float dubTime2Ms_ = toDubwizeTime(0.04952f);`
  (≈ 101 ms, = défaut norm de `DUBWIZE_TIME2` ; `applyDefaults` le réécrit de toute façon au boot).

Les deux pp-engines sont **toujours** processés chaque bloc (leurs lignes à retard restent chaudes →
pas de swell quand on monte le knob). ×3 CPU sur le Dubwize, assumé.

---

## 5. Sync des params (bloc dirty, `InputCore.h` lignes 903-910)

```cpp
if (dubDirty_) {
    dubwize_.setDelayParameters(dubDP_);
    // Ping-pong A : time1, cf=100 %, timeLink=true (les 2 canaux sur time1)
    auto ppA = dubDP_; ppA.crossFeed_pct = 100.f; ppA.timeLink = true;
    dubPpA_.setDelayParameters(ppA);
    // Ping-pong B : time2, cf=100 %, timeLink=true (les 2 canaux sur time2)
    auto ppB = dubDP_; ppB.crossFeed_pct = 100.f; ppB.timeLink = true;
    ppB.time_ms = dubDP_.time2_ms;
    dubPpB_.setDelayParameters(ppB);
    dubDirty_ = false;
}
if (dubEPDirty_) {
    dubwize_.setEffectsParameters(dubEP_);
    dubPpA_.setEffectsParameters(dubEP_);
    dubPpB_.setEffectsParameters(dubEP_);
    dubEPDirty_ = false;
}
```

`timeLink=true` force les 2 canaux de chaque pp-engine sur son time unique (ppA=time1, ppB=time2) ;
`crossFeed=100 %` fait rebondir chaque répétition L↔R. Iso JUCE (`PluginProcessor.cpp:175-188`).

---

## 6. Fix time2 × beatMultiply (iso + aligne le Delay LED webapp)

**Divergence existante** : le natif stocke `dubDP_.time2_ms = toDubwizeTime(norm01)` **brut**
(`InputCore.h:819`), sans beatMultiply. Or JUCE fait `effectiveTime2 = time2Raw × beatMultiply`
appliqué au **moteur normal** (`PluginProcessor.cpp:126,146`) **et** à ppB. De plus le Delay LED de
la webapp affiche **déjà** `time2 × beatMult` (`EchoDelayLed.tsx:89`) — donc l'affichage est
actuellement désynchronisé de l'audio.

**Correction** :
- Membre raw `float dubTime2Ms_` (init ≈ 101 ms, cf. §4).
- `case P::DUBWIZE_TIME2:` → `dubTime2Ms_ = toDubwizeTime(norm01); recomputeDubTime();` (au lieu
  d'écrire directement `dubDP_.time2_ms` avec `dubDirty_=true`).
- Dans `recomputeDubTime()`, ajouter (à côté du calcul de `dubDP_.time_ms`) :
  ```cpp
  float t2 = dubTime2Ms_ * dubBeatMult_;
  dubDP_.time2_ms = t2 < 1.f ? 1.f : (t2 > 2000.f ? 2000.f : t2);
  ```
  **beatMult seulement, pas de tap** — comme JUCE (`effectiveTime2 = time2Raw × beatMultiply`, le
  tap-tempo n'affecte que time1).

Effet : moteur normal (canal R en timeLink off) **et** ppB deviennent iso ; le Delay LED webapp
reflète enfin l'audio.

---

## 7. Blend dans le bloc de process (`InputCore.h` ~ligne 1194)

Remplacer le `dubwize_.process(echoBuf, 2, frames)` isolé par :

```cpp
float* echoBuf[2] = { echoBusL, echoBusR };
if (dubDelayEnabled_) {
    // mono-sum de l'input dry (AVANT que dubwize_ mute le buffer in place) — iso JUCE
    for (unsigned i = 0; i < frames; ++i) {
        const float m = 0.5f * (echoBusL[i] + echoBusR[i]);
        dubPpAL_[i] = m; dubPpAR_[i] = 0.f;
        dubPpBL_[i] = m; dubPpBR_[i] = 0.f;
    }
    dubwize_.process(echoBuf, 2, (int)frames);          // normal, in place
    float* ppA[2] = { dubPpAL_, dubPpAR_ }; dubPpA_.process(ppA, 2, (int)frames);
    float* ppB[2] = { dubPpBL_, dubPpBR_ }; dubPpB_.process(ppB, 2, (int)frames);
    const float pp = dubPpValue_;
    if (pp > 0.f) {
        const float keep = 1.f - pp, half = pp * 0.5f;
        for (unsigned i = 0; i < frames; ++i) {
            echoBusL[i] = keep * echoBusL[i] + half * (dubPpAL_[i] + dubPpBL_[i]);
            echoBusR[i] = keep * echoBusR[i] + half * (dubPpAR_[i] + dubPpBR_[i]);
        }
    }
}
// Le tanh de sécurité existant tourne ensuite sur le résultat blendé — iso JUCE (tanh APRÈS blend).
```

---

## 8. Webapp

- **`webapp/backend/src/graph_model.rs`** :
  - Déclaration : ajouter `p_dk(32, "Ping Pong", "%", 0.0, E::DUBWIZE_PING_PONG, DomainKind::Pct100)`
    après `Effects Routing` (dernier param Dubwize = index positionnel `31`).
  - La **déclaration `p_dk` suffit** : le mapping nom→engine_id est dérivé de la liste `p_dk`
    (`ParamInfo.engine_id`). Les listes à graph_model.rs ~1501/1536 et sushi_compat.rs ~1447 sont des
    **spot-checks de test** (`#[test]`), non exhaustifs — pas besoin d'y ajouter "Ping Pong" (optionnel).
  - `E::DUBWIZE_PING_PONG` est **auto-généré** par `build.rs` depuis `Params.h` (`mod engine_id` =
    `include!(OUT_DIR/engine_param_ids.rs)`) — **aucune** édition manuelle d'enum Rust ; il suffit de
    rebuild le bridge après le changement Params.h.
- **`webapp/frontend/.../EchoModule/EchoContents.tsx`** : ajouter dans la section "Echo", près de
  Cross Feed : `<EchoKnob label={'Ping Pong'} parameterName={'Ping Pong'}/>`.
- **Redeploy SPA obligatoire** après tout changement frontend (cf. mémoire
  `spa-redeploy-after-frontend-changes`) — pas seulement le binaire bridge.

---

## 9. Divergences hors périmètre (notées, non traitées)

- **Routing INPUT** : le natif n'implémente que le routing Wet. Si Input est câblé un jour, l'ordre
  input-fx vs mono-sum devra suivre JUCE (input-fx sur le buffer avant le mono-sum des pp-engines).
- **Noise non-déterministe** : déjà documenté (§6.4 du design de port JUCE→DPF) ; exclu des null-tests.

---

## 10. Tests & validation

- **Régression host** : étendre `tools/regression/render_dubwize.cpp` (+ harness `harness_dubwize.hpp`) :
  - preset **pp=0** → **bit-identité** vs baseline actuelle (garde-fou : le chemin par défaut ne bouge pas,
    modulo le fix time2×beatMult qui n'affecte que time2 en timeLink off / beatMult≠1).
  - preset **pp=100 %** avec time1≠time2 → vérifier deux trains d'écho (time1 & time2) alternant
    L→R→L→R avec la décroissance feedback.
- **Bench device** : `nexus-utils/bench-native.sh` — confirmer **0 underrun** avec le ×3 Dubwize sous
  `-p16` (0 underrun non négociable — cf. mémoire `never-accept-live-glitch`).
- **Vérif device avant deploy** : diff `Params.h` / engine du device (il peut tourner une branche
  feature en avance — cf. mémoire `device-may-run-feature-branch-check-before-deploy`).
