# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Generate the status-LED light guide (STEP + STL) -- one printed part, 7 per Main Module.

It carries the light of the WS2812B-2020 status LED (top view, 0.84 mm tall, on the PCB ; an XL-3210
side-view part until 2026-10-05) up through the
O3.0 faceplate hole (`gain_led_d`), 10 mm above the board. Same part on the three boards that
carry a lone status LED next to a knob: input_strip_rgb (x4), fx_returns_rgb (x2) and
vu_strip_rgb (Booth only -- Master has no hole). The boards are the specification
(fx_returns_rgb/README.md, "Light guide"), enforced by check_strip_rgb.py:

  LED -> LG1 hole        +6.00 mm, towards the pots (KiCad +y = faceplate -y)
  LG1                    O2.2 NPTH, copper keepout r 2.20 on both faces
  free envelope          lateral +-2.76 mm (RV1 body), y -1.4 .. +8.6 around the LED
  board edge             1.42 mm on the far side of the LED (the strips)
  C1 (0805, 1.33 mm)     right next to the LED, +0..+2.0 mm lateral, +1.66..+2.90 mm in y

Faceplate stack (main_module_faceplate.py PARAMS, read at run time): back face at pcb_gap = 10.0,
plate_t = 3.0 (anodised aluminium, 2026-10-03 ; was 2.0 steel).

Two parts, because a single clear print leaks: the bridge and boss glow under the plate and a
halo comes out of the gap around the rod, and printed clear resin is a poor, yellowing pipe.
  - the PIPE: off-the-shelf extruded PMMA rod O2.0, cut to ROD_LEN (11.4 mm with the 3 mm plate), ends flat (sand the top
    lightly for a diffuse dot). Pushed down to the stop at the bottom of the sleeve, it stands
    0.5 mm proud of the plate front: no height to set by hand.
  - the HOLDER, printed BLACK: a sleeve gripping the rod (bore O2.05, up to 0.5 mm under the
    plate) whose bottom is a 0.3 mm ledge with a O1.6 window: the rod's stop, 0.5 mm above the
    LED lens, and the light's way in; a bridge, and a O4.4 boss over LG1. An M2 x 6 screw (ISO 7045,
    no washer) goes in from UNDER the PCB through LG1 and cuts its own thread in the boss's O1.7
    pilot hole.

Why O2.0 in a O3.0 hole (0.5 mm radial): the plate floats on the pots' 0.25 mm radial play
(pot_hole_d 9.5 on M9), the M2 floats 0.1 in the O2.2 LG1 hole, plus print tolerance.
Why the sleeve is O2.8 and not thicker: the strips' board edge is 1.42 mm from the LED, the spec
allows 1.4 mm of overhang on that side.

Print the holder in black resin (SLA): the 0.375 mm sleeve wall and the 2.05 bore want resin
precision. Rod axis vertical, boss on the plate.

Run with any Python that has cadquery:  python gen_light_guide.py
"""
import importlib.util
import os

import cadquery as cq

HERE = os.path.dirname(os.path.abspath(__file__))
FP_PY = os.path.join(HERE, '..', 'faceplate', 'main_module_faceplate', 'main_module_faceplate.py')


def _faceplate_params():
    spec = importlib.util.spec_from_file_location('fp', FP_PY)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod.PARAMS


_P = _faceplate_params()
PCB_GAP, PLATE_T = _P['pcb_gap'], _P['plate_t']
LED_TOP = _P['led_body_z']             # WS2812B-2020 top face, 0.84 (top view ; the XL-3210 lens apex was 1.5)
LG_DY = 6.0                            # LED -> LG1, KiCad +y

# Frame: KiCad-style, origin = LED centre on the PCB top face, +Z up, model +Y = KiCad 3D up =
# KiCad -y, so LG1 is at model (0, -6).
ROD_D, ROD_PROUD = 2.0, 0.5
BORE_D, SLEEVE_D = 2.05, 2.8
SLEEVE_Z0 = LED_TOP + 0.3                       # 0.3 over the LED top ; C1 (1.33) stays outside the O2.8 sleeve
STOP_T, WINDOW_D = 0.3, 1.6                     # the rod's stop and the light's way in
# VARIANTE FDM (2026-10-12, imprimante de Clement : buse 0,4, ligne 0,42, couches 0,24) : --fdm ou LG_VARIANT=fdm.
# La resine reste la reference. Fourreau de DEUX lignes de 0,42 autour d'un alesage de 2,2 (comme le trou de vis a 2,2)
# (une paroi d'une ligne ne prenait pas le jonc O2,0, ni a 2,2 ni a 2,4) -> O3,88 ; il deborde de ~0,5 mm au-dessus du
# bord des strips (rayon 1,94 contre 1,42), verifie par check_faceplate_3d.py lance avec LG_VARIANT=fdm. Butee de 2 couches (0,48).
FDM = '--fdm' in os.sys.argv or os.environ.get('LG_VARIANT') == 'fdm'
FDM_LINE, FDM_LAYER = 0.42, 0.24
if FDM:
    BORE_D = 2.2    # the boss's pilot size when it was 2.2. On the X2D (2026-11-12, Leo) a ONE-line sleeve did not take the O2.0 rod, drawn at
    SLEEVE_D = BORE_D + 4 * FDM_LINE    # 2.2 or 2.4, while the boss's 2.2 pilot takes it easily : so the sleeve is
                    #   built like the boss, two lines of wall (O3.88) around the same 2.2 hole
    STOP_T = 2 * FDM_LAYER
ROD_Z0 = SLEEVE_Z0 + STOP_T                     # rod pushed down onto the stop
ROD_LEN = round(PCB_GAP + PLATE_T + ROD_PROUD - ROD_Z0, 1)  # 12.1 mm (3 mm plate, WS2812B-2020): cut length
SLEEVE_TOP = PCB_GAP - 0.5                      # under the plate back face
BOSS_D, BOSS_H = 4.4, 6.0                       # = the r 2.20 copper keepout; M2x6 -> 4.4 engaged
PILOT_D, PILOT_DEPTH = 1.7, 5.4                 # M2 thread-forming pilot, blind from the bottom
if FDM:
    PILOT_D = 2.1   # a small vertical FDM hole prints undersize : 1.7 drawn would not start the M2. 2.2 (the VU
                    #   baffle lugs, vu_baffle/gen_test_trous.py) left this boss loose -- the O2.0 rod slid in --, so
                    #   2.1 (2026-11-12, Leo, X2D)
BRIDGE_W, BRIDGE_Z0 = SLEEVE_D, 3.0
LED_POCKET = 2.0 + 2 * 0.2                      # FDM skirt : WS2812B-2020 body 2.0 sq + 0.2 per side
STOP_SLOT = 1.2                                 # FDM : gap between the two stop bars (the O2.0 rod rests on 0.4 of each)


def build_rod():
    return cq.Workplane('XY').workplane(offset=ROD_Z0).circle(ROD_D / 2).extrude(ROD_LEN)


def build_holder():
    sleeve = (cq.Workplane('XY').workplane(offset=SLEEVE_Z0).circle(SLEEVE_D / 2)
              .extrude(SLEEVE_TOP - SLEEVE_Z0))
    boss = cq.Workplane('XY').center(0, -LG_DY).circle(BOSS_D / 2).extrude(BOSS_H)
    bridge = (cq.Workplane('XY').workplane(offset=BRIDGE_Z0)
              .center(0, -LG_DY / 2).rect(BRIDGE_W, LG_DY).extrude(BOSS_H - BRIDGE_Z0))
    part = sleeve.union(bridge).union(boss)
    if FDM:
        # skirt (2026-11-12, Leo) : the sleeve starting 1.14 above the bed, held by the bridge alone, printed badly
        # on support. It now goes down to the PCB around the LED (pocket LED + 0.2 per side), so it stands on the
        # bed like the boss. Open on the whole LG1 side (Leo : that wall was useless and printed as a thin sliver),
        # which also clears C1's old spot (KiCad +0..+2.0 lateral, +1.66..+2.90 in y = model y -1.66..-2.90).
        # Past the board edge (model y > 1.42) it just hangs beside the board.
        skirt = cq.Workplane('XY').circle(SLEEVE_D / 2).extrude(SLEEVE_Z0)
        skirt = skirt.cut(cq.Workplane('XY').rect(LED_POCKET, LED_POCKET).extrude(SLEEVE_Z0))
        skirt = skirt.cut(cq.Workplane('XY').center(0, -LED_POCKET / 2 - 2.5).rect(10.0, 5.0).extrude(SLEEVE_Z0))
        part = part.union(skirt)
    part = part.cut(cq.Workplane('XY').workplane(offset=ROD_Z0).circle(BORE_D / 2).extrude(SLEEVE_TOP))
    if FDM:
        # the rod's stop as TWO STRAIGHT BARS across the LED pocket (2026-11-12, Leo) : a ring around the O1.6 window,
        # bridged over the pocket, has no edge to land on and strung. Each bar spans the pocket in x, resting on its
        # walls at both ends ; the light goes through the slot between them (STOP_SLOT x LED_POCKET, > the O1.6)
        part = part.cut(cq.Workplane('XY').rect(LED_POCKET, STOP_SLOT).extrude(ROD_Z0 + 0.01))
    else:
        part = part.cut(cq.Workplane('XY').circle(WINDOW_D / 2).extrude(ROD_Z0 + 0.01))
    return part.cut(cq.Workplane('XY').center(0, -LG_DY).circle(PILOT_D / 2).extrude(PILOT_DEPTH))


def build():
    """Holder + rod as one solid: the envelope the clearance checks need."""
    return build_holder().union(build_rod())


if __name__ == '__main__':
    holder, rod = build_holder(), build_rod()
    if FDM:
        cq.exporters.export(holder, os.path.join(HERE, 'light_guide_holder_fdm.stl'), tolerance=0.01,
                            angularTolerance=0.1)
        bb = holder.val().BoundingBox()
        print('variante FDM : holder %.2f x %.2f x %.2f mm, fourreau O%.2f, alesage O%.2f ; jonc PMMA O%.1f x %.1f mm'
              % (bb.xlen, bb.ylen, bb.zlen, SLEEVE_D, BORE_D, ROD_D, ROD_LEN))
        raise SystemExit
    cq.exporters.export(holder, os.path.join(HERE, 'light_guide_holder.stl'), tolerance=0.01, angularTolerance=0.1)
    cq.exporters.export(holder, os.path.join(HERE, 'light_guide_holder.step'))
    asm = (cq.Assembly(name='light_guide')
           .add(holder, name='holder', color=cq.Color(0.08, 0.08, 0.08))
           .add(rod, name='rod_pmma', color=cq.Color(0.85, 0.95, 1.0, 0.6)))
    asm.export(os.path.join(HERE, 'light_guide.step'))
    bb = holder.val().BoundingBox()
    print('holder %.2f x %.2f x %.2f mm ; rod PMMA O%.1f x %.1f mm' % (bb.xlen, bb.ylen, bb.zlen, ROD_D, ROD_LEN))
