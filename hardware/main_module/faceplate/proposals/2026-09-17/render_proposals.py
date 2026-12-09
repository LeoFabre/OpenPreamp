# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Concept studies only; no changes to manufacturing geometry. All coordinates in mm."""
from pathlib import Path
import sys
import copy
import math
import matplotlib
matplotlib.use('Agg')
import matplotlib.pyplot as plt
from matplotlib.patches import Circle, Rectangle

OUT = Path(__file__).resolve().parent
sys.path.insert(0, str(OUT.parents[3] / 'common' / 'render'))
import render_faceplate as source
fp = source.load_generator('main_module')
original = source.collect(fp, fp.PARAMS)
NAMES = ['SUB BASS', 'BASS', 'MEDIUMS', 'HIGHS']
ACCENT = '#e7c783'

def make(which):
    d = copy.deepcopy(original)
    if which != 'A':
        d['pots'] = d['pots'][:43] + d['pots'][-2:]
        d['toggles'] = []
        d['vus'] = d['vus'][144:]
        for b in range(4):
            x = 204 + b*60
            ys = (122, 94) if which == 'B' else (123, 99)
            for label, dx, y in [('threshold',8,ys[0]),('ratio',28,ys[0]),
                                 ('attack',8,ys[1]),('release',28,ys[1])]:
                d['pots'].append(dict(x=x+dx,y=y,cap='small',label=label))
            d['pots'].append(dict(x=x+15,y=53 if which=='B' else 48,cap='medium',label='level'))
            d['toggles'].append(dict(x=x+44,y=53 if which=='B' else 48,label=NAMES[b]))
            for bar in range(2):
                for i in range(18):
                    d['vus'].append(dict(x=x+44+bar*7 if which=='B' else x+7+i*2.4,
                        y=70+i*4 if which=='B' else 77-bar*7,
                        idx=i,col='a' if bar==0 else 'b',horizontal=which=='C'))
    return d

def draw(which):
    d=make(which)
    fig=plt.figure(figsize=(480/25.4,176/25.4),facecolor='#15181b')
    ax=fig.add_axes([0,0,1,1]); ax.set(xlim=(0,480),ylim=(0,176),aspect='equal'); ax.axis('off')
    ax.add_patch(Rectangle((0,0),480,176,facecolor='#15181b'))
    for x,y,w,h in [(0,0,40,176),(440,0,40,176),(40,0,400,12),(40,164,400,12)]:
        ax.add_patch(Rectangle((x,y),w,h,facecolor='#23272b'))
    def text(x,y,s,size=6,color='#c9cdd1',ha='center'):
        ax.text(x,y,s,fontsize=size,color=color,ha=ha,va='center',fontfamily='DejaVu Sans')
    titles={'A':'A / CONTINUITE','B':'B / GRILLE 2 x 2','C':'C / PRIORITE AU JEU'}
    text(43,170,titles[which],9,ACCENT,'left')
    text(437,170,'480 x 176 mm  /  VU RGB  /  ETUDE NON VALIDEE',6,ha='right')
    text(240,6,'65 POTENTIOMETRES  /  4 KILLS  /  216 SEGMENTS RGB  /  GR = REDUCTION DE GAIN',6)
    for x in [71.3,104.3,137.3,170.3,200]:
        ax.plot([x,x],[15,161],color='#353a3e',lw=.55)
    ax.plot([174,198],[88,88],color=ACCENT,lw=.8)
    ax.plot([202,437],[143,143],color='#495057',lw=.6)
    ax.plot([202,437],[38,38],color='#495057',lw=.6)
    for b in range(4):
        x=204+b*60
        text(x+27,140,NAMES[b],6,ACCENT)
        if b: ax.plot([x-3,x-3],[41,138],color='#353a3e',lw=.55)
        if which=='B':
            text(x+44,64,'GR',4.5); text(x+51,64,'LV',4.5)
        elif which=='C':
            text(x+51,77,'GR',4.5);text(x+51,70,'LV',4.5)
    for p in d['pots']:
        x,y=p['x'],p['y']; label=p['label']; cap=p['cap']
        radius=5 if cap=='eq' else 7.5 if cap=='medium' else 6.5
        if label=='master': radius=9
        if which=='C' and label=='level': radius=9
        p['radius']=radius
        fill=ACCENT if cap=='medium' else '#363d43'
        ax.add_patch(Circle((x,y),radius,facecolor=fill,edgecolor='#737a80',lw=.6))
        ax.plot([x,x],[y+radius*.35,y+radius*.9],color='#15181b' if cap=='medium' else '#f2f2ef',lw=1.5)
        label={'fx a':'FX A','fx b':'FX B','threshold':'thresh'}.get(label,label)
        if x==186.8 and label in ('FX A','FX B'): label='RETURN '+label[-1]
        text(x,y+radius+2.6,label.upper(),5.6 if cap!='eq' else 5.2)
    for t in d['toggles']:
        ax.add_patch(Circle((t['x'],t['y']),4.5,facecolor='#929aa1',edgecolor='#cbd0d4',lw=.6))
        ax.plot([t['x'],t['x']+1],[t['y']-1,t['y']+3],lw=2.2,color='#eeeeea')
        text(t['x'],t['y']-7,'KILL',5)
    for led in d['leds']:
        ax.add_patch(Circle((led['x'],led['y']),1.3,facecolor='#67c5ae'))
    for v in d['vus']:
        i=v.get('idx',0); is_gr=v.get('col')=='a' if v['y']>40 else v['y']<22
        color='#70b8d3' if is_gr else '#68bd99' if i<12 else '#e7c783' if i<16 else '#e77575'
        horizontal=v.get('horizontal',False)
        w,h=(1.5,3) if horizontal else (5.5,1.8) if v['y']>40 else (1.8,5.5)
        ax.add_patch(Rectangle((v['x']-w/2,v['y']-h/2),w,h,facecolor=color,lw=0))
    text(270,35,'MASTER / GR + LEVEL',5,ACCENT)
    text(373,35,'BOOTH / GR + LEVEL',5,ACCENT)
    # Validate visible knob envelopes only. Rear footprints and optical assemblies remain to be designed.
    for p in d['pots']:
        r=p['radius']; assert 40 <= p['x']-r and p['x']+r<=440
        assert 12 <= p['y']-r and p['y']+r<=164
    for i,p in enumerate(d['pots']):
        for q in d['pots'][i+1:]:
            assert math.hypot(p['x']-q['x'],p['y']-q['y']) >= p['radius']+q['radius']
    assert len(d['pots'])==65 and len(d['vus'])==216 and len(d['toggles'])==4
    fig.savefig(OUT/f'proposition_{which}.png',dpi=160)
    fig.savefig(OUT/f'proposition_{which}_1to1.pdf')
    plt.close(fig)
    print(which, '65 pots, 216 RGB segments, 4 kills; knob envelope checks passed')

if __name__=='__main__':
    for which in 'ABC': draw(which)
