# Cartes filles du Main Module — statut

**Révision RGB-3 (30 septembre 2026) :** les VU et les témoins de statut sont des LED RGB
**adressables**, une chaîne WS2812B par carte, plus aucun driver. **LED depuis le 5 octobre 2026 :
Worldsemi WS2812B-2020-V6** (LCSC C52917434, 2,2 × 2,0 mm, émission vers le haut, 12 mA/canal) ; la
XINGLIGHT XL-3210RGBC-WS2812B (C41413182) choisie le 30 septembre s'est révélée à **vue latérale**
(couchée sur la carte, elle éclairait les murs du baffle et son dôme mordait dans les doublures). Toutes les filles sont **CMS simple face (recto)**,
assemblage économique JLCPCB. Spec :
`docs/superpowers/specs/2026-09-30-adressable-vu-status-leds-design.md` ; contrat firmware :
[FIRMWARE_LED_CHAINS.md](FIRMWARE_LED_CHAINS.md) et [`led_chains.json`](led_chains.json).

| Projet | Qté | Contenu | Connecteur (mate) | État (2026-09-30) |
|---|---|---|---|---|
| [moses_band_rgb](moses_band_rgb/README.md) | ×4 | 5 pots (+ 100 nF, pattes à GND) + kill + 36 WS2812B-2020 en chaîne + 33 Ω sur DOUT + 7 condensateurs | IDC 2×8 (J10–J13) — DIN 7, DOUT 8, +3V3 5 | routée, ERC/DRC 0, BOM/CPL JLCPCB |
| [vu_strip_rgb](vu_strip_rgb/README.md) | ×2 | 1 pot (+ 100 nF, pattes à GND) + 36 WS2812B-2020 + D37 statut (chaîne de 37) + 33 Ω sur DOUT + 7 condensateurs | IDC 2×8 (J14/J15) | routée, ERC/DRC 0, **une seule BOM** Master/Booth |
| [input_strip_rgb](input_strip_rgb/README.md) | ×4 | 6 pots (+ 100 nF chacun, pattes à GND) + 1 WS2812B-2020 statut + 33 Ω sur DOUT + 2 condensateurs | IDC 2×6 (J20–J23) — DIN 10, DOUT 11, GND 12 | routée, ERC/DRC 0, assemblage JLCPCB (CEM 1er oct.) |
| [fx_returns_rgb](fx_returns_rgb/README.md) | ×2 | 3 pots (+ 100 nF, pattes à GND) + 1 WS2812B-2020 statut + 33 Ω sur DOUT + 2 condensateurs | IDC 2×6 (J24/J25) — DIN 7, DOUT 8, GND 9 | routée, ERC/DRC 0, assemblage JLCPCB (CEM 1er oct.) |
| [eq_block](eq_block/README.md) | ×3 | 3 pots (31-50 / 63-125 / 250-1k) + 100 nF radial chacun, pattes à GND | JST-PH 1×5 (J26–J28) | re-routée (CEM 1er oct.), traversante |
| [eq_block_2band](eq_block_2band/README.md) | ×2 | 2 pots (2k-4k / 8k-16k) + 100 nF radial chacun, pattes à GND | JST-PH 1×5 (J29/J30) | re-routée (CEM 1er oct.), traversante |

Les six témoins de statut (Input A–D, FX A–B) sont **enchaînés derrière la Booth** sur la ligne GP15
de la mère (43 LED) : chaque carte passive reçoit DIN et renvoie DOUT à la mère, qui le passe à la
carte suivante (J15.8 → J20.10 → J20.11 → J21.10 → … → J25.8 → NC).

Le port CAN façon DMX (XLR5 IN/OUT de panneau, présence, terminaison 120 Ω automatique, protections) est **intégré à
la mère** (feuille `can_port`, bloc `can_port_block()` de `gen_motherboard_smd.py`, à reprendre dans la mère de chaque
module enfant — décision KISS de Leo du 1er octobre ; la carte séparée `can_port` a existé un jour, voir git).

La mère est [ctrl_motherboard_smd_reordered](ctrl_motherboard_smd_reordered/README.md) : six
lignes de données du Pico (GP2–GP5, GP9, GP15) à travers 100 Ω, +3V3 permanent sur les nappes
(référence des pots), +5V surveillé par un pont sur GP28. Plus de TCA9548A, de PCA9685 ni de
séquenceur +3V3_DISPLAY. Les générateurs refusent d'écraser un PCB existant ;
`update_pcb_from_manifest.py` met un PCB placé à la main au niveau de son manifeste.

## Devis groupé JLCPCB, une commande, 5 exemplaires de chaque carte, TTC livré en France DDP (1er octobre 2026, révision CEM, port CAN intégré)

Calculé par `hardware/common/kicad/tools/quote_jlcpcb.py` : prix PCB lus sur la page de devis JLCPCB (gerbers réels,
France, EUR), assemblage économique simple face (8 $ de réglage + 1,5 $ de pochoir + 0,0016 $ par joint + 3 $ par
code étendu), composants au prix unitaire JLCPCB du 1er octobre + 5 % d'attrition, 1 $ = 0,86 €. Les EQ sont 100 %
traversantes, nues. Input et FX sont revenues en assemblage JLCPCB (9 et 6 CMS avec les 100 nF de curseur).
**CD4051BM96 et SN65HVD230DR sont relevés étendus ce jour** (base le 30 septembre) : +6 $ sur la mère.

| carte (× 5) | PCB | assemblage | composants |
|---|---|---|---|
| ctrl_motherboard_smd_reordered (182 × 80,5, 4 couches) | 34.76 € | 42.0 $ (10 étendus) | 28.5 $ |
| moses_band_rgb (52 × 94,6) | 18.66 € | 21.9 $ (1 étendu) | 19.2 $ |
| vu_strip_rgb (94 × 30,5) | 18.39 € | 21.8 $ (1 étendu) | 19.3 $ |
| input_strip_rgb (24 × 148) | 6.25 € | 20.7 $ (1 étendu) | 1.3 $ |
| fx_returns_rgb (24 × 68,8) | 4.58 € | 20.6 $ (1 étendu) | 1.0 $ |
| eq_block (51 × 18) | 4.58 € | — | — |
| eq_block_2band (32,4 × 18) | 4.58 € | — | — |
| **sous-totaux** | **91.80 €** | **127.0 $** | **69.3 $** |

| | |
|---|---|
| PCB | 91.80 € |
| assemblage + composants | 196.2 $ ≈ 168.8 € |
| port DHL Express DDP France | 20.19 € |
| **total HT** | **≈ 281 €** |
| TVA 20 % (collectée à la commande, DDP : rien à payer à la livraison) | ≈ 56 € |
| **total TTC** | **≈ 337 €** |

### Devis RÉEL JLCPCB n° 2, 2 préamplis : Input et FX nues (5 octobre 2026, soir)

Input et FX ne passent plus par l'assemblage JLCPCB (tout en traversant, LED WS2812B-2020 posée à l'air chaud,
`ACHATS_A_LA_MAIN.md`). Panier réel, même méthode que le devis n° 1 ci-dessous :

| carte | PCB | assemblage | total |
|---|---|---|---|
| mère, 5 PCB HASL sans plomb / 2 assemblées Economic | 35,08 € | 44,29 € | 79,37 € |
| Moses, 10 PCB ENIG / 8 assemblées Standard | 20,51 € | 58,34 € | 78,85 € |
| VU, 5 PCB ENIG / 4 assemblées Standard | 19,00 € | 47,72 € | 66,72 € |
| Input, 10 PCB nus HASL sans plomb | 7,99 € | — | 7,99 € |
| FX, 5 PCB nus HASL sans plomb | 4,62 € | — | 4,62 € |
| EQ / EQ 2 bandes, PCB nus | 5,59 € + 4,62 € | — | 10,21 € |
| **marchandise** | | | **248,19 €** |
| DHL Express DDP | | | 50,55 € |
| droits et taxes | | | 67,10 € |
| **total TTC livré** | | | **365,84 €, soit ≈ 183 € par préampli** (−103,65 € sur le devis n° 1) |

S'y ajoutent chez Mouser, pour deux préamplis : ≈ 84 condensateurs radiaux, 12 résistances 33 Ω, 12 LED (+ rab).

### Devis RÉEL JLCPCB, 2 préamplis (5 octobre 2026, compte connecté, panier complet, rien commandé)

Relevé dans le panier puis la page de paiement (étape avant « Submit Order »), quantités et finitions de
`COMMANDE_JLCPCB.md`, description douanière « Audio Equipment - HS 851890 ».

| carte | PCB | assemblage | total |
|---|---|---|---|
| mère, 5 PCB HASL sans plomb / 2 assemblées **Economic** | 35,08 € | 44,29 € | 79,37 € |
| Moses, 10 PCB ENIG / 8 assemblées **Standard** | 20,51 € | 58,34 € | 78,85 € |
| VU, 5 PCB ENIG / 4 assemblées **Standard** | 19,00 € | 47,72 € | 66,72 € |
| Input, 10 PCB HASL sans plomb / 8 assemblées **Standard** | 13,85 € | 37,28 € | 51,13 € |
| FX, 5 PCB HASL sans plomb / 4 assemblées **Standard** | 4,62 € | 36,04 € | 40,66 € |
| EQ, 10 PCB nus | 5,59 € | — | 5,59 € |
| EQ 2 bandes, 5 PCB nus | 4,62 € | — | 4,62 € |
| **marchandise** | | | **327,51 €** |
| DHL Express **DDP** | | | 57,60 € |
| droits et taxes (TVA) collectés par JLCPCB | | | 84,38 € |
| **total TTC livré** | | | **469,49 €, soit ≈ 235 € par préampli** |

Ce que le devis réel a appris (et que `quote_jlcpcb.py`, qui suppose de l'Economic, ne modélise pas) :
- **La WS2812B-2020 est « Standard Only » chez JLCPCB** (comme la XL-3210 avant elle) : les 4 cartes à LED passent
  en assemblage **Standard**, 22,87 € de réglage + 7,34 € de pochoir chacune (≈ 121 € de frais fixes sur 4 cartes).
- **Cuisson** imposée (MSL 5) : ≈ 7,05 € par carte assemblée, à confirmer dans une fenêtre au « Save to cart ».
- En Standard, **la finition revient à OSP** quand on active l'assemblage : la resélectionner APRÈS. Et la
  quantité assemblée est un champ à saisir (2..quantité de PCB).
- Avec une finition mal réglée et toutes les cartes assemblées, Moses montait à 170 € et Input à 141 € : relire
  chaque ligne du panier (finition, quantité assemblée) avant de payer.

**Correction du 5 octobre 2026** : Moses et VU étaient facturées au prix 4 couches (7,04 €). Leurs zips gerbers
contenaient encore les couches internes In1/In2 d'un export antérieur au passage en 2 couches (RGB-3), et JLCPCB
détectait des cartes 4 couches. `export_fab.py` vide désormais le dossier et vérifie les couches de l'archive ; le
total passe de ≈ 272 € à ≈ 264 € TTC. **Même jour** : la XL-3210 doit être cuite (bake, sensible à
l'humidité), ≈ 8 $ et +2 jours par commande d'assemblage qui la porte, soit 4 × 8 $ : ≈ 297 € TTC. **Finitions** (même jour) : ENIG sur Moses et VU, LeadFree HASL ailleurs
(voir `COMMANDE_JLCPCB.md`) : ≈ 343 € TTC. **LED WS2812B-2020** (même jour, 0,091 $ au lieu de 0,107 $) : ≈ 337 € TTC.

Contre ≈ 209 € TTC le 30 septembre : +63 € pour la révision CEM, dont ≈ 24 $ de codes étendus sur la mère (CD4051 et
SN65HVD230 reclassés par JLCPCB, 100 µF, SMAJ5.0A, SMAJ15A, fusibles 2920 ×2, ACT45B, NUP2105L, BSS138), les deux
assemblages Input/FX (≈ 25 $) et les ≈ 32 CMS du port CAN sur la mère. Le 1 nF et l'écrêtage sont en codes « base ».
La carte `can_port` séparée (≈ 35 € TTC) a été intégrée à la mère le 1er octobre ; le câble CAN porte du 12 V
(J5, alimenté directement par le bloc externe Mean Well GST60A12-P1J ; le 5 V vient d'un SD-50A-5 12 → 5 V —
décision du 23 octobre, plus de 230 V dans le boîtier, voir `../CE_CHECKLIST.md`).

La même commande en RGB-2, d'après les devis de ses READMEs (mère ≈ 135 € HT port compris, Moses et VU ≈ 90 € HT
chacune en assemblage double face, Input et FX ≈ 25 € chacune, EQ ≈ 3,6 €), aurait fait ≈ 370 € HT, soit ≈ 445 € TTC :
RGB-3 divise la facture par presque deux, par les deux assemblages simple face (−118 $ par lot) et les 9 codes
étendus supprimés. Les Input et FX (3 CMS chacune) sont **soudées à la main** avec l'empreinte `_HandSolder` de la LED (décision du
30 septembre) : deux réglages d'assemblage en moins, ≈ 25 $. Les trois assemblages restants coûtent 13,8 à 17,2 $.
Coupons JLCPCB non déduits ; prix pièces et taux de change à reconfirmer au panier.

## Historique

- **RGB-2 (17–30 septembre 2026)** : LED à anode commune E6C1206RGBC3UDA + 3 × IS31FL3236A par
  carte VU, PCA9685 pour les statuts sur la mère. Routée et chiffrée, jamais fabriquée : l'assemblage
  double face des VU coûtait +118 $ par lot. Détail dans [MIGRATION_CMS_RGB.md](MIGRATION_CMS_RGB.md)
  et dans la section « Historique RGB-2 » de chaque README.
- **THT (avant le 17 septembre 2026)** : cartes passives générées par `gen_daughter.py`
  (`input_strip`, `fx_returns`, `moses_band`, `vu_strip`, IDC 2×5 / 2×4 / 2×10), matrice VU
  6×6 en sous-feuille partagée `_shared/vu_display.kicad_sch`. Ces projets restent la source des
  contours et des positions de pots pour les générateurs RGB.

## Reste à faire

- Banc : niveau DIN sur la première LED de la nappe la plus longue (3,3 V à travers 100 Ω), et
  rendu optique du 1204 dans la fenêtre 6 × 2 mm (spec §4).
- Firmware : six PIO WS2812, `led_chains.json`, plafond de courant, démarrage sur `SENSE_5V`.
- **Empreinte toggle NKK MN11** : `nexus:Toggle_NKK_MN11`, faite pour le MN11B2B1W03 (picots PC au pas de 4,7 mm, fiche NKK série M).
