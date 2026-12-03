# SteamVault (C++20 Native)

Application desktop native en **C++20** (Dear ImGui + ImPlot + GLFW/OpenGL3 + libcurl + SQLite3) réunissant tous les outils avancés pour gérer et optimiser un compte Steam.

## Fonctionnalités

1. **Free Packages (façon SteamDB) & Activation de Clés en Masse**
   - Découverte des jeux et packages gratuits via le Steam Store.
   - Import direct de listes de SubIDs ou exports JSON SteamDB (`https://steamdb.info/freepackages/?no_filters=1`).
   - Filtrage automatique des jeux déjà possédés dans la bibliothèque.
   - Claim automatique par batch avec gestion du rate-limit Steam (~50 licences/heure), délais configurables et historique persistant SQLite.
   - **Activation de clés Steam en masse** : collez n'importe quel texte (email, Discord, liste de dev keys), extraction regex et dédoublonnage automatiques (`XXXXX-XXXXX-XXXXX`), puis activation via Steam Store.

2. **Veille Quotidienne : Jeux Gratuits, Giveaways, Dev Keys & Bêtas**
   - Agrégation multi-sources en direct :
     - **GamerPower API** (jeux gratuits, bêtas fermées, accès anticipés, DLC/loot)
     - **Reddit JSON** (`r/FreeGamesOnSteam`, `r/FreeGameFindings`, `r/steam_giveaway`)
     - **Promotions Steam -100%** (jeux payants temporairement gratuits à vie)
   - Classification automatique (`Dev Key / Beta`, `Gratuit à vie`, `Giveaway`, `DLC / Loot`, `Week-end gratuit`).
   - Formulaire d'ajout manuel pour référencer vos propres Dev Keys / Bêtas avec suivi favori, statut récupéré et activation en 1 clic.

3. **Statistiques Utilisateur Ultra-Détaillées & Filtres Avancés**
   - Synchronisation de la bibliothèque complète (`IPlayerService/GetOwnedGames/v1`), enrichissement des métadonnées (genres, catégories, prix, Metacritic, année de sortie, cartes à échanger) et succès.
   - Filtres multi-critères combinables en temps réel : recherche texte, genre, catégorie, tranche d'heures min/max, non joués / joués, gratuits / payants, avec cartes, 100% parfaits, Metacritic minimum, complétion minimum, tri multi-colonnes.
   - Calculs avancés sur le sous-ensemble filtré : backlog (%), temps moyen & médian, **indice de Gini** (concentration du temps de jeu), valeur estimée, valeur dormante, coût par heure (`€/h`), complétion moyenne des succès.
   - **4 graphiques interactifs ImPlot** : répartition par tranches d'heures, Top genres par heures, distribution par année de sortie, Top 10 jeux les plus joués.
   - Export **CSV** et **JSON**.

4. **Farm Automatique de Cartes Steam**
   - Scan automatique des pages de badges Steam pour détecter exactement le nombre de cartes restantes par jeu.
   - **Idler natif C++ (`steamvault-idler`)** : lance un processus léger par AppID (sans télécharger le jeu) qui se connecte au client Steam local via `libsteam_api.so` / `steam_api64.dll`.
   - **Stratégie Hybride Intelligente** (façon ArchiSteamFarm / Idle Master) : multi-idle jusqu'à 32 jeux en parallèle pour passer rapidement le cap des 2 heures, puis solo-idle sur les jeux > 2h pour maximiser la vitesse de drop, avec scan périodique automatique et blacklist par jeu.

## Compilation

### Linux (Ubuntu / Debian)
```bash
sudo apt-get install build-essential cmake ninja-build libcurl4-openssl-dev libglfw3-dev libgl1-mesa-dev libsqlite3-dev
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
./build/SteamVault
```

### Windows (Visual Studio / MSVC + vcpkg)
```powershell
vcpkg install curl sqlite3 glfw3
cmake -B build -DCMAKE_TOOLCHAIN_FILE=[vcpkg-root]/scripts/buildsystems/vcpkg.cmake
cmake --build build --config Release
.\build\Release\SteamVault.exe
```

## Configuration Steam

Dans l'onglet **Paramètres & Compte** :
1. **Steam Web API Key** : disponible sur `https://steamcommunity.com/dev/apikey` + votre `SteamID64` (ou résolveur de pseudo intégré).
2. **Cookies de session** (`sessionid` et `steamLoginSecure` depuis `store.steampowered.com` -> F12 -> Application -> Cookies) : nécessaires pour le claim automatique des free packages, l'activation de clés et le scan des badges.
3. **Mode Démo** : un bouton **Charger Données Démo** permet de tester immédiatement tous les graphiques, filtres, giveaways et le farmer avant même de connecter votre compte.
