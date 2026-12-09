# SPDX-License-Identifier: PolyForm-Shield-1.0.0
# Banc de test d'une carte fille seule : Pico H en MicroPython, alimenté par l'USB.
# Câblage : VBUS -> +5V de la carte, GND -> GND, GP0 -> 33 à 470 ohms (une 33 ohms de R1 convient) -> DIN (table de l'étape « banc de test »).
# Allume les LED une par une, en rouge, vert puis bleu, à faible luminosité.
# La première LED qui reste éteinte désigne la panne (elle-même, ou la sortie DOUT de la précédente).
import machine, neopixel, time

N = 36  # 36 sur Moses, 37 sur VU, 1 sur Input et FX

# Timing de la fiche WS2812B-2020-V6 (ns : T0H, T0L, T1H, T1L) — celui par défaut de MicroPython
# met T1L à 450 ns, sous le minimum de 580 de cette LED.
np = neopixel.NeoPixel(machine.Pin(0), N, timing=(300, 950, 650, 600))

for couleur in ((20, 0, 0), (0, 20, 0), (0, 0, 20)):  # rouge, vert, bleu
    for i in range(N):
        np.fill((0, 0, 0))
        np[i] = couleur
        np.write()
        time.sleep(max(0.15, 1.2 / N))  # une LED seule (Input, FX) : 1,2 s par couleur
np.fill((0, 0, 0))
np.write()
print('fini :', N, 'LED parcourues')
