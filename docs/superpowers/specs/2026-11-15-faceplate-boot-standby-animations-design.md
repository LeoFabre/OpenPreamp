# Façade : animation de boot et veille arc-en-ciel

Date : 2026-11-15. Décidé avec Leo en brainstorming (maquettes animées sur les vraies positions de LED).
Maquette de référence, à ouvrir dans un navigateur : `assets/2026-11-15-faceplate-animations-mockup.html`.
**Elle fait foi pour le mouvement** (formules, vitesses, traînes) ; ce document fait foi pour le reste.

## Pourquoi

À l'allumage du main module, le Pico démarre en quelques millisecondes mais le Bela met 30 à 60 s à
booter, puis le moteur et `SurfaceLink` démarrent. Pendant ce temps la façade montre aujourd'hui le mode
autonome (les barres LEVEL recopient leur pot), ce qui ressemble à une panne ou à un test. Leo veut que
la machine **dise qu'elle est vivante et qu'il faut patienter**, rien de plus : pas de barre de
progression, pas de diagnostic.

Second besoin, apparu en route : une **veille** quand personne ne touche la façade et qu'aucun son ne
sort, désactivable et dont le délai se règle depuis la webapp.

## Objectifs

1. Animation de boot sur les 223 LED de la façade, lancée dès que le +5 V LED est bon.
2. Elle s'arrête à la première MeterFrame valide : les barres montent à fond puis retombent sur les vrais VU.
3. Lien perdu en cours de route : l'animation de boot repart.
4. Veille arc-en-ciel après un délai sans geste ni son (défaut 30 s), sortie instantanée.
5. Veille activable/désactivable et délai réglable depuis la webapp, **persistants à travers les redémarrages**.
6. Le test façade (barres qui recopient les pots) reste accessible, par la console USB.

## Non-objectifs

- Pas de progression réelle du boot (le Pico ne la connaît pas, et Leo n'en veut pas).
- Pas de choix de l'animation ou de la couleur depuis la webapp (v1 : seulement veille on/off + délai).
- Pas de veille décidée par le moteur : le Pico décide seul avec ce qu'il voit.

## Anti-objectifs (ce qui en ferait un échec même si ça « marche »)

- **Rater le début d'un son** parce que la façade est en veille : la sortie de veille doit être immédiate
  dès qu'un niveau de sortie dépasse le seuil ou qu'un geste arrive.
- **Confondre veille et boot** : quelqu'un qui voit la veille ne doit jamais croire que la machine
  redémarre. D'où des looks opposés (comètes violettes vs anneaux arc-en-ciel lents).
- **Perturber le scan des pots** : le rendu ne doit pas allonger le scan (≈ 20 ms, `SETTLE_US`) ni le
  rendre irrégulier.
- **Un réglage de veille embarqué dans un preset** : rappeler un preset ne doit jamais changer la veille.

## Contraintes

- **Pico H = RP2040, Cortex-M0+ sans FPU.** La maquette est écrite en flottants (`exp`, `hypot`, `cos`) ;
  recopiée telle quelle, 223 LED × 60 Hz × plusieurs `expf` logiciels coûterait une part sérieuse du CPU
  du cœur 0, qui fait aussi le scan. Précalculer ce qui est fixe (distance de chaque LED au potard Master,
  angle, rang dans la chaîne) à l'init, et faire le reste en virgule fixe + tables (traîne exponentielle,
  cosinus, roue de teinte). **Le rendu reste sur le cœur 0** : le cœur 1 et PIO1 sont réservés à
  can2040 (`main.c`, README). `SETTLE_US` (300 µs) est un minimum : une trame rendue entre deux étapes de scan
  allonge l'attente de la voie en cours sans fausser la lecture, mais ralentit le scan complet. Budget :
  **≤ 1 ms par trame sur le Pico** (60 trames/s → scan ralenti de 6 % au pire), mesuré et affiché par la
  console `s` (décision de Claude, d'après le code).
- Le rendu reste **pur** (`src/pure/`, pas d'include SDK) et testé sur l'hôte par `tests/run.sh`, comme
  `render.c`. `tests/check_contract.py` doit rester vert.
- Les LED passent toujours par le limiteur 4,5 A (`limiter_scale_q16`) et la séquence d'alimentation
  (`power.c`) : l'animation ne démarre qu'avec `power_ok`.
- Protocole : `native-preamp/surface/SurfaceProtocol.h` est compilé des deux côtés ; toute modification de
  layout **bumpe `NXS_PROTO_VERSION`** (règle du fichier). Engine et firmware livrés séparément.
- Moteur : nouveaux `ParamId` **ajoutés en fin d'enum** (AD-4), avec leur cas `defaultNorm()` ; valeurs
  normalisées 0..1 sur le fil ; miroir bridge (`graph_model.rs`) à garder aligné.
- `SurfaceLink` est non-RT et seul producteur de la file surface ; il lit les paramètres par atomiques
  relâchés. Rien de cette feature ne touche le thread audio.
- Le Bela tourne la stack rebrandée OpenPreamp : `NEXUS_*` devient `OPENPREAMP_*` et `/data/nexus`
  `/data/openpreamp` via `tools/rebrand/make-openpreamp-tree.sh`. Écrire le code avec les noms nexus du
  dépôt ; vérifier que le pipeline de rebrand couvre les nouveaux noms.
- La webapp est le sous-module `webapp/frontend` (dépôt `nexus-web-ui`) : commit dans le sous-module, puis
  bump du pointeur.

## Approches considérées (pour le chemin du réglage)

Le rendu est dans le firmware quoi qu'il arrive ; la question était comment le réglage webapp atteint le Pico.

1. **Deux `ParamId` moteur seuls**, recopiés par `SurfaceLink` dans la MeterFrame. Le plus court, mais
   aucun paramètre ne survit aujourd'hui à un redémarrage (Epic 3 pas faite) : le réglage reviendrait à
   30 s à chaque boot, et il faudrait l'exclure des presets.
2. **Retenue — réglage d'appareil gardé par le bridge.** Comme 1 jusqu'au Pico, mais le bridge persiste la
   valeur dans son répertoire de config (`NEXUS_CONFIG_DIR`, défaut `/data/nexus/config`, à côté de
   `midi-map.json`) et la réécrit dans le moteur à chaque connexion. Persiste dès maintenant, n'est
   jamais un paramètre de son.
3. Écartée : **le Pico garde le réglage dans sa flash.** Écrire la flash du RP2040 gèle l'exécution depuis
   la flash pendant des millisecondes (le scan et les LED avec), et la webapp devrait de toute façon
   passer par le moteur pour atteindre le Pico.

Leo a choisi 2.

## Ce qui a été décidé

### Animation de boot (« A2 »)

Couleur unique : **violet Dubplex `#A146FF`** (= `--hot: oklch(68% .34 289)` de dubplexaudio.com, ramené
dans le gamut sRGB). La teinte exacte se règle sur une vraie LED : un WS2812 rend les violets plus bleus
qu'un écran.

- **Colonnes Moses (8 barres, 4 bandes × LEVEL/GR)** : dans chaque colonne, un petit scanner vertical fait
  l'aller-retour bas↔haut (cycle 0,9 s, ease cosinus), tête + traîne exponentielle derrière la tête.
  Chaque colonne est déphasée par rapport à la précédente (`cometes` dans la maquette).
- **Master + Booth (4 barres)** : une comète **radiale qui part du centre du potard Master** (x 320,64,
  y 22,0 mm sur la plaque) vers l'extérieur — donc vers la gauche dans les VU Master et vers la droite dans
  les VU Booth, LEVEL et GR ensemble — puis revient vers le potard (aller-retour, cycle 0,9 s, rayon
  10 → 90 mm). Les deux côtés sont symétriques (LED à 16..84 mm du centre). `cometesPotAR` dans la maquette.
- **Témoins (entrées A-D, FX A/B, D37)** : un point qui passe de l'un à l'autre.
- La géométrie se dérive en coordonnées physiques : les index de chaîne viennent de `vu_index()`, et la
  distance au potard Master se déduit de la position du segment dans sa barre (la maquette lit les
  centres du générateur de façade). Le constructeur peut soit recopier les distances dans une table
  vérifiée par `check_contract.py`, soit les calculer depuis le pas des LED ; ne pas les inventer.

### Sortie du boot

À la première MeterFrame valide : toutes les barres montent à fond en ~350 ms (couleurs VU), puis
retombent à 40 segments/s et rejoignent les vrais niveaux (le `max` des deux), c'est la séquence
`readyFrame` de la maquette. Ensuite rendu VU normal (`render_linked`).

### Lien perdu

Quand `link_up()` repasse à faux (500 ms sans trame, `NXS_LINK_TIMEOUT_MS`), l'animation de boot repart.
Le mode autonome actuel (`render_standalone`) n'est plus le comportement par défaut sans lien.

### Test façade

Commande console USB (une lettre, comme `s` et `n` ; `t` proposée) qui bascule le mode test : barres LEVEL
qui recopient leur pot, comme `render_standalone` aujourd'hui. Il prime sur tout le reste (boot, VU, veille)
jusqu'au prochain `t` ou au redémarrage. Le README firmware (« Sans Bela ») est mis à jour.

### Veille (« V3 »)

- **Look** : anneaux arc-en-ciel qui partent du potard Master et s'éloignent lentement ; teinte fonction
  de la distance au potard moins le temps (un tour de roue en ~10 s), luminosité constante. `rbOndes`
  dans la maquette. Toutes les LED, témoins compris.
- **Entrée** : lien vivant **et** aucun geste **et** aucun son depuis `délai` (défaut 30 s).
  - *Geste* = une valeur de pot **filtrée** qui change (celle qui part dans la StatusFrame, donc le bruit
    ne réveille pas) ou un KILL qui bascule.
  - *Son* = niveau Master out **ou** Booth out de la MeterFrame au-dessus d'un seuil de silence.
- **Sortie** : immédiate, au premier geste ou son, directement sur les VU (pas de fondu, pas de séquence).
- Lien perdu pendant la veille → animation de boot (la règle « lien perdu » prime).
- Veille désactivée → jamais de veille, rien d'autre ne change.

### Réglage : moteur et protocole

- Deux `ParamId` ajoutés en fin d'enum : activation (bool, défaut ON) et délai (défaut 30 s). Normalisés
  0..1 sur le fil, conversion dans `Params.h` (`param_conv`).
- **Jamais dans un preset** : à documenter dans `Params.h` comme `LARSEN_CLEAR` (« a preset format MUST
  NOT persist it »), pour que l'Epic 3 les exclue.
- `SurfaceLink` encode les deux dans **l'octet [3] de la MeterFrame** (aujourd'hui « reserved 0 ») :
  `0` = inconnu → le Pico applique le défaut 30 s, `255` = veille désactivée, `1..254` = délai par pas de
  10 s (10 s .. 42 min 20 s). `NXS_PROTO_VERSION` passe à 2, taille de trame inchangée.

### Versions de protocole différentes (décidé par Leo : option A)

Version stricte, comme le veut la règle du header : un côté rejette toujours une trame d'une autre version.
Mais le Pico **distingue** « pas de trame » de « trames du Bela à une autre version » (bon magic `0x4D`,
version ≠ `NXS_PROTO_VERSION`) et montre alors un **look « incompatibilité »** distinct du boot et de la
veille (proposition : pulsation rouge lente sur toute la façade), tant que ces trames arrivent. La console
`s` affiche la version reçue. Côté moteur, `SurfaceLink` journalise (tmpfs, une fois, pas à chaque trame)
une StatusFrame de version différente.

**Le moteur doit continuer d'écrire pendant une incompatibilité**, sinon le Pico ne voit jamais rien :
aujourd'hui `SurfaceLinkCore::tick` n'écrit sa MeterFrame qu'après une StatusFrame acceptée (`online_`).
À partir de la v2, une StatusFrame au bon magic, à la bonne longueur et au CRC valide mais d'une autre
version met le lien dans un état « incompatible » : le moteur ignore ses pots (aucune écriture de
paramètre) mais continue d'écrire sa MeterFrame (niveaux à zéro suffisent), pour que le Pico puisse
afficher le look. Limite assumée de **cette** transition : un moteur v1 (déjà déployé) n'a pas ce
comportement, donc un Pico v2 face à un moteur v1 reste sur l'animation de boot. Les incompatibilités
futures (v2 ↔ v3) seront, elles, visibles. Option écartée : accepter v1 et v2 en transition (contredit la règle
et ne protège que ce changement-ci). Conséquence de déploiement : moteur et firmware Pico se mettent à jour
ensemble ; le pipeline de rebrand ne flashe pas le Pico, c'est une étape manuelle à noter dans la procédure.

### Réglage : bridge et webapp

- Le bridge garde un petit fichier de réglages d'appareil (JSON) dans son répertoire de config, lu au
  démarrage ; valeurs par défaut s'il est absent ou illisible (jamais d'échec du bridge pour ça).
- À chaque connexion au moteur (et à chaque changement), le bridge écrit les deux paramètres dans le moteur.
- La webapp expose, dans le menu Réglages (`SettingsMenu.tsx`), une section façade : interrupteur
  « Veille » + délai. Ces réglages sont **côté appareil** (bridge), pas en `localStorage` comme les réglages
  d'affichage des meters.

## Laissé au constructeur (ses décisions, à signaler en revue)

- Forme exacte de l'API bridge (REST dédié recommandé, à côté des endpoints existants) et nom du fichier JSON.
- Nom des deux `ParamId` et plage du délai exposée dans la webapp (dans 10 s .. 42 min).
- Implémentation virgule fixe / tables, et découpage du rendu entre les étapes de scan.
- Seuil de silence (proposition : sous −60 dBFS sur Master et Booth out).
- Valeurs de luminosité. Proposition : boot et veille autour de 32/255 (le mode autonome actuel est à 16,
  `RENDER_BRIGHT_NORMAL` à 128), à régler sur la façade comme les autres constantes provisoires.
- Lettre de la commande console (`t` proposée).
- Organisation des fichiers firmware (proposition : `src/pure/anim.c/.h` pour les rendus boot/veille/sortie,
  et une petite machine d'état pure — boot / sortie / VU / veille / test — testée sur l'hôte).

## Vérification attendue

- Tests hôte : machine d'état (transitions boot → sortie → VU → veille → VU, lien perdu depuis chaque état,
  veille désactivée, octet [3] = 0 / 255 / n, trames d'une autre version → look incompatibilité, retour
  au boot quand elles cessent), et rendus (nombre de LED allumées, pas de dépassement
  d'index, rien d'allumé hors des 223 positions).
- Mesure du temps de rendu d'une trame sur le Pico (console `s` ou équivalent) : le scan ne doit pas
  s'allonger.
- Encodage/décodage de l'octet [3] testé des deux côtés (le header est commun).
- **Non vérifiable sans matériel**, à dire comme tel : rendu réel des couleurs, luminosité, et tout ce qui
  dépend d'un vrai Pico (la surface n'a pas encore tourné sur une façade complète).
