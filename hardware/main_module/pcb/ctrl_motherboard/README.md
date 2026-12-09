# ctrl_motherboard — carte mère de contrôle du Main Module

Hub actif du Main Module : héberge le **Pi Pico** (hôte RP2040), l'arbre de mux de pots,
les **7 drivers LED MAX7219N** chaînés en SPI, le transceiver CAN et toutes les nappes vers
les cartes filles passives de la façade. **THT uniquement** — reproductible sur perfboard.
Carte **182 × 114 mm** (coins arrondis R5, **4 couches**), 4 trous M3, montée à plat au sol du boîtier ; l'**USB du Pico
affleure le bord droit** (mises à jour firmware sans démontage).

## Architecture (schéma : 5 feuilles hiérarchiques)

- `pico_mux` — Pico + 9× CD4051BE : arbre 2 niveaux, 64 pots → GP26/ADC0 (sél. L1 GP6/7/8
  partagée, L2 GP16/17/18) ; le 65e pot (booth) → GP27/ADC1 en direct.
- `max7219_chain` — 7× **HGSEMI MAX7219N** (DIP-24, LCSC C492111) en daisy-chain SPI
  (GP2/3/5) derrière un level-shifter **SN74AHCT125N** (3.3 V → 5 V, VIH 3.5 V respecté).
  RSET 10k par driver (**placeholder — recaler sur le budget courant LED**).
- `module_connection` — SN65HVD230 (adaptateur SOIC→DIP-8) sur GP10/11, 2 ports CAN
  Micro-Fit avec auto-terminaison 120 Ω (2N7000, TERM_EN GP14, DETECT GP12/13),
  QWIIC→Bela (JST-XH, I2C0 GP0/1, **VCC volontairement non connecté** — double alim 3V3).
- `power_regulation` — bornier 5 V (J1), PWR_FLAG, bulk 2×100 µF + 10 µF.
- `idc_headers` — toutes les nappes (ci-dessous).

## Nappes & connecteurs (1 câble par carte fille, rubans droits)

| Conn. | Type | Vers | Pinout (voies du ruban) |
|---|---|---|---|
| J10-J13 | IDC 2×10 (20 voies) | moses_band 1-4 | 1-6 `SEG_A..F` · 7-12 `DIG_0..5` · 13 GND · 14-18 pots 1-5 · 19 kill toggle · 20 +3V3 — **matrice VU 6×6** (36 LEDs, scan-limit 6, duty 1/6) |
| J14 | IDC 2×10 | vu_strip master | 1-12 idem (6×6) · 13 GND · 14 pot master · 15 +3V3 · 16-20 GND |
| J15 | IDC 2×10 | vu_strip booth | 1-12 idem · 13 GND · 14 pot booth · 15 `ST_SEG_G` · 16 `ST_DIG_0` (LED statut) · 17 +3V3 · 18-20 GND |
| J20-J23 | IDC 2×5 | input_strip A-D | 1-6 pots 1-6 · 7 `ST_SEG_A..D` · 8 `ST_DIG_0` · 9 +3V3 · 10 GND |
| J24/J25 | IDC 2×4 | fx_returns A/B | 1-3 pots · 4 `ST_SEG_E/F` · 5 `ST_DIG_0` · 6 +3V3 · 7-8 GND |
| J26-J30 | JST-XH 5p (mère) ↔ **JST-PH 5p (fille)** | eq_block ×5 | 1-3 pots (1-2 + GND sur les zones à 2) · 4 +3V3 · 5 GND — loom mixte serti |
| J1 | bornier à vis **5.08 mm générique** (KF301/DG301/Phoenix MKDS) | PSU 5 V externe | +5V / GND |
| J2 | JST-XH 4p | Bela (QWIIC) | GND · **nc** · SDA · SCL (câble XH↔QWIIC custom) |
| J3/J4 | **JST-XH 4p** (comme J2) | bus CAN daisy | CANH · CANL · GND · DETECT (pontée à GND dans la fiche ; twister CANH/CANL) |

**Les 6 nappes VU sont IDENTIQUES (rubans droits 20 voies)** — un seul modèle de câble.
**Côté filles** : un seul connecteur par carte, validé géométriquement par
`hardware/common/kicad/tools/connector_fit_search.py` (placements choisis : moses **vertical 90°** dans le couloir central · inputs **verticaux** centrés entre fx a/fx b · returns centrés entre low cut/high cut · master/booth/EQ à plat,
pots RK09L horizontaux partout ; voir la table en tête de l'outil ; **keep-out replis boîtier
12 mm haut/bas de façade**, gaté par `test_pcb_zones_clear_the_enclosure_folds`). Fiches filles sans
détrompeur là où c'est un pin header : **marquer la voie 1 en sérigraphie**.

## Implantation (2026-07-17)

Regroupée par fonction : **Pico en haut-gauche, USB affleurant le bord haut**, juste à droite
de J1-J4 (alim/QWIIC/CAN, bord gauche) ; **ICs au nord** (rangée 7× MAX7219 + RSET/découplage,
rangée 9× CD4051 + découplage, cluster CAN/level-shift sous le Pico) ; **connecteurs filles au
sud** (J10-J30), **verticaux et dans l'ordre gauche-droite de la faceplate**
(J20-J23 inputs · J24/J25 returns · Moses/Master/Booth interclassés par x façade) ;
tous **bottom-alignés** sur une ligne (inputs/returns courts + moses/VU hauts, bas commun) ;
**connecteurs EQ (J26-J30) horizontaux resserrés, tuckés au-dessus des inputs/returns** dans
l'espace libéré -> sud le plus compact.
Découplage 100nF collé à chaque IC (mux ~14mm, MAX ~20mm = bord de puce près des broches
d'alim) ; bulk électrolytiques C1/C2/C3 en colonne près de J1 (entrée alim, ~17-23 mm). Placement scripté (pcbnew), 0 chevauchement de courtyard, DRC 0 violation
physique. Board dense : 7 DIP-24 + Pico + colonne J ≈ pleine largeur 170 mm (rangée MAX au pas
17.6, jeu 0.2 mm) — élargir la carte si plus d'aisance de routage est souhaitée.

## Empilage 4 couches (2026-07-18)

Signal (F.Cu) / **GND plane (In1.Cu)** / **+5V plane (In2.Cu)** / Signal (B.Cu). Densité (~140 nets
traversant nord↔sud : 64 wipers + 78 lignes matrice) → 4 couches pour router propre + référence
GND sous l'analogique/matrice + distribution puissance. **+3V3 en bus externe** (petit net : 9 VDD
de mux + Pico + CAN + pull-ups I2C) — pas de plan dédié. Pours GND aussi en remplissage sur F/B.Cu.

## Alimentation

PSU 5 V externe (dimensionner pour les 216 segments de VU + Pico + CAN — chiffrer avec la
table RSET du datasheet MAX7219). 3V3 sourcé par le régulateur du Pico (power-out).
Pistes +5V larges entre J1 et la rangée des MAX (≥1 mm). Pours GND recto-verso.

## Vue d'implantation (régénérable)

`python3 hardware/common/render/render_faceplate.py --view layout --zones`
→ `renders/faceplate_zones.png` : zones PCB filles + keepouts composants (dos) + connecteur
unique par carte à son angle résolu + replis boîtier (`PARAMS['fold_h']`). Même modèle
d'obstacles que le gate `connector_fit_search.py`.

## Reproduction / assemblage

- BOM : `ctrl_motherboard_BOM.csv` (groupée ; MPN/LCSC sur les MAX7219N).
- Tout est DIP/traversant : supports conseillés sous les 17 DIP.
- Perfboard : suivre les pinouts ci-dessus ; l'arbre mux tolère le câblage libre
  (nets `POT_*` = 1 fil par pot), les lignes SEG/DIG supportent quelques cm sans précaution.
- Souder d'abord les composants bas (R, C disque), puis supports DIP, puis connecteurs,
  bulk et bornier. Le Pico se monte sur headers 2×20.
- Gerbers : à générer depuis KiCad (non versionnés, cf. `.gitignore`).
