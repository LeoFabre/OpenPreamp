#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Genere les versions RGB des deux cartes filles PASSIVES : input_strip et fx_returns.

    gen_strip_rgb.py --board input_strip_rgb --schematic     (Python hote)
    gen_strip_rgb.py --board input_strip_rgb --pcb           (Python de KiCad)

Ces cartes n'ont NI matrice VU NI driver : elles ne peuvent donc pas reutiliser le bloc
electrique de Moses comme le fait vu_strip_rgb. Ce sont des pots, un temoin RGB et un
connecteur -- rien d'autre. Elles restent passives, ce qui est une propriete voulue
(voir DAUGHTERS.md) : aucun circuit integre, donc rien a alimenter ni a sequencer.

Le temoin est la MEME LED CMS que les segments VU (RGB-3, 2026-09-30) : XINGLIGHT
WS2812B-2020-V6 (LCSC C52917434), RGB ADRESSABLE a IC integre, 5 V, 12 mA par canal (XL-3210 avant le 2026-10-05).
Consequences :

  - plus aucune ligne par couleur ni resistance de limitation : la LED se pilote en serie
    (WS2812B, 800 kbit/s) par DIN et propage par DOUT. La carte est un maillon de la chaine
    de statut de la mere : Booth -> Input A -> B -> C -> D -> FX A -> FX B (43 LED sur la
    ligne GP15 du Pico).
  - le +5V alimente la LED (VDD), le +3V3 ne sert qu a la reference des pots.
  - C1 (100n) reste le reservoir local du temoin, C2 (100n) tient le +3V3.

Le brochage du connecteur suit exactement celui pose sur la mere (J20-J25) : les pots
d'abord, une masse qui separe l analogique du groupe LED, +3V3, puis le +5V COLLE a DIN
-- aller et retour voisins sur la nappe -- puis DOUT et une masse.
"""
import argparse
import json
from pathlib import Path
import uuid

import gen_moses_rgb as rgb
from kicad_paths import library_dir

ROOT = rgb.ROOT
POT_FP = 'Potentiometer_THT:Potentiometer_Alps_RK09L_Single_Vertical'

BOARDS = {
    'input_strip_rgb': dict(
        source='input_strip', pots=6, rows=6,
        title='Input strip RGB - carte passive commune aux quatre entrees',
        pot_labels=['Gain', 'HP', 'Low', 'Mid', 'High', 'Level'],
    ),
    'fx_returns_rgb': dict(
        source='fx_returns', pots=3, rows=6,
        title='FX return RGB - carte passive commune aux deux retours',
        pot_labels=['Return', 'Tone', 'Level'],
    ),
}


def connector(pots, rows):
    """Brochage identique a J20-J25 sur la mere.

    Un IDC 2x7 au pas de 2,54 ne RENTRE PAS sur ces cartes : il fait 26,5 mm de long
    alors que la carte n'a que 24,1 mm de large, et les pots en occupent deja 14 (x 6,46
    a 20,55), le plus grand intervalle entre eux ne faisant que 19,2 mm. Ni en travers,
    ni dans la longueur. Le Picoflex 1,27 mm n'aide pas (23,1 mm), et une barrette nue
    ferait sauter le detrompage -- inacceptable sur six cartes filles identiques.

    On reste donc en 2x6 et l'input_strip sacrifie une masse : 6 pots + 3 statut + GND +
    3V3 + 5V = 12 broches pile, un seul retour. C'est tenable parce que C1 fournit
    localement le courant commute du temoin ; la nappe ne transporte presque plus que du
    continu. Le fx_returns, lui, n'a que 3 pots et garde trois masses.

    Ordre : pots, GND (separe l'analogique du reste), +3V3 (reference des pots),
    +5V COLLE a DIN (aller et retour de la LED voisins), DOUT vers la fille suivante de
    la chaine de statut via la mere, puis GND. input_strip : DIN 10, DOUT 11, GND 12 ;
    fx_returns : DIN 7, DOUT 8, GND 9..12.
    """
    nets = {i + 1: f'POT_{i + 1}' for i in range(pots)}
    p = pots + 1
    nets[p] = 'GND'
    nets[p + 1] = '+3V3'
    nets[p + 2] = '+5V'
    nets[p + 3] = 'DIN'
    nets[p + 4] = 'DOUT'
    nets[p + 5] = 'GND'
    nets.update({j: 'GND' for j in range(p + 6, 2 * rows + 1)})
    return nets


def components(board):
    cfg = BOARDS[board]
    ns = uuid.uuid5(uuid.NAMESPACE_URL, 'openpreamp:' + board + ':v1')
    uid = lambda key: str(uuid.uuid5(ns, key))
    parts = []

    def add(ref, lib, value, fp, x, y, nets, **extra):
        parts.append(dict(ref=ref, lib=lib, value=value, footprint=fp, x=x, y=y,
                          nets={str(k): v for k, v in nets.items()}, uuid=uid(ref), **extra))

    # 2026-10-05 : Input et FX ne sont PLUS assembles chez JLCPCB (la LED adressable n'y passe qu'en
    # assemblage Standard, ~37 EUR de frais fixes par carte). Tout en TRAVERSANT, soude a la main, sauf la LED
    # (WS2812B-2020 CMS, empreinte a pastilles allongees, posee a l'air chaud). Les 100 nF sont ceux des EQ.
    CAP_THT = ('100n / 50V X7R radial', 'Capacitor_THT:C_Disc_D3.0mm_W1.6mm_P2.50mm', 'Vishay K104K15X7RF5TL2')
    R_THT = ('33R / serie DOUT', 'Resistor_THT:R_Axial_DIN0204_L3.6mm_D1.6mm_P2.54mm_Vertical', '33 R 0204 1/4 W, 1 %')
    # Spec CEM : pots a broche MP (pattes a GND), 100 nF au ras de chaque curseur (C3..), 33 R sur DOUT (R1).
    for i in range(cfg['pots']):
        add(f'RV{i + 1}', rgb.POT_SYM, '10k / ' + cfg['pot_labels'][i], POT_FP,
            30.48, 38.1 + i * 25.4, {1: '+3V3', 2: f'POT_{i + 1}', 3: 'GND', 'MP': 'GND'})
        add(f'C{3 + i}', 'Device:C', CAP_THT[0], CAP_THT[1], 50.8, 38.1 + i * 25.4,
            {1: f'POT_{i + 1}', 2: 'GND'}, mpn=CAP_THT[2])
    add('R1', 'Device:R', R_THT[0], R_THT[1], 228.6, 76.2, {1: 'DOUT_LED', 2: 'DOUT'}, mpn=R_THT[2])

    # Temoin RGB adressable WS2812B-2020 (broches LED_PINS), variante soudure main : plus d'assemblage JLCPCB.
    add('D1', rgb.LED_SYM, 'RGB status', rgb.LED_FP_HAND, 152.4, 38.1,
        {rgb.LED_PINS['GND']: 'GND', rgb.LED_PINS['DIN']: 'DIN',
         rgb.LED_PINS['VDD']: '+5V', rgb.LED_PINS['DOUT']: 'DOUT_LED'},
        datasheet=rgb.LED_DATASHEET, lcsc=rgb.LED_LCSC)

    # Deux condensateurs, et c'est le seul ecart a la carte strictement passive d'avant.
    # C1 est le reservoir local du temoin : son courant commute sur la nappe, a cote de
    # lignes de potentiometre haute impedance ; sans lui le pas de courant module la
    # reference que la mere echantillonne. C2 tient cette reference elle-meme.
    add('C1', 'Device:C', CAP_THT[0], CAP_THT[1], 152.4, 76.2, {1: '+5V', 2: 'GND'}, mpn=CAP_THT[2])
    add('C2', 'Device:C', CAP_THT[0], CAP_THT[1], 190.5, 76.2, {1: '+3V3', 2: 'GND'}, mpn=CAP_THT[2])

    rows = cfg['rows']
    add('J1', f'Connector_Generic:Conn_02x{rows:02d}_Odd_Even',
        f'{cfg["source"].upper()} RGB-3 - WS2812B STATUS',
        f'Connector_IDC:IDC-Header_2x{rows:02d}_P2.54mm_Vertical',
        152.4, 152.4, connector(cfg['pots'], rows))

    for i, net in enumerate(('+5V', '+3V3', 'GND')):
        add(f'#FLG0{i + 1}', 'power:PWR_FLAG', 'PWR_FLAG', '', 228.6 + i * 25.4, 38.1, {1: net})
    return parts


NOTES = [
    (60.0, 15.24, 'CARTE PASSIVE : pots + temoin RGB adressable + connecteur. D1 = WS2812B-2020, 5 V, 12 mA/canal.'),
    (60.0, 20.32, 'DIN et DOUT : la chaine de statut traverse les six cartes via la mere : Booth -> Input A -> B -> C -> D -> FX A -> FX B.'),
    (60.0, 25.40, 'Aucune resistance ici : la mere met 100 R en serie a la sortie du Pico. VIH = 0,5 VDD = 2,5 V.'),
    (60.0, 30.48, '+5V pour le temoin (VDD), +3V3 pour la reference des pots seulement.'),
]


def schematic(board):
    cfg = BOARDS[board]
    out = ROOT / 'hardware/main_module/pcb' / board
    ns = uuid.uuid5(uuid.NAMESPACE_URL, 'openpreamp:' + board + ':v1')
    root_id = str(uuid.uuid5(ns, 'root'))
    parts = components(board)
    rgb.write_schematic(parts, out, board, root_id, NOTES, cfg['source'], cfg['title'])
    print(f'{board}: schema ecrit, {len(parts)} composants')


def pcb(board):
    import pcbnew as pcb
    cfg = BOARDS[board]
    out = ROOT / 'hardware/main_module/pcb' / board
    destination = out / (board + '.kicad_pcb')
    if destination.exists():
        raise RuntimeError('PCB exists; update from schematic in KiCad, or use a fresh directory')
    ns = uuid.uuid5(uuid.NAMESPACE_URL, 'openpreamp:' + board + ':v1')
    root_id = str(uuid.uuid5(ns, 'root'))
    pmap = {p['ref']: p for p in json.loads((out / 'components.json').read_text()) if p['footprint']}

    source = ROOT / 'hardware/main_module/pcb' / cfg['source'] / (cfg['source'] + '.kicad_pcb')
    board_obj = pcb.LoadBoard(str(source))
    if list(board_obj.GetTracks()):
        raise RuntimeError('Source PCB has routing; do not regenerate from it')

    # On garde le placement des pots et des trous : il vient de la facade et il est valide.
    # Seuls le temoin (3 mm traversant -> CMS) et le connecteur (une rangee de plus) changent.
    #
    # Garder les proxies SWIG VIVANTS pendant qu'on modifie le conteneur d'empreintes :
    # reinterroger board.GetFootprints() apres un Remove() rend des objets perimes qui ont
    # perdu leurs methodes. Meme precaution que dans gen_vu_rgb.pcb().
    source_footprints = list(board_obj.GetFootprints())
    old = {f.GetReference(): (pcb.ToMM(f.GetPosition().x), pcb.ToMM(f.GetPosition().y),
                              f.GetOrientationDegrees(), f.IsFlipped())
           for f in source_footprints}
    kept = []
    for f in source_footprints:
        if f.GetReference().startswith(('RV', 'MH')):
            kept.append(f)
        else:
            board_obj.Remove(f)

    nets = {}
    for name in sorted({net for p in pmap.values() for net in p['nets'].values()}):
        obj = pcb.NETINFO_ITEM(board_obj, '/' + name)
        board_obj.Add(obj)
        nets[name] = obj

    def apply(f, p):
        f.SetValue(p['value'])
        group, name = p['footprint'].split(':')
        f.SetFPID(pcb.LIB_ID(group, name))
        f.SetPath(pcb.KIID_PATH('/' + root_id + '/' + p['uuid']))
        f.SetField('Datasheet', p.get('datasheet', ''))
        f.SetExcludedFromBOM(p['ref'].startswith(('MH', 'LG')))
        f.Reference().SetVisible(False)   # sinon la serigraphie deborde du bord sur ces
        f.Value().SetVisible(False)       # cartes etroites (24 mm) -- idem gen_vu_rgb
        for pad in f.Pads():
            if pad.GetNumber() in p['nets']:
                pad.SetNet(nets[p['nets'][pad.GetNumber()]])

    for f in kept:                      # proxies conserves vivants ci-dessus
        if f.GetReference() in pmap:
            apply(f, pmap[f.GetReference()])

    def place(ref, x, y, angle, back):
        p = pmap[ref]
        group, name = p['footprint'].split(':')
        folder = (ROOT / 'hardware/common/kicad/footprints/nexus.pretty' if group == 'nexus'
                  else Path(library_dir('footprints')) / (group + '.pretty'))
        f = pcb.FootprintLoad(str(folder), name)
        assert f, p['footprint']
        board_obj.Add(f)
        f.SetReference(ref)
        if back:
            f.SetLayerAndFlip(pcb.B_Cu)
        f.SetOrientationDegrees(angle)
        f.SetPosition(pcb.VECTOR2I(pcb.FromMM(x), pcb.FromMM(y)))
        apply(f, p)
        return f

    # D1 est DERIVE de l'axe du bouton, pas herite du placement THT.
    #
    # Les cartes THT sources portent encore la position d'avant le changement de facade :
    # ecart D1-axe (-8,05, -8,05), c'est-a-dire l'ancien gain_led (-8, +8). La facade demande
    # (-9,80, +5,66) depuis un moment ; les PCB n'ont jamais ete regeneres. Heriter de leur
    # placement recopiait donc l'erreur, et le percage O3 de la plaque n'aurait pas ete
    # au-dessus de la LED (1,80 mm en x, 2,34 en y).
    #
    # On ne peut pas non plus reprendre LED_POT_DELTA de gen_daughter_pcb : cette constante
    # est exprimee dans le repere des ANCRES et absorbe les decalages d'ancre des deux
    # empreintes -- elle n'est valable qu'a empreinte identique, or la LED est passee du
    # 3 mm traversant au CMS. Pour le nouveau boitier c'est direct : son ancre EST le centre
    # du boitier, donc le centre lumineux. On vise l'axe du pot plus l'ecart de la facade.
    import gen_daughter_pcb as layout
    params = layout.load_faceplate().PARAMS
    rv1 = next(f for f in kept if f.GetReference() == 'RV1')
    shaft = next(((pcb.ToMM(g.GetCenter().x), pcb.ToMM(g.GetCenter().y))
                  for g in rv1.GraphicalItems()
                  if g.GetLayer() == pcb.F_Fab and g.GetShape() == pcb.SHAPE_T_CIRCLE), None)
    assert shaft, "axe de RV1 introuvable (cercle F.Fab)"
    dx = shaft[0] + params['gain_led_dx']          # facade y-haut -> carte y-bas : dy change de signe
    dy = shaft[1] - params['gain_led_dy']
    da, dback = old['D1'][2], old['D1'][3]
    led = place('D1', dx, dy, da, dback)
    print(f'   D1 derive de l axe de RV1 {tuple(round(v, 2) for v in shaft)} '
          f'-> ({dx:.2f}, {dy:.2f})  [etait {old["D1"][0]:.2f}, {old["D1"][1]:.2f}]')
    # Le connecteur garde l'orientation d'origine : on reste en 2x6, donc la taille ne
    # change pas pour l'input_strip. Le fx_returns passe de 2x5 a 2x6 et gagne 2,54 mm ;
    # la recherche ci-dessous le recale si sa position d'origine ne suffit plus.
    jx, jy, ja, jback = old['J1']
    con = place('J1', jx, jy, ja, jback)
    cbb = con.GetCourtyard(pcb.B_CrtYd if jback else pcb.F_CrtYd).BBox()
    cw, ch = pcb.ToMM(cbb.GetWidth()), pcb.ToMM(cbb.GetHeight())
    ox = pcb.ToMM(cbb.GetLeft()) - jx
    oy = pcb.ToMM(cbb.GetTop()) - jy

    import math
    edges = board_obj.GetBoardEdgesBoundingBox()
    x0, y0 = pcb.ToMM(edges.GetLeft()), pcb.ToMM(edges.GetTop())
    x1, y1 = pcb.ToMM(edges.GetRight()), pcb.ToMM(edges.GetBottom())
    obstacles = []
    for f in list(kept) + [led]:
        for lay in (pcb.F_CrtYd, pcb.B_CrtYd):
            bb = f.GetCourtyard(lay).BBox()
            if bb.GetWidth():
                obstacles.append((pcb.ToMM(bb.GetLeft()), pcb.ToMM(bb.GetTop()),
                                  pcb.ToMM(bb.GetRight()), pcb.ToMM(bb.GetBottom())))

    def clear(a, edge=0.0):
        # Marge de bord nulle par defaut : le connecteur fait 23,99 mm sur une carte de
        # 24,1, la conception d'origine vit deja avec 0,055 mm de chaque cote. C'est le
        # DRC (copper_edge_clearance) qui tranche sur le cuivre, pas cette heuristique.
        if a[0] < x0 - edge or a[1] < y0 - edge or a[2] > x1 + edge or a[3] > y1 + edge:
            return False
        return not any(not (a[2] <= o[0] or o[2] <= a[0] or a[3] <= o[1] or o[3] <= a[1])
                       for o in obstacles)

    # Position d'origine d'abord ; sinon recherche en spirale autour d'elle.
    spot = None
    if clear((jx + ox, jy + oy, jx + ox + cw, jy + oy + ch)):
        spot = (jx, jy)
    else:
        import math as _m
        for radius in [r * 0.25 for r in range(1, 240)]:
            for angle in range(0, 360, 10):
                cx = jx + radius * _m.cos(_m.radians(angle))
                cy = jy + radius * _m.sin(_m.radians(angle))
                if clear((cx + ox, cy + oy, cx + ox + cw, cy + oy + ch)):
                    spot = (cx, cy); break
            if spot: break
    assert spot, 'aucun emplacement ne recoit le connecteur'
    con.SetPosition(pcb.VECTOR2I(pcb.FromMM(spot[0]), pcb.FromMM(spot[1])))
    print(f'   J1 pose en ({spot[0]:.1f}, {spot[1]:.1f})')
    # Le contour de SERIGRAPHIE de l'IDC deborde de son courtyard (0,95 mm sur le 2x6) et
    # les condensateurs se posent juste a cote : on prend l'encombrement reel de la silk,
    # pas le courtyard, sinon la serigraphie tombe sur leurs pastilles.
    sx = [pcb.ToMM(v.x) for g in con.GraphicalItems() if g.GetLayer() in (pcb.B_SilkS, pcb.F_SilkS)
          for v in (g.GetStart(), g.GetEnd())]
    sy = [pcb.ToMM(v.y) for g in con.GraphicalItems() if g.GetLayer() in (pcb.B_SilkS, pcb.F_SilkS)
          for v in (g.GetStart(), g.GetEnd())]
    obstacles.append((min(min(sx), spot[0] + ox) - 0.3, min(min(sy), spot[1] + oy) - 0.3,
                      max(max(sx), spot[0] + ox + cw) + 0.3, max(max(sy), spot[1] + oy + ch) + 0.3))
    jx, jy = spot

    def free(ref, cx, cy):
        half_w, half_h = 1.75, 1.0        # 0805 couche, marge de contour comprise
        a = (cx - half_w, cy - half_h, cx + half_w, cy + half_h)
        if a[0] < x0 + 0.5 or a[1] < y0 + 0.5 or a[2] > x1 - 0.5 or a[3] > y1 - 0.5:
            return False
        return clear(a)

    # On vise la PASTILLE concernee, pas l'origine de l'empreinte : C1 doit tenir l'anode
    # du temoin, C2 doit tenir le +3V3 la ou il ARRIVE, c'est-a-dire sur la broche du
    # connecteur. Viser l'origine de J1 faisait tomber C2 au petit bonheur -- sur le
    # fx_returns il se retrouvait a 8 mm de RV1 mais a 50 mm de RV3, donc utile a personne.
    # Le +3V3 ne fait qu'alimenter des diviseurs : c'est un rail continu, ce qui compte est
    # qu'il arrive propre, pas qu'il soit soutenu au milieu de la carte.
    def pad_xy(fp, net):
        for q in fp.Pads():
            if q.GetNetname() == '/' + net:
                return pcb.ToMM(q.GetPosition().x), pcb.ToMM(q.GetPosition().y)
        raise AssertionError(f'{net} absent de {fp.GetReference()}')

    for ref, (tx, ty) in (('C1', pad_xy(led, '+5V')), ('C2', pad_xy(con, '+3V3'))):
        spot = None
        for radius in [r * 0.5 for r in range(3, 40)]:
            for angle in range(0, 360, 15):
                cx = tx + radius * math.cos(math.radians(angle))
                cy = ty + radius * math.sin(math.radians(angle))
                if free(ref, cx, cy):
                    spot = (cx, cy); break
            if spot: break
        assert spot, f'aucun emplacement libre pour {ref}'
        f = place(ref, spot[0], spot[1], 0, False)        # recto : une seule face CMS
        bb = f.GetCourtyard(pcb.F_CrtYd).BBox()
        obstacles.append((pcb.ToMM(bb.GetLeft()), pcb.ToMM(bb.GetTop()),
                          pcb.ToMM(bb.GetRight()), pcb.ToMM(bb.GetBottom())))
        print(f'   {ref} a {math.dist(spot, (tx, ty)):.1f} mm de sa cible')
    # 100 nF de curseur au ras de la broche 2 de chaque pot, R1 pres de la broche DOUT de J1 :
    # spirale sans chevauchement, hors tete de vis du light guide (r 2,2 autour de LG1).
    from place_free import Placer
    lg = (dx, dy + 6.0)
    placer = Placer(board_obj, keep_circles=[(lg[0], lg[1], 2.2)])
    pots = sorted((f for f in kept if f.GetReference().startswith('RV')), key=lambda f: int(f.GetReference()[2:]))
    for i, rv in enumerate(pots):
        cap = place(f'C{3 + i}', 0, 0, 90, False)
        wiper = next(q for q in rv.Pads() if q.GetNumber() == '2').GetPosition()
        placer.place(cap, (pcb.ToMM(wiper.x), pcb.ToMM(wiper.y) + 3.0), 90)
    r1 = place('R1', 0, 0, 0, False)
    dout = next(q for q in con.Pads() if q.GetNetname() == '/DOUT').GetPosition()
    placer.place(r1, (pcb.ToMM(dout.x), pcb.ToMM(dout.y) - 3.0), 0)

    # Plans de masse sur les DEUX faces. La carte n'a que 2 couches et une douzaine de
    # nets : le cuivre libre ne coute rien, et il sert ici a deux choses precises.
    #   - L'input_strip n'a plus qu'UNE broche de masse sur son connecteur (le 2x7 ne
    #     rentrait pas, cf. connector()). Le plan lui donne un retour de faible impedance
    #     sur toute la carte, au lieu d'une piste unique qui remonte au connecteur.
    #   - Les six lignes de potentiometre sont haute impedance et cotoient les trois
    #     lignes de statut commutees ; un plan de reference sous elles limite le couplage.
    # Priorite 0 et reliefs thermiques par defaut : les pastilles traversantes des pots
    # restent soudables a la main.
    for layer in (pcb.F_Cu, pcb.B_Cu):
        zone = pcb.ZONE(board_obj)
        zone.SetLayer(layer)
        zone.SetNet(nets['GND'])
        zone.SetIsRuleArea(False)
        zone.SetAssignedPriority(0)
        outline = zone.Outline()
        outline.NewOutline()
        for px, py in ((x0 + 0.3, y0 + 0.3), (x1 - 0.3, y0 + 0.3),
                       (x1 - 0.3, y1 - 0.3), (x0 + 0.3, y1 - 0.3)):
            outline.Append(pcb.FromMM(px), pcb.FromMM(py))
        board_obj.Add(zone)
    pcb.ZONE_FILLER(board_obj).Fill(board_obj.Zones())
    filled = sum(z.GetFilledArea() for z in board_obj.Zones()) / 1e12
    print(f'   plans de masse : 2 x {filled / 2:.0f} mm2')

    pcb.SaveBoard(str(destination), board_obj)
    print(f'{board}: PCB ecrit, {len(pmap)} composants, {len(nets)} nets')


if __name__ == '__main__':
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--board', required=True, choices=sorted(BOARDS))
    ap.add_argument('--schematic', action='store_true')
    ap.add_argument('--pcb', action='store_true')
    args = ap.parse_args()
    if args.schematic: schematic(args.board)
    if args.pcb: pcb(args.board)
