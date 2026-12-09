# Licence : PolyForm Shield + CLA, pas AGPL (décision)

**Date** : 2026-10-25
**Statut** : ✅ **DÉCIDÉE le 2026-10-25 (Leo)**, à appliquer **avant** que le dépôt devienne public et avant
la première contribution externe. Remplace la décision **D2** de
`2026-07-29-openpreamp-rebrand-and-open-source-design.md` (AGPLv3 project-wide). Rien n'a jamais été publié
sous AGPL : le dépôt est privé, Leo est l'unique auteur de chaque ligne (vérifié : `git log` ne connaît qu'un
auteur), donc le changement est libre et sans trahison envers quiconque.

## Ce que Leo veut

> Les gens peuvent contribuer à OpenPreamp, ou le forker pour leurs besoins personnels. Mais personne ne doit
> pouvoir prendre tout ce que j'ai fait, y injecter son argent, et me doubler en faisant pousser ma graine plus
> vite que moi. Ma sueur, mon argent et mon sang restent dédiés à mon projet.

Et, à côté : continuer à **vendre le VST Dubplex Audio Siren-1** (propriétaire), dont le modèle de circuit
(`native-preamp/dsp/SirenEngine.hpp`, à remplacer par la version refaite from scratch) est aussi dans le moteur.

## Décision

| # | Décision | Pourquoi |
|---|---|---|
| **L1** | **Licence = PolyForm Shield 1.0.0, pour tout le dépôt** : moteur, bridge, SPA, desktop, `nexus-utils`, **et les fichiers hardware** (KiCad, Fusion, façade, BOM). | Shield autorise tout usage, y compris commercial, **sauf concurrencer le licencieur**. C'est mot pour mot le souhait. Perpétuel : une clause qui expire (FSL : 2 ans, BSL : 4 ans max) ne porte pas une interdiction formulée comme catégorique. Le hardware est inclus parce que c'est la partie la plus facile à copier avec de l'argent (JLCPCB en un clic) et que CERN-OHL / Creative Commons n'ont pas de clause de non-concurrence. |
| **L2** | **CLA obligatoire** (Contributor License Agreement, forme « licence large », pas cession de copyright), via l'app GitHub **CLA assistant**, texte repris d'Elastic ou Sentry. | Sans CLA, le code d'un contributeur ne peut pas entrer dans Siren-1 (propriétaire) ni suivre un futur changement de licence. Un DCO (`Signed-off-by`) ne donne aucun droit de relicencier et ne suffit pas. |
| **L3** | ~~**JUCE passe en licence Personal (ou Indie)**, plus le mode AGPL.~~ **SUPERSEDÉE le 2026-10-27 : le host desktop est réécrit sur iPlug2 (licence zlib), JUCE sort de l'arbre — voir `2026-10-27-desktop-host-iplug2-design.md`.** Raisonnement d'origine conservé ci-contre. | JUCE en mode AGPL impose l'AGPL à toute l'app desktop ; une app sous Shield y est incompatible. Personal est gratuite sous 50 k$ de revenus (splash screen) ; Indie au-delà. Le moteur Bela ne lie pas JUCE ; le VST est en DPF (ISC). |
| **L4** | **Le mot « open source » disparaît** de tout ce qui est public : README, specs, stories, descriptions GitHub. On dit **« source-available »** (ou « fair-code »). | Le terme open source est défini (OSI) et exclut la discrimination par usage. L'employer avec Shield serait faux, et c'est la seule vraie façon de rater ce virage en réputation. Se lancer source-available **dès le départ** est anodin ; c'est le *changement* après coup qui fait les OpenTofu. |
| **L5** | **Dual licensing de la siren** : le même code sous Shield dans OpenPreamp et sous licence propriétaire dans Siren-1. | Possible parce que Leo détient 100 % du copyright (retro-engineering de **sa propre NJD, multimètre en main** ; le schéma ZEN Instruments / Zack Nelson a été abandonné, et les crédits ZEN encore dans l'arbre sont du vieux DSP qui part avec lui). L2 maintient cette propriété dans le temps. |

## Ce que ça coûte, assumé

- Une partie des contributeurs refuse par principe le source-available ou un CLA. Pari assumé : les
  contributeurs visés sont des gens de sound system qui veulent une machine et un bug corrigé.
- Pas de paquets dans les distributions Linux. Sans objet pour un appliance et une app bundle.
- Faire respecter la clause revient à Leo. Elle vise des acteurs avec de l'argent, qui sont justement ceux
  qui font lire les licences à un avocat avant d'investir.

## Exécution (à faire, dans cet ordre, avant de rendre le dépôt public)

**État au 2026-10-29** : étapes 1, 2, 3 (textes), 4, 5, 6 **faites** (`LICENSE` = texte officiel Shield 1.0.0 +
préambule avec `Required Notice:` et `Licensor Line of Business:` ; `NOTICE` racine ; en-têtes SPDX sur les
sources first-party ; `CLA.md` + `CONTRIBUTING.md` ; README §Licence ; `hardware/LICENSE` ; `LICENSE` + SPDX
dans `nexus-web-ui`). **Restent à Leo** : installer l'app CLA assistant sur le dépôt GitHub (étape 3, moitié
GitHub) ; l'étape 7 (le solveur from scratch de `~/dpx-njd/dsp/SirenEngine.hpp`, 921 lignes, remplace un
header de 414 lignes aux formules fermées : c'est une story à part, avec sa mesure de coût RT sur l'A53 ;
les crédits ZEN ont été retirés du header et du design doc) ; et l'étape 8 ci-dessous (faite le 2026-10-29 en réécrivant le GRILL ; l'historique reste privé : release depuis un dépôt neuf).

8. **`native-preamp/dsp/GrillDist.hpp` reprend « verbatim » les formules du GRILL de Hamburger
   (Davit-G / Aviary Audio), dont le dépôt est sous AGPL** (vérifié le 2026-10-29 :
   `LICENSE.md` du dépôt, « licensed under the GNU AGPL »). Une réexpression des formules et constantes
   d'un code AGPL est une œuvre dérivée : incompatible avec Shield, et contaminante pour tout le moteur.
   Options : (a) réécrire la chaîne de distorsion du subroar sans partir de Hamburger (une saturation
   sub-focalisée n'a rien d'unique : LPF, emphasis, fuzz à bias d'enveloppe, foldback, diode, tanh ;
   choisir ses propres constantes, mesurer à l'oreille) ; (b) demander à l'auteur une licence pour ces
   formules ; (c) retirer le GRILL du subroar. Le `NOTICE` le déclare tel quel en attendant.
   **✅ FAIT le 2026-10-29, option (a)** : `GrillDist.hpp` réécrit from scratch (mêmes six contrôles et
   ParamIds, topologie, courbes et constantes nouvelles : LPF → shelf de graves → biais d'enveloppe → folder
   sinus → shaper doux `u√(1+s²)/√(1+s²u²)` dont la dureté suit le Drive → compresseur rationnel « diode » →
   makeup → DC block 3 Hz). Première version (corner clip) refusée à l'oreille par Leo (« ça ajoute des
   harmoniques et de la disto, l'ancien rend le son plus gros et gras ») ; la seconde a été réglée sur des
   MESURES de l'ancienne chaîne (niveau, facteur de crête, part d'énergie 90–250 Hz et > 250 Hz, imprimées par
   `tools/audition/ab_grill.cpp`) : à Drive 40 et 70 les quatre nombres sont à moins de 1 dB / 0,15 / 2 points
   de l'ancien. Preuves : `tools/regression/native_grill_dist_test.cpp` (8 invariants),
   `tools/bench/bench_grill.cpp` sur l'A53 : 167 ns/échantillon contre 186 pour l'ancienne (-10 %), A/B
   `tools/audition/render-grill.sh` pour l'oreille de Leo (verdict final attendu). Le golden de `native_stereo_sends_test` (niveau absolu du subroar) a été régénéré en conséquence.
   L'ancien fichier reste dans l'historique git de CE dépôt : **décidé le 2026-10-29 (Leo) : la release
   se fait depuis un dépôt public NEUF** (historique aplati), ce dépôt-ci reste privé. Aucune purge ici.

1. ✅ `LICENSE` : texte PolyForm Shield 1.0.0 (https://polyformproject.org/licenses/shield/1.0.0/), remplace
   l'AGPLv3 de `cdd6658`. `NOTICE` pour les composants tiers (iPlug2/WDL/NanoVG zlib, RtAudio MIT, Freeverb,
   dr_libs… et le SDK ASIO de Steinberg : accord propriétaire signé par Dubplex, décidé le 2026-10-27, mention
   de marque obligatoire dans l'About et la doc, voir D8 de la story 7-10).
2. ✅ En-têtes `SPDX-License-Identifier: PolyForm-Shield-1.0.0` dans les sources.
3. ✅ textes / ⏳ app GitHub — `CLA.md` + `CONTRIBUTING.md` + installation de CLA assistant sur le dépôt GitHub.
4. ~~`desktop/CMakeLists.txt` : JUCE en Personal/Indie~~ → **remplacé le 2026-10-27** : host desktop sur iPlug2
   (story 7-10), JUCE retiré ; retirer la justification « AGPL à cause de JUCE » du README.
5. ✅ README §Licence réécrit : source-available, Shield, CLA, la raison en une phrase (celle de Leo ci-dessus).
   Purger « open source » : `CLAUDE.md` (TODO appliance), `chore-rebrand-to-openpreamp.md`,
   `2026-07-29-openpreamp-rebrand-and-open-source-design.md` (D2 remplacée, voir note en tête), stories 7.x.
6. ✅ Même `LICENSE` à la racine de `hardware/` (ou référence explicite), et dans le sous-module web UI
   (`nexus-web-ui` / `openpreamp-web-ui`) avant sa publication.
7. ⏳ (story à part) Remplacer `SirenEngine.hpp` par la version refaite from scratch et supprimer toute mention ZEN
   (`SirenEngine.hpp:2`, `2026-06-11-njd-siren-design.md:29,36`).

## Suite

Les deux listes de ce qui reste (contresignature Steinberg → ASIO ; dépôt public neuf → v0.1.0) sont dans
`docs/RELEASE-CHECKLIST.md` (2026-10-29).

## Options écartées

- **AGPLv3 (D2 de juillet)** : empêche un fork *fermé*, pas un fork *ouvert* financé qui ferait mieux. Ne
  répond pas au souhait.
- **FSL 1.1 / BSL 1.1** : même clause de non-concurrence mais qui expire (2 / 4 ans) ; un concurrent financé
  prendrait la version d'il y a deux ans. À reconsidérer seulement si Leo veut un jour promettre l'ouverture.
- **Open core (socle AGPL + siren seule sous Shield)** : réglait le VST mais pas la crainte du fork financé
  du projet entier, ni le hardware.
- **EULA maison façon Unreal** : même effet que Shield, sans juriste pour l'écrire.
