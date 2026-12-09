# Control connectivity: modular CAN-bus control surface

Date : 2026-07-05
Statut : design validé (brainstorming), implémentation différée. Décision requise pour le PRD MVP
(transport de la couche de contrôle physique). Complète et concrétise le spec
`2026-06-11-pot-takeover-design.md` (la « couche d'acquisition des pots » y était laissée ouverte).

## Problème

Le produit final a des contrôles physiques en façade (Main Module) **et** des modules de contrôle
annexes au format rack (sampler, siren, echo…) qui doivent se connecter au Bela. Il faut choisir
**comment la couche de contrôle parle au Bela** et **comment les modules se relient entre eux**.

Contraintes dures :

- **Un seul port USB host sur le Bela**, déjà occupé par le dongle WiFi USB → pas d'USB MIDI direct
  sans hub (non souhaité).
- **Topologie rack multi-modules** : modules superposés, câbles ~0,5–1,5 m chacun, potentiellement
  **deux racks** pour les grosses configs → l'I2C brut (non différentiel, sensible à la capacité,
  fiable ~30 cm) est **éliminé** pour l'inter-module.
- **Bidirectionnel requis** : les VU-mètres à LED et la ghost-UI du pot-takeover imposent que les
  données remontent aussi vers les modules (méters) et que la position brute des pots remonte vers le
  Bela.
- **Projet source-available** : composants **à la portée de tous** (flashables sans programmateur dédié,
  toolchain accessible).
- **Dev sur PC puis migration Bela** : pouvoir développer/tester la surface sur un PC avant de
  brancher sur le Bela.

## Décision

Surface de contrôle modulaire sur **bus CAN classique (2.0B, ~1 Mbit)**, agrégée par un **hôte
RP2040 dans le Main Module**, relié au Bela par un **lien I2C court (QWIIC)**. MCU **RP2040 partout**
(hôte + satellites), CAN via **`can2040`** (CAN logiciel PIO, zéro puce dédiée, juste un transceiver).

### Topologie & rôles

```
                    Main Module
        ┌─────────────────────────────────────┐
        │  RP2040 (hôte / agrégateur)          │
        │   ├─ pots/switches/encodeurs Main ───┼─ câblés EN DIRECT (ADC + mux), pas de CAN
        │   ├─ VU-LED Main ────────────────────┼─ pilotées EN DIRECT (PIO)
        │   ├─ I2C esclave  ──QWIIC court──────┼──► Bela (maître I2C)   [< 30 cm, zone I2C sûre]
        │   ├─ USB device (TinyUSB MIDI) ──────┼──► PC (mode dev uniquement)
        │   └─ CAN (can2040 + transceiver) ────┼──► bus CAN daisy-chain
        └───────────────────────────────────────┘
                          │  CAN 2.0B différentiel, 2 ports par module
        ┌─────────────┬───┴─────────┬──────────────┬─────────────┐
   Module Sampler  Module Siren  Module Echo   …  (chacun RP2040 + pots + LED, un nœud CAN)
```

- **Main Module = hôte.** Un RP2040 dedans. Ses contrôles et VU-LED sont **câblés en direct** au
  RP2040 (ADC natif + mux analogique type CD4067 pour le nombre de pots ; LED en PIO) — **aucun
  overhead CAN pour le Main**.
- **Modules satellites = nœuds CAN.** Chacun un RP2040 qui lit ses pots et pilote ses LED, sur le bus.
- **Bus CAN daisy-chain** : chaque module (Main inclus) a **deux ports CAN** (connecteurs type
  Micro-Fit), câblés en série, le **Main peut être n'importe où** dans la chaîne.

### Lien hôte ↔ Bela (règle le problème USB)

- **I2C (QWIIC)** court sur carte dans le Main : Bela = **maître**, RP2040 = **esclave**.
  Bidirectionnel :
  - RP2040 → Bela : écritures de paramètres (pots/boutons de **tous** les modules), position brute
    des pots (télémétrie ghost-UI).
  - Bela → RP2040 : valeurs courantes des paramètres (pour le pot-takeover) **+ données de méters**
    (le Bela lit son shm `/dev/shm/nexus-meters` et les pousse à l'hôte).
- L'hôte redistribue les méters : **VU-LED du Main en direct**, VU-LED des satellites **via le CAN**.
- **Le contrôle n'utilise jamais l'USB du Bela** → dongle WiFi seul, pas de hub.

### Chemin dev-sur-PC → migration Bela

- Le RP2040 hôte énumère aussi en **USB MIDI class-compliant** (TinyUSB). En **dev**, branché sur un
  PC, toute la surface modulaire apparaît comme un device USB MIDI (testable contre un DAW ou un build
  PC du moteur).
- En **prod**, le « lien hôte » aval devient l'**I2C-vers-Bela** au lieu de l'USB-MIDI-vers-PC. **Même
  firmware**, transport abstrait derrière une couche « host link » (I2C | USB-MIDI).

### Où vit le pot-takeover

Dans le **RP2040 hôte** (la couche qui lit les pots), conformément à `2026-06-11-pot-takeover-design.md` :
s'abonne aux valeurs courantes (désormais via I2C depuis le Bela, plus via notifications gRPC), fait
tourner la machine **SYNCED/DIVERGED + value-scaling convergent + snap ε≈2 %**, écrit les params
normalisés, et publie la **position brute des pots** pour la ghost-UI (RP2040→Bela→bridge). Les pots
des satellites remontent leur position brute au hôte via CAN ; le hôte y applique la même politique.

## Choix de composants (rationale)

| Critère | Pi Zero | Teensy 4.1 | STM32G431 | **RP2040 (retenu)** |
|---|---|---|---|---|
| Prix | ~15 € (+ADC +CAN) | ~30 € | ~2-3 € | **~1-4 €** |
| ADC natif | ❌ | ✅ | ✅ | ✅ (+ mux) |
| USB MIDI (dev) | gadget Linux | plug&play | ✅ | ✅ (TinyUSB) |
| Déterministe temps réel | ❌ (Linux) | ✅ | ✅ | ✅ |
| **Accessible à tous (source-available)** | moyen | cher, mono-source | toolchain ST + sonde | **✅ UF2 drag&drop, ubiquitaire** |

- **Pi Zero écarté** : pas d'ADC, pas de CAN natif, Linux non-déterministe (boot/SD/arrêt propre),
  I2C esclave bancal entre deux SBC. Mauvais outil pour une surface de contrôle temps réel.
- **Teensy 4.1 écarté** : capable mais ~30 € et mono-source (PJRC) → contre l'objectif source-available.
- **STM32G431 écarté** : ~2-3 € et prouvé (c'est le MCU du mixeur modulaire), mais toolchain
  ST/CubeMX + programmateur SWD → barrière trop haute pour « à la portée de tous ».
- **RP2040 retenu** : le composant le plus accessible et documenté de la scène maker ; ADC natif,
  PIO (LED/encodeurs), USB device natif, I2C esclave. Une seule famille partout → une toolchain, une
  base firmware.
- **Forme physique — Pi Pico (module) par défaut** : chaque PCB embarque un **module Raspberry Pi
  Pico** soudé/socketé (~4 €, flash **UF2 par glisser-déposer**, aucun reflow ni programmateur) → le
  plus accessible « à la portée de tous ». La **puce RP2040 nue** intégrée au PCB (flash QSPI + quartz
  + reflow) est une **optim de coût ultérieure** (volume), pas le choix MVP.

### Principe directeur de fabrication (accessibilité maker) — CONTRAINTE DURE

Tous les PCB du projet sont conçus pour être **fabricables sans service d'assemblage SMT** :

- **Les PCB nexus ne portent que des header pins / connecteurs / composants passifs traversants.**
  Tout composant actif est soit un **module breakout** (Pi Pico, transceiver CAN, CD4067…), soit un
  **boîtier DIP traversant** (74HCxx, ULN2803…), enfiché sur headers.
- Conséquence : un maker fait fabriquer des **PCB nus** (sans assemblage) chez n'importe quel
  fabricant à très bas prix, **ou** reproduit le montage sur **perfboard** (débutants). Aucun reflow,
  aucun programmateur, aucune commande d'assemblage.
- Ce principe **prime sur l'optimisation de coût/densité** : on préfère un gros DIP soudable main à
  un QFN moins cher mais qui imposerait le SMT. Il gouverne tous les choix de composants ci-dessous.

### CAN : `can2040` (logiciel PIO), pas de puce dédiée

- `can2040` = CAN 2.0B logiciel sur PIO+DMA (auteur : K. O'Connor, Klipper). Vrai CAN sur le fil,
  interopère avec tout transceiver/nœud. Éprouvé sur des milliers d'imprimantes Klipper.
- Ne nécessite qu'un **transceiver ~1 €** (SN65HVD230), pas de MCP2515/2518.
- **Compromis assumés** : consomme ~1 bloc PIO + du CPU (→ traitement CAN sur **core1**, budget PIO
  documenté) ; **CAN classique ≤ 1 Mbit** (sans impact — trafic léger) ; **licence GPLv3** (à revoir avant
  implémentation : un firmware de surface de contrôle sous Shield ne peut pas lier une lib GPLv3 ;
  noté le 2026-10-29).
- **Repli noté** : MCP2515 (SPI) si un jour tout le PIO est requis pour du LED/encodeur très gourmand,
  ou si un offload matériel est préféré. CAN FD (MCP2518FD) seulement si un besoin de débit émerge —
  non prévu.

### Auto-terminaison & daisy-chain (repris du mixeur MIDI modulaire)

Réutilisation des **patterns** (pas du binaire STM32) du projet `modular-midi-mixer` :

- **Deux ports CAN par module** (connecteurs daisy-chain), modules en série, Main n'importe où.
- **Auto-terminaison 120 Ω** : deux pins `DETECT_L`/`DETECT_R` avec pull-up 10 kΩ vers 3V3 ; un
  voisin connecté tire la ligne à GND via le connecteur inter-module. Pin HIGH (flottante, pas de
  voisin) → **bout de chaîne** → active la 120 Ω via MOSFET (`TERM_EN`). Détection **au boot**, avant
  l'init CAN. (Réf. `firmware/track-module/application/termination_detector.{c,h}` du mixeur.)
- **Source unique de constantes de protocole** : un header unique (façon `profile_constants.h`)
  définit types de messages CAN + mapping paramètres, et **génère** les copies pour firmware
  satellites, firmware hôte, et côté webapp/bridge ; garde-fou CI sur la synchro.

## Réutilisation depuis `modular-midi-mixer`

- Concept d'auto-terminaison DETECT/TERM_EN + résistances → à reporter (le mixeur est en STM32, on
  réimplémente en RP2040/PIO, mais le schéma électrique et la logique sont identiques).
- Topologie daisy-chain 2-ports + connecteurs.
- Pattern « single source of truth » des constantes de protocole (génération TS/Python) — précieux
  car nexus a aussi une webapp + un bridge qui doivent connaître le mapping.
- Le device unique USB-MIDI class-compliant côté hôte.

## Budget de latence & charge du bus

Contexte : trafic de contrôle léger, le CAN n'est pas le maillon critique.

**Geste pot → audio (estimation) :**

| Étape | Latence | Note |
|---|---|---|
| Scan ADC du pot (satellite) | ~1 ms | boucle de scan ~1 kHz |
| Arbitrage + trame CAN | < 0,3 ms | trame 8 o ≈ **130 µs** à 1 Mbit ; à faible charge, attente ≈ la trame en cours |
| Hôte : pot-takeover + push I2C | ~0,5 ms | petit registre I2C @ 400 kHz–1 MHz |
| Bela : file de params → bloc audio | ~0,33 ms | prochain bloc `-p16` |
| **Total typique** | **~2–3 ms** (pire cas ~5 ms) | sous le seuil « instantané » ~10 ms ; ≈ MIDI DIN |

**Charge du bus (config maximale) :**

- Pots delta-based : 20 contrôles bougés simultanément = 20 × 130 µs = 2,6 ms pour vider ; en jeu réel
  (1-3 pots) < 0,5 ms.
- Méters : VU-LED fluides à 50 Hz ; 10 modules × 50 Hz × 130 µs ≈ 65 ms/s → **~7 % d'occupation**.
- → bus **< 10-20 %** même au max. Aucune saturation.

**Règles de design (pour garantir ces chiffres) :**

1. **IDs CAN priorisés** : trames de contrôle (pots) = ID bas (priorité haute), méters = ID haut → une
   rafale de méters ne retarde jamais un geste. Natif au CAN.
2. **Le vrai goulot est l'I2C Bela↔hôte, pas le CAN** : protocole I2C **compact** (params changés +
   méters batchés), idéalement **Fast-mode+ (1 MHz)**.
3. **Updates pots delta-based** (deadband du pot-takeover).

## Pilotage des LEDs (Main Module)

Driver retenu : **HT16K33 en breakout** (pré-assemblé → conforme au principe « breakout/DIP, no-SMT »),
qui fait **multiplexage + luminosité (16 niveaux) + refresh en hardware**, piloté en **I2C**. Chaque
HT16K33 gère jusqu'à **128 LEDs** (16×8). Bus : le **2e contrôleur I2C du RP2040 (I2C1)**, le premier
(I2C0) restant dédié au lien Bela → aucune contention.

- **240 LEDs mono (12×20, niveaux)** : LEDs **rectangulaires THT rapprochées**, dans un **baffle
  imprimé 3D** (aspect maîtrisé). Câblées en matrice sur les HT16K33.
- **7 LEDs RGB** (une par input + par output) = **21 canaux**, sur les **mêmes HT16K33**. Comportement
  **couleurs de statut discrètes** (on/off par canal + luminosité globale par chip) — décision actée :
  pas de fondus PWM par canal, donc **pas de PCA9685**. Suffisant pour des indicateurs input/output.
- **Total : 240 + 21 = 261 canaux → 3 × HT16K33** (3×128 = 384 ≥ 261), adresses I2C distinctes (3 pins
  de sélection d'adresse par chip, jusqu'à 8 sur le bus).
- Le RP2040 ne pousse qu'un **framebuffer** à chaque HT16K33 @ 60-100 Hz : charge CPU négligeable, **PIO
  intégralement libre** pour `can2040` + WS2812 éventuels.
- **PCB LED dédié** : LEDs THT + connecteur I2C vers le(s) breakout(s) HT16K33 → **PCB nu, soudable
  main, reproductible sur perfboard**. Cohérent avec le principe de fabrication.

## Acquisition des pots (Main Module)

- Pots lus par l'**ADC natif du RP2040**, étendu par **multiplexeur(s) analogique(s) CD4067/74HC4067
  en breakout** (16 canaux chacun, adressés par 4 GPIO). Autant de mux en breakout que nécessaire pour
  le nombre de pots du Main.
- **Pot-takeover** appliqué dans l'hôte (voir plus haut) ; deadband ~0,3 % contre le bruit ADC.
- Switches/boutons sur GPIO (matrice si nombreux, diodes THT).

## Impact sur le PRD MVP

- **FR-21 (USB-MIDI + MIDI-only)** est reformulé : le contrôle physique passe par **CAN → RP2040 hôte
  → I2C → Bela**, pas par l'USB du Bela. L'« opérabilité sans web UI » reste vraie (la surface
  physique pilote via I2C). L'USB-MIDI du hôte est un **canal de dev**, pas le transport de prod.
- **FR-26 (Main Module)** gagne : RP2040 hôte, ADC+mux pots, PIO VU-LED, transceiver CAN, port QWIIC
  vers Bela, 2 ports CAN.
- Nouveaux périmètres (hors MVP audio, mais requis pour la surface physique) : firmware RP2040
  hôte/satellite, protocole I2C Bela↔hôte, protocole CAN inter-module, PCB des modules satellites.
- **Décision de partition** : les modules satellites sont un **effort post-MVP** ; le MVP physique
  reste le **Main Module seul** (déjà acté au brief), mais son électronique doit **prévoir le bus
  CAN dès maintenant** (2 ports + auto-terminaison + transceiver) pour ne pas se fermer la porte.

## Suites (à planifier séparément — hors de cette décision)

- [ ] Protocole I2C Bela ↔ RP2040 hôte (registres/trames : params, méters, positions brutes).
- [ ] Couche « host link » abstraite (I2C prod | USB-MIDI dev) dans le firmware RP2040.
- [ ] Portage de l'auto-terminaison DETECT/TERM_EN sur RP2040.
- [ ] Intégration `can2040` (CAN sur core1, budget PIO vs LED documenté).
- [ ] Header unique de constantes de protocole + génération webapp/bridge.
- [ ] Machine à états pot-takeover (module portable + tests) — déjà spécifiée séparément.
- [ ] Côté Bela : lecture du shm méters → push I2C ; réception des écritures de params → moteur.

## Décisions clés (résumé)

1. Bus **CAN classique 2.0B** pour l'inter-module (différentiel, multi-drop, robuste 2 racks).
2. **RP2040 partout** (module **Raspberry Pi Pico** par défaut ; puce nue = optim volume ultérieure),
   Main = hôte agrégateur, satellites = nœuds.
3. Lien **I2C/QWIIC** court Bela(maître) ↔ RP2040(esclave), bidirectionnel (params + méters + ghost-UI).
4. Contrôles + VU-LED du **Main câblés en direct** au RP2040 (pas de CAN pour le Main).
5. **`can2040`** (CAN logiciel PIO) + transceiver, CAN sur core1 ; MCP2515 en repli noté.
6. **Auto-terminaison + daisy-chain 2-ports + single-source protocole** repris du `modular-midi-mixer`.
7. **USB du Bela** intouché (dongle WiFi) ; USB-MIDI du hôte = **canal de dev** uniquement.
8. **Principe de fabrication (contrainte dure)** : PCB à **header pins uniquement**, composants actifs
   en **DIP ou breakout** → PCB nus low-cost, reproductibles sur perfboard, **aucun SMT assemblé**.
9. **LEDs** : 240 mono **THT** (12×20, baffle 3D) + 7 RGB (21 canaux) → **3 × HT16K33 breakout** en
   **I2C sur le 2e bus (I2C1)** du RP2040 ; hardware multiplex + luminosité. (RGB = couleurs de statut ;
   PWM fin par canal = PCA9685 séparé si un jour voulu.)
10. **Pots** : ADC RP2040 + **mux CD4067 en breakout** ; pot-takeover dans l'hôte.
11. **Latence** validée : geste pot → audio **~2-3 ms** (pire cas ~5 ms) ; bus CAN < 20 % au max.
    Goulot à surveiller = **protocole I2C Bela↔hôte** (compact, Fast-mode+).
