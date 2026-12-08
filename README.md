# SteamPlus — SEEWORLD Edition (C++20 Native)

[![Release v0.8.0](https://img.shields.io/badge/version-v0.8.0-8BB8E5?style=for-the-badge)](https://github.com/TakDai/SteamPlus/releases/latest)
[![Windows Installer](https://img.shields.io/badge/Telecharger_l'Installateur_Windows-.exe-8BD8A9?style=for-the-badge&logo=windows)](https://github.com/TakDai/SteamPlus/releases/latest/download/SteamPlus-Setup-0.8.0.exe)
[![Windows Portable](https://img.shields.io/badge/Version_Portable-.zip-ACDAEC?style=for-the-badge)](https://github.com/TakDai/SteamPlus/releases/latest/download/SteamPlus-Portable-Windows-x64.zip)
[![Linux x64](https://img.shields.io/badge/Linux_x64-.tar.gz-C4ACEC?style=for-the-badge&logo=linux)](https://github.com/TakDai/SteamPlus/releases/latest/download/SteamPlus-Linux-x64.tar.gz)

Suite native **C++20** tout-en-un pour Steam (Dear ImGui + ImPlot + GLFW/OpenGL3 + libcurl + OpenSSL 3 + SQLite3), habillée selon la charte graphique officielle **SEEWORLD** en thème **Sombre Pâle** (`Glacial Indifference` embarquée, contours pointillés `2px`, fenêtre native Windows 11 DWM stylisée).

## Téléchargement Direct (Windows & Linux)

- **Installateur Officiel Windows x64 (recommandé)** : [**`SteamPlus-Setup-0.8.0.exe`**](https://github.com/TakDai/SteamPlus/releases/latest/download/SteamPlus-Setup-0.8.0.exe) *(installe l'application, les icônes Menu Démarrer / Bureau et prépare le dossier utilisateur)*
- **Archive Portable Windows x64** : [`SteamPlus-Portable-Windows-x64.zip`](https://github.com/TakDai/SteamPlus/releases/latest/download/SteamPlus-Portable-Windows-x64.zip)
- **Archive Linux x64** : [`SteamPlus-Linux-x64.tar.gz`](https://github.com/TakDai/SteamPlus/releases/latest/download/SteamPlus-Linux-x64.tar.gz)

---

## Fonctionnalités Principales

1. **Connexion Steam 1-Clic (Zéro clé API, zéro cookie manuel)**
   - Scan **QR Code Steam Guard Mobile** ou connexion par **Identifiant & Mot de passe + 2FA**.
   - Récupération et rafraîchissement automatiques des jetons (`SteamID64`, `access_token`, `refresh_token`, `sessionid`, `steamLoginSecure`).

2. **Tri Automatique de la Bibliothèque Steam (A à Z + Démos / Masquage)**
   - Classement automatique de toute la bibliothèque Steam en **catégories alphabétiques de A à Z** (`0-9`, `A` → `Z`) directement dans Steam (`cloud-storage-namespace-1.json` + synchro Steam Cloud).
   - **Gestion intelligente des Démos (& Playtests/Prologues)** au choix : **catégorie dédiée `"Demos"`**, **masquage automatique dans les Jeux masqués de Steam**, ou les deux.
   - Sauvegarde automatique avant application, restauration en 1 clic et fermeture/relance propre du client Steam.

3. **Free Packages Illimités (façon SteamDB) & Activateur de Clés Intelligent**
   - **Scan illimité** de tout le catalogue gratuit Steam (**73 000+ jeux/DLC**) avec table virtualisée à 60 FPS.
   - **Mode Marathon** avec reprise automatique après chaque plafond horaire Steam (~50 licences/h) et résolution auto des vrais SubIDs.
   - **Activateur de clés en masse** avec délai anti-spam, **pause automatique sur cooldown Steam** et **réessai automatique de la même clé**.

4. **Farm Automatique de Cartes & Compléteur de Succès (Auto & Masse)**
   - **Pont IPC direct (`steamclient64.dll` / `steamclient.so`)** via `CreateInterface` : **aucune DLL externe du SDK Steamworks n'est nécessaire** ! Il suffit que ton client Steam soit ouvert sur ton PC.
   - **Farm de cartes** : scan des badges Steam, stratégie **Hybride Intelligente** (multi-idle jusqu'à 32 jeux < 2h puis solo > 2h) sans télécharger les jeux.
   - **Compléteur de succès (façon SAM)** : inspecteur par jeu (rareté mondiale, déblocage à l'unité ou 100%, reset) + **Complétion 100% de Masse** sur toute la bibliothèque avec exclusion automatique des jeux protégés VAC.

5. **Veille Quotidienne : Giveaways, Dev Keys, Bêtas & Radar Wishlist**
   - Agrégation en direct : **GamerPower**, **Reddit** (`r/FreeGamesOnSteam`, `r/FreeGameFindings`, `r/steam_giveaway`), promotions **Steam -100%**.
   - Synchronisation de ta **Wishlist Steam** + records historiques **CheapShark**.
   - **Mode Auto-Pilote 24/7** : réclame tout seul les jeux Steam `-100%` dès leur sortie et envoie une alerte sur ton **Webhook Discord**.

6. **Statistiques Utilisateur Ultra-Fines & Roulette Backlog**
   - Filtres multi-critères en temps réel (dont filtre par lettre A-Z et exclusion des Démos), backlog %, médiane, **indice de Gini**, valeur dormante, coût/heure (`€/h`), **4 graphiques interactifs ImPlot**, export CSV/JSON, vignettes GPU et **Roulette Backlog**.
