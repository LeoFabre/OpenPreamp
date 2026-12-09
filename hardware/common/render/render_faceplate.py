#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Render a module faceplate to 2D PNGs from the Fusion generator's layout functions.

Runs on the HOST (matplotlib), never inside Fusion. The Fusion generator guards its `adsk`
imports behind a try/except, so its layout functions are importable plain Python: they take
PARAMS and return lists of {x, y, ...} in millimetres. Reading them here means the PNG is
generated from the *same* source of truth as the plate — it cannot drift from the CAD.

    python hardware/common/render/render_faceplate.py                   # both views, main_module
    python hardware/common/render/render_faceplate.py --view layout
    python hardware/common/render/render_faceplate.py --view layout --zones   # + connector-fit overlay
    python hardware/common/render/render_faceplate.py --module main_module --labels
    python hardware/common/render/render_faceplate.py --out /tmp/shots

Views:
  layout — engineering: PCB zones, fold lips, component markers, baffle screw crosses.
  beauty — presentation: dark plate, filled knobs/toggles, glowing VU LEDs.

--zones augments the layout view with the connector-fit engineering overlay (back-side
component keep-outs + the single solved ribbon connector per board at its fitted angle),
drawn from connector_fit_search.py — the SAME obstacle/solve model gen_daughter_pcb.py uses
to place the real footprints, so the picture and the PCB gate share one source. Written as
faceplate_zones.png. Only modules that ship a connector-fit model (main_module) get it.

Adding a module: no change here. The collector probes the generator for layout functions by
name (see SOURCES) and skips the ones a module doesn't have.
"""
import argparse
import math
import os
import sys

import matplotlib
matplotlib.use('Agg')
import matplotlib.pyplot as plt  # noqa: E402  (backend set above)
from matplotlib.patches import Circle, FancyBboxPatch, Polygon, Rectangle  # noqa: E402

HERE = os.path.dirname(os.path.abspath(__file__))          # hardware/common/render
HARDWARE = os.path.dirname(os.path.dirname(HERE))          # hardware/

# Layout function -> which bucket(s) its return value feeds. A single-name spec means the
# function returns one flat list; a multi-name spec means it returns a tuple of lists, in order.
SOURCES = [
    ('left_block',               ('pots',)),
    ('eq_row',                   ('pots',)),
    ('moses_bands',              ('pots', 'toggles', 'vus')),
    ('master_bridge',            ('pots', 'vus')),
    ('booth',                    ('pots', 'leds')),
    ('gain_leds',                ('leds',)),
    ('moses_baffle_screw_holes', ('screws',)),
    ('master_vu_screw_holes',    ('screws',)),
]

LED_COL = {'red': '#e53935', 'amber': '#ffb300', 'green': '#43a047'}


def load_generator(module):
    """Import <module>_faceplate from hardware/<module>/faceplate/<module>_faceplate/."""
    name = '%s_faceplate' % module
    gen_dir = os.path.join(HARDWARE, module, 'faceplate', name)
    if not os.path.isdir(gen_dir):
        raise SystemExit('no faceplate generator for module %r (looked in %s)' % (module, gen_dir))
    sys.path.insert(0, gen_dir)
    fp = __import__(name)
    if getattr(fp, 'adsk', 'missing') is not None:
        raise SystemExit('%s imported the Fusion API — run this on the host, not in Fusion' % name)
    return fp


def load_fit_tool():
    """The shared obstacle/connector model (connector_fit_search.py) — the SAME model
    gen_daughter_pcb.py places the real footprints from. Loaded lazily (only for --zones).
    Returns None if it isn't present."""
    import importlib.util
    path = os.path.join(HARDWARE, 'common', 'kicad', 'tools', 'connector_fit_search.py')
    if not os.path.isfile(path):
        return None
    spec = importlib.util.spec_from_file_location('connector_fit_search', path)
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


def overlay_zones(ax, fp, p):
    """Layout-view engineering overlay: back-side component keep-outs and the single solved
    ribbon connector per board at its fitted angle, from connector_fit_search.py (the model
    gen_daughter_pcb.py places footprints from — one source for picture and PCB gate). No-op
    (with a warning) if the module ships no connector-fit model or the model can't read it."""
    tool = load_fit_tool()
    if tool is None or not hasattr(tool, 'solve'):
        print('  --zones: no connector-fit model available; overlay skipped')
        return
    try:
        obstacles = tool.build_obstacles(fp, p)
        solved = tool.solve(fp, p)
    except Exception as e:  # a module without the PARAMS this model reads
        print('  --zones: connector-fit model not applicable to this module (%s); skipped' % e)
        return
    clr = getattr(tool, 'CLR', 0.5)
    for x0, y0, x1, y1 in obstacles:  # un-inflate CLR back to the true pad field
        ax.add_patch(Rectangle((x0 + clr, y0 + clr), x1 - x0 - 2 * clr, y1 - y0 - 2 * clr,
                               facecolor='#e64646', alpha=0.28, edgecolor='#e66e6e',
                               linewidth=0.5, zorder=5))
    for name, r in solved.items():  # the single solved connector, at its fitted pose
        if not r:
            continue
        deg, cx, cy, w, h = r
        pts = tool.rect_corners(cx, cy, w, h, math.radians(deg))
        ax.add_patch(Polygon(pts, closed=True, facecolor='#ff9628', alpha=0.62,
                             edgecolor='#ffbe50', linewidth=0.8, zorder=6))


def collect(fp, p):
    """Bucket every layout item the generator exposes: pots, toggles, leds, vus, screws."""
    out = {'pots': [], 'toggles': [], 'leds': [], 'vus': [], 'screws': []}
    for fn_name, buckets in SOURCES:
        fn = getattr(fp, fn_name, None)
        if fn is None:
            continue
        res = fn(p)
        if len(buckets) == 1:
            out[buckets[0]] += res
        else:
            for bucket, items in zip(buckets, res):
                out[bucket] += items
    return out


def control_labels(fp, p):
    """Silkscreen labels at their engraved positions (mirrors the generator's build_labels)."""
    items = []
    for fn_name in ('left_block', 'eq_row', 'block_headers'):
        fn = getattr(fp, fn_name, None)
        if fn:
            items += fn(p)
    if getattr(fp, 'moses_bands', None):
        mp, mt, _ = fp.moses_bands(p)
        items += mp + mt
    out = []
    for it in items:
        if 'label' not in it:
            continue
        y = it['y'] if it.get('kind') == 'header' \
            else it['y'] - (p['cap_medium_d'] / 2.0 + p['label_h'])
        out.append((it['x'], y, it['label']))
    return out


def vu_wh(v, p):
    return v.get('w', p['vu_led_w']), v.get('h', p['vu_led_h'])


def cap_r(it, p):
    """Radius of the knob as BUILT: the knob_*_d params when the module has them (the real knobs),
    else the layout reference cap_*_d. Labels and PCB zones keep reading cap_*_d (see PARAMS)."""
    c = it.get('cap')
    if it.get('label') == 'master' and 'knob_master_d' in p:
        return p['knob_master_d'] / 2.0
    if c == 'medium':
        d = p.get('knob_medium_d', p['cap_medium_d'])
    elif c == 'eq':
        d = p.get('knob_eq_d', p['eq_cap_d'])
    else:
        d = p.get('knob_small_d', p['cap_small_d'])
    return it.get('cap_d', d) / 2.0 if 'knob_master_d' not in p else d / 2.0


def new_fig(p):
    fig, ax = plt.subplots(figsize=(19, 7.2))
    ax.set_aspect('equal')
    ax.axis('off')
    return fig, ax


def render_layout(fp, p, geo, labels, path, zones=False):
    W, H = p['plate_w'], p['plate_h']
    fold = p.get('fold_h', 12.0)          # top/bottom enclosure fold  (PARAMS['fold_h'])
    side = p.get('open_margin', 40.0)     # left/right ear+frame keep-out (PARAMS['open_margin'])
    fig, ax = new_fig(p)
    ax.add_patch(Rectangle((0, 0), W, H, facecolor='#f4f1ea', edgecolor='#333', lw=1.5, zorder=0))
    # Enclosure keep-outs (no visible control / hole here): top+bottom folds, left+right ear+frame.
    ko = dict(facecolor='#ff3c3c', alpha=0.15, edgecolor='#c0392b', lw=0.5, hatch='//', zorder=5)
    ax.add_patch(Rectangle((0, 0), W, fold, **ko))             # bottom fold
    ax.add_patch(Rectangle((0, H - fold), W, fold, **ko))      # top fold
    ax.add_patch(Rectangle((0, 0), side, H, **ko))             # left deadzone
    ax.add_patch(Rectangle((W - side, 0), side, H, **ko))      # right deadzone
    tko = dict(ha='center', va='center', fontsize=6, color='#c0392b', zorder=6)
    ax.text(W / 2, H - fold / 2, 'REPLI %gmm — KEEP-OUT' % fold, **tko)
    ax.text(W / 2, fold / 2, 'REPLI %gmm — KEEP-OUT' % fold, **tko)
    ax.text(side / 2, H / 2, 'DEADZONE %gmm' % side, rotation=90,
            **{k: v for k, v in tko.items() if k != 'ha'}, ha='center')
    ax.text(W - side / 2, H / 2, 'DEADZONE %gmm' % side, rotation=90,
            **{k: v for k, v in tko.items() if k != 'ha'}, ha='center')

    if getattr(fp, 'pcb_zones', None):
        for name, x0, y0, x1, y1 in fp.pcb_zones(p):
            ax.add_patch(Rectangle((x0, y0), x1 - x0, y1 - y0, facecolor='#4c8bf5',
                                   edgecolor='#1a4fa0', lw=1.2, alpha=0.16, zorder=1))
            ax.text((x0 + x1) / 2, y1 + 1.2, name, ha='center', va='bottom', fontsize=6.2,
                    color='#1a4fa0', zorder=5, clip_on=True)

    for it in geo['pots']:
        ax.add_patch(Circle((it['x'], it['y']), cap_r(it, p), fill=False,
                            edgecolor='#b8860b', lw=1.1, zorder=3))
    for it in geo['toggles']:
        ax.add_patch(Circle((it['x'], it['y']), p['toggle_hole_d'] / 2.0, fill=False,
                            edgecolor='#8e24aa', lw=1.1, zorder=3))
    for it in geo['leds']:
        ax.add_patch(Circle((it['x'], it['y']), p['gain_led_d'] / 2.0, facecolor='#e53935',
                            edgecolor='none', zorder=3))
    for v in geo['vus']:
        w, h = vu_wh(v, p)
        ax.add_patch(Rectangle((v['x'] - w / 2, v['y'] - h / 2), w, h,
                               facecolor=LED_COL[v['color']], edgecolor='none',
                               alpha=0.85, zorder=3))
    for s in geo['screws']:
        x, y = s['x'], s['y']
        ax.plot([x - 1.5, x + 1.5], [y, y], color='#444', lw=0.8, zorder=4)
        ax.plot([x, x], [y - 1.5, y + 1.5], color='#444', lw=0.8, zorder=4)

    if zones:
        overlay_zones(ax, fp, p)

    if labels:
        for x, y, text in labels:
            ax.text(x, y, text, ha='center', va='center', fontsize=4.2, color='#555', zorder=6)

    ax.set_xlim(-8, W + 8)
    ax.set_ylim(-8, H + 14)
    ax.set_title('%s — PCB zones + markers  (%d x %d mm)' % (p.get('title', 'Faceplate'), W, H),
                 fontsize=11, color='#222')
    fig.tight_layout()
    fig.savefig(path, dpi=150, facecolor='white', bbox_inches='tight')
    plt.close(fig)


def knob(ax, x, y, r, gold):
    base = '#c9a227' if gold else '#2b2b2b'
    ring = '#e8cf6b' if gold else '#4a4a4a'
    ax.add_patch(Circle((x, y), r, facecolor=base, edgecolor=ring, lw=1.4, zorder=3))
    ax.add_patch(Circle((x, y), r * 0.62, facecolor='none', edgecolor=ring, lw=0.7,
                        alpha=0.6, zorder=3.1))
    ax.plot([x, x], [y + r * 0.30, y + r * 0.86], color='#1a1a1a' if gold else '#d8d8d8',
            lw=1.6, zorder=3.2, solid_capstyle='round')


def render_beauty(fp, p, geo, labels, path):
    W, H = p['plate_w'], p['plate_h']
    fig, ax = new_fig(p)
    fig.patch.set_facecolor('#0e0e10')
    ax.add_patch(FancyBboxPatch((2, 2), W - 4, H - 4,
                                boxstyle='round,pad=0,rounding_size=4',
                                facecolor='#1b1b1e', edgecolor='#3a3a3e', lw=2, zorder=0))
    ax.add_patch(Rectangle((0, 0), W, H, facecolor='none', edgecolor='#2a2a2d', lw=1, zorder=0))

    # VU LEDs: a soft halo behind each lens sells the "lit" look at PNG scale.
    for v in geo['vus']:
        w, h = vu_wh(v, p)
        c = LED_COL[v['color']]
        ax.add_patch(Rectangle((v['x'] - w / 2 - 0.8, v['y'] - h / 2 - 0.8), w + 1.6, h + 1.6,
                               facecolor=c, edgecolor='none', alpha=0.18, zorder=2))
        ax.add_patch(FancyBboxPatch((v['x'] - w / 2, v['y'] - h / 2), w, h,
                                    boxstyle='round,pad=0,rounding_size=0.6', facecolor=c,
                                    edgecolor='none', alpha=0.98, zorder=2.2))

    for it in geo['leds']:
        r = p['gain_led_d'] / 2.0
        ax.add_patch(Circle((it['x'], it['y']), r + 0.8, facecolor='#ff5252', alpha=0.20, zorder=2))
        ax.add_patch(Circle((it['x'], it['y']), r, facecolor='#ff6b6b', edgecolor='#ffd0d0',
                            lw=0.4, zorder=2.3))

    for it in geo['toggles']:
        r = p['toggle_hole_d'] / 2.0
        ax.add_patch(Circle((it['x'], it['y']), r, facecolor='#3a3a3e', edgecolor='#6a6a70',
                            lw=1.2, zorder=3))
        ax.add_patch(Circle((it['x'], it['y']), r * 0.5, facecolor='#111', edgecolor='none',
                            zorder=3.1))
        ax.plot([it['x'], it['x']], [it['y'], it['y'] + r * 1.5], color='#cfcfcf', lw=2.6,
                zorder=3.2, solid_capstyle='round')
        ax.add_patch(Circle((it['x'], it['y'] + r * 1.5), 1.3, facecolor='#e8e8e8',
                            edgecolor='#999', lw=0.4, zorder=3.3))

    for it in geo['pots']:
        knob(ax, it['x'], it['y'], cap_r(it, p), gold=(it.get('cap') == 'medium'))

    if labels:
        for x, y, text in labels:
            ax.text(x, y, text, ha='center', va='center', fontsize=4.2, color='#e6e6e6', zorder=6)

    ax.set_xlim(-6, W + 6)
    ax.set_ylim(-6, H + 6)
    fig.savefig(path, dpi=160, facecolor=fig.get_facecolor(), bbox_inches='tight')
    plt.close(fig)


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--module', default='main_module', help='hardware/<module>/ (default main_module)')
    ap.add_argument('--view', default='both', choices=('layout', 'beauty', 'both'))
    ap.add_argument('--labels', action='store_true', help='draw the silkscreen labels')
    ap.add_argument('--zones', action='store_true',
                    help='layout view: add the connector-fit overlay (implies --view layout), '
                         'written as faceplate_zones.png')
    ap.add_argument('--out', help='output dir (default: the module generator\'s renders/)')
    args = ap.parse_args()

    fp = load_generator(args.module)
    p = fp.PARAMS
    geo = collect(fp, p)
    labels = control_labels(fp, p) if args.labels else []

    out_dir = args.out or os.path.join(HARDWARE, args.module, 'faceplate',
                                       '%s_faceplate' % args.module, 'renders')
    if not os.path.isdir(out_dir):
        os.makedirs(out_dir)

    counts = {k: len(v) for k, v in geo.items()}
    print('%s: %s' % (args.module, ', '.join('%s=%d' % kv for kv in sorted(counts.items()))))

    views = ('layout',) if args.zones else \
        (('layout', 'beauty') if args.view == 'both' else (args.view,))
    for view in views:
        fname = 'faceplate_zones.png' if (view == 'layout' and args.zones) \
            else 'faceplate_%s.png' % view
        path = os.path.join(out_dir, fname)
        if view == 'layout':
            render_layout(fp, p, geo, labels, path, zones=args.zones)
        else:
            render_beauty(fp, p, geo, labels, path)
        print('wrote', path)


if __name__ == '__main__':
    main()
