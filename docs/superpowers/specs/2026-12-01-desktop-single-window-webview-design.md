# Desktop : une seule fenêtre, la web app dans une WebView — design

**Date** : 2026-12-01
**Statut** : 📝 **SPEC — à valider (Leo)**. Décisions de cadrage prises le 2026-12-01 (Leo) : **une seule fenêtre**,
**fermer = quitter l'app, avec confirmation**, **cacher = minimiser** (comme Ableton). Story proposée : `7-11` dans
`sprint-status.yaml`. S'appuie sur `2026-10-27-desktop-host-iplug2-design.md` (story 7-10).

**Avancement (2026-12-01)** — derrière `-DOPENPREAMP_UI=WEBVIEW`, IGraphics reste le défaut :
- Étape 1 (spike) : faite. macOS OK ; CI Windows verte (run 46616772185), pas encore lancé sur un PC.
- Étape 2 : page de démarrage / erreur, verrouillage de navigation, géométrie mémorisée (`settings.json` › `window`,
  sauvée quand on quitte, restaurée seulement si elle tombe sur un écran branché ; Windows garde aussi « maximisée »)
  faits. Vérifié sur macOS : 882 × 652 retrouvé au lancement suivant, la web app suit.
- **Audio ouvert APRÈS la fenêtre** (ajout du 2026-12-01) : `openAudio` tourne sur un thread, la page de démarrage
  attend le device (« Starting the audio engine… », puis au bout de 3 s une phrase qui pointe la boîte d'autorisation
  macOS). Cause : tant que la boîte TCC « enregistrer l'audio du système » n'a pas de réponse, Core Audio retente
  toutes les 30 s (`MACH_SEND_TIMED_OUT`) et l'app restait SANS fenêtre (vu : 90 s). Vérifié : fenêtre visible en
  ~1 s, le SPA se charge à la fin de l'ouverture.
- Étape 3 (cycle de vie) : patch 0008 réécrit (`0008-app-confirm-on-close`, hooks dans `src/AppHooks.cpp`),
  confirmation `NSAlert` / `TaskDialog` + « Don't ask again » (`confirmQuit`), pas de tray en WebView, Dock reopen,
  deuxième lancement Windows qui restaure, `WM_ENDSESSION` qui arrête moteur + bridge, logout macOS sans question.
  Vérifié sur macOS : croix → Cancel garde tout ; Quit du menu → Cancel puis re-Quit redemande ; Quit → moteur et
  bridge arrêtés, port libéré. Non vérifié : minimiser / Dock, Windows entier, logout réel. CI Windows verte dans les
  deux modes (2026-12-01, runs 46730622271 / 46730630097).
- Étapes 4-5 (2026-12-02) : pont `src/HostBridgeProtocol.h` (v1, `host_bridge_test`) ↔ `src/lib/desktopHost.ts` du
  SPA. **Écart à D5** : pas d'objet `window.openpreampHost` injecté au chargement (course avec le montage du SPA) ;
  le SPA reconnaît la fenêtre à `IPlugSendMsg`, qu'iPlug2 injecte en début de document, et envoie `hello`. Un
  `audio.set` venu du SPA ouvre le device sous la web app (la page de démarrage n'apparaît qu'avant le premier
  chargement). `quit` passe par `platform::requestClose` (le chemin du bouton fermer, confirmation comprise).
  **Écart à D4** : pas de section « Desktop » (Leo : peu intuitif, doublon avec le routage) ; les réglages sont rangés
  par fonction dans Settings : *Audio* (carte son + Inputs & Outputs, déplacé de la modale du Main module), *Access*
  (réseau + mot de passe), *Display › Window* (« Ask before quitting »), *About*. Ce rangement dépend de la modale
  Settings à onglets, pas encore commitée : seuls les composants (`DesktopSettings.tsx`) et le bandeau « audio not
  running » le sont. `SecurityPanel` pose déjà le premier mot de passe depuis le loopback : rien à étendre.
  Police Dubplex : bbox corrigée (WebKit coupait la dernière lettre des titres), voir `src/assets/fonts/README.md`.
- Étape 6 (2026-12-03) : le launcher IGraphics est supprimé. Plus d'option `OPENPREAMP_UI` (CMake, CI Windows) ;
  `OPENPREAMP_WEBVIEW` reste défini, car le patch 0009 en dépend. Supprimés : `TrayIcon*`, `UiControls.h`,
  `RobotoFont.h` (et son crédit NOTICE), `PasswordPolicy.h` (+ son test), le flux mot de passe natif,
  `trayHintShown` et le vumètre de sortie (`EngineHost::takeOutputPeaks`, une passe audio-thread lue par personne).
  `DubplexFont.h` reste : le mot-symbole de la page de démarrage. Build macOS + `host_bridge_test` OK.
- Étape 7 (2026-12-03) : le SDK était déjà là (iPlug2 `WebView.cmake` : NuGet `Microsoft.Web.WebView2` 1.0.2903.40
  épinglé, `WebView2LoaderStatic.lib`, + WIL). Ajouté : la CI télécharge le bootstrapper Evergreen (fwlink 2124703),
  refuse s'il n'est pas signé Microsoft, l'installeur Inno l'embarque et ne le lance (`/silent /install`) que si
  la clé `pv` du runtime manque (HKLM 32 bits ou HKCU). Au lancement, `platform::ensureWebViewRuntime()`
  (`GetAvailableCoreWebView2BrowserVersionString`) : absent → boîte avec lien de téléchargement, puis sortie avant
  tout thread. Le NOTICE livré = `desktop/NOTICE` + les textes de licence du SDK (BSD 3) et de WIL (MIT) copiés
  depuis `build/_deps` par la CI. NanoVG / NanoSVG / stb retirés du NOTICE (plus dans le binaire depuis l'étape 6),
  fichiers des patches 0008/0009 ajoutés. CI Windows verte au 3e essai (run 47108561475 : `objbase.h` avant
  `WebView2.h`, puis des `\n` mal échappés) ; bootstrapper téléchargé 1,8 Mo, signé Microsoft.
- Étape 8 (2026-12-03) : docs. `desktop/README.md` (« What it is » réécrit, réglages desktop, fermer = quitter,
  WebView2), `README.md`, section Desktop de `CLAUDE.md`, et les tests manuels ci-dessus dans
  `docs/RELEASE-CHECKLIST.md` (section B). Restent : ces tests manuels, la couleur de fond de la fenêtre (flash gris
  au chargement), la saisie dans les champs texte sous Windows.

## Pourquoi

Retours utilisateurs : le bouton « Open the web app » du launcher ouvre le **navigateur par défaut**. Deux objets
qui vivent chacun leur vie :

1. **Quitter le launcher arrête le moteur, mais pas l'onglet.** L'onglet reste ouvert sur une page morte (ou se
   reconnecte à rien), et on ne comprend pas si l'app tourne ou non.
2. **Fermer la fenêtre du launcher ne l'arrête pas** (elle se cache dans la barre de menus / la zone de notification,
   patch iPlug2 0008). Pour l'utilisateur, il reste un onglet sans fenêtre, ou une fenêtre sans onglet.
3. Effets de bord du navigateur : cache HTML (cf. le correctif `Cache-Control: no-cache` du 2026-11-30), onglets en
   double, extensions, raccourcis qui font autre chose (Cmd+Shift+R dans Safari).

Le principe retenu : **sur le PC qui fait tourner le moteur, la web app vit dans la fenêtre de l'app.** Une
fenêtre, un processus, un cycle de vie. L'accès depuis **un autre appareil du réseau** reste un navigateur, comme
aujourd'hui (story 7.5).

## Ce qui ne bouge pas (contrat)

- **Le moteur, le bridge, le SPA servi par le bridge, le protocole, `/ws/meters`** : inchangés. La WebView charge
  `http://127.0.0.1:<port>/`, exactement ce qu'ouvre le navigateur aujourd'hui. **Le SPA reste un site web
  ordinaire** : il marche à l'identique dans un navigateur distant, rien ne doit dépendre de la WebView pour
  fonctionner (seulement s'y enrichir).
- **Le bridge reste un processus enfant supervisé** (`BridgeSupervisor`), mêmes variables d'environnement.
- **Les règles de sécurité 7.5** : démarrage sur `127.0.0.1`, ouverture au réseau = geste délibéré qui propose un mot
  de passe, pas de TLS (dit tel quel), `auth.json` dans `NEXUS_CONFIG_DIR`. Le loopback reste « présence physique ».
- **macOS + Windows seulement**, pas de Linux en v1 (inchangé).
- `native-preamp/` : **zéro changement.**

## Décisions

### D1 — Une seule fenêtre : la WebView EST la fenêtre principale

La fenêtre IGraphics du launcher disparaît. La fenêtre de l'app iPlug2 (APP host) affiche une **WebView native**
plein cadre : **WKWebView** sur macOS, **WebView2** sur Windows. C'est le chemin officiel d'iPlug2 pour une UI web
(`WEBVIEW_EDITOR_DELEGATE`, exemple `iplug2/Examples/IPlugWebUI`), déjà présent dans le sous-module vendu
(`IPlug/Extras/WebView/`) : pas de nouvelle bibliothèque côté macOS.

- **On retire IGraphics du build desktop** (`NO_IGRAPHICS`). Bénéfice de bord : la contrainte Windows « header moteur
  AVANT `RtAudio.h` à cause de NOGDI vs IGraphics » perd sa moitié IGraphics (à revérifier, pas à supposer).
- **Fenêtre redimensionnable** (`PLUG_HOST_RESIZE 1`), taille par défaut ~1280 × 800, minimum ~360 × 600 (le SPA est
  responsive de 360 à 1536 px depuis le 2026-11-30). Taille, position et état maximisé **mémorisés** dans
  `settings.json`.
- Le contenu du launcher actuel est **redistribué** (D4), pas reproduit en natif.

### D2 — Fermer = quitter, avec confirmation. Cacher = minimiser

- **Fermer la fenêtre** (bouton rouge / croix, Cmd+W, Alt+F4), **Cmd+Q**, menu « Quit » : une **boîte de confirmation
  native** (`NSAlert` / `TaskDialog`) : *« Quit OpenPreamp? Audio stops and the web app closes on every device. »*
  Boutons **Quit** (défaut) / **Cancel**, case **« Don't ask again »** (persistée dans `settings.json`,
  `confirmQuit`, réactivable depuis les réglages desktop de la web app, D4).
- **Pas de confirmation** quand l'arrêt vient du système (extinction / déconnexion de la session macOS, `WM_ENDSESSION`
  sous Windows) : on quitte proprement, sans bloquer l'OS.
- **Cacher = minimiser** dans le Dock / la barre des tâches, comme Ableton. Rien d'autre : **plus d'icône de barre de
  menus / zone de notification.** `TrayIcon*` est supprimé, le patch iPlug2 **0008 est réécrit** : `WM_CLOSE` (et
  `windowShouldClose:`) demande la confirmation et, si oui, laisse la destruction normale se faire ; s'il y a un
  « Cancel », la fenêtre reste. `trayHintShown` est retiré des settings (lu et ignoré s'il est présent).
- **Deuxième lancement** : ramène la fenêtre existante au premier plan, **la dé-minimise** si besoin (la partie
  « single instance » du patch 0008 est gardée, la partie « show hidden » devient « restore minimized »).
- **macOS, clic sur l'icône du Dock** : dé-minimise la fenêtre (`applicationShouldHandleReopen`).
- **Règle invariante** : tant que le processus tourne, il a **une fenêtre** (éventuellement minimisée). Jamais de
  moteur sans fenêtre, jamais de fenêtre sans moteur.

### D3 — Ce que la WebView charge, et ce qu'elle refuse

- **Démarrage** : avant que le bridge réponde, la WebView affiche une **page locale embarquée** (`LoadHTML`, une
  chaîne dans le binaire, aucun fichier) : wordmark, « Starting the audio engine… ». Dès que `BridgeSupervisor`
  annonce l'URL, `LoadURL("http://127.0.0.1:<port>/")`.
- **Erreurs de démarrage** (bridge introuvable, port impossible, bridge qui meurt en boucle) : la même page locale
  affiche l'erreur et un bouton **Retry**, plus le chemin du log. C'est le seul « écran natif » restant, et il est en
  HTML.
- **Le bridge redémarre** (changement d'exposition réseau, D4) : si le port change, la WebView recharge la nouvelle
  URL ; sinon le SPA se reconnecte seul (à vérifier : sinon, `ReloadPageContent()` après le redémarrage).
- **Navigation verrouillée** (`OnCanNavigateToURL`) : seule l'origine `http://127.0.0.1:<port>` est chargée dans la
  fenêtre. Tout autre lien (doc, GitHub, mailto) part dans le **navigateur système** (`platform::openUrl`, déjà là).
- **Téléchargements** : le SPA n'en fait pas aujourd'hui. Refusés par défaut (`OnCanDownloadMIMEType` → false) ; à
  ouvrir le jour où un export de preset existe.
- **Upload de fichier** (`SamplerUI.tsx`, seul usage relevé) : sélecteur natif via le UIDelegate WKWebView /
  WebView2, à tester explicitement.
- **Pas de Web MIDI, pas de micro, pas de caméra** requis (vérifié 2026-12-01 : le MIDI passe par le bridge). Les
  demandes de permission web sont refusées.
- **Raccourcis** : Cmd/Ctrl+R recharge la page, Cmd/Ctrl+Option/Shift+I ouvre l'inspecteur **en build Debug
  seulement** (`enableDevTools`), zoom Cmd/Ctrl +/−/0. Menu contextuel « Reload » / « Inspect » en Debug, désactivé en
  Release.
- **Stockage** : la WebView a son propre `localStorage`, séparé de celui du navigateur (dossier de données dans le
  conteneur de l'app : `WKWebsiteDataStore` par défaut sur macOS, `userDataFolder` WebView2 sous
  `%LOCALAPPDATA%\OpenPreamp\WebView2` sur Windows, **jamais** à côté de l'exe). Les réglages d'affichage repartent de
  zéro une fois : accepté.

### D4 — Où va le contenu de l'ancien launcher

Le launcher avait : bouton « Open the web app » + URLs, sélection audio (driver, fréquence, buffer, entrées,
sorties), un vumètre de sortie, une ligne d'état audio, l'interrupteur réseau, « Set a password… ».

| Élément | Devient |
|---|---|
| « Open the web app » | disparaît : la fenêtre EST la web app |
| URLs du réseau + « Copy link » | **réglages desktop** de la web app, section *Network* |
| Driver / fréquence / buffer / entrées / sorties | **réglages desktop**, section *Audio device* |
| Ligne d'état audio (device effectif, underruns, erreur) | *Audio device* + un **bandeau** dans la web app quand l'audio ne tourne pas |
| Vumètre de sortie | supprimé : la web app a les VU Master/Booth |
| Interrupteur « Allow access from my network » + texte d'aide | **réglages desktop**, section *Network*, même texte |
| « Set a password… » | le panneau sécurité existant du SPA (`SecurityPanel.tsx`) ; à vérifier qu'il sait poser le PREMIER mot de passe depuis le loopback, sinon l'étendre |
| Boîte About (mise en garde desktop vs appliance, 7.1 AC9) | réglages desktop, section *About*, + menu app macOS « About OpenPreamp » natif |
| `confirmQuit` (D2) | réglages desktop, case « Ask before quitting » |

Les **réglages desktop** sont une nouvelle section des réglages du SPA (à côté de *Faceplate*, *MIDI*…), **visible
uniquement dans la WebView de l'app** (D5). Un navigateur distant ne la voit jamais : il ne doit pas pouvoir changer
la carte son ni ouvrir le PC au réseau.

### D5 — Canal SPA ↔ host : le pont de messages de la WebView, pas le bridge

Les réglages desktop touchent des objets **du processus host** (`EngineHost`, `BridgeSupervisor`, `Settings`), pas du
bridge. On utilise le canal natif de la WebView : `window.webkit.messageHandlers` (WKWebView) /
`window.chrome.webview.postMessage` (WebView2), que iPlug2 expose déjà (`OnMessageFromWebView(json)` côté C++,
`EvaluateJavaScript` dans l'autre sens).

- **Pourquoi pas une route HTTP du bridge** : elle serait joignable depuis le réseau dès que l'exposition est ouverte.
  Le pont WebView n'existe, par construction, **que dans la fenêtre locale**. C'est la meilleure frontière de sécurité
  disponible, et elle ne coûte rien.
- **Détection** : le host injecte au chargement (`OnWebContentLoaded`) un objet `window.openpreampHost = {version: 1}`.
  Le SPA teste sa présence (un hook `useDesktopHost()`), affiche la section ou non. Aucune autre branche du SPA n'en
  dépend.
- **Messages SPA → host** (JSON, champ `op`) : `audio.list` (APIs + devices), `audio.set` (un `AudioChoice`),
  `network.set` (bool), `settings.set` (`confirmQuit`), `openExternal` (URL vers le navigateur système, filtrée
  http/https), `quit` (passe par la confirmation).
- **Messages host → SPA** : un événement DOM `openpreamp-host` avec l'état complet (même contenu que l'ancienne ligne
  d'état + `refreshStatus()`), poussé à chaque changement et au plus ~2 Hz ; réponse à `audio.list`.
- **Garde** : `OnMessageFromWebView` ignore tout message si l'URL courante n'est pas l'origine loopback attendue
  (défense contre une page tierce, même si D3 verrouille déjà la navigation).
- **Contrat versionné** : un en-tête `desktop/src/HostBridgeProtocol.h` + son miroir TS `src/lib/desktopHost.ts`,
  `version` incrémentée à tout changement (même règle que `SurfaceProtocol.h`).

### D6 — Windows : WebView2

- **Runtime** : préinstallé sur Windows 11 et Windows 10 à jour (Evergreen). L'installeur Inno embarque le
  **bootstrapper Evergreen** (~2 Mo) et ne l'exécute que si le runtime manque. Pas de runtime « fixed version » (trop
  gros).
- **SDK** : `Microsoft.Web.WebView2` (NuGet, en-têtes + `WebView2LoaderStatic.lib`), lié **statiquement** : pas de
  DLL de loader à livrer. **Licence à vérifier avant d'ajouter** (BSD-style Microsoft, attendue compatible
  PolyForm Shield) et à lister dans `NOTICE` et `desktop/NOTICE`.
- **Si le runtime est absent et le bootstrapper a échoué** : boîte native qui le dit, avec le lien de téléchargement
  Microsoft ; l'app ne démarre pas sans fenêtre (règle D2).
- CI `desktop-windows.yml` : restaure le paquet NuGet (version épinglée) ; `desktop-macos.yml` : rien de neuf.

## Périmètre de la story 7-11 (ordre suggéré)

1. **Spike** (½ journée) : `IPlugWebUI` compilé dans notre CMake desktop, avec `NO_IGRAPHICS`, sur macOS puis CI
   Windows. Sortie : la fenêtre charge `http://127.0.0.1:8088/` et un `postMessage` aller-retour marche. Si ça bloque
   côté iPlug2 → repli : notre propre fenêtre native (NSWindow + WKWebView / Win32 + WebView2) dans `Platform_*`, la
   fenêtre APP d'iPlug2 restant invisible. Décision à prendre à la fin du spike, pas avant.
2. Fenêtre : WebView plein cadre, page de démarrage / erreur locale, verrouillage de navigation, géométrie mémorisée.
3. Cycle de vie : réécriture du patch 0008 (confirmation au lieu de cacher), suppression de `TrayIcon*`, Dock /
   deuxième lancement qui restaurent, arrêt système sans confirmation.
4. Pont `HostBridgeProtocol.h` + `useDesktopHost()` ; état poussé ; `audio.list` / `audio.set`.
5. SPA : section *Desktop* des réglages (Audio device, Network, About, Ask before quitting) + bandeau « audio not
   running » ; vérification / extension de `SecurityPanel` pour le premier mot de passe.
6. Suppression du code IGraphics du launcher (`layout`, `UiControls.h`, polices embarquées si plus utilisées, la
   feuille de mot de passe native).
7. Windows : SDK WebView2, bootstrapper dans l'installeur Inno, `NOTICE`.
8. Docs : `desktop/README.md` (« What it is » réécrit : plus de launcher, plus d'icône de barre de menus),
   `CLAUDE.md` (section Desktop host), `docs/RELEASE-CHECKLIST.md` (tests manuels ci-dessous).

## Tests

- **Automatiques** (ctest) : le parseur de messages du pont (JSON valide / invalide / `op` inconnu / origine
  refusée) ; la politique de navigation (loopback accepté, tout le reste → navigateur système) ; la persistance de
  `confirmQuit` et de la géométrie ; `bridge_supervisor_test` inchangé et vert.
- **SPA** (vitest) : `useDesktopHost()` absent → aucune section desktop ; présent → section rendue, messages envoyés.
- **Manuels, macOS ET Windows** (checklist) : premier lancement ; fermer → confirmation → Cancel garde tout ; fermer →
  Quit arrête moteur + bridge (plus rien sur le port) ; « Don't ask again » puis réactivation ; minimiser / restaurer
  par le Dock / la barre des tâches / un deuxième lancement ; changement de carte son depuis la WebView ; ouverture au
  réseau puis accès depuis un autre appareil (la section desktop n'y apparaît PAS) ; upload d'un sample ; lien externe
  qui part dans le navigateur ; extinction de l'OS avec l'app ouverte ; Windows sans runtime WebView2 (VM propre).

## Risques connus

- **iPlug2 + WebView en APP standalone** : l'exemple officiel vise surtout les plug-ins ; le host APP avec
  `WEBVIEW_EDITOR_DELEGATE` est moins rodé. C'est l'objet du spike, avec un repli défini.
- **WebView2 et les DPI multiples / redimensionnement** : `SetWebViewBounds` doit suivre `WM_DPICHANGED`. À tester sur
  un écran 150 %.
- **Audio et WebView dans le même processus** : la WebView a ses propres processus (WebContent / msedgewebview2), le
  thread audio n'est pas touché ; mais le rendu du SPA (VU à 60 Hz) consomme maintenant **dans l'arbre de processus de
  l'app**. À mesurer : underruns à 64 frames avec la fenêtre visible vs minimisée.
- **Throttling quand la fenêtre est minimisée** : WKWebView / WebView2 ralentissent les timers d'une page cachée. C'est
  voulu (moins de CPU), mais le SPA doit retrouver un état juste au retour (les meters se resynchronisent déjà).
- **Perte du « tout dans le navigateur » pour qui l'aimait** : l'URL loopback reste copiable depuis *Network*, rien
  n'empêche d'ouvrir aussi un navigateur sur le PC source. Ce n'est simplement plus le chemin par défaut.

## Ce que ça fait aux stories existantes

- **7.4** (bridge enfant + fenêtre launcher) : la fenêtre launcher est remplacée ; le bridge enfant ne change pas.
- **7.5** (auth + bind) : la règle ne change pas, son UI passe dans la section *Network* du SPA.
- **7-10** (iPlug2) : le patch 0008 est réécrit ; IGraphics sort du build desktop.
- **7.7** (packaging) : l'installeur Windows gagne le bootstrapper WebView2.
