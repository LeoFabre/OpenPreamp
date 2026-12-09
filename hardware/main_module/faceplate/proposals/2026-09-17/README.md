# Études de façade — CMS et VU RGB

Demande du 17 septembre 2026 : explorer le layout global, adopter le CMS où pertinent et des LED RGB pour les VU. Ces études ne modifient ni les fichiers de fabrication ni les schémas existants.

Les trois propositions reprennent le générateur courant pour les entrées, les retours, l'EQ et les sorties. Elles conservent 65 potentiomètres, 4 kills et 216 segments VU (12 barres de 18). Le fond grisé indique les réserves du boîtier : 40 mm latéralement, 12 mm en haut et en bas. Les couleurs représentent un exemple programmable, pas une sélection de composants.

- **A — Continuité — direction retenue** : positions actuelles, séparation graphique des fonctions, identification des retours et des bandes. L'utilisateur a retenu A avec un bouton Master plus gros ; diamètre proposé porté de 15 à 18 mm, centre inchangé. VU RGB conservés. Master Ø18 reporté dans le générateur CAO, les labels et les rendus ; 20 tests de layout passent. La reconstruction du document Fusion reste à lancer dans Fusion. Le changement électrique CMS/RGB reste à réaliser.
- **B — Grille 2 × 2 (préférée)** : Threshold/Ratio puis Attack/Release, VU verticaux au pas de 4 mm, Level/Kill en dessous, bouton Master Ø18 mm. Espacement horizontal des réglages de compression : 20 mm pour des caps Ø13 mm. Les VU sont espacés de 7 mm : nouveau baffle nécessaire, l'ancien baffle universel de 9 mm n'est pas conservé.
- **C — Priorité au jeu** : compression en grille, VU horizontaux compacts au pas de 2,4 mm, Level Ø18 mm et kills isolés en dessous. Nécessite une nouvelle optique compacte ; les VU de sortie restent au pas existant. Les petits segments pourront être moins lisibles à distance.

PNG pour comparaison ; PDF de 480 × 176 mm pour impression à 100 %, sans ajustement, éventuellement en mosaïque. Les annotations sur les marges sont celles de l'étude, pas de la sérigraphie finale.

## Vérifications et limites

Le script vérifie le nombre de commandes et segments, l'absence de collision entre caps et leur maintien dans l'ouverture. Il ne valide pas les empreintes arrière, les accès doigts, les écrous des toggles, les baffles, les fixations, les nappes ou le routage. Les contours PCB seront calculés après sélection d'une direction. Les graphismes ne sont pas un plan de perçage.

Les potentiomètres et connecteurs imposent encore une taille minimale. Réduire les PCB demandera de revoir leur découpage et éventuellement la connectique ; le CMS seul ne suffit pas. Aucun pourcentage de réduction n'est établi.

## VU RGB : nouvelle exigence

216 segments RGB représentent 648 canaux de couleur, hors LED de statut. L'architecture MAX7219 actuelle n'est pas à reprendre telle quelle : choisir entre LED RGB avec drivers adaptés et LED intégrant leur commande, puis dimensionner alimentation, rafraîchissement, luminosité minimale, routage et diffusion. Des drivers proches des VU pourraient réduire les nappes, mais rendraient les cartes filles actives. C'est une piste, pas une décision prise.

Exemple de famille à évaluer, sans sélection de référence : [TI TLC5955](https://www.ti.com/product/TLC5955), 48 sorties à courant constant et PWM individuel. Le nombre de circuits, le multiplexage éventuel et le coût restent à étudier. Le budget RGB doit être estimé séparément du gain d'assemblage CMS.

Régénération : `MPLCONFIGDIR=/tmp/nexus-mpl python3 hardware/main_module/faceplate/proposals/2026-09-17/render_proposals.py`
