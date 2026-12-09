# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Generate the simplified STEP models that the nexus boards were missing.

Without these the parts are invisible in the KiCad 3D view and, more importantly, absent from
the MCAD (Fusion) assembly where enclosure / baffle / light-guide clearances are checked.
Envelopes come from the datasheets cited per part; internal detail is not modelled.

  LED_WS2812B-2020_PLCC4_2.0x2.0mm.step   (stock footprint LED_SMD:..., KiCad 10 ships no STEP)
      Worldsemi WS2812B-2020-V6, datasheet p.2 (LCSC C52917434): TOP-VIEW, 2.2 x 2.0 mm, 0.84 mm
      tall ; modelled as the full 2.2 x 2.0 x 0.84 box (conservative for the baffle clearance check).
      Pin 1 (DOUT) at footprint (-0.915, -0.55), the JLCPCB/EasyEDA orientation.
  L_CommonMode_TDK_ACT45B.step            (nexus footprint of the same name)
      TDK ACT45B (cmf_automotive_signal_act45b_en): 4.5 x 3.2 x 2.8 mm.
  Fuse_2920_7451Metric.step                (stock KiCad footprint, KiCad 10 ships no STEP)
      7.4 x 5.1 mm, 1.6 mm = the tallest fitted part (Littelfuse 2920L500/16, F1, 1.60 max);
      the SMD2920P250TF on F301 is thinner, so this is a conservative envelope.
  L_Bourns-SRN8040_8x8.15mm.step           (stock KiCad footprint, KiCad 10 ships no STEP)
      Bourns SRN8040: 8.0 x 8.15 x 4.0 mm.

Frame = KiCad footprint frame (no offset/rotate needed): origin at the footprint origin on the
board top face, +Z up, +Y = KiCad 3D "up" = footprint -y. Stock-footprint models are wired in
by model_overrides.py.

Run with any Python that has cadquery:  python gen_smd_3d_models.py
"""
import os

import cadquery as cq

OUT_DIR = os.path.join(os.path.dirname(__file__), '..', '3dmodels')

BLACK = cq.Color(0.10, 0.10, 0.10)
FERRITE = cq.Color(0.22, 0.22, 0.24)
TIN = cq.Color(0.82, 0.82, 0.84)
GOLD = cq.Color(0.85, 0.68, 0.25)
WHITE_PCB = cq.Color(0.92, 0.92, 0.88)
LENS = cq.Color(0.95, 0.95, 0.95, 0.75)
PIN1 = cq.Color(0.10, 0.75, 0.20)


def box(x, y, z, cx=0.0, cy=0.0, z0=0.0):
    return cq.Workplane('XY').box(x, y, z, centered=(True, True, False)).translate((cx, cy, z0))


def save(asm, name):
    path = os.path.abspath(os.path.join(OUT_DIR, name))
    asm.export(path)
    print('wrote', path)


def led_ws2812b_2020():
    """Top view : the emitting face is the top of the box. Footprint -y = model +y."""
    L, W, H = 2.2, 2.0, 0.84
    pads = cq.Workplane('XY')
    for sx in (-1, 1):
        for sy in (-1, 1):
            pads = pads.union(box(0.3, 0.6, 0.28, sx * (L / 2 - 0.15), sy * 0.55))
    asm = (cq.Assembly(name='WS2812B-2020')
           .add(box(L, W, H).cut(pads), name='body', color=WHITE_PCB)
           .add(pads, name='terminals', color=GOLD)
           .add(box(1.4, 1.2, 0.02, 0, 0, H), name='lens', color=LENS)
           # pin 1 (DOUT) = footprint (-0.915, -0.55) = model (-0.915, +0.55)
           .add(box(0.25, 0.25, 0.02, -0.85, 0.75, H), name='pin1', color=PIN1))
    save(asm, 'LED_WS2812B-2020_PLCC4_2.0x2.0mm.step')


def cmc_act45b():
    asm = (cq.Assembly(name='TDK_ACT45B')
           .add(box(3.6, 3.2, 2.8), name='core', color=FERRITE))
    for i, (x, y) in enumerate(((-2.0, 0.9), (-2.0, -0.9), (2.0, -0.9), (2.0, 0.9))):
        asm.add(box(0.5, 1.2, 0.8, x, y), name=f'terminal{i + 1}', color=TIN)
    save(asm, 'L_CommonMode_TDK_ACT45B.step')


def fuse_2920():
    L, W, H, CAP = 7.4, 5.1, 1.6, 0.8
    asm = (cq.Assembly(name='Fuse_2920')
           .add(box(L - 2 * CAP, W, H), name='body', color=cq.Color(0.15, 0.30, 0.18)))
    for sx in (-1, 1):
        asm.add(box(CAP, W, H, sx * (L / 2 - CAP / 2)), name=f'end{"LR"[sx > 0]}', color=TIN)
    save(asm, 'Fuse_2920_7451Metric.step')


def inductor_srn8040():
    L, W, H = 8.0, 8.15, 4.0
    body = box(L, W, H).edges('|Z').fillet(0.8)
    asm = cq.Assembly(name='Bourns_SRN8040').add(body, name='body', color=FERRITE)
    for sx in (-1, 1):
        asm.add(box(1.6, 6.0, 0.3, sx * 2.8), name=f'electrode{"LR"[sx > 0]}', color=TIN)
    save(asm, 'L_Bourns-SRN8040_8x8.15mm.step')


if __name__ == '__main__':
    led_ws2812b_2020()
    cmc_act45b()
    fuse_2920()
    inductor_srn8040()
