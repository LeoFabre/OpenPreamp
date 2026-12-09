# Librairies KiCad partagées — nexus-preamp

Librairies et feuilles de schéma communes à **tous** les projets KiCad du repo
(toutes cartes, tous modules). Partagées par **chemin relatif** via la variable
KiCad native `${KIPRJMOD}` (= dossier du projet ouvert) — **aucune config par poste**.

## Setup

Rien à configurer. Les `sym-lib-table`/`fp-lib-table` et les modèles 3D référencent
la lib partagée en relatif : `${KIPRJMOD}/../../../common/kicad/...`. Comme
`${KIPRJMOD}` pointe sur le dossier du projet et que ce repo est un monorepo, le
chemin se résout tel quel après un simple `git clone`, sur n'importe quel poste et
quel que soit l'emplacement du repo.

**Invariant de profondeur** : ce `../../../` suppose que chaque projet vit à
`hardware/<module>/pcb/<carte>/` (3 niveaux sous `hardware/`). Une carte placée à une
autre profondeur doit ajuster le nombre de `../` dans ses `*-lib-table`.

Vérif rapide : ouvrir n'importe quel projet sous `hardware/*/pcb/*/` → la lib `nexus`
doit apparaître dans *Symbol Chooser* et *Footprint Chooser* sans erreur de chemin,
sans avoir rien défini dans *Configure Paths*.

## Contenu

| Chemin | Rôle |
|---|---|
| `symbols/nexus.kicad_sym` | symboles maison (Pico, multiplexeurs, MAX7219, IDC…) |
| `footprints/nexus.pretty/` | empreintes maison |
| `3dmodels/` | modèles 3D `.step`/`.wrl` (référencés `${KIPRJMOD}/../../../common/kicad/3dmodels/...`) |
| `sheets/` | feuilles de schéma hiérarchiques réutilisables inter-projets |

### Feuilles partagées (`sheets/`)

Blocs de schéma dessinés une fois et instanciés par référence de fichier depuis
plusieurs projets. Un correctif se propage à tous les projets qui les instancient.
Blocs prévus (créés au fil du dessin) : `power_regulation`, `pico_mux`,
`max7219_chain`, `idc_header`, `module_connection`.

## Conventions

- **Un projet KiCad = une carte au routage unique.** Les cartes multi-exemplaires
  (`moses_band` ×4, `vu_strip` ×2…) se commandent en quantité N, jamais dupliquées.
- **Nommage `snake_case`**, aligné sur les zones DXF de la façade.
- **Nouvelle carte** = copier le projet gabarit `main_module/pcb/ctrl_motherboard/`
  (ses `sym-lib-table`/`fp-lib-table` relatifs `${KIPRJMOD}` sont déjà bons tels quels
  tant que la carte reste à `hardware/<module>/pcb/<carte>/`), puis
  **renommer les 3 fichiers `ctrl_motherboard.*`** au nom de la nouvelle carte. À la
  première ouverture dans KiCad, régénérer l'UUID du schéma racine (*Schematic Setup*)
  pour ne pas partager celui du gabarit ; KiCad réécrit aussi `meta.filename` du `.kicad_pro`.
- **Gerbers/fab non versionnés** (voir `hardware/.gitignore`).

## Pont façade ↔ électronique

Le générateur de façade sort les empreintes mécaniques par zone dans
`hardware/main_module/faceplate/main_module_faceplate/pcb_dxf/`. Importer le DXF de la
zone correspondante comme repère **Edge.Cuts / perçages** dans le projet de la carte,
pour garantir qu'elle tient dans la zone définie par `PARAMS`. (Sortie ezdxf non
déterministe → ignorer les diffs de bruit lors des régénérations.)

Voir la spec : `docs/superpowers/specs/2026-07-15-kicad-project-organization-design.md`.
