# CEM, lecture des pots et port CAN inter-modules — spec (30 septembre 2026)

> **Révision du 5 octobre 2026 :** la XL-3210RGBC-WS2812B est une LED à vue latérale ; remplacée par la
> Worldsemi WS2812B-2020-V6 (C52917434, émission vers le haut, 12 mA/canal). Voir `hardware/main_module/pcb/DAUGHTERS.md`.
> Budget 5 V : avec la WS2812B-2020 (12 mA/canal) les 224 LED font ≈ 8,1 A en blanc (mire), ≈ 3,4 A pour le VU
> à pleine luminosité ; alimentation Mean Well **RD-85A** (5 V 8 A + 12 V 4 A) au lieu de la RD-65A —
> **remplacée le 2026-10-23** par un bloc externe 12 V (Mean Well GST60A12-P1J) + un SD-50A-5 12 → 5 V dans le
> boîtier (`2026-10-23-piste-alim-externe.md`) — plus de 230 V dans le boîtier ;
> limitation globale dans le firmware (`FIRMWARE_LED_CHAINS.md`).

Suite de la révision RGB-3 (`2026-09-30-adressable-vu-status-leds-design.md`). Objectif de Leo :
« que tout soit nickel » avant de commander, et faire dès maintenant ce qu'il faut pour la CE.
Contexte fixé par Leo : boîtier et façade en tôle acier ; à l'intérieur, une alimentation 5 V
branchée sur une embase secteur 230 V au dos du boîtier, le Bela (audio) relié au Pico par un câble I2C court (J2, Bela maître — AD-11 ; corrigé le
2026-10-16, la première rédaction disait USB) ;
**seul le CAN sort du boîtier**, sous forme de deux ports au dos de chaque boîtier (main module
et modules enfants), les modules se chaînant dans n'importe quel ordre. Les modules enfants
portent boutons, pots et quelques LED témoins et sont alimentés par le câble.

## 1. Lecture des pots

- **100 nF au ras de chaque curseur** (curseur → GND, au plus près des broches du pot) sur toutes
  les filles : 0805 (C49678) sur Moses (5), Master/Booth (1), Input (6), FX (3), assemblées par
  JLCPCB ; **radial 2,54 mm** sur les EQ (3 et 2), qui restent 100 % traversantes. Total 52 CMS + 13 THT.
- **Mère : 1 nF C0G (C62774, déjà en BOM) sur la sortie commune de chaque CD4051** (U101–U109
  broche 3) et sur `POT_BOOTH` à l'entrée GP27 : réservoir d'échantillonnage et dernier filtre HF
  avant l'ADC. Avec 3,5 kΩ de source, τ = 3,5 µs, établissement 12 bits en ≈ 35 µs : 64 pots en 2 ms.
- Firmware : moyenne de 8 à 16 échantillons, zone morte 0,3 % (spec de reprise de pot).
- Justification : les curseurs (jusqu'à 2,5 kΩ) voyagent sur 30 cm de nappe à côté des lignes
  WS2812B ; un 100 nF par ligne filtre le couplage et le gratté du curseur et présente une basse
  impédance à l'ADC. Il est à la source parce que c'est aussi le chemin ESD (§2).

## 2. Chemin des décharges et liaison châssis

- **Pattes de fixation `MP` des 65 pots RK09L reliées à GND** sur toutes les filles : nouveau
  symbole `nexus:R_Potentiometer_MP` (broches 1, 2, 3, MP), les deux pads `MP` de l'empreinte
  prennent le net GND et se relient au plan verso. La façade acier, vissée aux bagues des pots,
  est ainsi liée à la masse des cartes en 65 points ; une décharge sur un bouton va à la tôle et
  au plan, pas dans le curseur.
- **Mère : H1–H4 avec pastille reliée à GND** (empreinte `MountingHole_3.2mm_M3_Pad_Via`,
  symbole avec broche), pour lier la carte au châssis par ses vis.
- Boîtier et façade **à la terre de la fiche secteur** (obligation de sécurité de toute façon).

## 3. Mère — protections et découplage

- **Entrée 5 V (J1)** : fusible réarmable (tenue 3 A, déclenchement 6 A, 1812) puis TVS
  SMAJ5.0A (SMA) avant C1/C2. Protège les cartes d'une alimentation en défaut.
- **1000 µF 10 V électrolytique radial traversant** sur le 5 V après J1 (soudé par Leo) : absorbe
  au plus près les impulsions de 4,5 kHz des 224 LED (3,4 A hachés) au lieu de les renvoyer dans
  le câblage du boîtier. **Empreinte de self 10 µH 5 A** (Bourns SRR1260 ou équivalent, non
  montée par défaut, pontée par un 0 Ω) en série sur J1 pour former un filtre LC si le banc le
  demande.
- **CAN** : J3 devient un **IDC 2×5 « hôte »** vers la carte port CAN (§4) : CAN_H, CAN_L, GND ×2,
  +5V ×2, +3V3 (pour la logique de présence de la carte port), `TERM_A`, `TERM_B` (retour d'état
  des terminaisons, optionnel), NC. J4, Q301, R303 et R304 (terminaison locale) disparaissent :
  la terminaison vit sur la carte port. U302 (SN65HVD230), R301/R302, C302 restent.
- **33 Ω en série sur `DOUT` de chaque fille** (Moses, VU, Input, FX : 7 pièces 0805, JLCPCB) :
  amortit les fronts qui repartent vers la mère sur la chaîne de statut.

## 4. Carte « port CAN » commune (`can_port`)

Une petite carte réutilisable montée au dos de **chaque** boîtier (main module et modules enfants),
qui porte les deux connecteurs de panneau, les protections et la terminaison automatique.

- **Connecteurs : XLR 5 broches, style DMX**, IN femelle (Neutrik NC5FD-L) et OUT mâle (NC5MD-L),
  brochage : 1 GND, 2 CAN_L, 3 CAN_H (celui du DMX, un câble DMX 5 fils marche), 4 +5 V,
  5 PRESENCE. Câbles : DMX 5 conducteurs (**exiger 5 fils câblés**, beaucoup de câbles DMX
  n'en ont que 3), paire torsadée 110–120 Ω, blindage à la coquille.
- **Terminaison automatique par port** (décision de Leo) : chaque port a son 120 Ω (2 × 60 Ω +
  4,7 nF vers GND, « split termination ») enclenché par un MOSFET quand **aucun câble** n'est
  branché, déconnecté sinon. Deux ports identiques ne peuvent pas se détecter avec un câble droit
  (chacun tirerait le même fil dans le même sens) ; l'asymétrie est portée par les rôles **IN /
  OUT**, comme en DMX, sur la seule broche libre du XLR5, la 5 (`PRESENCE`) :
  - port **IN** : broche 5 tirée à **3,3 V par 10 kΩ** ; port **OUT** : broche 5 tirée à **GND par
    10 kΩ**. À vide, IN lit 3,3 V et OUT lit 0 V. Un câble droit OUT → IN met les deux broches en
    parallèle : le diviseur 10 k / 10 k les place à **1,65 V des deux côtés**.
  - un comparateur par port (LM393, un boîtier par carte) : IN déclare « occupé » sous 2,5 V, OUT
    déclare « occupé » au-dessus de 0,8 V, avec hystérésis ; sa sortie pilote le MOSFET de
    terminaison : port vide → 120 Ω enclenché, câble présent → déconnecté. Aucun firmware.
  - cas dégradés : module d'en face non alimenté → IN le voit occupé (10 kΩ vers un rail à 0 V),
    OUT le voit vide et termine : une terminaison de trop sur un nœud éteint, acceptable ; câble
    femelle-femelle (hors standard DMX) → les deux ports se croient vides, trois terminaisons,
    bus dégradé mais rien de cassé.
  - broche 5 protégée par 1 kΩ en série et une diode d'écrêtage vers 3,3 V / GND côté carte.
  Module en bout de chaîne : une terminaison ; au milieu : aucune ; seul : deux (sans effet).
  L'état des deux terminaisons est renvoyé à l'hôte sur l'IDC (`TERM_IN`, `TERM_OUT`), optionnel.
- **Protections** (sur la paire CAN, entre les XLR et l'IDC hôte) : self de mode commun
  ACT45B-101-2P-TL003 (ou Würth 744232090), TVS PESD1CAN (SOT-23) ; sur le 5 V exporté :
  fusible réarmable 2 A, TVS SMAJ5.0A ; PRESENCE : 10 kΩ + 1 nF + diode d'écrêtage.
- **IDC hôte 2×5** identique à celui de la mère (§3), de sorte que la même carte serve dans les
  modules enfants.
- Contrainte de câblage à documenter : à 2 A sous 5 V, un DMX 24 AWG perd ≈ 0,7 V par mètre
  aller-retour ; un module enfant a besoin de ≥ 3,6 V pour son LDO. **Chaîne ≤ 3–4 m cumulés en
  24 AWG, ≈ 7 m en 22 AWG.** Issue de secours si les chaînes s'allongent : passer le câble en 12 V
  avec un buck par module (la carte port ne change pas, seule la tension exportée).

## 5. Budget 5 V

| poste | courant |
|---|---|
| 224 LED XL-3210 toutes blanches (plafonné par le firmware) | 3,44 A |
| Pico + mère + filles hors LED | ≈ 0,3 A |
| modules enfants exportés (≈ 50 LED, ≈ 300 pots, MCU) | ≈ 1,5 A, fusible 2 A |
| **alimentation 5 V du boîtier** | **≥ 6 A** |

Les modules enfants reçoivent **5 V seul** et fabriquent leur 3,3 V localement (LDO) : le 3,3 V de
la mère est la référence de l'ADC des pots et ne sort pas du boîtier.

## 6. Hors cartes — check-list CE du boîtier (`hardware/main_module/CE_CHECKLIST.md`)

- Embase secteur IEC C14 **avec filtre et fusible**, terre au châssis par cosse dédiée, alim 5 V
  modulaire marquée CE (c'est elle qui porte l'essentiel des émissions conduites), 230 V confiné.
- **Deux paires de fils distinctes depuis les bornes de l'alim** : mère (LED + Pico) et Bela/audio,
  jamais chaînées ; étoile aux bornes. Le hachage à 4,5 kHz des LED est dans la bande audio.
- I2C Pico ↔ Bela interne (J2, 3V3 non relié), < 30 cm, SDA/SCL torsadés chacun avec un GND,
  loin des fils 5 V des LED ; isolateur I2C (ISO1540 / ADuM1250) en réserve si un sifflement à
  4,5 kHz apparaît au banc — le GND du câble relie les deux branches de l'étoile d'alim.
- Câbles CAN blindés 5 fils, blindage à la coquille XLR ; ferrite sur le câble si la
  pré-qualification le demande.
- Pré-qualification : ESD 8 kV contact sur boutons, façade et XLR (EN 61000-4-2), rayonné à 3 m
  (EN 55032 classe B) LED à plein, écoute audio à 4,5 kHz LED à plein.

## 7. Hors périmètre

Le module enfant lui-même (MCU, ses pots, ses LED) : il reçoit ce spec comme contrat (5 V, CAN,
PRESENCE, terminaison sur sa carte port). Le firmware Pico. La sérigraphie du boîtier.

## 8. Vérification

- Par carte : ERC 0, DRC 0, non connecté 0, parité 0, `check_fab_ready` (CMS recto seul),
  `check_led_chains` inchangé, `check_moses_rgb` / `check_strip_rgb` / `check_eq_*` étendus :
  chaque pot a un 100 nF entre sa broche 2 et GND, pads MP à GND, H1–H4 à GND sur la mère.
- `can_port` : netlist vérifiée par un checker (brochage XLR, terminaison par port, TVS, CMC,
  fusible), DRC 0.
- Banc : bruit ADC avant/après (écart-type sur 1 000 lectures, LED à plein), ESD 8 kV sur un
  bouton, sifflement audio LED à plein, chute de tension sur 4 m de DMX à 2 A.

## 9. Risques

- Place sur la mère : 10 nF + TVS + fusible + 1000 µF + LC + IDC 2×5 ; le reroutage de la mère
  (≈ 20 min machine) peut demander de déplacer la CAN dans le bandeau haut.
- Les 100 nF radiaux sur les EQ (cartes de 18 mm de haut) : à valider au placement.
- Présence par câble : exige des câbles DMX **5 fils** ; un câble 3 fils laisse le module croire
  qu'il est en bout (terminaison ON) et ne l'alimente pas. À écrire sur le boîtier.

## 10. Révisions après relecture (1er octobre 2026)

- **§3, fusible F1 de la mère : 5 A de maintien / 10 A (2920), pas 3 A.** Le budget du §5 fait 5,2 A au travers de
  F1 (LED 3,44 A + Pico 0,3 A + modules enfants 1,5 A par le port CAN) ; un PTC 3 A « peut » déclencher entre
  maintien et déclenchement, et son maintien dérate de ≈ 20 % à 50 °C dans une tôle fermée.
- **§4, terminaison : un seul 120 Ω par port** (le 62 Ω et le 4,7 nF de la split sont des codes étendus), commuté par
  un **BSS138** (Vgs(th) 0,8–1,5 V) et non un 2N7002, **sans le 100 k de grille à GND** : la source du MOSFET est à
  CAN_L (2,3–2,5 V), la grille tirée à 5 V ; avec le 100 k le nœud tombait à 4,55 V et Vgs ≈ 2,1 V, sous le seuil
  max du 2N7002.
- **§4, présence :** avec les deux 1 kΩ série dans la boucle, les comparateurs voient 1,8 V (IN) et 1,5 V (OUT), pas
  1,65 V ; les marges aux seuils 2,5 / 0,8 V restent ≥ 0,67 V.
- **§4, état vers l'hôte :** TERM_IN / TERM_OUT sont inversés par un 2N7002 (bas = port vide = terminé) pour ne jamais
  présenter 5 V à une GPIO du Pico.
- **§4, self de mode commun :** TDK ACT45B-101-2P sur symbole et empreinte maison (enroulements 1-4 et 2-3).
- **Codes « base » partout où JLCPCB en a** (demande de Leo) : 1 nF X7R C46653 au lieu du C0G, AO3400A au lieu du
  BSS138, deux 1N4148W par port au lieu du BAT54S. Restent étendus faute d'équivalent : CD4051, SN65HVD230, 100 µF,
  SMAJ5.0A, fusibles, ACT45B, NUP2105L, et la LED XL-3210 des filles.
- **§4, pas de carte séparée (KISS, Leo, 1er octobre) :** le bloc port CAN est intégré à la carte mère du main module
  (feuille `can_port`, fonction `can_port_block()` de `gen_motherboard_smd.py`) et sera recopié dans la mère de chaque
  module enfant. Les XLR5 deviennent des embases de panneau à souder (Neutrik NC5FD-L-1 / NC5MD-L-1) reliées à la mère
  par deux JST XH 1×5 (J3 CAN IN, J4 CAN OUT, brochage DMX 1 GND, 2 CAN_L, 3 CAN_H, 4 +5V_OUT, 5 PRESENCE). L'IDC hôte
  2×5 et la carte `can_port` disparaissent.
- **§4/§5, 12 V sur le câble (1er octobre) :** à 5 V, une chaîne de 9 modules enfants sur 30 cm de DMX 0,22 mm² chacun
  ne laissait que ≈ 0,17 A par module (chute ≈ 0,17 Ω aller-retour par tronçon, dernier module ≥ 3,6 V). Alimentation
  retenue par Leo : **Mean Well RD-65A, 5 V 6 A + 12 V 3 A**. La mère garde son entrée 5 V inchangée (J1) ; la sortie
  12 V entre sur J5 (bornier), traverse F301 (fusible réarmable 2,5 A / 5 A, 2920, 16 V), D302 devient SMAJ15A, et la
  broche 4 des XLR porte `+12V_OUT`. Chaque module enfant prend son 5 V par un buck 12 → 5 V local (≈ 90 %, ≈ 0,5 W
  à 1 A). Marge : 9 modules à 10 W au total → ≈ 11,3 V au dernier, 33 W disponibles.
- **§4, terminaison :** retour au **BSS138** (C52895, étendu) sur Q301/Q302 : l'AO3400A « base » fait ≈ 150 pF ouvert
  à basse tension, et une chaîne de 10 modules en met 20 sur le bus (≈ 3 nF, fronts ralentis de ≈ 200 ns à 1 Mbit/s) ;
  le BSS138 fait ≈ 13 pF.

