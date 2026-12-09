# SPDX-License-Identifier: PolyForm-Shield-1.0.0
# -*- coding: utf-8 -*-
"""Host-side unit tests for the pure layout functions (no Fusion needed).
Run: python hardware/main_module/faceplate/main_module_faceplate/test_layout.py"""
import os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import main_module_faceplate as fp

P = fp.PARAMS
OPEN_MIN = P.get('open_margin', 40.0)              # single source: PARAMS['open_margin']
OPEN_MAX = P['plate_w'] - P.get('open_margin', 40.0)


def test_master_counts():
    pots, vus = fp.master_bridge(P)
    assert len(pots) == 1 and pots[0]['label'] == 'master' and pots[0]['cap'] == 'medium'
    # 2 sides x 2 bars (level+gr) x count segments
    assert len(vus) == 4 * int(P['master_vu_count'])


def test_master_within_opening():
    pots, vus = fp.master_bridge(P)
    assert OPEN_MIN < pots[0]['x'] < OPEN_MAX
    for v in vus:
        assert OPEN_MIN <= v['x'] - v['w'] / 2.0 and v['x'] + v['w'] / 2.0 <= OPEN_MAX, v


def test_master_color_center_out():
    n = int(P['master_vu_count'])
    assert fp.master_vu_color(P, 0) == 'green'          # nearest knob
    assert fp.master_vu_color(P, n - 1) == 'red'        # outer end
    rc = int(P['master_vu_red_count']); ac = int(P['master_vu_amber_count'])
    assert fp.master_vu_color(P, n - rc) == 'red'
    assert fp.master_vu_color(P, n - rc - 1) == 'amber'
    assert fp.master_vu_color(P, n - rc - ac) == 'amber'
    assert fp.master_vu_color(P, n - rc - ac - 1) == 'green'


def test_master_cap_clearance_and_independent_layout():
    """The larger front knob must fit without moving VU windows, screws or PCB edges."""
    old = dict(P, master_cap_d=15.0)
    master = fp.master_bridge(P)[0][0]
    radius = master['cap_d'] / 2.0
    assert master['y'] - radius >= P['fold_h'] + 1.0
    assert OPEN_MIN < master['x'] - radius < master['x'] + radius < OPEN_MAX
    assert fp.master_bridge(P)[1] == fp.master_bridge(old)[1]
    assert fp.master_vu_screw_holes(P) == fp.master_vu_screw_holes(old)
    assert fp.pcb_zones(P) == fp.pcb_zones(old)
    for vu in fp.master_bridge(P)[1]:
        assert abs(vu['x'] - master['x']) - vu['w'] / 2.0 > radius
    assert fp.label_xy(P, master)[1] > master['y'] + radius


def test_booth_within_opening():
    pots, leds = fp.booth(P)
    assert len(pots) == 1 and pots[0]['label'] == 'booth' and pots[0]['cap'] == 'medium'
    assert pots[0]['x'] + P['cap_medium_d'] / 2.0 <= OPEN_MAX
    assert leds[0]['x'] + P['gain_led_d'] / 2.0 <= OPEN_MAX
    assert pots[0]['y'] == P['master_y']


def test_booth_pcb_alignment():
    """Booth PCB must not overlap Master PCB (same board, LEDs extend left from knob)."""
    zones = fp.pcb_zones(P)
    master = [z for z in zones if z[0] == 'Master VU'][0]
    booth = [z for z in zones if z[0] == 'Booth VU'][0]
    assert booth[1] >= master[3], \
        f'Master/Booth overlap: master right={master[3]:.1f} booth left={booth[1]:.1f}'
    assert P['booth_y'] == P['master_y'], 'Booth and Master must be on the same line'


def test_moses_shift_applied():
    s = P['moses_y_shift']
    pots, toggles, vus = fp.moses_bands(P)
    makeup = [q for q in pots if q['cap'] == 'medium'][0]
    assert abs(makeup['y'] - (P['m_makeup_y'] + s)) < 1e-6
    top = max(q['y'] for q in pots) + P['cap_small_d'] / 2.0
    assert top < P['eq_y'] - P['cap_small_d'] / 2.0
    assert makeup['y'] - P['cap_medium_d'] / 2.0 > P['master_y'] + P['master_cap_d'] / 2.0


def test_master_vu_baffle_fits():
    """Both per-side baffles fit within the 400mm opening."""
    inner = P['strip_layout_cap_d'] / 2.0 + P['master_vu_gap'] + P['master_vu_w'] / 2.0
    last_x = inner + (int(P['master_vu_count']) - 1) * P['master_vu_pitch']
    cw = P['master_vu_w'] + 2.0 * P['baffle_cell_mx']
    frame = P['baffle_frame_t']
    extent = last_x + cw / 2.0 + frame
    # Left baffle extends left from master
    assert P['master_x'] - extent >= OPEN_MIN, 'left baffle outside opening'
    # Right baffle extends left from booth
    assert P['booth_x'] - extent >= OPEN_MIN, 'right baffle outside opening'
    # Right baffle inner edge should not extend past booth
    assert P['booth_x'] + inner <= OPEN_MAX, 'booth knob outside opening'


def test_master_vu_screw_holes():
    """Baffle screw holes within plate bounds and no collision with knob holes."""
    import math
    screws = fp.master_vu_screw_holes(P)
    assert len(screws) == 4
    sr = P['baffle_screw_d'] / 2.0
    all_pots = fp.master_bridge(P)[0] + fp.booth(P)[0]
    for h in screws:
        assert 0 < h['x'] - sr and h['x'] + sr < P['plate_w']
        assert 0 < h['y'] - sr and h['y'] + sr < P['plate_h']
        for pot in all_pots:
            d = math.hypot(h['x'] - pot['x'], h['y'] - pot['y'])
            assert d > (sr + P['pot_hole_d'] / 2.0 + 1.0), \
                f'screw at ({h["x"]:.1f},{h["y"]:.1f}) too close to {pot["label"]} ({d:.1f}mm)'


def test_moses_baffle_screw_holes():
    """Moses baffle screw holes are within plate, on the left (knob) side, and don't collide."""
    import math
    screws = fp.moses_baffle_screw_holes(P)
    assert len(screws) == 2 * int(P['moses_bands'])  # 2 per band
    sr = P['baffle_screw_d'] / 2.0
    mpots, mtoggles, _ = fp.moses_bands(P)
    # All screws should be at the same relative x (left edge of baffle)
    rel_xs = set()
    for h in screws:
        assert 0 < h['x'] - sr and h['x'] + sr < P['plate_w']
        assert 0 < h['y'] - sr and h['y'] + sr < P['plate_h']
        for c in mpots:
            d = math.hypot(h['x'] - c['x'], h['y'] - c['y'])
            assert d > (sr + P['pot_hole_d'] / 2.0 + 1.0), \
                f'screw ({h["x"]:.1f},{h["y"]:.1f}) too close to pot ({c["x"]:.1f},{c["y"]:.1f}) d={d:.1f}'
        for c in mtoggles:
            d = math.hypot(h['x'] - c['x'], h['y'] - c['y'])
            assert d > (sr + P['toggle_hole_d'] / 2.0 + 1.0), \
                f'screw ({h["x"]:.1f},{h["y"]:.1f}) too close to toggle ({c["x"]:.1f},{c["y"]:.1f}) d={d:.1f}'


def test_pcb_zones():
    """All PCB zones have positive dimensions, fit within the plate, and Master/Booth don't overlap."""
    zones = fp.pcb_zones(P)
    assert len(zones) == 17
    for name, x0, y0, x1, y1 in zones:
        assert x1 > x0 and y1 > y0, f'{name} has non-positive size'
        assert x0 >= 0 and x1 <= P['plate_w'], f'{name} outside plate width'
        assert y0 >= 0 and y1 <= P['plate_h'], f'{name} outside plate height'
    master = [z for z in zones if z[0] == 'Master VU'][0]
    booth = [z for z in zones if z[0] == 'Booth VU'][0]
    assert booth[1] >= master[3], \
        f'Master/Booth overlap: master right={master[3]:.1f} booth left={booth[1]:.1f}'


def test_master_booth_are_the_same_pcb():
    """PLACEMENT_CONSTRAINTS.md §4: Master and Booth are two copies of ONE board, so there is a
    single part to fabricate and order twice. The per-band EQ briefly forced them into a single
    merged board (to free the IDC slot above the VU bars); the EQ is web-only now, and §4 is
    back. Falsifiable: nudge master_vu_gap for one of them and this fails."""
    zones = dict((z[0], z[1:]) for z in fp.pcb_zones(P))
    (mx0, my0, mx1, my1) = zones['Master VU']
    (bx0, by0, bx1, by1) = zones['Booth VU']
    assert abs((mx1 - mx0) - (bx1 - bx0)) < 1e-6, 'Master/Booth boards differ in width'
    assert abs((my1 - my0) - (by1 - by0)) < 1e-6, 'Master/Booth boards differ in height'
    assert abs(my0 - by0) < 1e-6 and abs(my1 - by1) < 1e-6, 'boards not on the same Y band'


def test_moses_pots_do_not_collide():
    """No two pot caps on the plate may overlap."""
    import math
    pots = fp.moses_bands(P)[0]
    for i, a in enumerate(pots):
        for b in pots[i + 1:]:
            ra = P['cap_medium_d'] / 2.0 if a['cap'] == 'medium' else P['cap_small_d'] / 2.0
            rb = P['cap_medium_d'] / 2.0 if b['cap'] == 'medium' else P['cap_small_d'] / 2.0
            d = math.hypot(a['x'] - b['x'], a['y'] - b['y'])
            assert d > ra + rb, '%s and %s overlap (d=%.1f, need >%.1f)' % (
                a['label'], b['label'], d, ra + rb)


def _dxf_geometry(text):
    """The geometry of a DXF, with everything non-reproducible stripped, so that two exports of
    the same layout compare equal and only a REAL move shows up:
      - drop the HEADER (fresh creation timestamp + fresh GUID on every export);
      - drop ezdxf's version/timestamp stamp, which it also writes INSIDE the ENTITIES section
        ("1.4.4 @ 2026-07-14T14:35:01.474814+00:00");
      - normalise line endings (a fresh export is CRLF on Windows, the same file checked out of
        git is LF).
    Without these three, every regeneration looks like a change and the guard gets ignored."""
    import re
    i = text.find('ENTITIES')
    assert i != -1, 'no ENTITIES section in this DXF'
    stamp = re.compile(r'^\d+\.\d+\.\d+ @ \d{4}-\d{2}-\d{2}T')
    return '\n'.join(ln for ln in text[i:].replace('\r\n', '\n').split('\n')
                     if not stamp.match(ln))


def test_committed_pcb_dxfs_match_the_current_layout():
    """The DXFs under pcb_dxf/ are what gets SENT TO A FAB. They are generated artefacts, so they
    silently rot whenever PARAMS moves and nobody re-exports -- and a stale one means a board
    etched to last month's geometry. This has already happened twice on this branch.

    Regenerate into a temp dir and compare the geometry (not the header, which carries a fresh
    timestamp + GUID each run).

    KNOW WHAT THIS DOES AND DOESN'T CATCH. Zone DXFs are emitted in each board's LOCAL
    coordinates, and a zone's bbox is derived from the very components inside it. So this guard
    sees any change to a board's INTERNAL geometry (a pot moving relative to its board, a
    component added or removed, a board resized) and is BLIND to a whole-zone translation across
    the plate (`moses_y_shift`, `booth_x`, `eq_x0` ...) -- the board is identical, it just sits
    somewhere else on the steel. Those are caught by the label-decal guard instead, whose
    coordinates are absolute. Neither guard sees hole DIAMETERS: no committed artefact encodes
    them (the PCB DXFs carry fixed-length crosshairs, the decal carries text). That is exactly
    how c99bf5a's 7 -> 9mm pot bushing never reached the plate-cut file."""
    import tempfile, shutil, io, contextlib
    import export_pcb_dxf

    committed_dir = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'pcb_dxf')
    tmp = tempfile.mkdtemp(prefix='nexus_dxf_')
    try:
        # export_pcb_dxf.main() reads argv[1] as the output dir and is chatty; silence it.
        argv, sys.argv = sys.argv, [sys.argv[0], tmp]
        try:
            with contextlib.redirect_stdout(io.StringIO()):
                export_pcb_dxf.main()
        finally:
            sys.argv = argv

        fresh = sorted(f for f in os.listdir(tmp) if f.endswith('.dxf'))
        have = sorted(f for f in os.listdir(committed_dir) if f.endswith('.dxf'))
        assert fresh == have, \
            'pcb_dxf/ is out of step with the exporter:\n  committed: %s\n  generated: %s' % (
                have, fresh)

        stale = []
        for f in have:
            with open(os.path.join(tmp, f), encoding='utf-8', errors='replace') as fh:
                a = _dxf_geometry(fh.read())
            with open(os.path.join(committed_dir, f), encoding='utf-8', errors='replace') as fh:
                b = _dxf_geometry(fh.read())
            if a != b:
                stale.append(f)
        assert not stale, \
            'committed DXF(s) no longer match PARAMS -- re-run export_pcb_dxf.py: %s' % stale
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


def test_plate_outline_is_a_single_closed_non_crossing_contour():
    """What a laser-cutting service actually checks before it will quote the file:
    every path closed, and no two lines crossing. Ours failed on both counts, and we only
    found out when the upload was REJECTED -- "x8 Intersections: les traits du plan ne peuvent
    pas se croiser".

    The cause: the plate was drawn as a plain rounded rectangle, with the 4 edge-opening
    mounting notches drawn as separate profiles that OVERRUN the plate edge. That is fine in
    Fusion, which just subtracts them in 3D -- but on paper each notch's two straight sides
    cross the rectangle's edge line. 4 notches x 2 sides = the 8 intersections. plate_boundary()
    now walks the notches into the perimeter, so there is one closed contour and nothing
    crosses.

    Reproduce the service's two checks here, so the next person finds out from a test and not
    from a rejected order. Falsifiable, and verified against the old construction: it trips the
    closure check first (the notch profiles are not part of the perimeter, so the path breaks),
    and a bow-tie outline trips the crossing check."""
    import math

    segs = fp.plate_boundary(P)
    assert segs, 'the plate has no outline'

    def ends(s):
        if s[0] == 'line':
            return s[1], s[2]
        _k, (cx, cy), r, a0, a1 = s
        at = lambda a: (cx + r * math.cos(math.radians(a)), cy + r * math.sin(math.radians(a)))
        return at(a0), at(a1)

    # 1. One continuous, closed path: each segment must start where the last one ended.
    for i, s in enumerate(segs):
        _a, end = ends(s)
        start, _b = ends(segs[(i + 1) % len(segs)])
        gap = math.hypot(end[0] - start[0], end[1] - start[1])
        assert gap < 1e-9, \
            'the outline breaks after segment %d (%s): %.4fmm gap -- an OPEN PATH, which a ' \
            'cutting service will reject' % (i, s[0], gap)

    # 2. No crossings. Tessellate the arcs and walk every pair of non-adjacent edges.
    pts = []
    for s in segs:
        if s[0] == 'line':
            if not pts:
                pts.append(s[1])
            pts.append(s[2])
        else:
            _k, (cx, cy), r, a0, a1 = s
            n = 16
            arc = [(cx + r * math.cos(math.radians(a0 + (a1 - a0) * i / n)),
                    cy + r * math.sin(math.radians(a0 + (a1 - a0) * i / n))) for i in range(n + 1)]
            if not pts:
                pts.append(arc[0])
            pts += arc[1:]
    pts = pts[:-1]                                   # drop the duplicated closing point

    def cross(o, a, b):
        return (a[0] - o[0]) * (b[1] - o[1]) - (a[1] - o[1]) * (b[0] - o[0])

    def crosses(p1, p2, p3, p4):
        d1, d2 = cross(p3, p4, p1), cross(p3, p4, p2)
        d3, d4 = cross(p1, p2, p3), cross(p1, p2, p4)
        return ((d1 > 0) != (d2 > 0)) and ((d3 > 0) != (d4 > 0))

    n = len(pts)
    hits = []
    for i in range(n):
        a1, a2 = pts[i], pts[(i + 1) % n]
        for j in range(i + 2, n):
            if i == 0 and j == n - 1:
                continue                             # adjacent across the seam
            b1, b2 = pts[j], pts[(j + 1) % n]
            if crosses(a1, a2, b1, b2):
                hits.append((i, j))
    assert not hits, \
        'the plate outline crosses itself %d time(s) -- a cutting service rejects this. ' \
        'First at edges %r' % (len(hits), hits[:4])


def test_committed_cut_dxf_matches_the_current_layout():
    """main_module_faceplate_cut.dxf is THE fab file -- the one a shop cuts the 2mm plate from.
    A stale one does not merely mislead: it scraps metal.

    It used to be a manual Fusion export, and it rotted exactly that way. c99bf5a took the pot
    bushing from 7 to 9mm (Alps RK09L) and the cut file kept its 7mm holes: 63 holes at the old
    diameter, missing the whole Master/Booth bridge, 161 windows against the 216 the plate needs.
    Nothing could catch it, because nothing in the repo could re-derive it -- no test can re-run
    Fusion. So it is now generated by export_cut_dxf.py, from the same cut_features() that
    build() is built from, and re-derived here.

    This guard is what closes the LAST blind spot: hole DIAMETERS. Neither the PCB-zone guard
    (fixed-length crosshairs) nor the decal guard (text) encodes them, so `pot_hole_d 9 -> 7`
    used to slip through both. It does not slip through this one.

    Falsifiable: change any hole diameter, move any control, or resize the plate, without
    re-running export_cut_dxf.py, and this fails."""
    import tempfile, shutil, io, contextlib
    import export_cut_dxf

    here = os.path.dirname(os.path.abspath(__file__))
    committed = os.path.join(here, 'main_module_faceplate_cut.dxf')
    assert os.path.exists(committed), 'the plate-cut DXF is missing'

    tmp = tempfile.mkdtemp(prefix='nexus_cut_')
    try:
        fresh = os.path.join(tmp, 'cut.dxf')
        argv, sys.argv = sys.argv, [sys.argv[0], fresh]
        try:
            with contextlib.redirect_stdout(io.StringIO()):
                export_cut_dxf.main()
        finally:
            sys.argv = argv

        with open(fresh, encoding='utf-8', errors='replace') as fh:
            a = _dxf_geometry(fh.read())
        with open(committed, encoding='utf-8', errors='replace') as fh:
            b = _dxf_geometry(fh.read())
        assert a == b, \
            'the committed plate-cut DXF no longer matches PARAMS -- re-run export_cut_dxf.py'
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


def test_committed_label_decal_matches_the_current_layout():
    """main_module_labels.png is the silkscreen decal: the Fusion build drops it onto the front
    face at exact plate coordinates (PARAMS['decal_png']). It is a generated artefact and rots
    whenever a control moves -- ink at the old pot positions.

    The PNG's own pixels cannot be the guard: they depend on which font the host resolves, so a
    byte-compare would fail on every machine but the one that last exported it, and get ignored.
    generate_labels_png.py therefore writes a sidecar .json of the label geometry it drew, which
    IS reproducible.

    Derive the expected geometry from `fp.label_items` / `fp.label_xy` -- the functions BUILD()
    silkscreens from -- and compare the sidecar against that. Deriving it from the decal
    generator instead would be self-referential: the first version of this guard did exactly
    that, compared collect_labels() against a sidecar written by collect_labels(), and so
    happily certified a decal whose every label was 21mm from the plate's real label position
    (sign flipped) and which was missing the master + booth knobs outright.

    Falsifiable: move any control, rename any label, or add/remove one, without re-running
    generate_labels_png.py, and this fails."""
    import json

    here = os.path.dirname(os.path.abspath(__file__))
    png = os.path.join(here, 'main_module_labels.png')
    side = os.path.join(here, 'main_module_labels.json')
    assert os.path.exists(png), 'the silkscreen decal is missing'
    assert os.path.exists(side), \
        'main_module_labels.json is missing -- re-run generate_labels_png.py'

    with open(side, encoding='utf-8') as fh:
        rec = json.load(fh)
    assert [rec['plate'][0], rec['plate'][1]] == [P['plate_w'], P['plate_h']], \
        'the decal was rendered for a different plate size -- re-run generate_labels_png.py'
    assert rec['ppm'] == 12.0, \
        'the decal was rendered at %s px/mm, not the 12.0 the committed one is meant to be at ' \
        '-- re-run generate_labels_png.py with the default --ppm' % rec['ppm']

    # From build()'s own label law, NOT from the decal generator.
    want = [[round(x, 4), round(y, 4), it['label']]
            for it in fp.label_items(P) if 'label' in it
            for x, y in (fp.label_xy(P, it),)]
    assert want == rec['labels'], (
        'the silkscreen decal no longer matches what build() silkscreens -- re-run '
        'generate_labels_png.py (%d labels on the plate vs %d in the decal; first difference: '
        '%r vs %r)' % (
            len(want), len(rec['labels']),
            next((a for a, b in zip(want, rec['labels']) if a != b), None),
            next((b for a, b in zip(want, rec['labels']) if a != b), None)))


def test_pcb_zones_clear_the_enclosure_folds():
    """The enclosure folds 12mm over the faceplate TOP and BOTTOM (PLACEMENT_CONSTRAINTS.md):
    behind-plate keep-out bands y<12 and y>plate_h-12. Every PCB zone must stay inside."""
    p = fp.PARAMS
    fold = p.get('fold_h', 12.0)  # single source: PARAMS['fold_h'] (no re-hardcoded 12)
    lo, hi = fold, p.get('plate_h', 176.0) - fold
    for name, x0, y0, x1, y1 in fp.pcb_zones(p):
        assert y0 >= lo - 1e-6, '%s bottom %.1f under the 12mm fold' % (name, y0)
        assert y1 <= hi + 1e-6, '%s top %.1f into the top fold (limit %.1f)' % (name, y1, hi)


def test_led_pot_delta_basis_matches_faceplate():
    """gen_daughter_pcb.py places the input/fx gain LED at a HAND-derived anchor delta
    (LED_POT_DELTA) that re-expresses the faceplate gain_led_dx/dy in the PCB anchor frame
    (+ footprint anchor offsets). That derivation is manual (on-device ecart check), so nothing
    otherwise stops the faceplate delta from drifting away from what the PCB was derived for --
    which had already happened (the source comment claimed (-13,+2.5) while PARAMS was (-8,+8)).
    This gate reads the derivation basis gen_daughter_pcb.py records (LED_POT_DELTA_DERIVED_FOR)
    and fails if it no longer matches live PARAMS, forcing a re-derivation. Text-parsed, NOT
    imported: gen_daughter_pcb imports pcbnew (KiCad-only python)."""
    import re
    here = os.path.dirname(os.path.abspath(__file__))
    gen = os.path.join(here, '..', '..', '..', 'common', 'kicad', 'tools', 'gen_daughter_pcb.py')
    with open(gen, encoding='utf-8') as f:
        src = f.read()
    m = re.search(r'LED_POT_DELTA_DERIVED_FOR\s*=\s*\(\s*(-?\d+(?:\.\d+)?)\s*,'
                  r'\s*(-?\d+(?:\.\d+)?)\s*\)', src)
    assert m, 'LED_POT_DELTA_DERIVED_FOR not found in gen_daughter_pcb.py'
    basis = (float(m.group(1)), float(m.group(2)))
    live = (P['gain_led_dx'], P['gain_led_dy'])
    assert basis == live, (
        'faceplate gain-LED delta %s != LED_POT_DELTA_DERIVED_FOR %s in gen_daughter_pcb.py: '
        'the PCB LED_POT_DELTA was derived for %s and is now STALE. Re-run the on-device ecart '
        'check (faceplate LED vs PCB LED body == 0), then update LED_POT_DELTA AND '
        'LED_POT_DELTA_DERIVED_FOR.' % (live, basis, basis))


def test_pcb_zones_within_opening_and_clearance():
    """HARD constraint (non-negotiable, PLACEMENT_CONSTRAINTS §2): every daughter PCB fits inside
    the 400x150 box opening AND keeps pcb_keepout_clear (1mm) to the enclosure keep-outs (deadzone
    L/R + folds top/bottom), AND at least that clearance between adjacent PCBs (assembly ease)."""
    p = fp.PARAMS
    kc = p.get('pcb_keepout_clear', 1.0)
    xlo, xhi = p['open_margin'] + kc, p['plate_w'] - p['open_margin'] - kc
    ylo, yhi = p['fold_h'] + kc, p['plate_h'] - p['fold_h'] - kc
    zs = fp.pcb_zones(p)
    for name, a, b, c, d in zs:
        assert a >= xlo - 1e-6 and c <= xhi + 1e-6, \
            '%s x[%.1f,%.1f] not within opening+%gmm [%.1f,%.1f]' % (name, a, c, kc, xlo, xhi)
        assert b >= ylo - 1e-6 and d <= yhi + 1e-6, \
            '%s y[%.1f,%.1f] not within folds+%gmm [%.1f,%.1f]' % (name, b, d, kc, ylo, yhi)
    for i in range(len(zs)):
        for j in range(i + 1, len(zs)):
            n1, a1, b1, c1, d1 = zs[i]
            n2, a2, b2, c2, d2 = zs[j]
            dx = max(0.0, a2 - c1, a1 - c2)
            dy = max(0.0, b2 - d1, b1 - d2)
            assert dx > 0 or dy > 0, '%s and %s PCB zones overlap' % (n1, n2)
            dist = (dx * dx + dy * dy) ** 0.5
            assert dist >= kc - 1e-6, \
                '%s and %s only %.2fmm apart (need >= %gmm for assembly)' % (n1, n2, dist, kc)


def _run():
    fns = [g for name, g in sorted(globals().items()) if name.startswith('test_')]
    for g in fns:
        g(); print('PASS', g.__name__)
    print('ALL OK ({} tests)'.format(len(fns)))


if __name__ == '__main__':
    _run()


def test_pot_hole_clears_the_m9_thread():
    """An RK09L bushing is M9x0.75 (Alps drawing No.4): a 9.0 hole is ZERO radial clearance, so
    laser tolerance or a tenth of pitch error between the pots of one PCB binds the plate."""
    assert P['pot_hole_d'] >= 9.3, 'pot hole leaves no clearance on the M9 thread'


def test_pot_lug_notches_keep_a_real_web_to_every_other_cut():
    """Each pot hole is a keyhole (pot_hole_path): the notch that lets the RK09L anti-rotation
    lug through runs 6.6 mm down from the axis. It must not eat into a neighbouring cut -- the
    web left between two cuts is what holds a 2 mm laser-cut sheet flat. Falsifiable: move a
    window, a screw or another pot under a notch and this fails."""
    import math
    cuts = fp.cut_features(P)
    hw, R, r = P['pot_lug_notch_w'] / 2.0, P['pot_lug_notch_r'], P['pot_hole_d'] / 2.0
    WEB = 1.0

    def notch_dist_circle(px, py, cx, cy, cr):
        # distance from the notch rectangle [px-hw, px+hw] x [py-R, py-r+eps] to a circle
        nx = min(max(cx, px - hw), px + hw)
        ny = min(max(cy, py - R), py - r * 0.9)
        return math.hypot(cx - nx, cy - ny) - cr

    def notch_dist_rect(px, py, wx, wy, ww, wh):
        dx = max((px - hw) - (wx + ww / 2), (wx - ww / 2) - (px + hw), 0.0)
        dy = max((py - R) - (wy + wh / 2), (wy - wh / 2) - (py - r * 0.9), 0.0)
        return math.hypot(dx, dy)

    pots = cuts['pot_holes']
    worst = (1e9, None)
    for a in pots:
        others = [(it['x'], it['y'], d / 2.0) for items, d in cuts['circles'] for it in items]
        others += [(b['x'], b['y'], r) for b in pots if b is not a]
        for cx, cy, cr in others:
            d = notch_dist_circle(a['x'], a['y'], cx, cy, cr)
            worst = min(worst, (d, (a.get('label'), a['x'], a['y'], 'circle', cx, cy)))
        for w in cuts['windows']:
            d = notch_dist_rect(a['x'], a['y'], w['x'], w['y'], w['w'], w['h'])
            worst = min(worst, (d, (a.get('label'), a['x'], a['y'], 'window', w['x'], w['y'])))
        # and the plate edge (y = 0 at the bottom)
        worst = min(worst, (a['y'] - R, (a.get('label'), a['x'], a['y'], 'plate bottom edge')))
    assert worst[0] >= WEB, f'lug notch only {worst[0]:.2f} mm from another cut: {worst[1]}'


def test_pot_keyholes_are_closed_non_crossing_contours():
    """Each pot keyhole goes to the laser shop as arc + 3 lines. The shop's two checks (see the
    plate-outline test above) apply to it too: the path must close on itself, and no keyhole may
    cross another cut. Falsifiable: break the arc angles or widen the notch past the circle."""
    import math
    cuts = fp.cut_features(P)

    def ends(s):
        if s[0] == 'line':
            return s[1], s[2]
        _k, (cx, cy), r, a0, a1 = s
        at = lambda a: (cx + r * math.cos(math.radians(a)), cy + r * math.sin(math.radians(a)))
        return at(a0), at(a1)

    for it in cuts['pot_holes']:
        segs = fp.pot_hole_path(P, it['x'], it['y'])
        for i, s in enumerate(segs):
            _a, end = ends(s)
            start, _b = ends(segs[(i + 1) % len(segs)])
            assert math.hypot(end[0] - start[0], end[1] - start[1]) < 1e-6, \
                f'keyhole at ({it["x"]:.1f},{it["y"]:.1f}) does not close after segment {i}'
    assert P['pot_lug_notch_w'] < P['pot_hole_d'], 'notch wider than the hole'
    assert P['pot_lug_notch_r'] > P['pot_hole_d'] / 2.0, 'notch ends inside the hole'


def _seg_dist(px, py, a, b):
    """Distance from point (px, py) to segment a-b."""
    ax, ay = a[0], a[1]
    dx, dy = b[0] - ax, b[1] - ay
    L = dx * dx + dy * dy
    t = 0.0 if L == 0 else max(0.0, min(1.0, ((px - ax) * dx + (py - ay) * dy) / L))
    return ((px - ax - t * dx) ** 2 + (py - ay - t * dy) ** 2) ** 0.5


def test_brand_mark_centred_under_the_controls():
    """OpenPreamp (engrave DXF, Univox Dubplex) sits centred on the plate in the band under the
    controls: readable size, >= 3 mm from the bottom edge, >= 3 mm from every knob cap, LED and
    VU window. Ink checked on the real contours, so this needs the font (skipped without it)."""
    import export_engrave_dxf as ex
    sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', '..',
                                    'common', 'render'))
    import render_faceplate as rf
    try:
        font = ex.brand_font(P)
    except SystemExit:
        print('  (brand font missing: skipped)')
        return
    marks, cap = ex.brand_contours(P, font)
    assert cap > 3.0, 'brand mark too small to read (%.2f mm)' % cap
    pts = [q for c in marks[0] for q in c]
    xs, ys = [q[0] for q in pts], [q[1] for q in pts]
    assert abs((min(xs) + max(xs)) / 2.0 - P['plate_w'] / 2.0) < 0.01, 'not centred on the plate'
    assert min(xs) > OPEN_MIN and max(xs) < OPEN_MAX and min(ys) >= 3.0
    g = rf.collect(fp, P)
    top = max(ys)
    for it in g['pots']:
        if min(xs) - 3 < it['x'] < max(xs) + 3:
            assert it['y'] - rf.cap_r(it, P) - top >= 3.0, ('knob', it.get('label'), it['x'])
    for v in g['vus']:
        w, h = rf.vu_wh(v, P)
        if min(xs) - 3 < v['x'] < max(xs) + 3:
            assert v['y'] - h / 2.0 - top >= 3.0, ('vu', v['x'], v['y'])
    for it in g['leds'] + g['toggles']:
        assert it['y'] - 6.5 - top >= 3.0 or not (min(xs) < it['x'] < max(xs)), it


def test_corner_brand_mark_stays_in_its_corner():
    """dubplex / audio, bottom-left: on the plate (clear of the rounded corner), its ink bottom on
    the OpenPreamp ink bottom, >= 3 mm under every knob cap, clear of the box screw countersink and
    the ear screw heads."""
    import export_engrave_dxf as ex
    sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', '..',
                                    'common', 'render'))
    import render_faceplate as rf
    try:
        font = ex.brand_font(P)
    except SystemExit:
        print('  (brand font missing: skipped)')
        return
    marks, _cap = ex.brand_contours(P, font)
    corner = [m for m, d in zip(marks, fp.brand_marks(P)) if d['where'] == 'corner']
    if not corner:
        return
    pts = [q for c in corner[0] for q in c]
    main = [q for c in marks[0] for q in c]
    xs, ys = [q[0] for q in pts], [q[1] for q in pts]
    assert abs(min(xs) - P['brand_corner_x']) < 1e-6 and min(xs) >= P.get('corner_r', 0.0)
    assert abs(min(ys) - min(q[1] for q in main)) < 1e-6, 'not on the OpenPreamp line'
    assert max(xs) < min(q[0] for q in main) - 10, 'runs into OpenPreamp'
    g = rf.collect(fp, P)
    for it in g['pots']:
        r = rf.cap_r(it, P)
        if it['x'] + r > min(xs) and it['x'] - r < max(xs):
            assert it['y'] - r - max(ys) >= 3.0, ('knob', it.get('label'), it['x'])
    rc = P['box_screw_csk_d'] / 2.0 + 1.0
    for h in fp.box_screw_holes(P):
        gap = min(_seg_dist(h['x'], h['y'], a, b) for c in corner[0] for a, b in zip(c, c[1:] + c[:1]))
        assert gap > rc, 'corner mark %.2f mm from the box screw' % gap
    assert max(ys) < min(P['mount_ys']) - P['mount_hole_d'] / 2.0 - 4.5, 'under the ear screw head'


def test_box_screws_four_symmetric_on_the_measured_spot():
    """The plate goes on the front of the Sintron 4U box with 4 screws, 2 per side panel. Measured
    on the original front panel, bottom-right hole: 31.5 from the right edge, 29.3 from the bottom."""
    hs = fp.box_screw_holes(P)
    assert len(hs) == 4
    assert any(abs(h['x'] - (P['plate_w'] - 31.5)) < 1e-9 and abs(h['y'] - 29.3) < 1e-9 for h in hs)
    xs, ys = sorted({h['x'] for h in hs}), sorted({h['y'] for h in hs})
    assert abs(xs[0] + xs[1] - P['plate_w']) < 1e-9 and abs(ys[0] + ys[1] - P['plate_h']) < 1e-9
    assert any(dia == P['box_screw_d'] and items == hs for items, dia in fp.cut_features(P)['circles'])


def test_box_screw_countersinks_keep_a_web_to_every_other_cut():
    """A 6.9 mm countersink on a 3 mm plate: 2 mm of metal at least to any other cut and to the
    plate edge, outside the control opening, and no PCB zone behind the screw."""
    import math
    WEB = 2.0
    cuts = fp.cut_features(P)
    rc = P['box_screw_csk_d'] / 2.0
    hs = fp.box_screw_holes(P)
    for h in hs:
        x, y = h['x'], h['y']
        assert x - rc > WEB and y - rc > WEB and P['plate_h'] - y - rc > WEB
        assert x + rc < OPEN_MIN or x - rc > OPEN_MAX, 'box screw inside the control opening'
        for items, d in cuts['circles']:
            for it in items:
                if it in hs:
                    continue
                assert math.hypot(it['x'] - x, it['y'] - y) - d / 2.0 - rc >= WEB, it
        for it in cuts['pot_holes']:
            assert math.hypot(it['x'] - x, it['y'] - y) - P['pot_lug_notch_r'] - rc >= WEB, it
        for w in cuts['windows']:
            dx = max(abs(w['x'] - x) - w['w'] / 2.0, 0.0)
            dy = max(abs(w['y'] - y) - w['h'] / 2.0, 0.0)
            assert math.hypot(dx, dy) - rc >= WEB, w
        for my in P['mount_ys']:                          # ear slot channel + its rounded end
            sl = fp.open_slot_path(P, x, my)
            lo, hi = sorted((sl['edge'], sl['tip']))
            dx = max(lo - x, x - hi, 0.0)
            dy = max(abs(my - y) - P['mount_hole_d'] / 2.0, 0.0)
            assert math.hypot(dx, dy) - rc >= WEB, ('ear slot', my)
        for name, x0, y0, x1, y1 in fp.pcb_zones(P):
            assert not (x0 - rc < x < x1 + rc and y0 - rc < y < y1 + rc), 'PCB %s behind a box screw' % name
