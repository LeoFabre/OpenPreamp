# Fabriquer un main module — scénario complet, de la réception des colis au module testé

Écrit le 6 octobre 2026 pour la première série (2 préamplis) : **la mère, les Moses et les VU arrivent assemblées
de chez JLCPCB** ; Leo soude le traversant, les 12 LED d'Input/FX à l'air chaud, la mécanique et le câblage.
Documents détaillés auxquels ce guide renvoie :
- `pcb/MONTAGE_CMS_MAISON.md` — LED à l'air chaud, cuisson, orientation, retouches ;
- `pcb/ACHATS_A_LA_MAIN.md` — toutes les pièces, le câblage, l'outillage ;
- `pcb/ctrl_motherboard_smd_reordered/README.md` et `connector_map.csv` — la mère, broche par broche ;
- `vu_baffle/README.md`, `light_guide/README.md`, `faceplate/README.md` — la mécanique ;
- `CE_CHECKLIST.md` — sécurité et boîtier.

**Le firmware du Pico existe depuis le 5 novembre 2026** (`firmware/control_surface/`, voir son README), mais il n'a
pas encore été validé sur une façade montée. Ce guide va jusqu'au module **monté, câblé et testé carte par carte** ;
la mise en service complète (65 pots, VU pilotés par le moteur) se fait ensuite avec ce firmware.

Compter, pour un premier module : 3 à 4 séances de traversant (dont les LED d'Input/FX), 1 à 2 de mécanique et câblage.

---

## Étape 0 — Réception et inventaire (½ h par colis)

- **JLCPCB** : mère ×2 assemblées (+ 3 nues), Moses ×8 assemblées (+ 2 nues), VU ×4 assemblées (+ 1 nue), et en PCB
  nus Input ×10, FX ×5, EQ ×10, EQ 2 bandes ×5. Regarder chaque carte assemblée à la loupe : pièce manquante,
  LED de travers, pont de soudure sur les SOIC de la mère. Un défaut d'assemblage se réclame chez JLCPCB avec photo.
- **LCSC** : 20 LED WS2812B-2020 (`pcb/achats_lcsc_led_input_fx.csv`). **Ne pas ouvrir le sachet** (sachet
  métallisé, dessiccant, carte d'humidité) avant la séance Input/FX.
- **Mouser** : comparer à `pcb/achats_mouser_paste.txt`.

## Étape 1 — Préparer le poste (1 h)

- Une table dégagée, une fenêtre ou un petit ventilateur (fumées de flux), une bonne lumière.
- Fer à souder, pistolet à air chaud, plaque chauffante (facultative : Leo n'en a pas, la préchauffe se fait à l'air chaud).
- Bracelet antistatique si tu en as un ; sinon, toucher une partie métallique reliée à la terre avant de manipuler
  les LED et les cartes assemblées.
- Préparer le **banc de test des cartes filles** (étape 3) : quatre perfboards (50 × 70, 70 × 90, deux 30 × 70), un
  Raspberry Pi Pico H en MicroPython, des barrettes mâles et femelles, deux 33 Ω (celles de R1 d'Input/FX), des fils
  Dupont femelle-femelle.

## Étape 2 — S'entraîner à la LED à l'air chaud (½ séance)

Tu as 10 Input pour 8 utiles et 5 FX pour 4 : **une Input de rab sert d'entraînement**. Le rab de LED (8) permet
d'en sacrifier une ou deux. Flux, étamage léger des pastilles, LED posée à la brucelle par les côtés, air chaud
~300 °C buse fine, à 2–3 cm, en petits cercles jusqu'à ce qu'elle se recentre. Puis s'exercer à l'enlever et la
reposer. Faire cette séance **le même jour que l'étape 4b** (le sachet ouvert se soude dans les 24 h).

## Étape 3 — Le banc de test des cartes filles (à préparer une fois)

Tester chaque carte **avant le traversant** : les assemblées dès réception (un défaut se réclame à JLCPCB tant
qu'on n'a rien soudé dessus), Input et FX juste après leur LED.

**Le banc** est fait de modules sur perfboard, reliés par des Dupont femelle-femelle :
- une **base Pico** (plaque 50 × 70) avec le Pico H sur deux barrettes femelles, deux 33 Ω, une sortie 1×7
  (+5 V, GND, DIN, +3V3, puis trois ADC) et trois boutons à LED TL1240 (◀ GP16/GP17, ▶ GP18/GP19, ● GP22/GP21,
  LED par 330 Ω) ;
- un **poste par type de carte**, avec des picots debout aux positions de J1 : Moses / VU (70 × 90, 2×8), Input et
  FX (30 × 70, 2×6).

La carte se pose **LED vers le haut** sur les picots de son poste, pastille carrée de J1 sur le picot entouré, sans
rien souder sur elle : on teste avant le traversant, Input et FX compris. Chaque poste est placé pour que sa carte ne
couvre ni son entrée ni le Pico. La 33 Ω du 5 V sert de fusible si une carte est posée de travers ; celle du DIN
protège l'entrée de la LED. Plans trou par trou et tables de câblage : guide interactif (`assembly_guide/`, étapes
« Banc de test »), générés par `assembly_guide/bench.py` à partir des positions de J1 relevées dans les PCB.

Programme : `assembly_guide/scripts/main.py`, le firmware du banc, enregistré une fois sous `main.py` sur le Pico :
il démarre seul (chargeur USB, pas de PC). ◀ / ▶ choisissent le test, la LED de ● en clignote le numéro (1 Moses
36 LED, 2 VU 37, 3 Input / FX 1), ● le lance ; le choix survit à une coupure. Le numéro de test est écrit au feutre
sur chaque carte. **Effacer `main.py` avant de monter ce Pico sur la mère** : il y mettrait en sortie GP19 et GP21,
reliés aux toggles KILL 1 et 3. Sans boutons, `scripts/test_led.py` fait le même test depuis un PC (Thonny ou
`mpremote run`), avec `N` = 36 sur Moses, 37 sur VU, 1 sur Input et FX. Les deux allument les LED une par une, en rouge,
vert puis bleu, au timing de la fiche WS2812B-2020 (celui par défaut de MicroPython est hors tolérance pour cette
LED).

Lecture du résultat : **la première LED qui reste éteinte** désigne la panne, elle-même (soudure, orientation) ou
la soudure DOUT de la précédente. Une couleur fausse sur une seule LED : sa soudure (un canal mal soudé).

## Étape 4 — L'ordre des cartes

Chaque carte : **test des LED → traversant**. Les pots et les toggles attendent l'étape 6 (soudés façade montée).

### 4a. Tester les cartes assemblées (1 séance courte)

Moses ×4 avec `N = 36`, VU ×2 avec `N = 37` (étape 3). D37 de la VU est le témoin Booth : sur la VU Master il reste
éteint en usage, mais il est monté (une seule BOM) et doit s'allumer au test. Une LED morte : photo, réclamation
JLCPCB ; ou retouche à l'air chaud avec une LED de rab (`MONTAGE_CMS_MAISON.md`).

### 4b. Input ×4 et FX ×2 — la LED à l'air chaud, puis le traversant (1 séance)

1. LED D1 à l'air chaud (`MONTAGE_CMS_MAISON.md`) : un point de pâte Sn42Bi58 (138 °C) par pastille, la LED posée
   **repère de polarité du côté opposé au trait de sérigraphie de la broche 1**, air chaud jusqu'à ce qu'elle se centre
   (méthode de Leo, 31 octobre 2026 : 400 °C affichés, débit 4,5/10, préchauffe de 5 s sur chaque empreinte de pot
   en remontant vers la LED, puis la LED à 3 cm ; 1 à 2 s de plus après la fonte complète de la pâte, pas davantage). **Jamais d'étain au plomb sur ces joints** (Bi + Pb + Sn : alliage à ≈ 96 °C, fragile) :
   retouche à la même pâte ou au fil sans plomb. Sans pâte : étamage très léger, beaucoup de flux, ≈ 300 °C. Les LED restantes : sachet refermé avec le dessiccant ; plus de 24 h après, 4 h à 120 °C avant usage.
   **Puis C1** (100 nF entre +5 V et GND, le découplage de la LED) : sans lui, la LED se réinitialise dès qu'elle
   allume son rouge et semble l'avoir perdu (constaté le 31 octobre 2026 sur 4 Input : vert et bleu francs, pas de
   rouge ; la première testée a retrouvé un rouge stable une fois C1 soudé).
2. Test sur le poste Input ou FX du banc (étape 3), test 3.
3. Traversant : les autres condensateurs radiaux, R1, puis le connecteur IDC J1 au verso.

### 4c. EQ ×3 et EQ 2 bandes ×2 — traversant seul

Condensateurs radiaux, connecteur JST-PH au dos (`pcb/eq_block/README.md`).

### 4d. Moses ×4 et VU ×2 — le traversant

Connecteur IDC J1 (encoche dans le sens de la sérigraphie). Pots et toggle KILL : étape 6.

### 4e. La mère — le traversant (1 séance)

1. Inspecter les SOIC à la loupe (déjà fait à la réception).
2. Traversant : condensateur C4 1000 µF (**polarité : la bande « − » du condensateur côté GND, la patte longue dans
   le trou + de la sérigraphie**), borniers J1 (5 V) et J5 (12 V), embases IDC, JST, **les deux supports 1×20 du
   Pico** (souder le Pico **posé dans ses supports** pour qu'ils restent droits, puis le retirer).
3. **Avant toute mise sous tension**, au multimètre en mode continuité/résistance, carte nue :
   - entre +5V et GND (bornier J1) : pas de court-circuit (la valeur monte lentement à cause de C4 : normal) ;
   - entre +3V3 et GND ; entre +12V (J5) et GND.

## Étape 5 — Première mise sous tension de la mère seule

1. Pico **retiré**, aucune nappe branchée.
2. Alimenter J1 en 5 V : idéalement une alim de labo limitée à 0,3 A ; sinon le SD-50A-5 alimenté par le bloc 12 V, **sa sortie
   déjà réglée et vérifiée au multimètre** (étape 7). Mesurer le +5V sur la carte. Le +3V3 n'existe qu'avec le Pico en place : c'est son régulateur qui le fournit.
3. Couper, insérer le Pico, rallumer, mesurer le +3V3 (broche 5 d'une embase 2×8). Brancher le Pico en USB à l'ordinateur : il doit apparaître normalement. Les tests carte par carte se font avec `assembly_guide/scripts/test_mere.py`.
4. Brancher **une seule** carte fille (une VU par exemple) sur son connecteur, relancer le test LED depuis le Pico de
   la mère en utilisant la broche de sa ligne (GP2–GP5 pour Moses 1–4 sur J10–J13, GP9 pour la VU Master sur J14,
   GP15 pour Booth + témoins sur J15 ; `FIRMWARE_LED_CHAINS.md`). Puis les autres, une par une.

## Étape 6 — Mécanique : façade, pots, baffles, guides de lumière

**Le principe** : les cartes filles sont tenues par les écrous des pots sur la façade. Pour que les pots tombent
exactement dans leurs trous, **on les soude façade montée** :
1. Insérer les pots (broches au sud, l'ergot anti-rotation dans l'encoche du trou) et le toggle KILL dans leurs
   cartes **sans les souder**. **Sur les 13 pots EQ, couper d'abord l'ergot** à la pince coupante, à ras du flasque
   (leur trou est rond, sans encoche : avec l'ergot la carte ne plaque pas). La carte EQ, tenue par plusieurs
   canons, ne tourne pas sans lui.
2. **Avant la façade** : visser les **baffles VU** (Moses, VU) et les **guides de lumière** (Input, FX, Booth) par
   le dessous de la carte (vis M2 ; `vu_baffle/README.md`, `light_guide/README.md`), joncs PMMA de 12,1 mm en place.
3. Présenter la carte sous la façade, visser les écrous des pots (rondelle + écrou M9 côté façade) et du toggle
   (rondelle frein AT508 sur l'épaulement, écrou AT503M devant ; **pas de contre-écrou AT527M**), **serrer à la main**.
4. Vérifier que les doublures des baffles entrent dans les fenêtres et que les joncs sortent de leurs trous.
5. **Souder les pots et le toggle** dans cette position. Démonter si besoin, puis remonter en serrant normalement.
6. Boutons : les boutons à vis se posent en dernier, vis sur le méplat.

## Étape 7 — Câblage et alimentation

- **Nappes** : 6 en 2×8 (Moses, VU) et 6 en 2×6 (Input, FX), sertir les connecteurs IDC à la pince IDC ou au serre-joint
  entre deux cales de bois, **le fil rouge sur la broche 1 aux deux bouts**. La carte mère est dans le
  boîtier, seules les cartes filles sont en façade : **33 cm par nappe** (trois par mètre), validé le 01/11 sur Input A, la carte
  la plus éloignée, avec la mère au milieu du boîtier (sous la limite FX / Moses). Plaquer les nappes contre la tôle et les brider pour le fonctionnement. Chaque embase de la mère porte le nom de sa carte.
- **EQ** : 5 câbles XH (côté mère) ↔ PH (côté EQ) faits maison (nappe 10 fils du kit IWISS refendue en bandes de 5), 33 cm comme les nappes (essayer d'abord l'EQ 8k-16k, la plus éloignée), broche 1 sur broche 1, sertis à la pince IWISS SN-2549. **Attention :
  l'EQ 2 bandes n'a pas le même brochage que l'EQ 3 bandes** (README des deux cartes).
- **CAN** : J3 → XLR5 femelle, J4 → XLR5 mâle, 15–20 cm, paire CAN_H/CAN_L torsadée (brochage dans
  `connector_map.csv`). Ne jamais brancher autre chose qu'un module nexus sur ces XLR : la broche 4 porte du 12 V.
- **Alimentation externe** (`CE_CHECKLIST.md`) : bloc 12 V (Mean Well GST60A12-P1J ; Ledmo 12 V 5 A en attendant) → embase jack
  Switchcraft L722ASH → **J5** (12 V du câble CAN) et entrée du **SD-50A-5** ; sortie 5 V du
  SD-50A-5 → **J1** et → **Bela**, deux paires ≥ 1 mm² en étoile depuis ses bornes. Régler son V.ADJ vers 5,1 V en
  charge. Châssis relié au 0 V en un seul point (vis de H1–H4).
- Façade, fond et capot au même potentiel (vis + rondelles éventail, pas de peinture ni d'anodisation sous les
  contacts : l'anodisation de la façade est masquée autour des vis).

## Étape 8 — Ce qu'il restera à faire

- **Le firmware du Pico** : le flasher (`firmware/control_surface/README.md`) et le valider. Sans Bela, les barres de
  niveau suivent leurs pots à faible luminosité. **Effacer d'abord le `main.py` du banc** (GP19/GP21 = toggles KILL).
- **La liaison avec le Bela** : I²C sur J2 (AD-11), protocole `native-preamp/surface/SurfaceProtocol.h`. Reste à
  valider le bus Qwiic, puis le sens de chaque pot et de chaque kill (`SurfaceMap.h`).
- Les mesures de banc listées dans `pcb/DAUGHTERS.md` et `CE_CHECKLIST.md` (niveau DIN sur la nappe la plus longue
  à l'oscilloscope, bruit des pots, essai d'écoute LED à fond).
