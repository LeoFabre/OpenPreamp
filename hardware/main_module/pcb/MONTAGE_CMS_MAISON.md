# Montage CMS à la maison — pochoir, pâte, plaque chauffante

> **Mise à jour du 6 octobre 2026 (soir) : la première série passe finalement en assemblé JLCPCB** (mère, Moses,
> VU ; `COMMANDE_JLCPCB.md`). Ce document sert aux LED d'Input/FX, aux retouches, et au jour où un montage complet
> à la main redeviendrait intéressant.

Décision initiale du 6 octobre 2026 : la première série se fabrique **à la main**, un préampli à la fois. JLCPCB ne livre
que les **PCB nus** et les **pochoirs** (`COMMANDE_JLCPCB.md`) ; les CMS viennent de LCSC
(`achats_lcsc_cms_<N>preampli.csv`, généré par `hardware/common/kicad/tools/prepare_lcsc_order.py N`), le
traversant de Mouser (`ACHATS_A_LA_MAIN.md`). L'assemblage JLCPCB ne reviendra que si le débit le justifie.

## Matériel (≈ 80–120 €, une fois)

- **Plaque chauffante de refusion** ≥ 200 × 200 mm (la mère fait 182 × 80) avec réglage de température.
- **Pâte à braser** Sn63/Pb37 (fond à 183 °C, la plus tolérante) ou SAC305 (sans plomb, 217 °C). Éviter la
  basse température Sn42/Bi58 : soudures cassantes, et un préampli se transporte.
- Flux en gel, pinces brucelles fines (non magnétiques de préférence), spatule ou carte plastique pour le
  pochoir, ruban Kapton, alcool isopropylique, **loupe ou microscope USB**, tresse à dessouder.
- Le pistolet à air chaud sert aux retouches et aux LED d'Input/FX (une LED par carte, pas de pochoir).

## Les LED WS2812B-2020 craignent l'humidité (MSL 5a)

Fiche Worldsemi WS2812B-2020-V6 :
- **Sachet scellé** (dessiccant + carte d'humidité) : rien à faire. Ne l'ouvrir que le jour du montage.
- Une fois ouvert : **refusion dans les 24 h** (T < 30 °C, HR < 60 %). Ce qui reste : sachet refermé avec le
  dessiccant, et **cuisson avant la séance suivante** : **24 h à 70–75 °C** pour une bande entière, ou
  **4 h à 120 °C** pour des LED en vrac (pas la bande plastique à 120 °C).
- Pâte déposée → LED posées et refondues **dans l'heure**.
- **Ne jamais appuyer sur la lentille** (gel souple) : saisir la LED par les côtés.
- Refusion : préchauffage 150–200 °C 60–120 s, liquidus 217 °C (SAC) pendant 45–90 s, **pic 245 °C maxi**
  mesuré sur le boîtier, moins de 6 min au total. Avec du Sn63, viser 215–225 °C de pic.
- **D1 d'Input/FX (air chaud, 30 octobre 2026)** : pâte basse température **Sn42Bi58** (liquidus 138 °C), air chaud
  (méthode de Leo, réussie du premier coup sur plusieurs Input le 31 octobre 2026 : station à 400 °C affichés,
  débit 4,5/10, buse fine ; préchauffe de 5 s sur chaque empreinte de pot, de la plus éloignée vers la LED, le cuivre
  de masse pompant la chaleur ; puis la LED à environ 3 cm ; 1 à 2 s de plus après la fonte complète de la pâte, pas
  davantage, c'est la durée qui abîme la LED ; puis **C1**, le découplage, sans lequel la LED se réinitialise dès
  qu'elle allume son rouge). **Jamais d'étain au plomb
  sur ces joints** : Sn + Pb + Bi forment un eutectique vers 96 °C, fragile ; retouche à la même pâte ou au fil
  sans plomb.

## Ordre de travail, par carte

1. Nettoyer le PCB (alcool). Fixer le PCB au Kapton sur une chute de PCB de même épaisseur, poser le pochoir
   (aligner sur les pastilles), étaler la pâte en un passage franc, retirer le pochoir à la verticale.
2. Poser **d'abord les CI et les pièces polarisées** (mère), **puis les LED**, puis le passif.
3. Refusion sur la plaque. Laisser refroidir sans toucher.
4. Inspection à la loupe : ponts entre broches des SOIC, LED décentrées ou soulevées (une LED bien soudée est
   **à plat**, la soudure visible dans les demi-lunes de ses quatre coins).
5. **Tester avant de souder le traversant** (voir plus bas).
6. Souder le traversant (pots, connecteurs, condensateurs radiaux…).

Conseil pour la toute première Moses : refondre **D1 et ses condensateurs seuls**, tester que D1 s'allume dans
la bonne couleur, puis poser le reste et refondre une deuxième fois. Une erreur d'orientation sur 36 LED se
paie cher ; sur une seule, elle coûte deux minutes.

## Orientation des LED : la seule vraie difficulté

Broches : **1 DOUT, 2 GND, 3 DIN, 4 VDD**. La sérigraphie marque la **broche 1 (DOUT)** d'un coin coupé (empreinte
KiCad) ou d'un trait à l'extérieur de la pastille (empreinte soudure main d'Input/FX).

**Le repère de la LED est la bande verte du dessous** (fiche WS2812B-2020-V6, page 2 : vue de dessous et dessin des
pastilles) : elle court le long du côté **DO / GND** (broches 1 et 2). **La bande verte se pose donc du côté du repère
de broche 1 de la sérigraphie** (colonne DOUT / GND). Le « polarity mark » de la vue de dessus est sous la résine et
se voit mal : se fier à la bande verte. À vérifier sur la première LED (étape ci-dessus) avant de poser les autres :
si D1 reste éteinte, elle est tournée de 180°.

Les LED ne sont **pas toutes dans le même sens** (le routage met DOUT vers la LED suivante) :

| carte | LED | sens |
|---|---|---|
| Moses | D1–D18 (colonne de niveau, chaîne vers le haut) | toutes identiques, repère broche 1 en haut à gauche |
| Moses | D19–D36 (colonne de réduction de gain, chaîne vers le bas) | toutes tournées de 180° par rapport à D1–D18 |
| VU | D1–D18 (une rangée) | toutes identiques (90°) |
| VU | D19–D37 (l'autre rangée, et le témoin D37) | toutes tournées de 180° par rapport à D1–D18 |
| Input, FX | D1 | une seule, repère broche 1 au trait de sérigraphie |

« Haut / gauche » : carte vue côté composants, sérigraphie lisible. La règle à retenir : **dans une colonne, la
sérigraphie dit tout** — chaque LED reproduit le repère de sa propre empreinte.

## Tester une carte fille seule

Avant le traversant, avec un Pico (ou un Arduino) et une alim 5 V de labo limitée à ~0,5 A :
- relier 5 V, GND et DIN aux broches du connecteur J1 (Moses/VU : +5V 1 et 3, GND 2/4/6, DIN 7 ; Input : DIN 10 ;
  FX : DIN 7 — voir `FIRMWARE_LED_CHAINS.md`), ajouter 300–500 Ω en série sur DIN si le fil est long ;
- lancer un programme de test NeoPixel (Adafruit NeoPixel / MicroPython `neopixel`, 800 kHz, ordre GRB) qui
  allume les LED une par une : la première LED éteinte de la chaîne désigne la soudure à reprendre (elle-même ou
  sa voisine amont).
- Courant : une LED en blanc à fond fait 36 mA ; tester à faible luminosité.

## Retouches

Une LED à reprendre : flux, air chaud ~300 °C buse fine, l'enlever à la brucelle par les côtés quand la soudure
fond, nettoyer à la tresse, étamer légèrement, reposer une LED neuve (cuite) et rechauffer. Éviter de chauffer
longtemps les voisines : protéger au Kapton.
