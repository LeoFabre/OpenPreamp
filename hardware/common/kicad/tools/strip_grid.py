# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Grille et A* du routeur des cartes filles a colonne (fx_returns_rgb, input_strip_rgb).

Les pilotes sont route_fx_returns_rgb.py et route_input_strip_rgb.py ; chacun appelle
configure() avec le contour de sa carte, la position du light guide et ses couloirs de
masse, puis build()/astar().

Politique : TOUT au recto, le verso reste un plan.

Sur une carte 2 couches on ne peut pas avoir deux plans pleins ET du routage. On choisit
donc le verso comme plan de reference -- c'est lui qui passe sous les trois curseurs de
pot, qui sont les signaux haute impedance de la carte -- et on route au recto. Le verso
n'accueille que ce qui ne peut pas faire autrement : les pastilles CMS de C1 et C2, et
les rares croisements.

Contraintes modelisees que le DRC de KiCad ne connait pas :
  - le keepout du light guide : rayon 2,20 mm autour de LG1 (tete M2 O4,0 + 0,20), sur
    LES DEUX faces, parce qu'on ne sait pas de quel cote la vis entre ;
  - les couloirs d'acces des pastilles de masse de J1. Sur un IDC au pas de 2,54 avec des
    pastilles de 1,70, l'entre-pastilles vaut 0,84 mm : le plan ne peut pas y passer
    (0,5 d'isolation de chaque cote). Router dans un de ces chenaux isole la masse
    voisine -- c'est ce qui a tue J1.4. On les marque donc interdits.
"""
import math, heapq, collections

G = 0.1                      # pas de grille (mm)
BW, BH = 24.00, 68.80        # valeurs par defaut, ecrasees par configure()
NX, NY = int(round(BW/G))+1, int(round(BH/G))+1
TRACK, CLR = 0.2, 0.2
VIA_D, VIA_DRILL = 0.6, 0.3
EDGE = 0.35                  # cuivre <-> bord de carte
LG = (3.70, 7.42); LG_R = 2.20


def configure(bw, bh, lg, corridors, lg_r=2.20, dir_cost=0, diag_cost=14,
              back_cost=15, via_cost=None, edge=None):
    """Fixe la geometrie propre a une carte. A appeler AVANT tout build().

    dir_cost > 0 impose une DISCIPLINE DE COUCHES : le recto prefere l'horizontale, le
    verso la verticale. C'est la pratique standard des que deux couches de signal se
    disputent une carte dense -- sans elle, deux pistes perpendiculaires se bloquent
    mutuellement et l'ordre de routage decide seul qui passe. Ce n'est pas une
    interdiction mais un surcout par cellule : une piste peut toujours traverser dans le
    mauvais sens si elle n'a pas le choix, ca lui coute juste plus cher.

    Inutile sur les cartes filles (colonnes de pots, tout va dans le meme sens) : elles
    laissent dir_cost a 0 et gardent leur routage deja verifie.


    diag_cost PENALISE la diagonale. Par defaut 14 pour un pas de 0,141 mm contre 10 pour
    un pas droit de 0,1 : la diagonale revient alors a 99 par millimetre contre 100, donc
    elle est marginalement MOINS CHERE et le routeur la prefere partout. Sur une carte
    dense c'est le pire choix -- une piste en diagonale bloque le couloir horizontal ET le
    vertical a la fois, et elle contourne la discipline de couches. Monter a 18 la rend
    27 % plus chere au millimetre, donc reservee aux coupes de coin, et laisse s'installer
    une vraie structure de canaux.

    back_cost PENALISE le verso, par cellule. A 15, un pas droit au verso coute 25 contre
    10 au recto : deux fois et demie plus cher. C'est VOULU sur les cartes filles, ou le
    verso EST le plan de masse et ou tout l'objectif est de ne pas l'entailler. C'est une
    ERREUR des que les plans sont internes : sur la mere, In1.Cu porte GND et In2.Cu les
    rails, donc F.Cu et B.Cu sont deux couches de signal a part entiere, et penaliser le
    verso jette la moitie de la capacite de routage. Mesure sur la mere avant correction :
    78 % du cuivre au recto, 22 % au verso. Pire, ca combat la discipline de couches --
    on demande au verso d'etre vertical tout en le rendant trop cher pour qu'on y aille.
    """
    global BW, BH, NX, NY, LG, LG_R, GND_CORRIDORS, DIR_COST, DIAG_COST, BACK_COST, VIA_COST, EDGE
    if edge is not None:
        # marge cuivre <-> bord. 0,35 est la valeur des cartes filles ; la mere a une regle
        # de 0,5 mm et le routeur y a pose l'I2C Bela a 0,40 du bord haut (essai 4).
        EDGE = edge
    if via_cost is not None:
        # 400 (40 mm de piste) est la valeur des cartes filles, ou le verso EST le plan de
        # masse. Sur la mere les plans sont internes et un via ne coute presque rien ; a
        # 400 le routeur refuse de changer de face et fait de l'horizontal au verso contre
        # la discipline de couches. La mere reordered passe via_cost=100.
        VIA_COST = via_cost
    DIR_COST = dir_cost
    DIAG_COST = diag_cost
    BACK_COST = back_cost
    BW, BH = bw, bh
    NX, NY = int(round(BW/G))+1, int(round(BH/G))+1
    LG, LG_R = lg, lg_r
    GND_CORRIDORS = list(corridors)

VIA_COST = 400               # un via coute cher : il perce le plan de reference
KEEPOUT_MARGIN = 0.10        # gonflement des keepouts d'empreinte, voir build()
BACK_COST = 15               # penalite du verso, voir configure()
DIR_COST = 0                 # discipline de couches, voir configure()
DIAG_COST = 14               # cout d'un pas diagonal, voir configure()
POPS = [0]                   # sonde : noeuds explores par la derniere recherche

def idx(L, ix, iy): return (L*NX + ix)*NY + iy

class Grid:
    def __init__(self):
        self.block = bytearray(2*NX*NY)
        self.novia = bytearray(NX*NY)
    def stamp_box(self, arr, L, x0, y0, x1, y1, r, off=0):
        for ix in range(max(0,int((x0-r)/G)), min(NX,int((x1+r)/G)+2)):
            px = ix*G
            for iy in range(max(0,int((y0-r)/G)), min(NY,int((y1+r)/G)+2)):
                py = iy*G
                dx = max(x0-px, 0, px-x1); dy = max(y0-py, 0, py-y1)
                if dx*dx+dy*dy <= r*r:
                    arr[idx(L,ix,iy) if off==0 else ix*NY+iy] = 1
    def stamp_seg(self, arr, L, x0, y0, x1, y1, r, off=0):
        vx, vy = x1-x0, y1-y0; l2 = vx*vx+vy*vy
        for ix in range(max(0,int((min(x0,x1)-r)/G)), min(NX,int((max(x0,x1)+r)/G)+2)):
            px = ix*G
            for iy in range(max(0,int((min(y0,y1)-r)/G)), min(NY,int((max(y0,y1)+r)/G)+2)):
                py = iy*G
                u = 0.0 if l2 == 0 else max(0.0, min(1.0, ((px-x0)*vx+(py-y0)*vy)/l2))
                dx, dy = px-(x0+u*vx), py-(y0+u*vy)
                if dx*dx+dy*dy <= r*r:
                    arr[idx(L,ix,iy) if off==0 else ix*NY+iy] = 1


# ── couloirs de masse a preserver ────────────────────────────────────────────
# Chaque pastille GND de J1 doit garder au moins un acces au plan. J1.4 est encerclee
# par trois pastilles etrangeres (J1.2 ouest, J1.3 nord, J1.6 est) : sa SEULE voie est
# le sud. J1.10 se relie a J1.12 par l'entre-pastilles x 16,70..17,54, meme net donc le
# plan le remplit -- a condition qu'aucune piste n'y passe.
# Valeurs par defaut neutres : chaque pilote appelle configure() avec les siennes.
GND_CORRIDORS = []


def build(pads, tracks, net, goal_pads, use_existing=False, keepouts=(), goal_filter=None):
    """pads : liste (ref, num, x0,y0,x1,y1, net, layers) ; layers dans {'F','B'}

    La cible est EXPLICITE : seules les pastilles de `goal_pads` comptent, plus le cuivre
    deja pose du meme net si use_existing. Prendre tout le net comme cible ferait s'arreter
    le routage sur le premier bout deja pose -- la pastille visee resterait en l'air.

    goal_filter(track) -> bool restreint le cuivre existant qui vaut cible : sur une carte
    a deux epines +5V (route_vu_chain.py) il faut pouvoir viser L'AUTRE epine depuis un
    depart colle a la premiere. Les pistes du net qui ne passent pas le filtre ne sont ni
    cible ni obstacle."""
    g = Grid()
    own = TRACK/2
    goal = bytearray(2*NX*NY)
    gset = set(goal_pads)
    for ref, num, x0, y0, x1, y1, n, lys in pads:
        for ly in lys:
            L = 0 if ly == 'F' else 1
            if (ref, num) in gset:
                g.stamp_box(goal, L, x0, y0, x1, y1, 0.0)
            elif n != net:
                g.stamp_box(g.block, L, x0, y0, x1, y1, own + CLR)
    for ly, ax, ay, bx, by, w, n in tracks:
        L = 0 if ly == 'F' else 1
        if n == net:
            if use_existing and (goal_filter is None or goal_filter((ly, ax, ay, bx, by, w, n))):
                g.stamp_seg(goal, L, ax, ay, bx, by, 0.05)
        else:
            g.stamp_seg(g.block, L, ax, ay, bx, by, own + CLR + w/2)
    # bord de carte, keepout du light guide, couloirs de masse : les deux faces
    for L in (0, 1):
        for ix in range(NX):
            px = ix*G
            for iy in range(NY):
                py = iy*G
                # marge au bord pour la largeur REELLE du net (EDGE est calee sur 0,2 mm) : une piste
                # de 1,2 mm de +12V_OUT etait posee a 0,4 mm du contour (audit du 2026-10-01).
                em = EDGE + max(0.0, TRACK/2 - 0.1)
                if px < em or py < em or px > BW-em or py > BH-em:
                    g.block[idx(L,ix,iy)] = 1
        g.stamp_box(g.block, L, LG[0], LG[1], LG[0], LG[1], LG_R + own)
        for x0, y0, x1, y1 in GND_CORRIDORS:
            g.stamp_box(g.block, L, x0, y0, x1, y1, own)
    # keepouts des empreintes : les RK09L en portent deux chacun, en F.Cu seulement
    # (corps du pot). Ce sont eux qui rendaient "items_not_allowed" au DRC.
    # +0,10 sur le rayon : A* se deplace de case en case, et le SEGMENT entre deux cases
    # libres peut passer plus pres de l'obstacle que ses deux extremites -- un demi-pas
    # diagonal vaut 0,071 mm. Sur un keepout la tolerance est nulle (tout cuivre dedans est
    # une violation), donc on gonfle. Ailleurs l'isolation de 0,2 absorbe deja l'ecart.
    # KEEPOUT_MARGIN : 0,10 suffit au routeur seul ; route_vu_chain.py le monte a 0,35 parce
    # que fix_corners.py chanfreine ensuite les angles droits et rentre jusqu'a 40 % du bras
    # dans le coin -- vecu sur vu_strip_rgb, +3V3 chanfreine dans le keepout de RV1.
    for lset, x0, y0, x1, y1 in keepouts:
        for ly in lset:
            L = 0 if ly == 'F' else 1
            g.stamp_box(g.block, L, x0, y0, x1, y1, own + KEEPOUT_MARGIN)
            g.stamp_box(g.novia, 0, x0, y0, x1, y1, VIA_D/2, off=1)
    # interdiction de via : un via a son propre encombrement, et il perce LES DEUX faces
    vr = VIA_D/2
    # ... y compris au bord : EDGE bloque les CENTRES de cellule, ce qui suffit a une piste
    # (demi-largeur 0,1) mais pas a un via (rayon 0,3). Vecu sur la mere CEM : deux vias
    # CAN_RX poses a 0,6 du bord haut, 0,3 mm de cuivre au contour pour une regle de 0,5.
    for ix in range(NX):
        px = ix*G
        for iy in range(NY):
            py = iy*G
            if px < EDGE + vr or py < EDGE + vr or px > BW - EDGE - vr or py > BH - EDGE - vr:
                g.novia[ix*NY + iy] = 1
    for ref, num, x0, y0, x1, y1, n, lys in pads:
        if n == net:
            # meme net : le cuivre peut se toucher, mais un via ne doit JAMAIS tomber sur
            # une pastille TRAVERSANTE -- ce sont deux percages au meme endroit. Vecu sur
            # fx_returns_rgb, un via de POT_3 pose dans RV3.2.
            if len(lys) > 1:
                g.stamp_box(g.novia, 0, x0, y0, x1, y1, VIA_DRILL + 0.25, off=1)
            continue
        g.stamp_box(g.novia, 0, x0, y0, x1, y1, vr + CLR, off=1)
    for ly, ax, ay, bx, by, w, n in tracks:
        if n == net:
            # idem pour les vias deja poses du MEME net : un net a plusieurs pastilles se
            # route en chaine, et rien n'empechait la chaine de reposer un via au meme
            # endroit qu'a l'etape precedente. 71 fois sur la mere.
            if ax == bx and ay == by and w >= VIA_D - 1e-9:
                # PERCAGE a PERCAGE, pas cuivre a cuivre : deux vias du meme net peuvent
                # se toucher en cuivre, mais leurs trous doivent rester a 0,25 mm. Empecher
                # seulement la coincidence exacte (rayon vr) laissait 40 hole_to_hole.
                g.stamp_box(g.novia, 0, ax, ay, bx, by, VIA_DRILL + 0.25, off=1)
            continue
        g.stamp_seg(g.novia, 0, ax, ay, bx, by, vr + CLR + w/2, off=1)
    for ix in range(NX):
        px = ix*G
        for iy in range(NY):
            py = iy*G
            if px < vr+0.2 or py < vr+0.2 or px > BW-vr-0.2 or py > BH-vr-0.2:
                g.novia[ix*NY+iy] = 1
            elif math.hypot(px-LG[0], py-LG[1]) < LG_R + vr:
                g.novia[ix*NY+iy] = 1
    return g, goal


def astar(g, goal, starts, goal_pts=(), max_pops=400000, hw=1):
    """goal_pts : centres des pastilles visees, en mm. Sans eux la recherche degenere en
    Dijkstra -- tolerable sur 0,2 M cellules, ruineux au-dela : la mere fait 2,1 M
    cellules par couche et le front d'onde balaie la carte entiere avant de trouver.
    L'heuristique est la distance OCTILE au but le plus proche, avec les memes couts que
    les deplacements (10 en droit, 14 en diagonale), donc admissible : elle ne surestime
    jamais et le chemin reste optimal.

    hw : POIDS DE L'HEURISTIQUE. A 1 elle reste admissible et le chemin est le meilleur.
    Au-dela, on renonce a l'optimalite pour trouver VITE : A* cesse d'explorer largement
    autour du depart et fonce vers le but.

    Pourquoi c'est utile ici : l'heuristique mesure une distance, alors que le cout reel
    est domine par VIA_COST (400, contre 10 pour un pas droit). Elle sous-estime donc
    massivement des que le chemin doit changer de face, et A* degenere vers Dijkstra --
    c'est ce qui faisait echouer quatre liaisons sur la mere alors qu'un parcours en
    largeur prouvait qu'un chemin existait. A ne mettre en oeuvre qu'EN REPLI, apres un
    echec a hw=1 : les pistes trouvees sont plus longues et plus tortueuses."""
    G_ = [(int(round(x/G)), int(round(y/G))) for x, y in goal_pts]

    def h(n):
        if not G_:
            return 0
        _L, ix, iy = n
        best = 1 << 30
        for gx, gy in G_:
            dx, dy = abs(ix-gx), abs(iy-gy)
            best = min(best, 10*(dx+dy) - 6*min(dx, dy))
        return best * hw if hw != 1 else best

    # PLAFOND D'EXPLORATION. Sans lui, une cible inatteignable fait epuiser tout l'espace
    # joignable avant d'abandonner : 4,2 millions de noeuds sur la mere, avec un tas
    # Python. Vecu -- un essai est reste bloque 6 h sans ecrire une ligne. Le plafond
    # transforme « pend indefiniment » en « cette liaison a echoue », ce qui est
    # exactement ce qu'on veut : le rip-up s'en occupera.
    pops = 0
    S = {(L, int(round(x/G)), int(round(y/G))) for L, x, y in starts}
    dist = {}; prev = {}; pq = []
    for n in S:
        dist[n] = 0; heapq.heappush(pq, (h(n), n, None))
    D8 = [(1,0,10),(-1,0,10),(0,1,10),(0,-1,10),
          (1,1,DIAG_COST),(1,-1,DIAG_COST),(-1,1,DIAG_COST),(-1,-1,DIAG_COST)]
    while pq:
        _f, n, p = heapq.heappop(pq)
        if n in prev: continue
        pops += 1
        if pops > max_pops:
            return None
        POPS[0] = pops
        prev[n] = p
        d = dist[n]
        L, ix, iy = n
        if goal[idx(L,ix,iy)] and n not in S:
            path = []; c = n
            while c is not None: path.append(c); c = prev[c]
            return path[::-1]
        for dx, dy, w in D8:
            jx, jy = ix+dx, iy+dy
            if not (0 <= jx < NX and 0 <= jy < NY): continue
            m = (L, jx, jy)
            if m in prev: continue
            if g.block[idx(L,jx,jy)] and not goal[idx(L,jx,jy)]: continue
            # pas de coupe de coin : une diagonale n'est permise que si les deux cases
            # orthogonales adjacentes sont libres, sinon la piste rase l'obstacle.
            if dx and dy and (g.block[idx(L,ix+dx,iy)] or g.block[idx(L,ix,iy+dy)]): continue
            nd = d + w + (BACK_COST if L == 1 else 0)
            if DIR_COST:
                # recto = horizontal, verso = vertical ; la diagonale paie moitie
                mauvais = abs(dy) if L == 0 else abs(dx)
                if mauvais:
                    nd += DIR_COST if not (dx and dy) else DIR_COST // 2
            if nd < dist.get(m, 1 << 60):
                dist[m] = nd; heapq.heappush(pq, (nd + h(m), m, n))
        m = (1-L, ix, iy)
        if g.novia[ix*NY+iy] or m in prev: continue
        if g.block[idx(1-L,ix,iy)] and not goal[idx(1-L,ix,iy)]: continue
        nd = d + VIA_COST
        if nd < dist.get(m, 1 << 60):
            dist[m] = nd; heapq.heappush(pq, (nd + h(m), m, n))
    return None


def to_tracks(path):
    """-> (segments [(layer,x0,y0,x1,y1)], vias [(x,y)]) avec les colineaires fusionnes"""
    segs, vias, run = [], [], [path[0]]
    for k in range(1, len(path)):
        if path[k][0] != path[k-1][0]:
            if len(run) > 1: segs.append(run)
            vias.append((path[k][1]*G, path[k][2]*G)); run = [path[k]]
        else:
            run.append(path[k])
    if len(run) > 1: segs.append(run)
    out = []
    for pts in segs:
        simp = [pts[0]]
        for k in range(1, len(pts)-1):
            a, b, c = pts[k-1], pts[k], pts[k+1]
            if (b[1]-a[1], b[2]-a[2]) != (c[1]-b[1], c[2]-b[2]): simp.append(b)
        simp.append(pts[-1])
        for k in range(len(simp)-1):
            out.append(('F' if simp[k][0] == 0 else 'B',
                        simp[k][1]*G, simp[k][2]*G, simp[k+1][1]*G, simp[k+1][2]*G))
    return out, vias
