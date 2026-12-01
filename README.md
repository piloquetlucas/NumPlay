# NumPlay (édition légère)

Une seule app NumWorks avec 22 jeux, qui s'installe en moins de 1900 Ko, ne consomme rien
tant qu'on est dans le menu et limite chaque jeu à ce dont il a besoin pour rester fluide.

Fork allégé de [Mason363/NumPlay](https://github.com/Mason363/NumPlay).

## Les jeux

NumDash · Crossy Road · NumBlocks · NumDrive · Suika Game · Chrome Dino · Chess · Flappy Bird ·
Tower Blocks · Core Ball · Pac-Man · Snake · 2048 · Block Breaker · Angry Birds · Subway Surfers ·
Stickman Hook · Hill Climb Racing · PolyTrack · Dune · Among Us · Block Blast

Les crédits de chaque jeu et de ce qu'il emprunte sont dans `games/<jeu>/README.md` ; les jeux
inspirés d'un autre ne sont pas affiliés à ses auteurs.

## Ce qui change par rapport à NumPlay

- **Menu** : une grille fixe à la NumWorks (4 colonnes, la petite icône et le nom de chaque jeu ; les
  icônes font 22×22 pixels en 16 couleurs, affichées en double, `tools/make_icons.py`).
  Aucune animation, aucune capture d'écran, aucun fond animé : l'écran n'est redessiné que quand une
  touche change la sélection (et seulement les cases touchées), et entre deux appuis l'app attend dans
  la boucle d'événements de la calculatrice, processeur au repos.
- **Jeux** : chaque boucle de jeu est plafonnée (30 images/s pour la plupart) et rend le reste du temps
  au système au lieu de tourner à vide ; les menus fixes des jeux ne sont plus redessinés en boucle.
- **Taille** : les ressources des gros jeux ont été réduites (images en plus basse résolution affichées
  à l'échelle, moins de couleurs, compression plus forte, données en double retirées).
- Seule la NumWorks est visée : les portages TI, Casio et Nspire, le site NumPlay Studio, les
  versions discrètes et les autres jeux ont été retirés.

## Compiler

```bash
python3 tools/setup.py          # compilateur ARM, nwlink, paquets Python (dans ~/.numplay)
source ~/.numplay/env.sh
make -j4 NWLINK=nwlink          # build/data/NumPlay.nwa
make check NWLINK=nwlink        # taille installée (<= 1900 Ko) et RAM de chaque jeu
make test NWLINK=nwlink         # tests unitaires de chaque jeu
python3 tests/test_games.py x --numplay build/data/NumPlay.nwa   # chaque jeu lancé depuis le menu, dans l'émulateur
```

Installer : https://my.numworks.com/apps avec `build/data/NumPlay.nwa`.

## Licence

Voir `LICENSE` et `LICENSES/`.
