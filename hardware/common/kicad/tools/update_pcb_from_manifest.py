#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Met un PCB existant au niveau de son components.json SANS toucher au placement.

    ~/Applications/KiCad/KiCad.app/Contents/Frameworks/Python.framework/Versions/3.9/bin/python3 \
        hardware/common/kicad/tools/update_pcb_from_manifest.py <carte> [--dry-run] [--refresh nexus] [--add]

--add : pose AUSSI les composants du manifeste absents du PCB, par spirale sans chevauchement
(place_free.Placer) pres d'une pastille de meme net deja sur la carte : un condensateur de
curseur va a 3 mm sous la broche 2 de son pot, R1 (DOUT) a 3 mm de la broche DOUT de J1,
le reste a cote de la premiere pastille partageant un de ses nets. Sert aux strips, dont le
placement (pots recales a la main, light guide) ne survit pas a une regeneration.

--refresh <lib> : remplace AUSSI les empreintes de cette bibliotheque dont le nom n'a pas
change, pour reprendre une geometrie corrigee dans la bibliotheque (les pastilles de la
XL-3210, revue du 2026-09-30). Sans lui, seule une empreinte renommee est remplacee.

C'est le « mettre a jour le PCB depuis le schema » de KiCad, pour les cartes dont le
placement a ete affine a la main apres generation (fiduciaires, light guide, condensateurs
au recto, connecteur recale) et dont les routeurs dependent de ce placement par leurs
couloirs codes en dur. Regenerer avec --pcb perdrait tout ca.

Pour chaque composant du manifeste present sur la carte :
  - si l'empreinte a change, l'ancienne est remplacee par la nouvelle, meme position, meme
    angle, meme face, meme reference et meme chemin de schema ;
  - la valeur, la fiche et les nets des pastilles sont reappliques.
Les composants absents du manifeste (fiduciaires board_only, trous) sont laisses tels quels.
Les nets qui ne servent plus sont retires ; les pistes existantes sont CONSERVEES, a
rerouter ensuite (le routeur de la carte repart de zero de toute facon).
"""
import json
import os
import sys
from pathlib import Path

import pcbnew

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from board_edit import remove
import model_overrides
from kicad_paths import library_dir

ROOT = Path(__file__).resolve().parents[4]
name = [a for a in sys.argv[1:] if not a.startswith('--')][0]
DRY = '--dry-run' in sys.argv
REFRESH = sys.argv[sys.argv.index('--refresh') + 1] if '--refresh' in sys.argv else None
ADD = '--add' in sys.argv
out = ROOT / 'hardware/main_module/pcb' / name
pmap = {p['ref']: p for p in json.loads((out / 'components.json').read_text()) if p['footprint']}
bd = pcbnew.LoadBoard(str(out / (name + '.kicad_pcb')))

nets = {}
for net in sorted({n for p in pmap.values() for n in p['nets'].values()}):
    obj = bd.FindNet('/' + net)
    if obj is None:
        obj = pcbnew.NETINFO_ITEM(bd, '/' + net); bd.Add(obj)
        print('  net ajoute', net)
    nets[net] = obj

changed = []
foots = list(bd.GetFootprints())                 # proxies vivants pendant les retraits
for f in foots:
    ref = f.GetReference()
    if ref not in pmap:
        continue
    p = pmap[ref]
    group, fpname = p['footprint'].split(':')
    if str(f.GetFPID().GetLibItemName()) != fpname or group == REFRESH:
        folder = ROOT / 'hardware/common/kicad/footprints/nexus.pretty' if group == 'nexus' \
            else Path(library_dir('footprints')) / (group + '.pretty')
        new = pcbnew.FootprintLoad(str(folder), fpname)
        assert new, p['footprint']
        model_overrides.apply(new, p['footprint'])   # STEP absents de KiCad 10 (2920, SRN8040)
        pos, angle, flipped, path = f.GetPosition(), f.GetOrientationDegrees(), f.IsFlipped(), f.GetPath()
        remove(bd, f)
        bd.Add(new)
        new.SetReference(ref)
        if flipped:
            new.SetLayerAndFlip(pcbnew.B_Cu)
        new.SetOrientationDegrees(angle)
        new.SetPosition(pos)
        new.SetPath(path)
        new.SetFPID(pcbnew.LIB_ID(group, fpname))     # FootprintLoad ne pose pas le prefixe de bibliotheque
        new.Reference().SetVisible(f.Reference().IsVisible())
        new.Value().SetVisible(False)
        changed.append('%s: %s -> %s' % (ref, f.GetFPIDAsString(), p['footprint']))
        f = new
    f.SetFPID(pcbnew.LIB_ID(group, fpname))
    f.SetValue(p['value'])
    f.SetField('Datasheet', p.get('datasheet', ''))
    f.SetExcludedFromBOM(ref.startswith(('MH', 'LG')))
    for pad in f.Pads():
        num = pad.GetNumber()
        if num in p['nets']:
            pad.SetNet(nets[p['nets'][num]])
            if num == 'MP':
                # pattes de fixation des pots a GND (spec CEM) : liaison PLEINE aux plans, un
                # frein thermique y est etrangle par les broches voisines (starved_thermal vecu)
                # et la patte se soude au gros fer de toute facon.
                pad.SetLocalZoneConnection(pcbnew.ZONE_CONNECTION_FULL)
        elif pad.GetNetname():
            pad.SetNet(None)

added = []
if ADD:
    from place_free import Placer
    have = {f.GetReference() for f in bd.GetFootprints()}
    lg = next(((pcbnew.ToMM(f.GetPosition().x), pcbnew.ToMM(f.GetPosition().y)) for f in bd.GetFootprints() if f.GetReference() == 'LG1'), None)
    placer = Placer(bd, keep_circles=[(lg[0], lg[1], 2.2)] if lg else [])
    padnet = {}
    for f in bd.GetFootprints():
        for pad in f.Pads():
            if pad.GetNetname(): padnet.setdefault(pad.GetNetname(), []).append((f.GetReference(), pad))
    for ref, p in pmap.items():
        if ref in have: continue
        group, fpname = p['footprint'].split(':')
        folder = ROOT / 'hardware/common/kicad/footprints/nexus.pretty' if group == 'nexus' else Path(library_dir('footprints')) / (group + '.pretty')
        new = pcbnew.FootprintLoad(str(folder), fpname); assert new, p['footprint']
        model_overrides.apply(new, p['footprint'])
        bd.Add(new); new.SetReference(ref); new.SetValue(p['value']); new.SetFPID(pcbnew.LIB_ID(group, fpname))
        new.SetPath(pcbnew.KIID_PATH(str(next(f.GetPath() for f in bd.GetFootprints() if f.GetReference() != ref and f.GetPath().AsString()).AsString().rsplit('/', 1)[0] + '/' + p['uuid'])))
        new.Reference().SetVisible(False); new.Value().SetVisible(False)
        for pad in new.Pads():
            if pad.GetNumber() in p['nets']: pad.SetNet(nets[p['nets'][pad.GetNumber()]])
        # cible : pastille 2 d'un pot pour un condensateur de curseur, broche DOUT de J1 pour R1
        n1 = p['nets'].get('1', ''); target = None; angle = 90
        if ref.startswith('C') and n1.startswith('POT_'):
            r, pad = next((q for q in padnet['/' + n1] if q[0].startswith('RV')), (None, None))
            if pad: target = (pcbnew.ToMM(pad.GetPosition().x), pcbnew.ToMM(pad.GetPosition().y) + 3.0)
        elif ref == 'R1':
            # pres de la sortie de la derniere LED, pas de J1 : au-dessus de J1 il ecrasait le
            # rayon thermique de la masse J1.12 (vecu sur input_strip)
            r, pad = next((q for q in padnet.get('/DOUT_LED', []) if q[0].startswith('D')), (None, None))
            if pad: target = (pcbnew.ToMM(pad.GetPosition().x) + 5.0, pcbnew.ToMM(pad.GetPosition().y) + 1.5); angle = 0
        if target is None:
            r, pad = next(q for n in p['nets'].values() for q in padnet.get('/' + n, []))
            target = (pcbnew.ToMM(pad.GetPosition().x), pcbnew.ToMM(pad.GetPosition().y) + 3.0)
        xy = placer.place(new, target, angle)
        added.append('%s @ (%.2f, %.2f)' % (ref, xy[0], xy[1]))
    print('   %d composants ajoutes : %s' % (len(added), ', '.join(added)))

used = {pad.GetNetname() for f in bd.GetFootprints() for pad in f.Pads()} | \
       {t.GetNetname() for t in bd.GetTracks()} | {z.GetNetname() for z in bd.Zones()}
dropped = []
for net in list(bd.GetNetInfo().NetsByName().values()):
    if net.GetNetname() and net.GetNetname() not in used:
        dropped.append(net.GetNetname())
print('%s : %d empreintes remplacees, %d nets sans usage (laisses a KiCad)' % (name, len(changed), len(dropped)))
for c in changed:
    print('  ', c)
if dropped:
    print('   sans usage :', ', '.join(sorted(dropped)))
if not DRY:
    pcbnew.ZONE_FILLER(bd).Fill(bd.Zones())
    bd.Save(str(out / (name + '.kicad_pcb')))
    print('   ecrit')
