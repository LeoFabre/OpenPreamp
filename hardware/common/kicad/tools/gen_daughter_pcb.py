#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Parametric daughter-board PCB LAYOUT generator (pcbnew), for the Main Module sub-PCBs.

Companion to gen_daughter.py (which emits the .kicad_sch). This file emits the
.kicad_pcb: Edge.Cuts + footprints placed at the positions the faceplate generator
already computed, so every daughter board lines up with the physical panel. No nets
are imported here -- run KiCad's "Update PCB from Schematic" afterwards to wire pads
to nets once a board's placement has been validated.

Run with the KiCad-bundled Python (has `import pcbnew`), e.g.:
  ~/Applications/KiCad/KiCad.app/Contents/Frameworks/Python.framework/Versions/3.9/bin/python3 \
      hardware/common/kicad/tools/gen_daughter_pcb.py eq_block

Coordinate model (see PCB_LAYOUT_DECISIONS.md for the full writeup):
  - Faceplate frame: mm, origin = plate bottom-left, +x right / +y UP.
  - Zone-local = global minus the zone's own (x0, y0) origin (from pcb_zones()).
  - KiCad PCB is +y DOWN. Edge.Cuts rectangle corners are (0,0)-(w,0)-(w,h)-(0,h).
    Every placed point flips Y: kx = lx, ky = h - ly.
  - FRONT/BACK convention (always, for daughters): pots + LEDs + toggle -> F.Cu
    (faceplate-facing); ribbon/wire connectors -> B.Cu (rear), footprint mirrored via
    SetLayerAndFlip (physically correct for a back-mounted part).

Only `eq_block` is wired up right now (BOARDS dict below). Extend BOARDS with
input_strip / fx_returns / moses_band / vu_strip later -- build_board() itself does
not need to change, only the per-board config entry (zone name, pot count -> ref
map, connector footprint + layer, any per-ref rotation override).
"""
import importlib.util
import math
import os
import re
import sys

import pcbnew
from kicad_paths import library_dir

ROOT = os.path.join(os.path.dirname(__file__), '..', '..', '..', '..')
FACEPLATE_PY = os.path.join(
    ROOT, 'hardware', 'main_module', 'faceplate', 'main_module_faceplate',
    'main_module_faceplate.py')
CONNECTOR_FIT_PY = os.path.join(os.path.dirname(__file__), 'connector_fit_search.py')

FP_ROOT = library_dir('footprints')
POT_LIB = (os.path.join(FP_ROOT, 'Potentiometer_THT.pretty'),
           'Potentiometer_Alps_RK09L_Single_Vertical')
# KiCad ships NO Alps RK09 3D model (absent from the install AND from kicad-packages3d --
# only Bourns trimmers are there), so the stock footprint's
# ${KICADx_3DMODEL_DIR}/...RK09L...step reference resolves to nothing (pots render flat).
# Post-save, replace the WHOLE stock model block with the real Alps TraceParts STEP
# (RK09L1140A2U) vendored in the repo and referenced KIPRJMOD-relative (zero config, same
# convention as the lib tables). The stock block carries offset/rotate (0,0,0); the vendor
# STEP is authored shaft-along-(-Z) centred on its own axis, so it needs a fixed transform
# to sit on the KiCad footprint: file offset (7.5, -2.5, 7.5) + rotate (180,0,-90).
# offset X/Y put the shaft on the footprint's F.Fab shaft circle (footprint-local (7.5, 2.5):
# the 3D offset Y axis points UP, i.e. opposite to the footprint's y-down, hence the -2.5);
# offset Z=7.5 seats the body on the board; rotate (180,0,-90) stands the shaft up and turns
# the terminals onto pads 1/2/3. Measured 2026-10-02 on the GLB export (kicad-cli pcb export
# glb, the same path the STEP/MCAD export takes) AND kicad-cli render -- both agree: terminals
# land on pads 1/2/3 within ~0.15 mm, the snap-in legs sit in the MP slots. The previous
# (7.5, 2.5, 7.5) + (180,0,90) put the terminals 7.5 mm off the board's pad column (mirrored)
# and the body 5 mm sideways, past the board edge on eq_block/input_strip.
POT_MODEL_STOCK_BLOCK_RE = (r'\(model "\$\{KICAD\d+_3DMODEL_DIR\}/Potentiometer_THT\.3dshapes/'
                            r'Potentiometer_Alps_RK09L_Single_Vertical\.step".*?\n\t\t\)')
POT_MODEL_BLOCK = (
    '(model "${KIPRJMOD}/../../../common/kicad/3dmodels/Potentiometer_Alps_RK09L1140A2U.step"\n'
    '\t\t\t(offset\n\t\t\t\t(xyz 7.5 -2.5 7.5)\n\t\t\t)\n'
    '\t\t\t(scale\n\t\t\t\t(xyz 1 1 1)\n\t\t\t)\n'
    '\t\t\t(rotate\n\t\t\t\t(xyz 180 0 -90)\n\t\t\t)\n\t\t)')
JST_LIB = (os.path.join(FP_ROOT, 'Connector_JST.pretty'),
           'JST_PH_B5B-PH-K_1x05_P2.00mm_Vertical')
LED_LIB = (os.path.join(FP_ROOT, 'LED_THT.pretty'), 'LED_D5.0mm')
# RGB THT LED (4-lead) -- vu_strip status LED. Wide_Pins variant: its 1.8mm pads give a
# 0.45mm annular ring (the tight-pitch plain 'LED_D5.0mm-4_RGB' has 1.07mm pads -> 0.085mm
# ring -> annular_width DRC errors). Stock KiCad part, its .step 3D model IS shipped (unlike
# the RK09 pot), so ${KICADx_3DMODEL_DIR} resolves it with no vendoring.
RGB_LED_LIB = (os.path.join(ROOT, 'hardware', 'common', 'kicad', 'footprints', 'nexus.pretty'),
               'LED_RGB_3mm')
# RGB gain LED anchor delta off RV1's anchor (kicad mm). The 3 mm RGB LED sits lower-left of the
# knob (faceplate PARAMS gain_led_dx/dy, uniform with the booth status LED). LED_POT_DELTA is that
# faceplate delta re-expressed in
# the PCB anchor frame (faceplate y-up -> kicad y-down, PLUS the pot- and LED-footprint anchor
# offsets), so it is NOT a plain y-flip and MUST be re-derived whenever the faceplate delta OR
# either footprint changes. input_strip and fx_returns place their LED at this delta off RV1
# (via 'pos_delta_from'). Re-derivation is verified on-device by the ecart check (faceplate LED
# vs PCB LED body == 0); the derivation BASIS below is machine-checked against live PARAMS by
# test_led_pot_delta_basis_matches_faceplate (test_layout.py) so a faceplate change trips loudly.
LED_POT_DELTA = (-7.35, -13.21)  # re-derived from (-5.55,-15.55) when the faceplate gain LED went
                                 # (-8,+8)->(-9.8,+5.66): same footprint, so the constant anchor
                                 # offsets cancel and the shift is exactly (Ddx, -Ddy) = (-1.8,+2.34).
                                 # Confirm on-device with the ecart check (LED body vs faceplate == 0).
# The faceplate gain-LED delta LED_POT_DELTA was derived for. MUST equal
# (PARAMS['gain_led_dx'], PARAMS['gain_led_dy']) — enforced by test_layout.py. If you change the
# faceplate delta: re-derive LED_POT_DELTA (shift by (Ddx,-Ddy) if the footprint is unchanged,
# else re-run the on-device ecart check), then update this line.
LED_POT_DELTA_DERIVED_FOR = (-9.80, 5.66)  # (gain_led_dx, gain_led_dy) at derivation time
IDC_2X6_LIB = (os.path.join(FP_ROOT, 'Connector_IDC.pretty'),
               'IDC-Header_2x06_P2.54mm_Vertical')
IDC_2X5_LIB = (os.path.join(FP_ROOT, 'Connector_IDC.pretty'),
               'IDC-Header_2x05_P2.54mm_Vertical')
IDC_2X4_LIB = (os.path.join(FP_ROOT, 'Connector_IDC.pretty'),
               'IDC-Header_2x04_P2.54mm_Vertical')
IDC_2X10_LIB = (os.path.join(FP_ROOT, 'Connector_IDC.pretty'),
                'IDC-Header_2x10_P2.54mm_Vertical')
# Toggle SW1: NKK MN11B2B1W03 (straight PC terminals, M12 B1 bushing) footprint in the custom
# nexus.pretty library, drawn from the NKK Series M datasheet (4.7 mm terminal pitch); its 3D
# model comes from gen_toggle_mn11_step.py.
# Has an F.Fab bushing/shaft circle centred at its local (0,0), like the RK09L pot,
# so it can be placed with ref_point='shaft'.
TOGGLE_LIB = (os.path.join(ROOT, 'hardware', 'common', 'kicad', 'footprints', 'nexus.pretty'),
              'Toggle_NKK_MN11')
# VU matrix LED: the schematic assigns LED_D5.0mm to every VU LED, but a 5mm body cannot
# fit the 4mm physical LED pitch (moses_band, vu_strip). LED_D3.0mm's F.CrtYd is also too
# tall (measured: symmetric +-2.21mm around the shaft -> 4.42mm min centre spacing, > 4.0mm
# pitch -- verified by DRC courtyards_overlap when first tried). LED_D1.8mm_W3.3mm_H2.4mm
# (the closest KiCad-stock "2mm-class" round THT LED -- there is no bare "LED_D2.0mm" in
# this footprint lib, only larger FlatTop D2.0mm variants) has a F.CrtYd symmetric
# +-1.51mm around its shaft -> 3.02mm min centre spacing, clearing the 4.0mm pitch with
# ~0.98mm to spare. Deliberate deviation from the schematic default -- flag as a required
# schematic footprint fix (VU LEDs must use a small body; D5.0mm was a blanket default).
VU_LED_LIB = (os.path.join(FP_ROOT, 'LED_THT.pretty'),
              'LED_D1.8mm_W3.3mm_H2.4mm')
MOUNTHOLE_LIB = (os.path.join(FP_ROOT, 'MountingHole.pretty'),
                 'MountingHole_2.2mm_M2')

EDGE_WIDTH_MM = 0.1


def _load_module(path, name):
    spec = importlib.util.spec_from_file_location(name, path)
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


def load_faceplate():
    """The faceplate generator guards its `import adsk.*` in a try/except ImportError,
    so it loads fine outside Fusion -- same trick connector_fit_search.py uses."""
    return _load_module(FACEPLATE_PY, 'gen_daughter_pcb_faceplate')


def load_connector_fit_search():
    return _load_module(CONNECTOR_FIT_PY, 'gen_daughter_pcb_connector_fit_search')


def _vu_strip_items(fp, p):
    """vu_strip is ONE reusable board (Master + Booth both stuff it) -- canonical envelope
    is the 'Master VU' zone. Combine: the Master knob (booth's own knob is a separate,
    already-covered item on the SAME reused board when populated for Booth -- not needed
    here), the 36 VU LEDs (both L/R sides; the zone-bbox filter in build_board() keeps only
    the L-side ones, which is exactly the Master-side physical layout), a synthetic status-
    LED item (D37 -- physically only wired/populated on Booth builds, but the board is one
    file, so its target position is expressed in the Master knob's frame: same dx,dy offset
    off its own knob as booth()'s real LED is off booth_x/booth_y), and the baffle screw
    holes (master_vu_screw_holes() returns all 4 holes for both Master+Booth baffles --
    same trick moses_band uses -- the zone-bbox filter keeps only the Master-side 2)."""
    m_pots, m_vus = fp.master_bridge(p)
    _b_pots, b_leds = fp.booth(p)
    bar_to_col = {'level': 'a', 'gr': 'b'}
    vu_items = [dict(it, col=bar_to_col[it['bar']]) for it in m_vus]
    led = b_leds[0]
    dx, dy = led['x'] - p['booth_x'], led['y'] - p['booth_y']
    synthetic_led = {'x': p['master_x'] + dx, 'y': p['master_y'] + dy, 'kind': 'led'}
    return m_pots + vu_items + [synthetic_led] + fp.master_vu_screw_holes(p)


# ---- per-board configs (extend this dict for the other 4 boards later) ----
# Each entry:
#   zone:  name key into faceplate.pcb_zones() -- defines the board's Edge.Cuts (w,h).
#   items_fn: faceplate function returning the pot/control items to pull from the zone.
#   ref_prefix: schematic reference prefix for those items ('RV' for pots).
#   pot rotation is no longer a manual per-board default/override: RK09L_Single_Vertical's
#   footprint anchor (pad 1) is NOT its shaft (the F.Fab shaft circle sits (7.5, 2.5) mm
#   off-anchor, so its 3 signal pads sit 7.5mm to ONE side of the shaft -- rotating the
#   footprint moves that pin overhang to a different side). `_choose_pot_rotation()` now
#   auto-fits each pot's rotation (tries [0, 180, 90, 270], keeps the first that lands all
#   pads on-board, prefers the one pointing pins away from the connector) -- see its
#   docstring below. The per-board 'pot_rotation_default'/'pot_rotation_overrides' keys
#   this comment used to describe are GONE; do not reintroduce them.
#   connector: ref, footprint lib tuple, target layer ('F.Cu' | 'B.Cu').
#   pot_sort_key: sort applied to the filtered pot items before assigning ref_prefix+N
#     (default: sort by x, ascending -- correct for eq_block's single horizontal row).
#     input_strip / fx_returns are single VERTICAL columns (one x, varying y), so their
#     sort key is -y (descending): row 0 (largest y, top of panel) -> RV1, ... last row
#     (smallest y, bottom) -> RVn -- matches gen_daughter.py's POT_IN_1..6 / POT_FX_1..3
#     declaration order and the .kicad_sch refs already scaffolded for these boards.
#   led: optional single-LED config {ref, lib, layer}. LED items come from the same
#     items_fn (faceplate items carry 'kind': 'led'), filtered to the zone bbox exactly
#     like pots.
BOARDS = {
    'eq_block': {
        'zone': 'EQ 31-50',   # canonical 3-pot EQ group (used x3: 31-50 / 63-125 / 250-1k)
        'items_fn': lambda fp, p: fp.eq_row(p),
        'ref_prefix': 'RV',
        # UNIFORM pins-down (90), per user request (3 signal pins south, consistent look).
        # The JST connector (B.Cu) must be nudged clear of the rotated pot pads -- handled by
        # _nudge_connector(); verify DRC hole_to_hole / solder_mask_bridge stay clean.
        'pot_rotation': 90,
        'pot_lib': POT_LIB,
        'pot_layer': 'F.Cu',
        # JST stands VERTICAL, centred in the channel between two pots (its narrow pad column
        # clears the pot pins; the ~0.3mm courtyard graze on the MP tabs is accepted -> skip nudge).
        'connector_between_pots': (0, 1),
        'connector_angle': 90,   # JST vertical (pin column along the board's long axis)
        'connector': {
            'ref': 'J1',
            'lib': JST_LIB,
            'layer': 'B.Cu',
        },
    },
    'eq_block_2band': {
        # 2-pot EQ board (used x2: 2k-4k / 8k-16k). The 3-pot eq_block does NOT fit these groups
        # (3rd pot off-plate at 8k-16k, or overlaps the neighbour) -- hence a dedicated 2-pot board.
        'zone': 'EQ 8k-16k',
        'items_fn': lambda fp, p: fp.eq_row(p),
        'ref_prefix': 'RV',
        'pot_rotation': 90,
        'pot_lib': POT_LIB,
        'pot_layer': 'F.Cu',
        'connector_between_pots': (0, 1),   # vertical JST centred in the (only) inter-pot channel
        'connector_angle': 90,              # JST vertical (pin column along the board's long axis)
        'connector': {
            'ref': 'J1',
            'lib': JST_LIB,
            'layer': 'B.Cu',
        },
    },
    'input_strip': {
        # zone = Input A (24.0 x 148.0 from pcb_zones()); reused by B/C/D at BOM/placement -- same
        # single-column layout, only the schematic net names differ per column.
        'zone': 'Input A',
        'items_fn': lambda fp, p: fp.left_block(p) + fp.gain_leds(p),
        'ref_prefix': 'RV',
        # UNIFORM pins-down (90), per user request (3 signal pins south). The bottom pot is
        # kept on-board by _nudge_on_board(); verify no pot pushes off the 24mm-wide board.
        'pot_rotation': 90,
        'pot_sort_key': lambda it: -it['y'],
        'pot_lib': POT_LIB,
        'pot_layer': 'F.Cu',
        'led': {
            'ref': 'D1',
            'lib': RGB_LED_LIB,
            'layer': 'F.Cu',
            # same treatment as vu_strip's D37: rotate 90 (vertical pins) and keep it at its
            # faceplate spot bottom-right of RV1 (nudge_off_pots=False) -- consistent look.
            'rotation': 0,   # pins horizontal (small 3mm RGB, top-left of the knob)
            'nudge_off_pots': False,
            'pos_delta_from': 'RV1',   # exact same LED<->knob delta as vu_strip (LED_POT_DELTA)
        },
        'connector': {
            'ref': 'J1',
            'lib': IDC_2X6_LIB,   # 2x6: RGB status LED needs 2 more control lines
            'layer': 'B.Cu',
        },
        'connector_hcenter': True,   # narrow strip: centre the connector on the board width
    },
    'fx_returns': {
        # zone = Returns FX A (24.0 x 68.8 from pcb_zones(); FX A/B are equal now);
        # 3-pot column (medium "fx" gain pot + 2 small cut pots).
        'zone': 'Returns FX A',
        'items_fn': lambda fp, p: fp.left_block(p) + fp.gain_leds(p),
        'ref_prefix': 'RV',
        # UNIFORM pins-down (90), per user request (like input_strip). Pots kept on-board by
        # _nudge_on_board(); connector nudged clear by _nudge_connector().
        'pot_rotation': 90,
        'pot_sort_key': lambda it: -it['y'],
        'pot_lib': POT_LIB,
        'pot_layer': 'F.Cu',
        'led': {
            'ref': 'D1',
            'lib': RGB_LED_LIB,
            'layer': 'F.Cu',
            # same treatment as vu_strip's D37 (see input_strip): rotate 90, keep bottom-right
            # of RV1 (nudge_off_pots=False) -- consistent look across all strips.
            'rotation': 0,   # pins horizontal (small 3mm RGB, top-left of the knob)
            'nudge_off_pots': False,
            'pos_delta_from': 'RV1',   # exact same LED<->knob delta as vu_strip (LED_POT_DELTA)
        },
        'connector': {
            'ref': 'J1',
            'lib': IDC_2X5_LIB,   # 2x5: RGB status LED needs 2 more control lines
            'layer': 'B.Cu',
        },
        'connector_hcenter': True,   # narrow strip: centre the connector on the board width
    },
    'moses_band': {
        # zone = Moses 0 (52.0 x 94.61); reused by bands 1-3 at BOM/placement time.
        # moses_bands(p) returns (pots, toggles, vus) for ALL 4 bands -- items_fn flattens
        # all three lists, and the existing zone-bbox filter in build_board() narrows to
        # band 0's items only (same trick input_strip/fx_returns use with left_block()).
        # moses_baffle_screw_holes(p) likewise returns all 4 bands' holes (kind='pcb'),
        # narrowed the same way.
        'zone': 'Moses 0',
        'items_fn': lambda fp, p: (fp.moses_bands(p)[0] + fp.moses_bands(p)[1]
                                    + fp.moses_bands(p)[2] + fp.moses_baffle_screw_holes(p)),
        'ref_prefix': 'RV',
        # moses_bands() declares pots in exactly this order per band: release, attack,
        # ratio, threshold, level. A constant sort key is a no-op under Python's stable
        # sort, so RV1..RV5 land on declaration order == the schematic's POT_MOS_1..5:
        # RV1=Release, RV2=Attack, RV3=Ratio, RV4=Threshold, RV5=Level.
        'pot_sort_key': lambda it: 0,
        # UNIFORM pins-down (user reference layout): the roomy board takes it cleanly. Only
        # RV5/level grazes the bottom edge (~0.9mm) and its MP lugs graze the 2 baffle
        # mounting holes -- both minor and both present in the user's own hand layout.
        'pot_rotation': 90,
        'pot_lib': POT_LIB,
        'pot_layer': 'F.Cu',
        'toggle': {
            'ref': 'SW1',
            'lib': TOGGLE_LIB,
            'layer': 'F.Cu',
            'ref_point': 'shaft',  # Toggle_NKK_MN11 has an F.Fab bushing circle
            'align_y_to_pot': 'RV5',  # keep SW1 vertically level with the level pot's axis
        },
        'vu_matrix': {
            'ref_prefix': 'D',
            'lib': VU_LED_LIB,
            'layer': 'F.Cu',
        },
        'mount_holes': {
            'ref_prefix': 'MH',
            'lib': MOUNTHOLE_LIB,
            'layer': 'F.Cu',
        },
        'connector': {
            'ref': 'J1',
            'lib': IDC_2X10_LIB,
            'layer': 'B.Cu',
        },
        'connector_angle': 0,  # VERTICAL 2x10 (10x34mm) -- room around it on the tall board
    },
    'vu_strip': {
        # zone = 'Master VU' (94.0 x 30.5 from pcb_zones()) -- the canonical envelope for this ONE reusable
        # board (populated twice: once at Master, once at Booth). _vu_strip_items() above
        # assembles the Master-side pot/VU/LED/holes into this zone's global-coordinate
        # frame so the existing generic zone-bbox filter in build_board() does the rest.
        'zone': 'Master VU',
        'items_fn': lambda fp, p: _vu_strip_items(fp, p),
        'ref_prefix': 'RV',
        'pot_rotation': 90,  # single pot, pins-down; on-board on this 31mm-tall board
        'pot_sort_key': lambda it: 0,  # single pot (RV1) -- constant key, no-op sort
        'pot_lib': POT_LIB,
        'pot_layer': 'F.Cu',
        'led': {
            # D37: booth's status LED (see _vu_strip_items) -- DNP on Master builds, but
            # the footprint is placed on every board (single reusable design). RGB THT (4-lead)
            # per user request. rotation 90 = pins VERTICAL (a narrow column), so the LED fits
            # bottom-right of RV1 without swallowing the knob (user's proposed arrangement).
            'ref': 'D37',
            'lib': RGB_LED_LIB,
            'layer': 'F.Cu',
            'rotation': 0,   # pins horizontal, uniform with input/fx (small 3mm RGB)
            'nudge_off_pots': False,
        },
        'vu_matrix': {
            'ref_prefix': 'D',
            'lib': VU_LED_LIB,
            'layer': 'F.Cu',
            # row layout (shared Y, varying X) -- rotate 90 so the LED's narrow courtyard
            # axis faces the 4.0mm pitch (see place_vu_matrix() docstring).
            'rotation': 90,
        },
        'mount_holes': {
            'ref_prefix': 'MH',
            'lib': MOUNTHOLE_LIB,
            'layer': 'F.Cu',
        },
        'connector': {
            'ref': 'J1',
            'lib': IDC_2X10_LIB,
            'layer': 'B.Cu',
        },
        # see connector_angle_offset comment at its use site in build_board() -- this
        # zone's declared box-model angle (0, "a plat"/flat) does not match the real
        # IDC_2X10 footprint's native axis convention; +90 corrects it to the intended
        # flat 34.1x10mm result (verified against moses_band's real behavior at deg=90).
        'connector_angle_offset': 90,
    },
}


# ---------------------------------------------------------------------------
# pcbnew helpers
# ---------------------------------------------------------------------------
def _bbox_on_layer(fp, layer_id):
    lefts, tops, rights, bottoms = [], [], [], []
    for item in fp.GraphicalItems():
        if item.GetLayer() == layer_id:
            bb = item.GetBoundingBox()
            lefts.append(bb.GetLeft())
            tops.append(bb.GetTop())
            rights.append(bb.GetRight())
            bottoms.append(bb.GetBottom())
    if not lefts:
        return None
    return min(lefts), min(tops), max(rights), max(bottoms)


def _fab_circle_center(fp, layer_id):
    for item in fp.GraphicalItems():
        if not isinstance(item, pcbnew.PCB_SHAPE):
            continue                      # skip fp_text etc. on the fab layer (no GetShape)
        if item.GetLayer() == layer_id and item.GetShape() == pcbnew.SHAPE_T_CIRCLE:
            bb = item.GetBoundingBox()
            return (bb.GetLeft() + bb.GetRight()) / 2.0, (bb.GetTop() + bb.GetBottom()) / 2.0
    return None


def place_footprint(fp, target_x_mm, target_y_mm, angle_deg, layer, ref_point):
    """Place `fp` (already board.Add()-ed) so its REFERENCE FEATURE lands at
    (target_x_mm, target_y_mm) in board mm, after rotation + optional back-side flip.

    `fp.SetPosition()` moves the footprint's *anchor* (usually pad 1), which for THT
    parts is rarely the part's true physical/electrical centre -- using it directly
    would place the JST connector ~4mm off and the RK09L pot's shaft ~7.5mm off from
    where the faceplate says the part should be. So:
      ref_point='courtyard' -> align the F.CrtYd/B.CrtYd bounding-box centre (generic;
                 used for the connector -- no shaft, the housing footprint IS the part).
      ref_point='shaft'     -> align the F.Fab/B.Fab circle centre (the RK09L's shaft
                 bushing -- what the faceplate's (x,y) actually denotes for a pot).
    IMPORTANT (pcbnew gotcha): `fp` must already be added to a `BOARD` via board.Add()
    before calling this -- SetLayerAndFlip() segfaults on a footprint that isn't part
    of a board yet.
    """
    fp.SetOrientationDegrees(angle_deg)
    if layer == 'B.Cu':
        fp.SetLayerAndFlip(pcbnew.B_Cu)
        crtyd_layer, fab_layer = pcbnew.B_CrtYd, pcbnew.B_Fab
    else:
        crtyd_layer, fab_layer = pcbnew.F_CrtYd, pcbnew.F_Fab

    if ref_point == 'shaft':
        center = _fab_circle_center(fp, fab_layer)
        assert center is not None, 'shaft ref_point requested but no Fab circle found'
    else:
        bb = _bbox_on_layer(fp, crtyd_layer)
        assert bb is not None, 'no courtyard found on footprint'
        center = ((bb[0] + bb[2]) / 2.0, (bb[1] + bb[3]) / 2.0)

    anchor = fp.GetPosition()
    off_x_mm = pcbnew.ToMM(center[0] - anchor.x)
    off_y_mm = pcbnew.ToMM(center[1] - anchor.y)
    fp.SetPosition(pcbnew.VECTOR2I(pcbnew.FromMM(target_x_mm - off_x_mm),
                                   pcbnew.FromMM(target_y_mm - off_y_mm)))


def _pad_bbox_mm(fp):
    """Bounding box of ALL pads of an already-positioned footprint, in board mm
    (absolute board coordinates, since `fp` has already been placed on `board`)."""
    lefts, tops, rights, bottoms = [], [], [], []
    for pad in fp.Pads():
        bb = pad.GetBoundingBox()
        lefts.append(pcbnew.ToMM(bb.GetLeft()))
        tops.append(pcbnew.ToMM(bb.GetTop()))
        rights.append(pcbnew.ToMM(bb.GetRight()))
        bottoms.append(pcbnew.ToMM(bb.GetBottom()))
    assert lefts, 'footprint %s has no pads' % fp.GetReference()
    return {'left': min(lefts), 'top': min(tops), 'right': max(rights), 'bottom': max(bottoms)}


def _assert_on_board(fp, w_mm, h_mm, tol_mm=0.05):
    """Hard gate: every pad of `fp` (already positioned) must land within the board
    rectangle (with a small `tol_mm` slack for rounding). This is the check that would
    have caught the original hardcoded-rotation bug (pots hanging off the board edge) --
    call it for EVERY footprint placed (pots, LED, toggle, VU LEDs, mount holes,
    connector) right after it is positioned + given its final reference."""
    bb = _pad_bbox_mm(fp)
    if not (-tol_mm <= bb['left'] and bb['right'] <= w_mm + tol_mm
            and -tol_mm <= bb['top'] and bb['bottom'] <= h_mm + tol_mm):
        raise AssertionError('%s: pad off-board — bbox=(%.3f,%.3f,%.3f,%.3f) board=%.2fx%.2f'
                              % (fp.GetReference(), bb['left'], bb['top'], bb['right'],
                                 bb['bottom'], w_mm, h_mm))


def _assert_on_board_soft(fp, w_mm, h_mm, ref, warn_tol_mm=1.0):
    """Like _assert_on_board but tolerant of a small edge graze: a pad overhanging the
    board by <= warn_tol_mm prints a WARNING instead of failing. The RK09L 'level' pot on
    moses_band sits exactly 7.5mm from the bottom edge, so at the uniform pins-down (90deg)
    orientation its signal pins land right at that edge -- a real but minor edge-clearance
    item to arbitrate, not a reason to abort generation. Overhang beyond warn_tol_mm is
    still a hard failure (that's the real off-board bug this whole gate exists to catch)."""
    bb = _pad_bbox_mm(fp)
    over = max(0.0, -bb['left'], bb['right'] - w_mm, -bb['top'], bb['bottom'] - h_mm)
    if over > warn_tol_mm:
        raise AssertionError('%s: pad off-board by %.2fmm — bbox=(%.2f,%.2f,%.2f,%.2f) board=%.2fx%.2f'
                             % (ref, over, bb['left'], bb['top'], bb['right'], bb['bottom'], w_mm, h_mm))
    if over > 0.05:
        print('  WARNING: %s pad grazes the board edge by %.2fmm' % (ref, over))


def _rects_overlap(a, b, margin=0.0):
    """a, b = (left, top, right, bottom) in mm. True if they overlap (grown by `margin`)."""
    return not (a[2] + margin <= b[0] or b[2] + margin <= a[0]
                or a[3] + margin <= b[1] or b[3] + margin <= a[1])


def _crtyd_bbox(fp):
    lyr = pcbnew.B_CrtYd if fp.IsFlipped() else pcbnew.F_CrtYd
    bb = fp.GetCourtyard(lyr).BBox()
    return [pcbnew.ToMM(bb.GetLeft()), pcbnew.ToMM(bb.GetTop()),
            pcbnew.ToMM(bb.GetRight()), pcbnew.ToMM(bb.GetBottom())]


def _nudge_connector(board, conn_fp, w, h, margin=0.3):
    """Obstacle-aware placement of the (already-placed) connector: find the smallest
    translation that (HARD) keeps its courtyard on-board AND keeps every pot through-hole
    PAD out of its courtyard (kills pth_inside_courtyard against a pot lug), then among those
    minimises (courtyard overlaps with other parts, |displacement|). Pure-geometry search on
    rects extracted once -- no repeated pcbnew placement, so no SWIG crashes."""
    C = _crtyd_bbox(conn_fp)
    pot_pads, others = [], []
    for f in board.GetFootprints():
        if f is conn_fp:
            continue
        others.append(_crtyd_bbox(f))
        # HARD-avoid the through-holes of pots (RV) AND mounting holes (MH): a mounting-hole
        # drill inside the connector courtyard is an npth_inside_courtyard graze (and a screw
        # head can foul the connector). Both are cheap to clear on these boards.
        if f.GetReference().startswith('RV') or f.GetReference().startswith('MH'):
            for p in f.Pads():
                pb = p.GetBoundingBox()
                pot_pads.append([pcbnew.ToMM(pb.GetLeft()), pcbnew.ToMM(pb.GetTop()),
                                 pcbnew.ToMM(pb.GetRight()), pcbnew.ToMM(pb.GetBottom())])
    # Scan the WHOLE board (absolute top-left positions), and try the connector both at its
    # current orientation AND rotated 90deg: on cramped boards (eq_block 51x18, fx_returns
    # 24x68.8) the courtyard fits nowhere clear in one orientation but drops into a
    # between-pot gap in the other. Keep every pot PAD out of the courtyard (HARD -- kills
    # hole_to_hole / solder_mask_bridge / 0-clearance). Score: PREFER no rotation (only rotate
    # when the current orientation has no clear spot at all -- keeps already-good boards like
    # moses_band unchanged), then fewest courtyard overlaps, then least displacement.
    cw, ch = C[2] - C[0], C[3] - C[1]
    best = None  # (score, rot_delta, target_left, target_top)
    for rot_delta, (rw, rh) in ((0, (cw, ch)), (90, (ch, cw))):
        x = 0.2
        while x <= w - 0.2 - rw:
            y = 0.2
            while y <= h - 0.2 - rh:
                c = [x, y, x + rw, y + rh]
                if not any(_rects_overlap(c, pad) for pad in pot_pads):
                    overlaps = sum(1 for o in others if _rects_overlap(c, o, margin))
                    score = (1 if rot_delta else 0, overlaps, (x - C[0]) ** 2 + (y - C[1]) ** 2)
                    if best is None or score < best[0]:
                        best = (score, rot_delta, x, y)
                y += 0.25
            x += 0.25
    if best is None:
        print('  WARNING: connector cannot be placed clear of every pot pad on-board')
        return
    _, rot_delta, tx, ty = best
    if rot_delta:
        conn_fp.SetOrientationDegrees(conn_fp.GetOrientationDegrees() + rot_delta)
    Cn = _crtyd_bbox(conn_fp)                        # courtyard bbox after any rotation
    dx, dy = tx - Cn[0], ty - Cn[1]
    if rot_delta or abs(dx) > 1e-3 or abs(dy) > 1e-3:
        pos = conn_fp.GetPosition()
        conn_fp.SetPosition(pcbnew.VECTOR2I(pos.x + pcbnew.FromMM(dx), pos.y + pcbnew.FromMM(dy)))
        print('  placed connector: rot%+d deg, moved (%+.2f,%+.2f)mm (obstacle-aware: clears pot pads)'
              % (rot_delta, dx, dy))


def _nudge_led_clear(board, led_fp, w, h):
    """Nudge a just-placed single LED to the NEAREST on-board spot where its courtyard clears
    every pot courtyard (user: keep the status/gain LED off the adjacent knob -- pins-down 90deg
    pots spread wider and swallow the faceplate LED spot). Minimal displacement so the panel
    light-pipe stays as close as possible to its intended hole. Pure-geometry, bounded +-15mm."""
    L = _crtyd_bbox(led_fp)
    lw, lh = L[2] - L[0], L[3] - L[1]
    pot_crtyds = [_crtyd_bbox(f) for f in board.GetFootprints()
                  if f is not led_fp and f.GetReference().startswith('RV')]
    if not any(_rects_overlap(L, pc) for pc in pot_crtyds):
        return                                            # already clear
    # Scan the WHOLE board for the nearest on-board spot clearing every pot courtyard: on the
    # short vu_strip (96x31) the only gap is ~18mm away (between the VU matrix and the knob),
    # too far for a small window. Minimal displacement keeps the panel light-pipe closest.
    best = None
    x = 0.2
    while x <= w - 0.2 - lw:
        y = 0.2
        while y <= h - 0.2 - lh:
            c = [x, y, x + lw, y + lh]
            if not any(_rects_overlap(c, pc) for pc in pot_crtyds):
                dx, dy = x - L[0], y - L[1]
                score = dx * dx + dy * dy
                if best is None or score < best[0]:
                    best = (score, dx, dy)
            y += 0.25
        x += 0.25
    if best is None:
        print('  WARNING: %s cannot be placed clear of every pot courtyard' % led_fp.GetReference())
        return
    _, dx, dy = best
    if abs(dx) > 1e-3 or abs(dy) > 1e-3:
        pos = led_fp.GetPosition()
        led_fp.SetPosition(pcbnew.VECTOR2I(pos.x + pcbnew.FromMM(dx), pos.y + pcbnew.FromMM(dy)))
        print('  nudged %s by (%+.2f,%+.2f)mm to clear the adjacent pot (knob)'
              % (led_fp.GetReference(), dx, dy))


def _nudge_on_board(fp, kx, ky, rot, layer, w, h, margin=0.15, max_shift=None):
    """If any pad of the just-placed footprint hangs off a board edge, shift the part inward
    (perpendicular to that edge) by exactly enough to bring every pad `margin` mm inside, and
    re-place it. Returns the (kx, ky) target actually used.

    `max_shift` (mm) is a HARD CEILING on that displacement, and it exists because the
    original "nudge anything a bit" behaviour was silently wrong for panel-mount parts.
    The docstring used to claim the shift was "<~1mm ... fine for a panel-mount bushing's
    clearance". It was neither: on fx_returns_rgb RV3 and input_strip_rgb RV6 it reached
    2.50mm, and `pot_hole_d` was then 9.0 for an Alps RK09L M9x0.75 bushing -- radial clearance
    ZERO (it is 9.5 now: 0.25 mm, still nowhere near 2.5). The pot simply does not go through
    the plate. The bug shipped because the nudge
    is SILENT ARBITRATION of a conflict it cannot arbitrate: when a pad hangs off the edge,
    the board is too small, and the cure is pcb_zones() in the faceplate, never the pot.

    So: a pot passes max_shift and generation STOPS with the real cure named. A LED or a
    toggle passes None and keeps the old forgiving behaviour -- their panel features (a
    O3 light-pipe hole, a O12.5 toggle hole) do have clearance to absorb a fraction of a mm.
    """
    bb = _pad_bbox_mm(fp)
    dx = max(0.0, margin - bb['left']) - max(0.0, bb['right'] - (w - margin))
    dy = max(0.0, margin - bb['top']) - max(0.0, bb['bottom'] - (h - margin))
    if abs(dx) > 1e-3 or abs(dy) > 1e-3:
        if max_shift is not None and max(abs(dx), abs(dy)) > max_shift:
            raise AssertionError(
                '%s: il faudrait le deplacer de (%+.2f,%+.2f)mm pour que ses pastilles tiennent '
                'sur la carte %.2fx%.2f, or son axe traverse la facade (jeu radial nul dans '
                'pot_hole_d). La carte est trop petite : corrige pcb_zones() dans '
                'main_module_faceplate.py, pas la position du pot.'
                % (fp.GetReference(), dx, dy, w, h))
        kx, ky = kx + dx, ky + dy
        place_footprint(fp, kx, ky, rot, layer, ref_point='shaft')
        print('  nudged %s by (%+.2f,%+.2f)mm to keep every pad on-board' % (fp.GetReference(), dx, dy))
    return kx, ky


def _choose_pot_rotation(board, fp, target_kx, target_ky, layer, w, h, conn_center):
    """Auto-fit a RK09L pot's rotation instead of a hardcoded per-ref value.

    RK09L_Single_Vertical's shaft is pinned on the faceplate target (via
    place_footprint(ref_point='shaft')) regardless of rotation -- the shaft is NOT the
    issue. What rotation controls is which side of the shaft the 7.5mm pin-row overhang
    (and the courtyard's asymmetric lobe) ends up on. Try candidates in [0, 180, 90, 270]:
    place `fp` at each, measure the bounding box of ALL its pads (fp.Pads()), and score:
      - HARD requirement: every pad within the board rectangle, 0.3mm margin on all
        sides (0.3 <= left/top, right/bottom <= w/h - 0.3).
      - Among on-board candidates, pick the one that MAXIMIZES the minimum distance
        from any pad to the connector's courtyard centre `conn_center` (pins pointing
        away from the B.Cu connector -> avoids pth_inside_courtyard).
      - If NO rotation keeps every pad on-board, fall back to the rotation with the
        least total overhang (mm summed across the 4 sides) and print a loud WARNING --
        never silently ship an off-board pot.
    `fp` is left positioned at the winning rotation on return; the caller still owns
    fp.SetReference() (call it before this, so the WARNING can name the part) and the
    final _assert_on_board() gate.
    """
    candidates = [0, 180, 90, 270]
    margin = 0.3
    onboard_results = []
    fallback_results = []
    for rot in candidates:
        place_footprint(fp, target_kx, target_ky, rot, layer, ref_point='shaft')
        bb = _pad_bbox_mm(fp)
        onboard = (margin <= bb['left'] and bb['right'] <= w - margin
                   and margin <= bb['top'] and bb['bottom'] <= h - margin)
        if onboard:
            min_dist = min(
                math.hypot(pcbnew.ToMM(pad.GetPosition().x) - conn_center[0],
                           pcbnew.ToMM(pad.GetPosition().y) - conn_center[1])
                for pad in fp.Pads())
            onboard_results.append((rot, min_dist, bb))
        else:
            overhang = (max(0.0, margin - bb['left']) + max(0.0, bb['right'] - (w - margin))
                        + max(0.0, margin - bb['top']) + max(0.0, bb['bottom'] - (h - margin)))
            fallback_results.append((rot, overhang, bb))

    if onboard_results:
        best_rot, best_score, best_bb = max(onboard_results, key=lambda r: r[1])
    else:
        best_rot, best_score, best_bb = min(fallback_results, key=lambda r: r[1])
        print('WARNING: %s cannot fit fully on-board at any rotation (best=%d, overhang=%.3fmm)'
              % (fp.GetReference(), best_rot, best_score))

    # Loop left fp at the last-tried rotation -- re-place at the winning one.
    place_footprint(fp, target_kx, target_ky, best_rot, layer, ref_point='shaft')
    return best_rot


def add_edge_cuts(board, w_mm, h_mm):
    pts = [(0.0, 0.0), (w_mm, 0.0), (w_mm, h_mm), (0.0, h_mm), (0.0, 0.0)]
    for (x0, y0), (x1, y1) in zip(pts, pts[1:]):
        seg = pcbnew.PCB_SHAPE(board, pcbnew.SHAPE_T_SEGMENT)
        seg.SetStart(pcbnew.VECTOR2I(pcbnew.FromMM(x0), pcbnew.FromMM(y0)))
        seg.SetEnd(pcbnew.VECTOR2I(pcbnew.FromMM(x1), pcbnew.FromMM(y1)))
        seg.SetLayer(pcbnew.Edge_Cuts)
        seg.SetWidth(pcbnew.FromMM(EDGE_WIDTH_MM))
        board.Add(seg)


def place_single(board, it, ref, lib, layer, x0, y0, w, h, rot=0, ref_point='shaft',
                 clear_pots=False):
    """Place one board-local item (already zone-filtered) whose config carries a fixed
    `ref` -- shared by the single-LED (eq/input/fx/vu boards) and single-toggle (moses_band)
    cases. `clear_pots` (LEDs only) nudges the part off any adjacent pot courtyard after
    on-board clamping. Returns the kicad (kx, ky) used, for logging by the caller."""
    lx, ly = it['x'] - x0, it['y'] - y0
    kx, ky = lx, h - ly
    fp = pcbnew.FootprintLoad(*lib)
    board.Add(fp)
    place_footprint(fp, kx, ky, rot, layer, ref_point=ref_point)
    fp.SetReference(ref)
    margin = pcbnew.ToMM(board.GetDesignSettings().m_CopperEdgeClearance) + 0.1
    kx, ky = _nudge_on_board(fp, kx, ky, rot, layer, w, h, margin=margin)
    if clear_pots:
        _nudge_led_clear(board, fp, w, h)
    _assert_on_board(fp, w, h)
    print('  %s at global(%.2f,%.2f) -> local(%.2f,%.2f) -> kicad(%.2f,%.2f) rot=%d layer=%s'
          % (ref, it['x'], it['y'], lx, ly, kx, ky, rot, layer))
    return fp


def place_vu_matrix(board, vu_items, cfg, x0, y0, w, h):
    """Place the 36-LED VU matrix (2 physical bars of 18: col 'a' = level/bar A, col 'b'
    = gain-reduction/bar B), refs D1..D36 matching the 6x6 SEG x DIG schematic sub-sheet
    (gen_daughter.py's vu_display: n = SEG_idx*6 + DIG_idx + 1; bar A = DIG 0/1/2, bar B =
    DIG 3/4/5). Within a column, item 'idx' 0..17 runs bottom-to-top (moses_bands() builds
    it that way via vu_y0 + i*vu_led_pitch); ASSUMPTION (firmware-orderable): d_local =
    idx // 6 groups every 6 LEDs into one DIG line, s = idx % 6 is the SEG within that
    line -- i.e. idx 0-5 -> DIG 0 (or 3), idx 6-11 -> DIG 1 (or 4), idx 12-17 -> DIG 2 (or 5).

    `cfg['rotation']` (default 0): VU_LED_LIB's F.CrtYd is a RECTANGLE, not a square --
    measured 4.84mm in X x 3.02mm in Y around the shaft (moses_band's report only measured
    the Y/column-stacking direction, where 3.02mm < the 4.0mm pitch clears fine). moses_band
    stacks its 18-LED bars in a COLUMN (shared X, varying Y) -- rotation 0 is correct there.
    vu_strip stacks its bars in a ROW (shared Y, varying X) instead -- at rotation 0 the WIDE
    4.84mm axis faces the 4.0mm pitch (0.84mm overlap, confirmed by DRC: courtyards_overlap /
    pth_inside_courtyard between adjacent LEDs). Rotating 90 degrees swaps the axes, putting
    the narrow 3.02mm side across the pitch instead -- same 0.98mm clearance as moses_band.
    """
    ref_prefix = cfg['ref_prefix']
    lib = cfg['lib']
    layer = cfg['layer']
    rot = cfg.get('rotation', 0)
    for it in vu_items:
        d_local = it['idx'] // 6
        s = it['idx'] % 6
        dig = d_local if it['col'] == 'a' else 3 + d_local
        ref = '%s%d' % (ref_prefix, s * 6 + dig + 1)
        lx, ly = it['x'] - x0, it['y'] - y0
        kx, ky = lx, h - ly
        fp = pcbnew.FootprintLoad(*lib)
        board.Add(fp)
        # Same shaft-circle reference feature as the single gain LEDs -- the faceplate's
        # (x,y) denotes the LED body/light-pipe centre, not the footprint anchor.
        place_footprint(fp, kx, ky, rot, layer, ref_point='shaft')
        fp.SetReference(ref)
        # At a 4.0mm pitch, 36 LEDs' Reference+Value silkscreen text overlaps into an
        # unreadable mass (moses_band's first pass logged 34 silk_overlap violations).
        # Hide both texts on the VU matrix only -- pots/status-LED/connector/holes keep
        # their (uncluttered, useful) silkscreen refs.
        fp.Reference().SetVisible(False)
        fp.Value().SetVisible(False)
        _assert_on_board(fp, w, h)
        print('  %s (col=%s idx=%d) at global(%.2f,%.2f) -> kicad(%.2f,%.2f) layer=%s'
              % (ref, it['col'], it['idx'], it['x'], it['y'], kx, ky, layer))


def place_mounting_holes(board, hole_items, cfg, x0, y0, w, h):
    """Place NPTH mounting holes (baffle screw lugs). MountingHole_2.2mm_M2's anchor,
    F.CrtYd centre and drill are all at its own local (0,0) -- ref_point='courtyard' is
    therefore a no-op offset, but reusing place_footprint() keeps one code path."""
    ref_prefix = cfg['ref_prefix']
    lib = cfg['lib']
    layer = cfg['layer']
    for i, it in enumerate(hole_items):
        ref = '%s%d' % (ref_prefix, i + 1)
        lx, ly = it['x'] - x0, it['y'] - y0
        kx, ky = lx, h - ly
        fp = pcbnew.FootprintLoad(*lib)
        board.Add(fp)
        place_footprint(fp, kx, ky, 0, layer, ref_point='courtyard')
        fp.SetReference(ref)
        _assert_on_board(fp, w, h)
        print('  %s at global(%.2f,%.2f) -> kicad(%.2f,%.2f) layer=%s'
              % (ref, it['x'], it['y'], kx, ky, layer))


# ---------------------------------------------------------------------------
# board build
# ---------------------------------------------------------------------------
def build_board(board_name):
    existing = os.path.join(ROOT, 'hardware', 'main_module', 'pcb', board_name,
                            board_name + '.kicad_pcb')
    if os.path.exists(existing):
        raise RuntimeError('PCB exists; preserve manual placement/routing instead of regenerating it')
    d = BOARDS[board_name]
    fp_mod = load_faceplate()
    PARAMS = fp_mod.PARAMS
    cfs_mod = load_connector_fit_search()

    zones = {n: (a, b, c, dd) for n, a, b, c, dd in fp_mod.pcb_zones(PARAMS)}
    x0, y0, x1, y1 = zones[d['zone']]
    w, h = x1 - x0, y1 - y0
    print('zone %r bbox=(%.2f,%.2f,%.2f,%.2f) -> board %.1f x %.1f mm'
          % (d['zone'], x0, y0, x1, y1, w, h))

    items = d['items_fn'](fp_mod, PARAMS)
    in_zone = [it for it in items
               if x0 - 0.01 <= it['x'] <= x1 + 0.01 and y0 - 0.01 <= it['y'] <= y1 + 0.01]
    group = [it for it in in_zone if it.get('kind', 'pot') == 'pot']
    group.sort(key=d.get('pot_sort_key', lambda it: it['x']))
    led_items = [it for it in in_zone if it.get('kind') == 'led']
    toggle_items = [it for it in in_zone if it.get('kind') == 'toggle']
    vu_items = [it for it in in_zone if it.get('kind') == 'vu']
    mount_items = [it for it in in_zone if it.get('kind') == 'pcb']

    solved = cfs_mod.solve(fp_mod, PARAMS)
    conn_pose = solved[d['zone']]
    assert conn_pose is not None, 'connector_fit_search found no fit for %r' % d['zone']
    conn_deg, conn_cx, conn_cy, conn_w, conn_h = conn_pose
    # Connector courtyard centre in the same board-mm/Y-flipped frame every placed item
    # uses -- needed by _choose_pot_rotation() (pots should point their pins AWAY from
    # this point) before the connector footprint itself is placed further down.
    conn_center = (conn_cx - x0, h - (conn_cy - y0))

    projdir = os.path.abspath(os.path.join(ROOT, 'hardware', 'main_module', 'pcb', board_name))
    os.makedirs(projdir, exist_ok=True)
    out_path = os.path.join(projdir, board_name + '.kicad_pcb')

    board = pcbnew.NewBoard(out_path)
    add_edge_cuts(board, w, h)
    # nudge grazing pots so their COPPER clears the board's copper-to-edge rule (not just
    # sits on the board): a pad merely 0.2mm from the edge still fails copper_edge_clearance.
    edge_margin = pcbnew.ToMM(board.GetDesignSettings().m_CopperEdgeClearance) + 0.1

    # Pot orientation. If the board config sets a fixed 'pot_rotation', use it UNIFORMLY
    # for every pot (RK09L @ 90deg = 3 signal pins DOWN, MP lugs on the sides) -- what the
    # user asked for on the roomy moses_band, where a uniform look beats a per-pot fit.
    # Otherwise fall back to the per-pot auto-fit, which is required on the TIGHT boards:
    # forcing pins-down there drives a pot's through-hole pins straight into the ribbon
    # connector's pads (real hole_to_hole / solder_mask_bridge on eq_block). On the
    # symmetric single-column / single-row boards the auto-fit lands on ONE rotation for
    # all pots anyway, so they still read uniform.
    fixed_rot = d.get('pot_rotation')
    placed_pots = {}  # ref -> (kx, ky) final shaft position (post edge-nudge) for toggle align
    for i, it in enumerate(group):
        ref = '%s%d' % (d['ref_prefix'], i + 1)
        lx, ly = it['x'] - x0, it['y'] - y0
        kx, ky = lx, h - ly
        fp = pcbnew.FootprintLoad(*d['pot_lib'])
        board.Add(fp)
        fp.SetReference(ref)
        if fixed_rot is not None:
            place_footprint(fp, kx, ky, fixed_rot, d['pot_layer'], ref_point='shaft')
            rot = fixed_rot
        else:
            rot = _choose_pot_rotation(board, fp, kx, ky, d['pot_layer'], w, h, conn_center)
        # move any grazing pot inward so every pad clears the copper-to-edge rule -- mais
        # max_shift borne ca a un cheveu : un pot qui bouge sort de son percage (cf. la
        # docstring de _nudge_on_board).
        kx, ky = _nudge_on_board(fp, kx, ky, rot, d['pot_layer'], w, h, margin=edge_margin,
                                 max_shift=0.05)
        _assert_on_board(fp, w, h)
        placed_pots[ref] = (kx, ky)
        print('  %s at global(%.2f,%.2f) -> local(%.2f,%.2f) -> kicad(%.2f,%.2f) rot=%d layer=%s'
              % (ref, it['x'], it['y'], lx, ly, kx, ky, rot, d['pot_layer']))

    led_cfg = d.get('led')
    if led_cfg and led_items:
        assert len(led_items) == 1, (
            'expected exactly one LED item in zone %r, got %d' % (d['zone'], len(led_items)))
        # LED_D5.0mm's anchor (pad 1) is not the body/lens centre: like the pot's shaft,
        # its F.Fab layer carries a circle (the 5mm body outline) offset from the anchor
        # -- reuse ref_point='shaft' (generic F/B.Fab circle search) so the faceplate's
        # (x,y), which denotes the LED body centre / panel light-pipe hole, lands right.
        led_fp = place_single(board, led_items[0], led_cfg['ref'], led_cfg['lib'],
                              led_cfg['layer'], x0, y0, w, h, rot=led_cfg.get('rotation', 0),
                              ref_point='shaft', clear_pots=led_cfg.get('nudge_off_pots', True))
        # Force the LED to the exact same anchor delta off its knob as vu_strip's D37 (user:
        # identical LED-vs-knob geometry across all strips), overriding the faceplate Y.
        delta_pot = led_cfg.get('pos_delta_from')
        if delta_pot:
            rv = board.FindFootprintByReference(delta_pot)
            rp = rv.GetPosition()
            led_fp.SetPosition(pcbnew.VECTOR2I(rp.x + pcbnew.FromMM(LED_POT_DELTA[0]),
                                               rp.y + pcbnew.FromMM(LED_POT_DELTA[1])))
            _assert_on_board(led_fp, w, h)
            print('  %s repositioned to %s + (%.1f,%.1f)mm (match vu_strip LED delta)'
                  % (led_cfg['ref'], delta_pot, LED_POT_DELTA[0], LED_POT_DELTA[1]))

    toggle_cfg = d.get('toggle')
    if toggle_cfg and toggle_items:
        assert len(toggle_items) == 1, (
            'expected exactly one toggle item in zone %r, got %d' % (d['zone'], len(toggle_items)))
        it = toggle_items[0]
        tkx, tky = it['x'] - x0, h - (it['y'] - y0)
        align = toggle_cfg.get('align_y_to_pot')
        if align and align in placed_pots:
            tky = placed_pots[align][1]  # align the switch vertically to the pot's axis (user request)
        fp = pcbnew.FootprintLoad(*toggle_cfg['lib'])
        board.Add(fp)
        place_footprint(fp, tkx, tky, 0, toggle_cfg['layer'],
                        ref_point=toggle_cfg.get('ref_point', 'shaft'))
        fp.SetReference(toggle_cfg['ref'])
        _assert_on_board(fp, w, h)
        print('  %s at kicad(%.2f,%.2f) layer=%s%s'
              % (toggle_cfg['ref'], tkx, tky, toggle_cfg['layer'],
                 (' (y aligned to %s)' % align) if align else ''))

    vu_cfg = d.get('vu_matrix')
    if vu_cfg and vu_items:
        place_vu_matrix(board, vu_items, vu_cfg, x0, y0, w, h)

    mount_cfg = d.get('mount_holes')
    if mount_cfg and mount_items:
        place_mounting_holes(board, mount_items, mount_cfg, x0, y0, w, h)

    conn = d['connector']
    clx, cly = conn_cx - x0, conn_cy - y0
    ckx, cky = clx, h - cly
    # connector_fit_search's box model treats its (w, h) courtyard tuple as w-along-X /
    # h-along-Y AT box-angle 0 -- but the real IDC-Header_2x10_P2.54mm_Vertical footprint's
    # own authored frame is the opposite (long/34.1mm axis along local Y, short/10mm axis
    # along local X): confirmed empirically -- feeding SetOrientationDegrees(0) to this
    # footprint (as tried first for vu_strip) produces a real courtyard 9.95mm(X) x
    # 34.1mm(Y), i.e. TALLER than the 31mm-tall vu_strip board itself (off-board, colliding
    # with RV1/D37 above); feeding 90 (as moses_band's declared angle already does)
    # reproduces the intended flat 34.1mm(X) x 9.95mm(Y) box the search actually validated
    # as obstacle-clear for this zone. 'connector_angle_offset' (default 0, i.e. no change
    # for the 4 already-working boards) corrects this per-board where the declared
    # box-model angle and the real footprint's native axis convention disagree.
    # 'connector_angle' (absolute, if set) wins -- used to force the 2x10 IDC VERTICAL
    # (angle 0 -> 10mm(x) x 34.1mm(y)) on the tall moses_band board, which frees comfortable
    # space around it instead of the wide horizontal band. Else fall back to the fit-search
    # angle + the per-board box-model correction offset.
    real_conn_deg = d['connector_angle'] if 'connector_angle' in d else conn_deg + d.get('connector_angle_offset', 0)
    between = d.get('connector_between_pots')
    if between:
        # Vertical JST centred in the channel between two pots: x = midpoint of the two pot shafts,
        # y = board centre (so the ~13mm-tall connector sits fully on the ~18mm board). The narrow
        # pad column clears the pot pins; the courtyard grazes the MP tabs (accepted) -> no nudge.
        r1 = '%s%d' % (d['ref_prefix'], between[0] + 1)
        r2 = '%s%d' % (d['ref_prefix'], between[1] + 1)
        ckx = (placed_pots[r1][0] + placed_pots[r2][0]) / 2.0
        cky = h / 2.0
    fp = pcbnew.FootprintLoad(*conn['lib'])
    board.Add(fp)
    place_footprint(fp, ckx, cky, real_conn_deg, conn['layer'], ref_point='courtyard')
    fp.SetReference(conn['ref'])
    if not between:
        # obstacle-aware: slide the connector off any pot through-hole pad in its courtyard
        _nudge_connector(board, fp, w, h)
    if d.get('connector_hcenter'):
        # Centre the connector horizontally on the board (user request for the narrow strips).
        # Its post-nudge Y band is already pot-free, so an X shift stays clear; this also pulls
        # the wide 2x6 shroud fully on-board (24mm courtyard centred on the 24.1mm width).
        C = _crtyd_bbox(fp)
        dx = w / 2.0 - (C[0] + C[2]) / 2.0
        # Only centre if the centred courtyard stays clear of every pot pad -- on a wider board
        # the pots sit mid-width, so blind centring can drop the connector onto a pot (real
        # hole_to_hole/mask clash). If centring would collide, keep the obstacle-aware spot.
        pot_pads = []
        for f in board.GetFootprints():
            if f is not fp and f.GetReference().startswith('RV'):
                for p in f.Pads():
                    pb = p.GetBoundingBox()
                    pot_pads.append([pcbnew.ToMM(pb.GetLeft()), pcbnew.ToMM(pb.GetTop()),
                                     pcbnew.ToMM(pb.GetRight()), pcbnew.ToMM(pb.GetBottom())])
        centred = [C[0] + dx, C[1], C[2] + dx, C[3]]
        if abs(dx) > 1e-3 and not any(_rects_overlap(centred, pad) for pad in pot_pads):
            pos = fp.GetPosition()
            fp.SetPosition(pcbnew.VECTOR2I(pos.x + pcbnew.FromMM(dx), pos.y))
            print('  h-centred connector (dx=%+.2fmm)' % dx)
        elif abs(dx) > 1e-3:
            print('  h-centre skipped (would hit a pot) -- kept obstacle-aware spot')
    # Connector is on B.Cu but its pads' XY still must land within the board outline.
    _assert_on_board(fp, w, h)
    print('  %s at global(%.2f,%.2f) deg=%.1f(+%.1f offset) -> local(%.2f,%.2f) -> kicad(%.2f,%.2f) layer=%s'
          % (conn['ref'], conn_cx, conn_cy, conn_deg, d.get('connector_angle_offset', 0),
             clx, cly, ckx, cky, conn['layer']))

    board.Save(out_path)
    # KiCad has no RK09 3D model -> swap the whole stock pot model block for the vendored
    # Alps STEP + its fixed seating transform (see POT_MODEL_BLOCK).
    with open(out_path) as f:
        txt = f.read()
    txt2, n = re.subn(POT_MODEL_STOCK_BLOCK_RE, POT_MODEL_BLOCK, txt, flags=re.S)
    if n:
        with open(out_path, 'w') as f:
            f.write(txt2)
        print('  repointed %d pot 3D model block(s) -> vendored Alps STEP' % n)
    print('wrote', out_path)
    return out_path


if __name__ == '__main__':
    build_board(sys.argv[1] if len(sys.argv) > 1 else 'eq_block')
