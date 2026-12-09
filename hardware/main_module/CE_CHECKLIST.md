# Check-list CE du boîtier — main module et modules enfants (1er octobre 2026)

Ce que les cartes font déjà (spec CEM du 30 septembre 2026, `docs/superpowers/specs/2026-09-30-cem-pots-can-port-design.md`)
et ce qu'il reste à faire **dans le boîtier**, hors cartes. Coché = fait sur les cartes livrées ; les cases vides sont
pour le montage et la pré-qualification.

## Fait sur les cartes

- [x] 100 nF au ras de chaque curseur de pot (0805 sur Moses/VU/Input/FX, radial 2,54 mm sur les EQ), pattes de
      fixation des pots (`MP`) à GND : les boutons métalliques déchargent vers la façade et le plan, pas dans l'ADC.
- [x] Mère : 1 nF C0G sur les sorties des huit CD4051, sur POT_ADC0 et POT_BOOTH (C111–C120) ; entrée 5 V par
      fusible réarmable 5 A (F1, 2920), TVS SMAJ5.0A (D2), 1000 µF radial (C4), self 10 µH en option (L1, non montée,
      pontée par R608 0 Ω) ; trous H1–H4 à pastille 5,0 mm reliés à GND (liaison châssis par les vis).
- [x] 33 Ω en série sur chaque DOUT de chaîne LED qui repart vers la mère (R1 des Moses/VU/Input/FX).
- [x] Seul le CAN sort du boîtier, par le bloc port CAN de la mère (J3/J4) : self de mode commun ACT45B, TVS NUP2105L
      sur la paire, fusible 2,5 A + SMAJ15A sur le 12 V exporté, 1 k + 2 × 1N4148W + 1 nF sur la broche de présence,
      terminaison 120 Ω automatique par port (aucun firmware).

## Boîtier et alimentation

- [ ] **Alimentation externe (décision du 23 octobre 2026, `docs/superpowers/specs/2026-10-23-piste-alim-externe.md`) :
      plus aucun 230 V dans le boîtier.** Bloc de table **Mean Well GST60A12-P1J** (12 V 5 A, 60 W, marqué CE, fiche
      jack 5,5 × 2,1 mm ; ≈ 40 W consommés avec des modules enfants) → embase panneau **Switchcraft L722ASH** (jack
      2,0 mm, 7,5 A) au dos ; en attendant, Leo utilise son adaptateur Ledmo 12 V 5 A (sa fiche de 10 mm ne va pas au fond de l'embase de 12 mm et flotte, mesuré le 3 novembre : câble coupé et
      vissé directement sur les bornes ; usage perso seulement, à remplacer par le Mean Well pour tout appareil vendu) → deux départs (pas de fusible d'entrée : le
      bloc coupe seul en court-circuit et surcharge, le SD-50A-5 a ses protections, la mère a F1 et F301) : **J5** (12 V du câble CAN, F301 sur la mère) et l'entrée d'un
      **Mean Well SD-50A-5** (12 → 5 V 10 A, fixé au fond) dont la sortie alimente **J1** et le Bela. Le bloc porte
      la sécurité électrique et le conduit secteur ; à 12 V l'appareil sort du champ de la directive basse tension :
      reste la CEM (et RoHS). (Historique : RD-65A au 1er octobre, RD-85A au 5 octobre, alim interne 5 V 10 A le
      23 octobre au matin, abandonnée le jour même pour le bloc externe.)
- [ ] **Châssis relié au 0 V en un seul point** (plus de terre) : par les vis de H1–H4 de la mère. Écouter les boucles
      de masse audio au banc avec une vraie table de mixage.
- [ ] Ferrite sur le câble du bloc si la pré-qualification en rayonné le demande.
- [ ] **Deux paires de fils distinctes depuis la sortie du SD-50A-5** : une pour la mère (LED + Pico), une pour le
      Bela/audio ; jamais chaînées, étoile aux bornes. Le hachage à 4,5 kHz des LED est dans la bande audio.
- [ ] Tôle acier : façade, fond et capot au même potentiel (vis + rondelles éventail, pas de peinture sous les
      contacts) ; pots et toggles montés sur la façade métallique (chemin des décharges).

## Câbles internes

- [ ] I2C Pico ↔ Bela (J2, JST-XH 4p : GND · nc · SDA · SCL — le 3V3 n'est volontairement pas relié) : câble
      < 30 cm, SDA et SCL chacun torsadé avec un GND, loin des fils 5 V des LED et des nappes. Le GND de ce câble
      relie les deux branches de l'étoile d'alim : si un sifflement à 4,5 kHz apparaît au banc, isolateur I2C
      (ISO1540 ou ADuM1250, 3V3 des deux côtés, 1 MHz) en réserve. L'USB du Pico ne sert qu'au flash/debug
      (et à l'USB-MIDI vers un PC, post-MVP) ; il ne va pas au Bela, dont l'unique USB-A reste au dongle WiFi
      ou au contrôleur MIDI (AD-11).
- [ ] Nappes VU/Input/FX courtes, plaquées à la tôle ; câbles EQ (JST) idem.
- [ ] Bornier J1 : fils 5 V ≥ 1 mm² jusqu'à l'alim (3,45 A pour les VU).

## Port CAN (sorties du boîtier)

- [ ] Câbles **DMX 5 conducteurs, 5 fils câblés**, paire torsadée 110–120 Ω, blindage à la coquille XLR (la coquille
      touche la tôle, elle n'est pas câblée vers la mère). Entre les XLR de panneau et J3/J4 : 15–20 cm, paire CAN
      torsadée, plaqués à la tôle.
- [ ] 12 V sur le câble, buck 12 → 5 V dans chaque module enfant : 9 modules × 30 cm passent avec ≈ 11 V au dernier ;
      budget 2,5 A sur le câble (fusible F301), 3 A au total sur la sortie 12 V de l'alim.
- [ ] Ferrite sur le câble CAN si la pré-qualification le demande.
- [ ] Ne rien brancher d'autre qu'un module nexus sur ces XLR (un réseau DMX y verrait 12 V sur la broche 4 : le
      fusible 2 A et la TVS protègent la mère, pas l'appareil d'en face).

## Pré-qualification (avant tout marquage)

- [ ] ESD 8 kV contact sur boutons, façade et XLR (EN 61000-4-2) : pas de reset du Pico, pas de saut de pot.
- [ ] Rayonné à 3 m (EN 55032 classe B), LED à plein, chaîne CAN branchée avec un module.
- [ ] Écoute audio LED à plein (4,5 kHz) : si sifflement, fils d'alim séparés et cheminement du câble I2C à revérifier, puis isolateur I2C.
- [ ] Conduit sur le secteur (EN 55032) : porté par le bloc GST60A12 (certifié) ; à mesurer quand même avec l'appareil en charge.
