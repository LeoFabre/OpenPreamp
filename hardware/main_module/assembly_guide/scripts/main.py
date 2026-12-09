# SPDX-License-Identifier: PolyForm-Shield-1.0.0
# Firmware du banc de test, sans PC : enregistré sous main.py sur le Pico de la base, il démarre à chaque mise
# sous tension (chargeur USB ou PC).
#   ◀ / ▶  choisir le test ; la LED de ● clignote N fois, pause d'une seconde, et recommence.
#   La LED d'un bouton s'allume tant qu'on l'appuie : elle prouve que l'appui est vu.
#   ●      lancer : défilé rouge, vert, bleu sur la carte posée ; ● reste allumée, ◀ et ▶ clignotent.
# Tests : 1 = Moses (36 LED), 2 = VU (37), 3 = Input ou FX (1). Le numéro choisi survit à une coupure.
# Câblage : figures/banc_base.svg et l'étape « Banc de test : base Pico » du guide.
import time
import neopixel
from machine import Pin

TESTS = ((36, 'Moses'), (37, 'VU'), (1, 'Input / FX'))
TIMING = (300, 950, 650, 600)  # WS2812B-2020-V6, ns ; celui par défaut de MicroPython met T1L sous le minimum
NIVEAU = 20                    # luminosité du défilé, sur 255
FICHIER = 'banc.txt'           # numéro du dernier test choisi
DEBUG = True                   # journal dans la console (mpremote, ou Thonny) : appuis bruts et validés, tests

din = Pin(0, Pin.OUT, value=0)
BOUTONS = {'prev': Pin(16, Pin.IN, Pin.PULL_UP), 'next': Pin(18, Pin.IN, Pin.PULL_UP),
           'run': Pin(22, Pin.IN, Pin.PULL_UP)}
LEDS = {'prev': Pin(17, Pin.OUT, value=0), 'next': Pin(19, Pin.OUT, value=0), 'run': Pin(21, Pin.OUT, value=0)}
NOMS = {'prev': '◀ GP16', 'next': '▶ GP18', 'run': '● GP22'}


def log(*a):
    if DEBUG:
        print('%8d ms ' % time.ticks_ms(), *a)


def lire_choix():
    try:
        with open(FICHIER) as fh:
            k = int(fh.read())
        return k if 0 <= k < len(TESTS) else 0
    except (OSError, ValueError) as e:
        log('pas de', FICHIER, 'lisible (' + repr(e) + ') : test 1 par défaut')
        return 0


def ecrire_choix(k):
    try:
        with open(FICHIER, 'w') as fh:
            fh.write(str(k))
    except OSError as e:
        log('écriture de', FICHIER, 'impossible :', repr(e))


class Anti:
    """Anti-rebond : un appui compte quand le contact est resté fermé 30 ms."""
    def __init__(self, nom, pin):
        self.nom, self.pin, self.etat, self.depuis, self.vu = nom, pin, 1, 0, False

    def appui(self, t):
        v = self.pin.value()
        if v != self.etat:
            log(NOMS[self.nom], 'brut :', 'fermé (0)' if v == 0 else 'ouvert (1)')
            self.etat, self.depuis, self.vu = v, t, False
        elif v == 0 and not self.vu and time.ticks_diff(t, self.depuis) >= 30:
            self.vu = True
            log(NOMS[self.nom], 'appui validé')
            return True
        return False


def defile(n):
    """Une LED à la fois, rouge puis vert puis bleu ; ● fixe, ◀ et ▶ clignotent pendant ce temps."""
    log('lancement du test', choix + 1, ':', TESTS[choix][1], '-', n, 'LED')
    np = neopixel.NeoPixel(din, n, timing=TIMING)
    LEDS['run'].on()
    for nom, couleur in (('rouge', (NIVEAU, 0, 0)), ('vert', (0, NIVEAU, 0)), ('bleu', (0, 0, NIVEAU))):
        log('  passe', nom)
        for i in range(n):
            np.fill((0, 0, 0))
            np[i] = couleur
            np.write()
            v = (time.ticks_ms() // 250) % 2
            LEDS['prev'].value(v); LEDS['next'].value(v)
            time.sleep_ms(max(150, 1200 // n))  # une LED seule (Input, FX) : 1,2 s par couleur
    np.fill((0, 0, 0))
    np.write()
    for p in LEDS.values():
        p.off()
    log('test fini :', n, 'LED parcourues')


choix = lire_choix()
anti = {k: Anti(k, p) for k, p in BOUTONS.items()}
t0 = time.ticks_ms()  # début du motif de clignotement
log('banc de test démarré ; test choisi :', choix + 1, '(' + TESTS[choix][1] + ')')
log('état des contacts au repos (1 = ouvert, attendu) :',
    ', '.join('%s=%d' % (NOMS[k], p.value()) for k, p in BOUTONS.items()))

while True:
    t = time.ticks_ms()
    for k in ('prev', 'next'):
        if anti[k].appui(t):
            choix = (choix + (1 if k == 'next' else -1)) % len(TESTS)
            ecrire_choix(choix)
            log('test choisi :', choix + 1, '(' + TESTS[choix][1] + ')')
            t0 = time.ticks_ms() + 450  # un temps mort, pour ne pas mêler l'appui au comptage
    for k in ('prev', 'next'):
        LEDS[k].value(1 - BOUTONS[k].value())  # allumée tant que le bouton est enfoncé
    if anti['run'].appui(t):
        defile(TESTS[choix][0])
        while BOUTONS['run'].value() == 0:  # attendre le relâchement : un appui = un test
            time.sleep_ms(10)
        t0 = time.ticks_ms() + 600
    # Motif : N éclats de 200 ms séparés de 300 ms, puis une seconde d'arrêt.
    e = time.ticks_diff(time.ticks_ms(), t0)
    n = choix + 1
    periode = n * 500 + 1000
    if BOUTONS['run'].value() == 0:
        LEDS['run'].on()
    elif e < 0:
        LEDS['run'].off()
    else:
        e %= periode
        LEDS['run'].value(1 if e < n * 500 and e % 500 < 200 else 0)
    time.sleep_ms(5)
