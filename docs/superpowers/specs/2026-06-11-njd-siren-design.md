# NJD-Style Dub Siren — DPF Plugin Design

**Date**: 2026-06-11
**Source**: YouTube « le son de sirène analo avec un wavetable !!! » (zmCO6T_ksno) — analyse
de la recette Ableton Wavetable pour retrouver le grain de la sirène NJD, transposée en DSP natif.
**Repo**: `plugins/njd-siren-dpf` (nouveau, même modèle que `dubwize-echo-dpf`).

## Ce que dit la vidéo (résumé technique)

1. Oscillateur **pulse** (wavetable « Pulse Width Detune »), mono, enveloppe d'ampli
   sustain plein / attaque & release courtes.
2. Pitch modulé par **LFO1 + LFO2 + Env2** (matrice : LFO1 100 %, LFO2 100 %, Env2 ~18 %).
3. **LFO1** : forme sélectionnable (sine/tri/saw/square), morph « shape », rate 1–15 Hz,
   **phase offset 180°** (la note démarre sur le front descendant).
4. **Macro Pitch couplée** : monte la transposition ET la profondeur du LFO1
   (15 % → 20 % de la pleine échelle quand le pitch monte — comportement observé sur la NJD :
   plus le pitch est haut, plus l'excursion du LFO est large).
5. **Global Amount** 0–200 % : multiplie toute la modulation de pitch (lasers, lick shots).
6. **Attack** (Env2) 0–800 ms : rampe de pitch à l'appui (lick shot).
7. **Le grain NJD** : couche dupliquée **phase inversée + retard 1–2 ms** sommée à la source
   → annulation de phase type comb qui suit l'oscillateur. Émule le temps de décharge du
   condensateur au reset du transistor dans le circuit analogique (creux mobiles dans le
   spectre, observés au spectroscope vs la NJD réelle).
8. Post-FX : **saturation tube** (drive léger), **peak résonant ~12 kHz** caractère MS-20
   (« scintillant »), **high-pass ~100 Hz**.
9. L'écho du rack Ableton n'est **pas** repris : sur le préampli, la sirène alimente les
   chaînes d'écho existantes (Dubwize / send reverb).

Côté circuit réel (mesuré sur la NJD de Leo, multimètre en main ; la référence à un schéma tiers d'origine a été retirée le 2026-10-29) : LFO = astable 2 transistors
carré remis en forme en « triangle inégal », osc principal carré dont la largeur d'impulsion
bouge avec la modulation — cohérent avec le choix pulse + comb.

## Architecture DSP — v3 : modèle circuit (2026-06-12)

> v1/v2 (recette Ableton : pulse PolyBLEP + comb inversé 1–2 ms + enveloppes) est
> **remplacée** par un modèle du circuit réel (relevé sur la NJD de Leo).
> Les notches mobiles du spectre viennent du **duty cycle de la pulse** (|sin(πk·d)|),
> pas d'un comb : les deux moitiés de l'astable sont modulées différemment, le duty
> dérive en continu. Le comb, le peak 12 kHz, l'attack artificielle et le LFO2 sont
> supprimés.

```
Osc principal = astable 2 transistors (C=10n, R = échelle TONE 470k/220k/100k)
  demi-période t = R·C·ln((Vm + Vcc − 1.3)/(Vm − 0.65)), Vm propre à CHAQUE moitié
  Vm < 0.65 V → la demi-période diverge → CALAGE → silence (après DC-block)
LFO = astable identique (C=10µ, R = échelle SPEED 47k/22k/10k → 1.5/3.3/7.2 Hz)
  carré brut → D4/R22 (τ≈0.1 s) charge C5 (100µ) ; décharge R23/R24 (knob discharge)
  → « triangle asymétrique irrégulier » = tension C5 = shaped LFO
MODE (S4) route les sources sur les moitiés (A,B) :
  1 = shaped/fixe (wail, duty dérive)   2 = carré/fixe (two-tone à TROUS — carré
  bas = 0 V = calage)   3 = shaped/carré (chaos)   4 = fixe/fixe (note ~330 Hz @TONE 2)
Boutons : TRIG et rocker = LE MÊME organe, câblés sur le header SIREN ON du rail
  V+ (alim pure, momentané vs latché — aucun slam) ; TONE = BP2/S1 : charge rapide
  de C5 (τ≈0.1 s) + blocage du carré LFO via D3 → note stable en haut tant que tenu ;
  SIREN = BP1/S2 : charge lente via R25 (τ = knob charge ≈ 1 s) → wind-up.
  Le routage fixe D1/D2 = position 4 du MODE uniquement.
Power : rocker OU TRIG tenu UNIQUEMENT (le switch est dans le rail V+) ; TONE et SIREN seuls sont muets, comme le vrai. Coupure = rampe 2 ms (de-click). AUCUNE enveloppe :
  avec rocker ON, relâcher TRIG laisse la queue descendante (décharge C5) jusqu'au
  calage — le « siren fall » authentique. SPEED OFF = LFO figé : l'unité s'étouffe
  au repos et se joue aux boutons.
Sortie : ±1 BLEP → ×rampe → 2× HP one-pole 106 Hz (C9/R26, C8/R27) → LP 6 kHz
  (arrondi des fronts) → drive tanh (extra) → volume → somme sur le passthrough.
LED (T5) : suit la tension C5 (le sweep), pas l'audio — comme le circuit.
```

- **2 in / 2 out passthrough**, **pas de MIDI input** : inchangé (boutons = params
  bool mappés CC→param dans sushi / webapp).
- `amount` (extra, 0–200 %) : met à l'échelle Vm autour de 4.5 V — à 100 % = circuit ;
  <100 % adoucit (le two-tone perd ses trous), >100 % exagère (cale plus tôt, crie).

## Façade (v2 — alignée sur le panneau NJD réel, photo fournie le 2026-06-11)

Les paramètres exposés reproduisent la façade matérielle ; l'UI NanoVG (optionnelle,
`SIREN_BUILD_UI`, OFF pour le cross-build Bela) la rend à l'identique :

- Ligne 1 : **TONE** (sélecteur 3 pos → pitch01 {0.30, 0.55, 0.80}),
  **MODE** (4 pos → onde/shape du LFO1 : tri / saw / square / tri clippée),
  **SPEED** (1/2/3/OFF → 2/5/11 Hz, OFF = pas de sweep)
- LED centrale allumée par le signal (output param `outLevel`, peak post-volume)
- Ligne 2 : **VOLUME**, pushbuttons **TONE** (note fixe), **SIREN** (wind-up ~700 ms,
  le « chargement lent » du LFO du circuit), **TRIG** (instantané),
  rocker **OFF/ON** = TRIG latché (`hold`)

Les réglages fins (attack, amount, lfo2*, flavor, flavorTime, drive, sparkle) restent
des params hôte/webapp, hors façade.

## Paramètres (DPF, ordre figé)

| symbol | nom | plage | déf | note |
|---|---|---|---|---|
| tone | Tone | 1/2/3 | 2 | échelle S5 : 470k/220k/100k |
| mode | Mode | 1/2/3/4 | 1 | routage S4 : wail / two-tone / chaos / fixe |
| speed | Speed | 1/2/3/OFF | 2 | échelle S3 : 1.5/3.3/7.2 Hz, OFF = LFO figé |
| volume | Volume | −60..+6 dB | −6 | |
| toneBtn | Tone Button | bool | 0 | BP2/S1 : charge rapide C5 + hold LFO (note) |
| sirenBtn | Siren Button | bool | 0 | BP1/S2 : charge lente C5 (R25) |
| trigger | Trigger | bool | 0 | alim momentanée (rail SIREN ON) |
| hold | Hold | bool | 0 | rocker = trigger latché (bit-identique) |
| charge | Charge | 0.1..4 s | 1 | τ R25·C5 (wind-up SIREN) |
| discharge | Discharge | 0.2..8 s | 2 | τ R23/R24·C5 (chute manuelle/OFF) |
| amount | Mod Amount | 0..200 % | 100 | échelle de Vm autour de 4.5 V |
| drive | Drive | 0..12 dB | 4 | drive tanh post (hors circuit) |
| ledLevel | LED Level | 0..1 (out) | — | tension C5 normalisée → LED |

Fixes (non exposés) : Vcc 9 V, Vbe 0.65 V, C osc 10 n, C5 100 µ, τ charge auto
0.1 s (D4/R22), rampe power 2 ms, HP 106 Hz ×2, LP 6 kHz.

## Découpage

- `dsp/SirenEngine.hpp` — moteur autonome testable hors DPF (comme `DubwizeEngine`).
- `plugin/ParameterMetadata.hpp` — table de params, même format que Dubwize.
- `plugin/SirenPlugin.{hpp,cpp}` — façade DPF headless, VST3 (+LV2), pas d'UI v1.
- `test/` — tests offline : gate on/off, finitude, notches du comb, env de pitch.

## Hors scope v1

Presets, écho intégré, MIDI, wavetable « pulse width detune » fidèle
(le PolyBLEP pulse + comb couvre le caractère ; à affiner à l'oreille vs la vraie NJD).
