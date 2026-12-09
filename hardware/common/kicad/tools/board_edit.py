#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Retrait d'elements de carte qui ne corrompt pas la memoire de KiCad.

    from board_edit import remove

    remove(bd, piste)        # au lieu de bd.Remove(piste)

⚠️ POURQUOI CE MODULE EXISTE. `bd.Remove(item)` DETACHE l'element de la carte et en rend la
propriete au proxy Python. Quand le ramasse-miettes libere ce proxy, il DETRUIT l'objet C++
-- alors que la carte et sa connectivite gardent des pointeurs dessus. Le tas est corrompu,
et ce qui tombe en premier est la table de types de SWIG :

    bd.GetTracks()
    TypeError: 'swig_runtime_data5.SwigPyObject' object is not iterable

Le symptome n'a aucun rapport visible avec la cause, il apparait a un retrait ARBITRAIRE et
non au premier, et il frappe ensuite TOUT le processus -- meme un pcbnew.LoadBoard() neuf
revient casse. C'est ce qui avait fait croire a un quota (« SWIG meurt au bout d'une
centaine d'operations ») et pousse stitch_power_motherboard.py dans un processus separe.
Mesure : 48 retraits suffisaient a tuer le processus ; en gardant les proxies en vie, 626
retraits passent sans une erreur.

Le remede tient en une ligne : ne jamais laisser mourir le proxy d'un element retire. On les
garde donc tous ici jusqu'a la fin du processus. Ils ne coutent que de la memoire, et bien
moins que le rechargement d'une carte.
"""

# Les proxies des elements retires. NE PAS VIDER : c'est tout le mecanisme.
_LIMBO = []


def remove(bd, item):
    """Retire l'element de la carte et met son proxy a l'abri du ramasse-miettes."""
    bd.Remove(item)
    _LIMBO.append(item)


def removed_count():
    return len(_LIMBO)
