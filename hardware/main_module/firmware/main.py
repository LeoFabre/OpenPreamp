# SPDX-License-Identifier: PolyForm-Shield-1.0.0
# Arc-en-ciel sur toutes les LED de la façade, depuis le Pico H de la carte mère (MicroPython).
# Ce n'est PAS le firmware de la control surface : une mire de démonstration / de rodage.
#
# Toutes les barres sont synchronisées : la couleur dépend de la HAUTEUR sur la façade (segment 0 = bas,
# 17 = haut), pas de la position dans la chaîne, et défile vers le haut. LEVEL et GR d'une même carte,
# les 4 Moses, Master et Booth montrent donc la même couleur à la même hauteur au même instant.
# Les témoins (D37 de Booth, Input A..D, FX A, FX B) prennent la couleur du bas des barres.
#
# Flasher (MicroPython déjà sur le Pico ; un UF2 control_surface l'aurait remplacé) :
#   uv run mpremote cp main.py :main.py + reset
#
# Contrat : hardware/main_module/pcb/FIRMWARE_LED_CHAINS.md (lignes, ordre, timing, courant, séquence 5 V).
import time
import neopixel
from machine import ADC, Pin

NIVEAU = 255         # luminosité max d'un canal, sur 255
PERIODE_MS = 4000    # un tour complet de l'arc-en-ciel
ETALEMENT = 1.0      # nombre d'arcs-en-ciel sur la hauteur d'une barre (18 segments)
FIXE = None          # couleur fixe partout (r, g, b) à NIVEAU ; None = arc-en-ciel
COURANT_MAX_A = 4.5  # plafond du contrat ; F1 tient 5 A
MA_PAR_CANAL = 12.0  # WS2812B-2020-V6, canal à 255

TIMING = (300, 950, 650, 600)  # ns (T0H, T0L, T1H, T1L), WS2812B-2020-V6, celui du contrat ; le défaut de MicroPython met T1L sous le minimum
SEGMENTS = 18
STATUT = -1  # pseudo-segment des témoins

# Index de chaîne -> segment visuel (channel_map.csv + assembly_variants.json).
# LEVEL : index 0..17 = segment 0..17 ; GR : index 18..35 = segment 17..0.
_barres = [i for i in range(18)] + [35 - i for i in range(18, 36)]
MOSES = _barres
MASTER = _barres + [None]                                # D37 montée mais laissée noire sur Master
BOOTH = [17 - s for s in _barres] + [STATUT] + [STATUT] * 6  # Booth inversée ; D37 + Input A..D, FX A, FX B

LIGNES = ((2, MOSES), (3, MOSES), (4, MOSES), (5, MOSES), (9, MASTER), (15, BOOTH))

# Avant tout : lignes LED basses. Une DIN à 3,3 V sur une LED non alimentée dépasse son maximum absolu.
_pins = [Pin(gp, Pin.OUT, value=0) for gp, _ in LIGNES]
Pin(10, Pin.OUT, value=1)  # CAN_TX récessif : bas = dominant, bloquerait le bus
Pin(23, Pin.OUT, value=1)  # SMPS en PWM : moins d'ondulation sur la référence de l'ADC

_sense = ADC(28)  # SENSE_5V, pont R501 100 k / R502 10 k


def cinq_volts():
    return _sense.read_u16() * (3.3 * 11 / 65535)


def lignes_basses():
    for p in _pins:
        p.init(Pin.OUT, value=0)


def roue(h):
    """h sur 0..1535 -> (r, g, b) saturé, un ou deux canaux allumés."""
    h %= 1536
    s, x = divmod(h, 256)
    if s == 0:
        return 255, x, 0
    if s == 1:
        return 255 - x, 255, 0
    if s == 2:
        return 0, 255, x
    if s == 3:
        return 0, 255 - x, 255
    if s == 4:
        return x, 0, 255
    return 255, 0, 255 - x


# Nombre de LED par segment visuel, pour estimer le courant sans parcourir les 224 LED.
_compte = {}
for _, carte in LIGNES:
    for s in carte:
        if s is not None:
            _compte[s] = _compte.get(s, 0) + 1

strips = [(neopixel.NeoPixel(_pins[k], len(carte), timing=TIMING), carte) for k, (_, carte) in enumerate(LIGNES)]
NOIR = (0, 0, 0)


def ecrire(couleurs):
    for np, carte in strips:
        for i, s in enumerate(carte):
            np[i] = NOIR if s is None else couleurs[s]
        np.write()


def trame(t_ms):
    base = (t_ms % PERIODE_MS) * 1536 // PERIODE_MS
    pas = int(1536 * ETALEMENT / SEGMENTS)
    if FIXE:
        brut = {s: FIXE for s in range(SEGMENTS)}
    else:
        brut = {s: roue(base - s * pas) for s in range(SEGMENTS)}  # moins : les couleurs montent
    brut[STATUT] = brut[0]
    # Plafond de courant : Σ (R+G+B)/255 × 12 mA sur toute la trame, à NIVEAU.
    somme = sum(sum(c) * _compte[s] for s, c in brut.items())
    courant = somme * NIVEAU / 255 / 255 * MA_PAR_CANAL / 1000
    niveau = NIVEAU if courant <= COURANT_MAX_A else int(NIVEAU * COURANT_MAX_A / courant)
    return {s: (r * niveau // 255, g * niveau // 255, b * niveau // 255) for s, (r, g, b) in brut.items()}, courant


print('arc-en-ciel : attente du 5 V (SENSE_5V > 4,3 V)')
alimente = False
dernier_log = 0
while True:
    v = cinq_volts()
    if not alimente:
        if v > 4.3:
            alimente = True
            ecrire({s: NOIR for s in _compte})  # trame noire d'abord : pas de reset documenté à la mise sous tension
            print('5 V présent (%.2f V) : départ' % v)
        else:
            time.sleep_ms(50)
            continue
    elif v < 4.2:
        alimente = False
        lignes_basses()
        print('5 V perdu (%.2f V) : lignes basses' % v)
        continue

    t = time.ticks_ms()
    couleurs, courant = trame(t)
    ecrire(couleurs)
    if time.ticks_diff(t, dernier_log) > 5000:
        dernier_log = t
        print('5 V %.2f V, courant LED estimé %.2f A à pleine consigne' % (v, courant))
    time.sleep_ms(10)
