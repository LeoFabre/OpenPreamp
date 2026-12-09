# Achats hors assemblage JLCPCB — traversant (30 septembre 2026, révisé CEM le 1er octobre)

> **Commandes passées le 16 octobre 2026 (un préampli)** :
> - **JLCPCB** : 7 cartes (lignes Y62–Y68), **367,15 € TTC** livré DHL Express DDP (248,89 € de cartes + 50,93 € de port +
>   67,33 € de droits et taxes) ;
> - **Mouser** : 21 lignes, **338,83 € HT** (≈ 406,60 € TTC), port offert ;
> - **LCSC** : 215 LED WS2812B-2020, 20 PHR-5, 30 embases + 30 femelles IDC 2×6 (`achats_lcsc_led_input_fx.csv`),
>   **37,72 $ port inclus**, Global Direct Standard (7 à 15 jours ouvrés).
>
> **28 octobre — colis Mouser du 16/10 perdu** (facture 93188638, FedEx 547987825026 annoncé livré, non reçu ;
> réclamation Mouser : remboursement, ou de quoi faire un deuxième préampli si le colis réapparaît). **Recommandé chez
> DigiKey** (commande 102553446), UPS Worldwide Saver DDP, 20 lignes, **425,84 €** (`achats_digikey_bom.csv` pour la
> base, quantités finales de Leo) : 50 RK09L1140A2U, **10 toggles MN11B2B1W03** (2 préamplis + 2),
> **50 + 50 IDC 2×8 Würth** (embases et femelles), 10 m de câble plat 16 et 12 voies, 100 contacts PH
> (bande coupée), embases XH/PH, borniers, 2 Pico H, 4 barrettes SSW-120, XLR5 2 + 2, 200 × 100 nF, 50 × 33 Ω,
> 20 × 1000 µF **ECA-1AHG102** (remplace l'ECA-1AM102 en rupture : Ø10 × 12,5, pas de 5 mm, même empreinte), flux,
> tresse. Les 35 pots à cran du 22/10 sont bien arrivés.
>
> Total électronique commandé : ≈ 774 € TTC + 37,72 $. Reste : les achats hors catalogue de la section Câblage (boutons,
> vis M2, câbles XH de 50 cm, pince PH).
>
> **Oubli relevé le 22 octobre : les 25 pots à cran central.** La commande Mouser du 16 n'a que des RK09L1140A2U, sans
> cran. Il faut **28 × Alps RK09L114001T** (25 + 3 de rab), son jumeau à cran central : même dessin Alps n° 4, donc
> même canon, même axe de 20 mm et même empreinte, rien à changer sur les cartes ni la tôle. Relevé le 22 octobre :
> **Mouser 688-RK09L114001T**, 758 en stock, 2,16 € HT au palier de 25 (28 × 2,16 = 60,48 € HT, port offert) ;
> **LCSC C470463**, 1 032 en stock, 1,399 $ au palier de 10 (28 × 1,399 = 39,17 $, plus le port). Les cartes Input et EQ
> sont nues : ces pots se soudent à la main, la commande n'a qu'à arriver avant leur montage. Les 25 A2U qui deviennent
> superflus restent en rab (deuxième préampli).
>
> **Alimentation externe, 23 octobre** : **commandé chez Mouser** (`achats_mouser_alim_paste.txt`) : 2 × SD-50A-5 +
> 2 × Switchcraft L722ASH = **75,70 € HT** (port offert à 75 €). Bloc 12 V : l'adaptateur Ledmo de Leo pour l'instant ;
> les Mean Well GST60A12-P1J seront pris chez Mouser une fois le compte professionnel (SIRET) validé, sinon sur Amazon. Blocs : Mean Well GST60A12-P1J sur Amazon (16,80 €,
> Mouser ne vend pas les blocs de table aux particuliers) ; d'ici là, l'adaptateur Ledmo 12 V 5 A de Leo. Pas de
> fusible d'entrée : le bloc et le SD-50A-5 se protègent seuls, la mère a F1 et F301. L'alim 5 V 10 A de l'ancien proto devient alim de banc ; l'embase IEC
> sourcing map achetée le même jour n'a plus d'usage (retour Amazon).
>
> **Commandé chez Mouser le 22 octobre : 35 × RK09L114001T**, 2,16 € HT au palier de 25, soit **75,60 € HT**. Le port
> n'est offert qu'**au-dessus de 75 €** (seuil vérifié au panier ce jour-là, et non plus 50 €) : d'où 35 pièces au lieu
> de 28, les 7 de plus servent de rab.

Quantités pour **un instrument** (mère ×1, Moses ×4, Master/Booth ×2, Input ×4, FX ×2, EQ ×3, EQ 2 bandes ×2),
plus une marge de casse. Prix unitaires relevés le 30 septembre 2026 : Digikey France (HT, EUR, à l'unité),
LCSC/JLCPCB (USD), et **Mouser France (HT, EUR, au palier de la quantité commandée, outil BOM, relevé à la main
par Leo — le site refuse la lecture automatisée)**. Fichier d'import Mouser : `achats_mouser_bom.csv`.

**Panier Mouser complet : 210,71 € HT** (port offert au-dessus de 50 € à l'époque ; 75 € au 22 octobre 2026), dont 135,80 € de pots (70 × 1,94 €) et
45,15 € de toggles NKK (5 × 9,03 €) : ces deux lignes font 86 % du total. Mouser est moins cher que Digikey sur
les deux (pot 1,94 contre 2,10 €, toggle 9,03 contre 9,88 €) : c'est là que se commande le traversant.

JLCPCB **ne livre pas de pièces en vrac avec les PCB** : les pièces s'achètent chez LCSC (même groupe), dans un
colis séparé (DHL DDP possible). Seule alternative pour les recevoir « dans la livraison des PCB » : confier à
JLCPCB l'assemblage traversant, qui est un autre devis.

## Traversant

| pièce | référence | qté (+ rab) | Digikey | LCSC / JLCPCB | note |
|---|---|---|---|---|---|
| Potentiomètre 10 kΩ lin, axe Ø6 méplat | Alps **RK09L1140A2U** | 40 (70 commandés le 16/10, dont 30 de rab) | 2,10 € ; **Mouser 1,94 €** | C470448, étendu, **sans stock** ; les variantes en stock (A66 1,27 $, A5P 1,37 $, A5E 2,38 $) sont de vrais Alps mais **ne conviennent pas** : canon M9 de 7 mm et axe de 12,5 / 15 mm au lieu de 12 et 20 mm (catalogue Alps RK09L) ; avec le PCB à 10 mm sous une tôle de 3 mm, le canon s'arrête dans la tôle (pas d'écrou possible) et l'axe dépasse à peine. A5P est en plus un 50 kΩ, A5E un logarithmique | **sans cran** : 20 Moses + 2 VU + 12 Input (RV1 gain, RV5-RV6 sends) + 6 FX |
| Potentiomètre 10 kΩ lin, axe Ø6 méplat, **cran central** | Alps **RK09L114001T** | 25 (35 commandés le 22/10) | **Mouser 688-RK09L114001T : 2,16 €** (palier 25, 758 en stock le 22/10) | **C470463**, 1,399 $ (palier 10, 1 032 en stock le 22/10) | même dessin Alps n° 4 que l'A2U (canon M9 de 12 mm, axe de 20 mm) : même empreinte, même perçage | **à cran** : les potards dont le 0 dB est au centre (−12..+12 dB) : 12 Input (RV2 high, RV3 mid, RV4 low × 4) + 9 EQ + 4 EQ2 (tous) |
| Toggle KILL | NKK **MN11B2B1W03** (picots PC droits 6,35 mm, canon M12 B1 sans collerette, levier B2 17,5 mm) | 4 (+1) | prix à vérifier au panier | à chercher | empreinte `Toggle_NKK_MN11` ; monter **écrou de façade AT503M + rondelle frein AT508 seulement** : le contre-écrou AT527M (2 mm) ne rentre pas sous la façade (corps 9,4 + rondelle 0,5 = 9,9 mm pour 10 mm). Ne PAS prendre le MN11B2**B3W01** : cosses à souder, et le canon B3 n'existe qu'en cosses (collerette de 18 mm + joint = 12,9 mm, ne rentre pas) |
| Embase IDC 2×8 droite (nappes VU) | Würth 61201621621 / 3M 30316-6002HB | 12 (+2) | 0,51 € (Würth) ; Mouser 0,533 € | C68234 0,13 $ (2.54-2*8P, stock 40 634) | 6 mère + 6 filles |
| Embase IDC 2×6 droite (nappes Input/FX) | Würth n'a pas de 12 points (WR-BHD saute de 10 à 14) ; rien d'équivalent en stock chez Mouser | 12 (+2) | LCSC seulement | **C9136** BOOMELE 2.54-2*6P verticale, 0,11 $ (stock 23 640). ⚠️ **Pas C60565** : c'est la version coudée (2.54-2*6P**W**Z) | 6 mère + 6 filles |
| JST XH 1×5 (EQ côté mère J26–J30, et CAN IN/OUT J3/J4 depuis l'intégration du port CAN) | **B5B-XH-A** | 7 (+1) | 0,17 € ; Mouser 0,172 € | C157991 0,085 $ | J26–J30 |
| JST XH 1×4 (Bela I²C seulement depuis la révision CEM : les CAN A/B sont devenus l'IDC J3) | **B4B-XH-A** | 1 (+1) | 0,15 € ; Mouser 0,146 € | C594232 0,25 $ (variante -G) | J2 |
| JST PH 1×5 (côté cartes EQ) | **B5B-PH-K-S** | 5 (+1) | 0,21 € ; Mouser 0,215 € | C594262 0,31 $ (stock 65) | la nappe EQ est XH côté mère, PH côté fille |
| Bornier 5 V et 12 V | Phoenix **MKDS 1,5/2-5,08** (1729128) | 2 | 0,81 € ; Mouser 0,817 € | C5183929 0,50 $ | J1 (5 V) et J5 (12 V du câble CAN) de la mère |
| **Alimentation (bloc externe)** | Mean Well **GST60A12-P1J** (12 V 5 A, 60 W, jack 5,5 × 2,1) | 1 | — | Amazon 16,80 € (Mouser réserve les blocs de table Mean Well aux pros) ; en attendant, l'adaptateur Ledmo 12 V 5 A de Leo (perso uniquement) | décision du 23 octobre : plus de 230 V dans le boîtier ; 12 V → J5 (CAN) et → SD-50A-5 |
| **Convertisseur 12 → 5 V** | Mean Well **SD-50A-5** (entrée 9,2–18 V, 5 V 10 A) | 1 (2 commandés) | Mouser 28,12 € HT | — | sortie → J1 et Bela (deux paires) ; VU ≈ 3,7 A + Bela ≈ 0,3 A, LED plafonnées à 4,5 A par le firmware |
| Embase jack d'alimentation panneau | Switchcraft **L722ASH** (2,0 mm, 7,5 A) | 1 (2 commandés) | Mouser 9,73 € HT | — | diamètre bon pour une fiche 5,5 × 2,1, mais **embase profonde de 12 mm** (mesuré le 3 novembre 2026). La fiche du Ledmo fait 10 mm : elle entre sans aller au fond et flotte. Mean Well P1J : 11 mm selon un seul distributeur, **à essayer à réception**. En attendant : câble du Ledmo coupé et vissé directement sur les bornes |
| **XLR5 femelle de panneau, à souder** (CAN IN, câblée sur J3 de la mère) | Neutrik **NC5FD-L-1** | 1 (+1) | à relever (NC5FAH, la version circuit imprimé, fait 5,98 €) | — | Mouser 568-NC5FD-L-1 ; 5 fils 0,25 mm² vers J3 |
| **XLR5 mâle de panneau, à souder** (CAN OUT, câblée sur J4) | Neutrik **NC5MD-L-1** | 1 (+1) | à relever (NC5MAH : 5,62 €) | — | Mouser 568-NC5MD-L-1 |
| **100 nF radial 2,54 mm** (curseurs des EQ ; et depuis le 5 octobre **tous** les condensateurs d'Input C1–C8 et de FX C1–C5) | Vishay **K104K15X7RF5TL2** | 13 + 42 (+5 = 60) | à relever € | — | empreinte `C_Disc_D3.0mm_W1.6mm_P2.50mm` |
| **33 Ω traversante 0204, debout P2,54** (R1 d'Input et de FX, série DOUT) | Vishay **SFR16S0000339FR500** (à vérifier : corps ≤ 3,6 × 1,6 mm) | 6 (+2 = 8) | à relever € | — | empreinte `R_Axial_DIN0204_L3.6mm_D1.6mm_P2.54mm_Vertical` |
| **LED RGB adressable WS2812B-2020** (D1 d'Input et de FX, posée à l'air chaud) | Worldsemi **WS2812B-2020-V6** | 12 (+8) : `achats_lcsc_led_input_fx.csv` | — (plus de sachet Adafruit) | **C52917434** (LCSC) | empreinte `nexus:LED_WS2812B-2020_HandSolder` ; sachet sensible à l'humidité (MSL 5a) : souder dans les 24 h après ouverture, sinon 4 h à 120 °C au four (LED en vrac, hors bande) |
| **1000 µF / 10 V radial D10 P5** (C4 mère, entrée 5 V) | Panasonic **ECA-1AM102** | 1 (+1 = 2) | 0,48 € (Digikey) | — | soudé à la main, polarité : + vers L1/R608 |
| Self 10 µH SRN8040 (L1 mère, **non montée**) | Bourns SRN8040TA-100M | 0 | — | — | option si le 5 V siffle : la monter et retirer R608 |
| Raspberry Pi Pico **H** (barrettes mâles déjà soudées) | **SC0917** | 1 | — ; Mouser 358-SC0917 | C7203002 (Pico nu) | monté sur supports, **démontable** (décision du 1er octobre) |
| Barrette femelle 1×20, 2,54 mm (support du Pico) | Samtec **SSW-120-01-T-S** | 2 | à relever | — | soudées dans les 40 trous de U1 (empreinte traversante, rien sous le module) ; empilement ≈ 11 mm + composants du Pico : vérifier la hauteur dans le boîtier |

## CMS soudés à la main

**Mère, Moses et VU arrivent assemblées de chez JLCPCB** (décision du 6 octobre 2026, 2 préamplis,
`COMMANDE_JLCPCB.md`). Le montage CMS maison au pochoir (`MONTAGE_CMS_MAISON.md`, liste complète par
`python3 hardware/common/kicad/tools/prepare_lcsc_order.py N`) reste documenté pour plus tard. Seule commande LCSC
de cette série : les LED d'Input et de FX, `achats_lcsc_led_input_fx.csv` (20 × C52917434 : 12 pour deux
préamplis + 8 de rab).


**Une seule pièce CMS, la LED des témoins d'Input et de FX** (5 octobre 2026). JLCPCB n'assemble la WS2812B-2020
qu'en « Standard » (≈ 37 € de frais fixes par carte) : Input et FX sont donc commandées **nues** et entièrement
soudées à la main, tout en traversant sauf D1, posée à l'**air chaud** sur l'empreinte à pastilles allongées
`nexus:LED_WS2812B-2020_HandSolder`. Méthode : un point de pâte Sn42Bi58 par pastille (ou, à défaut, étamage léger + flux), poser
la LED en respectant le repère de broche 1 (DOUT, marque de sérigraphie à l'extérieur de la pastille), chauffer
jusqu'à ce qu'elle se centre, retouche éventuelle au fer sur les pastilles qui dépassent. Économie sur la commande
JLCPCB : ≈ 88 € TTC pour deux préamplis (devis réel du 5 octobre, `DAUGHTERS.md`).

## Outillage et consommables du montage CMS (6 octobre 2026)

Avec la mère, Moses et VU assemblées, cet outillage sert aux 12 LED d'Input/FX (air chaud) et aux retouches.

Procédure : `MONTAGE_CMS_MAISON.md`. Plaque chauffante 200 × 200 mm 850 W achetée (AliExpress, ≈ 50 €).

| article | où | référence | prix indicatif |
|---|---|---|---|
| ~~Pâte à braser Sn63/Pb37~~ : **inutile depuis le passage à l'assemblé** (6 octobre 2026), retirée de la liste Mouser | — | Chip Quik SMD291AX10T5 | — |
| **Pâte à braser basse température Sn42Bi58** (138 °C), seringue 20 g, pour D1 d'Input/FX. **Jamais mélangée à de l'étain au plomb** (alliage à ≈ 96 °C) ; au frigo | Amazon | CHANXUAN JPT4258, commandée le 30 octobre 2026 | ≈ 7 € |
| **Flux gel no-clean**, seringue | **Mouser** | Chip Quik **SMD291** (910-SMD291, à vérifier) | ≈ 8 € |
| **Tresse à dessouder** 1,5 mm | **Mouser** | Chemtronics Soder-Wick **60-2-5** (à vérifier) | ≈ 4 € |
| Pinces brucelles fines, une droite et une coudée, antistatiques | Amazon / AliExpress | — | 5–10 € |
| Ruban Kapton 10–20 mm | Amazon / AliExpress | — | 3–5 € |
| Alcool isopropylique 99 % + petite brosse | pharmacie / Amazon (inflammable : pas chez Mouser) | — | 5–8 € |
| Microscope USB ou loupe x10 | Amazon / AliExpress | — | 15–25 € |
| Thermomètre de four (cuisson des LED à 70–75 °C) | supermarché / Amazon | — | 5 € |
| Bracelet antistatique (facultatif) | Amazon / AliExpress | — | 5 € |

Gratuit : cadre du pochoir = PCB de rab scotchés autour de la carte ; raclette = vieille carte plastique.

**30 octobre 2026 : tout l'outillage et les consommables du montage sont en main** (Leo) : ceux du tableau ci-dessus,
plus ceux du banc de test (Dupont femelle-femelle, barrettes mâles sécables, 2 barrettes femelles 1×20, fil fin 26–30 AWG),
le jonc PMMA Ø2, les écrous M3, la gaine thermo et les colliers, un câble DMX 5 broches et le kit IWISS SN-2549.
Reste hors de ce lot : le panier de visserie JLCMC (plus bas).

## Câblage (pas sur les cartes, mais nécessaire au montage)

- 6 nappes 16 fils (2×8 → 2×8) et 6 nappes 12 fils (2×6 → 2×6) : connecteurs IDC femelles à sertir
  (ex. Würth 61201623021, 0,64 € chez Digikey, 0,667 € chez Mouser, ×12 ; et 12 pos ×12) + câble plat 1,27 mm 16 et 12 voies.
  **Depuis le 15 octobre dans `achats_mouser_bom.csv`** : câble plat Würth WR-CAB 1 m en 16 voies (63911615521CAB)
  et 12 voies (63911215521CAB), **5 m de chaque depuis le 16 octobre** : la carte mère est dans le boîtier, seules les cartes filles sont en façade, et les nappes doivent laisser poser la façade à plat devant le boîtier (6 nappes d'environ 60 cm + rab) (BOM Mouser « OpenPreamp traversant
  2026-10-15 v2 », 324,13 € HT). **Les IDC 2×6 ne sont pas chez Mouser** : Würth WR-BHD saute de 10 à 14 points,
  et rien d'équivalent en stock (seulement des nappes Samtec toutes faites à 8-14 € pièce). Embase et femelle
  2×6 à prendre chez LCSC avec les LED : embase verticale **C9136** (BOOMELE 2.54-2*6P) et femelle à sertir
  **C5274609** (ZHOURI FC-2.54-12P, avec capot serre-câble, 0,08 $, stock 975), dans `achats_lcsc_led_input_fx.csv`.
  Boîtiers et contacts JST chez Mouser : XHP-5 / XHP-4 0,086 € ; **PHR-5 chez LCSC (C157953, JST, lot de 20)**, en rupture chez Mouser le 16 octobre 2026, SXH-001T-P0.6 0,035 €, SPH-002T-P0.5S 0,03 €.
- **5 câbles EQ, PH ↔ XH (décision du 1er octobre : on garde le PH sur les cartes EQ** ; le XH n'y rentre pas, 6,15 mm
  entre les soudures des pattes de pots contre 5,75 mm de boîtier) : côté mère, une **queue de cochon XH 5 points** tirée
  d'un câble XH tout fait coupé en deux ; côté carte EQ, un boîtier **PHR-5** et cinq contacts **SPH-002T-P0.5S** sertis
  sur les fils 26 AWG de la queue (le contact accepte 24–30 AWG). **Broche 1 du XH → broche 1 du PH**, et ainsi de suite.
- **Pince à sertir** pour les contacts PH (et XH si besoin un jour) : une pince à petits contacts, type **Engineer PA-09**
  ou **IWISS SN-2549**, 25 à 45 €, hors Mouser. Les pinces universelles ratent les contacts JST.
- **(Remplacé le 23 octobre : câbles faits maison, voir « Câbles XH / PH faits maison » plus bas.)** ~~Plus de sertissage côté XH (1er octobre)~~ : tous les câbles XH sont des câbles **JST XH tout faits**, achetés hors
  Mouser (Amazon, AliExpress, LCSC), fils 26 AWG, **50 cm** pour les câbles EQ (façade posée à plat devant le boîtier, carte mère dans le boîtier), 20 à 30 cm ailleurs, avec connecteur aux deux bouts et **broche 1 → broche 1**
  (« même sens »). Un câble coupé en deux donne deux queues de cochon prêtes à souder.
  - **5 points × 5 câbles** : quatre coupés en deux pour les 2 câbles mère ↔ XLR CAN (J3/J4, côté XLR soudé ; torsader
    CAN_H/CAN_L) et le côté mère des câbles EQ, un de rab.
  - **4 points × 1 câble** pour le Bela I²C (J2), selon le connecteur côté Bela.
  Les contacts SXH-001T-P0.6 et les boîtiers XHP-4 / XHP-5 sont retirés de la BOM Mouser.
- Câbles **DMX 5 conducteurs, 5 fils câblés** entre boîtiers (XLR5 mâle ↔ femelle), voir `../CE_CHECKLIST.md`.
- **Boutons commandés le 24 octobre sur AliExpress (86,94 € port compris, hors frais d'importation)** :
  50 × Tongxuan 12,5 × 15 noir à vis (0,74 €, prix de gros), 13 × Tongxuan 14 × 14 doré, 13 × Tongxuan 12,5 × 15
  rouge (doré ou rouge pour les 12 boutons de niveau, à choisir sur pièce ; le rouge n'existe qu'en 12,5),
  13 × trou en D 9,5 × 11 noir sans vis (EQ). La vis Tongxuan serre sur le méplat : le triangle, à l'opposé de la
  vis, pointe vers le haut au milieu de course d'après le dessin Alps n° 4 (plat vers les broches au milieu,
  broches au sud) — à vérifier sur un pot au cran central avant de monter les 65.
- **Boutons (sélection du 24 octobre, AliExpress)** — le RK09L a un axe métal Ø6 **à méplat** : boutons à vis ou à
  trou en D seulement (pas d'insert moleté « WH148 »). Tous les pots de toutes les cartes sont à 90°, un trou en D
  pointe donc pareil partout.
  - **EQ (13) + réglages Moses (16)** : trou en D **9,5 × 11** noir, trait blanc, 0,99 € (item 1005008064138753) — 29 ;
  - **petits (entrées, FX : 24) + réglages Moses en variante (16)** : Tongxuan alu moleté à vis **12,5 × 15** noir,
    0,65 € dès 50 (item 1005008593688808) — 40 ; les réglages Moses sont pris dans les deux tailles pour comparer ;
  - **niveaux + master (12)** : Tongxuan alu moleté à vis **14 × 14** doré, ≈ 0,76 € (item 1005008593831454) — 12.
  ≈ 70 € pour les trois lignes + port. Le générateur dessine ces boutons (`knob_*_d`) ; les `cap_*_d` restent la
  référence de placement des étiquettes gravées et des zones de cartes.
- Vis M2 des baffles et light guides : voir la visserie JLCMC.

## Visserie — panier JLCMC (23 octobre 2026, de quoi faire 10 préamplis et plus)

Inox A2 (entretoises en laiton), ≈ 7,50 € de pièces + port. Panier rempli, **pas encore commandé**.

| usage | réf. JLCMC | qté |
|---|---|---|
| baffles VU, ISO 7380 M2 × 8 (tête bombée six pans creux) | EDLG-S1-M2-L8 | 200 |
| light guides, ISO 7380 M2 × 6 | EDLG-S1-M2-L6 | 100 |
| carte mère sur entretoises, ISO 7380 M3 × 6 (deux par entretoise) | EDLG-S1-M3-L6 | 200 |
| alimentation, ISO 7380 M3 × 8 | EDLG-S1-M3-L8 | 100 |
| entretoises laiton M3 × 10 femelle-femelle | EJLD-U3-M3-L10 | 100 |
| rondelles plates M3 DIN 125 | EPDA-S1W-B-3 | 200 |
| rondelles éventail M3 | EPDK-3 | 100 |
| façade → flancs du boîtier, DIN 7991 M4 × 12 (et × 10) | EDLJ-S1-M4-L12 / -L10 | 50 + 50 |
| écrous M4 DIN 934, derrière le flanc | EMLA-S1W-BL1-M4 | 100 |
| rondelles éventail M4 (masse façade ↔ châssis) | EPDK-4 | 100 |

**Façade en M4, pas en M3** : les flancs du Sintron ont des trous lisses de Ø4,5 et la façade d'origine était tenue
par les poignées (goujons ≈ M4). Voir `../faceplate/README.md`. **Les deux tôles déjà coupées en M3 (Ø3,4) ne sont
pas repercées pour le premier montage (choix de Leo, 23 octobre)** : DIN 7991 M3 par l'avant, rondelle M3 et **écrou M3**
derrière le flanc (trou lisse Ø4,5) — écrous M3 à prendre en magasin de bricolage. Repercer à 4,5 / fraiser à 9,2
seulement le jour où l'on remonte les poignées.

**Câbles XH / PH faits maison (23 octobre)** : kit pince IWISS SN-2549 + boîtiers et contacts XH + nappe 10 fils de
1,5 m (≈ 30 €, Amazon). Les câbles XH tout faits d'Amazon sont trop courts (15–30 cm) et presque tous en 22 AWG, trop
gros pour les contacts PH (24–30 AWG). La nappe, refendue en deux bandes de 5 fils, donne 3 m : les 5 câbles EQ de
33 cm (XH 5 côté mère, PHR-5 + SPH-002T côté carte EQ, broche 1 → broche 1 ; 33 cm depuis le 2 novembre). Les câbles
CAN (J3/J4 → XLR5, 15–20 cm) prennent les fils 2, 3, 5 dans la nappe (CAN_L/CAN_H côte à côte, torsade en bonus).

**Fil 22 AWG (≈ 0,33 mm²), noir et rouge — REÇU (3 novembre 2026, Leo)** : fils 1 (GND) et 4 (+12 V) des deux câbles
CAN. Ils portent le 12 V des modules enfants et F301 laisse passer 2,5 A sans couper, trop pour le 26 AWG de la nappe.
22 AWG = le plus gros que prend un contact XH (le 16 AWG ne rentre pas) ; empreinte SN-2549 0,5 / AWG 22-20. Environ
1 m de chaque couleur suffit pour un préampli (4 × 20 cm).

**Fil d'alimentation 16 AWG (≈ 1,3 mm²) — EN MAIN (Leo, 3 novembre 2026)** : 12 V vers J5 et le SD-50A-5, 5 V du SD-50A-5
vers J1 et vers le Bela.

## Ordre de grandeur

Pots ≈ 136 € chez Mouser (70 × 1,94 €) : le poste dominant, loin devant tout le reste (toggles ≈ 45 €, connecteurs
et câblage ≈ 25 €, XLR ≈ 10 € la paire, Pico 3,4 €). La variante LCSC RK09L1140A66 à 1,27 $ est écartée (16 octobre 2026) : vrai Alps, mais canon de 7 mm et axe
de 12,5 mm, trop courts pour traverser la tôle à 10 mm du PCB. Seul levier restant : un toggle Ø6 d'une autre marque (≈ 30 € de moins, à valider
contre l'empreinte `Toggle_NKK_MN11` et la façade).

## Pièces imprimées (1er octobre 2026)

- **6 baffles VU**, un seul modèle imprimé 6 fois en deux pièces qui s'emboîtent : cadre noir + peigne blanc et translucide (`../vu_baffle/`) : filament **noir mat**, **blanc** et **translucide**
  (PETG naturel ou PLA translucide blanc), imprimante multi-matériaux. ≈ 6,4 cm³ de noir, 2,2 de blanc et
  1,4 de translucide par baffle.
- Vis : **12 × M2 × 8 tête cylindrique bombée ISO 7045**, deux par baffle, auto-taraudées dans la patte par le
  dessous du PCB (Moses et Master/Booth, même pièce).
- 7 light guides : voir `../light_guide/README.md`.

