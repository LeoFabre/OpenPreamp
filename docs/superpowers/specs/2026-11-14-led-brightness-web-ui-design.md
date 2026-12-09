# Luminosité des LED de la façade et mode arc-en-ciel, depuis la web UI — design

Date : 2026-11-14. Demandé par Leo. Statut : à approuver. Inclut le mode arc-en-ciel (§ 7).

## Intention

Sur scène, la lumière change d'une salle à l'autre : club sombre, plein air en journée. L'opérateur doit
pouvoir régler **la luminosité de toute la façade** (VU, GR, témoins) depuis la web UI, en direct, sans
reflasher le Pico. Aujourd'hui elle est figée dans le firmware (`RENDER_BRIGHT_NORMAL = 128`, marqué
provisoire, `firmware/control_surface/src/pure/render.h`).

## Objectifs

- Un seul curseur global, de très faible à 100 %, qui agit sur les 224 LED.
- Effet en direct : la façade suit le curseur sans latence perceptible (le lien I²C tourne déjà à ~60 Hz).
- **Réglage de l'appareil**, pas d'un preset : il ne bouge que quand on le touche, et il **survit au
  redémarrage** du Bela (on règle à la balance, on le retrouve si le Bela redémarre pendant la soirée).
- Assignable en MIDI comme tout autre paramètre (gratuit avec l'approche retenue).

## Non-objectifs

- Réglages séparés VU / témoins (Leo : « un seul curseur suffit »).
- Capteur de lumière ambiante, luminosité automatique.
- Luminosité en mode autonome (Pico sans Bela) : reste à `RENDER_BRIGHT_STANDALONE = 16`.
- Bureau (desktop host) : il n'a pas de façade ; le paramètre y existe mais n'a pas d'effet.

## Anti-objectifs

- **Un rappel de preset ne doit jamais changer la luminosité** en plein set.
- Le curseur ne doit jamais permettre de dépasser le plafond de courant : le limiteur 4,5 A du Pico reste
  prioritaire (à 100 %, une façade très chargée est atténuée par le Pico, c'est voulu).
- La façade ne doit pas pouvoir devenir noire par erreur : le minimum du curseur reste visible.
- Aucune écriture sur la carte SD à chaque mouvement du curseur (une écriture SD perturbe le RT sur ce SoC,
  cf. CLAUDE.md « SD-card logging »).

## Approches

- **A. Paramètre moteur, mémorisé par le bridge — retenue (Leo, 2026-11-14).** Nouveau `ParamId`
  ajouté en fin d'enum ; la web UI le règle comme n'importe quel paramètre ; `SurfaceLink` le met dans
  l'octet réservé de la MeterFrame ; le bridge le persiste dans son dossier de configuration et le
  rejoue au moteur à chaque connexion. Réutilise tout le chemin de contrôle, MIDI-learnable. Coût : le
  futur format de preset devra l'exclure.
- **B. Réglage propre au bridge** (`/api/surface/brightness`) transmis au moteur par un canal dédié
  (RPC ou shm). Hors presets par construction, mais second chemin de contrôle pour une valeur, et pas
  de MIDI. Écartée.
- Le bridge qui parlerait directement I²C au Pico : impossible, le bus appartient au moteur
  (`SurfaceLink`).

## Conception

### 1. Paramètre moteur — `native-preamp/Params.h`

- `LED_BRIGHTNESS` ajouté **juste avant `_COUNT`** (AD-4 : ajout en fin, jamais de renumérotation), avec
  son commentaire de bloc daté comme les autres ajouts.
- Valeur normalisée 0..1 sur le fil (convention sushi_rpc). Pas de DSP : le moteur ne fait que la
  stocker ; `SurfaceLink` la lit.
- **Loi (décision de design, à valider à l'œil)** : `octet = 1 + round(254 × n²)`, donc 1..255. Le carré
  donne de la finesse dans le bas de course, là où se joue un club sombre ; le plancher à 1 garantit que
  la façade ne s'éteint jamais complètement. La conversion vit dans `param_conv` (`Params.h`), une seule
  fois, utilisée par `SurfaceLink`.
- **Défaut** : `n = 0,70711` → octet 128, identique au `RENDER_BRIGHT_NORMAL` actuel : sans réglage
  enregistré, la façade se comporte exactement comme aujourd'hui.

### 2. Protocole I²C — `native-preamp/surface/SurfaceProtocol.h`

- MeterFrame octet `[3]` : `reserved 0` → **`brightness` (1..255)**. Taille et CRC inchangés.
- `nxs_meters` gagne un champ `uint8_t brightness`, packé/dépaqueté à l'octet 3, et un champ `flags`
  (octet 22, § 7) ; la trame passe à 24 octets.
- **`NXS_PROTO_VERSION` 1 → 2** (règle du fichier : tout changement de layout bumpe). Un firmware v1
  rejette les trames v2 et réciproquement : le moteur et le Pico se mettent à jour ensemble.
- Un `brightness` reçu à 0 (ne doit pas arriver) est traité comme `RENDER_BRIGHT_NORMAL` par le Pico.

### 3. Moteur — `native-preamp/SurfaceLink.h`

- Au moment de packer la MeterFrame (dans l'échange, après `hold_.take()`), `SurfaceLink` lit le
  paramètre via le hook existant `hooks_.read(hooks_.ctx, LED_BRIGHTNESS)`, le convertit avec
  `param_conv`, et remplit `m.brightness`. Non-RT (thread `SurfaceLink`), aucun nouveau producteur sur
  `pushParam`.

### 4. Firmware — `firmware/control_surface/`

- `src/hw/main.c` : en mode lié, `render_linked(&s_vu, s_frame, brightness_reçue)` au lieu de
  `RENDER_BRIGHT_NORMAL`. La dernière valeur valide est gardée ; elle ne sert que tant que le lien est
  vivant (au timeout de 500 ms, on retombe en autonome à 16, comme aujourd'hui).
- Le limiteur 4,5 A s'applique **après** le rendu, inchangé : il borne toujours la trame finale.
- `tests/` : un test de rendu avec une luminosité reçue, et `check_contract.py` si ce dernier vérifie les
  octets de la MeterFrame.

### 5. Bridge — `webapp/backend/`

- `graph_model.rs` : nouveau processeur **`Surface`** (ou paramètre ajouté à un processeur « global »
  existant si le modèle en a un — au builder de choisir le plus cohérent avec le graphe actuel), un
  paramètre `"LED Brightness"`, `DomainKind::Raw`, défaut `0.70711`, mappé sur `E::LED_BRIGHTNESS`. Le
  miroir d'enum Rust gagne l'entrée correspondante, au même ordinal.
- **Persistance** : fichier `surface.json` dans le même dossier que `midi-map.json` (même résolveur :
  `NEXUS_CONFIG_DIR`, sinon le défaut ; sur le Bela actuel c'est `/data/openpreamp/config/`, où
  `midi-map.json` est déjà). Format : `{"schema_version": 1, "led_brightness": 0.70711}`.
  - **Écriture différée** : à chaque `SetParameterValue` sur ce paramètre, le bridge arme une
    temporisation ; il écrit le fichier **2 s après le dernier mouvement**, en écriture atomique
    (fichier temporaire + `rename`). Un glissé de curseur = une seule écriture SD.
  - **Lecture** au démarrage du bridge ; fichier absent ou illisible → défaut, sans erreur bloquante
    (même politique que `midi-map.json`).
  - **Rejeu** : à chaque (re)connexion du canal de contrôle au moteur (`control_channel.rs`, là où le
    dump 0xFFFF/0xFFFE est déjà relancé), le bridge pousse la valeur enregistrée, puis laisse le dump
    hydrater l'état partagé. Le moteur démarre toujours au défaut ; c'est le bridge qui le ramène au
    réglage. Le moteur déclare `0.70711` comme `defaultNorm()` de ce paramètre (dump 0xFFFE), au chiffre
    près, comme l'exige déjà le commentaire de `Notch Q`.
  - Une valeur arrivée par MIDI passe par le même chemin et est persistée pareil.
- La relecture du moteur à 10 Hz (diff diffusé aux clients) fait le reste : toutes les web UI ouvertes
  voient le curseur bouger.

### 6. Web UI — `webapp/frontend/` (sous-module)

- `SettingsMenu.tsx` : un curseur **« Luminosité de la façade »**, à côté des réglages des VU-mètres, qui
  lit et écrit le paramètre via `paramStore` / `lib/sushi.ts` comme les autres contrôles. Affichage en
  pourcentage de la course (0–100 %).
- **Pas dans `settingsStore`** (localStorage, propre à chaque navigateur) : c'est un réglage de
  l'appareil, il vit dans le moteur et le bridge.

### 7. Mode arc-en-ciel (ajouté le 2026-11-14, demande de Leo)

« Juste pour kiffer » : un bouton dans la barre de navigation de la web UI met toute la façade en
arc-en-ciel ; **dès qu'un potard bouge, ça s'arrête** et la façade revient aux VU.

- **Paramètre** `LED_RAINBOW` (bool), ajouté juste après `LED_BRIGHTNESS`, défaut 0. **Jamais
  persisté** : le bridge ne l'écrit pas dans `surface.json`, le moteur démarre toujours à 0, et le futur
  format de preset NE DOIT PAS le stocker (§ 8).
- **Protocole** : la MeterFrame passe de 23 à **24 octets** : `[22] flags` (bit 0 = arc-en-ciel, autres
  bits à 0), `[23]` CRC-8 sur 0..22. Même bump `NXS_PROTO_VERSION` 1 → 2 que la luminosité : un seul
  changement de protocole pour les deux.
- **Rendu, côté Pico** (il a les LED et une horloge, l'animation ne coûte rien au lien) : la couleur
  dépend de la **hauteur sur la façade**, pas de la position dans la chaîne, donc toutes les barres sont
  synchronisées (LEVEL et GR des 4 Moses, Master, Booth avec son inversion `17 - segment`) ; elle défile
  vers le haut, un tour en 4 s ; les témoins (D37 de Booth, Input A–D, FX A–B) prennent la couleur du bas ;
  D37 de Master reste noire. À la luminosité reçue (§ 1), limiteur 4,5 A appliqué après, comme toujours.
  Le prototype MicroPython `hardware/main_module/firmware/main.py` (2026-11-14) est la référence visuelle
  validée à l'œil par Leo. Bit à 0 → retour aux VU à la trame suivante. Lien perdu → autonome, comme
  aujourd'hui.
- **Arrêt au potard, côté moteur** (le moteur est la seule source de vérité, et l'état revient tout seul à
  la web UI) : dans `SurfaceLink`, quand `LED_RAINBOW` est à 1 et qu'une StatusFrame valide montre
  **une position de potard différente de la trame précédente, ou un KILL qui bascule**, le moteur remet
  `LED_RAINBOW` à 0 par sa propre file (`pushParamSurface`, jamais un producteur de plus sur
  `pushParam`). Le Pico répète exactement la même valeur pour un potard immobile (contrat du protocole),
  donc toute différence est un geste. Le geste fait **aussi** son travail normal (takeover inchangé). La
  première trame après la connexion sert de référence et n'arrête rien.
  - Limite connue : un potard en l'air (nappe débranchée) peut bouger tout seul et couper l'arc-en-ciel
    sans cesse. Même limite que celle déjà documentée pour les paramètres.
- **Web UI** : un bouton icône (arc-en-ciel) dans la barre de navigation, qui bascule `LED_RAINBOW`,
  surligné quand il est actif. Son état vient du paramètre : la relecture du moteur à 10 Hz l'éteint dans
  toutes les web UI ouvertes quand un potard l'arrête (~100 ms).
- **Bridge** : `"LED Rainbow"`, `DomainKind::Bool`, défaut 0, sur le même processeur que `LED Brightness`.

### 8. Presets (Epic 3, futur)

- **Le format de preset NE DOIT PAS stocker `LED_BRIGHTNESS` ni `LED_RAINBOW`.** Commentaire `⚠️` à côté
  des entrées dans `graph_model.rs` (même forme que pour `LARSEN_CLEAR`) et ligne dans CLAUDE.md.

## Contraintes

- AD-4 : ordinals figés, ajout en fin d'enum, miroir Rust au même ordinal.
- Engine et firmware livrés ensemble (bump de protocole) : le pipeline `tools/rebrand/deploy-openpreamp.sh`
  déploie le moteur ; le Pico se reflashe avec le nouvel UF2 (CI ou build local, cf. README du firmware).
- Pas d'écriture SD par mouvement (écriture différée, cf. ci-dessus).
- Le contrôle de la façade n'a encore jamais été soaké sur `-p16` avec trafic I²C (CLAUDE.md) : cette
  fonction ne change pas ce trafic (même trame, même cadence), elle n'aggrave rien.

## Vérification

- Tests hôte : pack/unpack de la MeterFrame v2 (octet 3), loi `param_conv` (n = 0 → 1, défaut → 128,
  n = 1 → 255), rendu firmware avec luminosité reçue, persistance du bridge (écriture différée, lecture,
  fichier absent, fichier malformé, rejeu à la connexion).
- Sur le Bela : curseur à fond / au minimum → la façade suit ; redémarrer le bridge et le moteur → la
  valeur revient ; vérifier dans `/data/openpreamp/config/surface.json` qu'un glissé produit une écriture.
- **À l'œil (Leo)** : la loi en carré donne-t-elle assez de finesse en bas ? Le défaut 128 reste-t-il le bon
  point de départ ?

## Laissé au builder

- Nom et emplacement exact du processeur dans le graphe (`Surface` nouveau, ou processeur global existant).
- Structure interne de la persistance dans le bridge (module à part, à la manière de `midi.rs`).
- Libellé et style exacts du curseur dans le menu Réglages.

## Décisions prises par Claude (à vérifier par Leo)

- Loi en carré et défaut 128 (= comportement actuel). Le plancher à 1/255 (pas de noir complet) est
  **validé par Leo** (2026-11-14).
- Arc-en-ciel : arrêté aussi par un KILL qui bascule, pas seulement par un potard ; rendu calqué sur le
  prototype MicroPython ; arrêt décidé par le moteur.
- Mode autonome inchangé à 16.
- Écriture différée de 2 s, fichier `surface.json` à côté de `midi-map.json`.
- Curseur dans le menu Réglages, pas sur la page de mix.
