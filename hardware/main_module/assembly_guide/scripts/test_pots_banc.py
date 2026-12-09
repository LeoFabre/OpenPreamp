# SPDX-License-Identifier: PolyForm-Shield-1.0.0
# Lecture des pots d'une Moses ou d'une VU posée sur le poste Moses / VU du banc (pots soudés).
# Le poste relie J1-5 au 3V3 du Pico et les curseurs J1-11, 13, 15 aux ADC GP26, 27, 28 :
# Moses : RV1, RV3, RV5 ; VU : RV1 seul (13 et 15 sont à la masse sur la VU, ils lisent 0 %).
# Tourne un bouton : sa valeur s'affiche. Ctrl+C pour sortir.
import time
from machine import ADC

voies = (('J1-11 (RV1)', ADC(26)), ('J1-13 (RV3)', ADC(27)), ('J1-15 (RV5)', ADC(28)))
avant = [None] * 3
while True:
    for k, (nom, adc) in enumerate(voies):
        v = adc.read_u16() * 100 // 65535
        if avant[k] is None or abs(v - avant[k]) >= 2:
            print('%-12s %3d %%' % (nom, v))
            avant[k] = v
    time.sleep_ms(50)
