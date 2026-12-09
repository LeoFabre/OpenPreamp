# VU master en stéréo sur vu_master + vu_booth, palette de la façade personnalisable — design

Date : 2026-11-14. Demandé par Leo. Statut : à approuver. Suite de
`2026-11-14-led-brightness-web-ui-design.md` (luminosité, arc-en-ciel, protocole v2).

## Intention

1. **Lire le master en stéréo sur la façade.** Aujourd'hui vu_master montre le niveau master (max L/R) et
   la GR de son limiteur, vu_booth le niveau booth et sa GR. Leo veut les deux cartes pour le master :
   L à gauche du bouton master, R à droite, la GR du limiteur master en bas des deux. Le booth n'a plus
   que sa petite LED (D37).
2. **Choisir les couleurs de la façade** depuis la web UI : vert, orange, rouge des VU, orange de la GR,
   et un blanc « clip » optionnel, en mode dernier segment ou barre entière.

## Décisions de Leo (2026-11-14)

- Répartition : **vu_master = L, vu_booth = R** ; sur chaque carte, rangée du **haut** (LEVEL) = niveau,
  rangée du **bas** (GR) = GR du limiteur master. Vérifié sur le PCB `vu_strip_rgb` : LEVEL D1–D18 à
  y = 17,5, GR D19–D36 à y = 26,5, D37 au-dessus ; Booth n'est pas retournée (seul son remplissage est
  inversé, `17 - segment`), donc les deux niveaux s'éloignent du bouton master : image stéréo.
- GR du limiteur booth : plus affichée sur la façade (reste dans la web UI). D37 = niveau booth.
- **Une palette pour toute la façade**, réglage d'appareil (mémorisé, hors presets), comme la luminosité.
- **Blanc clip paramétrable** : éteint / dernier segment / barre entière.
- **Les témoins suivent la palette** (vert, rouge, et blanc clip s'il est actif).
- Approche A : paramètres moteur (ci-dessous). B (palette du bridge + canal de contrôle dédié) et
  C (trame I²C de configuration séparée, perdue au redémarrage du Pico) écartées.

## Conception

### Paramètres moteur (`Params.h`, ajoutés avant `_COUNT`, AD-4)

| ParamId | Valeur normalisée | Défaut |
|---|---|---|
| `LED_COLOR_GREEN` | `rgb24 / 2^24` (exact en float : diviseur puissance de 2, rgb24 < 2^24) | `0x00FF00` |
| `LED_COLOR_AMBER` | idem | `0xFF6000` (l'ambre actuel, `b, 3b/8, 0`) |
| `LED_COLOR_RED` | idem | `0xFF0000` |
| `LED_COLOR_GR` | idem | `0xFF6000` |
| `LED_COLOR_CLIP` | idem | `0xFFFFFF` |
| `LED_CLIP_MODE` | 0 = éteint, 0,5 = dernier segment, 1 = barre entière (`toInt(n, 0, 2)`) | 0 |

`param_conv::ledColorRgb(float n) -> uint32_t` (non fini → défaut fourni, borné à `0xFFFFFF`) et
`ledColorNorm(uint32_t)` pour les défauts. Défauts = couleurs actuelles, clip éteint : sans réglage, la
façade ne change pas. **Aucun preset ne doit les stocker** (même règle que `LED_BRIGHTNESS`).

### Protocole v3 (`SurfaceProtocol.h`)

`NXS_PROTO_VERSION` 2 → 3, MeterFrame 24 → 40 octets :
`[0]` magic `[1]` version `[2]` seq `[3]` luminosité `[4..11]` Moses niveau/GR `[12]` master **L**
`[13]` master GR `[14]` master **R** `[15]` booth niveau (max L/R) `[16..21]` témoins `[22]` flags
`[23]` mode clip (0/1/2) `[24..38]` palette, 5 × R,G,B (vert, orange, rouge, GR, clip) `[39]` CRC-8.
Couleurs dans chaque trame : un Pico qui redémarre est à jour à la trame suivante.

### Moteur (`SurfaceLink.h`)

`SurfaceMeterInput` / `SurfaceMeterHold` : `masterPeakL`, `masterPeakR` séparés (crête max sur la
fenêtre, comme aujourd'hui), `masterGr`, `boothPeak` (max L/R). La GR booth sort de la trame.
Palette et mode clip lus par `hooks_.read` à chaque trame, comme la luminosité.

### Firmware (`render.c`, `main.c`)

- Master : LEVEL = L, GR = GR master. Booth : LEVEL = R (remplissage inversé inchangé), GR = GR master.
  D37 de Booth = niveau booth. Moses inchangés.
- Couleurs de la palette, × luminosité / 255. Zones inchangées (vert < 0,7, orange < 0,9, rouge).
- **Clip** : niveau ≥ 0 dBFS (octet ≥ `nxs_level_encode(0)`), tenu **1 s** après le dernier clip, par
  barre et par témoin. Dernier segment : le segment du haut de la barre en blanc clip. Barre entière :
  toute la barre allumée en blanc clip. Témoins : blanc clip dans les deux modes. Mode éteint : rien.
- Arc-en-ciel et mode autonome inchangés.

### Bridge

- Processeur `surface` : 6 paramètres de plus (positions 2..7), défauts au chiffre près.
- `surface.json` passe en `schema_version: 2` : `led_brightness`, `palette` (`green`, `amber`, `red`,
  `gr`, `clip` en `"#rrggbb"`), `clip_mode` (0/1/2). Un fichier v1 se lit (palette par défaut).
  Même écriture différée et atomique, mêmes règles (écritures utilisateur seulement), rejeu de chaque
  valeur à la connexion. Comparaison **exacte** pour les couleurs (un pas de bleu = 6·10⁻⁸, sous
  l'epsilon 10⁻⁶ du rejeu actuel).

### Web UI

Menu Réglages, section « Faceplate » : sous le curseur de luminosité, 5 sélecteurs de couleur
(`<input type="color">`), le mode clip (Off / Last segment / Full bar), et « Reset colours ».

## Vérification

Tests hôte : trame v3 (pack/unpack, v2 refusée), conversion couleur exacte aller-retour, rendu firmware
(L seulement sur vu_master, R seulement sur vu_booth, GR master sur les deux rangées du bas, D37 =
booth, palette appliquée × luminosité, clip dernier segment / barre entière / tenue 1 s / témoins),
bridge (`surface.json` v2, lecture v1, rejeu exact). Sur la façade : panoramique L/R visible, couleurs
qui suivent la web UI, clip sur un signal à 0 dBFS. Moteur et Pico déployés ensemble.

## Laissé au builder

Libellés exacts de la web UI ; structure interne du rendu du clip.
