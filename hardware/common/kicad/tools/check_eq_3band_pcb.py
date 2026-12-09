#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Check the saved three-band EQ PCB against netlist, facade and motherboard pads."""
import hashlib
import importlib.util
import json
import math
from pathlib import Path
import xml.etree.ElementTree as ET
from gen_moses_rgb import ROOT, parse, children, first, string

OUT=ROOT/'hardware/main_module/pcb/eq_block'
NAME='eq_block'


def footprints(tree):
    return {next(string(p[2]) for p in children(f,'property') if string(p[1])=='Reference'):f for f in children(tree,'footprint')}


def pad_nets(fps):
    return {(ref,string(p[1])):string(first(p,'net')[-1]) for ref,f in fps.items() for p in children(f,'pad') if children(p,'net')}


def check():
    tree=parse((OUT/(NAME+'.kicad_pcb')).read_text());fps=footprints(tree);nets=pad_nets(fps)
    xml=ET.parse(OUT/'review/netlist.xml').getroot()
    exported={(p.get('ref'),p.get('pin')):n.get('name') for n in xml.findall('nets/net') for p in n.findall('node')}
    assert set(fps)=={'J1','RV1','RV2','RV3','C1','C2','C3'} and nets==exported
    # Spec CEM 2026-09-30 : 100 nF radial par curseur, pattes MP des pots a GND.
    for k in range(1,4):
        w=nets[(f'RV{k}','2')]
        assert w==f'/POT_EQ_{k}' and nets[(f'C{k}','1')]==w and nets[(f'C{k}','2')]=='GND', ('cap', k)
        assert nets[(f'RV{k}','MP')]=='GND', ('MP', k)
        assert {r for (r,p),n in nets.items() if n==w}=={'J1',f'RV{k}',f'C{k}'}, ('curseur', k)
    expected={'1':'/POT_EQ_1','2':'/POT_EQ_2','3':'/POT_EQ_3','4':'+3V3','5':'GND'}
    assert {p:n for (r,p),n in nets.items() if r=='J1'}==expected
    mother=parse((ROOT/'hardware/main_module/pcb/ctrl_motherboard_smd_reordered/ctrl_motherboard_smd_reordered.kicad_pcb').read_text())
    mn=pad_nets(footprints(mother))
    for ref,offset in (('J26',0),('J27',3),('J28',6)):
        assert all(mn[(ref,p)]==(f'POT_EQ_{int(p)+offset}' if p in ('1','2','3') else n) for p,n in expected.items())
    assert string(first(fps['J1'],'layer')[1])=='B.Cu'
    assert all(abs(a-b)<1e-6 for a,b in zip(map(float,first(fps['J1'],'at')[1:]),(34.195,7.195,-90)))
    assert string(fps['J1'][1])=='Connector_JST:JST_PH_B5B-PH-K_1x05_P2.00mm_Vertical'
    spec=importlib.util.spec_from_file_location('eq_panel',ROOT/'hardware/main_module/faceplate/main_module_faceplate/main_module_faceplate.py')
    panel=importlib.util.module_from_spec(spec);spec.loader.exec_module(panel)
    positions={}
    for ref in ('RV1','RV2','RV3'):
        f=fps[ref];a=first(f,'at');x,y=map(float,a[1:3]);angle=math.radians(float(a[3]))
        circle=next(c for c in children(f,'fp_circle') if string(first(c,'layer')[1])=='F.Fab')
        cx,cy=map(float,first(circle,'center')[1:3])
        positions[ref]=(x+cx*math.cos(angle)+cy*math.sin(angle),y-cx*math.sin(angle)+cy*math.cos(angle))
    points=[tuple(map(float,first(g,key)[1:3])) for g in children(tree,'gr_line') if string(first(g,'layer')[1])=='Edge.Cuts' for key in ('start','end')]
    dimensions=[max(p[i] for p in points)-min(p[i] for p in points) for i in range(2)]
    for name,x0,y0,x1,y1 in panel.pcb_zones(panel.PARAMS):
        if name not in ('EQ 31-50','EQ 63-125','EQ 250-1k'): continue
        pots=sorted([p for p in panel.eq_row(panel.PARAMS) if x0<=p['x']<=x1],key=lambda p:p['x'])
        assert len(pots)==3
        assert math.dist(dimensions,(x1-x0,y1-y0))<1e-6
        # pcbnew quantizes millimetres to integer nanometres; allow 10nm here.
        for ref,p in zip(('RV1','RV2','RV3'),pots):assert math.dist(positions[ref],(p['x']-x0,y1-p['y']))<1e-5
    erc=json.loads((OUT/'review/erc.json').read_text());drc=json.loads((OUT/'review/drc.json').read_text())
    assert not [v for s in erc['sheets'] for v in s['violations']]
    assert not any(drc[k] for k in ('violations','unconnected_items','schematic_parity'))
    report={'result':'PASS','footprints':4,'connected_pads':len(nets),'nets':len(set(nets.values())),
            'outline_mm':dimensions,'shaft_centres_mm':positions,'all_three_panel_positions_match':True,
            'motherboard_connectors':['J26','J27','J28'],'original_schematic_connectivity_preserved':True,
            'track_segments':len(children(tree,'segment')),'vias':len(children(tree,'via')),
            'erc_violations':0,'drc_violations':0,'unconnected_items':0,'schematic_parity':0,
            'sha256':{p.name:hashlib.sha256(p.read_bytes()).hexdigest() for p in (OUT/(NAME+'.kicad_pcb'),OUT/(NAME+'.kicad_sch'))}}
    (OUT/'review/structure.json').write_text(json.dumps(report,indent=2)+'\n');print(json.dumps(report,indent=2))


if __name__=='__main__':check()
