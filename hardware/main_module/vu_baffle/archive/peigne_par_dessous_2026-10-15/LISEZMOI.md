# Sauvegarde : peigne enfilé par le dessous (état au 15 octobre 2026)

Copie du baffle VU tel qu'il était avant le passage au **peigne retourné** (plaque blanche en haut, sous la
tôle ; doublures sans encoche qui s'arrêtent au-dessus des LED). Ici : plaque blanche sur le PCB, doublures
évidées au pied pour laisser passer la WS2812B-2020 (encoche de 2,5 mm, toit à 1,2 mm).

Abandonné sur la remarque de Clément (imprimeur) : la LED touche la doublure dans l'encoche (thermique), et le
toit d'encoche d'une seule ligne est délicat à imprimer sur une pièce déjà très fine.

Les STL/STEP de ce dossier sont imprimables tels quels. Le `gen_vu_baffle.py` copié ici lit les PARAMS
**actuels** de la façade : pour régénérer exactement cet état, repartir du tag git
`vu-baffle-peigne-dessous` (`git checkout vu-baffle-peigne-dessous -- hardware/main_module`).
