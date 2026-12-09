# EQ deux bandes — PCB routé

Carte commune aux groupes **2 kHz / 4 kHz** et **8 kHz / 16 kHz**, à monter en deux exemplaires.

- **32,35 × 18 mm**, deux couches, trois composants traversants.
- Deux potentiomètres Alps RK09L 10 kΩ au recto, entraxe **18,65 mm**.
- **Tous les pots sont à cran central** (Alps **RK09L114001T**) : ce sont des bandes d'égaliseur, −12..+12 dB, 0 dB au milieu. Même dessin Alps que le RK09L1140A2U, donc même empreinte.
- J1 : JST-PH cinq broches au verso, dans l’espace entre les potentiomètres.
- Deux pistes de curseur au recto (0,35 mm), distribution 3,3 V au verso (0,50 mm) et plan GND au verso ; 15 segments, aucun via.
- ERC **0 erreur / 0 avertissement** ; DRC **0 violation, 0 connexion restante, 0 divergence schéma–PCB**.

Les axes restent aux positions exactes de la façade : centres locaux (6,85 ; 6,25) et (25,50 ; 6,25) mm, origine KiCad en haut à gauche. Les deux emplacements ont été vérifiés contre le générateur de façade.

Le premier contour théorique de 31,15 mm faisait arriver le cuivre des languettes de fixation exactement sur les bords. Une marge latérale de **0,60 mm par côté** a été ajoutée aux zones EQ (`eq_pcb_side_margin`) sans déplacer aucun axe de façade. Les cinq DXF EQ ont été mis à jour : 32,35 mm de large pour les deux bandes, 51 mm pour les trois bandes. Les 20 tests de façade et de cohérence des exports passent, y compris les marges de boîtier et l’absence de chevauchement entre cartes. Les autres PCB existants n’ont pas été déplacés ni régénérés.

## Brochage

| J1 | Net local | Mère CMS J29 — 2k/4k | Mère CMS J30 — 8k/16k |
|---|---|---|---|
| 1 | POT_EQ_1 / RV1 curseur | POT_EQ_10 | POT_EQ_12 |
| 2 | POT_EQ_2 / RV2 curseur | POT_EQ_11 | POT_EQ_13 |
| 3 | GND | GND | GND |
| 4 | +3V3 | +3V3 | +3V3 |
| 5 | GND | GND | GND |

Le schéma d’origine est conservé électriquement : broche 1 des potentiomètres à GND, broche 3 au 3,3 V. Seules la mise sur grille et les déclarations `PWR_FLAG` de l’alimentation externe ont été ajoutées pour nettoyer l’ERC.

La mère utilise du **JST-XH 2,50 mm**, cette fille du **JST-PH 2,00 mm** : prévoir un faisceau XH↔PH, avec correspondance 1→1, 2→2, etc. Le routage et les contrôles numériques sont terminés ; la référence exacte et la hauteur des potentiomètres ainsi que le faisceau restent à confirmer sur l’assemblage réel avant fabrication.

## Fichiers et vérifications

`review/` contient le schéma PDF, les vues recto/verso PDF et PNG, la netlist, les rapports ERC/DRC et le contrôle `structure.json`. Les vues verso sont vues depuis le dos de la carte.

```sh
# Avec le Python fourni par KiCad (module pcbnew), seulement si le PCB n’existe pas :
python3 hardware/common/kicad/tools/gen_eq_2band_pcb.py
# Exporter l’ERC et le DRC après toute modification, puis vérifier les artefacts :
python3 hardware/common/kicad/tools/check_eq_2band_pcb.py
```

Le générateur refuse tout écrasement du PCB. `--output /tmp/eq2-review` crée une copie de travail séparée. Le générateur de placement historique est également protégé contre l’écrasement d’un PCB existant ; ne pas régénérer cette carte avec un outil qui ne conserve pas les pistes.

Le vérificateur compare les nets réels du PCB à la netlist, à l’état du schéma lors de l’audit initial et aux broches des connecteurs de la mère CMS. Il vérifie aussi les axes mécaniques dans les deux emplacements et exige des rapports ERC/DRC propres, connexions comprises.

## Devis, 5 cartes, port France DDP (2026-09-30)

100 % traversant, pas d'assemblage. PCB 5 pcs : **JLCPCB 3,61 € (offre 2 couches)**, **PCBWay 5,00 $**. Port DHL DDP 19,46 €
(JLCPCB) / 29,58 $ DTP (PCBWay) par commande, à partager avec les autres cartes.

## Révision CEM (1er octobre 2026)

Spec `docs/superpowers/specs/2026-09-30-cem-pots-can-port-design.md` (§1–§2). C1–C2 : 100 nF radial 2,54 mm à droite de chaque pot (`eq_add_pot_caps.py`, pots `nexus:R_Potentiometer_MP`, pattes à GND). Traversante, nue. Re-routée par `route_generic.py` ; `check_eq_2band_pcb.py`.
ERC 0, DRC 0, non-connectés 0, parité 0 ; BOM/CPL et gerbers régénérés (`export_jlcpcb.py`, `export_fab.py`).
