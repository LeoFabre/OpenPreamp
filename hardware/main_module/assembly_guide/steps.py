# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Contenu du guide d'assemblage : les étapes, dans l'ordre.

Source des faits : ../GUIDE_FABRICATION.md, ../pcb/ACHATS_A_LA_MAIN.md, ../pcb/MONTAGE_CMS_MAISON.md,
../pcb/FIRMWARE_LED_CHAINS.md, les README des cartes et leurs .kicad_pcb (les repères surlignés sont
vérifiés contre les empreintes par build_guide.py : un repère inconnu fait échouer la génération).

Champs d'une étape :
  phase, title, kind (prep | solder | test | flash | cable | meca)
  board, side ('F' recto, 'B' verso vu de dessous), refs (repères surlignés), qty (combien de cartes)
  parts [(repères, désignation, référence)], do [consignes], check [contrôles], warn [pièges]
  script (fichier de scripts/ affiché avec bouton copier)
  figure (schéma de figures/, affiché à la place de la carte quand l'étape n'en a pas)
  parts : (repères, désignation, référence[, quantité totale si le calcul automatique ne convient pas])
  tools [outillage] — par défaut celui de TOOLS[kind] ; les pièces de « parts » s'y ajoutent dans la liste
  « Besoin », avec leur quantité calculée par build_guide.py (repères × nombre de cartes)
"""


def rng(prefix, a, b):
    return [f'{prefix}{i}' for i in range(a, b + 1)]


MB = 'ctrl_motherboard_smd_reordered'

import os  # noqa: E402
import bench  # noqa: E402  (plans du banc de test : mêmes données que les figures)

with open(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'figures', 'led_2020.svg')) as _fh:
    LED_SVG = _fh.read()  # schéma d'orientation de la WS2812B-2020, inséré dans les consignes
# Orientation de D1 sur Input et FX (empreinte non tournée sur les deux cartes, vérifié dans les .kicad_pcb).
LED_ORIENT = [
    '<strong>Repère la broche 1 sur la carte</strong>, carte vue côté composants, texte de sérigraphie lisible : un '
    '<strong>petit trait</strong> à gauche de la pastille du haut à gauche. C\'est la broche 1, DOUT. Les quatre '
    'pastilles sont : en haut DOUT (1) et +5 V (4), en bas GND (2) et DIN (3).' + LED_SVG,
    '<strong>Retourne la LED</strong> : au dos, une <strong>bande verte</strong> court tout le long d\'un côté, entre '
    'les pastilles. C\'est le repère de polarité : d\'après la fiche Worldsemi (page 2, vue de dessous et dessin des '
    'pastilles), elle est du côté <strong>DOUT / GND</strong>, les broches 1 et 2.',
    '<strong>Pose-la bande verte à gauche</strong>, sur la colonne DOUT / GND, du côté du trait de sérigraphie.',
    '<strong>En cas de doute, compare avec une Moses déjà assemblée</strong> : sur ses LED D1 à D18, la broche 1 est '
    'aussi en haut à gauche. Regarde à la loupe où JLCPCB a mis le repère par rapport à la sérigraphie, et fais pareil.',
]
# Chauffe à l'air chaud de la LED d'Input / FX : la méthode de Leo, réussie du premier coup sur plusieurs Input
# (31/10/2026). La carte est encore nue : rien d'autre ne craint la chaleur.
CHAUFFE = (
    '<strong>Chauffe</strong> (méthode éprouvée sur les Input) : sur la station de Leo, <strong>400 °C affichés, débit '
    '4,5 / 10</strong>, buse fine. <strong>Préchauffe d\'abord la carte</strong> : 5 secondes sur chaque empreinte de '
    'pot, en partant de la plus éloignée de la LED et en remontant vers elle. Le cuivre de la masse aspire la chaleur : '
    'il doit être chaud avant que la pâte fonde. Puis la LED, à environ 3 cm, en petits cercles. Quand la pâte est '
    '<strong>entièrement fondue</strong> et que la LED s\'est recentrée, encore 1 à 2 secondes, puis retire la buse. '
    'Contrôle à la loupe qu\'elle est à plat et sans pont.')
CHAUFFE_NOTE = (
    'Les températures affichées varient beaucoup d\'une station à l\'autre : sur une autre station, retrouve le même '
    'déroulé sur une carte de rab plutôt que les mêmes chiffres. Ce qui abîme la LED, c\'est surtout la durée : ne '
    'prolonge pas au-delà de 1 à 2 secondes après la fonte.')
FER = ['Fer à souder, panne fine', 'Étain', 'Flux gel SMD291', 'Pince coupante']
AIR = ['Station à air chaud, buse fine', 'Pâte à braser Sn42Bi58 (138 °C), sortie du frigo 1 h avant', 'Flux gel SMD291',
       'Brucelles', 'Kapton', 'Loupe ou microscope']
BANC = ['Base Pico du banc de test, firmware installé', 'Câble USB du Pico et chargeur USB (ou PC)']
MERE = ['Pico H flashé MicroPython, sur la mère', 'Ordinateur avec Thonny ou mpremote', 'Câble USB du Pico',
        'Alimentation 5 V (SD-50A-5 réglé ou alim de banc)']
# Commandes mpremote affichées sous chaque script, lancées depuis le dossier où le maker a enregistré le script
# (il n'a peut-être que le guide, pas le dépôt).
MPREMOTE = {
    'main.py': [('Installer le firmware du banc sur le Pico', 'mpremote cp main.py :main.py'),
                ('Le redémarrer pour le lancer', 'mpremote reset')],
    'test_led.py': [('Lancer le test (N réglé dans le fichier)', 'mpremote run test_led.py')],
    'test_pots_banc.py': [('Lire les pots (Ctrl+C pour arrêter)', 'mpremote run test_pots_banc.py')],
    'test_mere.py': [('Copier le script sur le Pico et ouvrir sa console', 'mpremote cp test_mere.py : + repl'),
                     ('Puis, dans la console (Ctrl+] pour en sortir)', 'from test_mere import *')],
}
TOOLS = {
    'prep': [],
    'solder': FER + ['Loupe'],
    'test': BANC,
    'flash': ['Ordinateur', 'Câble USB du Pico'],
    'cable': ['Multimètre (continuité)'],
    'meca': ['Façade', 'Tournevis', 'Clé de 12 ou pince pour les écrous M9'],
}

PHASES = [
    ('prep', 'Préparation'),
    ('jlc', 'Cartes assemblées : contrôle'),
    ('inputfx', 'Input et FX'),
    ('eq', 'EQ'),
    ('mosesvu', 'Moses et VU'),
    ('mere', 'Carte mère'),
    ('cables', 'Câbles'),
    ('power', 'Alimentation et premiers tests'),
    ('facade', 'Façade et potentiomètres'),
    ('boitier', 'Boîtier et Bela'),
]

STEPS = [
    # ------------------------------------------------------------------ préparation
    dict(phase='prep', kind='prep', title='Inventaire des colis',
         do=['Ouvre les colis un par un et compare-les aux listes : Mouser (<code>pcb/achats_mouser_paste.txt</code>), '
             'DigiKey (<code>pcb/achats_digikey_bom.csv</code>), LCSC (<code>pcb/achats_lcsc_led_input_fx.csv</code>).',
             'Trie les pièces par carte dans des boîtes ou des sachets étiquetés : mère, Moses, VU, Input, FX, EQ.',
             '<strong>Sépare les deux références de potentiomètres</strong> : RK09L1140A2U (sans cran) et '
             'RK09L114001T (cran central). Elles se ressemblent ; marque les sachets.',
             'Ne pas ouvrir le sachet métallisé des LED WS2812B-2020 avant la séance Input/FX.'],
         check=['Un préampli : 40 pots sans cran, 25 à cran, 4 toggles NKK, 12 embases IDC 2×8, 12 embases 2×6.']),
    dict(phase='prep', kind='prep', title='Préparer le poste',
         do=['Table dégagée, bonne lumière, fenêtre ou petit ventilateur pour les fumées de flux.',
             'Fer à souder (panne fine pour les petits points, panne biseau pour les borniers), station à air chaud, '
             'pâte à braser Sn42Bi58 (au frigo), flux gel SMD291, tresse, loupe ou microscope, brucelles, Kapton, alcool isopropylique.',
             'Bracelet antistatique, ou toucher une masse métallique avant de manipuler les LED et les cartes assemblées.']),
    dict(phase='prep', kind='flash', title='Flasher MicroPython sur le Pico H',
         do=['Télécharge le fichier UF2 MicroPython « Raspberry Pi Pico » (RP2040, pas le Pico 2) sur '
             '<code>micropython.org/download/RPI_PICO</code>.',
             'Maintiens le bouton <strong>BOOTSEL</strong> du Pico enfoncé et branche-le en USB : un disque '
             '<code>RPI-RP2</code> apparaît. Relâche le bouton.',
             'Glisse le fichier <code>.uf2</code> sur ce disque. Le Pico redémarre tout seul et le disque disparaît.',
             'Installe <strong>Thonny</strong>, puis Exécuter → Configurer l\'interpréteur → '
             '« MicroPython (Raspberry Pi Pico) », port USB du Pico.',
             'Ou, sans Thonny : installe mpremote (<code>pipx install mpremote</code>, ou <code>uv tool install mpremote</code>), puis <code>mpremote</code> ouvre la console '
             'du Pico (Ctrl+] pour en sortir).',
             'Dans la console, tape <code>print(\'ok\')</code> : la réponse prouve que le flash a marché.'],
         check=['Le même Pico peut servir de banc de test, puis être monté sur la mère, à condition d\'en effacer '
                '<code>main.py</code> avant (voir l\'étape « Pico en place »). Le deuxième Pico H peut être flashé '
                'maintenant aussi.']),
    dict(phase='prep', kind='solder', title='Banc de test : base Pico', figure='banc_base.svg',
         tools=FER + ['Perfboard 50 × 70 mm', 'Fil isolé fin (26 AWG)', 'Pince à dénuder', 'Feutre'],
         parts=[('', 'Barrette femelle 1×20 (support du Pico)', 'SSW-120 ou équivalent', '2'),
                ('', 'Résistance 33 Ω (fusible 5 V, série DIN)', 'celles de R1, MBA02040C3309FC100', '2'),
                ('', 'Barrette mâle 1×7 (sortie vers les postes)', 'barrette sécable 2,54', '1'),
                ('', 'Bouton tactile à LED, 6 × 6 mm', 'E-Switch TL1240YQ ou équivalent', '3'),
                ('', 'Résistance 330 Ω (LED des boutons)', '1/4 W', '3')],
         do=['<strong>Le banc en modules</strong> : une base avec le Pico, et un poste par type de carte (Moses/VU, Input, '
             'FX). La base est reliée à un poste par des fils Dupont femelle-femelle. La carte testée repose LED vers le '
             'haut sur les picots de son poste, sans rien souder sur elle, et ne passe jamais au-dessus du Pico.',
             '<strong>Couleurs</strong>, pour les fils du verso comme pour les Dupont : <strong>rouge</strong> +5 V, '
             '<strong>noir</strong> GND, <strong>jaune</strong> DIN, <strong>vert</strong> +3V3, <strong>bleu</strong> '
             'les trois ADC (sorties 5, 6, 7 : garde-les dans l\'ordre).',
             '<strong>Repérage</strong> : plaque vue côté composants, marque au feutre le trou du coin haut gauche : '
             'c\'est (1, 1). Colonnes vers la droite, rangées vers le bas.',
             'Pose les pièces : <ul>' + ''.join(f'<li>{t}</li>' for t in bench.placements(bench.BASE)) + '</ul>',
             'Soude-les, puis les liaisons au verso, en fil isolé (elles peuvent se croiser) : '
             + bench.wiring_table(bench.BASE),
             '<strong>Les boutons</strong> ◀ ▶ ● pilotent le firmware du banc, sans PC. Sur chacun : deux pattes de '
             'contact <strong>en diagonale</strong> (deux pattes du même côté peuvent être reliées en permanence), et la '
             'LED, <strong>patte longue = anode (+)</strong>, patte courte = cathode (−). Soude la 330 Ω sur la patte '
             'longue, puis : ' + bench.button_table(bench.BASE),
             'Écris sur la plaque, à côté de la sortie : « 1 +5V ».',
             'La 33 Ω du 5 V sert de fusible : une carte posée de travers mettrait le 5 V sur sa masse ; elle limite le '
             'courant à ≈ 150 mA. En marche normale (une LED à faible niveau) sa chute est négligeable.'],
         check=['Sans Pico, au multimètre : aucune continuité entre deux broches voisines de la sortie.',
                'Chaque bouton, entre sa broche de contact et le GND : ouvert au repos, fermé quand on appuie.',
                'Pico en place, USB branché : ≈ 5 V entre les sorties 1 et 2, ≈ 3,3 V entre 4 et 2.']),
    dict(phase='prep', kind='solder', title='Banc de test : poste Moses / VU', figure='banc_moses.svg',
         tools=FER + ['Perfboard 70 × 90 mm', 'Fil isolé fin (26 AWG)', 'Feutre'],
         parts=[('', 'Barrette mâle 2×8 (ou deux 1×8 côte à côte), picots debout', 'barrette sécable 2,54', '1'),
                ('', 'Barrette mâle 1×7 (entrée)', 'barrette sécable 2,54', '1')],
         do=['Pose les pièces : <ul>' + ''.join(f'<li>{t}</li>' for t in bench.placements(bench.POST_MV)) + '</ul>',
             'Liaisons au verso : ' + bench.wiring_table(bench.POST_MV),
             'Entoure au feutre le picot de J1-1 : c\'est là que va la pastille carrée de la carte.',
             '<strong>Moses</strong> : posée telle quelle, son bord gauche contre le bord gauche de la plaque ; elle '
             'dépasse de 8 mm en haut. <strong>VU</strong> : même poste, tournée d\'un quart de tour pour que la '
             'pastille carrée de son J1 tombe sur le picot entouré ; elle dépasse d\'environ 6 cm en bas de la plaque.',
             'Les entrées 4 à 7 (3V3 et curseurs) ne servent qu\'à lire les pots, une fois soudés '
             '(<code>test_pots_banc.py</code>, ci-dessous).'],
         check=['Relié à la base par 7 Dupont femelle-femelle, sortie 1 → entrée 1, etc. : ≈ 5 V entre J1-1 et J1-9.'],
         script='test_pots_banc.py'),
    dict(phase='prep', kind='solder', title='Banc de test : poste Input', figure='banc_input.svg',
         tools=FER + ['Perfboard 30 × 70 mm', 'Fil isolé fin (26 AWG)', 'Feutre'],
         parts=[('', 'Barrette mâle 2×6, picots debout', 'barrette sécable 2,54', '1'),
                ('', 'Barrette mâle 1×3 (entrée)', 'barrette sécable 2,54', '1')],
         do=['Pose les pièces : <ul>' + ''.join(f'<li>{t}</li>' for t in bench.placements(bench.POST_IN)) + '</ul>',
             'Liaisons au verso : ' + bench.wiring_table(bench.POST_IN),
             'Entoure au feutre le picot de J1-1.',
             'L\'Input (148 mm) dépasse de 11 cm en haut du poste : elle repose en biais sur la table, ce qui appuie '
             'les picots dans les trous.'],
         check=['Relié à la base par 3 Dupont (sorties 1 à 3) : ≈ 5 V entre J1-9 et J1-12.']),
    dict(phase='prep', kind='solder', title='Banc de test : poste FX', figure='banc_fx.svg',
         tools=FER + ['Perfboard 30 × 70 mm', 'Fil isolé fin (26 AWG)', 'Feutre'],
         parts=[('', 'Barrette mâle 2×6, picots debout', 'barrette sécable 2,54', '1'),
                ('', 'Barrette mâle 1×3 (entrée)', 'barrette sécable 2,54', '1')],
         do=['Pose les pièces : <ul>' + ''.join(f'<li>{t}</li>' for t in bench.placements(bench.POST_FX)) + '</ul>',
             'Liaisons au verso : ' + bench.wiring_table(bench.POST_FX),
             'Entoure au feutre le picot de J1-1. La carte FX couvre presque toute la plaque et dépasse de 2 mm à '
             'gauche : l\'entrée est en colonne 10, juste à côté de son bord.'],
         check=['Relié à la base par 3 Dupont : ≈ 5 V entre J1-6 et J1-9.']),
    dict(phase='prep', kind='flash', title='Installer le firmware du banc',
         tools=['Base Pico du banc de test', 'Ordinateur avec Thonny ou mpremote', 'Câble USB du Pico'],
         do=['Une seule fois : enregistre le script ci-dessous sur le Pico <strong>sous le nom <code>main.py</code></strong> '
             '(Thonny : Fichier → Enregistrer sous → Raspberry Pi Pico), ou avec mpremote (commandes sous le script). '
             'Un fichier <code>main.py</code> démarre tout seul à chaque mise sous tension : le banc marche ensuite '
             'sur un simple chargeur USB.',
             'Écris au feutre le <strong>numéro de test</strong> au dos de chaque carte : <strong>1</strong> Moses, '
             '<strong>2</strong> VU, <strong>3</strong> Input et FX.',
             '<strong>Au repos</strong>, la LED de ● clignote autant de fois que le numéro du test choisi, puis marque une '
             'seconde de pause. <strong>◀ / ▶</strong> changent de test (de 3, ▶ revient à 1). Le choix est gardé '
             'après débranchement. La LED d\'un bouton reste allumée tant qu\'il est enfoncé.',
             '<strong>Un tour</strong> : choisis le test de la carte, pose-la LED vers le haut sur son poste (pastille '
             'carrée de J1 sur le picot entouré), appuie sur <strong>●</strong> en tenant légèrement la carte. Pendant le '
             'test, ● reste allumée et ◀ ▶ clignotent ; à la fin, le comptage reprend. ● relance le même test : '
             'pratique pour une série de cartes identiques.',
             'Retire toujours la carte du poste avant de changer de poste ou de débrancher des fils.',
             'Sans boutons : <code>test_led.py</code> (étape « Moses : contrôle et test des LED ») fait le même test '
             'depuis un PC, <code>N</code> réglé dans le fichier.'],
         warn=['<strong>Ce Pico ira peut-être ensuite sur la mère : efface d\'abord <code>main.py</code></strong> '
               '(<code>mpremote rm :main.py</code>). Sinon il démarre tout seul sur la mère et met en sortie GP19 et GP21, '
               'qui y sont reliés aux toggles KILL 1 et 3 : un toggle fermé les court-circuite au GND.'],
         check=['Au branchement, ● clignote le numéro du dernier test choisi ; ◀ et ▶ le changent.',
                'La première LED qui reste éteinte désigne la panne : elle-même (soudure, sens), ou la sortie DOUT de la '
                'précédente. Une seule couleur fausse sur une LED : un canal mal soudé.'],
         script='main.py'),

    # ------------------------------------------------------------------ cartes JLC
    dict(phase='jlc', kind='test', title='Moses : contrôle et test des LED', board='moses_band_rgb', side='F',
         qty='×4', refs=rng('D', 1, 36),
         do=['À la loupe : rien de manquant, aucune LED de travers ni soulevée. Une LED bien soudée est à plat.',
             'Sur le banc, choisis le <strong>test 1</strong> (● clignote une fois).',
             'Pose la carte <strong>LED vers le haut</strong> sur le poste Moses / VU, pastille carrée de J1 sur le '
             'picot entouré : les picots entrent par le verso dans les trous de J1.',
             'Appuie sur ● en appuyant légèrement sur la carte, ou en la tenant un peu en biais, pour que les picots '
             'fassent contact. (Sans boutons : <code>test_led.py</code> ci-dessous avec <code>N = 36</code>.)'],
         check=['Les 36 LED s\'allument en rouge, puis vert, puis bleu.'],
         warn=['Un défaut d\'assemblage se réclame chez JLCPCB, photo à l\'appui, <strong>tant que rien n\'est soudé '
               'sur la carte</strong>. D\'où le test avant le traversant.'],
         script='test_led.py'),
    dict(phase='jlc', kind='test', title='VU : contrôle et test des LED', board='vu_strip_rgb', side='F',
         qty='×2', refs=rng('D', 1, 37),
         do=['Même contrôle à la loupe que les Moses.',
             'Sur le poste Moses / VU, tournée d\'un quart de tour : pastille carrée de J1 sur le picot entouré, '
             '<strong>test 2</strong> (● clignote deux fois), puis ●.'],
         check=['D37 (le témoin Booth) doit s\'allumer aussi, y compris sur la VU qui servira de Master : il est monté '
                'sur les deux, et le firmware le laisse éteint sur Master.']),
    dict(phase='jlc', kind='test', title='Mère : inspection des CMS', tools=['Loupe ou microscope', 'Bonne lumière'], board=MB, side='F', qty='×1',
         refs=rng('U', 101, 109) + ['U302', 'U303', 'D1', 'D2', 'D302', 'F1', 'F301', 'L301'],
         do=['À la loupe, broche par broche : pas de pont de soudure entre les pattes des SOIC (U101–U109, U302, U303).',
             'Repère de broche 1 des CI dans le même sens que la sérigraphie.',
             'Diodes D1, D2, D302 : la bande côté repère de la sérigraphie.'],
         check=['L1 est absente exprès (non montée, R608 la ponte).']),

    # ------------------------------------------------------------------ Input / FX
    dict(phase='inputfx', kind='solder', title='S\'entraîner à la LED à l\'air chaud', tools=AIR + ['Une Input de rab', 'Deux LED WS2812B-2020 de rab'],
         board='input_strip_rgb', side='F', refs=['D1'], qty='1 carte de rab',
         do=['Fais cette séance le jour même où tu soudes les vraies : le sachet ouvert doit être soudé dans les 24 h.',
             'Sur une Input de rab : un point de pâte par pastille, gros comme une tête d\'épingle, LED posée à la '
             'brucelle en la tenant par les côtés.',
             CHAUFFE, CHAUFFE_NOTE,
             '<strong>Oriente-la comme sur la vraie carte</strong> :'] + LED_ORIENT + [
             'Puis entraîne-toi à l\'enlever et à la reposer.',
             'Sans pâte : étamage très léger et bien plat des pastilles (tresse, puis à peine d\'étain sans plomb), '
             'beaucoup de flux, même chauffe.'],
         warn=['Ne jamais appuyer sur la lentille : c\'est un gel souple.',
               '<strong>Jamais d\'étain au plomb sur ces joints</strong> : avec le bismuth de la pâte, il forme un alliage qui fond vers 96 °C et lâche. Retouche avec la même pâte ou du fil sans plomb.']),
    dict(phase='inputfx', kind='solder', title='Input : LED D1', tools=AIR, board='input_strip_rgb', side='F',
         refs=['D1', 'C1'], qty='×4',
         parts=[('D1', 'LED RGB adressable WS2812B-2020-V6', 'LCSC C52917434'),
                ('C1', '100 nF 50 V X7R radial (découplage de la LED)', 'Vishay K104K15X7RF5TL2')],
         do=['Un point de pâte Sn42Bi58 par pastille (4 points, gros comme une tête d\'épingle).'] + LED_ORIENT + [
             CHAUFFE,
             '<strong>Soude aussi C1</strong> (100 nF, entre +5 V et GND, sans sens) : c\'est le découplage de la LED. Sans lui, '
             'elle se réinitialise chaque fois qu\'elle allume son rouge et semble avoir perdu cette couleur.',
             '<strong>Soude la première carte seule, puis teste-la</strong> (étape suivante) avant de poser les autres : '
             'une LED tournée de 180° reste simplement éteinte, sans dommage ; on la refond et on la retourne.'],
         warn=['<strong>Jamais d\'étain au plomb sur ces joints</strong> : avec le bismuth de la pâte, il forme un alliage qui fond vers 96 °C et lâche. Retouche avec la même pâte ou du fil sans plomb.',
               'LED restantes : sachet refermé avec le dessiccant. Au-delà de 24 h, 4 h à 120 °C au four avant '
               'de les utiliser (LED en vrac, hors bande).']),
    dict(phase='inputfx', kind='test', title='Input : test de D1', board='input_strip_rgb', side='F',
         refs=['D1'], qty='×4', tools=['Banc de test : base + poste Input'],
         do=['Base reliée au poste Input (3 Dupont, sorties 1 à 3).',
             'Carte posée LED vers le haut sur le poste, pastille carrée de J1 sur le picot entouré.',
             '<strong>Test 3</strong> (● clignote trois fois), puis ● en appuyant légèrement sur la carte.'],
         check=['D1 s\'allume en rouge, vert puis bleu. Éteinte : elle est sans doute tournée de 180°. Vert et bleu '
                'mais pas de rouge : C1 manque ou est mal soudé (la LED n\'est pas morte).']),
    dict(phase='inputfx', kind='solder', title='Input : condensateurs et R1', board='input_strip_rgb', side='F',
         refs=rng('C', 2, 8) + ['R1'], qty='×4',
         parts=[('C2–C8', '100 nF 50 V X7R radial, pas de 2,54', 'Vishay K104K15X7RF5TL2'),
                ('R1', '33 Ω 0204, montée debout', 'MBA02040C3309FC100')],
         do=['Du plus bas au plus haut : les condensateurs, puis R1 debout.',
             'Couper les pattes au ras après soudure, côté verso.'],
         check=['Aucun sens à respecter : ni les 100 nF céramiques ni la résistance ne sont polarisés.']),
    dict(phase='inputfx', kind='solder', title='Input : connecteur J1 au verso', board='input_strip_rgb', side='B',
         refs=['J1'], qty='×4',
         parts=[('J1', 'Embase IDC 2×6 droite', 'LCSC C9136')],
         do=['L\'embase se pose <strong>au verso</strong>, côté opposé aux pots.',
             'Détrompeur (encoche) dans le sens du dessin de sérigraphie.',
             'Soude d\'abord une broche dans chaque coin, vérifie que l\'embase est bien à plat, puis les autres.']),
    dict(phase='inputfx', kind='solder', title='FX : LED D1', tools=AIR, board='fx_returns_rgb', side='F',
         refs=['D1', 'C1'], qty='×2',
         parts=[('D1', 'LED RGB adressable WS2812B-2020-V6', 'LCSC C52917434'),
                ('C1', '100 nF 50 V X7R radial (découplage de la LED)', 'Vishay K104K15X7RF5TL2')],
         do=['Même méthode et même orientation que sur Input : D1 est posée dans le même sens sur les deux cartes.']
            + LED_ORIENT + ['<strong>Soude aussi C1</strong> (100 nF, entre +5 V et GND, sans sens) : c\'est le découplage de la LED. Sans lui, '
             'elle se réinitialise chaque fois qu\'elle allume son rouge et semble avoir perdu cette couleur.']),
    dict(phase='inputfx', kind='test', title='FX : test de D1', board='fx_returns_rgb', side='F',
         refs=['D1'], qty='×2', tools=['Banc de test : base + poste FX'],
         do=['Base reliée au poste FX (3 Dupont, sorties 1 à 3).',
             'Carte posée LED vers le haut sur le poste, pastille carrée de J1 sur le picot entouré.',
             '<strong>Test 3</strong>, puis ●.'],
         check=['D1 s\'allume en rouge, vert puis bleu. Pas de rouge : C1 manque ou est mal soudé.']),
    dict(phase='inputfx', kind='solder', title='FX : condensateurs, R1 et J1', board='fx_returns_rgb', side='F',
         refs=rng('C', 2, 5) + ['R1', 'J1'], qty='×2',
         parts=[('C2–C5', '100 nF 50 V X7R radial', 'Vishay K104K15X7RF5TL2'),
                ('R1', '33 Ω 0204, debout', 'MBA02040C3309FC100'),
                ('J1', 'Embase IDC 2×6 droite, au verso', 'LCSC C9136')],
         do=['Condensateurs, R1 debout, puis J1 au verso (détrompeur selon la sérigraphie).']),

    # ------------------------------------------------------------------ EQ
    dict(phase='eq', kind='solder', title='EQ 3 bandes : condensateurs et JST-PH', board='eq_block', side='F',
         refs=['C1', 'C2', 'C3', 'J1'], qty='×3',
         parts=[('C1–C3', '100 nF 50 V X7R radial', 'Vishay K104K15X7RF5TL2'),
                ('J1', 'Embase JST-PH 5 points, au verso', 'B5B-PH-K-S')],
         do=['Les condensateurs au recto, puis J1 <strong>au verso</strong>.',
             'Les pots ne se soudent pas maintenant : ils attendent la façade.']),
    dict(phase='eq', kind='solder', title='EQ 2 bandes : condensateurs et JST-PH', board='eq_block_2band', side='F',
         refs=['C1', 'C2', 'J1'], qty='×2',
         parts=[('C1–C2', '100 nF 50 V X7R radial', 'Vishay K104K15X7RF5TL2'),
                ('J1', 'Embase JST-PH 5 points, au verso', 'B5B-PH-K-S')],
         do=['Les condensateurs au recto, puis J1 <strong>au verso</strong>. Les pots attendent la façade.'],
         warn=['Brochage différent de l\'EQ 3 bandes : ici la broche 3 est une masse, sur l\'EQ 3 bandes c\'est le '
               'curseur de RV3. Les câbles restent broche à broche, c\'est la mère qui s\'en charge.']),

    # ------------------------------------------------------------------ Moses / VU
    dict(phase='mosesvu', kind='solder', title='Moses : connecteur J1 au verso', board='moses_band_rgb', side='B',
         refs=['J1'], qty='×4',
         parts=[('J1', 'Embase IDC 2×8 droite', 'Würth 61201621621')],
         do=['Au verso, détrompeur dans le sens de la sérigraphie. Une broche par coin, contrôle de planéité, puis le reste.',
             'Pots et toggle KILL : plus tard, façade montée.']),
    dict(phase='mosesvu', kind='solder', title='VU : connecteur J1 au verso', board='vu_strip_rgb', side='B',
         refs=['J1'], qty='×2',
         parts=[('J1', 'Embase IDC 2×8 droite', 'Würth 61201621621')],
         do=['Au verso, détrompeur dans le sens de la sérigraphie. Une broche par coin, contrôle de planéité, puis le reste.',
             'Le pot attend la façade.']),

    # ------------------------------------------------------------------ mère
    dict(phase='mere', kind='solder', title='Mère : condensateur C4', board=MB, side='F', refs=['C4'],
         parts=[('C4', '1000 µF 10 V radial Ø10, pas de 5 mm', 'Panasonic ECA-1AHG102')],
         do=['Commence par la pièce la plus basse de ce lot : C4 est seul de sa hauteur dans son coin.'],
         warn=['<strong>Polarité</strong> : la patte longue (+) dans le trou marqué + ; la bande « − » du boîtier '
               'côté GND (la moitié hachurée du dessin de sérigraphie, à gauche). Le + est à droite, vers L1.']),
    dict(phase='mere', kind='solder', title='Mère : borniers J1 (5 V) et J5 (12 V)', tools=['Fer à souder, panne biseau', 'Étain', 'Flux gel SMD291'], board=MB, side='F',
         refs=['J1', 'J5'],
         parts=[('J1, J5', 'Bornier à vis 2 points, pas de 5,08', 'Phoenix MKDS 1,5/2-5,08 (1729128)')],
         do=['Entrée des fils vers le bord de la carte (voir la vue 3D).',
             'Pastilles larges reliées aux plans : panne biseau, fer bien chaud, laisse la soudure couler dans le trou.']),
    dict(phase='mere', kind='solder', title='Mère : embases IDC 2×8 (Moses, VU)', board=MB, side='F',
         refs=rng('J', 10, 15),
         parts=[('J10–J15', 'Embase IDC 2×8 droite', 'Würth 61201621621')],
         do=['Détrompeur selon la sérigraphie ; le petit triangle marque la broche 1.',
             'Une broche par coin, contrôle de planéité, puis les autres. Les embases portent le nom de leur carte.']),
    dict(phase='mere', kind='solder', title='Mère : embases IDC 2×6 (Input, FX)', board=MB, side='F',
         refs=rng('J', 20, 25),
         parts=[('J20–J25', 'Embase IDC 2×6 droite', 'LCSC C9136')],
         do=['Détrompeur selon la sérigraphie ; le petit triangle marque la broche 1.',
             'Une broche par coin, contrôle de planéité, puis les autres.']),
    dict(phase='mere', kind='solder', title='Mère : embases JST-XH', board=MB, side='F',
         refs=['J2', 'J3', 'J4'] + rng('J', 26, 30),
         parts=[('J3, J4, J26–J30', 'JST-XH 5 points vertical', 'B5B-XH-A'),
                ('J2', 'JST-XH 4 points vertical (Bela, I²C)', 'B4B-XH-A')],
         do=['Le détrompeur du boîtier suit la sérigraphie.',
             'J26–J30 : les EQ ; J3/J4 : les XLR CAN ; J2 : le Bela.']),
    dict(phase='mere', kind='solder', title='Mère : supports du Pico', board=MB, side='F', refs=['U1'],
         parts=[('U1', 'Barrette femelle 1×20, 2,54 mm', 'Samtec SSW-120-01-T-S', '2'),
                ('', 'Pico H (sert de gabarit, retiré après)', 'SC0917', '1')],
         do=['Enfonce les deux barrettes dans les trous de U1, <strong>pose le Pico H dedans</strong>, puis soude les '
             'barrettes : le Pico les tient droites et à l\'entraxe.',
             'Retire le Pico après soudure. Il ne revient qu\'à la première mise sous tension.'],
         check=['USB du Pico vers le bord droit de la carte.']),
    dict(phase='mere', kind='test', title='Mère : contrôle au multimètre, hors tension', tools=['Multimètre'], board=MB, side='F',
         refs=['J1', 'J5', 'C4'],
         do=['Carte nue, rien de branché, multimètre en mode ohmmètre.',
             'Entre + et − de J1 (5 V) : pas de court-circuit. La valeur monte lentement : C4 se charge, c\'est normal.',
             'Entre + et − de J5 (12 V) : pas de court-circuit.',
             'Entre une vis de H1–H4 et le − de J1 : continuité (le châssis est relié au 0 V par ces trous).'],
         check=['Le 3,3 V n\'existe que Pico en place : c\'est le régulateur du Pico qui le fournit.']),

    # ------------------------------------------------------------------ câbles
    dict(phase='cables', kind='cable', title='Nappes 2×8 et 2×6', tools=['Pince à sertir IDC, ou serre-joint et deux cales de bois', 'Multimètre (continuité)', 'Cutter ou ciseaux'],
         parts=[('6 nappes', 'Câble plat 16 voies, 33 cm, femelles IDC 2×8', 'Würth 63911615521CAB + 61201623021'),
                ('6 nappes', 'Câble plat 12 voies, 33 cm, femelles IDC 2×6', 'Würth 63911215521CAB + LCSC C5274609')],
         do=['33 cm, soit trois nappes par mètre de câble : validé sur Input A, la carte la plus éloignée, la mère posée au milieu '
             'du boîtier (sous la limite FX / Moses). Une mère décalée sur le côté demande plus long : sertis d\'abord celle d\'Input A et essaie-la.',
             'Sertis à plat et bien droit : jamais de marteau ni de pince ordinaire, qui serrent en biais.',
             'Sertis les femelles à la pince IDC ou au serre-joint entre deux cales, <strong>le fil rouge sur la broche 1 '
             'aux deux bouts</strong>, et les deux femelles du même côté du câble.'],
         check=['Au multimètre : broche 1 ↔ broche 1, etc., et pas de court-circuit entre deux voisines.']),
    dict(phase='cables', kind='cable', title='Câbles EQ, JST-XH vers JST-PH',
         tools=['Pince à sertir IWISS SN-2549 (kit avec boîtiers et contacts XH)', 'Pince à dénuder', 'Cutter', 'Multimètre (continuité)'],
         parts=[('5 câbles', 'Bande de 5 fils, 33 cm (nappe 10 fils du kit refendue)', 'Kit IWISS', '5'),
                ('J26–J30', 'Boîtier XH 5 points, côté mère (un par câble)', 'Kit IWISS (compatible XHP-5)', '5'),
                ('J26–J30', 'Contact XH', 'Kit IWISS (compatible SXH-001T)', '25'),
                ('EQ', 'Boîtier PH 5 points, côté EQ (un par câble)', 'JST PHR-5 (LCSC C157953)', '5'),
                ('EQ', 'Contact PH', 'JST SPH-002T-P0.5S', '25')],
         figure='sertissage_jst.svg',
         do=['<strong>5 câbles en tout, un par carte EQ.</strong> Chaque câble a <strong>un bout XH</strong> (5 points, branché sur la mère, J26 à J30) et <strong>un bout PH</strong> (5 points, branché sur la carte EQ). Il n\'y a pas de câble XH–XH ni PH–PH : soit 5 boîtiers XH + 25 contacts XH, et 5 boîtiers PH + 25 contacts PH.',
             'Faits maison : les câbles XH vendus tout faits sont trop courts et en 22 AWG, trop gros pour les contacts PH '
             '(24 à 30 AWG). <strong>Entraîne-toi d\'abord sur 2 ou 3 contacts</strong> : il y a de la marge (≈ 100 contacts '
             'PH pour 25, et le kit est plein de contacts XH). Commence par le côté XH, plus gros ; le PH (pas de 2 mm) est minuscule.',
             '<strong>Les fils.</strong> Refends la nappe 10 fils en deux bandes de 5 : petite entaille au cutter entre le 5ᵉ et '
             'le 6ᵉ fil, puis sépare à la main. Coupe 33 cm. À chaque bout, sépare les 5 fils sur ≈ 2 cm, dénude chacun sur '
             '<strong>1,5 à 2 mm</strong> et torsade légèrement les brins.',
             '<strong>Câble de l\'EQ 8k-16k d\'abord</strong> : c\'est la plus éloignée de la mère posée au milieu. Essaie-le '
             'façade en place avant de faire les quatre autres.',
             '<strong>La broche 1, une fois pour toutes.</strong> Un petit triangle moulé sur le côté du boîtier (XH comme PH) '
             'marque en général le trou de la broche 1 : vérifie-le une fois comme suit, puis sers-t\'en de repère. Enfiche un boîtier XH vide sur une embase de la mère (J26–J30) '
             'et fais un point au feutre sur le trou posé sur la broche 1 (pastille carrée, repère de sérigraphie). Pareil avec un '
             'PHR-5 vide sur l\'embase d\'une EQ. Le premier fil de la bande (marron, ou bleu pour la 2ᵉ bande) va dans le trou '
             'marqué, <strong>aux deux bouts</strong>, puis les autres dans l\'ordre (schéma, 3).',
             '<strong>Sertir un contact</strong> (schéma, 1). Détache-le de sa bande au ras. Pose-le dans l\'<strong>empreinte '
             '0,25 / AWG 26-24</strong> (chaque trou est marqué deux fois : mm² d\'un côté, AWG de l\'autre). Le 0,08 / AWG 28-26 '
             '<strong>casse le contact en deux</strong> (essai du 02/11) ; on ne le garde que pour un PH dont le fil glisserait au 0,25. '
             'Pince à cliquet : on serre toujours jusqu\'au bout. ailettes ouvertes vers le creux. <strong>Seules les ailettes B et C entrent dans la '
             'mâchoire</strong> : la douille A et sa languette D dépassent entièrement de la pince, sinon la mâchoire aplatit la '
             'languette et le contact ne se verrouille plus dans le boîtier. Ferme d\'un cran pour le tenir sans l\'écraser, et vérifie '
             'que la limite douille / ailettes est juste au bord de la mâchoire. Glisse le fil par l\'arrière : <strong>le cuivre sous les petites ailettes (B), '
             'l\'isolant sous les grandes (C)</strong>, pas de cuivre dans la douille (A). Serre à fond, jusqu\'à ce que le '
             'cliquet se libère.',
             '<strong>Dans le boîtier</strong> (schéma, 2) : languette d\'arrêt (D) tournée vers le côté des fenêtres. Pousse le '
             'contact au fond, à la brucelles si besoin, jusqu\'au clic. Erreur de trou : soulève la languette par la fenêtre '
             'avec une aiguille et tire le fil.'],
         check=['Chaque contact : languette D toujours relevée, cuivre enroulé sous B, isolant tenu par C, contact bien droit (une « banane » n\'entre pas '
                'dans le boîtier). Tire fort sur le fil : il ne bouge pas.',
                'Tire doucement sur chaque fil une fois le boîtier rempli : aucun contact ne ressort.',
                'Au multimètre en mode bip, une aiguille dans chaque trou : 1 ↔ 1 … 5 ↔ 5, et aucun bip entre deux voisines.']),
    dict(phase='cables', kind='cable', title='Câbles CAN et Bela', tools=FER + ['Pince à dénuder', 'Gaine thermo', 'Pince IWISS SN-2549, boîtiers et contacts XH du kit', 'Fil fin (ou fils de la nappe 10 fils)', 'Fil 22 AWG (≈ 0,33 mm²), noir et rouge'],
         parts=[('2 câbles', 'XH 5 points serti (J3, J4), fils soudés sur les XLR5 ; fils 1 et 4 en 22 AWG', 'Neutrik NC5FD-L-1 (IN), NC5MD-L-1 (OUT)'),
                ('1 câble', 'XH 4 points (J2) vers le Qwiic du Bela', 'Câble Qwiic tout fait (JST SH 1 mm), coupé')],
         figure='cables_can_bela.svg',
         do=['<strong>Trois câbles, un seul bout serti chacun</strong> (schéma). Les deux câbles CAN ont un XH 5 points côté '
             'mère et les fils soudés sur la XLR de l\'autre ; le câble I²C a un XH 4 points côté mère et le Qwiic du Bela.',
             '<strong>CAN, sans croisement</strong> : fil 1 de l\'XH → coupelle 1 de la XLR, … 5 → 5. J3 → XLR5 '
             '<strong>femelle</strong> (CAN IN), J4 → XLR5 <strong>mâle</strong> (CAN OUT), 15–20 cm. Garde les fils 2 et 3 '
             '(CAN_L, CAN_H) côte à côte, comme dans une bande de nappe ; les torsader est un plus, pas une obligation sur 20 cm dans un boîtier en métal.',
             '<strong>Fil 1 (GND) en gros noir et fil 4 (+12 V) en gros rouge, tous deux en 22 AWG</strong> (à ne pas confondre avec le fil 2, rouge fin de la nappe), pas en nappe : ils portent le 12 V des modules suivants, et '
             'F301 laisse passer 2,5 A sans couper, trop pour du 26 AWG. Le 22 AWG est le plus gros que prend un contact XH '
             '(le 16 AWG ne rentre pas) : sertis-le dans l\'empreinte <strong>0,5 / AWG 22-20</strong>. Les fils 2, 3 et 5 restent en nappe.',
             '<strong>Cosse G de chaque XLR → châssis, la mâle comme la femelle.</strong> C\'est la languette marquée G à côté du verrou : elle relie la '
             'coque métallique de la prise au boîtier, pour que le blindage du câble CAN s\'écoule par le châssis dès l\'entrée '
             '(c\'est ce que regarde la CEM). Pour chacune, un fil court (≈ 5 cm, le 22 AWG convient, vert-jaune si tu en as) soudé sur G, cosse '
             'à œil sur la vis de fixation de la XLR ou la vis de masse la plus proche, <strong>sur du métal nu</strong> : '
             'gratte la peinture ou l\'anodisation sous la cosse et mets une rondelle éventail. <strong>Ne relie pas G à la '
             'coupelle 1</strong> : le GND du câble reste sur 1. Les coupelles sont en cercle : suis les numéros moulés à côté de chacune.',
             '<strong>I²C</strong> : le Qwiic (1 mm) est trop petit pour la SN-2549. Prends un câble Qwiic tout fait, coupe-le à '
             'la longueur, sertis un XH 4 points sur les fils libres : noir → 1 (GND), rouge coupé et trou 2 vide, bleu → 3 (SDA), '
             'jaune → 4 (SCL). Le 3,3 V n\'est volontairement pas relié : le Pico et le Bela ont chacun le leur. '
             'Brochage complet : <code>connector_map.csv</code>.',
             '<strong>Côté Bela (Gem Multi), GND est du côté du logo Qwiic</strong>, SCL du côté de l\'inscription I2C, quel que soit le sens où tu tiens la carte. Du logo vers l\'inscription : GND, 3,3 V, SDA, SCL (J4, PCB rev A4). Fiche enfoncée : fil côté logo → trou 1 de J2, trou voisin vide, fil suivant → trou 3, fil côté I2C → trou 4. Si tes fils sont déjà sertis, remplis le boîtier Qwiic vide dans ce même ordre.'],
         check=['Au multimètre en mode bip : trou N de l\'XH ↔ coupelle N de la XLR, et aucun bip entre deux coupelles voisines.',
                'Bela éteint, en mode bip : le fil côté logo Qwiic ↔ une masse du Bela (coque d\'un port USB).'],
         warn=['Ne jamais brancher autre chose qu\'un module OpenPreamp sur ces XLR : la broche 4 porte du 12 V.']),

    # ------------------------------------------------------------------ alim et tests
    dict(phase='power', kind='test', title='Préparer et régler l\'alimentation', tools=['Multimètre', 'Petit tournevis plat (V.ADJ)', 'Fil ≥ 1 mm² rouge et noir', 'Fer à souder', 'Gaine thermo'],
         parts=[('', 'Convertisseur 12 → 5 V 10 A', 'Mean Well SD-50A-5'),
                ('', 'Embase jack d\'alimentation de panneau', 'Switchcraft L722ASH'),
                ('', 'Bloc 12 V 5,5 × 2,1', 'Ledmo 12 V 5 A pour l\'instant, puis Mean Well GST60A12-P1J')],
         do=['Vérifie sur l\'étiquette du bloc que le centre de la fiche est le + ; câble l\'embase en conséquence.',
             'Embase → entrée du SD-50A-5 (et plus tard → J5 de la mère), fils ≥ 1 mm².',
             'Sans rien brancher en sortie : bloc branché, mesure la sortie du SD-50A-5, règle <code>V.ADJ</code> vers '
             '5,1 V.',
             'Débranche le bloc avant de toucher au câblage.'],
         check=['Sortie 5,0–5,2 V à vide. On la reprendra en charge, LED allumées.']),
    dict(phase='power', kind='test', title='Première mise sous tension, sans Pico', tools=['Multimètre', 'Alimentation 5 V (alim de banc 0,3 A ou SD-50A-5 réglé)', 'Fil ≥ 1 mm²'], board=MB, side='F',
         refs=['J1', 'F1', 'D2', 'C4'],
         do=['Pico retiré, aucune nappe.',
             '<strong>Repère le + de J1.</strong> La petite flèche de sérigraphie marque la broche 1, le +5V_IN ; l\'autre borne est le GND. Sous la carte, la pastille de la broche 1 est carrée à coins arrondis, celle du GND est ronde. Le texte « J1 5V IN » est du côté du GND : ce n\'est pas un repère du +.',
             '<strong>Test au multimètre, hors tension</strong>, en mode bip. Borne GND de J1 ↔ un trou de fixation H1 à H4 : ça bipe. Borne côté flèche ↔ le même trou : pas de bip continu (un bip très bref est normal, C4 se charge). Un bip qui dure = court-circuit : ne mets pas sous tension.',
             'Câble en 16 AWG, paire torsadée : <strong>+V du SD-50A-5 → côté flèche</strong>, <strong>−V → l\'autre borne</strong>. Dans le bornier, fil nu torsadé, sans l\'étamer : l\'étain flue sous la vis et le serrage se relâche.',
             'Alimente J1 en 5 V : idéalement l\'alim de banc limitée à 0,3 A ; sinon le SD-50A-5 déjà réglé.',
             'Mesure le 5 V aux bornes de J1, puis sur une broche +5V d\'une embase IDC (broche 1 de J10).'],
         check=['5 V partout, courant quasi nul, rien ne chauffe (touche F1 et D2 du doigt).']),
    dict(phase='power', kind='flash', title='Pico en place, script de test de la mère', tools=MERE + ['Multimètre'], board=MB, side='F',
         refs=['U1'],
         do=['<strong>Avant de l\'insérer : efface <code>main.py</code> du Pico</strong> s\'il a servi au banc (Thonny : '
             'Afficher → Fichiers, clic droit sur <code>main.py</code> → Supprimer ; ou <code>mpremote rm :main.py</code>).',
             'Coupe, insère le Pico (USB vers le bord droit), rallume.',
             'Branche le Pico en USB à l\'ordinateur (il peut rester alimenté par l\'USB : D1 empêche le retour vers '
             'la carte).',
             'Dans Thonny, enregistre <code>test_mere.py</code> sur le Pico et lance-le (F5). Avec mpremote : '
             'les deux commandes sous le script.',
             'Tape <code>alim()</code>.'],
         check=['Au multimètre : 5,0–5,2 V aux bornes de J1, ≈ 3,3 V sur la broche 5 d\'une embase 2×8. '
                '<code>alim()</code> lit à peu près la même tension, à ±3 % : elle ne donne qu\'un ordre de grandeur.'],
         script='test_mere.py'),
    dict(phase='power', kind='test', title='Tester les chaînes LED par la mère', tools=MERE + ['Nappes 2×8 et 2×6', 'Multimètre'], board=MB, side='F',
         refs=rng('J', 10, 15) + rng('J', 20, 25),
         do=['Branche <strong>une seule</strong> carte à la fois par sa nappe, puis tape la commande correspondante :',
             '<table><tr><th>carte</th><th>embase</th><th>commande</th></tr>'
             '<tr><td>Moses 1 à 4</td><td>J10, J11, J12, J13</td><td><code>leds(\'moses1\')</code> … '
             '<code>leds(\'moses4\')</code></td></tr>'
             '<tr><td>VU Master</td><td>J14</td><td><code>leds(\'master\')</code></td></tr>'
             '<tr><td>VU Booth + témoins</td><td>J15, puis J20–J25</td><td><code>leds(\'booth\')</code></td></tr></table>',
             'Les témoins d\'Input et de FX sont chaînés derrière la VU Booth : Booth, Input A, B, C, D, FX A, FX B. '
             'Branche-les dans cet ordre, la chaîne s\'arrête à la première carte absente.',
             '<strong>Sur J14 et J15, une VU seulement, jamais une Moses</strong> : les embases sont identiques, mais leurs '
             'broches 12 à 16 sont à la masse. Une Moses peut y mettre le 3,3 V en court-circuit à travers ses pots, et '
             '<code>alim()</code> lit alors une tension fausse (≈ 8 V constatés). Vérifie le repère sérigraphié avant de rallumer.'],
         check=['Chaque LED de chaque carte s\'allume en rouge, vert, bleu.',
                'Reprends la sortie du SD-50A-5 avec une carte allumée : toujours ≈ 5,1 V.'],
         script='test_mere.py'),
    dict(phase='power', kind='test', title='Tester la détection CAN', tools=MERE + ['Câble DMX 5 broches'], board=MB, side='F', refs=['J3', 'J4', 'U303'],
         do=['Les XLR5 câblées sur J3/J4, tape <code>can()</code> sans câble : les deux ports se disent vides '
             '(terminés).',
             'Branche un câble DMX 5 broches sur CAN IN, relance <code>can()</code> : IN passe à « câble présent ». '
             'Même chose sur OUT.'],
         script='test_mere.py'),

    # ------------------------------------------------------------------ façade
    dict(phase='facade', kind='meca', title='Préparer la façade', tools=['Façade', 'Vis DIN 7991 M3', 'Rondelles M3', 'Écrous M3', 'Tournevis', 'Multimètre'],
         do=['Vis de boîtier : DIN 7991 M3 par l\'avant, rondelle M3 + écrou M3 derrière la bride (les trous de la '
             'première série sont à Ø3,4).',
             'L\'anodisation est masquée autour des vis : vérifie au multimètre la continuité façade ↔ boîtier.'],
         check=['Les supports de guide de lumière (×7) et les baffles VU sont imprimés.']),
    dict(phase='facade', kind='meca', title='Baffles VU sur Moses et VU', tools=['Baffles VU imprimés (×6)', 'Vis M2 × 8 tête bombée (×12)', 'Tournevis cruciforme fin'], board='moses_band_rgb', side='B',
         refs=['MH1', 'MH2'], qty='×4 Moses + ×2 VU',
         do=['Vis M2 × 8 tête bombée, par le <strong>dessous</strong> du PCB, à travers MH1/MH2, dans le baffle '
             '(<code>vu_baffle/README.md</code>).',
             'Avant la façade : une fois la carte en place, plus d\'accès.']),
    dict(phase='facade', kind='meca', title='Guides de lumière (Input, FX, Booth)', tools=['Supports de guide imprimés (×7)', 'Jonc PMMA Ø2', 'Cutter fin ou scie', 'Vis M2 × 6 tête bombée (×7)', 'Tournevis cruciforme fin'], board='input_strip_rgb', side='B',
         refs=['LG1'], qty='×4 Input + ×2 FX + VU Booth',
         do=['Jonc PMMA Ø2 coupé à 12,1 mm (11,9 mm sur les supports imprimés en FDM), enfoncé dans le support '
             'jusqu\'en butée.',
             'Vis M2 × 6 tête bombée, sans rondelle, par le dessous du PCB à travers LG1 '
             '(<code>light_guide/README.md</code>).']),
    dict(phase='facade', kind='meca', title='Moses : pots et toggle KILL', tools=['Façade'] + FER + ['Clé de 12 ou pince pour les écrous M9'], board='moses_band_rgb', side='F',
         refs=rng('RV', 1, 5) + ['SW1'], qty='×4',
         parts=[('RV1–RV5', 'Pot 10 kΩ lin <strong>sans cran</strong>', 'Alps RK09L1140A2U'),
                ('SW1', 'Toggle KILL + écrou AT503M + rondelle frein AT508', 'NKK MN11B2B1W03')],
         do=['Insère les pots (broches au sud, ergot dans l\'encoche du trou) et le toggle <strong>sans les souder'
             '</strong>.',
             'Présente la carte sous la façade, visse écrous et rondelles à la main.',
             'Toggle : rondelle frein sur l\'épaulement, écrou AT503M devant. <strong>Pas de contre-écrou AT527M</strong> : '
             'il ne rentre pas sous la façade.',
             'Contrôle que les doublures des baffles entrent dans leurs fenêtres, puis <strong>soude</strong> pots et '
             'toggle dans cette position.']),
    dict(phase='facade', kind='meca', title='VU : pot de niveau', tools=['Façade'] + FER, board='vu_strip_rgb', side='F', refs=['RV1'],
         qty='×2',
         parts=[('RV1', 'Pot 10 kΩ lin sans cran', 'Alps RK09L1140A2U')],
         do=['Même méthode : inséré, carte sous la façade, écrou serré à la main, soudé en place.']),
    dict(phase='facade', kind='meca', title='Input : pots', tools=['Façade'] + FER, board='input_strip_rgb', side='F',
         refs=rng('RV', 1, 6), qty='×4',
         parts=[('RV1, RV5, RV6', 'Pot 10 kΩ lin <strong>sans cran</strong> (gain, sends)', 'Alps RK09L1140A2U'),
                ('RV2, RV3, RV4', 'Pot 10 kΩ lin <strong>à cran central</strong> (bandes ±12 dB)',
                 'Alps RK09L114001T')],
         do=['Attention au mélange : trois à cran (RV2–RV4), trois sans (RV1, RV5, RV6).',
             'Inséré, présenté sous la façade avec son jonc, écrous à la main, soudé.'],
         check=['Le jonc du guide de lumière sort bien de son trou.']),
    dict(phase='facade', kind='meca', title='FX : pots', tools=['Façade'] + FER, board='fx_returns_rgb', side='F', refs=rng('RV', 1, 3),
         qty='×2',
         parts=[('RV1–RV3', 'Pot 10 kΩ lin sans cran', 'Alps RK09L1140A2U')],
         do=['Insérés sans soudure, carte présentée sous la façade avec son jonc, écrous serrés à la main, puis soudés.']),
    dict(phase='facade', kind='meca', title='EQ : pots (ergot coupé)', tools=['Façade'] + FER, board='eq_block', side='F',
         refs=['RV1', 'RV2', 'RV3'], qty='×3 (et ×2 EQ 2 bandes)',
         parts=[('RV1–RV3', 'Pot 10 kΩ lin à cran central', 'Alps RK09L114001T', '9 + 4 pour les EQ 2 bandes')],
         do=['<strong>Coupe d\'abord l\'ergot anti-rotation</strong> à la pince coupante, à ras du flasque : le trou '
             'EQ de la façade est rond, sans encoche. Tenue par plusieurs canons, la carte ne tourne pas.',
             'Puis même méthode : inséré, présenté sous la façade, écrous à la main, soudé.']),
    dict(phase='facade', kind='test', title='Tester les pots et les toggles', tools=MERE + ['Toutes les nappes et les 5 câbles EQ'], board=MB, side='F',
         refs=rng('J', 10, 15) + rng('J', 20, 30),
         do=['Toutes les nappes et les câbles EQ branchés, le Pico sur la mère, <code>test_mere.py</code> lancé.',
             'Tape <code>pots()</code> puis tourne chaque bouton : son nom s\'affiche avec sa position en %. Vérifie '
             'que c\'est le bon nom et qu\'il va de 0 à 100.',
             'Tape <code>toggles()</code> et bascule chaque KILL.'],
         check=['65 pots : 64 par les multiplexeurs + le pot de la VU Booth en direct.',
                'Un nom faux : nappe branchée sur la mauvaise embase. Rien ne bouge : nappe à l\'envers ou soudure.'],
         script='test_mere.py'),
    dict(phase='facade', kind='meca', title='Boutons', tools=['Boutons Tongxuan et trou en D', 'Clé Allen des vis de boutons', 'Scie à métaux ou disque (axes)', 'Pied à coulisse'],
         do=['Avant de tous les monter : sur un pot au cran central, vérifie où pointe le triangle du Tongxuan (vis '
             'sur le méplat) ; il doit pointer vers le haut.',
             'Mesure la hauteur bouton posé ; les axes devront peut-être être raccourcis de 2–3 mm (Tongxuan) ou '
             '≈ 5 mm (trou en D de l\'EQ).',
             'Boutons à vis : la vis sur le méplat. EQ : boutons à trou en D 9,5 × 11.']),

    # ------------------------------------------------------------------ boîtier
    dict(phase='boitier', kind='meca', title='Mère et alimentation dans le boîtier', tools=['Boîtier Sintron', 'Entretoises laiton M3 × 10 F-F', 'Vis M3 × 6 ISO 7380', 'Rondelles éventail M3', 'Tournevis', 'Multimètre', 'Colliers ou bride pour les nappes'], board=MB, side='F',
         refs=['H1', 'H2', 'H3', 'H4'],
         do=['Mère sur entretoises laiton M3 × 10, vis M3 × 6 et rondelles éventail : le contact vis ↔ tôle relie le '
             'châssis au 0 V.',
             'SD-50A-5 fixé au fond. Embase L722ASH au dos.',
             'Sortie 5 V du SD-50A-5 : deux paires en étoile depuis ses bornes, l\'une vers J1, l\'autre vers le Bela. '
             '12 V de l\'embase vers J5.',
             'Plaque les nappes contre la tôle et bride-les.'],
         check=['Façade, fond et capot au même potentiel : continuité au multimètre.']),
    dict(phase='boitier', kind='flash', title='Bela : logiciel', tools=['Mac', 'Câble USB-C du Bela', 'Câble I²C J2 ↔ Bela'],
         do=['Ton Bela actuel tourne déjà : rien à reflasher.',
             'Pour un nouveau Bela : image Bela officielle sur la carte SD, puis depuis le Mac '
             '<code>nexus-utils/provision-bela.sh root@bela.local</code> (noyau temps réel, scripts, réglages), '
             'compilation du moteur sur la carte et <code>./deploy-webapp.sh</code>.',
             'Branche le câble I²C J2 ↔ Bela, et le 5 V.'],
         check=['La webapp répond sur <code>http://bela.local:8080</code>.'],
         warn=['Le firmware définitif du Pico (lecture des pots, VU pilotés par le moteur, liaison I²C avec le Bela) '
               'n\'existe pas encore : d\'ici là le Pico garde MicroPython et <code>test_mere.py</code>.']),
]
