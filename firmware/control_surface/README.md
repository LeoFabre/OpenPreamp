# Firmware de la control surface (Pico H sur la mère)

Lit les 65 pots et les 4 KILL, pilote les 224 LED, parle au Bela en esclave I²C. Le protocole est
`native-preamp/surface/SurfaceProtocol.h`, partagé avec le moteur. Le contrat LED est
`hardware/main_module/pcb/FIRMWARE_LED_CHAINS.md`.

**Rien de ce firmware n'a encore tourné sur un Pico**, animations comprises. Voir « Non vérifié » plus bas.

## Construire et tester

```bash
tests/run.sh                 # logique pure sur l'hôte : gcc et python3, rien d'autre
tools/setup_toolchain.sh     # toolchain sans root, hors du dépôt (Debian/RPi OS), ~3,5 Go transitoires
export PICO_SDK_PATH=~/.local/opt/pico-toolchain/pico-sdk PICO_TOOLCHAIN_PATH=~/.local/opt/pico-toolchain/bin \
       PATH=~/.local/opt/pico-toolchain/venv/bin:$PATH
cmake -S . -B /tmp/fw -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build /tmp/fw
```

Flash : BOOTSEL + USB, copier `control_surface.uf2`. **Le Pico du banc porte un `main.py` : il part avec
l'UF2, car un UF2 remplace MicroPython.** Rien à effacer d'autre.

`tests/check_contract.py` compare `pins.h`, le programme PIO, le rendu et l'ordre de scan aux fichiers de
`hardware/` (`gpio_map.csv`, `led_chains.json`, `channel_map.csv`, `assembly_variants.json`,
`pot_scan_map.csv`) : si l'un d'eux change, ce test casse.

## Sans Bela

Tant qu'aucune MeterFrame valide n'arrive, la façade est en **boot** (comètes violettes, voir « Animations ») : c'est
l'état par défaut, plus la recopie des pots. Pour valider une façade montée, la console a `t` : elle bascule le **test
façade**, où chaque barre LEVEL recopie son pot de niveau (Moses RV5, Master, Booth), luminosité 16/255, barres GR noires,
témoins allumés en vert faible : **91 mA tout au maximum**. `t` une seconde fois revient à l'animation ; le test ne
change pas le mode de la machine d'état.

## Avec le Bela : luminosité et arc-en-ciel (protocole v2, 2026-11-14)

La luminosité du mode lié vient du Bela, octet `[3]` de la MeterFrame (`ParamId::LED_BRIGHTNESS`, curseur
« Faceplate » du menu Réglages de la web UI, loi `1 + round(254 n²)`, jamais noir). Un octet à 0 retombe sur
`RENDER_BRIGHT_NORMAL` (128). Le bit 0 de l'octet `[22]` (`LED_RAINBOW`, bouton de la navbar) remplace les VU
par la roue de teintes de la veille (`anim_standby`, ondes depuis le potard Master ; depuis le 2026-11-16, à
la place de l'ancien `render_rainbow` par hauteur). Le moteur coupe le bit au premier potard ou KILL qui bouge. Le limiteur 4,5 A s'applique après,
dans les deux cas. Le mode autonome reste à 16/255. **Moteur et UF2 se mettent à jour ensemble** : un firmware
v1 rejette les trames v2 (et réciproquement), la façade reste alors en autonome.

Console USB : changements de pots par nom et de KILL, 20 lignes/s au plus.
`s` affiche durée de scan, 5 V, lien, compteurs de trames, puis le mode de façade, la version de protocole reçue d'un
moteur différent (`-` si aucune) et la durée de rendu max en µs (remise à zéro à chaque `s`). `t` bascule le test façade.
`n` mesure le bruit brut de chaque pot sur 250 scans ; c'est le chiffre à comparer à `POT_WAKE`.

## Animations

Machine d'état `src/pure/face.c`, rendus `src/pure/anim.c`, géométrie `src/pure/led_geo.c` (tous testés sur l'hôte).
Maquette de référence : `docs/superpowers/specs/assets/2026-11-15-faceplate-animations-mockup.html`.

| Mode | Quand | Rendu |
|---|---|---|
| BOOT | pas de lien, aucune trame d'une autre version | comètes violettes (#A146FF), 32/255 |
| SORTIE | première MeterFrame valide, 800 ms | montée puis chute complète vers le VU |
| VU | lien établi | VU normal, 128/255 |
| VEILLE | lien établi, aucune activité pendant le délai | roue de teintes en ondes depuis le potard Master, 32/255 |
| INCOMPATIBLE | trames d'une autre `NXS_PROTO_VERSION` | rouge qui pulse, 32/255 |

**Activité** (remet le délai de veille à zéro, et réveille) : un geste, ou du son. Geste = une valeur **filtrée**
(celle du StatusFrame) ou un KILL qui change d'un scan au suivant ; rien avant que le filtre soit prêt. Son = octet de
niveau **> 72** (−60 dBFS, encodage `(dB+96)*2`) sur Master **ou** Booth.

**Délai de veille** : octet [39] de la MeterFrame (protocole v4), réglé côté moteur. `0` = inconnu, 30 s par défaut ; `255` = veille
désactivée ; `1..254` = pas de 10 s (10 s à 2540 s). Le temps d'animation part de l'entrée dans le mode, donc chaque boot
recommence au début. La luminosité d'animation (`FACE_BRIGHT_ANIM`, 32/255 pour la luminosité par défaut 128, proportionnelle au réglage de la web UI) est provisoire.

**Budget de rendu : ≤ 1 ms par trame, sur le cœur 0** (le cœur 1 et PIO1 restent à can2040), sans flottant. Le rendu
est chronométré dans `frame_step` ; le **max** se lit avec `s`. **Pas encore mesuré sur un Pico.**

**Déploiement : moteur et firmware se mettent à jour ensemble (protocole v5 = v4 + mode des VU de sortie en bit 1 des
flags [22], 41 octets ; v4 = v3 + veille en [39]).** Le
moteur voit une autre version sur le StatusFrame (même longueur dans toutes les versions) et passe en mismatch. Le Pico ne
la voit que sur une MeterFrame de MÊME longueur : moteur v3 (40 octets) + Pico v4 = animation BOOT pour toujours, pas de
pulsation rouge. Les transitions à longueur de trame égale (v4 ↔ v5)
donnent INCOMPATIBLE (pulsation rouge).

**VU de sortie (v5, 2026-12-01)** : `LED_VU_MODE` (web UI, Main Module › Meters). Bit 1 à 0 = master stéréo (L sur la
carte Master, R sur la carte Booth, GR master en bas des deux, niveau booth sur D37) ; à 1 = master à gauche, booth à
droite, chacun sa GR ([12] master max L/R, [14] booth, [15] GR booth), D37 éteinte. Le pipeline de rebrand (`tools/rebrand/deploy-openpreamp.sh`) **ne flashe pas
le Pico** : l'UF2 se copie à la main (BOOTSEL).

## Choix qui ne se voient pas dans le code

**Une seule state machine pour les six lignes, l'une après l'autre.** Le contrat dit « une SM par ligne »,
mais can2040 prend les quatre SM d'un bloc PIO (vérifié dans ses sources) : 6 SM LED ne lui laisseraient pas
de bloc entier. Une trame prend 224 × 30 µs ≈ 6,7 ms, largement dans les 16,7 ms du 60 Hz, et chaque ligne garde
> 9 ms de reset. **PIO1 reste entier pour can2040**, le cœur 1 reste libre, et il reste trois SM sur PIO0.

**Diaphonie entre pots voisins (calculée, pas mesurée).** Le 1 nF du nœud de mux (C111–C118) partage sa charge
avec le 100 nF du curseur : saut de 1 % de l'écart avec le pot précédent, soit 41 counts d'un rail à l'autre,
rechargé à travers le pot, τ jusqu'à 250 µs à mi-course. Après `SETTLE_US` : 18 counts à 200 µs (la valeur de
`test_mere.py`), 12 à 300 µs. Comme le moteur prend tout changement pour un geste, un voisin balayé pourrait
s'écrire sur un paramètre : d'où 300 µs et le filtre à deux états.

**Filtre : pas une hystérésis simple.** Une valeur reste collée au bord de sa bande après un geste, du côté du
dernier mouvement, et le moindre écart la refait bouger. Ici : figé à ±`POT_WAKE` (16 counts, 0,39 %, bande centrée),
suivi fin au pas de 4 counts pendant le geste, retour au figé après 5 scans calmes. Le 0,3 % de la story 4.2 ne
couvrirait pas 12 counts de diaphonie plus le bruit. `POT_END_MARGIN` garantit 0 et 4095 exacts.

**Pot en l'air : ce que le filtre ne peut pas faire.** Si le pot saute d'un bout à l'autre à chaque scan (bruit), le
filtre le gèle après ~500 ms, et moins de 2 % des scans changent la valeur (testé). Mais un curseur non connecté
n'est pas forcément bruité : sans son 100 nF, le nœud du mux garde la tension du pot **précédent**, donc il suit son
voisin en douceur, et rien ne le distingue d'un geste. Une nappe débranchée peut ainsi écrire des paramètres.

**CAN_TX tenu haut.** Au reset la broche a un pull-down : TXD bas = bus en dominant, ce qui bloquerait le bus dès qu'un
module y est branché. Récessif tant que can2040 n'est pas là.

## Performances (calculées)

| | |
|---|---|
| Scan complet | 64 × (300 µs + 5 lectures ADC de 2 µs) + Booth ≈ **20 ms, soit 50 Hz** |
| Pot → StatusFrame | jusqu'à 20 ms, plus l'attente de la lecture du maître |
| Story 4.2 « ≥ 1 kHz » | **non tenu**, 3,2 kHz de lectures de voies, mais 50 Hz par pot |
| NFR7 « 2–3 ms » pot → audio | **non tenu** tant que la stabilisation reste nécessaire |
| LED | 60 Hz, 6,7 ms par trame |
| Flash / RAM | 54,7 ko / 8,3 ko (console USB et animations comprises) |

Le 50 Hz vient du RC calculé ci-dessus, pas de l'ADC. Il se réduit si `n` montre de la marge, ou en scannant moins
souvent les pots lents, au prix de complexité.

## Provisoire, à régler sur la façade

`POT_WAKE`, `SETTLE_US`, les couleurs de statut (noir = silence, vert = signal, rouge à
−4,8 dB, même borne que le rouge des VU). D37 de Booth suit le niveau Booth : la MeterFrame n'a pas de champ pour elle.

## Non vérifié sur matériel

Tout ce qui suit ne se teste pas ici : timing WS2812 à l'oscilloscope et marge DIN à 3,3 V sur la nappe la plus longue ;
bruit ADC réel face à `POT_WAKE` ; diaphonie réelle ; sens des pots (horaire = valeur montante ?) ; I²C esclave à
1 MHz et 400 kHz, avec R306/R307 de 4,7 k (voir ci-dessous) ; coupure et retour du 5 V en plein transfert ;
comportement de `pico_i2c_slave` face au contrôleur du PocketBeagle2.

**4,7 k à 1 MHz est juste** : avec 30–50 pF de câble, temps de montée ≈ 120–200 ns pour 120 ns max en Fast-mode+. Le
Gem Multi peut ajouter ses pull-ups en parallèle. À 400 kHz, pas de souci.
