# Guide d'assemblage interactif

Une page web qui déroule le montage d'un main module étape par étape : la carte en 2D avec les composants de
l'étape surlignés (zoom à la molette ou au pincement), le rendu 3D KiCad recto/verso, la liste de ce qu'il faut
(pièces avec quantités, outillage), les consignes, les contrôles, et les scripts de test et de flash.
Tout se coche ; l'avancement est rangé par **montage** (un préampli, une commande client).

```sh
python3 build_guide.py            # -> dist/index.html (à ouvrir tel quel) + dist/img/
python3 build_guide.py --render   # refait aussi les rendus 3D (kicad-cli, quelques minutes)
```

Besoin : KiCad 10 installé dans `~/Applications` et Pillow pour le Python système.

| fichier | rôle |
|---|---|
| `steps.py` | **le contenu** : phases, étapes, repères à surligner, pièces, outillage, consignes |
| `export_boards.py` | (Python de KiCad) vues 2D SVG par carte et par face, boîtes des empreintes |
| `build_guide.py` | vérifie les repères contre les `.kicad_pcb`, rend la 3D, assemble la page |
| `template.html` | la page (HTML/CSS/JS sans dépendance) |
| `scripts/main.py` | firmware du banc sans PC : 3 boutons à LED, tests 1 Moses / 2 VU / 3 Input-FX ; à effacer avant de monter le Pico sur la mère |
| `scripts/test_led.py` | même test depuis un PC, `N` réglé dans le fichier (MicroPython) |
| `scripts/test_mere.py` | tests de la mère avec le Pico monté : 5 V, chaînes LED, pots, toggles, CAN |
| `scripts/test_pots_banc.py` | lecture de RV1/RV3/RV5 d'une Moses posée sur son poste du banc |

Chaque script est affiché en entier dans la page, avec un bouton Copier : un maker qui n'a que le guide, sans
le dépôt, peut le récupérer. Les commandes mpremote affichées dessous (`MPREMOTE` dans `steps.py`) se lancent
depuis le dossier où il l'a enregistré ; Thonny reste l'autre voie.

Un repère de `steps.py` absent du PCB fait échouer la génération : la page ne peut pas surligner une pièce
qui n'existe pas.

## Avancement et future app de gestion

L'avancement est enregistré dans le navigateur (`localStorage`). Toute la persistance passe par l'objet
`Progress` de `template.html` : liste des montages `{id, name, created}` et, par montage, un objet
`{idÉtape: {cléItem: true}}` (`n*` besoins, `d*` consignes, `c*` contrôles, `k*` cartes). Les identifiants
d'étape sont dérivés des titres : renommer une étape fait perdre ses coches. Pour héberger l'app sur un VPS
(suivi des commandes clients), il suffit de remplacer `Progress` par des appels à une API qui stocke ces mêmes
objets ; le reste de la page ne touche pas au stockage.
