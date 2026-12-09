# SPDX-License-Identifier: PolyForm-Shield-1.0.0
# -*- coding: utf-8 -*-
"""
nexus-preamp — Main Module faceplate generator (Autodesk Fusion 360 script).

Generates the front faceplate of the main module: a 480 x 176 x 2 mm black-painted
steel sheet carrying every main-module control (mirror of the webapp UI), plus a
double LED VU per Moses band. Connectivity lives on the rear panel; the faceplate
holds controls only.

HOW TO USE
----------
1. Fusion 360 -> Utilities -> ADD-INS -> Scripts and Add-Ins (Shift+S).
2. "+" -> add this file's folder -> select "main_module_faceplate" -> Run.
3. The script (re)builds the faceplate + mockups. Re-running deletes the old build
   and rebuilds, so the workflow to tweak the layout is: edit a value in PARAMS
   below, save, re-run. Everything reflows.

PARAMETRIC — single source of truth
-----------------------------------
All geometry derives from the PARAMS dict (millimetres). The script also mirrors these
into Fusion *User Parameters* (fp_*) for reference. Spacing (col_pitch / left_row_ys /
eq_pitch / moses_band_pitch / vu_*) and cap sizes (cap_small_d / cap_medium_d) live here.

INSTANCED MOCKUPS — edit once, propagate everywhere
---------------------------------------------------
Caps, toggles and VU lenses are built as **component definitions** placed as
**occurrences** (linked instances). Editing the geometry, size or appearance of
`Cap_Small` / `Cap_Medium` / `Toggle` / `VU_Lens` updates every instance at once.

Spec: docs/superpowers/specs/2026-06-28-main-module-faceplate-design.md
"""

import math
import os
import traceback

try:
    SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
except NameError:
    SCRIPT_DIR = os.getcwd()

# adsk is only available inside Fusion. Guard the imports so the pure layout functions
# (left_block / eq_row / moses_bands / mounting / block_headers ...) can be imported by the
# host-side PNG label generator (tools that have no Fusion runtime).
try:
    import adsk.core
    import adsk.fusion
except ImportError:
    adsk = None

COMPONENT_NAME = 'MainModuleFaceplate'
# Component definitions that get instanced (deleted + rebuilt on re-run).
INSTANCED_NAMES = ['Cap_Small', 'Cap_Medium', 'Cap_Master', 'Cap_EQ', 'Toggle', 'VU_Lens', 'Gain_LED',
                   'VU_LED', 'VU_LED_Amber', 'VU_LED_Red', 'VU_LED_Green', 'VU_Baffle',
                   'Master_VU_LED_Amber', 'Master_VU_LED_Red', 'Master_VU_LED_Green',
                   'Master_VU_Baffle']
MOCKUPS_NAME = COMPONENT_NAME + '_Mockups'
LABELS_NAME = COMPONENT_NAME + '_Labels'

# ----------------------------------------------------------------------------------
# Parameters (millimetres). Edit and re-run to reflow the whole plate.
# ----------------------------------------------------------------------------------
PARAMS = {
    # Plate
    'plate_w': 480.0,
    'plate_h': 176.0,
    'plate_t': 3.0,         # 3 mm (2026-10-03) : anodised aluminium in production ; was 2 mm steel
    'fold_h': 12.0,         # enclosure fold depth over the plate TOP and BOTTOM: behind-plate
                            #   keep-out bands y<fold_h and y>plate_h-fold_h (PLACEMENT_CONSTRAINTS.md).
                            #   SINGLE SOURCE for the 12mm fold — consumed by connector_fit_search.py
                            #   (the placement gate), test_pcb_zones_clear_the_enclosure_folds, and the
                            #   render --zones overlay. Do not re-hardcode 12 anywhere.
    'ear_w': 20.0,          # side mounting-ear width (480 faceplate vs 440 box -> 20 each side)
    'open_margin': 40.0,    # horizontal keep-out from EACH plate edge: visible controls only in
                            #   open_margin < x < plate_w-open_margin (400mm box opening, x=40..440).
                            #   = ear_w (20) + box front frame (20). SINGLE SOURCE for the L/R
                            #   deadzone — test_layout OPEN_MIN/MAX and the render --zones overlay
                            #   both read it (horizontal analogue of fold_h). See PLACEMENT_CONSTRAINTS.md §2.
    'margin': 25.0,         # inner control-area margin from plate edge (over the box opening)

    # Left block (inputs A/B/C/D + Returns): 5 columns x 6 rows
    'col_pitch': 33.0,      # 20 mm clear between adjacent send caps (Ø13)
    'left_x0': 54.8,        # centre x of first (leftmost) column. Shifted right (was 43.5) so col-A's
                            #   Gain LED (top-left of the knob) + its full PCB FOOTPRINT (gain_led_body)
                            #   clear the 1mm keep-out margin inside the 400mm opening (x>=41). The LED
                            #   footprint is the leftmost feature. (col_pitch untouched.)
    'left_y0': 154.0,       # centre y of top row (row 0); kept for headers reference
    # Per-row centre y (top->bottom) for the 4 INPUT columns (A-D): rows 0-3 (Gain + EQ
    # High/Mid/Low) packed tight (fine, rarely-touched trims), then a generous break before
    # the two FX sends so the performance sends get room for hard grabs (~17 mm break,
    # ~19 mm between the sends).
    'left_row_ys': [154.0, 132.0, 110.0, 88.0, 55.0, 22.0],
    # Returns column (5th): uniform vertical spacing, but anchored top & bottom to the input
    # block — FX A Gain (row 0) level with the other Gains (y=154), and the FX B High cut
    # (row 5, bottom) level with the FX B sends (left_row_ys[5]=26). 6 rows evenly spread
    # over [154 .. 26] -> pitch 25.6.
    'returns_row_ys': [154.0, 127.6, 101.2, 74.8, 48.4, 22.0],

    # Right-top: EQ 13-band single row
    'eq_x0': 208.3,         # centre x of first EQ pot (right section compressed to the 400 mm
                            #   opening; ~26 mm corridor from the returns column)
    'eq_pitch': 18.65,      # uniform (INVARIANT §3). 18.65 (was 19.0): the EQ uses the SAME RK09L
                            #   pot as everything (12.5mm component), so the last band (16k) needs
                            #   this tiny uniform squeeze to clear the 1mm keep-out margin (x<=439).
    'eq_y': 154.0,          # aligned with left row 0 (input Gain knobs)
    'eq_count': 13,
    'eq_conn_extend_down': 5.5,  # zone extends this far below the EQ pots for the flat JST-PH loom
                                 #   header. 5.5: enough for the header to clear (connector_fit) AND
                                 #   keeps >=1mm EQ<->Moses (test); the RK09L body already extends low.
    'eq_zigzag': 0.0,       # >0 = raise every other EQ knob by this many mm (0 = straight row)

    # Right-bottom: Moses 4 bands
    'moses_x0': 238.75,     # centre x of band 1 (= eq_x0 + 30.47: aligns band-1 left pot with EQ pot 1)
    'moses_band_pitch': 60.57,  # spread so band-4 baffle right frame lands flush at x=440 (400 mm opening);
                               # baffle band-4 right frame lands flush at x=440)
    'moses_bands': 4,
    # Moses per-band local layout (offsets in x relative to band centre xc, absolute y).
    # Two pot columns (left/right) + medium Makeup + Kill toggle.
    'm_dx_left': -27.97,    # left pot column x offset (Attack/Threshold) — pulled 2.5mm right toward
                            # the right column (17.5mm column gap: between the original 20 and tight 15)
    'm_dx_right': -10.47,   # right pot column x offset
    # The 4 comp pots form a zigzag (18mm steps). Their cluster centre is set to the VU column
    # centre (vu_y0 + (vu_count-1)*pitch/2 = 79.61) so the controls sit vertically centred facing
    # the VU meter. (Was 113.61/95.61/77.61/59.61 → cluster centre 86.61, 7mm too high; shifted -7.)
    'm_y_rel': 106.61,      # Release  (right col)
    'm_y_atk': 88.61,       # Attack   (left col)
    'm_y_rat': 70.61,       # Ratio    (right col)
    'm_y_thr': 52.61,       # Threshold(left col)
    'm_makeup_dx': -19.22,  # Makeup/Gain (medium) x offset — midpoint of the two pot columns (-27.97, -10.47)
    # Makeup et Kill montent ENSEMBLE de 1.4mm (28.5 -> 29.9) : les pots sont tous a 90 deg,
    # broches vers le sud, et la rangee de broches de Makeup (la plus basse) a besoin de
    # 8.9mm sous son axe (7.5 de deport + 0.9 de demi-pastille + 0.5 de regle cuivre/bord).
    # Les deux bougent du meme pas pour rester alignes ; voir MOSES_POT_PIN_REACH plus bas.
    'm_makeup_y': 29.9,     # lowered 4mm from original 32.5 to clear VU labels above, +1.4 pour les broches
    'm_toggle_dx': 9.03,    # Kill toggle x offset — midpoint of the two VU columns (3.03, 15.03)
    'm_toggle_y': 29.9,     # same row as band Makeup (doit suivre m_makeup_y a l'identique)

    # Hole diameters
    'pot_hole_d': 9.5,      # all potentiometers (Alps RK09L, M9x0.75 bushing). 9.5, not 9.0: a 9.0
                            #   hole on a 9.0 thread is ZERO radial clearance, so laser tolerance or a
                            #   tenth of pitch error between the pots of one PCB binds the plate.
                            #   0.25 mm radial; the M9 nut + washer cover it on the front.
    # Anti-rotation lug of the RK09L (Alps drawing No.4, confirmed on the vendor STEP): a
    # 2.0 x 0.8 mm tab of the metal frame, 5.6..6.4 mm from the axis on the PIN side, standing
    # 0.8 mm proud of the mounting surface -- i.e. 0.9 mm INTO the plate at pcb_gap 10.0. Every
    # RK09L is placed pins-south (rotation 90, see MOSES_POT_PIN_REACH), so the lug is always at
    # (x, y - 6.0) on the plate. Each pot hole is therefore a KEYHOLE: the round hole plus a
    # notch running down to the lug, one closed contour (a separate slot would leave a 0.65 mm
    # web of plate between it and the hole). Square-ended: a rounded end would clip the lug's
    # corners. 0.2 mm clearance on every side of the lug.
    'pot_lug_notch_w': 2.4,   # notch width (lug 2.0)
    'pot_lug_notch_r': 6.6,   # notch end, from the pot axis (lug outer face 6.4)
    'eq_lug_notch': False,    # EQ pots: plain round hole, NO notch. Their 10 mm cap (r 5) left
                              #   1.6 mm of notch showing below every knob. The lug of each of the
                              #   13 EQ RK09L is CUT OFF at assembly instead (flush with the frame);
                              #   the shared EQ PCB, held by several bushings, still stops rotation.
    'toggle_hole_d': 12.5,  # Moses Kill toggles (NKK MN11B2B1W03, M12x1 bushing)
    'mount_hole_d': 4.5,    # M4 clearance, ears (= obround width / circle dia)
    'mount_slot_len': 8.0,  # mounting holes are obrounds (rounded-end slots): total length
                            # along the slot axis (>= mount_hole_d). Set == mount_hole_d for a
                            # plain circle. ~3.5 mm of screw travel here for alignment.
    'mount_slot_vertical': False,  # True = slot runs vertically (height adjust); False = horizontal
    'mount_open': True,     # True = edge-opening notches: each ear slot runs OUT through the nearest
                            # plate edge so the plate slides onto pre-set screws. False = closed obround.
    'mount_slot_depth': 13.0,  # plate edge -> tip of the rounded inner end (matches the original
                               # faceplate); the screw rests against this rounded end.
    'mount_open_overshoot': 2.0,  # how far the open slot runs past the plate edge (for a clean cut)
    # Box screws: the plate is screwed to the FRONT of the Sintron 4U box (Reichelt "SIN 4 HE SW",
    # 440 x 290 x 176), 4 screws, 2 per side panel. Hole centres measured on the box's original
    # front panel (same 480 x 176 plate), bottom-right hole: 31.5 from the side edge, 29.3 from the
    # bottom; the 4 are taken symmetric (left/right, top/bottom). Countersunk M4 (DIN 7991 / ISO 10642,
    # head 8.96 max) flush with the front: through hole + 90 deg countersink on the FRONT face. The
    # countersink only exists in the STEP (export_plate_stl.py) -- a 2D DXF cannot say it.
    # M4, not M3 (Leo, 2026-10-23): the box flanges have PLAIN 4.5 mm holes (no thread) and the
    # original panel was held by the box's front handles, whose threaded studs measure 3.7-3.8 mm
    # (M4). The plate must stay handle-compatible, so the hole passes M4; without handles it is a
    # DIN 7991 M4 from the front + washer + nut behind the flange. The first two plates (JLCCNC,
    # 15/10) were cut at 3.4 / 6.9 for M3 and are reworked by hand (drill 4.5, countersink 9.2).
    'box_screw_inset_x': 31.5,  # plate side edge -> hole centre
    'box_screw_inset_y': 29.3,  # plate bottom (and top) edge -> hole centre
    'box_screw_d': 4.5,         # M4 clearance (original panel: 4.0, box flange: 4.5)
    'box_screw_csk_d': 9.2,     # countersink diameter at the front face, 90 deg (DIN 7991 M4 head 8.96 max)

    # Edge treatments (safety / finish) — round or break the sharp steel edges so nobody
    # gets cut on the raw 2 mm sheet. corner_r / vu_win_r are done at sketch level (free);
    # the rest are 3D fillet/chamfer features on the plate body (skipped in fast_iter).
    'corner_r': 4.0,          # fillet on the 4 outer plate corners (vertical edges) — 0 = sharp
    'slot_mouth_r': 2.0,      # fillet on the re-entrant corners where each ear mount-slot opens
                              #   through the plate edge (the sharp "prongs") — 0 = sharp
    'vu_win_r': 0.8,          # corner radius on the VU LED windows : 0.8 = a O1.6 end mill on 3 mm (2026-10-03,
                              # production is MILLED). Drawn as arcs in the cut DXF ; Fusion still applies it
                              # as a 3D fillet after the cut. The white linings get the same radius minus the gap.
    'hole_front_cham': 0.3,   # micro chamfer on the FRONT rim of every round hole (pots / toggles /
                              #   Gain LEDs) — deburr + clean nut/washer seat — 0 = off
    'edge_break': False,      # True = small chamfer around the whole front+back outer perimeter
                              #   (deburr). Usually a physical finishing step + heavy in the model, so opt-in.
    'edge_break_size': 0.4,   # perimeter edge-break chamfer size (mm)

    # Master output bridge + Booth — modular PCB layout:
    #   ONE reusable PCB (knob + 18 LEDs extending left), used TWICE in the same orientation:
    #   PCB 1: Master knob at master_x, its VU bars extend left
    #   PCB 2: Booth knob at booth_x,  its VU bars extend left (toward master)
    #   booth_x = master_x + 2*inner + (n-1)*pitch so the master knob is EQUIDISTANT (= inner)
    #   from its own VU cluster on the left and Booth's VU cluster on the right → symmetric about master.
    'master_x': 320.64,       # centre x = visual centre of the Moses block: bbox of everything you SEE
                              # (leftmost = Attack cap edge 204.28, rightmost = band-3 VU edge 436.99).
    'master_y': 22.0,         # knob centre y (aligned with bottom input row)
    'master_cap_d': 18.0,     # Dedicated Master knob; other medium knobs stay 15 mm
    'strip_layout_cap_d': 15.0,  # Existing VU/PCB geometry reference, independent of front knob
    'master_vu_count': 18,    # segments per horizontal bar (18 to match Moses vu_count → one baffle STL)
    'master_vu_pitch': 4.0,   # segment centre-to-centre along X
    'master_vu_w': 2.0,       # segment window width (X) — thin
    'master_vu_h': 6.0,       # segment window height (Y) — tall
    'master_vu_gap': 7.0,     # knob rim -> first segment gap. 7mm (was 5) pushes the VU away from the
                              # knob on both sides → widens the seam between the two reusable boards to
                              # 3mm (gap = cap_r + gap - 2*ec - max(cap_r, LED) = 7.5+7-2-9.5). booth_x follows.
    'master_vu_level_y': 26.0,  # y of the level bar (top) — flanks the knob upper half
    'master_vu_gr_y': 17.0,     # y of the gain-reduction bar (below level) — 9mm below level_y
                                # (= the Moses inter-column spacing, so ONE baffle STL fits everywhere)
    'master_vu_red_count': 3,   # outermost segments red (center-out grade)
    'master_vu_amber_count': 4, # next amber; rest (near knob) green
    'booth_x': 419.64,        # Booth knob centre = master_x + 2*inner + (n-1)*pitch = 320.64 + 31 + 68.
                              # Places Booth's VU cluster symmetric to Master's about the master knob.
    'booth_y': 22.0,          # keep == master_y (same output line)
    'strip_idc_reserve': 7.5, # extra board height (Y) above the VU baffle on the Output Strip for the
                              # flat-mounted SINGLE 2x10 IDC header per board (Master/Booth: matrix + pot
                              # + rails on ONE ribbon to the mother). 4.5 -> 7.5 (2026-07-17): validated by
                              # hardware/common/kicad/tools/connector_fit_search.py (fits at 0 deg).
    'moses_y_shift': 24.5,    # raise the whole Moses block by this much to open the Master band below.
                              # 24.5 (was 22.5, +2 on 2026-07-17 for the strip_idc_reserve 7.5 bump —
                              # single-connector ribbons; fit proven by connector_fit_search.py) opens
                              # room under Moses for the taller Output Strip; relies on vu_count=18
                              # keeping the Moses VU top clear of the EQ row PCBs (~y147.5).
                              # Moses PCB top @18LED = 140.1 → ~7.4mm to EQ.

    # PCB fixation holes — all removed (baffle screws hold VU PCBs, pot nuts hold input PCBs).
    'pcb_mount_hole_d': 3.2,  # M3 clearance (kept for reference)
    'pcb_mount_holes': [],

    # VU LED windows (per band: 2 columns = level + gain-reduction)
    'vu_led_w': 6.0,
    'vu_led_h': 2.0,
    'vu_led_pitch': 4.0,
    'vu_count': 18,         # 18 (was 20): shortens the VU column 8mm at the top so the Moses block can
                            # be raised (moses_y_shift) to open Output-Strip room without hitting the EQ
                            # row PCBs above. Master/Booth also 18 → one baffle STL stays valid.
    'vu_y0': 45.61,         # centre y of bottom LED window
    'vu_dx_a': 4.53,        # +x from band centre: VU column A (level). The 2-column group stays
                            # centred on x=+9.03 (= m_toggle_dx) but the column-to-column spacing is
                            # 9mm (was 12) to MATCH the Master/Booth bar spacing (gr_y 17 / level_y 26)
                            # so ONE 3D baffle part works everywhere (Moses = Master baffle rotated 90°).
    'vu_dx_b': 13.53,       # +x from band centre: VU column B (gain reduction) — 9mm right of col A
                            # (group midpoint = 9.03, unchanged; windows/baffle/screw-lugs all follow)

    # VU LED colours. Left column (level) is all amber. Right column (gain reduction) grades
    # from the TOP down: vu_red_count red, then vu_amber_count amber, the rest green.
    'vu_red_count': 3,
    'vu_amber_count': 4,

    # Individual VU LEDs (THT rectangular) + 3D-printed light baffle (egg-crate).
    # When vu_assembly is True the single translucent VU_Lens block is replaced by one
    # rectangular amber LED per window AND one per-band baffle: a grid that gives each LED
    # its own light-isolated cell, sandwiched between the PCB (z = -pcb_gap) and the faceplate
    # back face, screwed onto the PCB (M2) at the lower-left + upper-right corners.
    'vu_assembly': True,
    'build_master_vu_mockup': True,  # translucent lens blocks in the Master VU windows (render)
    'pcb_gap': 10.0,        # PCB top face -> faceplate back face clearance (mm)
    'led_body_w': 2.2,      # WS2812B-2020 body along the cell's LONG axis (2026-10-05 ; XL-3210 3.2 x 1.0 before,
                            #   a side-view part ; 5.5 mm THT rect LED before that)
    'led_body_h': 2.0,      # WS2812B-2020 body across the cell
    'led_body_z': 0.84,     # WS2812B-2020 height on the PCB (datasheet p.2), top view
    'baffle_lining_z0': 2.0,    # foot of each white lining above the PCB (2026-10-15, comb turned upside down) :
                                #   the linings are plain tubes that stop ABOVE the LED (0.84 mm), 1.16 mm of air.
                                #   Before, they ran down to the PCB, notched around the 2.0 mm LED (wider than the
                                #   1.56 cavity) : the LED touched the lining (heat) and the notch roof was a single
                                #   0.42 line to bridge (Clement). Below this the cell is open between black walls.
    'baffle_wall_t': 1.0,   # egg-crate internal wall thickness (rows + column divider)
    'baffle_frame_t': 1.0,  # outer frame wall thickness around the band's LED zone
    'baffle_corner_r': 1.5, # printed black frame : radius of its OUTER vertical corners (frame and lugs), so it
                            #   does not bite the hand (2026-10-15). Convex corners only : a concave one would add
                            #   material outside the validated footprint. 1.5 leaves 0.79 mm of wall at a corner.
    'baffle_clear': 0.2,    # gap between the comb plate's top (on the black walls) and the faceplate back face
    # Three-material VU baffle (hardware/main_module/vu_baffle/) : BLACK walls (no bleeding between
    # segments), WHITE lining inside each cell (recycles the light the black walls would absorb),
    # TRANSLUCENT ceiling on top, flush with the plate front.
    # 2026-10-03 (Leo) : the white linings go THROUGH the plate, and the translucent part is only a
    # thin ceiling on top of them, flush with the front. The plate windows are therefore the lining
    # outline plus baffle_win_clear (vu_window_size()), rounded rectangles (vu_win_r) for milling.
    'baffle_lining_t': 0.42,    # white skin on the 4 walls of each cell : ONE extrusion line (0.42 = the line width
                                #   of a 0.4 nozzle on the Bambu that prints it, 2026-10-12 ; was 0.4). Grows inward :
                                #   the lining outline, hence the plate window, does not move.
    'baffle_ceiling_t': 1.0,    # translucent ceiling on top of each lining, flush with the plate front
    'baffle_ceiling_chamfer': 0.2,  # lead-in chamfer on the ceiling's front edge (the plate slides over it)
    'baffle_plug_h': 1.0,       # plug under each ceiling, down into its lining's cavity : printed apart from the
                                #   comb (2026-11-11, Leo), a flat ceiling only sat on the lining's 0.42 rim, held
                                #   by glue alone and centred by nothing. 1.0 = 5 layers of 0.2. Solid, so the
                                #   light crosses ceiling + plug (2 mm) at the centre : more diffusion, a bit dimmer
    'baffle_plug_clear': 0.05,  # plug to lining cavity, per side (cavity 5.56 x 1.56 -> plug 5.46 x 1.46). Chosen on
                                #   test sets from 0.01 to 0.30 (2026-11-13, Leo, X2D), clear PETG 'ice' profile (0.1 layers,
                                #   0.5 lines, flow 1.01) into the white comb printed the right way up (plugs go into the
                                #   linings' last layers). 0.2 fitted the comb printed upside down ; re-test if either changes
    'baffle_ceiling_lock': False,  # False (default) : separate ceiling, plain plug, a dot of glue (2026-11-12, Leo).
                                #   True : comb printed as ONE white + translucent part (2026-11-11, variant B of the
                                #   3D comparison). PLA and PETG do not bond, so the ceiling is held by its SHAPE :
                                #   at the two short ends a white bead juts into the cavity just under the ceiling,
                                #   and the translucent plug has a narrow neck beside the bead and a full-width head
                                #   under it -- pulled out, the head hits the bead. No clearance between the two
                                #   materials (co-printed). One comb held perfectly, but six on a plate failed : the
                                #   36 ceilings are tiny PETG islands on the bed and lifted once only PLA was left
                                #   printing (even with a brim) ; printed the other way up (tubes on the bed) the PETG
                                #   lands on PLA it does not stick to and strings. Kept for a single comb at a time.
    'baffle_lock_bead': 0.3,    # bead jut into the cavity, per short end (cavity 5.56 -> neck 4.96)
    'baffle_lock_h': 0.48,      # height of the bead (= of the neck) and of the head : 2 layers of 0.24 each
    'baffle_win_clear': 0.15,   # lining outside to window edge, per side. The comb floats 0.3 in the frame,
                                # so the plate centres the linings ; 0.15 keeps 1.3 mm of aluminium between two
                                # windows at the 4 mm LED pitch (0.25 would leave 1.1)
    # Printed as TWO parts that slide together in one move (2026-10-02, advice of Leo's printer) :
    # a black FRAME (walls, lugs) and a COMB (white plate + 36 linings, translucent ceilings fused on
    # top, a two-material print). Since 2026-10-15 the comb is UPSIDE DOWN : its plate lies on top of
    # the black walls, just under the faceplate, and the linings hang into the cells (dropped in from
    # above, held down by the faceplate ; printed ceilings on the bed).
    'baffle_fit_clear': 0.3,    # gap between the white linings and the cell walls (frame / comb) ; 0.2..0.4
    'baffle_comb_t': 0.72,      # white comb plate on top of the frame walls, perforated at each cavity
                                #   0.72 = 3 layers of 0.24 (2026-10-12 ; was 0.6, which fell between two layers)
    'baffle_pilot_d': 2.2,      # ALL baffle lugs (Moses and Master/Booth, one printed part) : pilot hole, an
                                # M2 x 8 (ISO 7045) from UNDER the PCB cuts its own thread (as the light guide) --
                                # no room for a nut under the plate, and no screw through the front panel.
                                # 2.2 is the DRAWN size, chosen on the printed test block (gen_test_trous.py,
                                # 2026-11-11, Leo) : a small vertical FDM hole prints undersize, and the drawn
                                # 1.7 came out too tight for the screw to start. Re-test if printer/material change.
    'baffle_cell_mx': 0.5,  # LED clearance per side inside a cell (X) -> cell = window + 2*
    'baffle_cell_my': 0.5,  # LED clearance per side inside a cell (Y)
    'baffle_screw_d': 2.4,  # PCB keep-out diameter around each baffle screw (zones, tests) ; no longer cut in the plate
    'baffle_lug': 6.0,      # square screw-lug size (Moses: left-side tabs between pot rows;
                            # Master VU: LL + UR corners)
    'moses_baffle_lug_dy': -2.7,  # shift both moses baffle screw lugs down 2.7mm so their PCB
                            # holes clear the right-column pots' MP lugs (pins-down orientation).
                            # Moves PCB holes + baffle lugs together; baffle STL must be re-cut.

    # Mockup caps / toggles / VU lenses
    'cap_small_d': 13.0,
    'cap_medium_d': 15.0,
    'eq_cap_d': 10.0,       # EQ knobs: smaller 10mm cap (front knob only, does NOT affect the PCB —
                            #   the board is bound by the RK09L component). Keeps finger room at eq_pitch.
    'cap_h': 15.0,
    # REAL front knobs (2026-10-24, AliExpress), drawn in Fusion and in the 2D renders ONLY. The
    # cap_*_d above stay the LAYOUT REFERENCE: label_xy() places the engraved labels from them and
    # pcb_zones() sizes the Moses / Master boards from them, and both are already fabricated (plates
    # JLCCNC 15/10, boards JLC 16/10) -- changing them would move the engraving off the cut plate.
    #   EQ            : D-bore knob 9.5 x 11 (black, white line; all pots are at 90 deg, so a D
    #                   bore points the same way on every board)
    #   small (inputs, FX, Moses settings): Tongxuan knurled alu 12.5 x 15, set screw, black
    #                   (Moses settings: 9.5 D-bore also bought, to compare on the first build)
    #   medium + master: Tongxuan knurled alu 14 x 14, set screw, gold
    'knob_eq_d': 9.5,
    'knob_small_d': 12.5,
    'knob_medium_d': 14.0,
    'knob_master_d': 14.0,
    # Cap top relief (silver): chamfer bevel + carved indicator cursor.
    'cap_cham_dist': 1.2,     # chamfer width on the top outer edge
    'cap_cursor_w': 1.4,      # carved cursor groove width
    'cap_cursor_depth': 1.2,  # carved cursor groove depth (from the top face)
    'cap_cursor_inset': 0.0,  # gap from the outer rim where the cursor stops
                              # (0 = runs all the way out, cutting through the ring)
    'toggle_base_d': 11.0,
    'toggle_base_h': 3.0,
    'toggle_lever_d': 4.0,
    'toggle_lever_h': 12.0,
    'toggle_tilt_deg': 25.0,  # lean the lever up (toward +Y) as if switched on (0 = upright)

    # 3 mm indicator LED at the bottom-right of each input/returns Gain knob (the medium caps)
    'gain_led_d': 3.0,        # 3mm RGB THT light-pipe HOLE dia (faceplate cut / clears the 15mm cap)
    'gain_led_body': 5.0,     # RGB 4-pin LED PCB FOOTPRINT extent (pads) — what the board Edge.Cuts
                              #   must contain (bigger than the Ø3 hole). Used by pcb_zones, not the cut.
    # vu_strip / Booth status LED delta -- DECOUPLED from the gain LED: the VU knob is boxed in
    # (VU bars ~7mm to the left, IDC connector on the top edge, board edges right/bottom), so
    # there is NO spot that clears the 15mm cap. Best available: the ~7mm gap just left of the
    # knob (DRC-clean vs the VU LEDs and pot pads); the cap still slightly overhangs it -- vu is
    # simply too cramped for a 5mm LED beside a 15mm knob. Flagged to the user.
    # vu status LED: was (-8,+8) like the gain LED (uniform), but that pushed the IDC connector
    # hard against the board top edge (only ~0.25mm). Rotated 15 deg CCW about the knob, SAME
    # radius 11.31mm -> (-9.80, +5.66): the LED drops lower-left, tucked between the booth knob
    # (~0.55mm) and the VU bars (~0.70mm), which drops the connector-lane FLOOR and lets the
    # connector descend to ~1mm from the edge (slack 0.45 -> 1.95mm). connector_fit_search reads
    # booth_led (not gain_led) for this obstacle, so the gate reflects it.
    'booth_led_dx': -9.80,    # = 11.31mm @ 150deg (15 CCW off the old 135deg top-left)
    'booth_led_dy': 5.66,     # lower + slightly more left than the gain LED (booth is boxed in)
    # UNIFORM LED<->knob delta everywhere (design rule): the gain LEDs (inputs A-D + Returns
    # FX A/B) use the SAME delta as the booth status LED = 11.31mm @ 150deg (15 CCW off the old
    # 135deg top-left). Rotation keeps the radius, so the ~2.3mm cap clearance is unchanged; the
    # LED just sits lower + more left. Lower LED drops the top-row strip top from 163.5 to 161.5
    # -> 2.5mm under the 12mm fold (was 0.5mm). Keep == booth_led_dx/dy (one look on every knob).
    'gain_led_dx': -9.80,     # matches booth_led_dx (uniform). The PCB RGB-LED delta
    'gain_led_dy': 5.66,      # (LED_POT_DELTA in gen_daughter_pcb.py) is re-derived in sync so
                              # the panel light-pipe holes align with the real PCB LEDs.

    # Mounting holes (ears): y positions, x fixed at ear centres. Bottom slot bottom edge sits
    # 35 mm above the plate bottom (matches original): y = 35 + width/2 = 37.25; top mirrored.
    # Only top + bottom per ear (middle dropped) -> 2 per ear, 4 total.
    'mount_ys': [37.25, 138.75],

    # Flags
    'fast_iter': False,     # True = plate + holes ONLY (skips mockups AND labels) for a
                            # few-second rebuild while tuning the layout; flip back to False
                            # for the full render. Overrides build_mockups / build_labels.
    'build_mockups': True,  # caps / toggles / VU lenses / Gain LEDs (instanced components)
    'mockup_fast': False,   # True = simple geometry (plain cylinders), much faster;
                            # False = detailed caps (chamfer + cursor) + realistic toggles
    'build_gain_leds': True,  # 5 mm LED + hole beside each input/returns Gain knob
    'build_pcb_zones': True,  # green PCB envelope rectangles (sketch on XY, no cut)
    'pcb_edge_clear': 1.0,   # LED-to-PCB-edge clearance (mm) — fab minimum
    'pcb_screw_clear': 2.5,  # clearance ring around baffle screw holes (mm)
    # --- Real PCB component footprints (what the board Edge.Cuts must contain). The CAPS above
    # (cap_small_d/cap_medium_d) are the KNOBS in FRONT of the plate — they overhang freely and do
    # NOT constrain the PCB. Zones bound THESE component fields, not the caps (see PLACEMENT §2). ---
    'pot_body_w': 12.5,      # RK09L pad/tab field, HORIZONTAL (terminals sideways) — = connector_fit POT
    'pot_body_h': 9.4,       #   input / returns / Moses / master-booth pots
    'eq_pot_body_d': 12.5,   # EQ uses the SAME RK09L pot as everything (12.5mm component) — the PCB
                             #   is bound by this, NOT the (smaller) eq_cap_d knob. Fit via eq_pitch.
    'eq_pcb_side_margin': 0.6,  # copper-to-edge clearance beyond the outer RK09L mounting tabs
    'pcb_keepout_clear': 1.0,  # min gap: PCB zone -> enclosure keep-out (fold/deadzone) AND between PCBs
    'input_conn_extend': 0.0,  # input strip: IDC stands vertical, fits within the pot body -> no widening
    'returns_conn_extend': 3.2,  # returns strip: IDC lies flat (18.9mm), wider than the pot body
    'build_labels': True,   # silkscreen text sketches (on the front face)
    'label_h': 3.0,         # CAP height of the labels (Fusion's sketch-text height), not the em
    'label_font': 'Manrope-Light.ttf',  # engrave DXF + UV PNG, from hardware/common/fonts/ (OFL, in repo).
                            #   Fusion's build_labels still sets its own default face (Arial).
    'label_fast': False,    # True = flat sketch text (silkscreen-correct, 0 thickness, fast); False = embossed white 3D geometry (pretty render but physically wrong + slow)
    'label_emboss': 0.2,    # raise labels into white geometry by this much (0 = flat sketch)
    'engrave_depth': 0.0,   # >0 -> engrave labels into the plate by this depth

    # Brand mark: one horizontal "OpenPreamp", centred on the plate, in the free band under the
    # controls (nothing lower than y 13: the master cap; the VUs stop at 14). Univox Dubplex is
    # ultra-extended (a word runs ~52x its cap height), so the length sets the size. dubplex audio
    # is not on the front any more (2026-10-15: the two vertical side marks read as bars).
    # 'corner' = the maker mark, bottom-left, one word per line, left-aligned, its ink bottom on
    # the same line as the OpenPreamp ink bottom.
    'brand_marks': (('OpenPreamp', 'bottom'), ('Dubplex\nAudio', 'corner')),
    'brand_font': 'UnivoxDubplex-Regular.otf',
    'brand_y': 7.0,         # centre of the ink band, from the plate bottom
    'brand_span': 175.0,    # ink length -> ~3.9 mm letters
    'brand_corner_x': 6.0,  # corner mark: left edge of the ink, from the plate's left edge
    'brand_corner_cap': 2.5,  # corner mark: cap height (font size, same for both lines)
    'brand_line_gap': 1.5,  # corner mark: ink gap between the two lines
    'brand_top_margin': 3.0,  # 'corner_top' variant: plate top edge -> ink top

    # Silkscreen via DECAL (the physically-correct, 0-thickness, pretty-render option).
    # When label_decal is True the sketch/emboss path is skipped and a single PNG (white
    # text on transparent bg, generated by generate_labels_png.py from this same layout) is
    # applied to the front face, scaled to the full plate. Regenerate the PNG whenever the
    # layout/labels change. The PNG must match the plate aspect ratio (plate_w:plate_h).
    'label_decal': False,   # user prefers the embossed 3D white labels (label_fast False) over decals
    'decal_png': 'main_module_labels.png',  # resolved next to this script if not absolute
    'decal_opacity': 100,   # 0..100
}

# Appearances (Fusion appearance-library names), applied at component level so every
# instance inherits. Edit here to recolour the whole set in one place.
APPEARANCES = {
    'plate':  'Plastique - Mat (noir)',
    'small':  'Plastique - Brillant (noir)',
    'medium': 'Or - Poli',                          # Gain caps -> gold
    'toggle': 'Aluminium - Satiné',
    'vu':     'Plastique - Translucide brillant (jaune)',   # VU LED amber (default / level column)
    'vu_red':   'Plastique - Translucide brillant (rouge)',  # top of the gain-reduction column
    'vu_green': 'Plastique - Translucide brillant (vert)',   # bottom of the gain-reduction column
    'metal':  'Argent - Poli',                       # cap chamfer + carved cursor -> bright silver
    'label':  'Plastique - Mat (blanc)',             # embossed silkscreen labels -> matte white
    'led':    'Plastique - Translucide brillant (rouge)',  # Gain indicator LED -> red translucent dome
    'baffle': 'Plastique - Mat (noir)',                    # 3D-printed VU light baffle -> matte black
}


# ----------------------------------------------------------------------------------
# Layout functions — pure, return lists of placement dicts in mm.
#   pot:    {'x','y','kind':'pot','cap':'small'|'medium','label'}
#   toggle: {'x','y','kind':'toggle','label'}
#   mount:  {'x','y','kind':'mount'}
#   vu:     {'x','y','kind':'vu'}  (one per LED window)
# ----------------------------------------------------------------------------------
def left_block(p):
    """5 columns (Input A-D + Returns) x 6 rows = 30 pots, mirror of InputControls/FxReturns.

    Row 0 of inputs A-D is labelled with the column name (Input A/B/C/D) directly on the
    Gain knob; the remaining knobs carry the web front's ParameterKnob labels.
    """
    items = []
    col_names = ['input a', 'input b', 'input c', 'input d']
    input_rows = [None, 'high', 'mid', 'low', 'send a', 'send b']  # row 0 label set per-column below
    # 'send a/b' on the strips, 'fx a/b' on the gold return knobs: same bus, two directions.
    returns_rows = ['fx a', 'low cut', 'high cut', 'fx b', 'low cut', 'high cut']
    for c in range(5):
        x = p['left_x0'] + c * p['col_pitch']
        is_returns = (c == 4)
        rows = returns_rows if is_returns else input_rows
        row_ys = p['returns_row_ys'] if is_returns else p['left_row_ys']
        for r in range(6):
            y = row_ys[r]
            medium = (r == 0) or (c == 4 and r == 3)
            if not is_returns and r == 0:
                label = col_names[c]
            else:
                label = rows[r]
            items.append({
                'x': x, 'y': y, 'kind': 'pot',
                'cap': 'medium' if medium else 'small',
                'label': label,
            })
    return items


def gain_leds(p):
    """3 mm indicator LED at the bottom-right of each Gain knob (the medium left-block caps).

    Inputs A-D Gain (row 0) + Returns FX B Gain (row 0) + Returns FX A Gain (row 3) = 6 LEDs.
    """
    if not p.get('build_gain_leds', True):
        return []
    return [{'x': it['x'] + p['gain_led_dx'], 'y': it['y'] + p['gain_led_dy'], 'kind': 'led'}
            for it in left_block(p) if it.get('cap') == 'medium']


def block_headers(p):
    """Column headers above the left block (kept as hook; currently empty — Input A-D labels
    moved onto the Gain knobs, Returns header removed)."""
    return []


EQ_LABELS = ['31Hz', '40Hz', '50Hz', '63Hz', '80Hz', '125Hz', '250Hz',
             '500Hz', '1kHz', '2kHz', '4kHz', '8kHz', '16kHz']  # web EqualizerContents


def eq_row(p):
    """EQ 13-band single row (optionally zig-zag); labels exactly as the web front."""
    items = []
    for k in range(int(p['eq_count'])):
        x = p['eq_x0'] + k * p['eq_pitch']
        y = p['eq_y'] + (p['eq_zigzag'] if (k % 2 == 1) else 0.0)
        label = EQ_LABELS[k] if k < len(EQ_LABELS) else '{}'.format(k + 1)
        items.append({'x': x, 'y': y, 'kind': 'pot', 'cap': 'eq', 'label': label})
    return items


def vu_led_color(p, col, idx):
    """Colour key ('amber' | 'red' | 'green') for a VU LED window.

    col 'a' (level, left column) is all amber. col 'b' (gain reduction, right column) grades
    from the top: the top `vu_red_count` are red, the next `vu_amber_count` amber, the rest
    green. idx 0 = bottom window, idx vu_count-1 = top.
    """
    if col == 'a':
        return 'amber'
    n = int(p['vu_count'])
    rc = int(p.get('vu_red_count', 3))
    ac = int(p.get('vu_amber_count', 4))
    if idx >= n - rc:
        return 'red'
    if idx >= n - rc - ac:
        return 'amber'
    return 'green'


def moses_bands(p):
    """4 Moses bands: 5 pots + 1 toggle + 2 VU columns (20 windows each).

    Per-band arrangement (tuned layout): two pot columns on the left, medium Makeup
    + Kill toggle on a bottom row, two VU columns on the right.
    """
    pots, toggles, vus = [], [], []
    # A gold knob is named after the signal whose level it sets (input a, fx a, master, booth):
    # the band level carries the band name, the toggle says what it does.
    band_names = ['sub bass', 'bass', 'mids', 'highs']
    s = p.get('moses_y_shift', 0.0)
    for n in range(int(p['moses_bands'])):
        xc = p['moses_x0'] + n * p['moses_band_pitch']
        bn = band_names[n] if n < len(band_names) else 'band {}'.format(n + 1)
        xl = xc + p['m_dx_left']
        xr = xc + p['m_dx_right']
        pots.append({'x': xr, 'y': p['m_y_rel'] + s, 'kind': 'pot', 'cap': 'small',  'label': 'release'})
        pots.append({'x': xl, 'y': p['m_y_atk'] + s, 'kind': 'pot', 'cap': 'small',  'label': 'attack'})
        pots.append({'x': xr, 'y': p['m_y_rat'] + s, 'kind': 'pot', 'cap': 'small',  'label': 'ratio'})
        pots.append({'x': xl, 'y': p['m_y_thr'] + s, 'kind': 'pot', 'cap': 'small',  'label': 'threshold'})
        # Band output level (the engine param is still named makeup).
        pots.append({'x': xc + p['m_makeup_dx'], 'y': p['m_makeup_y'] + s,
                     'kind': 'pot', 'cap': 'medium', 'label': bn})
        toggles.append({'x': xc + p['m_toggle_dx'], 'y': p['m_toggle_y'] + s,
                        'kind': 'toggle', 'label': 'kill'})
        for col, dx in (('a', p['vu_dx_a']), ('b', p['vu_dx_b'])):
            for i in range(int(p['vu_count'])):
                vus.append({'x': xc + dx, 'y': p['vu_y0'] + s + i * p['vu_led_pitch'], 'kind': 'vu',
                            'col': col, 'idx': i, 'color': vu_led_color(p, col, i)})
    return pots, toggles, vus


def moses_band_centers(p):
    return [p['moses_x0'] + n * p['moses_band_pitch'] for n in range(int(p['moses_bands']))]


def moses_baffle_lug_ys(p):
    """Baffle-local Y centres of the two left-side screw lugs, near the 5th VU LED from
    bottom and from top (symmetric), then shifted by `moses_baffle_lug_dy` (default 0) so
    the screw holes clear the right-hand pot column's mounting lugs at the pins-down (90deg)
    pot orientation. This moves the PCB mounting holes AND the baffle screw lugs together
    (build_baffle_component uses this same function), keeping them aligned."""
    pitch = p['vu_led_pitch']
    n = int(p['vu_count'])
    dy = p.get('moses_baffle_lug_dy', 0.0)
    lug_low = p['vu_y0'] + 4 * pitch + dy       # ~5th LED from bottom (index 4), + clearance shift
    lug_high = p['vu_y0'] + (n - 5) * pitch + dy  # ~5th LED from top (index 15), + clearance shift
    return lug_low, lug_high


def moses_baffle_screw_holes(p):
    """M2 faceplate holes at the Moses VU baffle screw-lug positions (2 per band, 8 total).
    Lugs are on the left edge of each baffle, between pot rows (Threshold/Ratio and
    Attack/Release gaps). Matches build_baffle_component."""
    cw = p['vu_led_w'] + 2.0 * p['baffle_cell_mx']
    frame = p['baffle_frame_t']
    lug = p['baffle_lug']
    x_min = min(p['vu_dx_a'], p['vu_dx_b']) - cw / 2.0 - frame
    lug_cx = x_min - lug / 2.0
    lug_y_low, lug_y_high = moses_baffle_lug_ys(p)
    s = p.get('moses_y_shift', 0.0)
    holes = []
    for xc in moses_band_centers(p):
        holes.append({'x': xc + lug_cx, 'y': s + lug_y_low, 'kind': 'pcb'})
        holes.append({'x': xc + lug_cx, 'y': s + lug_y_high, 'kind': 'pcb'})
    return holes


def vu_baffles(p):
    """Every VU baffle in PLATE coordinates (x right, y up), the single source for the printed part
    (hardware/main_module/vu_baffle/gen_vu_baffle.py) and for check_faceplate_3d.py. Same construction
    as build_baffle_component / build_master_vu_baffle_component (the Fusion mockups).

    -> [{'kind': 'moses' | 'master', 'name', 'outer': [rect], 'screws': [(x, y, r)],
         'cells': [(cx, cy, cw, ch)], 'windows': [(cx, cy, w, h)]}], rect = (x0, y0, x1, y1).
    """
    out = []
    fr, lug = p['baffle_frame_t'], p['baffle_lug']; s = p.get('moses_y_shift', 0.0)
    cw = p['vu_led_w'] + 2 * p['baffle_cell_mx']; ch = p['vu_led_h'] + 2 * p['baffle_cell_my']
    dxs = (p['vu_dx_a'], p['vu_dx_b'])
    ys = [p['vu_y0'] + i * p['vu_led_pitch'] for i in range(int(p['vu_count']))]
    lo, hi = moses_baffle_lug_ys(p)
    for k, xc in enumerate(moses_band_centers(p)):
        xmin = xc + min(dxs) - cw / 2 - fr; xmax = xc + max(dxs) + cw / 2 + fr
        ymin = s + ys[0] - ch / 2 - fr; ymax = s + ys[-1] + ch / 2 + fr
        out.append({'kind': 'moses', 'name': f'Moses {k}',
                    'outer': [(xmin, ymin, xmax, ymax)] + [(xmin - lug, s + ly - lug / 2, xmin, s + ly + lug / 2) for ly in (lo, hi)],
                    'screws': [(xmin - lug / 2, s + ly, p['baffle_pilot_d'] / 2) for ly in (lo, hi)],
                    'cells': [(xc + dx, s + y, cw, ch) for dx in dxs for y in ys],
                    'windows': [(xc + dx, s + y) + vu_window_size(p, p['vu_led_w'], p['vu_led_h']) for dx in dxs for y in ys]})
    cw = p['master_vu_w'] + 2 * p['baffle_cell_mx']; ch = p['master_vu_h'] + 2 * p['baffle_cell_my']
    n, pitch = int(p['master_vu_count']), p['master_vu_pitch']
    inner = p['strip_layout_cap_d'] / 2 + p['master_vu_gap'] + p['master_vu_w'] / 2
    bar_ys = [p['master_vu_gr_y'], p['master_vu_level_y']]
    wins = master_bridge(p)[1]
    for name, X in (('Master', p['master_x']), ('Booth', p['booth_x'])):
        for sgn in (-1, 1):
            xs = sorted(X + sgn * (inner + i * pitch) for i in range(n))
            if not any(abs(w['x'] - xs[0]) < 0.01 for w in wins):
                continue                      # only the side(s) that really carry VU windows
            if any(abs(b['cells'][0][0] - xs[0]) < 0.01 and b['kind'] == 'master' for b in out):
                continue                      # Master's right side IS Booth's left side: one baffle
            xmin, xmax = xs[0] - cw / 2 - fr, xs[-1] + cw / 2 + fr
            ymin, ymax = min(bar_ys) - ch / 2 - fr, max(bar_ys) + ch / 2 + fr
            lugx = (xs[4] + p.get('moses_baffle_lug_dy', 0.0), xs[n - 5] + p.get('moses_baffle_lug_dy', 0.0))
            cxm, cym = (xs[0] + xs[-1]) / 2, sum(bar_ys) / 2
            zone = next((z[0] for z in pcb_zones(p) if z[0].endswith(' VU') and z[1] <= cxm <= z[3] and z[2] <= cym <= z[4]), f'{name} VU')
            out.append({'kind': 'master', 'name': zone,
                        'outer': [(xmin, ymin, xmax, ymax)] + [(lx - lug / 2, ymax, lx + lug / 2, ymax + lug) for lx in lugx],
                        'screws': [(lx, ymax + lug / 2, p['baffle_pilot_d'] / 2) for lx in lugx],
                        'cells': [(cx, cy, cw, ch) for cx in xs for cy in bar_ys],
                        'windows': [(cx, cy) + vu_window_size(p, p['master_vu_w'], p['master_vu_h']) for cx in xs for cy in bar_ys]})
    _assert_one_baffle(out)
    return out


def vu_baffle_stack(p):
    """z levels above the PCB top and the free cavity of a cell, for the two-part VU baffle
    (frame + upside-down comb). Shared by vu_baffle/gen_vu_baffle.py and check_faceplate_3d.py.

        0 ........ walls_z1   black walls (the frame stands on the PCB)
        walls_z1 . top        white comb plate, on the walls, baffle_clear under the faceplate
        lining_z0  ceil_z0    white linings, hanging from the plate, up through the faceplate
        ceil_z0 .. front      translucent ceiling, flush with the plate front
    Below lining_z0 the whole cell is free (the LED sits between black walls) ; above it, the cell
    minus cavity_inset."""
    front = p['pcb_gap'] + p['plate_t']
    top = p['pcb_gap'] - p['baffle_clear']
    inset = p['baffle_fit_clear'] + p['baffle_lining_t']     # cavity = cell minus fit gap minus lining
    return {'walls_z1': top - p['baffle_comb_t'], 'top': top, 'lining_z0': p['baffle_lining_z0'],
            'ceil_z0': front - p['baffle_ceiling_t'], 'front': front, 'cavity_inset': inset}


def vu_window_size(p, w, h):
    """Plate window for a VU segment whose nominal LED window is w x h : the white lining's outline
    (cell minus the frame/comb fit gap) plus baffle_win_clear per side. 6 x 2 -> 6.7 x 2.7."""
    g = p['baffle_win_clear'] - p['baffle_fit_clear']          # same construction as the cells in vu_baffles()
    return w + 2 * (p['baffle_cell_mx'] + g), h + 2 * (p['baffle_cell_my'] + g)


def vu_window_path(p, x, y, w, h):
    """Rounded-rectangle window as a line/arc segment path (plate_boundary() format, arcs CCW), radius
    vu_win_r : what the end mill leaves, and what the lining's rounded corners need."""
    r = min(p['vu_win_r'], w / 2 - 1e-3, h / 2 - 1e-3)
    x0, y0, x1, y1 = x - w / 2, y - h / 2, x + w / 2, y + h / 2
    return [('line', (x0 + r, y0), (x1 - r, y0)), ('arc', (x1 - r, y0 + r), r, 270.0, 360.0),
            ('line', (x1, y0 + r), (x1, y1 - r)), ('arc', (x1 - r, y1 - r), r, 0.0, 90.0),
            ('line', (x1 - r, y1), (x0 + r, y1)), ('arc', (x0 + r, y1 - r), r, 90.0, 180.0),
            ('line', (x0, y1 - r), (x0, y0 + r)), ('arc', (x0 + r, y0 + r), r, 180.0, 270.0)]


def _assert_one_baffle(baffles):
    """The Moses baffle rotated -90 deg (x, y) -> (y, W - x) must BE the Master/Booth baffle : outline,
    lugs, screw holes, cells and windows. One STL prints all six."""
    def norm(b, rot):
        x0, y0, x1, y1 = b['outer'][0]
        W = x1 - x0
        f = (lambda x, y: (y - y0, W - (x - x0))) if rot else (lambda x, y: (x - x0, y - y0))
        def rect(r):
            (a, b_), (c, d) = f(r[0], r[1]), f(r[2], r[3])
            return (round(min(a, c), 3), round(min(b_, d), 3), round(max(a, c), 3), round(max(b_, d), 3))
        pts = lambda items, k: sorted((round(f(i[0], i[1])[0], 3), round(f(i[0], i[1])[1], 3)) + tuple(round(v, 3) for v in (i[2:] if not rot else i[2:][::-1]))[:2 + k] for i in items)
        return sorted(rect(r) for r in b['outer']), pts(b['screws'], 1), pts(b['cells'], 2), pts(b['windows'], 2)
    mo = next((b for b in baffles if b['kind'] == 'moses'), None)
    for ma in (b for b in baffles if b['kind'] == 'master'):
        assert norm(mo, True) == norm(ma, False), 'Moses and Master/Booth baffles differ: no longer one printed part'


def master_vu_color(p, idx):
    """Center-out colour: idx 0 = nearest the knob (green), idx grows outward. The outermost
    master_vu_red_count segments are red, the next master_vu_amber_count amber, the rest green."""
    n = int(p['master_vu_count'])
    rc = int(p.get('master_vu_red_count', 3))
    ac = int(p.get('master_vu_amber_count', 4))
    if idx >= n - rc:
        return 'red'
    if idx >= n - rc - ac:
        return 'amber'
    return 'green'


def master_bridge(p):
    """Master output bridge below Moses: modular PCB layout.

    Same PCB board used twice (knob + 20 LEDs extending left from knob):
      PCB 1 at master_x → left VU bars (LEDs extend left from Master)
      PCB 2 at booth_x  → right VU bars (LEDs extend left from Booth, i.e. toward Master)
    Colour grades GREEN near centre → RED outward on both bars (firmware reverses the
    right-side LED driving order). Returns (pots, vus) — Master pot only."""
    mx, my = p['master_x'], p['master_y']
    bx = p['booth_x']
    pots = [{'x': mx, 'y': my, 'kind': 'pot', 'cap': 'medium', 'cap_d': p['master_cap_d'], 'label': 'master'}]
    vus = []
    n = int(p['master_vu_count'])
    pitch = p['master_vu_pitch']
    w = p['master_vu_w']
    inner = p['strip_layout_cap_d'] / 2.0 + p['master_vu_gap'] + w / 2.0
    for bar, bar_y in (('level', p['master_vu_level_y']), ('gr', p['master_vu_gr_y'])):
        for i in range(n):
            # Left bar: idx 0 nearest master (green), outward (red)
            vus.append({'x': mx - (inner + i * pitch), 'y': bar_y,
                        'kind': 'vu', 'w': w, 'h': p['master_vu_h'],
                        'side': 'L', 'bar': bar, 'idx': i,
                        'color': master_vu_color(p, i)})
            # Right bar: LEDs extend left from booth; reverse colour so green near
            # centre (i=0 = nearest booth = outermost visually)
            vus.append({'x': bx - (inner + i * pitch), 'y': bar_y,
                        'kind': 'vu', 'w': w, 'h': p['master_vu_h'],
                        'side': 'R', 'bar': bar, 'idx': i,
                        'color': master_vu_color(p, n - 1 - i)})
    return pots, vus


def booth(p):
    """Booth output knob + indicator LED. On the same modular PCB as the right VU bars.
    Returns (pots, leds)."""
    bx, by = p['booth_x'], p['booth_y']
    pots = [{'x': bx, 'y': by, 'kind': 'pot', 'cap': 'medium', 'label': 'booth'}]
    leds = [{'x': bx + p['booth_led_dx'], 'y': by + p['booth_led_dy'], 'kind': 'led'}]
    return pots, leds


def label_items(p):
    """Every item the plate carries silkscreen text for. THE definition — build() and the
    decal generator both consume this, so neither can drift from the other.

    They did drift: the decal was missing the master and booth knobs entirely (67 labels
    against build()'s 69), and nobody noticed, because each side listed the blocks by hand."""
    left = left_block(p)
    eqs = eq_row(p)
    mpots, mtoggles, _mvus = moses_bands(p)
    mbpots, _mbvus = master_bridge(p)
    bpots, _bleds = booth(p)
    return left + eqs + mpots + mbpots + bpots + mtoggles + block_headers(p)


def label_xy(p, it):
    """Where the silkscreen text for `it` goes. THE definition — see label_items().

    Control labels sit just ABOVE the cap (commercial-preamp convention: the label is over
    the knob, not under it, so a hand on the knob doesn't hide it). Headers sit on their own
    y. The decal generator used to re-derive this with the sign flipped, putting every label
    21mm from where the plate actually carries it -- and, on a vertically packed plate, onto
    the knob below."""
    if it.get('kind') == 'header':
        return it['x'], it['y']
    return it['x'], it['y'] + (it.get('cap_d', p['cap_medium_d']) / 2.0 + p['label_h'])


def box_screw_holes(p):
    """The 4 countersunk screws that hold the plate on the front of the box: 2 per side panel,
    bottom and top, symmetric. THE definition -- cut DXF, STEP countersinks and tests read it."""
    xi, yi = p['box_screw_inset_x'], p['box_screw_inset_y']
    return [{'x': x, 'y': y, 'kind': 'box_screw'}
            for x in (xi, p['plate_w'] - xi) for y in (yi, p['plate_h'] - yi)]


def brand_marks(p):
    """The brand mark(s): text, centre and rotation. THE definition -- the engrave DXF and the
    renders consume this. 'bottom' = horizontal, centred on the plate at brand_y ; 'corner' =
    bottom-left, lines left-aligned at brand_corner_x (the DXF sets its height from the font)."""
    out = []
    for text, where in p['brand_marks']:
        assert where in ('bottom', 'corner', 'corner_top'), where
        x = p['plate_w'] / 2.0 if where == 'bottom' else p['brand_corner_x']
        out.append({'text': text, 'kind': 'brand', 'where': where, 'rot': 0.0,
                    'x': x, 'y': p['brand_y']})
    return out


def master_vu_screw_holes(p):
    """M2 faceplate holes at the master VU baffle screw-lug positions (4 total: 2 per baffle).
    Both baffles have LEDs extending LEFT from their knob (sgn=-1). Unified with the Moses baffle:
    2 lugs at the 5th cell from each end, on the TOP (+Y) edge — the same printed part rotated
    180 deg so the lugs (and their screws) point UP, clear of the plate's bottom folded lip."""
    inner = p['strip_layout_cap_d'] / 2.0 + p['master_vu_gap'] + p['master_vu_w'] / 2.0
    ch = p['master_vu_h'] + 2.0 * p['baffle_cell_my']
    frame = p['baffle_frame_t']
    lug = p['baffle_lug']
    n = int(p['master_vu_count'])
    pitch = p['master_vu_pitch']
    # Baffle cells in local coords (sgn=-1: negative x from knob); lugs at the 5th cell from each end
    xs = sorted(-(inner + i * pitch) for i in range(n))
    # Unified lug cells (4, n-5) on ALL VU baffles — ONE printed STL everywhere, symmetric
    # spacing. Re-validated 2026-07-17: with the moses ribbon at 2x10 (6x6 matrix) the single
    # connectors clear these screws on every board (connector_fit_search.py sweep of all
    # symmetric pairs: (1,16)..(8,9) all pass; (4,13) kept = original part, zero change).
    # ONE printed baffle for Moses and Master/Booth (2026-10-02) : the Master lugs take the SAME
    # shift as the Moses ones (moses_baffle_lug_dy along the cell row), so the Master baffle is
    # the Moses baffle rotated -90 deg, identical. vu_baffles() asserts it.
    dy = p.get('moses_baffle_lug_dy', 0.0)
    lug_xs = (xs[4] + dy, xs[n - 5] + dy)
    y_max = max(p['master_vu_gr_y'], p['master_vu_level_y']) + ch / 2.0 + frame
    holes = []
    for cx in (p['master_x'], p['booth_x']):
        for lx in lug_xs:
            holes.append({'x': cx + lx, 'y': y_max + lug / 2.0, 'kind': 'pcb'})
    return holes


def pcb_zones(p):
    """Compute PCB envelope rectangles for all logical boards.

    Returns a list of (name, x_min, y_min, x_max, y_max) tuples.
    6 input/returns + 5 EQ + 4 Moses + 2 Master/Booth = 17 zones.
    """
    ec = p['pcb_edge_clear']
    sc = p['pcb_screw_clear']
    # Envelope bounds the COMPONENT footprint (pot body/pads), not the knob cap (which sits in
    # front of the plate). RK09L = pot_body_w x pot_body_h (horizontal); EQ uses a smaller pot.
    pbx = p['pot_body_w'] / 2.0
    pby = p['pot_body_h'] / 2.0
    eqr = p['eq_pot_body_d'] / 2.0
    # RK09L at 90 degrees: the outer mounting-tab copper reaches +/-6.25 mm
    # from the shaft. Reserve 0.6 mm to the PCB edge without moving any shaft.
    eq_side_margin = p.get('eq_pcb_side_margin', 0.6)
    # Moses & Master/Booth stay CAP-based: their IDC (34.1mm) is bigger than the pot, so it is the
    # binding dimension — the cap-padded zone happens to contain it. (Component bounds would
    # under-size the board below the connector.) Only the strips/EQ use component bounds above.
    cr_s = p['cap_small_d'] / 2.0
    cr_m = p['cap_medium_d'] / 2.0
    # ... AVEC UNE EXCEPTION, cote sud des bandes Moses. Le raisonnement "le cap contient le
    # composant" tombe des que le pot est tourne broches vers le sud : la rangee de broches du
    # RK09L sort a 7.5 mm de l'axe, soit PLUS LOIN que le rayon du cap medium (7.5 mm) une fois
    # la demi-pastille et la regle cuivre/bord comptees. C'est alors l'EMPATTEMENT DU POT qui
    # borne la carte, pas son bouton, et le terme ci-dessous doit rester dans `all_ys` :
    # sans lui la zone resuit le cap, la carte raccourcit et les broches du pot le plus bas
    # (Makeup/Level) retombent sur le bord. Voir le README de moses_band_rgb.
    #   7.5 deport broches + 0.9 demi-pastille (pad 1.8) + 0.5 regle cuivre/bord du projet
    MOSES_POT_PIN_REACH = 7.5 + 0.9 + 0.5
    s = p.get('moses_y_shift', 0.0)
    zones = []

    # --- Input A-D + Returns FX A/B: bound the actual pot caps AND the Gain LED, whatever
    # direction the LED sits (the LED can now be top-LEFT of its knob, which widens the strip
    # to the left -- so x_min must track the LED, not just the cap). ec around the LED, and
    # `ext` extends x into the inter-column gaps for the rear connector. ---
    #
    # MEME CORRECTION QUE MOSES_POT_PIN_REACH CI-DESSUS, et pour la meme raison : les RK09L
    # des colonnes input/returns sont eux aussi poses BROCHES AU SUD (rotation 90 uniforme,
    # imposee par l'indexation des caps a vis). Dans cette pose le pot n'est PLUS symetrique
    # autour de son axe, et pot_body_w/pot_body_h -- qui decrivent le pot couche, broches sur
    # le cote -- ne bornent plus rien. Portees reelles depuis l'axe, en CUIVRE :
    #   sud  7,5 (deport de la rangee de broches) + 0,9 (demi-pastille)
    #   nord 1,0 (demi-hauteur des pastilles d'ergot MP, qui sont a la hauteur de l'axe)
    #   x    4,75 (deport des ergots) + 1,5 (demi-largeur)
    # plus PCB_EDGE_RULE, la regle cuivre/bord du projet, sur chaque face.
    #
    # Sans ca la zone rendait 65,66 mm de haut pour Returns FX A alors que la carte en fait
    # 68,80 : _nudge_on_board() de gen_daughter_pcb.py rentrait alors le pot du bas de
    # 2,50 mm pour garder ses broches sur la carte, ce qui le sortait de son percage (fut
    # M9x0,75 dans pot_hole_d = 9,0 : jeu radial NUL, le pot ne rentrait pas dans la plaque ;
    # pot_hole_d est passe a 9,5 depuis, mais 0,25 mm de jeu n'absorbe toujours pas 2,5 mm).
    # Constate sur fx_returns_rgb RV3 et input_strip_rgb RV6, corrige 2026-09-24.
    PCB_EDGE_RULE = 0.5
    POT_REACH_S = 7.5 + 0.9 + PCB_EDGE_RULE
    POT_REACH_N = 1.0 + PCB_EDGE_RULE
    POT_REACH_X = 4.75 + 1.5 + PCB_EDGE_RULE
    # Le temoin de gain est passe du RGB 3 mm TRAVERSANT au 1206 CMS (Ekinglux
    # E6C1206RGBC3UDA, LCSC C375571) : son empreinte fait 3,5 x 1,8 mm de pastilles, pas les
    # 5 mm carres de gain_led_body. Ce parametre-la decrit encore l'ancienne piece ; il reste
    # pour le raisonnement sur left_x0 (cf. l'en-tete des parametres) et n'est plus la borne.
    LED_PAD_W, LED_PAD_H = 3.5, 1.8
    led_dx, led_dy, led_r = p['gain_led_dx'], p['gain_led_dy'], p['gain_led_d'] / 2.0
    lb = left_block(p)

    def _strip_zone(name, col_x, row_ys, ext):
        caps = [it for it in lb if abs(it['x'] - col_x) < 0.1 and it['y'] in row_ys]
        xs_lo = [it['x'] - POT_REACH_X for it in caps]
        xs_hi = [it['x'] + POT_REACH_X for it in caps]
        ys_lo = [it['y'] - POT_REACH_S for it in caps]
        ys_hi = [it['y'] + POT_REACH_N for it in caps]
        for it in caps:                             # a Gain LED hangs off every medium pot
            if it['cap'] == 'medium':
                lx, ly = it['x'] + led_dx, it['y'] + led_dy
                xs_lo.append(lx - LED_PAD_W / 2.0 - ec); xs_hi.append(lx + LED_PAD_W / 2.0 + ec)
                ys_lo.append(ly - LED_PAD_H / 2.0 - PCB_EDGE_RULE)
                ys_hi.append(ly + LED_PAD_H / 2.0 + PCB_EDGE_RULE)
        # Arrondi au dixieme SUPERIEUR sur la hauteur : c'est une carte qu'on fait fabriquer,
        # pas une cote de CAO. 67,76 -> 68,80 pour Returns FX A, 147,96 -> 148,00 pour
        # Input A, soit exactement les contours deja graves dans les deux .kicad_pcb.
        # Le rab est REPARTI en deux, pour que la marge cuivre/bord soit la meme aux deux
        # bouts (0,52 mm ici) : c'est la cote que les deux cartes portent reellement.
        y_lo, y_hi = min(ys_lo), max(ys_hi)
        slack = (math.ceil((y_hi - y_lo) * 10.0) / 10.0 - (y_hi - y_lo)) / 2.0
        y_lo -= slack
        y_hi += slack
        # En x la zone reste un MINORANT, pas la cote de la carte : les deux .kicad_pcb font
        # 24,00 mm de large (choisi a une revision anterieure, quand le temoin etait en bas a
        # droite) alors que le cuivre n'en demande que 19,30. Les 4,70 mm de rab logent l'IDC
        # au large et ne genent personne -- 9,00 mm restent libres entre deux colonnes au pas
        # de 33. On ne maquille donc pas `ext` pour fabriquer une fausse egalite ; en revanche
        # build_board() prend w,h = taille de zone, donc une REgeneration retrecirait les
        # cartes. Elle est deja interdite tant que le .kicad_pcb existe.
        zones.append((name, min(xs_lo) - ext, y_lo, max(xs_hi) + ext, y_hi))

    in_ext = p.get('input_conn_extend', 3.0)    # ±3mm into the inter-column gaps for the IDC
    ret_ext = p.get('returns_conn_extend', 3.0)
    for c in range(4):
        _strip_zone('Input {}'.format('ABCD'[c]), p['left_x0'] + c * p['col_pitch'],
                    p['left_row_ys'], in_ext)
    ret_x = p['left_x0'] + 4 * p['col_pitch']
    rys = p['returns_row_ys']
    _strip_zone('Returns FX A', ret_x, [rys[0], rys[1], rys[2]], ret_ext)
    _strip_zone('Returns FX B', ret_x, [rys[3], rys[4], rys[5]], ret_ext)

    # --- EQ (3+3+3+2+2) ---
    eqs = eq_row(p)
    eqs_sorted = sorted(eqs, key=lambda e: e['x'])
    splits = [3, 3, 3, 2, 2]
    eq_names = ['EQ 31-50', 'EQ 63-125', 'EQ 250-1k', 'EQ 2k-4k', 'EQ 8k-16k']
    idx = 0
    for si, count in enumerate(splits):
        group = eqs_sorted[idx:idx + count]
        zones.append((eq_names[si],
                       min(e['x'] for e in group) - eqr - eq_side_margin,
                       min(e['y'] for e in group) - eqr
                       - p.get('eq_conn_extend_down', 5.0),  # +5mm below the pots: flat JST-PH
                                                             # loom header (2.4mm left to Moses)
                       max(e['x'] for e in group) + eqr + eq_side_margin,
                       max(e['y'] for e in group) + eqr
                       + p.get('eq_conn_reserve', 0.0)))  # 0 (2026-07-17): the JST-PH loom header
                                                          # sits BELOW the knobs (eq_conn_extend_down),
                                                          # so no reserve above — trims the dead band.
                                                          # (Kept as a knob; fold cap = plate_h-12=164.)
        idx += count

    # --- Moses (4 identical) ---
    m_screws = moses_baffle_screw_holes(p)
    for n in range(int(p['moses_bands'])):
        xc = p['moses_x0'] + n * p['moses_band_pitch']
        xl = xc + p['m_dx_left']
        xr = xc + p['m_dx_right']
        xm = xc + p['m_makeup_dx']
        xt = xc + p['m_toggle_dx']
        band_screws = [h for h in m_screws if abs(h['x'] - xc) < 40]
        all_xs = [xl - cr_s, xr + cr_s, xm - cr_m, xm + cr_m,
                  xt - p['toggle_hole_d'] / 2.0, xt + p['toggle_hole_d'] / 2.0,
                  xc + p['vu_dx_a'] - p['vu_led_w'] / 2.0 - ec,
                  xc + p['vu_dx_b'] + p['vu_led_w'] / 2.0 + ec]
        # Tous les pots Moses sont a 90 deg, broches au SUD : chacun descend de
        # MOSES_POT_PIN_REACH sous son axe. Le minimum est atteint par Makeup, le plus bas.
        all_ys = [y + s - MOSES_POT_PIN_REACH
                  for y in (p['m_makeup_y'], p['m_y_thr'], p['m_y_rat'],
                            p['m_y_atk'], p['m_y_rel'])]
        all_ys += [p['m_makeup_y'] + s - cr_m, p['m_y_rel'] + s + cr_s,
                  p['m_y_thr'] + s - cr_s, p['m_y_atk'] + s + cr_s,
                  p['m_toggle_y'] + s - p['toggle_hole_d'] / 2.0,
                  p['m_toggle_y'] + s + p['toggle_hole_d'] / 2.0,
                  p['vu_y0'] + s - p['vu_led_h'] / 2.0 - ec,
                  p['vu_y0'] + s + (int(p['vu_count']) - 1) * p['vu_led_pitch']
                  + p['vu_led_h'] / 2.0 + ec]
        for h in band_screws:
            all_xs += [h['x'] - sc, h['x'] + sc]
            all_ys += [h['y'] - sc, h['y'] + sc]
        zones.append(('Moses {}'.format(n), min(all_xs), min(all_ys),
                       max(all_xs), max(all_ys)))

    # --- Master VU + Booth VU: TWO identical PCBs (one reusable footprint, placed twice) ---
    # Same board = knob + 18 VU segments extending left + status LED spot + baffle screw lugs.
    # Master at master_x, Booth at booth_x; booth_x is set so the master knob is equidistant from
    # its own VU (left) and Booth's VU (right). Each board carries its own MAX7219-out IDC header
    # (flat 2x7 above the baffle → mother PCB), hence the strip_idc_reserve on the top edge.
    inner = p['strip_layout_cap_d'] / 2.0 + p['master_vu_gap'] + p['master_vu_w'] / 2.0
    n_vu = int(p['master_vu_count'])
    cap_r = p['strip_layout_cap_d'] / 2.0          # cap-based (connector-dominated board; see note above)
    vu_h_half = p['master_vu_h'] / 2.0
    bl_dx, bl_dy = p['booth_led_dx'], p['booth_led_dy']   # booth/vu status LED (above the knob)
    x_min_l = min(-(inner + (n_vu - 1) * p['master_vu_pitch'] + p['master_vu_w'] / 2.0),
                  bl_dx - led_r) - ec
    x_max_l = max(cap_r, bl_dx + led_r) + ec
    mv_screws = master_vu_screw_holes(p)
    for label, kx, ky in (('Master VU', p['master_x'], p['master_y']),
                          ('Booth VU', p['booth_x'], p['booth_y'])):
        scr_ys = [(h['y'] - ky) for h in mv_screws if x_min_l <= (h['x'] - kx) <= x_max_l]
        y_min_l = min(-cap_r,
                      p['master_vu_gr_y'] - ky - vu_h_half - ec,
                      bl_dy - led_r,
                      *[sy - sc for sy in scr_ys])
        y_max_l = max(cap_r,
                      p['master_vu_level_y'] - ky + vu_h_half + ec,
                      bl_dy + led_r,
                      *[sy + sc for sy in scr_ys]) + p['strip_idc_reserve']
        zones.append((label, kx + x_min_l, ky + y_min_l, kx + x_max_l, ky + y_max_l))

    return zones


def mounting(p):
    """3 M4 holes per ear, at the ear centres."""
    items = []
    xs = [p['ear_w'] / 2.0, p['plate_w'] - p['ear_w'] / 2.0]
    for x in xs:
        for y in p['mount_ys']:
            items.append({'x': x, 'y': y, 'kind': 'mount'})
    return items


def pcb_holes(p):
    """PCB fixation holes (M3) at the faceplate-imposed positions."""
    return [{'x': x, 'y': y, 'kind': 'pcb'} for (x, y) in p.get('pcb_mount_holes', [])]


def open_slot_path(p, x, y):
    """The key points of ONE edge-opening mounting notch. THE definition.

    A notch is a straight channel that runs OUT through the nearest plate edge, ending inboard
    in a rounded cap, so the plate drops onto pre-set screws (the screw rests in the cap).
    `x` only selects which edge it opens to; the depth is measured from that edge.

    Consumed by plate_boundary(), which walks the notch into the plate's perimeter -- so the
    Fusion model and the cut DXF get it from there, and neither re-derives this arithmetic.
    Returns:
        d      -1 opens left, +1 opens right
        edge   x of the plate edge it opens through
        tip    x of the cap's innermost point
        x_in   x where the straight channel meets the rounded cap (= cap centre)
        x_out  x of the flat off-plate end (overshoots, so the cut leaves a clean U)
        r      half-width (= the cap's radius)
    """
    r = p['mount_hole_d'] / 2.0
    plate_w = p['plate_w']
    depth = p['mount_slot_depth']
    d = -1.0 if x < plate_w / 2.0 else 1.0
    edge = 0.0 if d < 0 else plate_w
    tip = edge - d * depth
    return {
        'd': d, 'edge': edge, 'tip': tip, 'r': r, 'y': y,
        'x_in': tip + d * r,
        'x_out': edge + d * p.get('mount_open_overshoot', 2.0),
    }


def plate_boundary(p):
    """The plate's perimeter, as ONE closed path of format-agnostic segments. THE definition.

        ('line', (x0, y0), (x1, y1))
        ('arc',  (cx, cy), r, a0_deg, a1_deg)     # a1 > a0 = CCW, a1 < a0 = CW

    Walked counter-clockwise from the bottom-left, and it INCLUDES the mounting notches: the
    edge-opening slots are not holes, they are bites taken out of the perimeter, so the path
    detours into each one and back out.

    WHY THE NOTCHES ARE IN HERE. Fusion does not need them to be -- it happily builds the plate
    from a plain rounded rectangle and then SUBTRACTS four slot profiles that overrun the edge.
    But that is a 3D trick, and it makes a cut file that no laser shop will accept: the slot's
    two straight sides CROSS the rectangle's edge line, so the DXF has 8 self-intersections and
    the outline is not a single closed contour. (A cutting service rejected exactly that: "x8
    Intersections -- les traits du plan ne peuvent pas se croiser".) The merged path has no
    crossings and closes cleanly, and Fusion is just as happy to extrude it directly -- so it
    is now the plate profile there too, and the subtraction step is gone.

    Fusion's sketch and the cut DXF each merely TRANSLATE these segments into their own
    primitives (see add_path); neither re-derives the geometry.
    """
    W, H = p['plate_w'], p['plate_h']
    r = p.get('corner_r', 0.0)

    left, right = [], []
    if p.get('mount_open', False):
        for m in mounting(p):
            s = open_slot_path(p, m['x'], m['y'])
            (left if s['d'] < 0 else right).append(s)
    left.sort(key=lambda s: s['y'])
    right.sort(key=lambda s: s['y'])

    segs = []

    def line(a, b):
        if abs(a[0] - b[0]) > 1e-9 or abs(a[1] - b[1]) > 1e-9:
            segs.append(('line', a, b))

    # bottom edge, left -> right
    line((r, 0), (W - r, 0))
    if r > 0:
        segs.append(('arc', (W - r, r), r, 270, 360))

    # right edge, bottom -> top, detouring into each notch. The cap bulges INBOARD (-x), so the
    # path runs 270deg -> 180deg -> 90deg around it: clockwise, hence a1 < a0.
    cur = (W, r)
    for s in right:
        y, rr = s['y'], s['r']
        line(cur, (W, y - rr))
        line((W, y - rr), (s['x_in'], y - rr))
        segs.append(('arc', (s['x_in'], y), rr, 270, 90))
        line((s['x_in'], y + rr), (W, y + rr))
        cur = (W, y + rr)
    line(cur, (W, H - r))

    if r > 0:
        segs.append(('arc', (W - r, H - r), r, 0, 90))
    line((W - r, H), (r, H))
    if r > 0:
        segs.append(('arc', (r, H - r), r, 90, 180))

    # left edge, top -> bottom. Cap bulges inboard (+x): 90deg -> 0deg -> -90deg, clockwise.
    cur = (0, H - r)
    for s in reversed(left):
        y, rr = s['y'], s['r']
        line(cur, (0, y + rr))
        line((0, y + rr), (s['x_in'], y + rr))
        segs.append(('arc', (s['x_in'], y), rr, 90, -90))
        line((s['x_in'], y - rr), (0, y - rr))
        cur = (0, y - rr)
    line(cur, (0, r))

    if r > 0:
        segs.append(('arc', (r, r), r, 180, 270))
    return segs


def pot_hole_path(p, x, y):
    """The keyhole cut for one RK09L at (x, y): round bushing hole + the lug notch towards -Y,
    as ONE closed line/arc path (plate_boundary() segment format). The arc runs CCW from the
    notch's right edge round to its left edge; the notch is square-ended (see pot_lug_notch_*)."""
    r = p['pot_hole_d'] / 2.0
    hw = p['pot_lug_notch_w'] / 2.0
    R = p['pot_lug_notch_r']
    th = math.degrees(math.asin(hw / r))
    ya = y - r * math.cos(math.radians(th))          # where the notch sides meet the circle
    return [
        ('arc', (x, y), r, -90.0 + th, 270.0 - th),
        ('line', (x - hw, ya), (x - hw, y - R)),
        ('line', (x - hw, y - R), (x + hw, y - R)),
        ('line', (x + hw, y - R), (x + hw, ya)),
    ]


def cut_features(p):
    """EVERY feature cut out of the 2mm sheet, with its size. THE definition.

    build() (the Fusion model) and export_cut_dxf.py (the file a metal shop cuts) both consume
    this, so the fab file cannot describe a different plate from the one we designed.

    That guarantee is the whole point. Before it existed, the committed cut DXF was a manual
    Fusion export, and it silently rotted: c99bf5a took the pot bushing from 7 to 9mm (Alps
    RK09L) and the cut file kept its 7mm holes. Cutting it would have produced a plate whose
    pots do not fit. Nothing could catch it, because nothing in the repo could re-derive it.

    Groups:
      circles     — (items, diameter) pairs; every round hole on the plate (the last group is
                    the box screws, countersunk on the front face in the STEP)
      pot_holes   — every RK09L position; each is cut as the keyhole pot_hole_path() draws
      windows     — rectangular cut-outs, each item carrying its own w/h
      mounts      — the ear slots; obround, or edge-opening U-notches when mount_open
      outline     — the plate itself (w, h, corner radius)
    """
    left = left_block(p)
    eqs = eq_row(p)
    mpots, mtoggles, mvus = moses_bands(p)
    mbpots, mbvus = master_bridge(p)
    bpots, bleds = booth(p)

    all_pots = left + mpots + mbpots + bpots + (eqs if p.get('eq_lug_notch', True) else [])
    round_pots = [] if p.get('eq_lug_notch', True) else eqs    # lug cut off -> round hole
    leds = gain_leds(p) + bleds
    # Baffle screws (Moses AND Master/Booth since 2026-10-02) go PCB -> baffle from BEHIND, a
    # thread-forming M2 x 8 in the lug's pilot hole : they never pierce the front panel, so they
    # are NOT cut into the plate (kept only as PCB mounting holes + baffle lugs).
    screws = []

    # Moses VU windows carry no w/h of their own — they are all the standard LED window. The CUT
    # is that window grown to the white lining + baffle_win_clear (vu_window_size()).
    # `group` says which sketch a window belongs to; build() splits on it (two sketches, to
    # keep Fusion's constraint solver out of O(n^2)), the DXF exporter ignores it.
    mw, mh = vu_window_size(p, p['vu_led_w'], p['vu_led_h'])
    moses_wins  = [dict(v, w=mw, h=mh, group='moses_vu') for v in mvus]
    master_wins = [dict(v, group='master_vu') for v in mbvus]
    for v in master_wins:
        v['w'], v['h'] = vu_window_size(p, v['w'], v['h'])

    return {
        'circles': [
            (mtoggles,   p['toggle_hole_d']),
            (round_pots, p['pot_hole_d']),
            (leds,       p['gain_led_d']),
            (pcb_holes(p), p['pcb_mount_hole_d']),
            (screws,     p['baffle_screw_d']),
            (box_screw_holes(p), p['box_screw_d']),
        ],
        'pot_holes': all_pots,
        'windows': moses_wins + master_wins,
        'mounts': mounting(p),
        'outline': (p['plate_w'], p['plate_h'], p.get('corner_r', 0.0)),
    }


# ----------------------------------------------------------------------------------
# Fusion helpers
# ----------------------------------------------------------------------------------
MM = 0.1  # 1 mm = 0.1 cm (Fusion internal units are cm)


def _pt(x_mm, y_mm, z_mm=0.0):
    return adsk.core.Point3D.create(x_mm * MM, y_mm * MM, z_mm * MM)


def _vec(x_mm, y_mm, z_mm=0.0):
    return adsk.core.Vector3D.create(x_mm * MM, y_mm * MM, z_mm * MM)


def _vi(mm):
    return adsk.core.ValueInput.createByString('{} mm'.format(mm))


def _xform(x_mm, y_mm, z_mm):
    m = adsk.core.Matrix3D.create()
    m.translation = _vec(x_mm, y_mm, z_mm)
    return m


def ensure_user_params(design, p):
    ups = design.userParameters
    for name, val in p.items():
        if isinstance(val, bool) or isinstance(val, list):
            continue
        pname = 'fp_' + name
        existing = ups.itemByName(pname)
        try:
            if existing:
                existing.expression = '{} mm'.format(val)
            else:
                ups.add(pname, _vi(val), 'mm', 'faceplate ' + name)
        except Exception:
            pass  # reference only; non-fatal


def ensure_appearance(design, name):
    """Return a design appearance by name, copying it from the library on first use."""
    dAps = design.appearances
    a = dAps.itemByName(name)
    if a:
        return a
    libs = design.parentDocument.application.materialLibraries if False else None
    # find in the appearance library
    app = adsk.core.Application.get()
    for i in range(app.materialLibraries.count):
        lib = app.materialLibraries.item(i)
        if not lib.appearances:
            continue
        src = lib.appearances.itemByName(name)
        if src:
            return dAps.addByCopy(src, name)
    return None


def apply_appearance(design, comp, name):
    ap = ensure_appearance(design, name)
    if not ap:
        return
    for b in comp.bRepBodies:
        b.appearance = ap


def delete_existing(root):
    """Delete previous-build occurrences. Matches base names AND Fusion's "(n)" suffixed
    duplicates. Deletes every matching occurrence first (identified by component token,
    not name, so renames can't make us miss siblings), then renames any lingering
    orphan definition out of the way so the rebuild reclaims clean, suffix-free names
    (Fusion prunes unreferenced definitions lazily)."""
    bases = [COMPONENT_NAME, MOCKUPS_NAME, LABELS_NAME] + INSTANCED_NAMES

    def matches(nm):
        return any(nm == b or nm.startswith(b + ' (') for b in bases)

    doomed = set()
    for occ in list(root.occurrences):
        try:
            if matches(occ.component.name):
                doomed.add(occ.component.entityToken)
        except Exception:
            pass
    for occ in list(root.occurrences):
        try:
            if occ.component.entityToken in doomed:
                occ.deleteMe()
        except Exception:
            pass
    design = root.parentDesign
    for comp in design.allComponents:
        try:
            if matches(comp.name):
                comp.name = '__del_' + comp.name
        except Exception:
            pass


def add_path(sketch, segments):
    """Draw a plate_boundary() segment path into a Fusion sketch. A TRANSLATOR, not a second
    definition -- it knows how to say 'line' and 'arc' to Fusion, and nothing about the plate."""
    lines = sketch.sketchCurves.sketchLines
    arcs = sketch.sketchCurves.sketchArcs
    for seg in segments:
        if seg[0] == 'line':
            _k, a, b = seg
            lines.addByTwoPoints(_pt(a[0], a[1]), _pt(b[0], b[1]))
        else:
            _k, (cx, cy), r, a0, a1 = seg
            start = (cx + r * math.cos(math.radians(a0)), cy + r * math.sin(math.radians(a0)))
            arcs.addByCenterStartSweep(_pt(cx, cy), _pt(start[0], start[1]),
                                       math.radians(a1 - a0))


def add_circle_holes(sketch, items, dia):
    circles = sketch.sketchCurves.sketchCircles
    for it in items:
        circles.addByCenterRadius(_pt(it['x'], it['y']), (dia / 2.0) * MM)


def add_obround_holes(sketch, items, width, length, vertical=True):
    """Obround (stadium / rounded-end slot) holes: a rectangle capped by full semicircles.

    width = slot width (= the round-end diameter); length = total length along the slot axis.
    If length <= width it degenerates to a plain circle.
    """
    r = width / 2.0
    if length <= width:
        add_circle_holes(sketch, items, width)
        return
    half = (length - width) / 2.0  # centre offset of each semicircular end cap
    lines = sketch.sketchCurves.sketchLines
    arcs = sketch.sketchCurves.sketchArcs
    for it in items:
        x, y = it['x'], it['y']
        if vertical:
            lines.addByTwoPoints(_pt(x - r, y - half), _pt(x - r, y + half))
            lines.addByTwoPoints(_pt(x + r, y - half), _pt(x + r, y + half))
            arcs.addByThreePoints(_pt(x - r, y + half), _pt(x, y + half + r), _pt(x + r, y + half))
            arcs.addByThreePoints(_pt(x + r, y - half), _pt(x, y - half - r), _pt(x - r, y - half))
        else:
            lines.addByTwoPoints(_pt(x - half, y - r), _pt(x + half, y - r))
            lines.addByTwoPoints(_pt(x - half, y + r), _pt(x + half, y + r))
            arcs.addByThreePoints(_pt(x + half, y - r), _pt(x + half + r, y), _pt(x + half, y + r))
            arcs.addByThreePoints(_pt(x - half, y + r), _pt(x - half - r, y), _pt(x - half, y - r))


def add_rect_windows(sketch, items, p):
    """Sharp rectangular windows using per-item w/h. Corner radius applied as 3D fillet."""
    lines = sketch.sketchCurves.sketchLines
    for it in items:
        w = it.get('w', p['vu_led_w']) / 2.0
        h = it.get('h', p['vu_led_h']) / 2.0
        lines.addTwoPointRectangle(_pt(it['x'] - w, it['y'] - h),
                                   _pt(it['x'] + w, it['y'] + h))


def build_master_vu_led_component(root, name, p):
    """One rectangular THT LED for the Master VU bars, at local origin.

    Sized to fill the master window (master_vu_w x master_vu_h) with slight clearance.
    Built from z=0 growing +Z; placed at z=-pcb_gap so the emitter faces the faceplate.
    """
    occ = _new_component(root, name)
    comp = occ.component
    hw = (p['master_vu_w'] - 0.5) / 2.0
    hh = (p['master_vu_h'] - 0.5) / 2.0
    sk = comp.sketches.add(comp.xYConstructionPlane)
    sk.sketchCurves.sketchLines.addTwoPointRectangle(_pt(-hw, -hh, 0), _pt(hw, hh, 0))
    inp = comp.features.extrudeFeatures.createInput(
        sk.profiles.item(0), adsk.fusion.FeatureOperations.NewBodyFeatureOperation)
    inp.setDistanceExtent(False, _vi(p['led_body_z']))
    comp.features.extrudeFeatures.add(inp)
    return occ, comp


# ----------------------------------------------------------------------------------
# Instanced-component builders. Each builds geometry ONCE at the local origin
# (x=y=0) and returns the component; placement is done by occurrence transforms so
# editing the definition propagates to every instance.
# ----------------------------------------------------------------------------------
def _new_component(root, name):
    occ = root.occurrences.addNewComponent(adsk.core.Matrix3D.create())
    occ.component.name = name
    return occ


def _set_faces_appearance(faces, ap):
    if not ap:
        return
    for fc in faces:
        try:
            fc.appearance = ap
        except Exception:
            pass


def build_cap_component(root, name, dia, p, base_ap=None, metal_ap=None):
    """Realistic-ish knob cap at local origin: skirt + top chamfer + carved cursor.

    `base_ap` paints the body (skirt + flat top); the chamfer (bevel between the
    vertical skirt and the flat top) and the cursor groove (carved into the top, not
    raised) are rendered in `metal_ap` (bright silver). Body appearance is applied
    BEFORE the face appearances so it does not override them.
    """
    occ = _new_component(root, name)
    comp = occ.component
    extrudes = comp.features.extrudeFeatures
    chamfers = comp.features.chamferFeatures
    cham_dist = p['cap_cham_dist']
    # skirt (base at local z=0, grows +Z)
    sk = comp.sketches.add(comp.xYConstructionPlane)
    sk.sketchCurves.sketchCircles.addByCenterRadius(_pt(0, 0, 0), (dia / 2.0) * MM)
    inp = extrudes.createInput(sk.profiles.item(0),
                               adsk.fusion.FeatureOperations.NewBodyFeatureOperation)
    inp.setDistanceExtent(False, _vi(p['cap_h']))
    ext = extrudes.add(inp)
    body = ext.bodies.item(0)
    if base_ap:
        try:
            body.appearance = base_ap
        except Exception:
            pass
    if not p.get('mockup_fast', False):
        # chamfer the top outer edge -> bevel face, painted silver
        try:
            top_edges = adsk.core.ObjectCollection.create()
            zmax = p['cap_h']
            for e in body.edges:
                bb = e.boundingBox
                if abs(bb.minPoint.z / MM - zmax) < 0.05 and abs(bb.maxPoint.z / MM - zmax) < 0.05:
                    top_edges.add(e)
            if top_edges.count:
                cinp = chamfers.createInput2()
                cinp.chamferEdgeSets.addEqualDistanceChamferEdgeSet(top_edges, _vi(cham_dist), False)
                cham = chamfers.add(cinp)
                _set_faces_appearance(cham.faces, metal_ap)
        except Exception:
            pass
        # cursor: a thin slot carved into the top surface (silver), centre -> rim.
        try:
            groove = comp.sketches.add(comp.xYConstructionPlane)
            rib_w = p['cap_cursor_w']
            y_out = dia / 2.0 - p['cap_cursor_inset']
            groove.sketchCurves.sketchLines.addTwoPointRectangle(
                _pt(-rib_w / 2, 0, 0), _pt(rib_w / 2, y_out, 0))
            ginp = extrudes.createInput(groove.profiles.item(0),
                                        adsk.fusion.FeatureOperations.CutFeatureOperation)
            ginp.setDistanceExtent(False, _vi(-p['cap_cursor_depth']))
            ginp.startExtent = adsk.fusion.OffsetStartDefinition.create(_vi(p['cap_h']))
            ginp.participantBodies = [body]
            gcut = extrudes.add(ginp)
            gfaces = []
            for coll in (gcut.sideFaces, gcut.endFaces, gcut.startFaces):
                try:
                    gfaces += list(coll)
                except Exception:
                    pass
            _set_faces_appearance(gfaces, metal_ap)
        except Exception:
            pass
    return occ, comp


def build_toggle_component(root, name, p):
    """Toggle at local origin. Fast mode: plain cylinder. Detailed: hex nut + bat handle."""
    occ = _new_component(root, name)
    comp = occ.component
    extrudes = comp.features.extrudeFeatures
    base_h = p['toggle_base_h']

    if p.get('mockup_fast', False):
        sk = comp.sketches.add(comp.xYConstructionPlane)
        r = p['toggle_lever_d'] / 2.0
        sk.sketchCurves.sketchCircles.addByCenterRadius(_pt(0, 0, 0), r * MM)
        inp = extrudes.createInput(sk.profiles.item(0),
                                   adsk.fusion.FeatureOperations.NewBodyFeatureOperation)
        inp.setDistanceExtent(False, _vi(base_h + p['toggle_lever_h']))
        extrudes.add(inp)
        return occ, comp

    revolves = comp.features.revolveFeatures

    # --- hex nut base (across-flats = toggle_base_d) ---
    af = p['toggle_base_d']
    R = (af / 2.0) / math.cos(math.radians(30))
    sk = comp.sketches.add(comp.xYConstructionPlane)
    lines = sk.sketchCurves.sketchLines
    pts = [adsk.core.Point3D.create(R * math.cos(math.radians(60 * k)) * MM,
                                    R * math.sin(math.radians(60 * k)) * MM, 0) for k in range(6)]
    for k in range(6):
        lines.addByTwoPoints(pts[k], pts[(k + 1) % 6])
    inp = extrudes.createInput(sk.profiles.item(0),
                               adsk.fusion.FeatureOperations.NewBodyFeatureOperation)
    inp.setDistanceExtent(False, _vi(base_h))
    base_body = extrudes.add(inp).bodies.item(0)

    # --- conico-spherical handle (single revolve about Z) ---
    r0 = p['toggle_lever_d'] / 2.0 - 0.6
    r1 = p['toggle_lever_d'] / 2.0
    h_cone = p['toggle_lever_h'] - r1
    z0 = base_h - 0.3
    z_top = base_h + h_cone
    prof = comp.sketches.add(comp.xZConstructionPlane)
    pl = prof.sketchCurves.sketchLines
    A = adsk.core.Point3D.create(0, -z0 * MM, 0)
    B = adsk.core.Point3D.create(r0 * MM, -z0 * MM, 0)
    C = adsk.core.Point3D.create(r1 * MM, -z_top * MM, 0)
    D = adsk.core.Point3D.create(0, -(z_top + r1) * MM, 0)
    cen = adsk.core.Point3D.create(0, -z_top * MM, 0)
    pl.addByTwoPoints(A, B)
    pl.addByTwoPoints(B, C)
    prof.sketchCurves.sketchArcs.addByCenterStartEnd(cen, D, C)
    pl.addByTwoPoints(D, A)
    rinp = revolves.createInput(prof.profiles.item(0), comp.zConstructionAxis,
                                adsk.fusion.FeatureOperations.NewBodyFeatureOperation)
    rinp.setAngleExtent(False, adsk.core.ValueInput.createByString('360 deg'))
    handle_body = revolves.add(rinp).bodies.item(0)
    tilt = math.radians(p.get('toggle_tilt_deg', 0.0))
    if tilt:
        try:
            mat = adsk.core.Matrix3D.create()
            mat.setToRotation(-tilt, adsk.core.Vector3D.create(1, 0, 0),
                              adsk.core.Point3D.create(0, 0, base_h * MM))
            mcoll = adsk.core.ObjectCollection.create()
            mcoll.add(handle_body)
            comp.features.moveFeatures.add(
                comp.features.moveFeatures.createInput(mcoll, mat))
        except Exception:
            pass
    try:
        tools = adsk.core.ObjectCollection.create()
        tools.add(handle_body)
        cinp = comp.features.combineFeatures.createInput(base_body, tools)
        cinp.operation = adsk.fusion.FeatureOperations.JoinFeatureOperation
        comp.features.combineFeatures.add(cinp)
    except Exception:
        pass
    return occ, comp


def build_vu_lens_component(root, name, p):
    """One translucent lens block (covers a column's 20 windows), at local origin.

    Built behind the plate (grows -Z); placed with z=0 so it sits behind the holes.
    """
    occ = _new_component(root, name)
    comp = occ.component
    extrudes = comp.features.extrudeFeatures
    span = (p['vu_count'] - 1) * p['vu_led_pitch'] + p['vu_led_h'] + 2.0
    w = p['vu_led_w'] + 2.0
    sk = comp.sketches.add(comp.xYConstructionPlane)
    sk.sketchCurves.sketchLines.addTwoPointRectangle(
        _pt(-w / 2, -span / 2, 0), _pt(w / 2, span / 2, 0))
    inp = extrudes.createInput(sk.profiles.item(0),
                               adsk.fusion.FeatureOperations.NewBodyFeatureOperation)
    inp.setDistanceExtent(False, _vi(-2.0))
    extrudes.add(inp)
    return occ, comp


def build_vu_led_component(root, name, p):
    """One rectangular THT VU LED at local origin: a box standing on the PCB, emitter up (+Z).

    Built from z=0 growing +Z (towards the faceplate); placed at z=-pcb_gap so its base sits on
    the PCB top face and the emitter face points at the faceplate window.
    """
    occ = _new_component(root, name)
    comp = occ.component
    hw, hh = p['led_body_w'] / 2.0, p['led_body_h'] / 2.0
    sk = comp.sketches.add(comp.xYConstructionPlane)
    sk.sketchCurves.sketchLines.addTwoPointRectangle(_pt(-hw, -hh, 0), _pt(hw, hh, 0))
    inp = comp.features.extrudeFeatures.createInput(
        sk.profiles.item(0), adsk.fusion.FeatureOperations.NewBodyFeatureOperation)
    inp.setDistanceExtent(False, _vi(p['led_body_z']))
    comp.features.extrudeFeatures.add(inp)
    return occ, comp


def build_baffle_component(root, name, p):
    """One per-band 3D-printed light baffle (egg-crate) at local origin (x=0 = band centre).

    A grid that gives each of the band's 40 VU LEDs (2 columns x 20) its own through-cell, so
    light can't bleed between segments. Sits between the PCB (z=-pcb_gap) and the faceplate back
    face (top at z=-baffle_clear), built band-relative in x and absolute in y. Two M2 screw lugs
    on the left edge (between pot rows) bolt it down onto the PCB.
    """
    occ = _new_component(root, name)
    comp = occ.component
    ext = comp.features.extrudeFeatures
    frame = p['baffle_frame_t']
    lug = p['baffle_lug']
    cw = p['vu_led_w'] + 2.0 * p['baffle_cell_mx']   # cell interior X
    ch = p['vu_led_h'] + 2.0 * p['baffle_cell_my']   # cell interior Y
    dxs = (p['vu_dx_a'], p['vu_dx_b'])
    ys = [p['vu_y0'] + i * p['vu_led_pitch'] for i in range(int(p['vu_count']))]
    x_min = min(dxs) - cw / 2.0 - frame
    x_max = max(dxs) + cw / 2.0 + frame
    y_min = ys[0] - ch / 2.0 - frame
    y_max = ys[-1] + ch / 2.0 + frame
    z_bot = -p['pcb_gap']
    height = p['pcb_gap'] - p['baffle_clear']
    lug_y_low, lug_y_high = moses_baffle_lug_ys(p)
    lug_half = lug / 2.0

    # --- outer footprint (block + 2 left-side screw lugs) as a single closed polygon ---
    # Lugs extend LEFT from the baffle body at two y positions between pot rows.
    sk = comp.sketches.add(comp.xYConstructionPlane)
    lines = sk.sketchCurves.sketchLines
    pts = [
        (x_min, y_min),
        (x_max, y_min),
        (x_max, y_max),
        (x_min, y_max),
        (x_min, lug_y_high + lug_half),
        (x_min - lug, lug_y_high + lug_half),
        (x_min - lug, lug_y_high - lug_half),
        (x_min, lug_y_high - lug_half),
        (x_min, lug_y_low + lug_half),
        (x_min - lug, lug_y_low + lug_half),
        (x_min - lug, lug_y_low - lug_half),
        (x_min, lug_y_low - lug_half),
    ]
    for k in range(len(pts)):
        a, b = pts[k], pts[(k + 1) % len(pts)]
        lines.addByTwoPoints(_pt(a[0], a[1]), _pt(b[0], b[1]))
    binp = ext.createInput(sk.profiles.item(0),
                           adsk.fusion.FeatureOperations.NewBodyFeatureOperation)
    binp.startExtent = adsk.fusion.OffsetStartDefinition.create(_vi(z_bot))
    binp.setDistanceExtent(False, _vi(height))
    body = ext.add(binp).bodies.item(0)

    # --- cut the 40 cells + 2 screw holes straight through (from above, -Z) ---
    csk = comp.sketches.add(comp.xYConstructionPlane)
    crect = csk.sketchCurves.sketchLines
    for dx in dxs:
        for y in ys:
            crect.addTwoPointRectangle(_pt(dx - cw / 2.0, y - ch / 2.0),
                                       _pt(dx + cw / 2.0, y + ch / 2.0))
    sr = p['baffle_pilot_d'] / 2.0   # mockup = printed part (vu_baffle) : pilot for the thread-forming M2
    lug_cx = x_min - lug_half
    circs = csk.sketchCurves.sketchCircles
    circs.addByCenterRadius(_pt(lug_cx, lug_y_low), sr * MM)
    circs.addByCenterRadius(_pt(lug_cx, lug_y_high), sr * MM)
    cut_profiles = adsk.core.ObjectCollection.create()
    for prof in csk.profiles:
        cut_profiles.add(prof)
    cinp = ext.createInput(cut_profiles, adsk.fusion.FeatureOperations.CutFeatureOperation)
    cinp.setDistanceExtent(False, _vi(-(p['pcb_gap'] + 1.0)))
    cinp.participantBodies = [body]
    ext.add(cinp)
    return occ, comp


def build_master_vu_baffle_component(root, name, p, sgn=1):
    """One-side Master VU baffle (egg-crate), built at local origin (x=0 = knob centre).

    sgn=+1 → right side (cells at positive x), sgn=-1 → left side (cells at negative x).
    Covers 2 rows (level + GR) x master_vu_count cells. Two screw lugs on the TOP (+Y) edge
    at the 5th cell from each end — the SAME printed part as the Moses baffle (here rotated 180 deg
    so the lugs point up, clear of the plate's bottom fold). Placed at (master_x, 0) / (booth_x, 0).
    """
    occ = _new_component(root, name)
    comp = occ.component
    ext = comp.features.extrudeFeatures
    frame = p['baffle_frame_t']
    lug = p['baffle_lug']
    cw = p['master_vu_w'] + 2.0 * p['baffle_cell_mx']
    ch = p['master_vu_h'] + 2.0 * p['baffle_cell_my']
    n = int(p['master_vu_count'])
    pitch = p['master_vu_pitch']
    inner = p['strip_layout_cap_d'] / 2.0 + p['master_vu_gap'] + p['master_vu_w'] / 2.0
    bar_ys = [p['master_vu_gr_y'], p['master_vu_level_y']]
    z_bot = -p['pcb_gap']
    height = p['pcb_gap'] - p['baffle_clear']

    xs = [sgn * (inner + i * pitch) for i in range(n)]
    xs.sort()

    x_min = xs[0] - cw / 2.0 - frame
    x_max = xs[-1] + cw / 2.0 + frame
    y_min = min(bar_ys) - ch / 2.0 - frame
    y_max = max(bar_ys) + ch / 2.0 + frame

    # Unified lug scheme (matches the Moses baffle): 2 lugs on ONE long edge at the 5th cell from
    # each end, so the SAME 3D part serves Moses and Master/Booth. The lugs sit on the TOP (+Y) edge
    # (the identical part rotated 180 deg) so they point AWAY from the plate's bottom fold (the 12mm
    # folded lip that screws the enclosure to the faceplate) — see master_vu_screw_holes.
    lug_xs = (xs[4] + p.get('moses_baffle_lug_dy', 0.0), xs[n - 5] + p.get('moses_baffle_lug_dy', 0.0))   # = Moses
    lh = lug / 2.0
    xhi, xlo = max(lug_xs), min(lug_xs)   # xhi met first walking the top edge x_max -> x_min
    sk = comp.sketches.add(comp.xYConstructionPlane)
    lines = sk.sketchCurves.sketchLines
    pts = [
        (x_min, y_min),
        (x_max, y_min),
        (x_max, y_max),
        (xhi + lh, y_max),
        (xhi + lh, y_max + lug),
        (xhi - lh, y_max + lug),
        (xhi - lh, y_max),
        (xlo + lh, y_max),
        (xlo + lh, y_max + lug),
        (xlo - lh, y_max + lug),
        (xlo - lh, y_max),
        (x_min, y_max),
    ]
    for k in range(len(pts)):
        a, b = pts[k], pts[(k + 1) % len(pts)]
        lines.addByTwoPoints(_pt(a[0], a[1]), _pt(b[0], b[1]))
    binp = ext.createInput(sk.profiles.item(0),
                           adsk.fusion.FeatureOperations.NewBodyFeatureOperation)
    binp.startExtent = adsk.fusion.OffsetStartDefinition.create(_vi(z_bot))
    binp.setDistanceExtent(False, _vi(height))
    body = ext.add(binp).bodies.item(0)

    csk = comp.sketches.add(comp.xYConstructionPlane)
    crect = csk.sketchCurves.sketchLines
    for cx in xs:
        for cy in bar_ys:
            crect.addTwoPointRectangle(_pt(cx - cw / 2.0, cy - ch / 2.0),
                                       _pt(cx + cw / 2.0, cy + ch / 2.0))
    sr = p['baffle_pilot_d'] / 2.0   # mockup = printed part (vu_baffle) : pilot for the thread-forming M2
    circs = csk.sketchCurves.sketchCircles
    for lx in lug_xs:
        circs.addByCenterRadius(_pt(lx, y_max + lug / 2.0), sr * MM)
    cut_profiles = adsk.core.ObjectCollection.create()
    for prof in csk.profiles:
        cut_profiles.add(prof)
    cinp = ext.createInput(cut_profiles, adsk.fusion.FeatureOperations.CutFeatureOperation)
    cinp.setDistanceExtent(False, _vi(-(p['pcb_gap'] + 1.0)))
    cinp.participantBodies = [body]
    ext.add(cinp)
    return occ, comp


def build_led_component(root, name, p):
    """One 3 mm indicator LED at local origin, doming out of the front face.

    Fast mode: flat disc (single extrude). Detailed: hemisphere (revolve).
    Placed with z=plate_t so it sits proud of the front face over its hole.
    """
    occ = _new_component(root, name)
    comp = occ.component
    r = p['gain_led_d'] / 2.0
    if p.get('mockup_fast', False):
        sk = comp.sketches.add(comp.xYConstructionPlane)
        sk.sketchCurves.sketchCircles.addByCenterRadius(_pt(0, 0, 0), r * MM)
        inp = comp.features.extrudeFeatures.createInput(
            sk.profiles.item(0), adsk.fusion.FeatureOperations.NewBodyFeatureOperation)
        inp.setDistanceExtent(False, _vi(r))
        comp.features.extrudeFeatures.add(inp)
    else:
        sk = comp.sketches.add(comp.xZConstructionPlane)
        lines = sk.sketchCurves.sketchLines
        arcs = sk.sketchCurves.sketchArcs
        o = adsk.core.Point3D.create(0, 0, 0)
        base = adsk.core.Point3D.create(r * MM, 0, 0)
        top = adsk.core.Point3D.create(0, r * MM, 0)
        lines.addByTwoPoints(o, base)
        arcs.addByCenterStartSweep(o, base, math.pi / 2.0)
        lines.addByTwoPoints(top, o)
        rin = comp.features.revolveFeatures.createInput(
            sk.profiles.item(0), comp.zConstructionAxis,
            adsk.fusion.FeatureOperations.NewBodyFeatureOperation)
        rin.setAngleExtent(False, adsk.core.ValueInput.createByReal(2.0 * math.pi))
        comp.features.revolveFeatures.add(rin)
    return occ, comp


def place_instances(container, first_occ, comp, positions, z):
    """Place one occurrence per position inside `container` (an Occurrences collection).

    addExistingComponent() positions are interpreted relative to the component's
    *initial* occurrence, so we keep that initial occurrence at the identity (origin),
    add every real position absolutely, then delete the origin occurrence. `container`
    is the parent's `.occurrences` (the Mockups group), kept at world origin so the
    absolute coords land correctly.
    """
    for (x, y) in positions:
        container.addExistingComponent(comp, _xform(x, y, z))
    first_occ.deleteMe()


def _find_comp_def(design, name):
    """Find an existing component definition by name. Returns None if not found."""
    for comp in design.allComponents:
        if comp.name == name:
            return comp
    return None




def _collect_existing_occs(container, comp_name):
    """Collect all occurrences in container whose component matches comp_name."""
    result = []
    for i in range(container.count):
        occ = container.item(i)
        if occ.component.name == comp_name:
            result.append(occ)
    return result


def _occ_pos(occ):
    """Extract (x_mm, y_mm) from an occurrence's transform."""
    t = occ.transform
    return (t.translation.x / MM, t.translation.y / MM)


def sync_instances(container, comp, positions, z):
    """Incremental placement: move existing occurrences, add missing, delete extras."""
    existing = _collect_existing_occs(container, comp.name)
    needed = len(positions)

    for i, (x, y) in enumerate(positions):
        if i < len(existing):
            existing[i].transform = _xform(x, y, z)
        else:
            container.addExistingComponent(comp, _xform(x, y, z))

    for i in range(needed, len(existing)):
        try:
            existing[i].deleteMe()
        except Exception:
            pass


def _front_face(body, p):
    """The +Z planar face of the plate (where silkscreen / decal lives)."""
    z = p['plate_t'] * MM
    for f in body.faces:
        g = f.geometry
        if (isinstance(g, adsk.core.Plane) and abs(g.normal.z - 1.0) < 1e-3
                and abs(f.pointOnFace.z - z) < 1e-2):
            return f
    return None


def build_decal_labels(comp, p):
    """Apply the silkscreen labels as a single PNG decal on the plate front face.

    Physically-correct (ink, zero thickness) and renders as crisp filled white text.
    The PNG (generated by generate_labels_png.py from this same layout) is scaled to the
    full plate: the decal transform's diagonal is set to the plate half-extents (cm), so
    image pixel (0,0)->(plate_w,plate_h) maps exactly onto the plate face. Regenerate the
    PNG whenever the layout/labels change.
    """
    plate = None
    for b in comp.bRepBodies:
        if b.name == 'plate':
            plate = b
            break
    if not plate:
        return False
    front = _front_face(plate, p)
    if not front:
        return False
    path = p['decal_png']
    if not os.path.isabs(path):
        path = os.path.join(SCRIPT_DIR, path)
    if not os.path.exists(path):
        return False
    # Decal transform (verified empirically against this plate's front face):
    #   - the scale diagonal maps the unit image to a rectangle of (sx, sy) cm FULL size
    #     (not half-extents), so sx/sy = the full plate dimensions in cm;
    #   - the translation is the plate centre (the createInput `point`).
    fw, fh = p['plate_w'] * MM, p['plate_h'] * MM            # full plate size (cm) = decal scale
    cx, cy, cz = fw / 2.0, fh / 2.0, p['plate_t'] * MM       # plate centre
    di = comp.decals.createInput(path, [front], adsk.core.Point3D.create(cx, cy, cz))
    # front face ONLY: with chaining on (Fusion's default) the decal also projects onto the
    # hole walls + back/side faces, producing ghost/duplicated text bleeding through.
    di.isChainFaces = False
    di.opacity = int(p.get('decal_opacity', 100))
    m = adsk.core.Matrix3D.create()
    m.setWithArray([fw, 0, 0, cx,  0, fh, 0, cy,  0, 0, 1, cz,  0, 0, 0, 1])
    di.transform = m
    comp.decals.add(di)
    return True


def build_labels(comp, items, p, label_ap=None):
    """White silkscreen labels on the front face, built into their own component.

    Two modes (see `label_fast`):
    - pretty/slow (default): the text is embossed into real geometry (extruded
      `label_emboss` mm proud of the front face) so it renders white and carries no
      visible sketch box; the source sketch and its construction plane are hidden.
    - fast/ugly (`label_fast: True`): the flat sketch text is left visible and no
      geometry is extruded — rebuilds in a fraction of the time while iterating layout.
    """
    planes = comp.constructionPlanes
    pin = planes.createInput()
    pin.setByOffset(comp.xYConstructionPlane, _vi(p['plate_t']))
    front = planes.add(pin)
    sk = comp.sketches.add(front)
    texts = sk.sketchTexts
    made = []
    for it in items:
        if 'label' not in it:
            continue
        _lx, y = label_xy(p, it)
        try:
            tinp = texts.createInput2(it['label'], p['label_h'] * MM)
            tinp.setAsMultiLine(_pt(it['x'] - 12, y - p['label_h'], 0),
                                _pt(it['x'] + 12, y + p['label_h'], 0),
                                adsk.core.HorizontalAlignments.CenterHorizontalAlignment,
                                adsk.core.VerticalAlignments.MiddleVerticalAlignment, 0)
            made.append(texts.add(tinp))
        except Exception:
            pass
    # fast/ugly mode: keep the flat sketch text visible, skip the (slow) emboss
    if p.get('label_fast', False):
        try:
            sk.isVisible = True
            front.isLightBulbOn = False  # hide the construction plane grid, keep the text
        except Exception:
            pass
        return
    # emboss every glyph into white geometry in one extrude, then hide the sketch
    emboss = p.get('label_emboss', 0.0)
    if emboss > 0 and made:
        try:
            coll = adsk.core.ObjectCollection.create()
            for t in made:
                coll.add(t)
            ein = comp.features.extrudeFeatures.createInput(
                coll, adsk.fusion.FeatureOperations.NewBodyFeatureOperation)
            ein.setDistanceExtent(False, _vi(emboss))
            ef = comp.features.extrudeFeatures.add(ein)
            if label_ap:
                for b in ef.bodies:
                    try:
                        b.appearance = label_ap
                    except Exception:
                        pass
        except Exception:
            pass
    try:
        sk.isVisible = False
        front.isLightBulbOn = False
    except Exception:
        pass


def _pick_planar_face(body, nz, z_mm):
    """Largest planar face with normal ~(0,0,nz) sitting at world z = z_mm (mm)."""
    best, best_area = None, -1.0
    for f in body.faces:
        g = f.geometry
        if not isinstance(g, adsk.core.Plane):
            continue
        if abs(g.normal.z - nz) > 1e-3:
            continue
        bb = f.boundingBox
        if abs(bb.minPoint.z / MM - z_mm) > 0.05 or abs(bb.maxPoint.z / MM - z_mm) > 0.05:
            continue
        if f.area > best_area:
            best, best_area = f, f.area
    return best


def edge_treatments(comp, p):
    """Round / break the sharp steel edges of the plate body (safety + finish).

    - slot-mouth fillets: the re-entrant vertical corners where each ear mount-slot opens
      through the plate edge (the sharp prongs).
    - hole front chamfer: micro bevel on the front rim of every round hole (deburr).
    - edge break (opt-in): small chamfer around the whole front + back outer perimeter.
    (Plate-corner + VU-window radii are baked into the sketches, not here.)"""
    body = comp.bRepBodies.itemByName('plate')
    if not body:
        return
    ztop = p['plate_t']  # mm
    W = p['plate_w']
    fillets = comp.features.filletFeatures
    chamfers = comp.features.chamferFeatures

    # --- slot-mouth fillets (vertical re-entrant edges at each notch mouth) ---
    r_sm = p.get('slot_mouth_r', 0.0)
    if r_sm > 0 and p.get('mount_open', False):
        rslot = p['mount_hole_d'] / 2.0
        targets = []
        for m in mounting(p):
            edge = 0.0 if m['x'] < W / 2.0 else W
            targets.append((edge, m['y'] - rslot))
            targets.append((edge, m['y'] + rslot))
        col = adsk.core.ObjectCollection.create()
        for e in body.edges:
            if not isinstance(e.geometry, adsk.core.Line3D):
                continue
            s = e.startVertex.geometry
            en = e.endVertex.geometry
            sx, sy = s.x / MM, s.y / MM
            if abs(sx - en.x / MM) > 0.01 or abs(sy - en.y / MM) > 0.01:
                continue  # not a vertical (Z) edge
            for (tx, ty) in targets:
                if abs(sx - tx) < 0.05 and abs(sy - ty) < 0.05:
                    col.add(e)
                    break
        if col.count:
            try:
                finp = fillets.createInput()
                finp.edgeSetInputs.addConstantRadiusEdgeSet(col, _vi(r_sm), False)
                fillets.add(finp)
            except Exception:
                pass

    # --- micro chamfer on the front rim of every round hole (circular inner loops) ---
    ch = p.get('hole_front_cham', 0.0)
    if ch > 0:
        front = _pick_planar_face(body, 1.0, ztop)
        if front:
            col = adsk.core.ObjectCollection.create()
            for lp in front.loops:
                if lp.isOuter:
                    continue
                if lp.edges.count == 1 and isinstance(lp.edges.item(0).geometry, adsk.core.Circle3D):
                    col.add(lp.edges.item(0))
                else:
                    # keyhole pot holes (pot_hole_path): chamfer the round part = the nut seat
                    for k in range(lp.edges.count):
                        g = lp.edges.item(k).geometry
                        if isinstance(g, adsk.core.Arc3D) and                                 abs(g.radius - p['pot_hole_d'] / 2.0 * MM) < 1e-4:
                            col.add(lp.edges.item(k))
            if col.count:
                try:
                    cinp = chamfers.createInput2()
                    cinp.chamferEdgeSets.addEqualDistanceChamferEdgeSet(col, _vi(ch), False)
                    chamfers.add(cinp)
                except Exception:
                    pass

    # --- opt-in perimeter edge-break (front + back outer loops) ---
    if p.get('edge_break', False):
        sz = p.get('edge_break_size', 0.4)
        col = adsk.core.ObjectCollection.create()
        for nz, zlv in ((1.0, ztop), (-1.0, 0.0)):
            face = _pick_planar_face(body, nz, zlv)
            if not face:
                continue
            for lp in face.loops:
                if lp.isOuter:
                    for e in lp.edges:
                        col.add(e)
        if col.count:
            try:
                cinp = chamfers.createInput2()
                cinp.chamferEdgeSets.addEqualDistanceChamferEdgeSet(col, _vi(sz), False)
                chamfers.add(cinp)
            except Exception:
                pass


# ----------------------------------------------------------------------------------
# Build (UI-free) + run (interactive wrapper)
# ----------------------------------------------------------------------------------
def _delete_plate_and_labels(root):
    """Delete only the plate and labels components (not mockups)."""
    bases = [COMPONENT_NAME, LABELS_NAME]

    def matches(nm):
        return any(nm == b or nm.startswith(b + ' (') for b in bases)

    doomed = set()
    for occ in list(root.occurrences):
        try:
            if matches(occ.component.name):
                doomed.add(occ.component.entityToken)
        except Exception:
            pass
    for occ in list(root.occurrences):
        try:
            if occ.component.entityToken in doomed:
                occ.deleteMe()
        except Exception:
            pass
    design = root.parentDesign
    for comp in design.allComponents:
        try:
            if matches(comp.name):
                comp.name = '__del_' + comp.name
        except Exception:
            pass


def _find_mockups_group(root):
    """Find the existing Mockups group occurrence. Returns (occ, occurrences) or None."""
    for i in range(root.occurrences.count):
        occ = root.occurrences.item(i)
        if occ.component.name == MOCKUPS_NAME:
            return occ, occ.component.occurrences
    return None


def _get_or_build(design, root, name, builder, *args):
    """Return an existing component definition by name, or build a new one.

    `builder` is called as builder(root, name, *args) and must return (occ, comp).
    On cache hit the definition is reused and no new occurrence is created (returns
    (None, comp)). On cache miss it returns the fresh (occ, comp) — the caller must
    delete the origin occurrence after placing instances.
    """
    comp = _find_comp_def(design, name)
    if comp:
        return None, comp
    return builder(root, name, *args)


def export_plate_stl(design, comp, p):
    """Write the plate body to faceplate_plate.stl, as part of the build.

    Fusion already has the exact solid; asking it to save a mesh is a few lines, and it cannot
    disagree with the model. (This was briefly a standalone script that rebuilt the profile from
    PARAMS and extruded it -- 190 lines, a CSG dependency, and a second hand-written copy of the
    plate outline. For a mockup mesh that is not the fabrication path, that trade was wrong: the
    cut DXF is what a shop cuts, and that one stays scripted precisely because it must be
    producible and verifiable WITHOUT a Fusion licence.)

    Deliberately not fatal: a failed mesh export must not lose you the model you just built.
    """
    body = comp.bRepBodies.itemByName('plate')
    if body is None:
        return False
    out = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))),
                       'faceplate_plate.stl')
    try:
        em = design.exportManager
        opts = em.createSTLExportOptions(body, out)
        opts.isBinaryFormat = True
        opts.meshRefinement = adsk.fusion.MeshRefinementSettings.MeshRefinementHigh
        return em.execute(opts)
    except Exception:
        return False


def build(design):
    """Build the whole faceplate + instanced mockups. Returns a summary dict. No UI."""
    import time as _t
    _timings = []
    def _lap(label):
        _timings.append((label, _t.perf_counter()))

    _lap('start')
    design.designType = adsk.fusion.DesignTypes.ParametricDesignType
    p = PARAMS

    root = design.rootComponent

    incremental = _find_mockups_group(root) is not None
    if incremental:
        _delete_plate_and_labels(root)
    else:
        delete_existing(root)
    _lap('cleanup')

    design.isComputeDeferred = True

    # --- Faceplate component (plate + holes + labels) ---
    occ = root.occurrences.addNewComponent(adsk.core.Matrix3D.create())
    comp = occ.component
    comp.name = COMPONENT_NAME

    sk_plate = comp.sketches.add(comp.xYConstructionPlane)
    add_path(sk_plate, plate_boundary(p))
    ext = comp.features.extrudeFeatures
    pinp = ext.createInput(sk_plate.profiles.item(0),
                           adsk.fusion.FeatureOperations.NewBodyFeatureOperation)
    pinp.setDistanceExtent(False, _vi(p['plate_t']))
    plate_ext = ext.add(pinp)
    plate_ext.bodies.item(0).name = 'plate'
    _lap('plate_body')

    left = left_block(p)
    eqs = eq_row(p)
    mpots, mtoggles, mvus = moses_bands(p)
    mbpots, mbvus = master_bridge(p)
    bpots, bleds = booth(p)
    mounts = mounting(p)
    leds = gain_leds(p) + bleds
    pcbs = pcb_holes(p)
    mvb_screws = master_vu_screw_holes(p) + moses_baffle_screw_holes(p)
    all_pots = left + mpots + mbpots + bpots + (eqs if p.get('eq_lug_notch', True) else [])
    round_pots = [] if p.get('eq_lug_notch', True) else eqs    # lug cut off -> round hole
    all_labels = label_items(p)
    _lap('layout_calc')

    # Every cut comes from cut_features() — the SAME definition export_cut_dxf.py sends to the
    # fab, so the model and the fab file cannot disagree about what is cut out of the sheet.
    cuts = cut_features(p)

    # Sketch 1: round holes (pots, toggles, mounts, LEDs, screws) — fast, few entities
    sk_holes = comp.sketches.add(comp.xYConstructionPlane)
    for items, dia in cuts['circles']:
        add_circle_holes(sk_holes, items, dia)
    for it in cuts['pot_holes']:
        add_path(sk_holes, pot_hole_path(p, it['x'], it['y']))
    # Edge-opening notches are not cut here — they are part of the plate profile itself now
    # (plate_boundary), so the outline is a single closed contour with no self-intersections.
    # Only the CLOSED obround slots are holes to subtract.
    if not p.get('mount_open', False):
        add_obround_holes(sk_holes, cuts['mounts'], p['mount_hole_d'], p['mount_slot_len'],
                          p.get('mount_slot_vertical', True))
    _lap('sketch_circles')

    # Sketch 2: the rect windows (VU). Split into two sketches, as before, to avoid O(n^2)
    # constraint solving in a single one — Moses' standard LED windows, then the wider
    # Master/Booth bars. Both carry their own w/h now, so add_rect_windows serves both.
    sk_vus = comp.sketches.add(comp.xYConstructionPlane)
    add_rect_windows(sk_vus, [w for w in cuts['windows'] if w['group'] == 'moses_vu'], p)
    _lap('sketch_moses_vus')

    # Sketch 3: Master VU rect windows
    sk_mvus = comp.sketches.add(comp.xYConstructionPlane)
    add_rect_windows(sk_mvus, [w for w in cuts['windows'] if w['group'] == 'master_vu'], p)
    _lap('sketch_master_vus')

    cut_profiles = adsk.core.ObjectCollection.create()
    for sk in (sk_holes, sk_vus, sk_mvus):
        for prof in sk.profiles:
            cut_profiles.add(prof)
    _lap('collect_profiles')

    cinp = ext.createInput(cut_profiles, adsk.fusion.FeatureOperations.CutFeatureOperation)
    cinp.setDistanceExtent(False, _vi(p['plate_t'] + 1.0))
    ext.add(cinp)
    _lap('cut_holes')

    fast = p.get('fast_iter', False)
    if not fast:
        edge_treatments(comp, p)
    _lap('edge_treatments')

    # --- VU window corner fillets (batch 3D fillet on all rectangular-hole vertical edges) ---
    # Done AFTER edge_treatments so the chamfer loop runs on a simpler body.
    vu_r = p.get('vu_win_r', 0.0)
    if vu_r > 0 and not fast:
        body = comp.bRepBodies.itemByName('plate')
        if body:
            zt = p['plate_t']
            margin = p.get('ear_w', 20.0)
            col = adsk.core.ObjectCollection.create()
            for e in body.edges:
                if not isinstance(e.geometry, adsk.core.Line3D):
                    continue
                sv, ev = e.startVertex.geometry, e.endVertex.geometry
                sx, sy = sv.x / MM, sv.y / MM
                ex, ey = ev.x / MM, ev.y / MM
                if abs(sx - ex) > 0.01 or abs(sy - ey) > 0.01:
                    continue
                dz = abs(sv.z - ev.z) / MM
                if abs(dz - zt) > 0.05:
                    continue
                if sx < margin or sx > p['plate_w'] - margin:
                    continue
                col.add(e)
            if col.count:
                try:
                    finp = comp.features.filletFeatures.createInput()
                    finp.edgeSetInputs.addConstantRadiusEdgeSet(col, _vi(vu_r), False)
                    comp.features.filletFeatures.add(finp)
                except Exception:
                    pass
    _lap('vu_fillets')

    apply_appearance(design, comp, APPEARANCES['plate'])
    _lap('plate_appearance')

    export_plate_stl(design, comp, p)
    _lap('export_stl')

    # --- Instanced mockups ---
    _lap('mockups_start')
    if p['build_mockups'] and not fast:
        z_front = p['plate_t']
        s_moses = p.get('moses_y_shift', 0.0)
        small_pos = [(it['x'], it['y']) for it in all_pots if it.get('cap') not in ('medium', 'eq')]
        med_pos = [(it['x'], it['y']) for it in all_pots if it.get('cap') == 'medium' and it.get('label') != 'master']
        master_pos = [(it['x'], it['y']) for it in all_pots if it.get('label') == 'master']
        eq_pos = [(it['x'], it['y']) for it in all_pots if it.get('cap') == 'eq']
        tog_pos = [(it['x'], it['y']) for it in mtoggles]
        vu_pos = [(xc + dx, p['vu_y0'] + s_moses + ((p['vu_count'] - 1) * p['vu_led_pitch']) / 2.0)
                  for xc in moses_band_centers(p) for dx in (p['vu_dx_a'], p['vu_dx_b'])]

        color_ap = {'amber': APPEARANCES['vu'], 'red': APPEARANCES['vu_red'],
                    'green': APPEARANCES['vu_green']}
        metal_ap = ensure_appearance(design, APPEARANCES['metal'])

        if incremental:
            _, group = _find_mockups_group(root)

            def _sync(name, builder, builder_args, positions, z, ap_name=None):
                comp_def = _find_comp_def(design, name)
                if not comp_def:
                    occ_new, comp_def = builder(root, name, *builder_args)
                    if ap_name:
                        apply_appearance(design, comp_def, ap_name)
                    place_instances(group, occ_new, comp_def, positions, z)
                else:
                    sync_instances(group, comp_def, positions, z)

            _sync('Cap_Small', build_cap_component, (p['knob_small_d'], p,
                  ensure_appearance(design, APPEARANCES['small']), metal_ap),
                  small_pos, z_front)
            _sync('Cap_Medium', build_cap_component, (p['knob_medium_d'], p,
                  ensure_appearance(design, APPEARANCES['medium']), metal_ap),
                  med_pos, z_front)
            _sync('Cap_Master', build_cap_component, (p['knob_master_d'], p,
                  ensure_appearance(design, APPEARANCES['medium']), metal_ap),
                  master_pos, z_front)
            _sync('Cap_EQ', build_cap_component, (p['knob_eq_d'], p,
                  ensure_appearance(design, APPEARANCES['small']), metal_ap),
                  eq_pos, z_front)
            _sync('Toggle', build_toggle_component, (p,),
                  tog_pos, z_front, APPEARANCES['toggle'])

            if p.get('vu_assembly', True):
                by_color = {}
                for v in mvus:
                    by_color.setdefault(v['color'], []).append((v['x'], v['y']))
                for color in sorted(by_color):
                    _sync('VU_LED_' + color.capitalize(), build_vu_led_component, (p,),
                          by_color[color], -p['pcb_gap'], color_ap[color])
                _sync('VU_Baffle', build_baffle_component, (p,),
                      [(xc, s_moses) for xc in moses_band_centers(p)], 0.0,
                      APPEARANCES['baffle'])

            if mbvus and p.get('build_master_vu_mockup', True):
                mb_by_color = {}
                for v in mbvus:
                    mb_by_color.setdefault(v['color'], []).append((v['x'], v['y']))
                for color in sorted(mb_by_color):
                    _sync('Master_VU_LED_' + color.capitalize(),
                          build_master_vu_led_component, (p,),
                          mb_by_color[color], -p['pcb_gap'], color_ap[color])
                _sync('Master_VU_Baffle', build_master_vu_baffle_component,
                      (p, -1),
                      [(p['master_x'], 0.0), (p['booth_x'], 0.0)], 0.0,
                      APPEARANCES['baffle'])

            if leds:
                _sync('Gain_LED', build_led_component, (p,),
                      [(it['x'], it['y']) for it in leds], z_front, APPEARANCES['led'])

        else:
            group = _new_component(root, MOCKUPS_NAME).component.occurrences

            so, sc = build_cap_component(root, 'Cap_Small', p['knob_small_d'], p,
                                         ensure_appearance(design, APPEARANCES['small']), metal_ap)
            place_instances(group, so, sc, small_pos, z_front)

            mo, mc = build_cap_component(root, 'Cap_Medium', p['knob_medium_d'], p,
                                         ensure_appearance(design, APPEARANCES['medium']), metal_ap)
            place_instances(group, mo, mc, med_pos, z_front)

            master_occ, master_comp = build_cap_component(root, 'Cap_Master', p['knob_master_d'], p,
                                          ensure_appearance(design, APPEARANCES['medium']), metal_ap)
            place_instances(group, master_occ, master_comp, master_pos, z_front)

            eo, ec_ = build_cap_component(root, 'Cap_EQ', p['knob_eq_d'], p,
                                          ensure_appearance(design, APPEARANCES['small']), metal_ap)
            place_instances(group, eo, ec_, eq_pos, z_front)

            to, tc = build_toggle_component(root, 'Toggle', p)
            apply_appearance(design, tc, APPEARANCES['toggle'])
            place_instances(group, to, tc, tog_pos, z_front)

            if p.get('vu_assembly', True):
                by_color = {}
                for v in mvus:
                    by_color.setdefault(v['color'], []).append((v['x'], v['y']))
                for color in sorted(by_color):
                    ulo, ulc = build_vu_led_component(root, 'VU_LED_' + color.capitalize(), p)
                    apply_appearance(design, ulc, color_ap[color])
                    place_instances(group, ulo, ulc, by_color[color], -p['pcb_gap'])
                bo, bc = build_baffle_component(root, 'VU_Baffle', p)
                apply_appearance(design, bc, APPEARANCES['baffle'])
                place_instances(group, bo, bc, [(xc, s_moses) for xc in moses_band_centers(p)], 0.0)
            else:
                vo, vc = build_vu_lens_component(root, 'VU_Lens', p)
                apply_appearance(design, vc, APPEARANCES['vu'])
                place_instances(group, vo, vc, vu_pos, 0.0)

            if mbvus and p.get('build_master_vu_mockup', True):
                mb_by_color = {}
                for v in mbvus:
                    mb_by_color.setdefault(v['color'], []).append((v['x'], v['y']))
                for color in sorted(mb_by_color):
                    mlo, mlc = build_master_vu_led_component(
                        root, 'Master_VU_LED_' + color.capitalize(), p)
                    apply_appearance(design, mlc, color_ap[color])
                    place_instances(group, mlo, mlc, mb_by_color[color], -p['pcb_gap'])
                mbo, mbc = build_master_vu_baffle_component(
                    root, 'Master_VU_Baffle', p, sgn=-1)
                apply_appearance(design, mbc, APPEARANCES['baffle'])
                place_instances(group, mbo, mbc,
                                [(p['master_x'], 0.0), (p['booth_x'], 0.0)], 0.0)

            if leds:
                lo, lc = build_led_component(root, 'Gain_LED', p)
                apply_appearance(design, lc, APPEARANCES['led'])
                place_instances(group, lo, lc, [(it['x'], it['y']) for it in leds], z_front)

    _lap('mockups_done')

    # --- Labels ---
    if p['build_labels'] and not fast:
        if p.get('label_decal'):
            build_decal_labels(comp, p)
        else:
            labels_comp = _new_component(root, LABELS_NAME).component
            build_labels(labels_comp, all_labels, p, ensure_appearance(design, APPEARANCES['label']))

    _lap('labels_done')

    # --- PCB zone envelopes (green rectangles + component crosshairs) ---
    if p.get('build_pcb_zones', False) and not fast:
        zones = pcb_zones(p)
        pcb_sk = comp.sketches.add(comp.xYConstructionPlane)
        pcb_sk.name = 'PCB_Zones'
        pcb_lines = pcb_sk.sketchCurves.sketchLines
        green = adsk.core.Color.create(0, 200, 0, 255)
        for _name, x0, y0, x1, y1 in zones:
            rect = pcb_lines.addTwoPointRectangle(_pt(x0, y0), _pt(x1, y1))
            for line in rect:
                line.overrideColor = green
                line.isFixed = True

        cross_arm = 2.0
        col_pot = adsk.core.Color.create(0, 200, 255, 255)
        col_toggle = adsk.core.Color.create(255, 0, 255, 255)
        col_led = adsk.core.Color.create(255, 60, 60, 255)
        col_vu = adsk.core.Color.create(255, 200, 0, 255)
        col_screw = adsk.core.Color.create(200, 200, 200, 255)

        def _draw_cross(x, y, color, arm=cross_arm):
            h = pcb_lines.addByTwoPoints(_pt(x - arm, y), _pt(x + arm, y))
            v = pcb_lines.addByTwoPoints(_pt(x, y - arm), _pt(x, y + arm))
            for ln in (h, v):
                ln.overrideColor = color
                ln.isFixed = True

        for it in all_pots:
            _draw_cross(it['x'], it['y'], col_pot)
        for it in mtoggles:
            _draw_cross(it['x'], it['y'], col_toggle)
        for it in leds:
            _draw_cross(it['x'], it['y'], col_led, arm=1.5)
        for v in mvus:
            _draw_cross(v['x'], v['y'], col_vu, arm=1.0)
        for v in mbvus:
            _draw_cross(v['x'], v['y'], col_vu, arm=1.0)
        for h in mvb_screws:
            _draw_cross(h['x'], h['y'], col_screw, arm=1.5)
    _lap('pcb_zones')

    design.isComputeDeferred = False
    _lap('deferred_flush')

    # Build timing report
    timing_lines = []
    for i in range(1, len(_timings)):
        label = _timings[i][0]
        dt = _timings[i][1] - _timings[i - 1][1]
        timing_lines.append('{}: {:.1f}s'.format(label, dt))

    mode = 'incremental' if incremental else 'full'
    return {
        'pots': len(all_pots), 'toggles': len(mtoggles),
        'mounts': len(mounts), 'vu_windows': len(mvus), 'gain_leds': len(leds),
        'mode': mode, 'timings': '\n'.join(timing_lines),
    }


def run(context):
    ui = None
    try:
        app = adsk.core.Application.get()
        ui = app.userInterface
        import time as _time
        app.documents.add(adsk.core.DocumentTypes.FusionDesignDocumentType)
        design = adsk.fusion.Design.cast(app.activeProduct)
        t0 = _time.perf_counter()
        result = build(design)
        elapsed = _time.perf_counter() - t0
        em, es = divmod(int(elapsed), 60)
        eh, em = divmod(em, 60)
        ui.messageBox(
            'Faceplate built in {:02d}:{:02d}:{:02d} ({}).\n'
            'Pots (Ø{:.0f}): {}\nToggles (Ø{:.0f}): {}\nMount holes (Ø{:.1f}): {}\n'
            'VU windows: {}\n\n--- Timings ---\n{}'.format(
                eh, em, es, result.get('mode', 'full'),
                PARAMS['pot_hole_d'], result['pots'], PARAMS['toggle_hole_d'], result['toggles'],
                PARAMS['mount_hole_d'], result['mounts'], result['vu_windows'],
                result.get('timings', '')))
    except Exception:
        if ui:
            ui.messageBox('Failed:\n{}'.format(traceback.format_exc()))
