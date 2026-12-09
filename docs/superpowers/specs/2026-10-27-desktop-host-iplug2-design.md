# Host desktop sur iPlug2 (remplace le host JUCE) — design

**Date** : 2026-10-27
**Statut** : ✅ **DÉCIDÉ le 2026-10-27 (Leo)** : le host desktop d'OpenPreamp est réécrit sur **iPlug2**, **avant la
v1**, **sans Linux en v1**. Supersède la décision L3 (JUCE Personal/Indie) de
`2026-10-25-licensing-shield-cla-decision.md`, et re-périmètre la story 7.7 (packaging). Story : `7-10` dans
`sprint-status.yaml`.

## Pourquoi

1. **Licence.** JUCE est AGPLv3 *ou* EULA commercial. En AGPL il contamine tout ce qui est compilé dans l'exécutable,
   c'est-à-dire le moteur entier (`InputCore.h`, `dsp/`, dont la siren), ce qui vide PolyForm Shield de son sens sur
   la partie qui compte. En commercial, c'est un EULA tiers, un splash screen, et un seuil de chiffre d'affaires
   **de l'entité** (Siren-1 + préamplis vendus comptent). iPlug2 est en licence zlib : aucune contamination, aucun
   EULA, aucun seuil. Shield s'applique proprement partout.
2. **Siren-1 en prod est déjà sur iPlug2** (`~/dpx-njd`) : fork patché (6 patches), CMake, CI `build-macos.yml`
   (`.pkg` notarisé) + `build-windows.yml` (`setup.exe`) + `publish-downloads.yml`, scripts `macos-pkg`,
   `ios-testflight`. **Tout ce qui restait à faire sur 7.7 (CI 3 OS, signature, notarisation, icônes, installeurs)
   est déjà résolu là, pour iPlug2.** Finir 7.7 sur JUCE reviendrait à le payer deux fois.
3. **Un seul framework** entre Siren-1 et OpenPreamp : une expertise, un fork, une chaîne de livraison.
4. Le moteur ne bouge pas : les deux hosts passent par `native-preamp/host/AudioCallbackContract.h`
   (`nxhost::processEngineBlock`). C'est exactement le cas d'usage pour lequel ce seam a été construit (7.1).

## Ce qui ne bouge pas (contrat)

- **Zéro changement dans `native-preamp/`**, `render.cpp` compris. Le host iPlug2 consomme le même jeu de sources
  non-Bela que le host JUCE et les tests : `InputCore.h` header-only + `dsp/freeverb/*.cpp` +
  `dsp/sampletower/AudioFile.cpp`, via `AudioCallbackContract.h`, `Patchbay.h`, `ChannelMap.h`,
  `RoutingDeclaration.h`, `RoutingService.h`, `DesktopHostProcess.h`, `ControlServer.h`.
- **Le bridge Rust, le SPA, le protocole sushi_rpc, `/api/capabilities`, `/ws/meters`, le shm meters** : inchangés.
  Le bridge reste un processus enfant supervisé, lancé avec les mêmes variables d'environnement
  (`STATIC_DIR`, `SAMPLETOWER_DIR`, `NATIVE_CTRL_ADDR`, `NEXUS_METERS_NAME`, `NEXUS_SYSTEM_LOOPBACK`,
  `NEXUS_CONFIG_DIR`, `BRIDGE_LISTEN`).
- **Le contrat de bundle** (7.7) : `nexus-bridge[.exe]` + `dist/` à côté de l'exécutable sur Windows, dans
  `Contents/Resources` sur macOS. Rien d'installé système, rien lu depuis `PATH`.
- **Les règles de sécurité 7.5** : démarrage sur `127.0.0.1`, ouverture au réseau = clic délibéré qui PROPOSE un mot
  de passe, texte « pas de TLS », `auth.json` dans `NEXUS_CONFIG_DIR`.
- **Fréquences 44.1 / 48 kHz seulement**, snap vers la plus proche (96 kHz toujours différé).
- **Le code plateforme de capture 7.8** (`SystemAudioCapture_mac.mm` : Core Audio process taps ;
  `SystemAudioCapture_win.cpp` : WASAPI process loopback, propre processus exclu ; garde anti-rebouclage) est
  conservé tel quel, à quelques `juce::String`/`Logger` près.
- **Les tests de cycle de vie de `BridgeSupervisorTest.cpp` + `FakeBridge.cpp` + `BridgeOrphanHost.cpp`** sont le
  **cahier des charges** du nouveau superviseur : même scénarios, mêmes assertions, réécrits sans JUCE.

## Décisions

| # | Décision | Pourquoi |
|---|---|---|
| **H1** | **Framework = iPlug2, cible `APP` seule** (pas de VST3/AU d'OpenPreamp). iPlug2 vendu en submodule, **le même fork patché que dpx-njd** si les patches sont nécessaires, sinon upstream épinglé. | Un seul fork à maintenir. OpenPreamp est une application, pas un plugin. |
| **H2** | **Pas de Linux en v1.** `IPlugAPP_host.cpp` n'a aucune branche `OS_LINUX` ; dpx-njd ne livre pas de Linux. La leg `ubuntu-latest` sort de `desktop.yml`. | Décision explicite de Leo (2026-10-27). Les opérateurs visés sont sur Windows/macOS ; la machine Linux du projet est la Bela. Linux desktop = story future, si iPlug2 ou un backend RtAudio/ALSA le permet. |
| **H3** | ~~**Audio = RtAudio via `IPlugAPPHost`** … le dialogue `IPlugAPP_dialog` remplace `AudioDeviceSelectorComponent`.~~ **AMENDÉE 2026-10-27 : audio = RtAudio ouvert par OpenPreamp lui-même** (tous les canaux, WASAPI/ASIO/DS + Core Audio), sélecteur en IGraphics, `IPlugAPPHost` neutralisé par patch. | `IPlugAPPHost` est lié à `PLUG_CHANNEL_IO` et inutilisable tel quel (voir Risques). RtAudio reste dans l'arbre iPlug2, pas de dépendance en plus. |
| **H4** | **UI launcher en IGraphics (NanoVG)** : liste des URLs joignables + bouton « ouvrir dans le navigateur », bascule réseau, bouton mot de passe, phrase « pas de TLS », caveat desktop-vs-appliance, avertissement de rebouclage 7.8. Dialogues natifs (mot de passe, confirmations) via SWELL / API OS. **Toujours un launcher, jamais une surface de contrôle** (invariant Epic 7 : « pas de seconde UI »). | Même périmètre fonctionnel que `MainComponent` aujourd'hui, pas un pixel de plus. |
| **H5** | **Utilitaires** : `WDL_String` / `std::string`, `std::filesystem`, JSON header déjà dans l'arbre (`dsp/sampletower/json.hpp`), `WDL_Resampler` à la place de `juce::LagrangeInterpolator` (resampler 7.8), un petit `Settings` (fichier INI/JSON) à la place de `PropertiesFile`. | Pas de dépendance nouvelle. |
| **H6** | **Superviseur** : réécriture de `BridgeSupervisor` sans JUCE — spawn (Job Object `KILL_ON_JOB_CLOSE` sur Windows ; `setpgid` + `PR_SET_PDEATHSIG`-équivalent macOS, i.e. `kqueue`/`EVFILT_PROC` ou pgroup kill), sockets BSD/Winsock (déjà le modèle de `ControlServer.h`), health poll `/api/health` 500 ms, respawn après 3 non-200, garde anti-boucle de crash, `pickFreePort`, `reachableUrls` par énumération des interfaces (`getifaddrs` / `GetAdaptersAddresses`). | C'est la partie la plus fiabilisée (3 reviews adversariales 7.4/7.5) ; les tests existants la gardent. |
| **H7** | **Packaging = la chaîne dpx-njd** : `build-macos.yml` (`.pkg` signé + notarisé, universal), `build-windows.yml` (Inno Setup `setup.exe`), `publish-downloads.yml` ; adaptés pour embarquer `nexus-bridge` + `dist/` selon le contrat de bundle. **Supersède le squelette `desktop.yml`** (archives portables, jamais passé l'étape submodule). Le blocage du sous-module privé `nexus-web-ui` reste à lever (PAT/deploy key/public) — il est indépendant du framework. | Réutiliser ce qui marche en prod plutôt que finir un squelette jamais exécuté. |
| **H8** | **Identité** : `PRODUCT_NAME "OpenPreamp"` (le suffixe « (Desktop) » tombe, D3 du rebrand), `BUNDLE_ID dev.openpreamp.desktop`, `NSAudioCaptureUsageDescription` + `NSMicrophoneUsageDescription` dans l'Info.plist (7.8), icônes à produire. | Reprend les décisions déjà prises. |

## Périmètre de la story 7-10 (ordre suggéré)

1. **Squelette** : `desktop/` repart de zéro sur iPlug2 (`iplug_add_plugin` cible APP), compile le moteur depuis le
   jeu de sources non-Bela, son stéréo fixe (entrées 1/2 → Input A, master → sorties 1/2), 44.1/48 snap, build
   macOS + Windows. C'est 7.1 refait. Vérification : `native_desktop_render_test` passe toujours (il est
   indépendant du host), plus une écoute.
2. **Patchbay + routing** (7.3/7.6 côté host) : `loadChannelMap` / `saveChannelMap` (écriture temp + rename),
   `publishRoutingDevice` à partir des `RtAudio::DeviceInfo`, `patchbay.json` au même emplacement.
3. **Superviseur + ControlServer in-process** (7.4) : H6, tests de cycle de vie portés.
4. **Launcher + sécurité** (7.5) : H4, `postPassword`, `bridgeAuthRequired`, restart hors thread UI.
5. **Capture système** (7.8) : code plateforme repris, resampler WDL, garde anti-rebouclage, `captureTargetName`.
6. **Packaging** (7.7 re-périmétrée) : H7 + H8, vérification depuis l'installeur sur une machine propre
   (le protocole 7.7 de 2026-07-29 : bridge embarqué lancé, `127.0.0.1` seul, `/api/health`, meters, UI verte,
   aucun orphelin après quit).
7. **Retrait de JUCE** : submodule `desktop/JUCE` supprimé, `.gitmodules` et `desktop/README.md` réécrits,
   `JUCE_APPLICATION_NAME_STRING` et tout `juce::` disparus de l'arbre. Le README perd la justification
   « AGPL à cause de JUCE ».

**Hors périmètre** : Linux (H2), VST3/AU/CLAP d'OpenPreamp, 96 kHz, toute évolution fonctionnelle du launcher,
toute modification du moteur ou du bridge. Si une étape en réclame une, c'est une story à part.

## Risques connus

- **Fonctions audio d'iPlug2 pensées pour un plugin** — **VÉRIFIÉ le 2026-10-27 (create-story), le risque est
  avéré** : `IPlugAPPHost::InitAudio` ouvre `nChannels = PLUG_CHANNEL_IO` (`firstChannel = 0`, « TODO: flexible
  channel count »), re-découpe en blocs fixes `APP_SIGNAL_VECTOR_SIZE`, applique `APP_MULT` + fade-in, initialise
  toujours le MIDI, ses combos L/R sont cosmétiques, et Windows ne compile que DS + ASIO (pas de WASAPI).
  **H3 est donc amendée** : OpenPreamp ouvre son propre flux RtAudio (tous les canaux de la carte, jusqu'à
  `kMaxDevCh`, float32 non entrelacé, WASAPI + ASIO + DS) et son propre sélecteur en IGraphics ; un patch
  `0007-app-audio-externe` désactive l'init audio/MIDI de l'APP (`OPENPREAMP_EXTERNAL_AUDIO`). Ce que iPlug2
  apporte : la coquille d'app, IGraphics, SWELL, la plomberie macOS/Windows et la chaîne de packaging. Voir
  story 7-10 Task 0 / D1.
- **Thread audio** : le callback RtAudio doit respecter les mêmes règles RT que `getNextAudioBlock` (pas
  d'allocation, pas de lock ; `DesktopHostProcess.h` encapsule déjà la boucle interne, à réutiliser tel quel).
- **Dialogues natifs sur Windows** via SWELL : le dialogue mot de passe (saisie masquée, politique
  `PasswordPolicy.h`) est à refaire en ressource `.rc` ou en IGraphics. `PasswordPolicy.h` est pur C++, il reste.
- **Rebouclage 7.8 sur macOS** : le process tap et TCC se comportent différemment pour une app non signée ; la
  chaîne dpx-njd signe et notarise, ce qui lève ce point par construction, mais à **vérifier** sur le `.pkg` produit.

## Ce que ça fait aux stories existantes

- `7-7-packaging-and-distribution` : **absorbée** par l'étape 6 de 7-10. Ses vérifications de 2026-07-29 (contrat
  de bundle, protocole de test depuis le zip) restent valables comme protocole ; son `desktop.yml` est remplacé.
- `7-1`, `7-3`, `7-4`, `7-5`, `7-6`, `7-8` : **done, inchangées** comme décisions. Leur code côté `desktop/` est
  réécrit, leurs tests côté `native-preamp/` et `tools/regression/` ne bougent pas.
- `7-9` (sélection des I/O Bela) : indépendante.
- Licensing L3 : remplacée par cette spec. Le texte du README sur JUCE part.
