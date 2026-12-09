# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Bloc d'essai des trous pilotes des pattes du baffle VU.

Une rangée de trous verticaux de 1,4 à 2,2 mm (pas 0,1), traversants, imprimés dans le même sens que
les pattes du cadre, avec le diamètre gravé à côté de chaque trou. On y visse la vraie vis du montage :
le bon diamètre est le plus petit où elle entre à la main et tient sans foirer. Reporter la valeur dans
`baffle_pilot_d` (main_module_faceplate.py) puis régénérer avec gen_vu_baffle.py.

    python hardware/main_module/vu_baffle/gen_test_trous.py   ->  test_trous_pilotes.stl
"""
from pathlib import Path

import cadquery as cq

DIAMS = [round(1.4 + 0.1 * i, 1) for i in range(9)]   # 1.4 .. 2.2
PITCH = 7.0          # mm entre trous
THICK = 8.0          # mm : la vis M2 x 8 / ST2,2 x 8 traverse le PCB (1,6) puis ~6,4 mm de plastique
WIDTH = 14.0
HOLE_Y = 2.5         # trous dans la moitié haute, chiffres dans la moitié basse
TEXT_Y = -3.2
TEXT_H = 3.0
ENGRAVE = 0.5

length = PITCH * len(DIAMS) + 3.0
x0 = -PITCH * (len(DIAMS) - 1) / 2

block = (cq.Workplane("XY").box(length, WIDTH, THICK, centered=(True, True, False))
         .edges("|Z").fillet(1.5))
for i, d in enumerate(DIAMS):
    x = x0 + i * PITCH
    block = block.cut(cq.Workplane("XY").center(x, HOLE_Y).circle(d / 2).extrude(THICK))
    label = (cq.Workplane("XY").workplane(offset=THICK - ENGRAVE)
             .center(x, TEXT_Y)
             .text(f"{d:.1f}", TEXT_H, ENGRAVE, kind="bold",
                   halign="center", valign="center"))
    block = block.cut(label)

out = Path(__file__).with_name("test_trous_pilotes.stl")
cq.exporters.export(block, str(out), tolerance=0.01, angularTolerance=0.1)
bb = block.val().BoundingBox()
print(f"{out.name}: {bb.xlen:.1f} x {bb.ylen:.1f} x {bb.zlen:.1f} mm, trous {DIAMS}")
