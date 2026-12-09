# Chaînes LED WS2812B — contrat firmware (RGB-3, 30 septembre 2026)

Spec : `docs/superpowers/specs/2026-09-30-adressable-vu-status-leds-design.md`.
Source de vérité générée : [`led_chains.json`](led_chains.json), écrit par
`hardware/common/kicad/tools/check_led_chains.py` en suivant les nets réels (netlists KiCad de la
mère et des filles). Si ce fichier et cette page divergent, c'est le JSON qui a raison.

## Les six lignes

| ligne | GP | broche Pico | net mère | nappe(s) | LED | ordre |
|---|---|---|---|---|---|---|
| VU0 | GP2 | 4 | `VU0_DATA` → R601 → `VU0_DIN` | J10 (Moses 1) | 36 | D1…D36 de `moses_band_rgb/channel_map.csv` |
| VU1 | GP3 | 5 | `VU1_DATA` → R602 | J11 (Moses 2) | 36 | idem |
| VU2 | GP4 | 6 | `VU2_DATA` → R603 | J12 (Moses 3) | 36 | idem |
| VU3 | GP5 | 7 | `VU3_DATA` → R604 | J13 (Moses 4) | 36 | idem |
| VU4 | GP9 | 12 | `VU4_DATA` → R605 | J14 (Master) | 37 | `vu_strip_rgb/channel_map.csv` (D37 = statut, éteinte sur Master) |
| VU5 | GP15 | 20 | `VU5_DATA` → R606 | J15 (Booth) puis J20→J21→J22→J23→J24→J25 | **43** | 37 de Booth, puis Input A, B, C, D, FX A, FX B (une LED chacune) |

Implémentation (`firmware/control_surface/`) : **une seule state machine PIO alterne entre les six lignes**, et non
une par ligne, parce que can2040 prend un bloc PIO entier ; une trame complète prend 6,7 ms, ce qui tient dans le 60 Hz.

Chaque ligne est du WS2812 à 800 kbit/s, **avec le timing de la fiche Worldsemi
WS2812B-2020-V6** (LED depuis le 5 octobre 2026) : T0H 0,22–0,38 µs, T1H 0,58–1,0 µs, T0L 0,58–1,0 µs,
T1L 0,58–1,0 µs, période ≥ 1,25 µs. **À programmer : bit 0 = 0,30 haut / 0,95 bas, bit 1 = 0,65 haut /
0,60 bas** (1,25 µs), reset ≥ 280 µs ligne basse (on prend 300). Attention : le timing de l'ancienne
XL-3210 (bit 1 = 0,90 haut / 0,35 bas) est **hors tolérance** pour cette LED (T1L ≥ 0,58). Ces bornes
sont dans `led_chains.json` (`timing_us`, min / max / typ). Trame par LED : **24 bits,
ordre G R B, poids fort en tête** (fiche WS2812B-2020-V6 p. 6). Les six lignes sont émises l'une après
l'autre : 43 LED × 30 µs = 1,3 ms pour la plus longue.

## Index et segments

`channel_map.csv` (colonnes `index, led, bar, segment`) donne pour chaque position de la chaîne la
LED, sa barre et son segment :

- **Moses** : index 0–17 = barre LEVEL, segment 0 (bas de la façade) → 17 (haut) ; index 18–35 =
  barre GR, segment **17 → 0** (la chaîne redescend). `segment` est l'indice façade, pas l'index.
- **Master / Booth** : index 0–17 = LEVEL segment 0 (près du bouton) → 17 ; index 18–35 = GR
  segment 17 → 0 ; index 36 = D37, statut Booth (`bar = status`). Master monte D37 aussi et la
  laisse noire. L'inversion visuelle Booth (`17 - segment`, `assembly_variants.json`) reste
  du ressort du firmware.
- **Statut Input/FX** : index 37–42 de la ligne VU5 = Input A, B, C, D, FX A, FX B.

## Courant, tension, démarrage

- **LED : Worldsemi WS2812B-2020-V6** depuis le 5 octobre 2026 (la XL-3210 d'avant était une LED à vue
  latérale). **12 mA par canal**, constant ; 36 mA par LED blanche, < 1 µA au repos. Budget par carte
  dans `power_budget.json` (1,30 A pour 36 LED blanches) ; **l'instrument entier fait 224 LED, soit
  ≈ 8,1 A toutes blanches** (`instrument_5v_current_a_white` dans `led_chains.json`). Ce cas n'existe qu'en
  mire de test : le VU à pleine luminosité, tout allumé (vert et rouge = 1 canal, ambre = 2), tire
  ≈ 3,4 A, ≈ 3,7 A avec le reste de la mère. Le 5 V vient d'un **Mean Well SD-50A-5 (12 → 5 V 10 A)** derrière le bloc externe 12 V (GST60A12), le
  fusible réarmable de la mère F1 tient 5 A. **Le firmware calcule la somme des consignes de la trame
  (Σ R+G+B / 255 × 12 mA) et réduit la luminosité globale pour rester sous 4,5 A** : une mire « tout
  blanc » ou un bug ne doit pas faire déclencher F1 ni la protection de l'alimentation (qui, elles,
  protègent le matériel si le firmware se trompe).
- Entrée DIN : VIH = 0,55 VDD = 2,75 V à 5 V. Le Pico attaque en 3,3 V à travers 100 Ω, sur 20–40 cm de
  nappe : marge 0,55 V, à confirmer au banc à l'oscilloscope sur la première LED de la nappe la
  plus longue (risque 4.1 du spec).
- **Séquence d'alimentation, surveillée en continu** : une DIN à 3,3 V sur une LED dont VDD est à
  0 V viole la limite absolue VDD + 0,5 V de la fiche. Les six lignes restent en sortie basse
  tant que `SENSE_5V` (GP28 / ADC2, pont R501 100 k / R502 10 k, C502 1 nF) lit moins de 0,39 V
  (soit +5 V < 4,3 V ; 484 sur 4095 à 3,3 V de référence). **Dès que le seuil est franchi, une trame
  noire immédiate** sur les six lignes (la fiche ne documente pas de reset à la mise sous tension,
  spec §4). **À la perte du 5 V, retour aux lignes basses** : le Pico peut rester alimenté par l'USB à
  travers D1 (bloqueur de retour) alors que les LED ne le sont plus, donc la surveillance ne
  s'arrête jamais (spec §2.6).

## Ce qui n'existe plus

I²C1 / TCA9548A / IS31FL3236A / PCA9685 / `VU_SDB` / `STATUS_OE_N` / `DISPLAY_*`. Tout le pilotage
lumière est : six GPIO, une state machine PIO, `led_chains.json`.

## Port CAN : TERM_IN / TERM_OUT (révision CEM, 1er octobre 2026)

La terminaison du bus ne dépend plus du firmware : le bloc port CAN de la mère (feuille `can_port`, XLR5 de panneau
câblées sur J3 CAN IN / J4 CAN OUT) enclenche son 120 Ω sur un port **quand aucun câble n'y est branché** (détection
par la broche 5 des XLR, comparateur LM393). Le Pico ne fait que lire l'état :

| Pico | net | sens |
|---|---|---|
| GP12 (broche 16) | `TERM_IN` | **bas = port IN vide = terminé** ; haut = câble présent (ligne tirée à 3,3 V par R301, tirée à GND par Q303) |
| GP13 (broche 17) | `TERM_OUT` | idem pour le port OUT (R302) |
| GP14 (broche 19) | — | ex-`TERM_EN`, plus rien (NC) : ne pas le piloter |

Entrées seulement, sans pull interne nécessaire (pull-up matériel 10 k). Un module seul lit les deux lignes
basses ; un module en bout de chaîne une basse et une haute ; un module au milieu deux hautes. Si les deux
lignes sont hautes sur un module **et** que le bus ne répond pas, soupçonner un câble femelle-femelle
(hors standard DMX) : les deux ports se croient vides des deux côtés.

