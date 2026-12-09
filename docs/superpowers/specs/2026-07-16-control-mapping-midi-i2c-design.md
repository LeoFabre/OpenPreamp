# Mapping de contrôle : USB MIDI + surface I2C, éditable par l'utilisateur

**Date** : 2026-07-16
**Statut** : ⚠️ **PROPOSITION — non ratifiée. Ne pas implémenter en l'état.**
**Amende** : `2026-07-05-control-connectivity-can-bus-design.md`, `2026-06-11-pot-takeover-design.md`,
`2026-06-20-native-sampler-trigger-and-live-reload-design.md`

> ## ⚠️ À lire avant tout le reste
>
> Ce document a été rédigé contre un checkout **en retard de 16 commits**, sans connaissance de
> `_bmad-output/planning-artifacts/architecture/architecture-nexus-preamp-2026-07-15/ARCHITECTURE-SPINE.md`,
> du SPEC kernel (`CAP-30`), du PRD `FR-30`, ni de l'**Epic 6 « MIDI Control Mapping »** qui existait
> déjà (stories 6.1/6.2, datées 2026-07-15). Il duplique donc du travail existant et **contredit des
> décisions d'architecture ratifiées**. Il est conservé pour son raisonnement, pas pour ses conclusions.
>
> **Déjà décidé par le spine — ce document ne l'invente pas :**
> - **AD-3 / AD-9** : une SPSC **par producteur**, toutes les sources convergent sur `ParamId`.
> - **AD-11** : l'ingest I2C est déjà un thread non-RT **dans le moteur**, motivé par « keeps pots
>   working if the bridge dies ». C'est l'argument central de ce document, déjà écrit ailleurs.
> - **AD-10 / AD-12** : mapping **device-global**, jamais dans un preset.
>
> **Ce qui reste à instruire — la vraie valeur de ce document :**
> 1. **Challenge d'AD-10** : le spine met le MIDI dans le **bridge** (AD-10) et les pots dans le
>    **moteur** (AD-11). Un crash du bridge tue donc le MIDI mais pas les potards, alors que le PRD §6.1
>    promet « MIDI-only operation ». Asymétrie à trancher.
> 2. **Le schéma pinné d'AD-10 n'a pas d'identité de device** (`{type, channel, number}`) : deux
>    contrôleurs aux CC recouvrants, ou un simple replug (les ids ALSA ne sont pas stables), et le
>    binding est ambigu.
> 3. **Auto-connect ALSA** (System Announce, zéro `aconnect`) : absent des AC de la story 6.1.
> 4. **Pas de hub** (décision de Leo, 2026-07-16) contre le « powered USB hub » de FR-30 et de l'Epic 6.
>    Le learn passe alors par le **gadget network USB-C**.
> 5. Suppression des params en mode learn + expiry par heartbeat ; les 3 familles d'encodage relatif.
>
> **Avant toute implémentation** : instruire ces 5 points contre le spine, et fusionner ce qui survit
> dans l'Epic 6 **existant** — surtout pas en créer un second.

## Problème

Le MVP doit accepter **les contrôleurs USB MIDI tiers** *et* **la surface physique I2C**, avec un
mapping **créé et modifié par l'utilisateur depuis la web UI**, façon Ableton : on clique un contrôle
dans l'UI, on actionne un contrôle physique, le binding est créé.

Trois obstacles dans l'état actuel :

1. **Il n'y a aucun MIDI dans la stack.** Les seuls symboles MIDI du dépôt sont des types protobuf
   `sushi_rpc` morts, hérités de sushi. C'est du greenfield complet.
2. **« USB MIDI » du spec CAN désigne l'inverse de ce qu'on veut.** Le spec 2026-07-05 (ligne 72) fait
   énumérer le RP2040 **en device** TinyUSB vers un PC — un canal de dev. Ça ne permet pas de brancher
   un contrôleur tiers. Et la ligne 16 ferme la porte évidente : « Un seul port USB host sur le Bela,
   déjà occupé par le dongle WiFi → pas d'USB MIDI direct ». Il faut donc une décision matérielle neuve.
3. **Le spec CAN suppose un mapping statique généré** (ligne 143 : un header unique définit le mapping
   paramètres et *génère* les copies firmware/webapp). Un binding runtime éditable casse ce modèle —
   et casse le pot-takeover, qui vit dans le RP2040 et a besoin de savoir quel param pilote quel pot.

## Décision

### Ingress USB : le port USB-A du Bela, arbitré par l'utilisateur

Le contrôleur MIDI se branche sur **le port USB-A du Bela**, via ALSA. Linux fournit déjà le driver
MIDI class-compliant. **Pas de hub interne** : l'utilisateur décide de ce qu'il branche — dongle WiFi
**ou** contrôleur MIDI. S'il veut les deux, il apporte son propre hub.

**Ceci renverse la décision clé #7 du spec 2026-07-05** (« USB du Bela intouché (dongle WiFi) »), mais
pas en ajoutant du matériel : **le port cesse d'être dédié au dongle et devient un choix d'usage.**

Rationale :

- Les alternatives côté Pico (Pico-PIO-USB, ou USB natif en host) sont **gated sur la fab du PCB** et
  entrent en collision avec le budget PIO déjà consommé par `can2040` — c'est exactement le scénario
  du repli MCP2515 évoqué ligne 130 du spec CAN. L'USB natif en host coûterait en plus le canal de dev
  (host **ou** device, pas les deux).
- Ça **ne dépend d'aucun matériel à fabriquer** : le MIDI marche sur la Bela d'aujourd'hui.
- Les IRQ USB tombent sur le **core 0** (`irqaffinity=0`), l'audio tourne sur les cores isolés 1-3.
  L'ingress USB ne touche pas le chemin RT.
- Un hub interne imposerait un composant, de l'alimentation et un point de panne mécanique à tous les
  exemplaires, pour un besoin que seuls certains usages ont.

Conséquence directe : **« MIDI-only operation » devient littéral** (PRD §6.1). Dongle débranché,
contrôleur branché : pas de WiFi, pas de web UI, pas de bridge utile — et l'audio et le MIDI tournent.
C'est la validation la plus forte du choix « le moteur est le plan de contrôle » : dans ce mode, le
bridge n'est même pas dans le tableau.

### Le learn a besoin des deux bouts — l'USB-C les donne

Le mode learn exige la SPA à l'écran **et** le contrôleur branché en même temps. Avec un seul port
USB-A, ça semble impossible. Ça ne l'est pas : **le PocketBeagle2 expose un réseau USB gadget sur son
port USB-C**, sur lequel le spec update `2026-06-20` fonde déjà tout son contrat (ligne 84 : « Webapp
receives the `.swu` (drag-drop, **USB-C offline**) ») et que le TODO « Nexus USB installer » de
`CLAUDE.md` utilise (« finds the Bela over USB (gadget network) »).

Session de mapping : **USB-A = le contrôleur, USB-C = le laptop → SPA**. Zéro hub, zéro matériel.

`[ASSUMPTION: le gadget network est présupposé par un spec accepté et par l'installer, mais sa
configuration effective sur le device n'a pas été vérifiée à la rédaction de ce spec. Si elle manque,
c'est une dépendance de l'Epic 6 ; repli = le hub personnel de l'utilisateur, le temps du mapping. Le
mapping étant persistant et global, mapper une fois à la maison suffit pour jouer ensuite sans hub.]`

**Piste future (hors scope)** : un ESP32 en SPI comme interface WiFi libérerait l'USB-A définitivement,
supprimant l'arbitrage. À évaluer plus tard.

### Le moteur est le plan de contrôle (pas le bridge)

MIDI **et** I2C sont ingérés par le **moteur `native-preamp`**, chacun via un thread non-RT calqué sur
`ControlServer`. Le mapping, sa résolution et le takeover vivent dans le moteur.

Rationale :

- **Mode de panne.** Si le bridge meurt, on perd la web UI, le WS meters et l'upload de samples ;
  **l'audio et toute la surface physique continuent**. C'est le miroir de NFR6 (« bridge survives
  engine death ») et le bon comportement pour une machine de scène (90 % d'événements outdoor). Mettre
  le MIDI dans le bridge ferait tuer les potards par un crash du bridge en plein set.
- **Le bridge n'est pas un relais mince** — 5 356 lignes (`sushi_compat.rs` 1 771, `graph_model.rs`
  1 635, `main.rs` 956, `meters.rs` 447). Y greffer la gestion de périphériques MIDI est pire que
  d'ajouter un thread au moteur.
- **Le moteur fait déjà tout ce que ça demande** : `reloadSamplesFromConfig()` lit un JSON et le
  recharge à chaud via un drain RT-safe ; `ControlServer` est déjà un thread non-RT producteur unique
  de la SPSC, et déjà bidirectionnel (dumps `0xFFFF` / `0xFFFE`). On ne crée aucune capacité nouvelle.
- **Localité des valeurs.** Le takeover a besoin des valeurs courantes des params : dans le moteur, il
  les a par `snapshot()`, sans transport.

### Le pot-takeover descend dans le moteur

**Ceci amende la section « Où vit le pot-takeover »** du spec 2026-07-05 (lignes 78-84) et le placement
décrit dans `2026-06-11-pot-takeover-design.md`. La politique elle-même (SYNCED/DIVERGED +
value-scaling convergent + snap ε≈2 %, saut immédiat pour les switches) est **inchangée** ; seul son
lieu d'exécution bouge.

Le spec plaçait le takeover dans le RP2040 « la couche qui lit les pots », sous l'hypothèse d'un
mapping statique compilé dans le firmware. Avec un mapping runtime, le Pico ne sait plus ce que pilote
le pot 7 : l'argument s'inverse, le takeover doit vivre là où sont **la table et les valeurs**.

Conséquences :

- Le firmware Pico redevient bête : scan de pots + LEDs + CAN. Il émet des **positions brutes**.
- **Le push I2C « Bela → RP2040 : valeurs courantes des paramètres » (ligne 65) devient inutile.**
  Le protocole I2C se réduit à : Pico → Bela positions brutes + boutons ; Bela → Pico meters (LEDs).
  Ça dégonfle l'**Open Question #8** du PRD.

### Auto-connect ALSA — zéro configuration

Sur Elk/sushi, il fallait un `aconnect <contrôleur>:0 <sushi>:0` manuel. Inacceptable pour une machine
qu'on flashe et qu'on vend.

Le thread MIDI s'abonne au port **System Announce** d'ALSA (client 0, port 1) et reçoit `PORT_START` /
`PORT_EXIT`. Tout nouveau port lisible de type MIDI générique est **auto-connecté**. Mécanisme standard
(`a2jmidid`, auto-connect QjackCtl).

Bénéfices : aucune config utilisateur ; **hot-plug gratuit** (brancher un contrôleur en plein set le
connecte ; le débrancher ne fait rien planter).

**Conséquence sur le format** : avec l'auto-connect de tout, deux contrôleurs peuvent avoir des CC qui
se recouvrent. La clé d'un binding est donc **(device, canal, type, n°)**, pas juste le n° de CC. Et
comme **les numéros de client ALSA ne sont pas stables au replug**, `device` est le **nom** du device
(`"APC40 mkII"`), jamais son id.

### Portée du mapping : global appareil, hors presets

Un seul mapping par machine, persisté à part. Un mapping par preset ferait sauter les assignations
physiques en plein set, au chargement d'un preset. L'Epic 3 reste donc « params + routing », inchangé.

## Architecture

```
Contrôleur MIDI  ──┐  (l'un OU l'autre —
                   ├── USB-A ─► Bela ─► ALSA seq ─┐   l'user arbitre,
Dongle WiFi      ──┘                              │   pas de hub interne)
                                                  │  (auto-connect via
Laptop ─── USB-C (gadget net) ──► bridge/SPA      │   System Announce)
                                                  ▼
              ┌──────────────── moteur native-preamp (process RT) ─────────────┐
              │                                                                 │
              │  [thread MIDI]      [thread I2C, phase 2]     [ControlServer]  │
              │       │                    │                    TCP :51099     │
              │       └────────┬───────────┘                         │         │
              │                ▼                                     │         │
              │        ┌───────────────┐                             │         │
              │        │  ControlEvent │  (transport, device, canal, type,     │
              │        └───────┬───────┘   n°, valeur)                │        │
              │                ▼                                     │         │
              │        ┌───────────────────────┐                     │         │
              │        │  Résolveur de mapping │◄── control-map.json │         │
              │        │  + takeover           │    (reload à chaud)  │         │
              │        └───────┬───────────────┘                     │         │
              │                │                                     │         │
              │          SPSC #2, #3 (une par thread)          SPSC #1         │
              │                └──────────────┬──────────────────────┘         │
              │                               ▼                                │
              │                  drainParams() draine les N ─► thread RT       │
              └─────────────────────────────────────────────────────────────────┘
                                                 │
                          shm /dev/shm/nexus-* ◄─┘ (learn events + meters)
                                                 │
                                                 ▼
                                    bridge ─► WS ─► SPA React
```

- Trois producteurs (MIDI, I2C, bridge TCP) convergent vers **un seul** `ControlEvent` et un seul
  résolveur. Le thread RT reste l'unique consommateur.
- **Une SPSC par thread producteur, pas une SPSC partagée.** `project-context.md` (§ Native Engine &
  Real-Time Rules) pose la règle : « The `ControlServer` socket thread is the ONLY producer into the
  SPSC queue ; don't add other writers/readers to that path. » Une SPSC est mono-producteur par
  construction : y brancher `MidiIn` et `I2CIn` serait une data race sur le chemin le plus critique du
  moteur. Chaque thread producteur a donc **sa** SPSC, et `drainParams()` les draine toutes en tête de
  `process()`. Chaque queue conserve son invariant littéral (un producteur, un consommateur), sans lock
  ni CAS, sans toucher à la structure de données. Coût : N × la mémoire d'une queue (dérisoire) et N
  drains par bloc.
- **Pourquoi pas un thread unique qui poll tout** (TCP + ALSA + I2C, ce qui préserverait aussi
  l'invariant) : l'I2C est **maître**, il interroge le Pico sur une horloge au lieu d'attendre un fd ;
  une transaction I2C lente retarderait le MIDI. Threads séparés = producteurs découplés.
- **Pourquoi pas une MPSC** : ça toucherait la structure la plus safety-critical du moteur (CAS,
  ordonnancement) pour un gain nul par rapport à N SPSC.
- Le bridge **ne gagne aucune responsabilité MIDI**. Il relaie l'édition du mapping (SPA → fichier) et
  remonte les events de learn.

## Composants

| Composant | Où | Responsabilité | Modèle copié |
|---|---|---|---|
| `MidiIn` | moteur, thread non-RT | ALSA seq : auto-connect via Announce, décode CC/note, émet `ControlEvent` | `ControlServer` |
| `ControlEvent` | moteur, header | `{transport, device, canal, type, n°, valeur}` — vocabulaire commun MIDI/I2C | POD, pas d'alloc |
| `ControlMap` | moteur, thread non-RT | charge/recharge `control-map.json`, résout `ControlEvent → (ParamId, norm)` | `samplerCtl_.reloadFromConfig()` |
| `Takeover` | moteur | SYNCED/DIVERGED + scaling + snap 2 %, lit `snapshot()` | spec 2026-06-11 |
| `LearnShm` | moteur → bridge | ring des derniers `ControlEvent`, stores atomiques relaxés | `MeterShm` (`/dev/shm/nexus-meters`) |
| `I2CIn` | moteur, thread non-RT | **phase 2** : maître I2C, positions brutes → `ControlEvent` | `ControlServer` |

Chaque ligne est un pattern déjà en production dans le dépôt. On n'invente presque rien : on recopie
trois fois un thread producteur de SPSC qui marche.

## L'espace de cibles

`Params.h` (623 lignes) rend le mapping trivial : **tout est normalisé 0..1**. `ParamMsg` =
`{uint16_t id, float norm}` ; les continus passent par `lerp(norm, min, max)`, les bools par
`toBool(norm) = norm > 0.5`, les enums (`SIREN_TONE` 0..2, `SIREN_MODE` 0..3, `BIGKNOB_RESO_MODE`) par
`toInt(norm, lo, hi)`.

Donc **un CC 0..127 → norm 0..1 → n'importe quel `ParamId`**, sans cas particulier. Le type de la cible
ne sert qu'à choisir la politique de takeover par défaut (`jump` pour bool/enum, `scale` pour continu).

**Cible secondaire — le sampler.** Le chemin note existe déjà : frames sentinelles `kNoteOn = 0xFFFC` /
`kNoteOff = 0xFFFB` sur le même TCP 6 octets, `kBaseNote = 60`, 11 slots, `kKillNote = 59`. Le spec
2026-06-20 posait en non-goal explicite « webapp soft-trigger, **not a hardware keyboard** » —
**ce spec rouvre ce non-goal** : un clavier/pads MIDI devient une vraie source de notes sur un chemin
déjà câblé.

## Format du mapping

Résolution du chemin, dans l'ordre :

1. `$NEXUS_CONTROL_MAP` s'il est défini ;
2. `/data/nexus/control-map.json` si `/data/nexus` existe ;
3. sinon `$HOME/.nexus/control-map.json`.

La cible finale est `/data/nexus`, qui anticipe la partition writable de l'Epic 5
(`2026-06-19-resilient-appliance-foundation`) plutôt que de suivre le précédent `$HOME/SampleTower/`
qu'il faudrait migrer ensuite. **Mais `/data` n'existe pas encore** (Epic 5 est en backlog) : sans le
repli (3), le mapping ne persisterait pas sur le device d'aujourd'hui. Le repli disparaît de lui-même
quand la partition arrive — aucune migration à écrire, le fichier est simplement recréé au premier
mapping, ou copié à la main.

```json
{
  "version": 1,
  "bindings": [
    { "source": { "transport": "midi", "device": "APC40 mkII", "channel": 0, "type": "cc", "number": 7 },
      "target": { "param": "STRIP_A_GAIN" },
      "mode": "absolute", "takeover": "scale",
      "range": { "min": 0.0, "max": 0.8 }, "invert": false },

    { "source": { "transport": "midi", "device": "LPD8", "channel": 9, "type": "note", "number": 60 },
      "target": { "sampler_note": 60 } },

    { "source": { "transport": "midi", "device": "X-TOUCH mini", "channel": 0, "type": "cc", "number": 1 },
      "target": { "param": "BIGKNOB_FREQUENCY" },
      "mode": "relative-signbit" },

    { "source": { "transport": "i2c", "device": "main-module", "type": "pot", "number": 7 },
      "target": { "param": "STRIP_B_EQ_LOW" } }
  ]
}
```

- **`device` est un nom**, ce qui rend le mapping stable au replug et au reboot.
- **`transport` unifie phase 1 et 2** : la ligne `i2c` a la même forme. Phase 2 n'ajoute qu'un
  producteur d'events, zéro changement de format.
- **`takeover`** est déduit du type de la cible et surchargeable. `mode: relative-*` le rend sans objet.
- **`range` / `invert`** sont optionnels. C'est ce qui rend un contrôleur générique utilisable :
  limiter un fader de gain pour ne jamais atteindre +24 dB, inverser un fader monté à l'envers.
- Deux contrôles vers un même param marchent naturellement (chacun sa machine de takeover). L'inverse
  (un contrôle → N params, une macro) tombe gratuitement du format ; l'UI MVP ne le crée pas, mais rien
  ne le casse.

### Encodeurs relatifs

Il n'y a pas *un* encodage relatif mais trois familles concurrentes (signed-bit, two's complement,
signed-bit-2), et aucun contrôleur ne déclare la sienne. Plutôt qu'un menu imposé à l'utilisateur, on
**détecte pendant le learn** : si les valeurs entrantes ne se baladent que dans `{1..8}` ∪ `{120..127}`
en tournant, c'est relatif, et le motif dit laquelle des trois. Détection proposée, **override manuel**
dans le détail du binding pour les cas tordus.

## Le flux de learn

1. La SPA entre en mode mapping → le bridge arme le flag learn du moteur.
2. Le moteur publie tous les `ControlEvent` dans `LearnShm` — **et suspend leur application aux
   params**. Comportement Ableton : en mode map, bouger un fader ne l'envoie pas dans le décor, il ne
   fait que se déclarer.
3. L'utilisateur clique un contrôle UI, actionne un contrôle physique. La SPA a les deux bouts → écrit
   le binding → le moteur recharge à chaud.

**Le mode learn expire tout seul** : maintenu par heartbeat, il retombe après ~5 s de silence. Sans ça,
un crash de la SPA en mode map laisse le moteur **sourd à tous les potards**, en plein set, sans rien à
l'écran pour comprendre. Coût : un atomic et une comparaison d'horloge.

Le moteur publie les events **en permanence**, pas seulement en learn (une écriture de ring par event,
~100/s pour un balayage de fader — négligeable). Ça donne gratuitement un **moniteur MIDI** dans l'UI,
précieux quand un contrôleur ne répond pas et qu'il faut savoir si le problème est le câble, le canal
ou le mapping.

## Modes de panne

| Situation | Comportement |
|---|---|
| Contrôleur débranché en plein set | `PORT_EXIT` → désabonnement, **bindings conservés** (keyés par nom) → rebranché, ça remarche seul |
| `control-map.json` malformé | On **garde la map précédente en mémoire**, on log, on remonte l'erreur à la SPA. Jamais de wipe, jamais de crash |
| Fichier absent | Map vide, moteur tourne normalement |
| `ParamId` inconnu (param renommé/supprimé) | On saute **ce binding**, on garde les autres, on remonte à la SPA |
| ALSA indisponible | Moteur tourne sans MIDI, log, pas de crash |
| Ring learn plein | On écrase le plus vieux (events transitoires) |
| Mode learn bloqué | Expiry par heartbeat (~5 s) |
| Deux contrôleurs identiques branchés | Ambigu — **non-goal**, voir plus bas |

Les lignes 2 et 4 sont les plus importantes. Un JSON malformé qui viderait les bindings, ou un rename
de param qui viderait toute la façade, c'est une panne qu'on découvre à 23 h sur scène. **La map en
mémoire reste la source de vérité tant qu'un remplacement valide n'est pas arrivé.**

## RT

- Le résolveur tourne sur le **thread non-RT** : `event → résolution → pushParam()`. **Le thread RT ne
  voit jamais la map.**
- Conséquence : contrairement au sampler, **pas besoin de reload lock-free**. Le sampler en a un parce
  que son thread RT lit les buffers de samples ; ici seuls des threads non-RT lisent la map, donc un
  **mutex ordinaire est correct et suffisant**. C'est un pattern du dépôt à ne pas cargo-culter — il
  coûterait de la complexité pour rien.
- Les threads MIDI/I2C n'ont pas d'affinité CPU explicite → core 0, le core non isolé, comme
  `ControlServer` (dont le commentaire documente déjà ce choix).
- **Une SPSC par thread producteur** — voir § Architecture. C'est la contrainte la plus facile à violer
  par accident dans ce design : le réflexe naturel est de brancher les nouveaux threads sur la queue
  existante, ce qui casse silencieusement son invariant.
- Aucun alloc/lock/syscall n'entre dans `process()` : le chemin RT reste `drainParams()`, désormais sur
  N queues.

## Tests

- **Host, sans matériel** — `native-preamp/tests/` (Makefile + `test_dsp.cpp`, C++17, « builds and runs
  anywhere ») : le résolveur (`event → (ParamId, norm)`), la machine SYNCED/DIVERGED, les trois
  décodeurs relatifs, la dégradation du JSON (malformé / param inconnu / absent).
  *Note : la story 1.1 affirme « No unit-test harness in the native engine » — c'était vrai à sa
  rédaction (2026-07-05), le harnais a atterri le 2026-07-15.*
  Rappel du Makefile : **ne jamais copier `tests/` sur le device** (Bela globe `*.cpp` récursivement,
  `main()` entrerait en collision).
- **Device, sans contrôleur** : `modprobe snd-virmidi` fournit des ports MIDI virtuels, `amidi` y envoie
  de vrais CC. Teste **l'auto-connect et le hot-plug pour de vrai**, sans débrancher un APC40 à la main.
- **Soak** : `bench-native.sh` (period 16) avec un flood MIDI en parallèle → `underrunCount` doit rester
  à **0**. C'est la preuve que le thread MIDI ne perturbe pas l'audio.

## Découpage en deux phases

Le choix de l'ingress USB découple la livraison :

- **Phase 1 — MIDI + mapping + learn UX.** Ne dépend d'aucun matériel à fabriquer : moteur, SPA, et le
  port USB-A existant. Tourne sur la Bela d'aujourd'hui. Valide **toute** la mécanique de mapping
  (table, résolveur, takeover, learn, persistance, dégradation).
- **Phase 2 — la surface I2C réutilise le même mapping.** Gated sur la fab du PCB (stories 4.1/4.2).
  N'ajoute qu'un transport : un thread `I2CIn` producteur du même `ControlEvent`.

Intérêt : phase 1 dérisque l'Epic 4 en validant le mapping **avant** que le PCB existe.

## Non-goals (YAGNI)

- **Deux contrôleurs identiques** branchés ensemble (mêmes noms ALSA) : ambigu, non traité.
- **Mapping par preset** ou surcharge par preset : global appareil uniquement.
- **CC 14 bits**, pitch bend, aftertouch, program change (→ rappel de preset) : hors MVP.
- **Un contrôle → N params** (macros) : le format le permet, l'UI ne le crée pas.
- **MIDI out** (retour de valeurs vers les LED/motorisés d'un contrôleur) : hors MVP. Les LEDs de la
  façade passent par le chemin meters existant.

## Impact sur les documents existants

À amender une fois ce spec validé :

| Document | Changement |
|---|---|
| `2026-07-05-control-connectivity-can-bus-design.md` | Décision clé #7 (l'USB-A n'est plus dédié au dongle : arbitré par l'user) ; § « Lien hôte ↔ Bela » ligne 65 (push des valeurs de params supprimé) ; § « Où vit le pot-takeover » lignes 78-84 (descend dans le moteur) |
| `2026-06-11-pot-takeover-design.md` | Lieu d'exécution : moteur, pas RP2040. Politique inchangée |
| `2026-06-20-native-sampler-trigger-and-live-reload-design.md` | Non-goal « not a hardware keyboard » (ligne 29) rouvert |
| PRD `prd-nexus-preamp-2026-07-05` | FR-21 (USB-MIDI devient réel + résout l'`[ASSUMPTION]` sur l'ingress d'un contrôleur tiers) ; FR-26 (le firmware Pico perd le takeover ; accessibilité du port USB-A) ; note sous FR-22 ; **OQ #5 résolue pour l'ingress**, **OQ #8 dégonflée** |
| `epics.md` | Stories 4.3 / 4.4 largement réécrites (le takeover en sort) ; nouvelles stories MIDI phase 1 |
| `CLAUDE.md` | Chemin `control-map.json` + le fait que le moteur ingère MIDI |

Le passage par `bmad-correct-course` traite cette table.

## Décisions clés (résumé)

1. **Le port USB-A du Bela, arbitré par l'utilisateur** (dongle **ou** contrôleur, pas de hub interne) —
   renverse la décision #7 du spec CAN sans ajouter de matériel, et découple le MIDI de la fab. Le learn
   se fait avec le laptop en **USB-C** (gadget network).
2. **Le moteur est le plan de contrôle**, pas le bridge — pour le mode de panne (bridge mort = potards vivants).
3. **Le takeover descend dans le moteur** — là où sont la table et les valeurs. Politique inchangée.
4. **Auto-connect ALSA via System Announce** — zéro `aconnect`, hot-plug gratuit.
5. **Binding keyé par (nom de device, canal, type, n°)** — les ids ALSA ne survivent pas au replug.
6. **Mapping global appareil**, hors presets.
7. **Mutex, pas lock-free** — le thread RT ne voit jamais la map.
8. **Le mode learn expire par heartbeat** — un moteur sourd en plein set est inacceptable.
9. **Une SPSC par thread producteur** — la règle « un seul producteur » de `project-context.md` est
   tenue littéralement, pas contournée.
