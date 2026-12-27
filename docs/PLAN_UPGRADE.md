# Plan d'upgrade : latence, sécurité, interface

Sauvegarde avant travaux : tag Git `avant-upgrade-latence`.

## Règles non négociables

1. Aucun réglage de souris n'est lu ni écrit (vitesse, « Améliorer la précision du pointeur », courbes).
2. Un réglage déjà optimisé avant la session n'est jamais touché, ni au lancement ni à l'arrêt.
3. Chaque réglage modifié revient à sa valeur d'avant la session. Si l'utilisateur le change entre-temps, son choix gagne.
4. Rien n'est injecté dans Fortnite, aucun fichier du jeu n'est modifié, l'anti-triche n'est jamais ouvert.
5. Aucun gain en ms n'est affiché s'il n'a pas été mesuré.
6. Code en style Allman.

## Lot 1 : ne plus rien casser

- Le scan devient informatif : il n'écrase plus les réglages à l'arrêt.
- Un changement externe est respecté au lieu de bloquer Nebula.
- Restauration à l'arrêt de Windows, journal écrit sur disque de façon sûre, une seule récupération à la fois.
- Jamais de redémarrage de la carte réseau pendant une partie.

## Lot 2 : coût proche de zéro en jeu

- Pas de rendu quand Fortnite est au premier plan.
- Analyse des processus au démarrage puis seulement hors du jeu.
- Aucun handle avec droit d'écriture gardé ouvert sur Fortnite.
- Navigateur visible ou audible jamais ralenti.

## Lot 3 : latence clavier et clics

- Réglages retenus d'après des sources vérifiables, avec leur niveau de preuve.
- Bilan latence en lecture seule : fréquence d'écran, polling rate, alimentation, captures.

## Lot 4 : interface

- Cartes arrondies, jauge, courbes CPU/GPU, une phrase simple par réglage.
- Étiquette « Déjà optimisé » pour ce que Nebula ne touchera pas.
- Plus de scintillement, redimensionnement correct, console remise en état à la sortie.
