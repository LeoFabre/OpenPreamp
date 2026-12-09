# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Generate the 3D model of the Moses KILL toggle, NKK MN11B2B1W03, as a STEP file.

NKK publishes no STEP for this exact variant that we could vendor (the repo carried the
B3 / solder-lug MN11B2B3W01 one, whose 18 mm splashproof flange sits 9.4-11.4 mm above the
PCB and would cut straight through the faceplate in an MCAD assembly). This model is built
from the NKK Series M datasheet (toggle_M.pdf, pages A58 / A60 / A61 / A62):

  MN11  SPST ON-NONE-OFF, terminals 2 and 3 only (no terminal 1)
  B2    .689" (17.5 mm) large bat, 6.0 mm tip, 25 deg throw
  B1    .472" (12.0 mm) M12 P1 threaded bushing with keyway, NO flange
  W     silver contacts
  03    .250" (6.35 mm) straight PC terminals, 1.17 x 0.8 mm, 4.7 mm pitch
  body  7.9 (across) x 13.0 (along the terminal line) x 9.4 mm deep

Frame: KiCad footprint frame, so the footprint needs NO offset/rotate. Origin = bushing axis
at the PCB top face, +Z towards the faceplate, +Y = KiCad 3D "up" = footprint -y. Terminal 2
(common) is on the axis, terminal 3 at footprint (0, -4.7) i.e. model (0, +4.7).

Stack-up, read from the faceplate generator's PARAMS (pcb_gap = 10.0, plate_t = 3.0 since
2026-10-03): body seated on the PCB (z 0 .. 9.4), AT508 lockwasher on the body shoulder
(9.4 .. 9.9), panel back face at 10.0, AT503M hex face nut on the panel front (13.0 .. 15.4) --
the 11 mm bushing still leaves 5 mm of thread past the nut. The AT527M backup nut (2.0 mm)
is deliberately NOT fitted: it does not fit in the 0.6 mm between body and panel.

Approximations (cosmetic only): bushing length 11.0 mm (datasheet does not dimension it for
B1; matched to the measured B3 STEP), keyway and threads not modelled, bat drawn straight at
its 12.5 deg rest angle.

Run with any Python that has cadquery:  python gen_toggle_mn11_step.py
"""
import importlib.util
import math
import os

import cadquery as cq

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, '..', '3dmodels', 'MN11B2B1W03.step')
FP_PY = os.path.join(HERE, '..', '..', '..', 'main_module', 'faceplate', 'main_module_faceplate',
                     'main_module_faceplate.py')
_spec = importlib.util.spec_from_file_location('fp', FP_PY)
_fp = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(_fp)

BODY_X, BODY_Y, BODY_Z = 7.9, 13.0, 9.4
TERM_PITCH = 4.7
TERM_W, TERM_T, TERM_L = 1.17, 0.8, 6.35
BUSH_D, BUSH_L = 12.0, 11.0
WASHER_OD, WASHER_ID, WASHER_T = 15.8, 12.1, 0.5
PANEL_FRONT_Z = _fp.PARAMS['pcb_gap'] + _fp.PARAMS['plate_t']     # 13.0
NUT_AF, NUT_FLANGE_D, NUT_T = 14.3, 16.0, 2.4
BAT_L, BAT_TIP_D, BAT_BASE_D = 17.5, 6.0, 3.0
BAT_TILT_DEG = 12.5                # half of the 25 deg throw


def body():
    return cq.Workplane('XY').box(BODY_X, BODY_Y, BODY_Z, centered=(True, True, False))


def terminals():
    pins = cq.Workplane('XY')
    for y in (0.0, TERM_PITCH):     # terminal 2 on the axis, terminal 3 at +4.7 (model Y)
        pins = pins.union(
            cq.Workplane('XY').center(0, y)
            .box(TERM_W, TERM_T, TERM_L, centered=(True, True, False))
            .translate((0, 0, -TERM_L)))
    return pins


def bushing():
    return (cq.Workplane('XY').workplane(offset=BODY_Z)
            .circle(BUSH_D / 2).extrude(BUSH_L))


def lockwasher():
    return (cq.Workplane('XY').workplane(offset=BODY_Z)
            .circle(WASHER_OD / 2).circle(WASHER_ID / 2).extrude(WASHER_T))


def face_nut():
    hexa = (cq.Workplane('XY').workplane(offset=PANEL_FRONT_Z)
            .polygon(6, NUT_AF / math.cos(math.radians(30))).extrude(NUT_T))
    bore = (cq.Workplane('XY').workplane(offset=PANEL_FRONT_Z)
            .circle(BUSH_D / 2).extrude(NUT_T))
    return hexa.cut(bore)


def bat():
    lever = (cq.Workplane('XY').circle(BAT_BASE_D / 2)
             .workplane(offset=BAT_L - BAT_TIP_D / 2).circle(BAT_TIP_D / 2).loft()
             .union(cq.Workplane('XY').sphere(BAT_TIP_D / 2)
                    .translate((0, 0, BAT_L - BAT_TIP_D / 2))))
    # Lean away from terminal 3 (towards model -Y), pivoting at the bushing mouth.
    return (lever.rotate((0, 0, 0), (1, 0, 0), BAT_TILT_DEG)
            .translate((0, 0, BODY_Z + BUSH_L)))


def main():
    chrome = cq.Color(0.80, 0.80, 0.82)
    asm = (cq.Assembly(name='MN11B2B1W03')
           .add(body(), name='body', color=cq.Color(0.08, 0.08, 0.08))
           .add(terminals(), name='terminals', color=cq.Color(0.85, 0.85, 0.85))
           .add(bushing(), name='bushing', color=chrome)
           .add(lockwasher(), name='lockwasher', color=cq.Color(0.55, 0.55, 0.55))
           .add(face_nut(), name='face_nut', color=chrome)
           .add(bat(), name='bat', color=chrome))
    asm.export(os.path.abspath(OUT))
    print('wrote', os.path.abspath(OUT))


if __name__ == '__main__':
    main()
