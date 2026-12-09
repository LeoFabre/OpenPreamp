# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Maquette STL de la tole (faceplate_plate.stl) : le DXF de decoupe extrude de plate_t, CadQuery.

    python hardware/main_module/faceplate/export_plate_stl.py [--step]

--step ecrit aussi main_module_faceplate/main_module_faceplate.step, le meme solide, pour un devis
d'usinage ou de tolerie (JLCCNC demande un STEP) ; le marquage voyage a part (export_engrave_dxf.py).

Le DXF (main_module_faceplate/main_module_faceplate_cut.dxf, ecrit par export_cut_dxf.py) est le fichier
de fabrication et la seule definition du contour et des decoupes : l'extruder n'ajoute aucune
geometrie, sauf les fraisages a 90 deg des 4 vis du boitier (box_screw_holes), sur la face avant
(z = plate_t). Remplace l'export Fusion, qui retardait sur le DXF (le STL du 15 juillet n'avait ni les
trous de serrure des pots ni les fenetres actuelles). Seul manque le chanfrein de 0,3 mm
d'ebavurage (hole_front_cham), que le DXF n'exprime pas non plus. Ce n'est PAS un fichier de
fabrication.
"""
import importlib.util
import os
import sys

import cadquery as cq

HERE = os.path.dirname(os.path.abspath(__file__))
DXF = os.path.join(HERE, 'main_module_faceplate', 'main_module_faceplate_cut.dxf')
FP_PY = os.path.join(HERE, 'main_module_faceplate', 'main_module_faceplate.py')
OUT = os.path.join(HERE, 'faceplate_plate.stl')
STEP = os.path.join(HERE, 'main_module_faceplate', 'main_module_faceplate.step')


def main():
    spec = importlib.util.spec_from_file_location('fp', FP_PY)
    panel = importlib.util.module_from_spec(spec); spec.loader.exec_module(panel)
    t = panel.PARAMS['plate_t']
    wires = cq.importers.importDXF(DXF, tol=1e-3).wires().vals()
    outer = max(wires, key=lambda w: cq.Face.makeFromWires(w).Area())
    holes = [w for w in wires if w is not outer]
    face = cq.Face.makeFromWires(outer, holes)
    solid = cq.Solid.extrudeLinear(face, cq.Vector(0, 0, t))
    # Box screws: 90 deg countersink on the FRONT face (z = t), the one feature the DXF cannot carry.
    # The cone runs from the countersink diameter at the face down to the hole, plus 0.01 above.
    p = panel.PARAMS
    rc, rh = p['box_screw_csk_d'] / 2.0, p['box_screw_d'] / 2.0
    for it in panel.box_screw_holes(p):
        cone = cq.Solid.makeCone(rh, rc + 0.01, rc - rh + 0.01,
                                 cq.Vector(it['x'], it['y'], t - (rc - rh)), cq.Vector(0, 0, 1))
        solid = solid.cut(cone)
    plate = cq.Workplane('XY').add(solid)
    cq.exporters.export(plate, OUT, tolerance=0.01, angularTolerance=0.1)
    if '--step' in sys.argv:
        cq.exporters.export(plate, STEP)
    bb = plate.val().BoundingBox()
    print('faceplate_plate.stl : %d decoupes, %.1f x %.1f x %.1f mm, volume %.0f mm3'
          % (len(holes), bb.xlen, bb.ylen, bb.zlen, plate.val().Volume()))


if __name__ == '__main__':
    main()
