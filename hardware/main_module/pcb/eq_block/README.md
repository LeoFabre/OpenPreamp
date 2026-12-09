# EQ trois bandes — PCB routé

Carte commune aux groupes **31/40/50 Hz**, **63/80/125 Hz** et **250/500/1 000 Hz**, à monter en trois exemplaires.

- **51 × 18 mm**, deux couches, trois potentiomètres Alps RK09L 10 kΩ au recto.
- **Tous les pots sont à cran central** (Alps **RK09L114001T**) : ce sont des bandes d'égaliseur, −12..+12 dB, 0 dB au milieu. Même dessin Alps que le RK09L1140A2U, donc même empreinte.
- Entraxe **18,65 mm** ; centres locaux (6,85 ; 6,25), (25,50 ; 6,25) et (44,15 ; 6,25) mm, origine KiCad en haut à gauche.
- J1 : JST-PH cinq broches au verso ; position existante **(34,195 ; 7,195) mm à −90° conservée**.
- Curseurs routés au recto en 0,35 mm, alimentation 3,3 V au verso en 0,50 mm et plan GND au verso.
- **17 segments, aucun via, aucune connexion restante.** ERC : 0 erreur/avertissement ; DRC : 0 violation et 0 divergence schéma–PCB.

Le contour existant de 51 × 18 mm est conservé. Les axes des potentiomètres ont été recalés de 0,25 mm vers le haut pour rejoindre les centres de façade ; leur espacement et leur orientation sont conservés. Les marges latérales de 0,60 mm autour des languettes correspondent aux zones EQ mises à jour lors du PCB deux bandes. Les trois emplacements de façade ont été comparés au PCB sauvegardé.

Le schéma conserve sa connectivité initiale : broche 1 des potentiomètres à GND, broche 3 au 3,3 V et broche 2 au curseur. Les origines/connexions ont été remises sur grille et des `PWR_FLAG` déclarent l’alimentation externe de la fille pour l’ERC. Le projet emploie les mêmes règles de carte que l’EQ deux bandes.

## Brochage

| J1 | Net local | Mère J26 | Mère J27 | Mère J28 |
|---|---|---|---|---|
| 1 | POT_EQ_1 / RV1 | POT_EQ_1 | POT_EQ_4 | POT_EQ_7 |
| 2 | POT_EQ_2 / RV2 | POT_EQ_2 | POT_EQ_5 | POT_EQ_8 |
| 3 | POT_EQ_3 / RV3 | POT_EQ_3 | POT_EQ_6 | POT_EQ_9 |
| 4 | +3V3 | +3V3 | +3V3 | +3V3 |
| 5 | GND | GND | GND | GND |

La mère CMS utilise du **JST-XH 2,50 mm**, cette fille du **JST-PH 2,00 mm** : prévoir des faisceaux XH↔PH avec correspondance des numéros. Contrairement à l’EQ deux bandes, **la broche 3 transporte ici un curseur**, pas la masse.

Le routage et les contrôles numériques sont terminés. La référence exacte, la hauteur des potentiomètres et le faisceau restent à confirmer sur l’assemblage réel avant fabrication.

## Revue et génération

Le dossier `review/` contient ERC, DRC, netlist, comparaison structurelle et vues PDF/PNG. Les vues verso sont vues depuis le dos de la carte. `structure.json` confirme les 14 pastilles connectées, les trois positions de façade, la correspondance avec la mère et la conservation de la netlist initiale.

```sh
# Avec le Python de KiCad (pcbnew), création dans un dossier séparé :
python3 hardware/common/kicad/tools/gen_eq_3band_pcb.py --output /tmp/eq3-review
# Après actualisation de la netlist et des rapports ERC/DRC du projet :
python3 hardware/common/kicad/tools/check_eq_3band_pcb.py
```

Le générateur refuse d’écraser un PCB existant. Pour les retouches ordinaires, modifier le PCB dans KiCad et relancer les contrôles ; les autres cartes, notamment l’EQ deux bandes, ne sont pas régénérées.

## Devis, 5 cartes, port France DDP (2026-09-30)

100 % traversant, pas d'assemblage. PCB 5 pcs : **JLCPCB 3,61 € (offre 2 couches)**, **PCBWay 5,00 $**. Port DHL DDP 19,46 €
(JLCPCB) / 29,58 $ DTP (PCBWay) par commande, à partager avec les autres cartes.

## Révision CEM (1er octobre 2026)

Spec `docs/superpowers/specs/2026-09-30-cem-pots-can-port-design.md` (§1–§2). C1–C3 : 100 nF **radial 2,54 mm** (`Capacitor_THT:C_Disc_D3.0mm_W1.6mm_P2.50mm`, Vishay K104K15X7RF5TL2 chez Mouser) à droite de chaque pot, injectés dans le schéma par `eq_add_pot_caps.py` (pots en `nexus:R_Potentiometer_MP`, pattes à GND). Carte toujours 100 % traversante, nue chez JLCPCB. Re-routée par `route_generic.py` (A* générique), `check_eq_3band_pcb.py` contrôle condensateurs, MP et curseurs.
ERC 0, DRC 0, non-connectés 0, parité 0 ; BOM/CPL et gerbers régénérés (`export_jlcpcb.py`, `export_fab.py`).
