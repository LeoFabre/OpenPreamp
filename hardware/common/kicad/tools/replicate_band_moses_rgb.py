#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Replique la bande du driver U2 sur U1 et U3 dans moses_band_rgb.

    replicate_band_moses_rgb.py <pcb_source> <pcb_sortie>

Les trois bandes sont la MEME figure a 24 mm pres, et le mappage de canaux est
identique (indices de LED decales de 6). On copie donc la bande du milieu vers le
haut (+24 mm, indices -6) et vers le bas (-24 mm, indices +6).

Le +5V fait partie de la figure : les talons d'anode ont ete retouches a la main dans
U2 pour degager le routage, et sans les repliquer aussi les vias copies retombent
dessus. Le +5V d'origine des bandes cibles est donc retire puis remplace.

Ne sont PAS periodiques, et restent donc a reprendre a la main apres coup :
le bus SDA/SCL/SDB (il monte tout droit devant les trois drivers) et C6, un
condensateur de reservoir present dans la seule bande U1.

Manipulation de texte volontaire : pcbnew segfault sur BOARD.Remove() suivi de
Duplicate() sur d'autres elements.
"""
SRC_PCB = sys.argv[1]; OUT = sys.argv[2]
s = open(SRC_PCB).read()

def blocks(text, kw):
    """Tous les blocs '\t(kw ...)' de premier niveau, avec leurs bornes."""
    out = []
    for m in re.finditer(r'^\t\(' + kw + r'\n', text, re.M):
        i = m.start(); d = 0; j = i
        while True:
            if text[j] == '(': d += 1
            elif text[j] == ')':
                d -= 1
                if d == 0: j += 1; break
            j += 1
        out.append((i, j, text[i:j]))
    return out

def num(b, key):
    m = re.search(r'\(' + key + r' (-?[\d.]+) (-?[\d.]+)\)', b)
    return (float(m.group(1)), float(m.group(2))) if m else None

def net(b):
    m = re.search(r'\(net "([^"]*)"\)', b); return m.group(1) if m else ''

def cy(b):
    a = num(b, 'start'); c = num(b, 'end')
    if a and c: return (a[1] + c[1]) / 2
    a = num(b, 'at'); return a[1] if a else None

IDX = re.compile(r'^/D(\d+)_[RGB]$')
def idx(n):
    m = IDX.match(n); return int(m.group(1)) if m else None

SRC = {*range(7, 13), *range(25, 31)}
items = blocks(s, 'segment') + blocks(s, 'via')

source = [b for _, _, b in items
          if idx(net(b)) in SRC or (net(b) == '/+5V' and 24 <= (cy(b) or -1) < 48)]
print('source bande U2 :', len(source), 'elements')

# 1) retrait du +5V d'origine dans les deux bandes cibles
drop = [(i, j) for i, j, b in items
        if net(b) == '/+5V' and ((48 <= (cy(b) or -1) < 72) or (0 <= (cy(b) or -1) < 24))]
print('  +5V retire des bandes cibles :', len(drop))
for i, j in sorted(drop, reverse=True):
    s = s[:i] + s[j:]

# 2) generation des copies translatees
def shift(block, dy, newnet):
    def rep(m):
        return '(%s %s %s)' % (m.group(1), m.group(2), round(float(m.group(3)) + dy, 6))
    b = re.sub(r'\((start|end|at) (-?[\d.]+) (-?[\d.]+)\)', rep, block)
    b = re.sub(r'\(net "[^"]*"\)', '(net "%s")' % newnet, b)
    b = re.sub(r'\(uuid "[^"]*"\)', '(uuid "%s")' % uuid.uuid4(), b)
    return b

added = []
for dy, sh in ((24.0, -6), (-24.0, 6)):
    n = 0
    for b in source:
        nm = net(b); i = idx(nm)
        tgt = '/D%d_%s' % (i + sh, nm.split('_')[-1]) if i else nm
        added.append(shift(b, dy, tgt)); n += 1
    print('  translation %+.0f mm : %d elements' % (dy, n))

# insertion juste avant la parenthese finale du fichier
k = s.rstrip().rfind('\n)')
s = s[:k] + '\n' + '\n'.join(added) + s[k:]
open(OUT, 'w').write(s)
print('ecrit :', OUT)
