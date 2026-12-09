#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Generate the silkscreen-label PNG for the main-module faceplate decal.

Renders white text on a transparent background, at the exact plate coordinates, so the
PNG can be dropped onto the faceplate front face as a single Fusion *decal* (the
physically-correct, zero-thickness representation of silkscreen ink).

Run on the HOST (needs Pillow), NOT inside Fusion:
    python generate_labels_png.py [out.png] [--ppm 12]

The label list + positions are pulled from main_module_faceplate.PARAMS and its pure
layout functions, so the PNG always matches whatever the faceplate script will build.
"""
import argparse
import json
import os
import sys

from PIL import Image, ImageDraw, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import main_module_faceplate as fp  # noqa: E402  (path set above)


def collect_labels(p):
    """The labels the plate carries, and where. Both the item set and the text position come
    from main_module_faceplate (`label_items` / `label_xy`) -- the SAME functions build()
    silkscreens from, so the decal cannot say something the plate doesn't.

    This used to re-derive both by hand and got both wrong: it listed the blocks itself and
    forgot the master + booth knobs, and it placed the text BELOW the cap while build() places
    it above. Do not reintroduce a second copy of either law here."""
    return [(x, y, it['label'])
            for it in fp.label_items(p) if 'label' in it
            for x, y in (fp.label_xy(p, it),)]


def load_font(size_px):
    """The label face (PARAMS['label_font'], versioned in hardware/common/fonts/), or STOP.
    Pillow's load_default() fallback is a ~10 px bitmap font: a decal rendered with it carries
    0.8 mm text instead of label_h (3 mm), and that is exactly what shipped once, generated on a
    Mac where a system font name did not resolve -- hence the font now lives in the repo."""
    path = os.path.join(HERE, '..', '..', '..', 'common', 'fonts', fp.PARAMS['label_font'])
    try:
        return ImageFont.truetype(path, size_px)
    except Exception:
        sys.exit('%s not found: refusing to render the decal with another face' % path)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('out', nargs='?', default=os.path.join(HERE, 'main_module_labels.png'))
    ap.add_argument('--ppm', type=float, default=12.0, help='pixels per mm (resolution)')
    args = ap.parse_args()

    p = fp.PARAMS
    W, H = p['plate_w'], p['plate_h']
    ppm = args.ppm
    px, py = int(round(W * ppm)), int(round(H * ppm))

    img = Image.new('RGBA', (px, py), (0, 0, 0, 0))
    draw = ImageDraw.Draw(img)
    # label_h is the CAP height (Fusion's sketch-text height), not the em: em = cap / cap ratio.
    probe = load_font(1000)
    cap = 1000.0 / (probe.getbbox('H', anchor='ls')[3] - probe.getbbox('H', anchor='ls')[1])
    font = load_font(int(round(p['label_h'] * cap * ppm)))

    labels = collect_labels(p)
    for x_mm, y_mm, text in labels:
        ix = x_mm * ppm
        iy = (H - y_mm) * ppm  # flip: plate +Y is up, image +Y is down
        # As Fusion lays it: centred on the advance width, cap band centred on the anchor, so
        # the baseline sits label_h/2 below it and a whole row shares one baseline.
        draw.text((ix, iy + p['label_h'] * ppm / 2.0), text, font=font, anchor='ms',
                  fill=(255, 255, 255, 255))

    dpi = int(round(ppm * 25.4))
    img.save(args.out, dpi=(dpi, dpi))

    # Sidecar: the label geometry the PNG was rendered from. The PNG itself cannot be
    # checked for staleness -- its pixels depend on which font the host has, so a
    # byte-compare guard would fire on any machine but this one and get ignored. The
    # sidecar is pure floats + strings, so it IS comparable, and it rots exactly when the
    # PNG does: test_layout re-derives it from PARAMS and fails if they disagree.
    side = os.path.splitext(args.out)[0] + '.json'
    with open(side, 'w', encoding='utf-8') as fh:
        json.dump({'ppm': ppm,
                   'plate': [W, H],
                   'labels': [[round(x, 4), round(y, 4), t] for x, y, t in labels]},
                  fh, indent=1, sort_keys=True)
        fh.write('\n')

    print('wrote {} + {} ({}x{} px, {} labels, {:.1f} px/mm, {} dpi)'.format(
        args.out, os.path.basename(side), px, py, len(labels), ppm, dpi))


if __name__ == '__main__':
    main()
