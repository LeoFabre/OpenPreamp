#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""The ghost needle's table (frontend) must drive the same parameters as SurfaceMap.h (engine), pot by
pot, or the needle shows on the wrong knob. Joined through the bridge's graph, the only place that knows
both a knob's (processor, parameter) and its engine id. Run from the repo root."""
import json, re, subprocess, sys

ts = subprocess.run(
    ['node', '--input-type=module', '-e',
     "import {GHOST_POTS} from './webapp/frontend/src/lib/ghostPots.ts';"
     "console.log(JSON.stringify(GHOST_POTS))"],
    capture_output=True, text=True, check=True).stdout
ghost = json.loads(ts)

cpp = subprocess.run(['g++', '-std=c++17', '-E', '-P', 'native-preamp/surface/SurfaceMap.h'],
                     capture_output=True, text=True, check=True).stdout
body = re.search(r'kPots\[.*?\]\s*=\s*\{(.*?)\};', cpp, re.S).group(1)
engine = re.findall(r'ParamId::(\w+)', body)

graph = open('webapp/backend/src/graph_model.rs', encoding='utf-8').read()
proc_at = [(m.start(), m.group(1)) for m in re.finditer(r'proc!\(\s*"([^"]+)"', graph)]
params = {}
for m in re.finditer(r'p\w*\(\s*\d+,\s*"([^"]+)",.*?E::(\w+)', graph):
    owner = [p for at, p in proc_at if at < m.start()]
    if owner:
        params.setdefault((owner[-1], m.group(1)), m.group(2))

# The strips come from a helper: its Nth param is the Nth STRIP_x_* of the enum, from the strip's offset.
helper = re.search(r'fn nxstrip_params_full.*?\n}\n', graph, re.S).group(0)
strip_names = re.findall(r'\(\s*"([^"]+)",\s*"[^"]*",\s*[-\d.]+,\s*DomainKind', helper)
enum = open('native-preamp/Params.h', encoding='utf-8').read()
strip_ids = re.findall(r'^\s*STRIP_A_(\w+)', enum, re.M)
assert len(strip_names) == len(strip_ids), (strip_names, strip_ids)
for proc, letter in (('input_strip', 'A'), ('input_strip_b', 'B'), ('input_strip_c', 'C'), ('input_strip_d', 'D')):
    for name, suffix in zip(strip_names, strip_ids):
        params[(proc, name)] = f'STRIP_{letter}_{suffix}'

bad = 0
if len(ghost) != len(engine):
    print(f'size: ghost {len(ghost)}, engine {len(engine)}'); bad += 1
for i, ((proc, param), want) in enumerate(zip(ghost, engine)):
    got = params.get((proc, param))
    if got != want:
        print(f'pot {i}: {proc} / {param} -> {got}, SurfaceMap says {want}'); bad += 1
print(f'{len(ghost)} pots checked, {bad} mismatches')
sys.exit(1 if bad else 0)
