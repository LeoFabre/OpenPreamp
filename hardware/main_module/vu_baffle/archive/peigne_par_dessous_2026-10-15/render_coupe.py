# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Coupe verticale + horizontale d un baffle Moses -> vu_baffle_coupe.png (lancer depuis la racine du depot)."""
import sys
import numpy as np
sys.path.insert(0, 'hardware/main_module/vu_baffle')
import gen_vu_baffle as g
import cadquery as cq
import matplotlib; matplotlib.use('Agg')
import matplotlib.pyplot as plt
from matplotlib.patches import Patch
from OCP.BRepClass3d import BRepClass3d_SolidClassifier
from OCP.gp import gp_Pnt
from OCP.TopAbs import TopAbs_IN, TopAbs_ON
panel = g.load_panel(); p = panel.PARAMS
b = next(x for x in panel.vu_baffles(p) if x['kind'] == 'moses')
bodies = g.build(p, b, panel)
cx, cy, cw, ch = b['cells'][5]
rgb = {'noir': (0.13, 0.13, 0.13), 'blanc': (0.9, 0.9, 0.9), 'diffuseur': (0.94, 0.78, 0.29)}
def raster(points):
    img = np.ones((len(points), 3))
    for m in g.MATERIALS:
        for sol in bodies[m].solids().vals():
            bb = sol.BoundingBox()
            cl = BRepClass3d_SolidClassifier(sol.wrapped)
            for i, (x, y, z) in enumerate(points):
                if bb.xmin - 1e-6 <= x <= bb.xmax + 1e-6 and bb.ymin - 1e-6 <= y <= bb.ymax + 1e-6 and bb.zmin - 1e-6 <= z <= bb.zmax + 1e-6:
                    cl.Perform(gp_Pnt(x, y, z), 1e-6)
                    if cl.State() in (TopAbs_IN, TopAbs_ON): img[i] = rgb[m]
    return img
fig, axs = plt.subplots(1, 2, figsize=(15, 6.2), gridspec_kw={'width_ratios': [1, 1.6]})
# vertical section x = cx, y in [cy-6.5, cy+6.5], z in [-0.8, 13]
st = 0.04
ys = np.arange(cy - 6.5, cy + 6.5, st); zs = np.arange(-0.8, 13.0, st)
pts = [(cx, y, z) for z in zs for y in ys]
img = raster(pts).reshape(len(zs), len(ys), 3)
for i, z in enumerate(zs):
    for j, y in enumerate(ys):
        if (img[i, j] == 1).all():
            if z < 0: img[i, j] = (0.18, 0.49, 0.2)
            elif p['pcb_gap'] <= z <= p['pcb_gap'] + p['plate_t']: img[i, j] = (0.45, 0.58, 0.72)
            elif any(abs(y - cy - k) < p['led_body_h'] / 2 for k in (-4, 0, 4)) and z < p['led_body_z']: img[i, j] = (0.83, 0.18, 0.18)
axs[0].imshow(img, origin='lower', extent=(ys[0], ys[-1], zs[0], zs[-1])); axs[0].set_title('Coupe verticale dans la colonne A')
axs[0].set_xlabel('mm'); axs[0].set_ylabel('hauteur au-dessus du PCB (mm)')
axs[0].text(cy + 3.6, 10.7, 'tole %g mm' % p['plate_t'], color='w', fontsize=9); axs[0].text(cy - 6.3, -0.6, 'PCB', color='w', fontsize=9)
# horizontal section z = 4, x in [cx-9, cx+13], y in [cy-6.5, cy+6.5]
xs = np.arange(cx - 9.5, cx + 13.5, st * 1.5); ys2 = np.arange(cy - 6.5, cy + 6.5, st * 1.5)
pts = [(x, y, 4.0) for y in ys2 for x in xs]
img2 = raster(pts).reshape(len(ys2), len(xs), 3)
axs[1].imshow(img2, origin='lower', extent=(xs[0], xs[-1], ys2[0], ys2[-1])); axs[1].set_title('Coupe horizontale a 4 mm, vue de dessus (patte de vis a gauche)')
axs[1].set_xlabel('mm')
fig.legend(handles=[Patch(color=rgb['noir'], label='cadre noir'), Patch(color=rgb['blanc'], label='peigne : plaque et doublures blanches'),
                    Patch(color=rgb['diffuseur'], label='peigne : plafond translucide'), Patch(color=(0.83, 0.18, 0.18), label='LED WS2812B-2020'),
                    Patch(color=(0.45, 0.58, 0.72), label='tole')], loc='lower center', ncol=5)
plt.tight_layout(rect=(0, 0.07, 1, 1)); plt.savefig('hardware/main_module/vu_baffle/vu_baffle_coupe.png', dpi=120); print('png ok')
