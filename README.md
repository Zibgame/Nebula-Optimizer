# Nebula Optimizer

Optimiseur Windows léger pour Fortnite, dans un terminal. Il applique ses
réglages avant la partie et remet les vôtres à la fin.

## Utilisation

1. Lancez `Nebula-Optimizer.exe` et acceptez la demande administrateur.
2. Créez un profil avec l'exe de votre jeu, puis choisissez **Optimiser et jouer**.
   Si le jeu est déjà ouvert, Nebula s'y attache tout seul après une première analyse du PC.
3. Quand le jeu se ferme, vos réglages reviennent.

Seul `Nebula-Optimizer.exe` est nécessaire. Windows 10 (19041) ou 11, 64 bits.

| Touche | Action |
|---|---|
| Haut / Bas | Choisir un réglage |
| Gauche / Droite | Changer de catégorie |
| Entrée | Activer ou couper |
| + / - | Changer une valeur |
| Tab | Menu d'actions (mesure, test A/B, garder, réduire, arrêter) |
| S | Garder un réglage après la session |
| M | Réduire près de l'horloge |
| Q | Arrêter et restaurer |

## Ce que Nebula garantit

- **Souris :** la vitesse du pointeur et « Améliorer la précision du pointeur » ne sont ni lues ni modifiées. Un test automatique bloque tout ajout de ce type.
- **Déjà optimisé :** un réglage déjà bon avant la session n'est jamais touché, ni au lancement ni à l'arrêt.
- **Retour arrière :** chaque valeur modifiée est notée sur disque avant d'être changée. Elle revient à la valeur d'avant la session.
- **Votre choix gagne :** si vous changez un réglage pendant la session, Nebula le laisse.
- **Plantage :** un second processus remet les réglages si Nebula s'arrête brutalement. Après une coupure de courant, c'est fait au prochain lancement.
- **Anti-triche :** aucune injection, aucun fichier du jeu modifié, aucun accès à l'anti-triche.
- **En partie :** aucun affichage ni analyse quand le jeu est au premier plan. La carte réseau n'est jamais redémarrée pendant que le jeu tourne.

## Outils en lecture seule

- **Bilan latence :** fréquence des écrans, Touches filtres, veille USB, Mode Jeu, réseau, captures ouvertes.
- **Test souris :** polling rate réel et doubles clics suspects. Il mesure des intervalles, pas le délai complet du clic à l'écran.
- **Test A/B :** cinq mesures sans puis cinq avec les réglages, pendant une vraie partie.

Aucun gain en FPS ou en millisecondes n'est promis. Les réglages sans preuve
solide sont coupés par défaut et l'interface le dit.

## Fichiers

Tout est dans `%LOCALAPPDATA%\NebulaOptimizer` : profils, choix (`tweaks.json`),
réglages gardés (`saved.json`), dernière analyse (`baseline.json`, informative)
et journal de récupération (`session-journal.json`).

## Compiler

Avec MSYS2/MinGW (`g++`, `windres`, `mingw32-make`) :

```powershell
mingw32-make
```

```powershell
mingw32-make test
```

Détails : [réglages](docs/OPTIMIZATIONS.md), [restauration](docs/RESTORATION.md), [plan de l'upgrade](docs/PLAN_UPGRADE.md).
