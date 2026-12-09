# Organisation du projet KiCad — Main Module (et modules futurs)

**Date :** 2026-07-15
**Statut :** design validé (brainstorming)
**Contexte :** `hardware/` ne contient pour l'instant que la façade paramétrique
(`hardware/main_module/faceplate/`) et les mockups Fusion partagés
(`hardware/common/build_mockups/`). Aucune électronique n'y est encore modélisée. Ce
document fixe la structure des projets KiCad du Main Module — carte mère de contrôle,
sous-PCB périphériques, et audio analogique — de façon à ce qu'elle se prolonge
proprement aux modules futurs.

Référence d'inspiration : `%USERPROFILE%\Documents\GitHub\modular-midi-mixer\electronics`
(libs partagées via lib-tables projet + chemins relatifs, feuilles hiérarchiques
`shared_sheets/`, un projet KiCad par PCB). On en garde l'esprit (partage inter-projets)
en corrigeant deux points : le partage passe par une **variable d'environnement KiCad**
(chemins courts et stables) plutôt que des `../../..` dépendants de la profondeur, et
l'arborescence suit la convention *par-module* déjà en place dans `hardware/`.

---

## 1. Principes directeurs

1. **`hardware/` est keyé par module, pas par discipline.** On prolonge la convention
   existante (`hardware/<module>/faceplate/`, partagé dans `hardware/common/`).
2. **Un projet KiCad = une carte au routage unique.** Les cartes fabriquées en plusieurs
   exemplaires (Master/Booth, bandes Moses…) sont **dessinées une fois et commandées en
   quantité N** — jamais dupliquées en projets. C'est déjà la règle mécanique de la façade
   (`PLACEMENT_CONSTRAINTS.md` §4 : « UN PCB réutilisé deux fois »).
3. **Le partage se fait à deux niveaux** : librairies (symboles/empreintes/3D) et
   **feuilles de schéma hiérarchiques** réutilisables, toutes deux dans `common/kicad/`.
4. **Rien ne se ferme côté audio.** Le découpage physique de l'analogique n'est pas encore
   décidé ; la structure doit accueillir 1 ou N cartes audio par simple ajout de dossier.

### Pourquoi un projet par carte (et pas un projet monolithique par module)

KiCad n'a **pas** de mode natif « un projet, plusieurs PCB indépendants » : un projet =
un `.kicad_pro` + un schéma racine + un `.kicad_pcb`. Un « projet unique du module »
signifierait donc un seul schéma + un seul canvas PCB portant toutes les cartes côte à
côte, découpées à la fab. **Rédhibitoire ici** : les cartes ont des **quantités de fab
différentes** (`ctrl_motherboard` ×1, `moses_band` ×4, `vu_strip` ×2, `input_strip` ×4…).
Sur un canvas/panneau commun on obtient *1 de chaque par commande* — impossible de
commander économiquement 4× la bande et 1× la mère, et le principe de réutilisation
tombe. Le confort d'édition d'un projet unique se paierait en surcoût de fab récurrent :
dette refusée. On garde donc **un projet par carte**, et on récupère le confort
« tout au même endroit » par le dossier `pcb/` commun + le partage de feuilles/libs.

---

## 2. Arborescence cible

```
hardware/
  common/
    build_mockups/                    (existant, inchangé)
    kicad/
      symbols/
        nexus.kicad_sym               1 lib de symboles maison (partagée tous projets/modules)
      footprints/
        nexus.pretty/                 1 lib d'empreintes maison
      3dmodels/                       .step / .wrl (référencés via NEXUS_HW)
      sheets/                         feuilles hiérarchiques réutilisables (voir §4)
        power_regulation.kicad_sch
        pico_mux.kicad_sch
        max7219_chain.kicad_sch
        idc_header.kicad_sch
        module_connection.kicad_sch
        ...
      README.md                       setup NEXUS_HW + conventions (voir §5)
  main_module/
    faceplate/                        (existant, inchangé)
    pcb/
      ctrl_motherboard/               Pico + multiplexeurs + drivers + IDC  (×1)
      moses_band/                     sous-PCB bande Moses (VU 18 LED + pots comp)  (×4)
      vu_strip/                       sous-PCB knob + VU 18 LED + LED statut, 96×28  (×2)
      eq_block/                       sous-PCB bloc EQ  (×N — voir §3)
      input_strip/                    sous-PCB voie d'entrée  (×4)
      fx_returns/                     sous-PCB returns FX  (×2)
      audio/                          parent audio analogique (peuplé plus tard — voir §3)
  <module_futur>/
    faceplate/
    pcb/
```

Chaque `<board>/` est un projet KiCad complet : `.kicad_pro`, `.kicad_sch` (+ feuilles),
`.kicad_pcb`, `fp-lib-table`, `sym-lib-table`.

---

## 3. Inventaire des cartes

Un domaine **contrôle** (numérique/logique) et un domaine **audio** (analogique), qui ne
partagent presque rien (règles de layout, empreintes, alims) sauf le format mécanique et
éventuellement l'alim.

### Contrôle

| Projet KiCad | Rôle | Fab ×N | SMT |
|---|---|---|---|
| `ctrl_motherboard` | Pi Pico + multiplexeurs + drivers MAX7219 + tous les connecteurs IDC vers sous-PCB | 1 | composants actifs (DIP/breakout sur headers, no-SMT côté carte) |
| `moses_band` | sous-PCB périphérique d'une bande Moses : VU 18 LED + pots comp | 4 | non (passif) |
| `vu_strip` | sous-PCB knob + VU 18 LED + LED statut (96×28) — Master & Booth | 2 | non (passif) |
| `eq_block` | sous-PCB bloc EQ | N | non (passif) |
| `input_strip` | sous-PCB knobs/LED d'une voie d'entrée | 4 | non (passif) |
| `fx_returns` | sous-PCB returns FX | 2 | non (passif) |

Les sous-PCB sont des **périphériques passifs** reliés en **nappes IDC** à la carte mère,
qui centralise tout composant actif (`PLACEMENT_CONSTRAINTS.md` §6, « no-SMT » story 4.1).

**EQ (`eq_block`) — à confirmer au moment du dessin.** Le générateur de façade sort 5 zones
DXF EQ (`EQ_31-50`, `EQ_63-125`, `EQ_250-1k`, `EQ_2k-4k`, `EQ_8k-16k`) pour 13 bandes. Si
les 5 blocs sont **électriquement identiques** (même nombre de pots/LED, même routage), on
fait **un seul projet `eq_block` fabriqué ×5** (règle de réutilisation). ⚠️ 13 bandes ÷ 5
blocs n'est pas uniforme — vérifier à la conception que les blocs sont réellement
identiques ; sinon, scinder en projets distincts. On ne fige pas la découpe maintenant :
on part sur `eq_block` réutilisable comme hypothèse par défaut.

### Audio (périmètre ouvert)

Le découpage analogique n'est **pas** décidé. `main_module/pcb/audio/` est le parent
réservé. Deux hypothèses restent ouvertes sans impact structurel :
- **1 carte** : `audio/audio_main/`.
- **N cartes** : ex. `audio/preamp_channel/` (×4) + `audio/master_out/`.

Peupler = ajouter un ou plusieurs dossiers projet sous `audio/`. Aucune réorganisation.

---

## 4. Partage : librairies + feuilles hiérarchiques

### 4.1 Librairies via variable d'environnement `NEXUS_HW`

Une variable KiCad **`NEXUS_HW`** pointe vers `hardware/common/kicad`, définie une fois par
poste dans *KiCad > Preferences > Configure Paths*. Les lib-tables de **tous** les projets
sont alors **identiques et copiables** :

```lisp
; sym-lib-table (identique dans chaque projet)
(sym_lib_table
  (version 7)
  (lib (name "nexus")(type "KiCad")(uri "${NEXUS_HW}/symbols/nexus.kicad_sym")(options "")(descr "Symboles maison nexus"))
)
```

```lisp
; fp-lib-table (identique dans chaque projet)
(fp_lib_table
  (version 7)
  (lib (name "nexus")(type "KiCad")(uri "${NEXUS_HW}/footprints/nexus.pretty")(options "")(descr "Empreintes maison nexus"))
)
```

Les modèles 3D des empreintes maison se référencent aussi via `${NEXUS_HW}/3dmodels/...`.

**Compromis assumé :** `NEXUS_HW` n'est pas versionnée (config KiCad locale) → chaque poste
la définit à la main une fois. Le README (`common/kicad/README.md`) documente la valeur
exacte. Bénéfice en échange : chemins courts, stables, **identiques quelle que soit la
profondeur du projet** (donc valables aussi pour les modules futurs) — ce que les chemins
relatifs `${KIPRJMOD}/../../..` de la référence ne garantissent pas.

### 4.2 Feuilles de schéma réutilisables

Deux mécanismes complémentaires :

- **Feuilles hiérarchiques partagées inter-projets** → `common/kicad/sheets/`. Blocs
  récurrents dessinés **une fois** et instanciés par référence de fichier depuis plusieurs
  projets : `power_regulation`, `pico_mux`, `max7219_chain`, `idc_header`,
  `module_connection`… Un correctif dans la feuille profite à tous les projets qui
  l'instancient. (Équivalent du `shared_sheets/` de la référence.)
- **Feuilles répétées intra-projet** pour les blocs identiques ×N *dans une même carte*
  (ex. 4 blocs de drivers sur la carte mère, ou 4 voies d'entrée) : une feuille instanciée
  plusieurs fois avec annotation distincte.

---

## 5. Conventions & hygiène repo

### Nommage
`snake_case`, cohérent avec les zones DXF de la façade (`ctrl_motherboard`, `moses_band`,
`vu_strip`, `eq_block`, `input_strip`, `fx_returns`).

### `.gitignore` KiCad
Ajouté (ou étendu) pour couvrir `hardware/**` (adapté de la référence) :

```gitignore
# KiCad
*-backups/
fp-info-cache
*.kicad_prl            # préférences locales par-projet (perso)
*.net                  # netlists exportés (régénérables)
*.kicad_pcb-bak
*.kicad_sch-bak
*.000
~*.lck
_autosave-*
\#auto_saved_files\#
# Fab — régénérable depuis le .kicad_pcb
**/gerbers/
*_cpl.csv
*_jlcpcb.zip
```

**Versionné :** `.kicad_pro`, `.kicad_sch` (+ feuilles), `.kicad_pcb`, `fp-lib-table`,
`sym-lib-table`, les libs partagées (`common/kicad/**`).
**Ignoré :** caches, backups, préférences locales, **gerbers et fichiers de fab**
(régénérables depuis le `.kicad_pcb` — choix retenu : repo léger, pas d'archive fab
committée).

### Pont façade ↔ électronique
Le générateur paramétrique de façade sort déjà les empreintes mécaniques par zone dans
`hardware/main_module/faceplate/main_module_faceplate/pcb_dxf/` (`Moses_0..3`,
`EQ_*`, `Master_VU`, `Booth_VU`, `Input_A..D`, `Returns_FX_A/B`). Ces DXF donnent
**contour + position des perçages** de chaque sous-PCB → ils s'importent dans le projet
KiCad correspondant comme **repère Edge.Cuts / trous**, garantissant que la carte tient
dans la zone définie par `PARAMS`. C'est le lien qui maintient l'électronique alignée sur
la mécanique. (Note : la sortie ezdxf est non déterministe → ignorer les diffs de bruit
lors des régénérations, cf. mémoire faceplate.)

### `common/kicad/README.md`
Documente : valeur de `NEXUS_HW` à définir, liste des feuilles partagées et leur rôle,
conventions de nommage/annotation, et le workflow d'import des DXF de zone.

---

## 6. Ce qui reste à trancher à la conception (pas maintenant)

- **`eq_block`** : confirmer que les 5 blocs EQ sont électriquement identiques (sinon
  scinder). Cf. §3.
- **Découpage audio** : 1 carte vs N cartes sous `audio/`. Cf. §3.
- **Contenu exact** des feuilles partagées `common/kicad/sheets/` (dépend du schéma réel
  de la carte mère).

---

## 7. Étapes de mise en place (aperçu — détaillé au plan d'implémentation)

1. Créer `hardware/common/kicad/{symbols,footprints/nexus.pretty,3dmodels,sheets}` + README.
2. Définir/documenter `NEXUS_HW`.
3. Ajouter/étendre le `.gitignore` KiCad.
4. Créer le premier projet (`ctrl_motherboard`) avec ses lib-tables `NEXUS_HW`, comme
   gabarit reproductible pour les autres cartes.
5. Extraire les premiers blocs partagés en feuilles hiérarchiques au fil du dessin.
