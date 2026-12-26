# Publier Panacée pour Debian 13 et Ubuntu 26.04

La [release GitHub](https://github.com/alex31/panacee/releases/latest) regroupe quatre fichiers, deux par distribution. Le paquet `panacee` contient les exécutables, le lanceur, l’icône, les manuels et les connecteurs. `panacee-data` contient les modèles, les lexiques, les règles et la base SQLite française. APT impose que les deux paquets aient exactement la même version.

| Système de compilation et d’installation | Révision de la version 0.1.1 | Dossier produit |
|---|---|---|
| Debian 13 stable (Trixie) | `0.1.1-1.debian13` | `dist/0.1.1-1.debian13/` |
| Ubuntu 26.04 LTS (Resolute) | `0.1.1-0ubuntu1` | `dist/0.1.1-0ubuntu1/` |

Les noms suivent la [convention Debian](https://www.debian.org/doc/debian-policy/ch-controlfields.html#source) et la même séparation que [Stellarium sur Ubuntu](https://packages.ubuntu.com/resolute/stellarium). Le tiret appartient au nom du paquet. Dans les noms des fichiers, le souligné sépare le nom, la version et l’architecture. Le suffixe `all` désigne des données communes aux architectures prises en charge.

## Préparer le poste de publication

Préparer un environnement amd64 pour chaque distribution, sur machine, en conteneur ou en machine virtuelle. Les compilateurs, les bibliothèques Qt et les dépendances calculées par `dpkg-shlibdeps` proviennent de la distribution cible. Les deux environnements doivent utiliser le même commit de `main`, la même base de dictionnaires et le même XPI Firefox signé. Les commandes suivantes s’exécutent dans chacun d’eux.

```bash
sudo apt install build-essential cmake ninja-build qt6-base-dev qt6-qpa-plugins \
    libqt6sql6-sqlite python3-grammalecte debhelper dpkg-dev fakeroot lintian \
    desktop-file-utils git curl unzip bzip2 ssh-askpass-gnome sudo fonts-dejavu-core
cmake -S . -B build -G Ninja
cmake --build build --parallel 6
```

Deux fichiers sont apportés en dehors de Git. Ils doivent être présents **avant** de lancer la construction de la release.

### Base de dictionnaires

La base se trouve dans `data/dico/dictionnaire.sqlite`. Pour la fabriquer depuis les sources publiques, exécuter la commande suivante.

```bash
outils/dictionnaire/construire.sh /un/dossier/de/travail build
```

La base dépasse la [limite de taille des fichiers GitHub](https://docs.github.com/en/repositories/working-with-files/managing-large-files/about-large-files-on-github). Elle est distribuée dans `panacee-data`. La construction vérifie l’intégrité de SQLite, le format, le nombre d’articles et la lecture d’une entrée compressée à partir d’un pluriel.

### Extension Firefox signée

L’archive produite dans `build/` sert aux essais. Pour l’installation permanente, utiliser la [signature Mozilla pour une diffusion autonome](https://extensionworkshop.com/documentation/publish/self-distribution/).

1. Si le connecteur change, augmenter la version de `connecteurs/firefox/manifest.json` puis recompiler la cible `extension-firefox`. Conserver l’identifiant `connecteur-firefox@panacee`.
2. Envoyer `build/panacee-firefox.xpi` sur le [portail des développeurs Mozilla](https://addons.mozilla.org/developers/addon/submit/distribution/) pour une diffusion par vos propres moyens.
3. Déposer le XPI retourné par Mozilla dans `dist/signatures/panacee-firefox.xpi` ou définir `PANACEE_FIREFOX_XPI` avec son chemin absolu. Une nouvelle version de Panacée ne nécessite pas de refaire signer un connecteur inchangé.

Le [contrôle du contenu](../outils/release/verifier_xpi.py) exige la présence des fichiers de signature, compare le manifeste avec les sources et vérifie les scripts et l’icône octet par octet. Firefox contrôle l’authenticité de la signature à l’installation. Le test du paquet compare l’archive installée avec l’original signé. Le XPI Thunderbird est construit à partir des sources, avec l’identifiant `connecteur-thunderbird@panacee`.

Pour reprendre ces deux ressources d’une précédente version compatible, après vérification de ses empreintes, utiliser par exemple les commandes suivantes depuis le dépôt.

```bash
mkdir -p data/dico dist/signatures
extraction=$(mktemp -d)
dpkg-deb -x /chemin/panacee-data_0.1.0-0ubuntu1_all.deb "$extraction"
dpkg-deb -x /chemin/panacee_0.1.0-0ubuntu1_amd64.deb "$extraction"
cp "$extraction/usr/share/panacee/dico/dictionnaire.sqlite" data/dico/
cp "$extraction/usr/share/panacee/panacee-firefox.xpi" dist/signatures/
```

## Préparer une version

- Mettre à jour la version `X.Y.Z` dans [CMakeLists.txt](../CMakeLists.txt) et la première entrée de [debian/changelog](../debian/changelog), au format `X.Y.Z-0ubuntuN`. Le [calcul des versions](../outils/release/versions.sh) produit aussi `X.Y.Z-N.debian13`. Une nouvelle publication utilise une nouvelle version amont et une étiquette Git `vX.Y.Z`.
- Mettre à jour le README, commiter les changements et vérifier que `main` contient uniquement ce qui doit être public.
- Exécuter le [script de construction](../outils/release/construire.sh) en tant qu’utilisateur ordinaire une fois sous Debian 13 et une fois sous Ubuntu 26.04.

```bash
outils/release/construire.sh
```

Le script extrait le commit courant dans un répertoire temporaire, ajoute la base et passe le XPI signé à debhelper. Il appelle `dpkg-buildpackage`, exécute les tests CTest et [vérifie les deux paquets](../tests/paquets/essai.sh). Lintian et la simulation APT sont suivis d’une installation et d’une désinstallation dans une racine dpkg temporaire avec fakeroot. Les dépendances du poste sont reprises dans ce registre privé. Un contrôle bilingue vérifie la correction locale sans clé d’API. Les paquets du poste ne sont pas modifiés.

Le script lit `/etc/os-release`. Sous Debian, il adapte la version et la distribution du changelog dans la copie temporaire. Par défaut, la compilation utilise six tâches parallèles. Pour changer ce nombre, définir `PANACEE_JOBS`.

Réunir les deux dossiers produits dans le répertoire `dist/` du dépôt qui servira à la publication. Chacun doit contenir les deux `.deb`, `COMMIT` et `SHA256SUMS`. Conserver les noms d’origine. La commande suivante copie le lot Debian sur le poste Ubuntu lorsque le dépôt Debian y est monté sous `/mnt/trixie/panacee/`.

```bash
cp -a /mnt/trixie/panacee/dist/0.1.1-1.debian13 dist/
```

Pour tester les XPI réellement livrés, décompresser le paquet applicatif dans un dossier vide puis lancer les essais dans des profils jetables. Ils utilisent les versions en paquets de Firefox et Thunderbird.

```bash
extraction=$(mktemp -d)
dpkg-deb -x dist/0.1.1-0ubuntu1/panacee_0.1.1-0ubuntu1_amd64.deb "$extraction"
python3 tests/firefox/essai.py "$extraction/usr/share/panacee/panacee-firefox.xpi" build/hote-essai --permanent
python3 tests/thunderbird/essai.py "$extraction/usr/share/panacee/panacee-thunderbird.xpi" build/hote-essai --permanent
```

## Vérifier et publier

Lancer d’abord la vérification locale. La commande affiche les notes et les empreintes sans contacter GitHub.

```bash
outils/release/publier.sh
```

Pour publier, il faut un accès en écriture à `alex31/panacee` et une session GitHub CLI (`gh`) authentifiée. La commande suivante envoie la branche `main` et l’étiquette de version vers `origin`.

```bash
outils/release/publier.sh --publier
```

Le script vérifie les commits des deux lots, les noms, les métadonnées Debian, les dépendances exactes et les empreintes. Il écrit les notes et les empreintes réunies dans `dist/vX.Y.Z/`. Il refuse de remplacer une release existante. Il crée un brouillon, envoie les quatre paquets, les télécharge de nouveau et vérifie leurs empreintes avant publication. GitHub ajoute ses archives de sources. Si l’envoi s’interrompt, inspecter le brouillon avant toute nouvelle tentative.

La [visibilité GitHub](https://docs.github.com/en/repositories/creating-and-managing-repositories/about-repositories#about-repository-visibility) s’applique au dépôt entier. Le script ne pousse aucune autre branche. Tout commit intégré à `main` fait partie de son historique public.

## Mise à jour depuis l’application

Panacée consulte [la dernière release stable](https://docs.github.com/en/rest/releases/releases#get-the-latest-release) en arrière-plan. La date de vérification et le numéro de version sont conservés 24 heures pour la version exécutée, la distribution et l’architecture. Le bouton **Mettre à jour…** reste masqué si la version est à jour, si la vérification échoue ou si les deux paquets compatibles manquent. Le menu **Aide** permet de désactiver ce contrôle ou de le relancer immédiatement.

Un clic sur le bouton vérifie de nouveau la publication avant de proposer le téléchargement. La distribution et l’architecture déterminent la paire à installer, y compris pour le paquet `all`. Une révision différente ou un paquet manquant empêche l’installation. La version 0.1.0 déjà distribuée reconnaît les noms Ubuntu et ignore les noms Debian.

Après confirmation, Panacée télécharge les deux paquets dans un répertoire temporaire privé. Il contrôle leur taille, leur [empreinte SHA-256 fournie par GitHub](https://docs.github.com/en/rest/releases/assets#get-a-release-asset), leur nom, leur architecture et leur version Debian. Ces contrôles reposent sur la confiance accordée au dépôt GitHub et à HTTPS. Ils ne constituent pas une signature indépendante du mainteneur.

La commande [sudo --askpass](https://manpages.ubuntu.com/manpages/resolute/man8/sudo-rs.8.html) appelle l’assistant graphique du système. Panacée ne lit jamais le mot de passe. Seul APT reçoit les privilèges nécessaires pour installer les paquets. La demande interdit les suppressions de paquets. Le document reste ouvert après l’opération.
