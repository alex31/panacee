# Panacée

**Correcteur de français et d’anglais pour Linux, avec dictionnaires français hors ligne.**

[Télécharger pour Debian 13 ou Ubuntu 26.04](https://github.com/alex31/panacee/releases/latest) · [Connecteurs](#connecteurs) · [Performances](#performances) · [Compiler](#compiler)

## Pourquoi Panacée ?

Relire un courriel dans Thunderbird, un rapport dans LibreOffice ou un message dans Firefox
devrait être aussi simple que de corriger un fichier texte. Panacée permet de retrouver
les mêmes suggestions et les mêmes raccourcis dans ces applications, tout en gardant
la main sur chaque modification.

La correction locale fonctionne **sans abonnement, sans clé d’API et sans licence Antidote**.
Le texte reste sur l’ordinateur. Panacée détecte la langue phrase par phrase et peut donc
traiter un document bilingue. Le moteur intégré est écrit en C++ avec Qt 6. Grammalecte
le complète pour le français.

**Ce logiciel a été vibecodé.** Le développement s’est fait par *vibe coding*, avec l’aide
d’assistants de programmation à base d’IA. L’IA a servi à écrire du code et des tests.
À l’usage, l’appel à un modèle distant est facultatif. Le projet est encore jeune et
les suggestions méritent une relecture.

![Panacée propose deux accords en français et un accord en anglais dans le même texte](docs/panacee.png)

## Installer sur Debian 13 stable ou Ubuntu 26.04 LTS

Sur un PC Intel ou AMD 64 bits (`amd64`), ouvrez la [dernière version](https://github.com/alex31/panacee/releases/latest).
Elle contient quatre fichiers `.deb`. Téléchargez **les deux fichiers de votre
distribution** et placez-les ensemble dans un dossier vide.

| Distribution | Application et connecteurs | Données linguistiques |
|---|---|---|
| Debian 13 « Trixie » | `panacee_…debian13_amd64.deb` | `panacee-data_…debian13_all.deb` |
| Ubuntu 26.04 LTS | `panacee_…ubuntu1_amd64.deb` | `panacee-data_…ubuntu1_all.deb` |

Le paquet `panacee-data` contient les lexiques, les modèles, les règles et plus de
515 000 articles français. Même avec le suffixe `all`, prenez la même révision que
pour l’application. Ouvrez un terminal dans ce dossier et lancez la commande adaptée.

**Debian 13**

```bash
sudo apt install ./panacee-data_*debian13_all.deb ./panacee_*debian13_amd64.deb
```

**Ubuntu 26.04**

```bash
sudo apt install ./panacee-data_*ubuntu*_all.deb ./panacee_*ubuntu*_amd64.deb
```

APT installe aussi les dépendances, dont Grammalecte et le pilote SQLite de Qt.
Lancez `panacee` ou ouvrez le menu des applications. Pour désinstaller le logiciel et les
données, utilisez `sudo apt remove panacee panacee-data`.

Si une ancienne installation dans `~/.local` est toujours présente, `type -a panacee`
permet de repérer les deux exécutables. Lancez `/usr/bin/panacee` pour ouvrir la version
du paquet et réactivez les connecteurs si le chemin a changé.

### Mettre à jour

Panacée vérifie en arrière-plan la dernière version stable sur GitHub. Le résultat
est conservé 24 heures entre les ouvertures de l’application. Aucun texte du document
n’est envoyé. Pour désactiver cette consultation, décochez **Aide → Vérifier
automatiquement les mises à jour**. Pour lancer une vérification immédiate, utilisez
**Aide → Rechercher des mises à jour…**.

1. Le bouton **Mettre à jour…** apparaît en bas à droite uniquement si une version
   plus récente propose les deux paquets adaptés à votre distribution et à votre
   architecture.
2. Cliquez sur ce bouton, vérifiez le numéro de version et la taille du téléchargement
   puis choisissez **Télécharger et installer**.
3. Panacée contrôle les deux paquets et leurs empreintes SHA-256 publiées sur GitHub.
   `sudo` demande votre mot de passe administrateur via l’assistant graphique du système
   et lance APT. Panacée ne reçoit et ne conserve pas le mot de passe.
4. Après l’installation, enregistrez le travail en cours et relancez `/usr/bin/panacee`.
   Les copies présentes dans `~/.local/bin` ou dans un dossier de compilation restent inchangées.

Vous pouvez toujours installer une mise à jour avec la même commande APT que pour
la première installation. Les extensions déjà ajoutées dans Firefox et Thunderbird
sont des copies gérées par ces applications. Installez le nouveau XPI si sa version
a changé.

## Première correction

1. Collez du texte ou ouvrez un fichier avec **Ctrl+O**. Pour vérifier seulement un passage,
   sélectionnez-le avant de lancer la correction.
2. Cliquez sur **Corriger en local**. Un trait rouge ondulé souligne chaque faute détectée.
   La correction proposée apparaît juste à côté, dans un cadre vert. À ce stade, le texte
   reste intact. **Modifier le texte** permet de reprendre la saisie.
3. Choisissez **Tout accepter** pour appliquer les corrections en une fois ou **Passer en revue**
   pour les examiner une par une. Vous pouvez aussi cliquer directement sur un mot souligné,
   son cadre ou une ligne de la liste de droite pour lire l’explication.
4. En relecture, choisissez **Corriger** ou **Ignorer**. Dans l’exemple ci-dessous, Panacée
   propose deux fois de remplacer « envoyé » par « envoyées ». **Corriger les 2 occurrences**
   applique ces deux accords et laisse la phrase anglaise à examiner. La **Vue d’ensemble**
   permet de revoir les propositions restantes.
5. **Ctrl+Z** annule la dernière action, y compris un groupe entier. Enregistrez le fichier,
   choisissez **Copier et fermer** ou renvoyez le texte à l’application d’origine.

![La bulle explique l’accord et permet de corriger une ou deux occurrences](docs/relecture.png)

Les corrections groupées respectent la sélection et la famille choisie à gauche. Seules
les occurrences signalées avec la même graphie, la même catégorie et la même correction
sont regroupées. Les remarques sans solution restent à examiner. Pour accepter les
suggestions de style en groupe, sélectionnez explicitement **Style**.

```bash
panacee lettre.txt
panacee --presse-papiers --corriger
panacee --dictionnaire chevaux
```

### Choisir le moteur

- **Corriger en local** est le choix par défaut à chaque ouverture. Sur une compilation
  personnelle, si Grammalecte manque, Panacée signale son absence et conserve son moteur intégré.
- **Corriger avec l’IA** envoie le texte à OpenAI. Cette option nécessite une clé d’API
  et peut entraîner une facturation. Une directive comme « reformule plus poliment »
  lance une réécriture par IA. Vous pouvez lire la proposition avant de cliquer sur **Adopter**.

Le bouton en gras indique quel moteur **Ctrl+K** ou **F7** relancera. Pour configurer
l’IA, ouvrez **Édition → Réglages**. L’application et l’outil en ligne de commande utilisent
la même clé, enregistrée en clair dans `~/.config/panacee/openai.key` avec des droits
réservés à votre compte.

### Raccourcis

Ouvrez **Aide → Aide de Panacée** ou appuyez sur **F1** pour consulter le guide
hors ligne sans quitter votre texte. Les rubriques **Raccourcis clavier** et
**Clics de souris** sont aussi accessibles directement dans ce menu. Dans l’aide,
**Ctrl+F** recherche un mot ou une combinaison de touches dans toutes les rubriques.

| Raccourci | Action |
|---|---|
| F1 | Ouvrir le guide du correcteur ou l’aide des dictionnaires |
| Ctrl+K ou F7 | Corriger avec le moteur actif ou arrêter le traitement |
| Ctrl+Entrée | Accepter la suggestion en cours de relecture |
| Ctrl+I | Ignorer la suggestion |
| Ctrl+D | Ajouter un mot au dictionnaire personnel |
| Ctrl+T | Activer la typographie et le style en français |
| Ctrl+Maj+D | Rechercher un mot dans les dictionnaires |
| Alt+↑ ou Alt+↓ | Ouvrir la relecture ou passer à la faute précédente ou suivante |
| Échap | Revenir à la vue d’ensemble depuis la relecture, puis au texte |
| Ctrl+Maj+Entrée | Accepter les corrections du groupe affiché |
| Ctrl+Z | Annuler la dernière modification |
| Ctrl+Maj+C | Copier et fermer |

## Dictionnaires

Placez le curseur sur un mot ou sélectionnez-le, puis appuyez sur **Ctrl+Maj+D**.
La recherche accepte les formes conjuguées, les pluriels et les mots sans accents.
Elle donne accès aux définitions, aux synonymes, aux conjugaisons et aux associations
fréquentes entre mots, classées par logDice. Les articles sont consultables hors ligne.

Utilisez **Alt+1** à **Alt+4** pour changer d’onglet, **Alt+←** et **Alt+→** pour revenir
aux mots précédents ou suivants, **Ctrl+L** pour la recherche et **Échap** pour fermer.

## Connecteurs

| Application | Raccourci | Texte relu |
|---|---|---|
| [Firefox](#firefox) | Ctrl+Maj+F7 | Sélection ou champ de texte de la page |
| [Thunderbird](#thunderbird) | Ctrl+Maj+F7 | Message en cours de rédaction, hors citations et signature |
| [LibreOffice](#libreoffice) | Ctrl+Maj+F7 | Sélection, document ou feuille active selon l’application |
| [WordCraft](#wordcraft) | Meta+K sous KDE | Sélection ou document ouvert |
| [Claws Mail](#claws-mail) | Ctrl+Maj+X | Message confié à l’éditeur externe |

> [!IMPORTANT]
> Sur Ubuntu, les connecteurs de **Firefox et Thunderbird** fonctionnent avec les
> **versions installées en paquets `.deb`**. Les versions **Snap ne sont pas prises en charge**.
> Si vous utilisez Snap, sauvegardez votre profil avant la migration, en particulier les
> messages locaux de Thunderbird. Suivez le guide correspondant à votre application.
>
> - [Firefox — passer de Snap au paquet DEB et importer son profil, par Mozilla](https://support.mozilla.org/fr/kb/manually-install-firefox-linux)
> - [Thunderbird — remplacer Snap par un paquet DEB sous Ubuntu 26.04, par UbuntuHandbook (anglais)](https://ubuntuhandbook.org/index.php/2024/03/install-thunderbird-deb-ubuntu-2404/)

**Si Panacée change de dossier, gardez les XPI installés.** Les extensions Firefox
et Thunderbird appellent le connecteur par son nom. Si `panacee-connecteur` a changé
de chemin, ouvrez la nouvelle version de Panacée et choisissez **Édition → Réglages →
Firefox et Thunderbird → Activer**. Cette seule opération met à jour le chemin des deux
extensions dans `~/.mozilla/native-messaging-hosts/panacee.json`.

Les paquets Debian et Ubuntu placent les extensions dans `/usr/share/panacee/`.
Pour une compilation depuis les sources, elles se trouvent dans `build/`.

### Firefox

1. Dans Panacée, choisissez **Édition → Réglages → Firefox et Thunderbird → Activer**.
2. Dans Firefox installé en paquet `.deb`, ouvrez `about:addons`. Dans le menu de la
   roue dentée, choisissez **Installer un module depuis un fichier…**.
3. Sélectionnez **`/usr/share/panacee/panacee-firefox.xpi`** et confirmez les autorisations.
   Le fichier fourni dans le paquet `panacee` est signé par Mozilla et reste installé
   après la fermeture du navigateur.

Placez le curseur dans un champ, puis cliquez sur l’icône de Panacée ou pressez
**Ctrl+Maj+F7**. Si vous avez sélectionné du texte, seule cette partie est vérifiée.
**Remplacer dans Firefox** renvoie le résultat dans la page.

**Si rien ne s’ouvre**, ou si l’extension annonce que Panacée n’a pas démarré, Firefox est
peut-être enfermé dans un profil AppArmor. Certains paquets, comme celui du PPA Mozilla Team
pour Firefox 162.0.3, activent le leur lors d’une mise à jour. La commande suivante affiche
alors des refus.

```bash
journalctl -k | grep 'DENIED.*panacee-connecteur'
```

Sous Ubuntu 26.04, ces deux commandes désactivent ce profil et rétablissent celui
d’Ubuntu. Firefox garde son propre bac à sable, mais perd cette protection supplémentaire.

```bash
sudo ln -s /etc/apparmor.d/usr.bin.firefox /etc/apparmor.d/disable/
sudo apparmor_parser -r /etc/apparmor.d/firefox
```

L’extension n’intervient que sur demande. Elle ignore les champs de mot de passe et
les citations. Les cadres d’un autre site et certains éditeurs comme Google Docs
ne sont pas pris en charge.

Le XPI produit par une compilation depuis les sources est destiné aux essais.
Chargez `build/panacee-firefox.xpi` avec **Charger un module complémentaire temporaire**
dans `about:debugging#/runtime/this-firefox`. Le [guide de publication](docs/publication.md)
détaille la signature pour une installation permanente.

### Thunderbird

1. Activez le même réglage **Firefox et Thunderbird** dans Panacée si nécessaire.
2. Dans Thunderbird installé en paquet `.deb`, ouvrez **Modules complémentaires et thèmes**.
3. Dans le menu de la roue dentée, choisissez **Installer un module depuis un fichier…**
   et sélectionnez **`/usr/share/panacee/panacee-thunderbird.xpi`**.

Dans la fenêtre de rédaction, cliquez sur le bouton **Panacée**, utilisez le menu
contextuel ou pressez **Ctrl+Maj+F7**. Les citations, les messages transférés et
la signature sont laissés de côté. La mise en forme est conservée et **Ctrl+Z** annule
les modifications. L’installation permanente du XPI fourni a été testée sur Thunderbird 153.

Le [script de migration de Thunderbird](outils/thunderbird-sans-snap.sh) reste disponible
dans les sources. Lisez-le avant de l’utiliser, car il modifie les dépôts APT de votre machine.

### LibreOffice

Sous Ubuntu, les versions en paquets utilisent le module `python3-uno` pour ce connecteur.
Fermez LibreOffice, puis dans Panacée **Édition > Réglages > LibreOffice > Activer**. S'il y a
plusieurs versions installées, l'extension vaut pour toutes celles qui partagent le même profil.

Dans Writer, Calc, Impress et Draw : menu ou barre d'outils **Panacée**, ou Ctrl+Maj+F7.
S'il y a une sélection, elle seule est vérifiée ; sinon tout le document, ou la feuille
active dans Calc. La mise en forme, les liens, les notes et le suivi des modifications sont
gardés, et un seul Ctrl+Z annule tout. Vous pouvez continuer à écrire ailleurs dans un document
de Writer pendant la correction ; si un paragraphe à corriger a changé, rien n'est remplacé.

Ne sont pas corrigés : champs automatiques, tables des matières, parties protégées, texte
caché, commentaires et formules. Essayé avec LibreOffice 26.8 et 26.2 en paquets ; les
versions snap et Flatpak ne sont pas prises en charge.

    tests/libreoffice/essai.sh build

### WordCraft

[WordCraft](https://github.com/storytold/wordcraft) n'accepte pas encore d'extension, mais sa
fenêtre se laisse piloter par les programmes de l'ordinateur, si vous le permettez :

1. Dans WordCraft, **Fichier › Options › Agents**, cochez **Let AI agents use this window** (le
   libellé n'est pas traduit). Malgré son nom, cette case n'envoie rien à une IA : elle ouvre un
   accès local, protégé par un jeton que seuls les programmes lancés sous votre compte peuvent lire.
2. Dans Panacée, **Édition > Réglages > WordCraft > Activer**.

Appuyez ensuite sur **Meta+K** (touche Windows + K) ; le raccourci se change dans les réglages de
KDE. Avec un autre bureau, choisissez **Corriger dans WordCraft** dans le menu des applications.

Panacée relit le corps du document, les tableaux, les notes, les zones de texte, les en-têtes et les
pieds de page. Seules les lettres qui changent sont remplacées : mise en forme, liens, images et
appels de note restent en place. Si le suivi des modifications est actif dans WordCraft, les
corrections y apparaissent. Si le passage corrigé a changé entre-temps, rien n'est écrit. Ctrl+Z
annule les corrections une par une.

Ne sont pas corrigés : champs automatiques, formules, tables des matières, commentaires et tableaux
imbriqués. Au-delà de 2 000 paragraphes, sélectionnez la partie à corriger, 500 paragraphes au plus ;
les tableaux ne sont lus que dans les 2 000 premiers. WordCraft évolue vite : essayé avec la
version 0.22.0.

    tests/wordcraft/essai.py build

### Claws Mail

Fermez Claws Mail, puis dans Panacée **Édition > Réglages > Claws Mail > Activer**. Panacée
devient son « programme externe » d'édition ; un réglage précédent est remis si vous
désactivez.

Dans la fenêtre de rédaction : Ctrl+Maj+X, ou **Édition > Éditer avec un programme
externe**. Seul ce que vous écrivez est montré ; citations et signature ne changent pas.
Claws Mail bloque l'envoi pendant la correction et garde le message si Panacée s'arrête.
Il ne transmet pas la sélection : c'est tout le message qui est vérifié.

    tests/claws/essai.sh build/panacee

## Ligne de commande

Les paquets installent `panacee-cli` dans le chemin de recherche du terminal.
Pour une compilation personnelle, utilisez `build/panacee-cli`.

    panacee-cli check lettre.txt
    panacee-cli check --json --moteur local message-bilingue.txt
    panacee-cli check --moteur maison message-bilingue.txt
    panacee-cli check --json --moteur ia -m gpt-6.1-terra lettre.txt

    panacee-cli check --moteur ia lettre.txt      # local, maison, grammalecte ou ia

    panacee-cli style lettre.txt                  # typographie et style, en français

**Confidentialité :** avec l'IA, le texte à corriger est envoyé à OpenAI. La requête demande
de ne pas le stocker (`store: false`), mais OpenAI peut garder des journaux de
surveillance des abus jusqu'à 30 jours.

## Performances

Le banc compare les corrections réellement appliquées par **Panacée en local** et par
**Antidote 10 seul** sur les mêmes textes. Le français utilise Grammalecte. Aucun appel
à une API d’IA n’intervient dans ces mesures.

### Vérification sur des textes distincts de l’entraînement

Chaque phrase a été soumise une fois avec une faute ajoutée et une fois intacte.
Le tableau donne les résultats sur le second échantillon, réservé à la vérification finale
après l’amélioration de l’accord du nom anglais.

| Langue | Fautes | Panacée local | Antidote 10 | Originaux modifiés par Panacée | Originaux modifiés par Antidote |
|---|---:|---:|---:|---:|---:|
| Français | 414 | 339 (81,9 %) | 336 (81,2 %) | 29 sur 414 | 60 sur 414 |
| Anglais | 439 | 336 (76,5 %) | 356 (81,1 %) | 15 sur 439 | 130 sur 439 |

Le pourcentage indique la part des fautes corrigées exactement à l’endroit attendu.
Un changement sur un original peut aussi corriger une erreur préexistante ou relever de
la typographie. Les écarts de quelques corrections sur ces lots ne suffisent pas à
classer les deux logiciels pour tous les textes.

### Jeux de contrôle français du projet

| Correcteur | 54 fautes | 230 fautes | Fausses alertes sur les deux jeux |
|---|---:|---:|---:|
| Panacée local avant les améliorations | 40 (74,1 %) | 177 (77,0 %) | 0 / 11 |
| Panacée local actuel | 41 (75,9 %) | 184 (80,0 %) | 0 / 13 |
| Antidote 10 seul | 44 (81,5 %) | 180 (78,3 %) | 1 / 10 |

Sur le contrôle de 230 fautes, le gain de sept corrections par rapport à la version
précédente s’accompagne de deux fausses alertes supplémentaires. Sur un banc distinct
d’accords avec au moins cinq unités syntaxiques entre le sujet et le verbe, Panacée
passe de **47,0 % à 71,1 % en français** et de **34,0 % à 56,6 % en anglais**.

Ces chiffres tiennent compte d’un [réglage plus prudent des accords](docs/syntaxe-locale.md#prudence-sur-le-texte-courant) :
un peu moins de fautes corrigées que dans la version 0.1.1, mais nettement moins de
fausses alertes sur du texte courant. Les documents ci-dessous décrivent la version 0.1.1.

[Protocole et résultats détaillés](docs/duel-antidote.md) · [Comparaison avant/après](docs/comparaison-syntaxe.md) · [Tableau interactif à télécharger puis ouvrir hors ligne](https://raw.githubusercontent.com/alex31/panacee/main/docs/duel-interactif.html)

## Compiler

Les dépôts standards de Debian 13 et d’Ubuntu 26.04 fournissent le compilateur C++23,
CMake 3.28 ou plus récent et Qt 6.8 ou plus récent. La compilation sur Debian 13.8
a été vérifiée avec G++ 14.2, CMake 3.31.6 et Qt 6.8.2.

```bash
sudo apt install build-essential cmake ninja-build qt6-base-dev qt6-qpa-plugins libqt6sql6-sqlite python3-grammalecte
cmake -S . -B build -G Ninja
cmake --build build --parallel 6
ctest --test-dir build --output-on-failure
cmake --install build --prefix ~/.local
~/.local/bin/panacee
```

Le dépôt contient les lexiques, les modèles et les règles. La conjugaison fonctionne
dès la compilation. Pour les définitions et les synonymes, la base SQLite est trop
volumineuse pour Git. Vous pouvez soit la fabriquer depuis les sources publiques,
soit l’extraire du paquet `panacee-data` de la version correspondante.

```bash
outils/dictionnaire/construire.sh /un/dossier/de/travail build
cmake -S . -B build
cmake --install build --prefix ~/.local
```

La base se trouve dans `data/dico/dictionnaire.sqlite`. Relancez la configuration avant
l’installation si vous venez de la créer. Le [guide de publication](docs/publication.md)
décrit la fabrication des deux paquets sur chaque distribution et leur publication commune sur GitHub.

## Évaluer

    build/panacee-cli bench --moteur ia -n 3 -m gpt-6.2-sol -m gpt-6.1-terra bench/corpus_*.tsv

    build/panacee-cli bench --moteur local bench/complexes_fr.tsv bench/complexes_en.tsv
    build/panacee-cli bench --moteur maison bench/mise_au_point_fr.tsv

Voir le [plan d’action et les vérifications](docs/syntaxe-locale.md), les
[tableaux avant et après](docs/comparaison-syntaxe.md), la [comparaison avec Antidote 10](docs/duel-antidote.md)
et le [tableau interactif à ouvrir dans un navigateur](docs/duel-interactif.html).
Les jeux `complexes_fr`, `complexes_en`, `syntaxe_fr`, `syntaxe_en`, `groupes_en`,
`decoupage` et `mise_au_point_fr` servent à la mise au point.

Les contrôles `bench/corpus_fr.tsv`, `bench/controle_fr.tsv` et `bench/corpus_en.tsv`
sont réservés à la mesure par agrégats, sans jamais examiner leurs phrases.

Format d'un corpus : `id<TAB>thème<TAB>texte`, où une faute s'écrit
`{fautif=>juste|autre forme juste}`. Une phrase sans accolades est correcte :
toute correction y compte comme fausse alerte.

## Moteur local

La correction s’exécute en C++ sans réseau de neurones. Les modèles et les lexiques sont livrés
avec le programme. Aucun téléchargement ni entraînement n’est nécessaire à l’usage.

1. Le découpage conserve les phrases entières, dans la limite de 12 000 caractères par bloc.
   La détection utilise les mots fréquents et les suites de trois lettres. Elle tient compte des
   citations et écarte notamment les URL, les adresses et les extraits de code reconnus.
2. Chaque langue a son lexique et un analyseur en dépendances. L’étiquetage Viterbi tient
   compte des lectures possibles sur toute la phrase. Les deux langues partagent la recherche
   du sujet et la réduction des incises, relatives et complétives. Les accords des propositions
   insérées restent vérifiés dans leur contexte.
3. En français, le moteur compare les flexions et les homophones selon la syntaxe, les accords
   et le mode verbal. Il utilise aussi les associations du dictionnaire et les antécédents
   explicites de certains pronoms. Grammalecte complète l’analyse. En cas de conflit, le texte
   initial peut être relu pour départager les suggestions.
4. En anglais, Panacée sépare les possessifs et les contractions. Il vérifie notamment les
   accords du sujet et du nom, les auxiliaires, les participes, les articles, certaines
   prépositions et des graphies proches de mots courants. La prononciation aide à choisir
   entre `a` et `an`.
5. Dans les deux langues, un modèle statistique compare des expressions qui se confondent
   en masquant le passage examiné. Il peut comparer des variantes de longueur différente.

Les règles se trouvent dans `data/moteur/regles.txt` et `data/moteur/en/regles.txt`.
La syntaxe commune est expliquée en tête du fichier français. La commande `--moteur maison`
utilise les deux moteurs de Panacée seuls. `--moteur local` ajoute Grammalecte pour le français,
et `--moteur grammalecte` ne traite que les passages français.

Les règles se modifient sans recompiler. Avant d'en ajouter une, regardez ce qu'elle
relève dans des textes réels, une phrase par ligne :

    build/panacee-entraineur motifs data/moteur/{lexique,analyseur}.bin data/moteur/regles.txt phrases.txt

Pour [reconstruire les données bilingues](docs/syntaxe-locale.md) dans un dossier de travail
séparé, en réutilisant le lexique français livré, exécuter depuis le dépôt la commande suivante.

    outils/local/entrainer.sh /un/dossier/de/travail build

Pour recréer également le lexique français de base et remplacer les données du dépôt,
utiliser le script complet.

    outils/entrainer.sh /un/dossier/de/travail build

Pour étudier séparément la fiabilité des règles de Grammalecte sur du texte français
supplémentaire, fournissez une phrase par ligne.

    build/panacee-entraineur abimer data/moteur/{lexique,analyseur,correcteur}.bin phrases.txt 0.1 > abimees.jsonl
    outils/fiabilite_grammalecte.py abimees.jsonl > alertes.jsonl

`mots.bin` liste les mots du Wiktionnaire absents du lexique (`outils/dictionnaire/mots.py`) : ils
ne sont pas signalés comme fautes. Ajoutez les vôtres dans `data/moteur/mots_ajoutes.txt`.

Méthodes : Goldberg et Nivre, *A Dynamic Oracle for Arc-Eager Dependency Parsing*
(COLING 2012) ; Rozovskaya et Roth, sur la correction par ensembles de confusion et
l'ajout de fautes artificielles (BEA 2012, EACL 2014).

## Typographie et style

`src/style/` relève les entorses à la typographie française (corrigées d'un clic) et fait des
remarques de style : répétitions proches, phrases trop longues, pléonasmes, tournures lourdes,
anglicismes. Tout est facultatif (`Style::Options`). Il se tait devant une adresse, du code, une
émoticône ou un passage en anglais, et résume en une seule remarque une habitude répétée partout
(espaces ordinaires, apostrophes droites).

Insécables : U+00A0 avant « : », dans les guillemets et devant une unité ; U+202F (fine) avant
« ; », « ! », « ? » et entre les milliers.

Les règles sont dans `src/style/tables/*.txt`, une par ligne ; leur syntaxe est décrite en tête de
`pleonasmes.txt`. Une ligne mal écrite fait échouer `ctest`.

## Organisation

- `debian/` et `outils/release/` — fabrication et publication des paquets Debian et Ubuntu
- `src/moteur/` : moteur local et son entraînement
- `src/local/` : moteur local et Grammalecte réunis derrière `provider.h`
- `src/style/` : typographie et style
- `src/core/provider.h` : interface commune aux moteurs de correction
- `src/core/openaiprovider.*` : moteur OpenAI (API Responses)
- `src/core/textedit.*` : localisation des erreurs et différences mot à mot
- `src/core/corpus.*` : lecture des corpus et calcul des scores
- `src/core/checksession.*` : découpage du texte et requêtes en parallèle
- `src/core/config.*` : configuration commune (clé, modèle)
- `src/dico/` : dictionnaires (base SQLite, conjugaison, relevé des cooccurrences)
- `outils/dictionnaire/` : fabrication de la base des dictionnaires
- `src/app/` : application Qt
- `src/app/connector*` : dialogue avec le navigateur
- `connecteurs/` : extensions Firefox et Thunderbird (même code, dans `commun/`), LibreOffice
- `src/cli/` : outil en ligne de commande

## Licence

GPL-3.0-or-later.

Données dont le moteur local est tiré :

| Source | Licence |
|---|---|
| Lexique Grammalecte / Dicollecte 7.7 | MPL 2.0 |
| UD French GSD, ParisStories, Rhapsodie | CC BY-SA 4.0 |
| UD French Sequoia | LGPL-LR |
| [UD English EWT](https://universaldependencies.org/treebanks/en_ewt/index.html) | CC BY-SA 4.0 |
| [UniMorph English](https://github.com/unimorph/eng) | CC BY-SA 3.0 |
| Wiktionnaire (liste de mots et indices lexicaux) | CC BY-SA 4.0 |
| [CMUdict](https://github.com/cmusphinx/cmudict) (prononciations anglaises) | [Licence de Carnegie Mellon University](data/moteur/en/CMUdict-LICENSE) |
| Tatoeba | CC BY 2.0 |
| Europarl v10 | voir statmt.org/europarl |

Consulter les [origines des données et les transformations](data/moteur/ORIGINES.md)
pour les références et les conditions associées à chaque ressource.

Données des dictionnaires (base séparée du programme) :

| Source | Licence |
|---|---|
| Wiktionnaire français, extrait par [Kaikki](https://kaikki.org/frwiktionary/) / wiktextract | CC BY-SA 4.0 |
| Exemples de cooccurrences : Tatoeba | CC BY 2.0 |
| Exemples de cooccurrences : Europarl v10 | voir statmt.org/europarl |
| Conjugaison : lexique Grammalecte / Dicollecte 7.7 | MPL 2.0 |

La base elle-même se redistribue sous CC BY-SA 4.0, en citant ces sources.

Antidote est une marque de Druide informatique, sans lien avec ce projet.
