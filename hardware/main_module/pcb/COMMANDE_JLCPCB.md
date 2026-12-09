# Commande JLCPCB, carte par carte (devis manuel)

> **Mode actuel (6 octobre 2026) : 2 préamplis, mère / Moses / VU assemblées** (colonne « 2 préamplis » du tableau
> ci-dessous ; Input, FX, EQ nues). **Panier reconstruit le 16 octobre (lignes Y62–Y68)** : coins arrondis des cartes filles
> (contour à la cote exacte, vérifiée dans les gerbers), textes de travail retirés, branding OpenPreamp / Dubplex Audio en
> capitales, **Confirm Parts Placement : Yes** sur les 3 cartes assemblées (0,40 € chacune, validation automatique au bout
> de 72 h sans réponse). **248,89 € de marchandise**, BOM appariées à 100 % (mère 26/26, Moses 4/4, VU 4/4), cuisson des LED
> 7,07 € sur Moses et VU. Panier du 15 octobre (Y43–Y49) :
> 247,70 € de marchandise + 48,57 € DHL Express DDP. Panier précédent, 6 octobre : mère 5 PCB / 2 assemblées Economic
> 79,37 € ; Moses 10 ENIG / 8 Standard 78,85 € ; VU 5 ENIG / 4 Standard 66,72 € (cuisson des LED 7,05 € incluse
> sur Moses et VU) ; Input 10 nues 7,99 € ; FX 5 nues 4,62 € ; EQ 10 nues 5,59 € ; EQ 2 bandes 5 nues 4,62 €.
> **248,19 € + DHL Express DDP 50,55 € + droits et taxes 67,10 € = 365,84 € TTC**. LED d'Input/FX :
> `achats_lcsc_led_input_fx.csv` (LCSC). Le montage tout à la main (PCB nus + 3 pochoirs, 178,70 € TTC pour un
> préampli, `MONTAGE_CMS_MAISON.md`) a été chiffré puis écarté : l'assemblé revient moins cher par préampli.

Branding des cartes filles (au dos : « openpreamp » + « NOM V1 » et « dubplex audio », Univox Dubplex, police
trait de KiCad sur FX et les EQ faute de place) : `hardware/common/kicad/tools/add_branding.py`, à relancer après
toute régénération d'une carte fille (idempotent ; voir son en-tête pour `FONTCONFIG_FILE`).

Préparer les fichiers (régénère gerbers, BOM et placement, vérifie les couches de chaque zip) :

```sh
~/Applications/KiCad/KiCad.app/Contents/Frameworks/Python.framework/Versions/3.9/bin/python3 \
    hardware/common/kicad/tools/prepare_jlcpcb_order.py
```

Résultat : `hardware/main_module/pcb/commande_jlcpcb/<NN>_<carte>/`, ignoré par git. Dans chaque dossier, **seulement**
ce qu'on envoie : `<carte>-gerbers.zip`, et pour les cartes assemblées `bom_jlcpcb.csv` + `cpl_jlcpcb.csv`.
Ne jamais envoyer le `<carte>-cpl.csv` qui traîne dans `gerbers/` (format kicad-cli, sans correction de rotation),
ni un zip antérieur au 5 octobre 2026 (Moses et VU y étaient lues en 4 couches).

Page : <https://cart.jlcpcb.com/quote>, connecté. Une ligne de panier par carte, tout dans **une seule commande**
(un seul port, et la cuisson de la LED est comptée par commande d'assemblage).

## Quantités

| dossier | carte | couches | finition | 2 préamplis : PCB / assemblées | 1 préampli : PCB / assemblées |
|---|---|---|---|---|---|
| 01 | `ctrl_motherboard_smd_reordered` | **4** | LeadFree HASL | 5 / 2 | 5 / 2 (minimum d'assemblage) |
| 02 | `moses_band_rgb` | 2 | **ENIG** | 10 / 8 | 5 / 4 |
| 03 | `vu_strip_rgb` | 2 | **ENIG** | 5 / 4 | 5 / 2 |
| 04 | `input_strip_rgb` | 2 | LeadFree HASL | 10 / — (nue, soudée à la main) | 5 / — |
| 05 | `fx_returns_rgb` | 2 | LeadFree HASL | 5 / — (nue, soudée à la main) | 5 / — |
| 06 | `eq_block` | 2 | LeadFree HASL | 10 / — (traversant, à la main) | 5 / — |
| 07 | `eq_block_2band` | 2 | LeadFree HASL | 5 / — | 5 / — |

**PCBA Qty** : vérifier sur la page que la quantité assemblée se règle librement entre 2 et la quantité de PCB.
Si JLCPCB n'offre que des paliers, prendre le palier juste au-dessus (8 Moses → 10).

## Réglages

**PCB** (toutes les cartes) : laisser la détection (couches, dimensions) **et vérifier la ligne « Detected N layer
board »** contre la colonne couches ci-dessus ; épaisseur 1,6 mm ; Different Design **1** ; Delivery Format
**Single PCB** ; Via Covering **Tented** (une autre option coûte ~15 €) ; finition selon la colonne ci-dessus
(décision du 5 octobre 2026) : **ENIG sur Moses et VU**, les cartes à 36 et 37 LED WS2812B-2020, dont les pastilles de
0,7 mm veulent une surface plate (le HASL bombé fait basculer ou relever les petites LED à la refusion) ; **LeadFree HASL
partout ailleurs** (RoHS, donc CE ; HASL au plomb exclu). Relevé du 5 octobre, 5 exemplaires : ENIG ≈ +17 $ par
carte, LeadFree HASL ≈ +1,2 $ (+5,4 $ sur la mère) ; l'OSP, au prix du HASL au plomb, a été écarté parce que tout le
traversant se soude à la main après coup et que les pastilles de fixation M3 restent à nu.

**PCB Assembly** : **Economic pour la mère (01)**, **Standard pour Moses et VU (02, 03)** ; Input et FX (04, 05) sont commandées **nues** depuis le
5 octobre 2026 (tout en traversant, LED posée à l'air chaud, voir `ACHATS_A_LA_MAIN.md`) : JLCPCB
n'accepte la WS2812B-2020 qu'en Standard (« Standard Only »), et l'impose de toute façon si on la coche. En
Standard, **resélectionner la finition après avoir activé l'assemblage** (elle revient à OSP) et **taper** la
quantité assemblée dans son champ ; **Top Side** (aucun CMS au verso, vérifié par l'export) ; Tooling holes
**Added by JLCPCB** ; **Confirm Parts Placement : Yes** (JLCPCB envoie ses photos de placement à valider avant de
poser : la dernière chance de rattraper une rotation) ; **Bake Components** : JLCPCB l'impose pour la LED
WS2812B-2020 (MSL 5a), ≈ 8 $ et +2 jours par commande d'assemblage.

Au « Save to cart » : choisir la **Product Description** (« Audio and Video Appliance / Audio Equipment - HS
Code 851890 ») et **confirmer la cuisson** (fenêtre « Baking Required »), puis re-cliquer « Save to cart ».
Au paiement, choisir **DHL Express (DDP)** (le DHL Express proposé par défaut n'est PAS DDP). Devis réel du
5 octobre 2026 dans `DAUGHTERS.md` : 469,49 € TTC livré pour 2 préamplis.

Puis NEXT → BOM = `bom_jlcpcb.csv`, CPL = `cpl_jlcpcb.csv`. Chaque ligne de BOM doit trouver sa pièce : un code
LCSC est donné partout, aucune ne doit rester « unmatched ».

## Contrôle de l'aperçu (Component Placements)

Coordonnées absolues KiCad dans les gerbers comme dans le placement : **chaque composant doit tomber sur ses
pastilles**. Un décalage d'ensemble = mauvais fichier (le `-cpl.csv` de `gerbers/`, ou un zip périmé).

Ce qui a un sens, et comment le lire dans l'aperçu :

| boîtier | où | repère à contrôler |
|---|---|---|
| **WS2812B-2020** (LED RGB adressable, 2,2 × 2,0 mm, éclaire vers le HAUT, 4 pastilles aux coins) | Moses D1–D36, VU D1–D37 (Input et FX : posées à la main) | le **point de broche 1** du modèle JLCPCB (broche 1 = DOUT) doit être sur la pastille **DOUT**, celle qui part vers la LED **suivante** de la chaîne. Les LED ne sont **pas toutes dans le même sens** : le routeur les tourne pour que DOUT soit en aval, donc 0°/180° en alternance par colonne sur Moses (une colonne monte, l'autre descend), 90°/270° par rangée sur la VU. Dans une même colonne, toutes identiques. Broches : 1 DOUT, 2 GND, 3 DIN, 4 VDD (VDD reliée à l'épine +5 V large de 0,5 mm) |
| SOIC-16 CD4051 ×9, SOIC-8 SN65HVD230, LM393 | mère | point de broche 1 du modèle sur le repère broche 1 de la sérigraphie |
| SOT-23 (2N7002, BSS138, NUP2105L) | mère Q301–Q304, D301 | les trois pattes sur les trois pastilles ; la patte seule du côté de la pastille seule |
| D_SMA (SS14, SMAJ5.0A, SMAJ15A), SOD-123 1N4148W ×4 | mère D1, D2, D302, D303–D306 | **barre de cathode** du modèle du côté de la barre de la sérigraphie |
| CP_Elec 100 µF ×2 | mère C1, C2 | le **−** du condensateur du côté du − de la sérigraphie |
| ACT45B (self de mode commun CAN) | mère L301 | repère broche 1 ; enroulements 1-4 et 2-3 (pas 1-2 / 3-4) |
| fusibles 2920, R/C 0805/1206 | partout | pas de polarité : seulement centrés sur leurs pastilles |

Les corrections de rotation par boîtier sont dans `ROTATION` de `export_jlcpcb.py` (SOT-23 180°, SOIC −90°,
WS2812B-2020 0° : empreinte KiCad et EasyEDA identiques, SMA 0°, électrolytique 0°), vérifiées une fois contre la bibliothèque EasyEDA/JLCPCB. **Si un boîtier
sort tourné dans l'aperçu, corriger là**, relancer `prepare_jlcpcb_order.py` et renvoyer le CPL ; ne pas corriger à
la main dans l'éditeur JLCPCB (la correction serait perdue à la commande suivante).

## Ce que coûte la commande

`python3 hardware/common/kicad/tools/quote_jlcpcb.py` (5 de chaque, tout assemblé) ; le détail et l'historique
sont dans `DAUGHTERS.md`. Panneau de toutes les cartes filles testé le 5 octobre 2026 et écarté : ≈ 110 € de plus
pour 2 préamplis (suppléments « plusieurs designs » de 18 € côté PCB et 37 € côté assemblage, port doublé).
