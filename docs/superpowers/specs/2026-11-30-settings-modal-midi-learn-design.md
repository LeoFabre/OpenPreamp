# Modale Settings et MIDI learn en contexte (façon Ableton) — design

Date : 2026-11-30. Demandé par Leo. Statut : à approuver. Brainstorm du 2026-11-29/30 (option A retenue
pour l'affichage des bindings : popover ancré sur le contrôle).

## Intention

Deux problèmes liés :

1. **Les réglages de l'appareil s'entassent dans un dropdown.** Le menu engrenage
   (`webapp/frontend/src/components/SettingsMenu.tsx`) contient Meters, Faceplate (luminosité, veille,
   potards Send A/B, potard Booth), Security et Developer, tous en radio items. Il défile et il ne
   pourra pas accueillir le MIDI.
2. **Le MIDI mapping est un module** (`MidiModule`, monté dans `App.tsx`) au milieu des modules audio,
   alors que c'est de la configuration. Le flux est indirect : armer Learn, bouger un contrôleur, choisir
   la cible dans un `<select>` de noms ParamId bruts (`siren_volume`), puis cliquer Bind.

Le modèle visé est celui d'Ableton : un bouton **MIDI** dans la navbar, on clique sur un paramètre, on
tourne un potard, le binding est créé.

## Objectifs

- Une **modale Settings à onglets** remplace le dropdown de la navbar.
- Le **MIDI mapping quitte la liste des modules**.
- **Mode MIDI learn en contexte** : on clique sur le contrôle à l'écran, on bouge le contrôleur, et le
  binding est créé, sans `<select>` ni bouton Bind.
- **Comportement Ableton par défaut** (une source ↔ une cible), avec une option qui autorise le
  **many-to-many**.
- **Mobile supporté** : le mode MIDI y fonctionne aussi.

## Non-objectifs

- Déplacer les réglages propres à un module (Larsen, Crossover, Output stage, Echo, Sampler) : ils
  restent dans leur module. Le critère est simple : un réglage de l'**appareil** va dans la modale, un
  réglage du **son d'un module** reste dans le module.
- Changer le format de `midi-map.json` : aucune migration.
- MIDI out / feedback LED vers le contrôleur.
- Implémenter l'ingest MIDI sur le desktop host (c'est un stub hors ALSA, `midi.rs::spawn_ingest`).

## Découpage

Deux étapes livrables séparément. La première suffit à atteindre l'objectif immédiat.

### Étape 1 — Modale Settings

- Le bouton engrenage de `TempNavbar` ouvre un `DrawerDialog` existant : une `Dialog` sur desktop, un
  `Drawer` sur mobile.
- La modale a des onglets verticaux sur desktop, horizontaux et défilants sur mobile (`ui/tabs.tsx`) :

  | Onglet | Contenu (repris tel quel du dropdown, sauf MIDI) |
  |---|---|
  | **Display** | meters on/off, taux de stream, taux d'affichage |
  | **Faceplate** | luminosité, veille + délai, potards Send A/B, potard Booth |
  | **MIDI** | `MidiLearnContents` actuel, déplacé sans changement de logique |
  | **Security** | `SecurityPanel` (aujourd'hui ouvert depuis l'item « Password… ») |
  | **Developer** | Force resync, Print state |

- Les radio items de dropdown deviennent des contrôles de formulaire : `Switch`, groupes de boutons ou
  `<select>` dans le style de `MidiLearnContents`. La logique (`updateDevice`, contraintes Booth/Send,
  `loadDevice` à l'ouverture) ne bouge pas : seul le rendu change.
- `MidiModule.tsx` est supprimé et retiré de `App.tsx`.
- Le toggle de thème (`ModeToggle`) et le bouton rainbow restent dans la navbar : ce sont des actions
  rapides, pas des réglages.

### Étape 2 — Mode MIDI learn en contexte

#### Interaction

1. Un bouton **MIDI** dans la navbar (icône, à côté de l'engrenage) entre dans le mode et sort du mode.
   Échap sort aussi.
2. En mode MIDI :
   - chaque contrôle mappable reçoit un overlay à l'accent « armé » (`#610BF5`) ;
   - chaque contrôle déjà mappé affiche un badge court (`CC 21`, `N 36`, `+2` s'il a plusieurs sources) ;
   - un clic ou un drag sur un contrôle **ne change pas sa valeur** : il le **sélectionne** ;
   - le gate learn du bridge est armé (`POST /api/midi/learn?on=1`), donc le MIDI reçu ne pilote pas
     l'audio pendant le mapping. C'est le comportement existant, celui d'Ableton.
3. Sélectionner un contrôle ouvre un **popover ancré** sur lui (un drawer en bas sur mobile) :
   ```
   ┌─────────────────────────────┐
   │ Siren · Volume              │
   │ ● Waiting for MIDI…         │
   │ CC 21 · ch1 · APC40   [×]   │
   │ range 0 ─●──── 1  inv  rel  │
   └─────────────────────────────┘
   ```
4. Le premier événement MIDI reçu pendant qu'un contrôle est sélectionné crée le binding, selon la
   politique ci-dessous, et le sauve aussitôt (`saveMap`). Le popover reste ouvert pour régler la range,
   l'inversion ou le mode relatif. Ces options et la détection du mode relatif sont reprises de
   `MidiLearnContents`.
5. Cliquer sur un autre contrôle déplace la sélection. Sortir du mode désarme le gate.

#### Politique de learn (côté UI, une fonction pure)

`applyLearn(map, source, target, allowMulti) -> MidiMap`

- **`allowMulti = false` (défaut, Ableton)** : retire tout binding ayant la même **source** ou la même
  **cible**, puis ajoute le nouveau. Tourner un potard déjà mappé sur A après avoir cliqué B le
  **déplace** de A vers B.
- **`allowMulti = true`** : retire seulement un binding identique (même source **et** même cible), puis
  ajoute. Une source peut alors piloter plusieurs cibles, et une cible peut avoir plusieurs sources. Le
  popover liste alors toutes les sources du contrôle, chacune avec sa range : des ranges inversées sur
  deux cibles donnent un crossfade.
- L'option se trouve dans l'onglet MIDI : « Allow several mappings per control ». Elle est persistée
  dans `settingsStore`, comme les autres préférences d'affichage. Ce n'est qu'une politique d'édition :
  le bridge exécute ce que dit la map.

#### Changements bridge (Rust, `webapp/backend/src/`)

1. **`GET /api/midi/params` renvoie des objets** au lieu de chaînes :
   `[{name, processor, parameter}]`, où `name` est le nom ParamId en minuscules (la cible de
   `midi-map.json`) et `processor`/`parameter` sont les noms par lesquels la web UI adresse ce paramètre
   (`graph_model` les connaît déjà via `engine_id_to_param`). `processor`/`parameter` valent `null` pour
   un ParamId sans contrôle dans le graphe. `fetchParams` dans `lib/midiApi.ts` est mis à jour dans le
   même changement : c'est son seul appelant. La page de login n'utilise cette route que comme sonde
   d'authentification (statut seul), elle n'est pas concernée.
2. **`MappingEngine::resolve` renvoie toutes les correspondances**, pas la première : `handle_event`
   envoie une valeur par binding correspondant. Aujourd'hui, plusieurs sources vers une cible
   fonctionnent déjà, mais une source vers plusieurs cibles s'arrête au premier binding.

#### Raccordement des contrôles

Un hook `useMidiLearnTarget(processorName, parameterName)` lit un petit store (`stores/midiLearnStore.ts` :
mode actif, sélection, map, table nom→cible) et renvoie `{active, selected, badge, select}`. Il est
branché dans les wrappers de contrôle, pas dans les modules :
`ParameterKnob`/`KnobBase`, `ParameterToggleSwitch`, `ParameterSlider`, `ParameterArcadeButton`.
`ParameterArcadeButton` n'utilise pas `useParameterControl` (il appelle `setParam` directement) : il faut
donc le brancher à part.

Un contrôle dont le paramètre n'a pas de cible MIDI (lookup `null`) n'a pas d'overlay. Les ParamIds
sans contrôle à l'écran restent mappables depuis l'onglet MIDI, avec le `<select>` actuel.

#### Onglet MIDI après l'étape 2

- Liste complète des bindings : source (device, type, canal, numéro) → cible **lisible**
  (« Siren · Volume » via la table), avec range, mode et suppression.
- L'option « Allow several mappings per control ».
- L'ajout manuel par `<select>` est conservé pour les paramètres sans contrôle visible.

## Questions ouvertes

1. **Desktop host** : l'ingest MIDI n'existe pas hors ALSA. Il faut soit exposer un drapeau (par exemple
   `ingest: bool` dans `GET /api/midi/learn`) pour masquer le bouton MIDI, soit le laisser actif avec un
   message. Proposition : le drapeau.
2. **Notes** : les pads du sampler et les boutons arcade (Siren Trigger/Hold) reçoivent des notes. Faut-il
   un mode « momentary / toggle » par binding de note ? C'est hors du format actuel, donc on le reporte
   sauf demande.
3. **Sélection multiple** (shift-clic pour mapper un potard sur plusieurs contrôles d'un coup avec
   `allowMulti`) : on la reporte, elle n'est pas nécessaire pour la v1.

## Tests

- **UI** : tests unitaires de `applyLearn` (déplacement Ableton, ajout multi, binding identique non
  dupliqué, source sur un autre device distincte).
- **Bridge** : un test `resolve` avec une source vers deux cibles (les deux reçoivent une valeur), et le
  test existant `names_table_is_lowercased_and_complete` étendu à la nouvelle forme de `/api/midi/params`
  (chaque ParamId avec un contrôle a un couple processor/parameter qui existe dans le graphe).
- **Manuel, sur le Bela avec un vrai contrôleur** : mapper, déplacer, many-to-many, sortir du mode
  (le MIDI pilote à nouveau l'audio), mobile.
