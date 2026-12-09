# Routage des entrées/sorties sur le Bela, depuis la web UI — design (story 7.9)

Date : 2026-11-29. Demandé par Leo. Statut : **à approuver** (questions ouvertes au § 9).

## Intention

Sur le desktop, l'opérateur choisit déjà quel canal de sa carte son alimente quelle entrée du préampli,
dans la web UI (Main module ⚙ › « Inputs & Outputs », story 7.6). Sur le préampli physique, ce câblage est
**figé à la compilation** (`native-preamp/Config.h`, lu en dur par `render.cpp`) : changer quel jack
alimente quoi demande de recompiler le moteur.

Le but : que l'opérateur du Bela règle ses I/O **sur le même écran** que l'utilisateur desktop. Sur le
Bela, « Inputs from » / « Outputs to » n'ont pas de sens (c'est toujours le Gem Multi) ; ce qui reste,
c'est la colonne « quel jack → quel port du moteur ».

Le 2026-11-29, la colonne de routage a été **retirée du launcher desktop** pour cette raison : elle doit
vivre dans la web UI, seul endroit commun aux deux hôtes.

## Objectifs

- La page « Inputs & Outputs » apparaît sur le Bela, **sans branche « Bela » dans le SPA** : le Bela
  **déclare** sa surface routable par le même mécanisme (sentinelle 0xFFF9) que le desktop. C'est le
  critère d'acceptation central de 7.9 : « si 7.9 demande des changements d'UI au-delà des libellés et
  d'une liste de canaux, 7.6 a construit la mauvaise chose ».
- Les canaux portent les **noms des jacks de la façade**, pas « Input 3 ».
- **Sans réglage, le comportement est exactement celui d'aujourd'hui** : une machine qui n'ouvre jamais
  la page sonne pareil, au bit près.
- Un re-patch prend effet en direct, sans clic, à une frontière de bloc (mécanisme 7.6 existant).
- Le réglage **survit au redémarrage** et n'est **jamais dans un preset** (réglage de l'appareil, comme
  les cibles des potards Send et la luminosité).

## Non-objectifs

- « Computer audio » (capture système, 7.8) : n'existe pas sur le Bela, n'est pas déclaré.
- Changer le gain analogique, l'impédance ou le niveau des entrées (le PGA reste à 0 dB, `setup()`).
- Router OUT 0/1 (casque du Gem, AIC3106) : reste un miroir fixe du master (voir § 5).
- Le sub (OUT 9) : pas encore construit, reste à zéro.

## Anti-objectifs

- **Aucune logique de routage dans `InputCore` ni dans les DSP** : `render.cpp` nourrit le patchbay, c'est
  tout (AC de 7.9).
- **Aucune allocation, verrou, syscall ou log ajouté au chemin audio.** Le budget est 363 µs à `-p16`.
- **Le moteur n'écrit jamais sur la carte SD** (règle appliance de CLAUDE.md) : la persistance est
  faite par le bridge, pas par le process RT.
- Pas de second chemin de code côté bridge ou SPA pour le Bela : une autre *valeur* de déclaration, pas
  un autre *code*.

## 1. État des lieux

| Élément | Desktop | Bela aujourd'hui |
|---|---|---|
| Carte des canaux | `nxhost::Patchbay` + `ChannelMap`, éditable à chaud | constantes `cfg::k*` (`Config.h`), en dur dans `render.cpp` |
| Déclaration 0xFFF9 | `RoutingService` attaché au `ControlServer` | aucun provider → `routable = false` → l'onglet est caché |
| Application 0xFFF8 | `RoutingService::applyRouting` → `Patchbay::setMap` (double tampon) | — |
| Persistance | `patchbay.json` écrit par l'hôte (thread ControlServer) | — |
| Boucles FX internes | oui (`LOOP_A`/`LOOP_B`, anneau de kMaxBlock) | non : boucles matérielles |

`ChannelMap::belaDefault()` existe déjà et reproduit `Config.h` (testé par `native_patchbay_test`),
**sauf deux choses qu'un `ChannelMap` ne sait pas exprimer** :

1. **Le repli mono du send FX B** : sur le Bela, OUT 8 reçoit `(L+R)/2`. Un `ChannelMap` qui envoie L et
   R sur le même canal fait une **somme** (+6 dB sur un signal corrélé).
2. **Le miroir du master sur OUT 0/1** (casque du Gem) : un port ne va que vers un canal.

Ce sont les deux obstacles techniques réels ; le reste est de la plomberie existante.

## 2. Architecture retenue

```
             web UI (RoutingContents, inchangé sauf libellés)
                    │ 0xFFF9 declare / 0xFFF8 apply
   bridge ──────────┤  + persistance bela-routing.json (/data/nexus/config), rejouée à la connexion
                    │
   ControlServer ── RoutingService (même classe que le desktop)
                    │ setMap (double tampon, thread non-RT)
   render.cpp ───── Patchbay::gather / prepareOutputs / scatter, à la place des readCh/writeCh cfg::k*
```

- `render.cpp` attache un `RoutingService` au `ControlServer` (comme `EngineHost` sur le desktop), avec
  `setSystemAudioAvailable(false)` et un `setDevice("Gem Multi", 10, 10, noms_entrées, noms_sorties)`.
- Le **rôle** de chaque jack vient des noms déclarés (§ 4), le SPA ne connaît que ce qu'on lui déclare.
- **Pas de `setPersist` côté moteur** (pas d'écriture SD depuis le process RT). Le bridge, qui relaie déjà
  0xFFF8, mémorise la dernière carte **acceptée** dans `bela-routing.json` et la rejoue au moteur à chaque
  (re)connexion — exactement le schéma de `surface.json` (luminosité) et `device-settings.json`.
  Écriture atomique, différée de 2 s, sur `/data` (règle « ancillaire non-RT » de CLAUDE.md).
- Au démarrage du moteur, avant que le bridge ne rejoue quoi que ce soit : **`belaDefault()`**. Une
  machine sans fichier reste donc sur le câblage d'aujourd'hui.

### Pourquoi pas `DesktopHostProcess::processDeviceBuffer`

Il fait du sous-découpage de blocs (le desktop reçoit 64-1024 frames) et un anneau de boucle interne de
kMaxBlock. Sur le Bela F = 16, toujours : on appelle directement `pinBlock` / `gather` / `prepareOutputs`
/ `scatter`, sans la couche de sous-blocs. À vérifier : `gather` attend des pointeurs **par canal** ; le
Bela est entrelacé par défaut. Deux options, à mesurer (§ 7) :
- (a) passer le Bela en **non entrelacé** (`BelaInitSettings::interleave = 0`) et construire 10 pointeurs
  `ctx->audioIn + ch * F` : zéro copie ;
- (b) garder l'entrelacé et dé-entrelacer dans des tampons de pile (10 × 16 floats) : une copie de plus.

## 3. Les deux extensions du `ChannelMap`

1. **Repli mono d'un send stéréo** : quand `out[L]` et `out[R]` visent **le même** canal device, le
   patchbay écrit `(L+R)/2` au lieu de `L+R`. Règle générale, pas un cas Bela : sur le desktop, choisir
   « Out 1 » pour un stage stéréo fait aujourd'hui la même somme à +6 dB, c'est donc aussi une
   correction là-bas. Coût : une comparaison par stage et par bloc.
2. **Le miroir OUT 0/1** reste hors `ChannelMap` : `render.cpp` le recopie depuis le master **après**
   `scatter`, comme aujourd'hui. Il suit donc le jack choisi pour le master. Le sub (OUT 9) reste à zéro
   de la même façon. Les deux sont documentés comme non routables.

La déclaration change sur **deux points**, et seulement ceux-là :
- solder la dette 7.6 « le SPA invente les bus A/B » (`deferred-work.md`) : la déclaration porte
  l'ensemble des bus internes proposés, le SPA construit ses `<option>` à partir de lui ;
- un drapeau `host_persists` (§ 6) : l'hôte sauvegarde-t-il lui-même la carte (desktop) ou le bridge
  doit-il le faire (Bela) ?

## 4. Noms des canaux (ce que l'opérateur lit)

Deux conventions coexistent déjà (CLAUDE.md, `Config.h`) : index moteur 0-based, libellés 1-based. Ici on
**déclare directement les légendes de la façade**, ce qui rend la question sans objet pour l'opérateur.

| Index device | Entrée (ADC3140) | Sortie (ES9080) |
|---|---|---|
| 0, 1 | non déclarés (AIC3106) | miroir casque, non déclarés |
| 2, 3 | `IN A L`, `IN A R` | `BOOTH L`, `BOOTH R` |
| 4, 5 | `IN B L`, `IN B R` | `MASTER L`, `MASTER R` |
| 6 | `IN C` | `SEND A L` |
| 7 | `IN D` | `SEND A R` |
| 8 | `RETURN A` | `SEND B` |
| 9 | `RETURN B` | `SUB` (non routable tant qu'il n'est pas construit) |

⚠️ Les légendes exactes sont à reprendre de `hardware/main_module/faceplate/.../main_module_labels.json`
(question 2). Les index non déclarés n'apparaissent pas dans les menus : la déclaration ne liste que les
8 + 8 canaux du hub.

## 5. Ce que l'opérateur peut faire avec

Exemples qui justifient la story (à valider, question 1) :
- utiliser une **boucle FX en interne** quand rien n'est branché sur Send/Return A (l'effet sonne sans
  câble), ou au contraire la sortir sur ses jacks ;
- envoyer le **booth sur les jacks du master** et inversement, selon la sono de la salle ;
- prendre **Return A/B comme entrées** supplémentaires (deux mics de plus, par exemple) ;
- couper une entrée inutilisée (Off) pour qu'elle ne ramène pas de bruit.

## 6. Bridge et SPA

- Bridge : aucun nouveau endpoint. 0xFFF9/0xFFF8 existent. Ajout : persister la dernière carte acceptée
  (`bela-routing.json`) et la rejouer à la connexion du moteur ; ne **jamais** la mettre dans un preset.
  Sur le desktop rien ne change (c'est l'hôte qui persiste `patchbay.json`) : la persistance côté bridge
  est activée par un drapeau de la déclaration (`host_persists = false`), pas par un test « est-ce un
  Bela ».
- SPA : la page s'allume d'elle-même (`useAudioDeviceRouting`). Changements attendus, tous déclaratifs :
  libellé d'en-tête sans « device » quand la déclaration n'en nomme pas, `<option>` des bus internes
  pilotées par la déclaration (dette 7.6), aucun « Computer audio » (non déclaré).

## 7. RT : ce qu'il faut mesurer

Rien n'est mesuré à ce stade : **ne pas affirmer de coût avant la mesure**.
- Banc `bench-engine.sh`, `-p16`, ancienne et nouvelle version **dans le même run** (`maxUs` est un
  transitoire de démarrage : ne jamais comparer `maxUs` entre deux redémarrages, cf. Larsen).
- Soak plein moteur, sirène qui siffle, 2 h, **0 underrun** dans chaque fenêtre, avec **un re-patch toutes
  les 5 s via le bridge** (client gRPC-web persistant, pas de process lancé sur le Bela : cf. la leçon
  du 2026-11-12 sur ssh).
- Vérifier au bit près que `belaDefault()` donne la même sortie que le chemin `cfg::k*` actuel, sur un
  fichier de test (FX B replié inclus) : c'est la garantie « une machine non réglée ne change pas ».

## 8. Tests

- `native_patchbay_test` : repli mono `(L+R)/2` ; `belaDefault()` = câblage `Config.h` y compris le repli.
- Nouveau `native_bela_render_parity_test` (hôte, sans Bela) : la fonction de gather/scatter que
  `render.cpp` appelle, nourrie par `belaDefault()`, donne les mêmes buffers que l'ancien code.
- Bridge : persistance/rejeu de `bela-routing.json`, et jamais dans un preset.
- Device : le soak du § 7.

## 9. Questions ouvertes pour Leo

1. **Quels re-patchs veux-tu vraiment offrir sur scène ?** Tout (n'importe quel jack vers n'importe quel
   port, comme sur le desktop) ou une liste courte (§ 5) ? Tout est plus simple à coder (c'est l'existant)
   mais permet des patchs absurdes (Master sur Send B).
2. **Les légendes des jacks** : je reprends celles de `main_module_labels.json`, ou tu as une liste ?
3. **Boucles FX internes sur le Bela** : on les garde ? Elles ajoutent ~2,9 ms dans la boucle (anneau de
   kMaxBlock), qu'on pourrait réduire à 16 échantillons sur le Bela.
4. **Le miroir casque (OUT 0/1)** suit le master : il doit suivre le *jack* master choisi, ou le *bus*
   master quel que soit son jack ? (Proposé : le stage master, quel que soit son jack.)
5. **Garde-fou** : un re-patch qui coupe le master en plein set est-il acceptable, ou faut-il une
   confirmation dans l'UI pour toute route qui touche Master/Booth ?
