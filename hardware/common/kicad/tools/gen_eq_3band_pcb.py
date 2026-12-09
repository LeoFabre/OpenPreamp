#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Create the routed three-band EQ PCB without overwriting an existing board.

Run with KiCad's Python (pcbnew). Uses the saved schematic netlist and exact
faceplate shaft positions; the same board serves 31/40/50, 63/80/125 and 250/500/1k.
"""
import argparse
import json
from pathlib import Path
import re
import shutil
import subprocess
import xml.etree.ElementTree as ET

import pcbnew as pcb
import gen_daughter_pcb as layout
from gen_moses_rgb import ROOT, parse, children, first, string
from kicad_paths import library_dir

NAME='eq_block'
SOURCE=ROOT/'hardware/main_module/pcb'/NAME


def cli():
    return shutil.which('kicad-cli') or str(Path.home()/'Applications/KiCad/KiCad.app/Contents/MacOS/kicad-cli')


def build(out=SOURCE):
    destination=out/(NAME+'.kicad_pcb')
    if destination.exists(): raise RuntimeError('PCB exists; preserve manual edits. Use --output for a fresh board.')
    out.mkdir(parents=True,exist_ok=True);(out/'review').mkdir(exist_ok=True)
    if out!=SOURCE:
        for file in [NAME+'.kicad_sch',NAME+'.kicad_pro','fp-lib-table','sym-lib-table']:
            shutil.copy2(SOURCE/file,out/file)
    subprocess.run([cli(),'sch','export','netlist','--format','kicadxml','-o',str(out/'review/netlist.xml'),str(out/(NAME+'.kicad_sch'))],check=True)
    xml=ET.parse(out/'review/netlist.xml').getroot()
    comps={c.get('ref'):c for c in xml.findall('components/comp')}
    pin_nets={(p.get('ref'),p.get('pin')):n.get('name') for n in xml.findall('nets/net') for p in n.findall('node')}
    expected={('J1','1'):'/POT_EQ_1',('J1','2'):'/POT_EQ_2',('J1','3'):'/POT_EQ_3',('J1','4'):'+3V3',('J1','5'):'GND',
              ('RV1','1'):'GND',('RV1','2'):'/POT_EQ_1',('RV1','3'):'+3V3',
              ('RV2','1'):'GND',('RV2','2'):'/POT_EQ_2',('RV2','3'):'+3V3',
              ('RV3','1'):'GND',('RV3','2'):'/POT_EQ_3',('RV3','3'):'+3V3',
              ('C1','1'):'/POT_EQ_1',('C1','2'):'GND',('RV1','MP'):'GND',
              ('C2','1'):'/POT_EQ_2',('C2','2'):'GND',('RV2','MP'):'GND',
              ('C3','1'):'/POT_EQ_3',('C3','2'):'GND',('RV3','MP'):'GND'}
    assert pin_nets==expected,'Schematic interface changed; reassess the routing'
    sch=parse((out/(NAME+'.kicad_sch')).read_text());root_id=string(first(sch,'uuid')[1])
    uuids={next(string(p[2]) for p in children(s,'property') if string(p[1])=='Reference'):string(first(s,'uuid')[1]) for s in children(sch,'symbol')}
    panel=layout.load_faceplate();params=panel.PARAMS
    zones=[z for z in panel.pcb_zones(params) if z[0] in ('EQ 31-50','EQ 63-125','EQ 250-1k')]
    local=[]
    for label,x0,y0,x1,y1 in zones:
        pots=sorted([p for p in panel.eq_row(params) if x0<=p['x']<=x1],key=lambda p:p['x'])
        local.append((x1-x0,y1-y0,[(p['x']-x0,y1-p['y']) for p in pots]))
    assert len(zones)==3
    for variant in local[1:]:
        assert all(abs(a-b)<1e-6 for a,b in zip(local[0][:2],variant[:2]))
        assert all(abs(a-b)<1e-6 for aa,bb in zip(local[0][2],variant[2]) for a,b in zip(aa,bb))
    width,height,shafts=local[0]
    # Routes below are reviewed for this exact geometry. Never silently nudge shafts
    # or stretch copper if the faceplate changes.
    assert abs(width-51)<1e-6 and abs(height-18)<1e-6 and len(shafts)==3
    assert all(abs(a-b)<1e-6 for aa,bb in zip(shafts,[(6.85,6.25),(25.5,6.25),(44.15,6.25)]) for a,b in zip(aa,bb))
    board=pcb.NewBoard(str(destination));board.SetCopperLayerCount(2)
    layout.add_edge_cuts(board,width,height)
    nets={}
    for name in sorted(set(pin_nets.values())):
        n=pcb.NETINFO_ITEM(board,name);board.Add(n);nets[name]=n
    fps={}
    for ref in ('RV1','RV2','RV3','J1','C1','C2','C3'):
        comp=comps[ref];fpname=comp.findtext('footprint');group,name=fpname.split(':')
        f=pcb.FootprintLoad(str(Path(library_dir('footprints'))/(group+'.pretty')),name)
        assert f,fpname
        board.Add(f);f.SetReference(ref);f.SetValue(comp.findtext('value'))
        f.SetFPID(pcb.LIB_ID(group,name));f.SetPath(pcb.KIID_PATH('/'+root_id+'/'+uuids[ref]))
        f.SetExcludedFromBOM(False);f.Value().SetVisible(False)
        if ref.startswith('RV'):
            xy=shafts[int(ref[-1])-1];layout.place_footprint(f,*xy,90,'F.Cu','shaft')
        elif ref.startswith('C'):
            # 100 nF radial (spec CEM) sous la broche 2 de son pot, pastilles a +/-1,25 : y 16,2 laisse
            # 1,05 mm au bord bas et 1,1 mm aux broches du pot (y 13,75).
            f.SetOrientationDegrees(0);f.SetPosition(pcb.VECTOR2I(pcb.FromMM(shafts[int(ref[-1])-1][0]),pcb.FromMM(16.2)))
        else:
            # Preserve the existing three-band connector's saved position/orientation.
            f.SetLayerAndFlip(pcb.B_Cu);f.SetOrientationDegrees(-90)
            f.SetPosition(pcb.VECTOR2I(pcb.FromMM(34.195),pcb.FromMM(7.195)))
        f.Reference().SetTextSize(pcb.VECTOR2I(pcb.FromMM(.8),pcb.FromMM(.8)))
        f.Reference().SetTextThickness(pcb.FromMM(.12))
        if ref.startswith('RV'):
            f.Reference().SetPosition(pcb.VECTOR2I(pcb.FromMM(shafts[int(ref[-1])-1][0]),pcb.FromMM(2.0)))
            f.Reference().SetTextAngle(pcb.EDA_ANGLE(0,pcb.DEGREES_T))
        for pad in f.Pads():
            key=(ref,pad.GetNumber())
            if key in pin_nets:pad.SetNet(nets[pin_nets[key]])
            if pad.GetNumber()=='MP':pad.SetLocalZoneConnection(pcb.ZONE_CONNECTION_FULL)   # patte a GND, liaison pleine
        fps[ref]=f
    def trace(name,layer,width,points):
        for a,b in zip(points,points[1:]):
            t=pcb.PCB_TRACK(board);t.SetStart(pcb.VECTOR2I(*(pcb.FromMM(v) for v in a)))
            t.SetEnd(pcb.VECTOR2I(*(pcb.FromMM(v) for v in b)));t.SetWidth(pcb.FromMM(width))
            t.SetLayer(layer);t.SetNet(nets[name]);board.Add(t)
    zone=pcb.ZONE(board);zone.SetLayer(pcb.B_Cu);zone.SetNet(nets['GND'])
    zone.SetIslandRemovalMode(pcb.ISLAND_REMOVAL_MODE_ALWAYS)
    zone.SetLocalClearance(pcb.FromMM(.25));zone.SetThermalReliefGap(pcb.FromMM(.25));zone.SetThermalReliefSpokeWidth(pcb.FromMM(.3))
    outline=zone.Outline();outline.NewOutline()
    for x,y in ((.25,.25),(width-.25,.25),(width-.25,height-.25),(.25,height-.25)):
        outline.Append(pcb.FromMM(x),pcb.FromMM(y))
    board.Add(zone)
    for layer,label,y in ((pcb.F_SilkS,'EQ 3B',1.0),(pcb.B_SilkS,'EQ 3B / PH-5',17.0)):
        t=pcb.PCB_TEXT(board);t.SetText(label);t.SetLayer(layer);t.SetMirrored(layer==pcb.B_SilkS)
        t.SetTextSize(pcb.VECTOR2I(pcb.FromMM(.8),pcb.FromMM(.8)));t.SetTextThickness(pcb.FromMM(.12))
        label_x=16.175 if layer==pcb.B_SilkS else 34.825
        t.SetPosition(pcb.VECTOR2I(pcb.FromMM(label_x),pcb.FromMM(y)));board.Add(t)
    board.BuildConnectivity();pcb.ZONE_FILLER(board).Fill(board.Zones());pcb.SaveBoard(str(destination),board)
    # Retain the project's vendored model and known seating transform.
    text=destination.read_text();text=re.sub(layout.POT_MODEL_STOCK_BLOCK_RE,layout.POT_MODEL_BLOCK,text,flags=re.S)
    if out!=SOURCE:
        text=text.replace('${KIPRJMOD}/../../../common/kicad/3dmodels',str(ROOT/'hardware/common/kicad/3dmodels'))
    destination.write_text(text)
    # Routage par l'A* generique (spec CEM : les condensateurs ont rendu les traces a la main caduques).
    import sys as _sys
    subprocess.run([_sys.executable, str(Path(__file__).with_name('route_generic.py')), str(destination), '--wide', '+3V3'], check=True)
    report={'outline_mm':[round(width,3),round(height,3)],'shaft_centres_mm':shafts,'instances':[z[0] for z in zones],
            'layers':2,'track_segments':'route_generic','nets':5,'vias':0,'connector':'JST PH 1x5 2.00mm, back side',
            'pinout':{str(i):expected[('J1',str(i))] for i in range(1,6)}}
    (out/'review/design.json').write_text(json.dumps(report,indent=2)+'\n')
    print('Wrote routed 51 x 18 mm three-band EQ PCB:',destination)


if __name__=='__main__':
    ap=argparse.ArgumentParser(description=__doc__);ap.add_argument('--output',type=Path)
    args=ap.parse_args();build(args.output.resolve() if args.output else SOURCE)
