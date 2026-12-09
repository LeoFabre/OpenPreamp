# SPDX-License-Identifier: PolyForm-Shield-1.0.0
# Tests de la carte mère OpenPreamp, depuis le Pico H monté sur U1 (MicroPython, Thonny).
# Ce n'est PAS le firmware : juste de quoi vérifier le câblage carte par carte.
# Lancer le script (F5), puis taper les commandes dans la console Thonny :
#   alim()            tension du 5 V (SENSE_5V, GP28)
#   leds('moses1')    parcourt une chaîne LED : moses1..moses4, master, booth (booth + 6 témoins)
#   pots()            tourne un bouton : son nom s'affiche (Ctrl+C pour sortir)
#   toggles()         état des 4 KILL (Ctrl+C pour sortir)
#   can()             détection de câble sur les XLR CAN IN / OUT
# Brochage : ctrl_motherboard_smd_reordered/gpio_map.csv et pot_scan_map.csv, FIRMWARE_LED_CHAINS.md.
import time
import neopixel
from machine import ADC, Pin

TIMING = (300, 950, 650, 600)  # WS2812B-2020-V6, ns
LIGNES = {'moses1': (2, 36), 'moses2': (3, 36), 'moses3': (4, 36), 'moses4': (5, 36),
          'master': (9, 37), 'booth': (15, 43)}  # booth : 37 LED de la VU Booth puis Input A..D, FX A, FX B

# Lignes LED basses tant que le 5 V n'est pas confirmé : une DIN à 3,3 V sur une LED non alimentée
# dépasse son maximum absolu.
for gp, _ in LIGNES.values():
    Pin(gp, Pin.OUT, value=0)

_sense = ADC(28)  # pont R501 100 k / R502 10 k


def alim():
    v = _sense.read_u16() / 65535 * 3.3 * 11
    print('5 V mesuré : %.2f V' % v, '(OK)' if v > 4.3 else '(ABSENT : pas de test LED)')
    return v


def leds(nom, niveau=20):
    gp, n = LIGNES[nom]
    if alim() < 4.3:
        return
    np = neopixel.NeoPixel(Pin(gp), n, timing=TIMING)
    for c in ((niveau, 0, 0), (0, niveau, 0), (0, 0, niveau)):
        for i in range(n):
            np.fill((0, 0, 0))
            np[i] = c
            np.write()
            time.sleep(0.08)
    np.fill((0, 0, 0))
    np.write()
    print(nom, ':', n, 'LED parcourues')


# Deux étages de CD4051 : SEL choisit la voie sur U101..U108, SEL2 choisit la carte U1xx sur U109.
_SEL = [Pin(6, Pin.OUT), Pin(7, Pin.OUT), Pin(8, Pin.OUT)]
_SEL2 = [Pin(16, Pin.OUT), Pin(17, Pin.OUT), Pin(18, Pin.OUT)]
_adc = ADC(26)    # POT_ADC0, sortie de U109
_booth = ADC(27)  # POT_BOOTH, pot direct de la VU Booth

NOMS = (['Input A RV%d' % i for i in range(1, 7)] + ['Input B RV%d' % i for i in range(1, 7)]
        + ['Input C RV%d' % i for i in range(1, 7)] + ['Input D RV%d' % i for i in range(1, 7)]
        + ['FX A RV%d' % i for i in range(1, 4)] + ['FX B RV%d' % i for i in range(1, 4)]
        + ['EQ %d' % i for i in range(1, 14)]
        + ['Moses %d RV%d' % (m, i) for m in range(1, 5) for i in range(1, 6)]
        + ['VU Master RV1'])  # ordre de pot_scan_map.csv, index 0..63


def lire(index):
    banc, voie = divmod(index, 8)
    for i in range(3):
        _SEL[i].value((voie >> i) & 1)
        _SEL2[i].value((banc >> i) & 1)
    time.sleep_us(200)
    _adc.read_u16()  # première lecture jetée : le 1 nF de l'entrée se recharge
    return _adc.read_u16() * 100 // 65535


def pots(seuil=3):
    avant = [lire(i) for i in range(64)] + [_booth.read_u16() * 100 // 65535]
    print('Tourne un bouton, Ctrl+C pour sortir. Un pot non branché flotte : ignore-le.')
    while True:
        for i in range(65):
            v = lire(i) if i < 64 else _booth.read_u16() * 100 // 65535
            if abs(v - avant[i]) >= seuil:
                print('%-16s %3d %%' % (NOMS[i] if i < 64 else 'VU Booth RV1', v))
                avant[i] = v
        time.sleep_ms(20)


_TOG = [Pin(gp, Pin.IN, Pin.PULL_UP) for gp in (19, 20, 21, 22)]  # SW1 de Moses 1..4, ferme sur GND


def toggles():
    avant = None
    while True:
        etat = ['fermé' if t.value() == 0 else 'ouvert' for t in _TOG]
        if etat != avant:
            print('KILL Moses 1..4 :', etat)
            avant = etat
        time.sleep_ms(50)


def can():
    for nom, gp in (('CAN IN ', 12), ('CAN OUT', 13)):
        v = Pin(gp, Pin.IN).value()
        print(nom, ': câble présent' if v else ': vide, terminaison 120 ohms en service')


print('test_mere chargé. Commandes : alim() leds(nom) pots() toggles() can()')
alim()
