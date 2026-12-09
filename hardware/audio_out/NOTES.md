# Carte de sortie audio — notes de travail

**Statut : exploration. Rien n'est décidé, rien n'est dessiné.** Ce fichier rassemble ce
qui a été établi sur le Bela Gem Multi et les premiers raisonnements sur une carte de
sortie symétrique. Il sera remplacé par une vraie spec le moment venu.

Ouvert le 2026-09-19, en marge du routage de `moses_band_rgb`.

---

## 1. Le Bela Gem Multi — ce qui est établi

Source : dépôt matériel officiel, **CC-BY-SA**, schémas KiCad publics —
[`BelaPlatform/bela-hardware`](https://github.com/BelaPlatform/bela-hardware), répertoire
`GemMulti/GemMulti_rev_A4/`.

### Chaîne de sortie

Chaîne complète, **tracée depuis la netlist exportée** du projet KiCad (canal 0) :

```
ES9080Q (IC7) pin 5  "OUT1_5"
   └─ R31 330 Ω ──┬── IC9B entrée (+)          ┐ passe-bas anti-repliement
                  └── C45 2,2 nF ── GNDA       ┘ fc ≈ 219 kHz
   IC9B (MC33204) — ampli op NON INVERSEUR, alimenté en ±5 V
      R35 22k/0,5 %   de l'entrée (−) vers GNDA
      R41 16,9k/0,5 % de l'entrée (−) vers la sortie
      gain = 1 + 16,9/22 = 1,768  →  +4,95 dB
   └─ R46 100 Ω série ── /LINE_OUT2 ── connecteur J7 (2x11 pas pair/impair)
```

| | |
|---|---|
| DAC | **ES9080Q**, 8 canaux, alimenté en **+3V3** avec pompe de charge interne (`AVCC_CP`) |
| Étage de sortie | **MC33204**, ampli op rail-à-rail, **±5 V** |
| Gain de l'étage | **+4,95 dB** (×1,768) |
| Filtre | passe-bas RC à **~219 kHz** |
| **Impédance de sortie** | **100 Ω** — confirmé, résistance série `R46` |
| Sorties | `OUT0`…`OUT7` vers J7, **couplées en continu** |

Les résistances à 0,5 % ne servent donc pas à une conversion différentielle comme je
l'avais d'abord supposé, mais à **l'appariement du gain entre les huit canaux** — ce qui
compte pour un vumètre et pour du multicanal.

### Entrées / sorties et format

**10 entrées et 10 sorties audio, dont 8 couplées en continu, 24 bits / 96 kHz.**
Source : [page produit Bela Gem](https://bela.io/products/bela-gem-stereo-and-multi/).

Ce sont donc **8 voies candidates** à une sortie symétrique. C'est ce nombre qui
dimensionnera la carte, et son coût.

### Alimentations à bord

| rail | origine |
|---|---|
| +3V3, +3.3VA, +1V8, +5V, +5VA | LDO `MIC5317`, perles de ferrite `MPZ1608S121` |
| **−5 V** | **`LM27761`** — pompe de charge inverseuse à LDO intégré |
| `BAT.VIN` / `BAT.TEMP` | entrée batterie prévue |

⚠️ **Le −5 V est dimensionné pour les amplis op du Gem.** Ne pas prévoir d'y puiser pour
alimenter une carte externe : c'est une pompe de charge, son courant disponible est
limité et partagé avec l'étage de sortie du DAC.

### Le plafond d'excursion

L'étage tourne en **±5 V** avec un ampli op rail-à-rail : excursion maximale ≈ ±4,8 V,
soit 3,39 Vrms = **+12,8 dBu**, plafond matériel.

L'ES9080Q est annoncé avec un **driver de ligne intégré à 2 Vrms**. Mais 2 Vrms × 1,768
donnerait 5,0 V crête, **au-delà du plafond** : le DAC ne peut donc pas tourner à son
maximum dans ce montage. D'où l'encadrement suivant :

| niveau réel du DAC | sortie sur J7 | |
|---|---|---|
| 1,0 Vrms | 1,77 Vrms = **+7,2 dBu** | 52 % des rails |
| 1,4 Vrms | 2,48 Vrms = +10,1 dBu | 73 % |
| 1,6 Vrms | 2,83 Vrms = +11,3 dBu | 83 % |
| 2,0 Vrms | ~~3,54 Vrms~~ | **écrête** |

👉 **La sortie réelle est donc entre +7 et +12 dBu.** L'écart restant dépend du réglage de
pleine échelle de l'ES9080 (registre de volume/gain), que le schéma seul ne révèle pas.

---

## 2. Ce qui manque encore

### Bloquant pour dimensionner le gain

**Le réglage de pleine échelle de l'ES9080.** Le gain de l'étage (+4,95 dB), le plafond
des rails (+12,8 dBu) et l'impédance de sortie (100 Ω) sont maintenant établis ; il ne
reste que le niveau que le DAC délivre réellement, qui borne la sortie **entre +7 et
+12 dBu**.

👉 **Un multimètre suffit, pas besoin d'oscilloscope** : jouer une sinusoïde à 1 kHz à
pleine échelle et mesurer en **volts alternatifs** sur `LINE_OUT`. Les multimètres à
réponse moyenne sont calibrés pour la sinusoïde, donc la lecture est directe. Le
multimètre ne montrera ni la forme d'onde ni le plancher de bruit, dont on n'a pas besoin
pour dimensionner un gain.

### Utile pour affiner

- **L'offset continu** en sortie — les sorties sont couplées en continu. Mesure en **volts
  continus**, sortie au repos. Détermine s'il faut une liaison capacitive avant le driver.
- **Bruit et distorsion du ES9080** en sortie, pour vérifier que l'étage aval ne dégrade
  rien.

---

## 3. La sortie symétrique — premiers raisonnements

### Les niveaux en jeu

| | niveau |
|---|---|
| Gem Multi, sortie réelle | **entre +7 et +12 dBu** (encadré ci-dessus) |
| Gem Multi, plafond matériel | +12,8 dBu |
| Ligne pro, niveau nominal | +4 dBu |
| Ligne pro, écrêtage typique | +20 dBu |
| Ligne pro, écrêtage généreux | +24 dBu |

Gain manquant selon l'hypothèse basse ou haute :

| | vers +20 dBu | vers +24 dBu |
|---|---|---|
| si sortie +7,2 dBu | +12,8 dB | +16,8 dB |
| si sortie +11,3 dBu | +8,7 dB | +12,7 dB |

Un driver symétrique en apporte déjà **6 dB** par sa nature différentielle. Il reste donc
**+3 à +11 dB** à trouver selon l'hypothèse et la cible — soit un seul étage d'ampli op,
soit rien du tout si on se contente de +20 dBu depuis l'hypothèse haute.

⚠️ Ce chiffre corrige une estimation antérieure de ~21 dB, qui était tirée des
spécifications du **Bela original** (0,71 Vrms, −0,8 dBu) et non du Gem. Le Gem part de
bien plus haut.

### Chaîne envisagée

```
OUT0..7  ->  [liaison capacitive ?]  ->  [gain 0 a +6 dB ?]  ->  driver symetrique  ->  XLR
              selon l'offset DC          selon la mesure        THAT1646 / DRV134
```

### ✅ Driver retenu : **THAT1646** (décidé le 2026-09-19)

Retenu pour la technologie *OutSmarts* — voir la comparaison ci-dessous. Fiche technique :
[THAT 1606/1646, doc 600078 rév. 07](https://thatcorp.com/datashts/THAT_1606-1646_Datasheet.pdf).

#### Brochage (DIP-8 et SO-8, identiques)

| broche | | broche | |
|---|---|---|---|
| 1 | `Out−` | 5 | `Vee` |
| 2 | `Sns−` | 6 | `Vcc` |
| 3 | `Gnd` | 7 | `Sns+` |
| 4 | `In` | 8 | `Out+` |

Brochage compatible TI DRV134/DRV135 et Analog Devices SSM2142 — on peut changer d'avis
sans redessiner.

#### Caractéristiques utiles

| | |
|---|---|
| Impédance d'entrée | 5 kΩ typ (4 kΩ min) |
| **Gain, charge 100 kΩ** | **6,00 dB** typ (5,80 à 6,20) |
| **Gain, charge 600 Ω** | **5,30 dB** typ (5,00 à 5,60) |
| Niveau de sortie max | **+27,5 dBu** à 0,1 % THD+N |
| Impédance de sortie | 50 Ω typ (40 à 60) |
| Distorsion | 0,0007 % (20 Hz–5 kHz), 0,002 % à 20 kHz |
| Bruit de sortie | −101 dBu (22 Hz–20 kHz, symétrique) |
| Réjection d'alimentation | 107 dB typ |
| Excursion de sortie | `Vcc − 2,2 V` typ, à vide |
| **Consommation au repos** | **4,9 mA** typ, 5,75 mA max |
| Courant de court-circuit | 70 mA, **durée illimitée** |
| Charge capacitive | **illimitée**, stable |
| Alimentation | ±4 à ±18 V |

⚠️ **Le gain dépend de la charge** : 6,00 dB sur 100 kΩ mais **5,30 dB sur 600 Ω**, soit
0,7 dB d'écart. Les entrées de console modernes font 10 à 20 kΩ, donc on sera près des
6 dB — mais en tenir compte si la cible de niveau doit être tenue précisément.

#### Excursion selon l'alimentation

| alimentation | par branche | différentiel |
|---|---|---|
| ±12 V | 9,8 V crête | 13,9 Vrms = **+25,1 dBu** |
| **±15 V** | 12,8 V crête | 18,1 Vrms = **+27,4 dBu** |
| ±18 V | 15,8 V crête | 22,3 Vrms = +29,2 dBu |

**±15 V suffit largement** pour la cible de +20 à +24 dBu.

#### Composants externes — trois niveaux

**1. Minimum vital** (figure 4 du datasheet) : deux condensateurs de découplage **100 nF**
sur `Vcc` et `Vee`, **à moins de 25 mm des broches**. C'est tout ce qu'il faut pour
fonctionner.

**2. Réduction de l'offset de mode commun** (figure 5) : sans rien, les sorties peuvent
présenter jusqu'à **250 mV d'offset continu de mode commun**, qui apparaît directement en
sortie puisqu'elles sont couplées en continu. Deux condensateurs **10 µF non polarisés**
entre `Out+`/`Sns+` et `Out−`/`Sns−` ramènent ça à **±3,5 mV**. À prévoir.

**3. Protection de sortie — le point à ne pas rater**

⚠️ **Le 48 V fantôme.** Si quelqu'un branche cette sortie sur une entrée micro avec
alimentation fantôme active, les condensateurs de liaison du préampli **se déchargent dans
la sortie basse impédance du 1646**, avec des pointes de **plus de 2 ampères**. La
protection interne encaisse ça pour des condensateurs jusqu'à environ **33 µF** — au-delà,
le constructeur recommande **deux diodes 1N4004 de chaque sortie vers chacun des rails**
(quatre diodes par canal), qui dérivent le courant vers les condensateurs de découplage.

**Protection RFI** : un condensateur **100 pF de chaque sortie vers la masse châssis**,
au plus près du connecteur, avec une **perle de ferrite** juste à côté. Un câble de
plusieurs mètres fait antenne ; ces composants renvoient le RF au châssis au lieu de le
laisser entrer.

#### Contraintes de mise en œuvre

- **Attaquer depuis une source basse impédance**, de préférence directement une sortie
  d'ampli op — ce que fait notre étage de gain amont.
- Alimentation propre et masse solide : le datasheet insiste, c'est tout ce que demandent
  ces circuits pour donner leurs performances.

#### Dimensionnement de l'alimentation ±15 V

```
8 x THAT1646        8 x 4,9 mA   =  39 mA par rail (46 mA au pire)
+ 8 amplis op amont ~5 mA chacun =  ~40 mA
──────────────────────────────────────────────
compter ~100 mA par rail -> un regulateur lineaire de 200 mA suffit
```

C'est modeste. Pas besoin d'une alimentation imposante pour la partie symétrique.

### Les deux drivers candidats

| | **THAT1646** | **DRV134** |
|---|---|---|
| Gain | +6,0 dB | +6 dB |
| Alimentation | ±4 à ±18 V | ±4,5 à ±18 V |
| Niveau de sortie | 18 Vrms / 600 Ω = **+27,3 dBu** | 17 Vrms / 600 Ω = **+26,8 dBu** |
| Distorsion @ 1 kHz | 0,0007 % | **0,0005 %** |
| Bruit | **−101 dBu** | −98 dBu |
| Vitesse de balayage | 15 V/µs | 15 V/µs |
| Boîtiers | DIP-8, SO-8, SOIC-16 large | DIP-8, SO-8 |

Les deux tiennent très largement le besoin : on vise +20 à +24 dBu, ils montent à +27.
Distorsion et bruit sont à des niveaux où le choix ne se joue pas là.

**Ce qui les sépare vraiment, c'est le comportement sur une charge asymétrique.** Le
THAT1646 utilise la technologie *OutSmarts* : sortie flottante au comportement de
transformateur, donc si une branche est mise à la masse — ce qui arrive dès qu'on branche
sur une entrée asymétrique, un jack TS, un adaptateur — **l'autre branche compense et le
niveau est conservé**. Le DRV134 dans cette situation **perd 6 dB**.

👉 Pour un appareil qui sortira vers du matériel qu'on ne maîtrise pas, c'est un argument
sérieux en faveur du **THAT1646**, indépendamment des chiffres de performance.

### Alternative : le transformateur

Une sortie par transformateur donne l'**isolation galvanique**, donc la boucle de masse
disparaît par construction. Plus cher, colore légèrement, mais sur un appareil qui sort
vers une console ce n'est pas un mauvais compromis. À mettre en balance, pas à écarter.

### Peut-on concevoir sans la mesure ? Oui.

L'incertitude sur le niveau du Gem n'est que de **4 dB** (+7,2 à +11,3 dBu). C'est assez
peu pour être absorbé par la conception, à condition de **dimensionner pour l'hypothèse
basse** et d'avoir la réserve pour l'hypothèse haute :

```
gain total choisi : +12,8 dB   (amener l'hypothese basse +7,2 dBu a +20 dBu)
   dont driver symetrique   +6,0 dB
   dont etage amont         +6,8 dB
```

Ce que ça donne selon le niveau réel :

| entrée réelle | sortie obtenue | |
|---|---|---|
| +7,2 dBu (hypothèse basse) | **+20,0 dBu** | la cible |
| +9,0 dBu | +21,8 dBu | |
| +11,3 dBu (hypothèse haute) | **+24,1 dBu** | sous le plafond du driver |

Un THAT1646 en ±15 V plafonne vers +24 à +25 dBu : **les deux extrémités de la fourchette
restent dans la plage utile, sans écrêtage**. On atterrit dans une fenêtre +20 à +24 dBu,
et les deux bornes sont parfaitement exploitables — une console atténue sans difficulté.

**Donc la mesure n'est pas un préalable.** Elle est un affinage.

Ce qu'elle apporterait :
- **Viser exactement** une cible plutôt que d'atterrir dans une fenêtre de 4 dB.
- **Confirmer l'offset continu**, qui est l'inconnue la plus conséquente.

Et pour cette seconde inconnue, il existe une parade qui ne coûte rien : **une liaison
capacitive systématique** en entrée du driver. Elle supprime le risque quelle que soit la
valeur de l'offset, et pour une sortie XLR audio c'est de toute façon la pratique normale
— on ne veut pas envoyer de continu dans une console. La seule chose qu'on y perd, c'est
la capacité « tension de commande » des sorties couplées en continu, sans objet ici.

**Recommandation** : rendre la résistance de gain de l'étage amont **choisie au montage**,
une valeur par canal. On conçoit la carte sans la mesure, et on ajuste au moment de la
souder si la mesure a été faite entre-temps.

### Excursion demandée à l'alimentation

Pour +24 dBu symétrique il faut **8,7 V crête par branche**. Un **±15 V** est le choix sûr
avec des composants classiques type `NE5532`, qui perdent 2 à 3 V près des rails. Du
±12 V passerait avec une réserve réduite.

---

## 3 bis. Les entrées symétriques

### Ce que le Gem présente sur son connecteur

Chaîne tracée depuis la netlist, comme pour la sortie :

```
J6 (connecteur)  /IN2 et /IN2-  ──  R60/R61 220 Ω série  ──  IN1P / IN1M de l'ADC
                                     + diodes BAS70-04 vers GNDA et +3,3VA
```

**Le Gem sort les entrées différentielles brutes de son ADC.** Pas d'ampli op, pas
d'atténuateur, pas de tampon — seulement une résistance série et un écrêtage Schottky.

| | |
|---|---|
| ADC | **TLV320ADC3140** ×2, soit 8 voies, alimenté en +3,3VA |
| Entrées | **différentielles natives** (`IN1P`/`IN1M`…) |
| **Pleine échelle** | **2,0 Vrms différentiel = +8,2 dBu** (à 3,3 V) |
| Impédance d'entrée | sélectionnable **2,5 / 10 / 20 kΩ** |
| Protection | 220 Ω série + BAS70-04 vers GNDA et +3,3 V |

Bonne nouvelle : **le différentiel natif évite toute conversion**. Contrainte : les diodes
écrêtent vers +3,3 V, donc rien ne doit arriver brut depuis une ligne pro.

### Ce qu'il faut construire : un atténuateur, pas un amplificateur

| pleine échelle visée | atténuation | rapport | le nominal +4 dBu tombe à |
|---|---|---|---|
| +20 dBu | 11,8 dB | 3,87 : 1 | −16 dBFS |
| +24 dBu | 15,8 dB | 6,14 : 1 | −20 dBFS |

C'est la **symétrie inversée** de la sortie : celle-ci demande du gain, l'entrée demande
de l'atténuation. L'étage d'entrée est donc le plus simple des deux, et il n'ajoute pas de
bruit par amplification.

À pleine échelle, l'ADC voit 1,41 V crête par branche — très à l'intérieur de la plage
0 / +3,3 V, les diodes d'écrêtage ne conduisent jamais en fonctionnement normal.

### Trois topologies possibles

| | CMRR attendu | coût | |
|---|---|---|---|
| a. Atténuateur résistif différentiel direct sur l'ADC, résistances 0,1 % | ~60 dB | très faible | dépend de l'appariement et de l'impédance de source |
| **b. Récepteur actif + ampli entièrement différentiel** ✅ **retenu** | >90 dB | moyen | garde le différentiel de bout en bout |
| c. Transformateur d'entrée | >90 dB, **isolation galvanique** | élevé | supprime la boucle de masse par construction |

### ✅ Récepteur tranché : **THAT1206** (−6 dB)

Le choix se fait sur la **tension d'entrée différentielle maximale**, pas sur le gain :

| | gain | entrée diff. max | sortie max | bruit |
|---|---|---|---|---|
| THAT1200 | 0 dB | **+21,5 dBu** | +21,5 dBu | −105 dBu |
| THAT1203 | −3 dB | +24,5 dBu | +21,5 dBu | −104 dBu |
| **THAT1206** | **−6 dB** | **+24,5 dBu** | **+18,5 dBu** | **−106 dBu** |

⚠️ **Le THAT1200 écrête à +21,5 dBu en entrée** — il ne peut même pas accepter le +24 dBu
visé. Ce n'est donc pas un problème de rail d'alimentation mais une limite du composant
lui-même.

Le **THAT1203** accepterait le signal, mais sortirait +21,5 dBu soit **13,0 V crête** —
trop juste sur ±15 V. Le **THAT1206** sort +18,5 dBu = **9,2 V crête**, confortable.

Et c'est aussi **le plus silencieux des trois** (−106 dBu). Le choix est net.

**Caractéristiques retenues** : impédance d'entrée différentielle 48 kΩ, mode commun
10 MΩ à 60 Hz grâce au bootstrap, **CMRR 90 dB même avec 10 Ω de déséquilibre de source**
(norme IEC 60268-3), distorsion 0,0005 %, alimentation ±3 à ±18 V, 4,7 mA typ,
brochage DIP-8 / SO-8 : 1=Ref, 2=In−, 3=In+, 4=Vee, 5=CM In, 6=Vout, 7=Vcc, 8=CM Out.

### Chaîne de gain d'entrée complète

```
entree symetrique                  +24,0 dBu
   THAT1206 (-6 dB)                +18,0 dBu = 6,15 Vrms asymetrique
   attenuateur resistif (-9,8 dB)   +8,2 dBu = 2,00 Vrms
   ampli differentiel a gain unite  ->  2,00 Vrms differentiel = pleine echelle ADC
                                        soit 1,00 Vrms par branche, 1,41 V crete
```

### ✅ Ampli différentiel tranché : **OPA1637**

| | OPA1632 | **OPA1637** |
|---|---|---|
| **Courant au repos** | 14 mA | **0,95 mA** typ (1,2 max) |
| Alimentation | ±16,5 V | **±1,5 à ±18 V** |
| Bruit à 1 kHz | 1,3 nV/√Hz | 3,7 nV/√Hz |
| THD+N, entrée asym. | ~−120 dB | **−115 dB** |
| CMRR | ~100 dB | **140 dB** |
| Boîtier | SO-8 / MSOP | VSSOP-8 |

**15 fois moins de courant**, et il accepte le ±15 V — donc **pas de rail supplémentaire à
créer**, il partage celui des récepteurs et des drivers.

Son bruit plus élevé n'a aucune conséquence ici :

```
bruit OPA1637 sur 20 kHz         0,52 uVrms
plancher de l'ADC (2 Vrms, 106 dB) 10,0 uVrms
-> l'ampli est 26 dB SOUS le plancher du convertisseur
```

Et sa distorsion (−115 dB) est **17 dB meilleure que celle de l'ADC** (−98 dB). Ni le bruit
ni la distorsion de cet étage ne sont le facteur limitant — le convertisseur l'est.

Il dispose en prime d'une broche **VOCM** pour fixer le mode commun de sortie, et d'une
broche d'arrêt.

⚠️ Boîtier **VSSOP-8, pas de version traversante** — sans importance puisque l'assemblage
est automatique, mais à savoir si un prototype devait être câblé à la main.

### Consommation ±15 V, définitive

```
8 x THAT1646  (sortie)        39,2 mA
8 x ampli op  (gain sortie)   32,0 mA
8 x THAT1206  (entree)        37,6 mA
8 x OPA1637                    7,6 mA
──────────────────────────────────────
TOTAL                        116,4 mA par rail
```

Contre 221 mA si l'on avait pris l'OPA1632. Le module LT1764A (2 A/rail) garde **17× de
marge**, et le torique 15-25 VA reste largement dimensionné.

⚠️ L'option **b** mérite une précision : un récepteur symétrique classique (`THAT1200`
InGenius, `INA137`, `THAT1246`) sort en **asymétrique**. Attaquer l'ADC en asymétrique
coûterait **6 dB de pleine échelle** (1 Vrms au lieu de 2) et donc du rapport
signal/bruit. Pour garder le différentiel il faut soit un amplificateur entièrement
différentiel après le récepteur, soit une structure différentielle de bout en bout.

### ✅ Mode commun : résolu — l'ADC attend une liaison capacitive

La fiche du TLV320ADC3140 est explicite : les conditions de test de la pleine échelle
disent **« AC-coupled input »**, et une note ajoute *« For best distortion performance, use
input AC-coupling capacitors with low-voltage-coefficient »*.

**Aucun mode commun à fournir** : les condensateurs de liaison et la polarisation interne
s'en chargent.

⚠️ **Contrainte de composant** : condensateurs de liaison à **faible coefficient de
tension** — film ou C0G/NP0. **Pas de X7R**, dont la capacité s'effondre sous tension et
crée de la distorsion.

### 🔑 L'ADC embarque un PGA analogique de 0 à 42 dB

```
Channel gain range     0 a 42 dB, pas de 1 dB       <- PGA analogique, pilote en I2C
Digital volume range  -100 a +27 dB, pas de 0,5 dB  <- gain numerique
```

La preuve que le premier est analogique est dans les chiffres de la fiche : le rapport
signal/bruit passe de **106 dB à 0 dB de gain** à **102 dB à 12 dB de gain**. Un gain
purement numérique aurait coûté les 12 dB entiers ; il n'en coûte que 4.

**Conséquence** : l'étage de gain analogique commandé numériquement existe déjà dans le
composant. Les potards de façade peuvent le piloter par I²C, et c'est **rappelable dans un
preset**. Il n'y a rien à ajouter sur la carte pour l'obtenir.

👉 **L'interrupteur de sensibilité +24 / +10 dBu devient donc inutile** et a été retiré de
la nomenclature : le PGA couvre toute la plage pro-vers-grand-public, en analogique, sans
interrupteur ni second jeu de résistances.

### Autres chiffres utiles de l'ADC

| | |
|---|---|
| Rapport signal/bruit | **106 dB** typ (100 min) à 0 dB de gain, pondéré A |
| Plage dynamique | 107 dB |
| Distorsion | −98 dB à −1 dB de pleine échelle |
| Réjection d'alimentation | 102 dB |
| Isolation entre voies | −124 dB |
| Filtre passe-haut | IIR 1er ordre, −3 dB à 12 Hz par défaut |

## 4. Alimentation

### Ce qui existe

Un bloc **5 V / 10 A / 50 W**, boîtier métallique à bornier, **avec borne de terre**, sortie
isolée du châssis. Il alimente le Bela et la carte mère du contrôleur MIDI.

Budget mesuré de cet ensemble : **~4,4 A nominal, ~5,1 A avec marge** — soit un facteur 2
de réserve. Voir `hardware/main_module/pcb/moses_band_rgb/README.md`.

### Les deux règles retenues

1. **Ne pas partager ce bloc à découpage avec l'étage audio.** Compter 50 à 150 mV
   d'ondulation de découpage : invisible pour des LED, audible derrière un étage qui
   amplifie. Soit une alimentation séparée pour l'analogique, soit au minimum une
   régulation linéaire locale.
2. **La sortie du bloc est isolée de la terre**, et c'est un atout : *c'est nous qui
   choisissons* où le système se référence à la terre. C'est la décision qui fera ou
   évitera la boucle de masse.

### Ce qu'il faut encore

Une **alimentation symétrique ±15 V** pour les drivers de ligne. Reste à décider entre un
bloc du commerce et un PCB dédié.

📝 Note de vocabulaire, parce que la confusion coûte cher : ce qu'il faut est une
alimentation **symétrique** (±15 V). En audio, « asymétrique » désigne la *liaison* non
symétrique — exactement l'inverse de ce qu'on cherche à produire.

---

## 5. Décisions prises (2026-09-19)

| décision | choix |
|---|---|
| **Nombre de voies** | **8 sorties + 8 entrées** — mappe exactement sur le matériel : les 8 sorties couplées en continu et les 8 voies des deux ADC |
| **Driver de sortie** | **THAT1646**, pour sa sortie flottante *OutSmarts* |
| **Topologie d'entrée** | **récepteur actif + amplificateur entièrement différentiel** (>90 dB de CMRR, différentiel conservé de bout en bout) |
| **Protection 48 V fantôme** | **oui**, 4 × 1N4004 par sortie |
| **±15 V** | **alimentation du commerce**, pas de PCB dédié |
| **Alimentation 5 V** | bloc 5 V / 10 A existant, conservé pour le numérique |

### Inventaire qui en découle

```
sortie  8 THAT1646  + 8 amplis op de gain      = 16 circuits
entree  8 recepteurs + 8 amplis differentiels  = 16 circuits
                                       + 32 diodes 1N4004
                                       ───────────────────
                                       32 circuits actifs
```

**Consommation ±15 V : ~215 mA par rail.** L'amplificateur entièrement différentiel en est
le poste dominant (112 mA à lui seul si on part sur un `OPA1632` à 14 mA) — un composant
moins gourmand diviserait ce chiffre, à regarder au moment du choix précis.

### Encombrement de façade — à ne pas sous-estimer

16 XLR, c'est une contrainte mécanique réelle :

| disposition | largeur | hauteur |
|---|---|---|
| 1 rangée de 16 | **384 mm** | 1U suffit (XLR ≈ 25 mm) |
| 2 rangées de 8 | 192 mm | il faut 2U |

Le 19 pouces offre ~450 mm utilisables : **une rangée de 16 passe en 1U, mais c'est
serré**. À arbitrer avec le reste de la façade.

### L'alimentation ±15 V retenue

Deux alimentations séparées — c'est aussi ce qui règle la question du bruit par
construction. Le bloc 5 V / 10 A existant reste sur le numérique.

**Module candidat : carte de régulation à LT1764A** (Audiophonics réf. 15181) — trois
sorties ajustables, deux pouvant être câblées en ±15 V, plus une 5 V dont on n'a pas
besoin. 2 A par rail contre les 215 mA nécessaires, soit 9× de marge.

#### Secondaire du transformateur : **2 × 15 V AC**

| secondaire | creux après pont | marge après 15 V + dropout | |
|---|---|---|---|
| 12 V AC | 15,1 V | **−0,0 V** | insuffisant, et **décroche** à 210 V de secteur |
| **15 V AC** | 19,4 V | **+4,2 V** | ✅ tient encore à 210 V (+2,3 V), dissipe 0,94 W/rail |
| 18 V AC | 23,6 V | +8,4 V | fonctionne mais dissipe 1,85 W/rail pour rien |

⚠️ **Correction d'une recommandation antérieure de ces notes** : le « 2 × 18 V » écrit plus
haut était calibré pour un **7815 et ses 2 V de chute**. Avec un module à LDO c'est inutile
et ça ne fait que chauffer.

Audiophonics recommande 2 × 12 V, ce qui n'est pas absurde puisque le module est ajustable
de 5 à 20 V : on obtient alors des rails à ~12 V. **±12 V suffirait d'ailleurs** — le
THAT1646 y sort +25,1 dBu, au-dessus de la cible de +24. Le ±15 V n'apporte que de la
réserve, pour 0,94 W de dissipation.

#### ⚠️ Deux secondaires **indépendants**, pas un point milieu

Le module utilise des **LT1764, régulateurs positifs**, pour les deux rails de 15 V. Faire
du ±15 V avec deux régulateurs positifs suppose d'en **retourner un**, ce qui n'est
possible que si les deux alimentations sont **galvaniquement isolées**.

Donc : transformateur à **deux enroulements secondaires séparés (4 fils)**, et **ne pas les
relier entre eux**. La plupart des toriques « 2 × 15 V » conviennent — c'est le câblage
qu'il ne faut pas rater.

Torique de **15 à 25 VA** (courant efficace au secondaire ~390 mA).

**Écarté : Mean Well RT-65C** (+5 V 5 A / +15 V 2,2 A / −15 V 0,5 A). Tentant comme
boîtier unique, mais son +5 V à 5 A est trop juste pour le besoin de 4,4 à 5,1 A, et
c'est un découpage sur les rails analogiques.

## 5 bis. Décisions encore ouvertes

- [ ] **Choix précis du récepteur d'entrée et de l'amplificateur différentiel.**
      Un récepteur `THAT1200` (InGenius) tient son CMRR même avec des impédances de source
      déséquilibrées, ce qui est le cas réel sur scène — c'est l'argument pro. Reste à
      choisir l'ampli différentiel derrière, en regardant sa consommation.
- [ ] **Tension de mode commun attendue par l'ADC** (voir § 3 bis) — à vérifier avant de
      figer la topologie d'entrée.
- [ ] **Point de masse unique** : où le système se référence-t-il à la terre ? La sortie du
      bloc 5 V est isolée, donc le choix est libre — et structurant.
- [ ] **Disposition de façade** : 1U serré ou 2U confortable.

## 4 bis. Gain : numérique ou analogique ?

**Décidé le 2026-09-19 : le gain reste numérique. Toutes les entrées arrivent en ligne.**

### L'architecture actuelle

La carte `input_strip` ne contient que **7 potentiomètres, 2 LED et des connecteurs**,
alimentés en 3,3 V — **aucun signal audio n'y passe**. Les potards sont de simples tensions
de commande lues par l'ADC de la carte mère, et le gain est appliqué dans le moteur
(`STRIP_A_GAIN`, −60 à +24 dB).

### Pourquoi c'est le bon choix ici

Avec une pleine échelle à +24 dBu et un ADC à ~100 dB de rapport signal/bruit, le plancher
ramené à l'entrée est à −76 dBu :

| source | niveau | S/B obtenu | |
|---|---|---|---|
| ligne pro | +4 dBu | **80 dB** | ✅ |
| retour d'effet | 0 dBu | **76 dB** | ✅ |
| ligne grand public | −7,8 dBu | **68 dB** | ✅ |

Pour des sources ligne, l'étage analogique n'apporterait rien : il ajouterait du bruit et
des composants sans toucher au facteur limitant. Et le numérique a un avantage que
l'analogique n'a pas — **il est rappelable**, il se sauve dans un preset et s'automatise.

### Le symptôme observé sur le kit de développement, et sa cause

Constat de terrain (2026-09-19) : **les entrées saturent très facilement** quand on envoie
la sortie d'Ableton dans le Bela. Ce n'est pas une erreur d'usage, c'est structurel.

```
pleine echelle de l'entree Gem, sans attenuateur :  +8,2 dBu
ligne pro nominale                                :  +4,0 dBu
─────────────────────────────────────────────────────────────
reserve avant ecretage                            :   4,2 dB
```

**4,2 dB de réserve.** Une sortie d'interface qui crête à +18 dBu — ce que fait Ableton
sans effort — **écrête de 10 dB**. Le niveau ligne est envoyé directement dans un
convertisseur dont la pleine échelle est à peine au-dessus du nominal.

**C'est précisément ce que l'atténuateur de cette carte corrige** : avec 15,8 dB
d'atténuation, la pleine échelle passe à +24 dBu et la réserve de **4,2 dB à 20 dB**.
Vingt décibels au-dessus du nominal est le standard professionnel : pour écrêter, il
faudrait envoyer du +24 dBu, c'est-à-dire pousser volontairement.

### Pourquoi pas de trim de niveau en façade

La tentation était d'ajouter un réglage analogique de sensibilité en façade, pour que
l'utilisateur n'ait pas « l'impression de pouvoir saturer à tout moment ». **Écarté**, et
pas par paresse :

- Un trim en façade **recrée l'angoisse qu'il devait supprimer**. Sans lui, l'utilisateur
  ne peut pas mal régler ce qui n'existe pas. Avec lui, il peut le mettre trop haut et
  saturer — et cette fois ce sera de sa faute, ce qui est pire pour lui. On remplacerait
  un défaut de conception par un piège d'utilisation.
- Il **n'est pas rappelable** : un preset ne le restaurera pas. Sur un produit à presets,
  c'est une régression.

**Ce qui supprime le sentiment de pouvoir saturer n'est pas un bouton, c'est de voir.** Les
36 segments RGB par voie existent déjà : afficher le niveau d'entrée avec la réserve et un
témoin d'écrêtage franc règle la question. La confiance vient de la lecture, pas du réglage.

### La sécurité retenue : sensibilité commutable, en face arrière

Deux résistances et un interrupteur par voie, **+24 / +10 dBu de pleine échelle** :

| pleine échelle | source grand public (−7,8 dBu) | S/B |
|---|---|---|
| +24 dBu | 31,8 dB sous la pleine échelle | 68 dB |
| **+10 dBu** | 17,8 dB sous la pleine échelle | **82 dB** |

**14 dB de rapport signal/bruit gagnés** sur une source grand public — et le jack des
combos invite précisément ce type de source.

⚠️ **En face arrière ou en cavalier interne, pas en façade.** C'est un réglage
d'installation — « qu'est-ce qui est branché » — pas un réglage de jeu. Réglé une fois, il
ne bouge plus, et l'utilisateur ne peut pas se le mettre dans le pied.

### ⚠️ L'hypothèse qui rend cette décision valide

**Elle ne tient que parce que tout arrive en ligne.** Branchée directement, une source
micro donnerait :

| source micro | niveau | S/B obtenu |
|---|---|---|
| source forte | −40 dBu | **36 dB** |
| source moyenne | −50 dBu | **26 dB** |
| voix douce | −60 dBu | **16 dB** |

Le gain numérique amplifie le plancher de bruit du convertisseur en même temps que le
signal : **il ne crée pas de dynamique, il déplace ce qui existe déjà**. Un préampli
analogique de 50 dB en amont ramène le même micro à 76 dB de S/B — 50 dB qu'aucun
traitement numérique ne peut récupérer.

Le moteur décrit les voies **C et D comme des voies micro** (elles portent le tueur de
Larsen, qui n'a de sens qu'avec de vrais microphones). **Ces micros sont préamplifiés en
amont, hors de cette carte.** Si cela changeait un jour, cette carte ne conviendrait pas
telle quelle.

### La porte de sortie, si ça change

Les potards étant **déjà** de simples tensions de commande lues par le microcontrôleur, on
pourrait leur faire piloter un **étage de gain analogique commandé numériquement** (PGA ou
VCA) au lieu d'une multiplication dans le DSP. On garderait le rappel et les presets **et**
on obtiendrait un étagement de gain correct — c'est ce que fait tout préampli numérique
moderne. Aucune modification de la façade ni de l'ergonomie.

## 5 ter. Liste d'achats

Établie le 2026-09-19. **Le PCB n'existe pas encore** : cette liste couvre l'alimentation
(indépendante de la carte) et les semi-conducteurs (délais d'approvisionnement, choix
fermes). Les **valeurs exactes des résistances de gain et d'atténuation** ne seront figées
qu'au schéma.

### Alimentation ±15 V

| qté | article | référence / source |
|---|---|---|
| 1 | Module de régulation LT1764A | [Audiophonics réf. 15181](https://www.audiophonics.fr/fr/alimentations-regulees/module-alimentation-lt1764a-15v-2x15v-5v-p-15181.html) — 2 A/rail |
| 1 | Torique **2 × 15 V**, 15 à 25 VA | ⚠️ **deux secondaires indépendants (4 fils), à ne pas relier** |
| 1 | Porte-fusible + fusible temporisé ~250 mA | primaire |
| 1 | Embase IEC filtrée + interrupteur | |
| — | Dissipateur | ~1 W par rail |

La section 5 V du module reste inutilisée : le bloc 5 V / 10 A existant garde le numérique.

### Étage de sortie — 8 voies

| qté | article | référence / source |
|---|---|---|
| **10** | **THAT1646** driver symétrique | [`1646P08-U`](https://www.mouser.fr/c/?q=1646P08-U) (DIP-8) ou `1646S08-U` (SO-8) — Mouser / Digi-Key |
| **5** | Ampli op double faible bruit | NE5532, OPA1612 ou OPA2134 — étage de gain +6,8 dB |
| **20** | Condensateur 10 µF **non polarisé** | 2 par driver, réduction de l'offset de mode commun |
| **40** | Diode **1N4004** | 4 par sortie, protection 48 V fantôme |
| **20** | Condensateur 100 pF céramique | 2 par sortie, protection RFI, au plus près du connecteur |
| **20** | Perle de ferrite | idem, juste à côté |
| **40** | Condensateur 100 nF X7R | découplage, < 25 mm des broches |
| **8** | **XLR mâle châssis pour CI** | [Neutrik NC3MAAH](https://www.neutrik.com/en/product/nc3maah) — série A |
| — | Résistances de gain 1 % | valeur figée au schéma, prendre un assortiment |
| — | Condensateurs de liaison, film, 1 à 10 µF | entrée du driver |

### Étage d'entrée — 8 voies

| qté | article | référence / source |
|---|---|---|
| **10** | **THAT1206** récepteur InGenius −6 dB | [`1206P08-U`](https://www.mouser.fr/c/?q=1206P08-U) (DIP-8) ou `1206S08-U` (SO-8) |
| **10** | **OPA1637** ampli entièrement différentiel | [`OPA1637DGKR`](https://www.mouser.fr/c/?q=OPA1637DGKR) — VSSOP-8, 0,95 mA, ±18 V |
| **8** | **Combo XLR femelle + jack**, montage CI | [Neutrik NCJ9FI-H](https://www.neutrik.com/en/product/ncj9fi-h) (avec commutation) ou [NCJ6FA-H](https://www.neutrik.com/en/product/ncj6fa-h) (sans) |
| — | Résistances 0,1 % pour l'atténuateur | −9,8 dB, entre le récepteur et l'ampli différentiel |
| **16** | Condensateurs de liaison vers l'ADC | ⚠️ **film ou C0G/NP0**, faible coefficient de tension — **pas de X7R** |

⚠️ **Ce n'est pas le THAT1200** : il écrête à +21,5 dBu en entrée et ne peut pas accepter
le +24 dBu visé. Référence à commander : **1206**, pas 1200.

~~Interrupteur de sensibilité +24 / +10 dBu~~ — **retiré** : le PGA analogique de 0 à 42 dB
intégré à l'ADC couvre cette plage, en I²C et de façon rappelable.

### Estimation de coût — 8 entrées / 8 sorties

⚠️ **Sauf le module d'alimentation, ces prix sont des ORDRES DE GRANDEUR, pas des prix
constatés.** Mouser et Octopart bloquent la récupération automatique (délai dépassé, 403),
je n'ai pas pu relever les prix réels des circuits intégrés et de la connectique. À
confirmer au panier avant de commander.

| | qté | mini | maxi |
|---|---|---|---|
| **Semi-conducteurs** | | | |
| THAT1206 récepteur | 10 | 50 € | 80 € |
| THAT1646 driver | 10 | 50 € | 80 € |
| OPA1637DGKR | 10 | 30 € | 50 € |
| Ampli op double | 5 | 5 € | 30 € |
| **Connectique** | | | |
| Neutrik NCJ9FI-H combo | 8 | 48 € | 72 € |
| Neutrik NC3MAAH XLR mâle | 8 | 24 € | 40 € |
| **Passifs** (diodes, découplage, RFI, liaisons, résistances) | ~256 | 31 € | 107 € |
| **Alimentation** | | | |
| Module LT1764A — **prix constaté** | 1 | **24,90 €** | **24,90 €** |
| Torique 2 × 15 V, 15-25 VA | 1 | 20 € | 35 € |
| IEC filtrée, interrupteur, fusible, dissipateur | 1 | 15 € | 25 € |
| **Circuit imprimé** 4 couches, grand format | 1 | 50 € | 150 € |
| **TOTAL** | | **~350 €** | **~695 €** |

**Non inclus** : l'assemblage PCBA (52 composants CMS en double face), la façade, le
boîtier, le câblage et la connectique interne.

Les deux postes dominants sont les **circuits intégrés spécialisés** (~135 à 240 €) et la
**connectique Neutrik** (~72 à 112 €). C'est le prix d'une carte 8×8 : passer à 4×4
diviserait ces deux postes par deux.

⚠️ **Le module LT1764A est marqué « produit définitivement arrêté »** chez Audiophonics,
derniers articles en stock. À commander maintenant si on le veut, ou à remplacer — le
besoin est modeste (116 mA/rail) et n'importe quelle carte de régulation ±15 V convient,
voir § alimentation pour les contraintes.

### Notes d'achat

⚠️ **Chez Mouser, les composants THAT ne portent pas le préfixe « THAT »** dans la
référence : chercher `1646P08-U` et `1200P08-U`, pas « THAT1646 ».

⚠️ **Le combo n'existe qu'en XLR femelle.** C'est donc un connecteur d'entrée par nature ;
les sorties prennent du XLR mâle classique. Bonne nouvelle : la **découpe de façade du
combo série A est identique à celle du XLR série A**, donc perçage uniforme sur les
16 positions.

**NCJ9FI-H ou NCJ6FA-H ?** Le premier a des contacts de **commutation** : insérer un jack
déconnecte le XLR. Sans ça, les deux entrées sont en parallèle et brancher les deux
somme les sources. Pour un produit, la version commutée est plus propre.

⚠️ **Ne pas commander l'ampli différentiel tout de suite.** Le chiffrage a été fait avec un
`OPA1632` à 14 mA, soit à lui seul 112 mA des 215 mA du budget. Des composants audio plus
sobres existent (`OPA1637` par exemple) et diviseraient ce poste. L'alimentation n'est pas
remise en cause — le module fait 2 A — mais autant choisir proprement. À arbitrer avec la
tension de mode commun attendue par l'ADC, encore à vérifier.

### Alternative écartée : TI INA1650

Récepteur SoundPlus, **91 dB de CMRR**, THD+N −120 dB, **deux voies par boîtier** (donc 4
circuits au lieu de 8), ±2,25 à ±18 V, 10,5 mA. Excellent et moins cher.

**Écarté parce que** le THAT1200 embarque un *bootstrap* d'impédance de mode commun
(brevet Bill Whitlock) que personne d'autre n'a. En installation réelle, le CMRR n'est
presque jamais limité par l'appariement du récepteur mais par le **déséquilibre
d'impédance de la source** — câble, connecteur, sortie d'en face. L'INA1650 s'y dégrade,
le THAT1200 tient. C'est exactement ce que veut dire « qualité pro » ici.

À reprendre si l'approvisionnement ou le budget coince : 91 dB reste très bon.

## 5 quater. Architecture modulaire — hub + modules

**Proposée le 2026-09-19.** Plutôt qu'une carte monolithique 8×8, une carte **hub** qui se
branche sur le Gem Multi **à la place des wings**, exposant un connecteur JST par voie, et
des **modules d'entrée et de sortie** de 2 voies chacun.

### L'interface est documentée et ouverte

Les wings sont dans le dépôt Bela (CC-BY-SA) et leur schéma donne tout :

```
wing_top (sorties)     2 x connecteur 2x9   LINE_OUT0..9, HPL, HPR, +5V, -5V, GND, GNDA
wing_bottom (entrees)  2 x connecteur 2x10  IN0/IN0- .. IN9/IN9-, MIC2..MIC5
                       + 8 condensateurs de 1 uF
```

⚠️ **Les condensateurs de liaison de l'ADC sont sur la wing, pas sur le Gem.** En la
remplaçant, c'est le hub qui les porte — et la fiche exige du **faible coefficient de
tension** (film ou C0G). Bela met du 1 µF ; on peut faire mieux.

Le **±5 V et les masses** sont disponibles sur le connecteur de wing, utile pour le hub.

### Ce que ça coûte

| | modulaire | carte unique |
|---|---|---|
| 2 in / 2 out | 164 – 257 € | 160 – 286 € |
| 4 in / 4 out | 243 – 384 € | 222 – 428 € |
| 8 in / 8 out | **401 – 638 €** | **348 – 694 €** |

**Ce n'est pas moins cher au total** — à pleine échelle c'est même un peu plus, à cause des
16 connecteurs JST, des 8 PCB de module et des nappes. L'intérêt est ailleurs :

- **La dépense s'étale** : 164 € pour démarrer, puis 79 à 127 € par paire de modules.
- **On valide avant d'engager** une conception jamais éprouvée.
- **Une voie morte se répare** en changeant un module.
- **Pour un projet source-available, c'est nettement mieux** : chacun construit le nombre de
  voies dont il a besoin, et un module de 2 voies se reproduit et se débogue plus
  facilement qu'une carte de 16.

### ⚠️ Le risque : la masse

C'est là qu'une architecture modulaire échoue. Un hub plus N modules tirant chacun son
±15 V, c'est une étoile de câbles, et les courants de masse y passent par les retours de
signal — c'est ainsi qu'on fabrique du ronflement.

- **Le hub est le point étoile unique.** Chaque module y ramène sa masse **par son propre
  conducteur**, jamais partagé.
- Le 0 V de l'alimentation ±15 V ne se raccorde qu'**en un seul endroit**, au hub.

### Câblage des signaux

```
sorties  asymetriques    -> JST 2 broches mini : signal + SA PROPRE masse de retour
entrees  differentielles -> JST 3 broches : IN+, IN-, masse
```

⚠️ **Ne jamais partager une masse entre plusieurs voies sur une nappe** — diaphonie
garantie. Une masse par signal, adjacente à lui. Connecteurs **JST-XH (2,5 mm)** plutôt que
PH (2 mm) : plus robustes pour une machine qui se déplace.

## 5 quinquies. Modules du commerce — inventaire et verdict

### Côté sortie : ça existe

**[Module DRV134 stéréo Audiophonics](https://www.audiophonics.fr/en/preamplifier-modules/module-unbalanced-to-balanced-symetrizer-drv134-stereo-p-12571.html)
— 9,90 € les 2 voies**, soit 4,95 €/voie. 50 × 50 mm, connecteurs sur circuit imprimé.

⚠️ Il embarque un **LM7805 + pompe de charge LM2662M** pour fabriquer du ±5 V depuis une
alimentation simple. Le DRV134 y tourne donc en ±5 V et **plafonne vers +13 à +14 dBu** —
c'est un module hi-fi (RCA 2 Vrms → XLR 4 Vrms), pas une sortie ligne pro. La pompe de
charge est en outre un **découpage sur les rails analogiques**.

💡 **Détournement possible** : le DRV134 est **compatible broche à broche avec le
THAT1646**. On peut court-circuiter la pompe de charge, alimenter la carte en ±15 V direct,
et remplacer le circuit par un THAT1646 — un étage de sortie correct pour ~8 €/voie.
Excellent pour un prototype ; **inadapté à un produit reproductible**, la carte étant en
fin de série.

Autre module examiné : le **symétriseur NE5532 Audiophonics** (12,90 €, 2 voies) —
**écarté** : aucune spécification publiée (ni distorsion, ni bruit, ni gain), borniers à
vis, alimentation propre en 2×15 VAC à 200 mA par module (soit 800 mA de secondaire pour
8 voies), relais de sélection de source inutiles ici, et **produit définitivement arrêté**.

### Côté entrée : rien de tout fait

Aucun module commercial de récepteur symétrique n'a été trouvé — c'est du DIY partout. Et
aucun module ne fournirait l'**atténuation de 15,8 dB**, qui est spécifique à ce
convertisseur.

### 💡 L'option asymétrique, qui simplifie beaucoup

Attaquer l'ADC en **asymétrique** au lieu de différentiel coûte **6 dB de pleine échelle**
(1 Vrms au lieu de 2), donc environ **6 dB de rapport signal/bruit : 106 dB tombent à
~100 dB**.

Pour des entrées ligne, **100 dB reste excellent**. En échange, l'**OPA1637 disparaît
complètement** : la chaîne devient récepteur → atténuateur → liaison capacitive → ADC. Un
étage et un composant de moins par voie, et un module de récepteur tout fait redevient
envisageable.

**À arbitrer** selon qu'on privilégie la performance maximale ou la simplicité.

### Verdict général sur les modules du commerce

**Pour un prototype : oui, franchement.** Un module de sortie à 9,90 € permet de valider la
chaîne et surtout de **mesurer enfin le niveau réel du Gem** au multimètre — l'inconnue qui
traîne depuis le début.

**Pour le produit : non.** Aucune spécification publiée, donc impossible de caractériser sa
propre sortie ; **les deux modules examinés sont en fin de série**, ce qui interdit un
projet reproductible ; et le câblage de 4 modules vers 8 XLR de façade est plus encombrant
qu'une carte dédiée.

## 6. À mesurer dès que le matériel est là

- [ ] **Niveau plein échelle sur `LINE_OUT`** — sinusoïde 1 kHz pleine échelle, multimètre
      en volts **alternatifs**. C'est la mesure qui débloque le dimensionnement du gain.
- [ ] **Offset continu** sur ces mêmes sorties — multimètre en volts **continus**, au repos
- [ ] Ondulation du bloc 5 V en charge — au-delà de 200 mV, l'écarter pour l'analogique
- [ ] Le bloc 5 V est-il câblé en 2 ou 3 fils ? Sa borne de terre **doit** être reliée
