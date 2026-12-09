# SPDX-License-Identifier: PolyForm-Shield-1.0.0
# -*- coding: utf-8 -*-
"""
nexus-preamp — Mockup component builder (Autodesk Fusion 360 script).

Builds all instanced mockup components (caps, toggles, LEDs, baffles) into a
standalone "NexusMockups" document. Run this ONCE, then leave the document open
while running the main faceplate script — it will import the definitions instead
of rebuilding them every time, saving most of the build time.

Re-run this script only when you change mockup dimensions (cap_h, baffle_lug,
led_body_z, etc.) in main_module_faceplate.PARAMS.

HOW TO USE
----------
1. Fusion 360 -> Scripts and Add-Ins (Shift+S).
2. "+" -> add this file's folder -> select "build_mockups" -> Run.
3. A new document opens with all the mockup components. Save it (Ctrl+S) as
   "NexusMockups" so it stays in your project.
4. Leave it open, then run main_module_faceplate.py — it will detect the open
   mockups document and import from it.
"""

import os
import sys
import traceback

try:
    import adsk.core
    import adsk.fusion
except ImportError:
    adsk = None

# Mockup dimensions/appearances still live in the main module's PARAMS. This script sits in
# hardware/common/, so walk up to hardware/ and reach into the module that owns them.
# (Extract PARAMS into a shared module here once a second faceplate needs these mockups.)
_here = os.path.dirname(os.path.abspath(__file__))
_hardware = os.path.dirname(os.path.dirname(_here))
_gen = os.path.join(_hardware, 'main_module', 'faceplate', 'main_module_faceplate')
if not os.path.isdir(_gen):
    raise RuntimeError('faceplate generator folder not found: %s' % _gen)
if _gen not in sys.path:
    sys.path.insert(0, _gen)

import main_module_faceplate as fp

MOCKUPS_DOC_NAME = 'NexusMockups'


def build_all_mockups():
    app = adsk.core.Application.get()
    app.documents.add(adsk.core.DocumentTypes.FusionDesignDocumentType)
    design = adsk.fusion.Design.cast(app.activeProduct)
    design.designType = adsk.fusion.DesignTypes.DirectDesignType
    root = design.rootComponent

    p = fp.PARAMS
    metal_ap = fp.ensure_appearance(design, fp.APPEARANCES['metal'])

    built = []

    # Cap_Small
    _, sc = fp.build_cap_component(
        root, 'Cap_Small', p['cap_small_d'], p,
        fp.ensure_appearance(design, fp.APPEARANCES['small']), metal_ap)
    built.append('Cap_Small')

    # Cap_Medium
    _, mc = fp.build_cap_component(
        root, 'Cap_Medium', p['cap_medium_d'], p,
        fp.ensure_appearance(design, fp.APPEARANCES['medium']), metal_ap)
    built.append('Cap_Medium')

    # Toggle
    _, tc = fp.build_toggle_component(root, 'Toggle', p)
    fp.apply_appearance(design, tc, fp.APPEARANCES['toggle'])
    built.append('Toggle')

    # Gain_LED
    _, lc = fp.build_led_component(root, 'Gain_LED', p)
    fp.apply_appearance(design, lc, fp.APPEARANCES['led'])
    built.append('Gain_LED')

    # VU_Lens (fallback when vu_assembly is off)
    _, vc = fp.build_vu_lens_component(root, 'VU_Lens', p)
    fp.apply_appearance(design, vc, fp.APPEARANCES['vu'])
    built.append('VU_Lens')

    # VU LEDs (one per colour)
    color_ap = {
        'amber': fp.APPEARANCES['vu'],
        'red': fp.APPEARANCES['vu_red'],
        'green': fp.APPEARANCES['vu_green'],
    }
    for color in ('amber', 'red', 'green'):
        name = 'VU_LED_' + color.capitalize()
        _, ulc = fp.build_vu_led_component(root, name, p)
        fp.apply_appearance(design, ulc, color_ap[color])
        built.append(name)

    # VU_Baffle (Moses per-band)
    _, bc = fp.build_baffle_component(root, 'VU_Baffle', p)
    fp.apply_appearance(design, bc, fp.APPEARANCES['baffle'])
    built.append('VU_Baffle')

    # Master VU LEDs (one per colour)
    for color in ('amber', 'red', 'green'):
        name = 'Master_VU_LED_' + color.capitalize()
        _, mlc = fp.build_master_vu_led_component(root, name, p)
        fp.apply_appearance(design, mlc, color_ap[color])
        built.append(name)

    # Master_VU_Baffle (sgn=-1, both sides use same definition)
    _, mbc = fp.build_master_vu_baffle_component(root, 'Master_VU_Baffle', p, sgn=-1)
    fp.apply_appearance(design, mbc, fp.APPEARANCES['baffle'])
    built.append('Master_VU_Baffle')

    return built


def run(context):
    ui = None
    try:
        app = adsk.core.Application.get()
        ui = app.userInterface
        import time as _time
        t0 = _time.perf_counter()
        built = build_all_mockups()
        elapsed = _time.perf_counter() - t0
        em, es = divmod(int(elapsed), 60)
        ui.messageBox(
            'NexusMockups built in {:02d}:{:02d} — {} components.\n\n'
            'Save this document as "{}", then leave it open while running the '
            'faceplate script.\n\nComponents: {}'.format(
                em, es, len(built), MOCKUPS_DOC_NAME, ', '.join(built)))
    except Exception:
        if ui:
            ui.messageBox('Failed:\n{}'.format(traceback.format_exc()))
