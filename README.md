# Panacée

Correcteur et dictionnaires pour Linux, en français et en anglais (C++/Qt 6).

**État : prototype.** La fenêtre de correction et les dictionnaires
fonctionnent, avec des connecteurs pour Firefox, Thunderbird, LibreOffice et Claws Mail ; le moteur
local est tout jeune.

## Compiler

    sudo apt install g++ cmake ninja-build qt6-base-dev
    cmake -B build -G Ninja
    cmake --build build
    ctest --test-dir build

Pour l'ajouter au menu des applications :

    cmake --install build --prefix ~/.local

## Utiliser

    build/panacee                           # fenêtre vide
    build/panacee lettre.txt                # ouvre un fichier
    build/panacee --presse-papiers --corriger

Un bouton par moteur :

- **Corriger en local** vérifie le français et l’anglais sur l’ordinateur, sans clé ni abonnement.
  La langue est détectée par phrase. Les deux moteurs sont fournis avec Panacée.
  En français, Grammalecte complète les suggestions s’il est installé
  (`sudo apt install python3-grammalecte`). En anglais, la couverture reste partielle.
- **Corriger avec l'IA** : le texte est envoyé à OpenAI. La réécriture passe toujours par l'IA.

Le bouton en gras est celui que reprend Ctrl+K : le dernier utilisé. À l'ouverture,
c'est toujours la correction locale.

**Corriger une partie du texte :** sélectionnez-la avant de cliquer. Seule la
sélection est lue, et envoyée si le moteur est l'IA.

Pour l'IA, saisissez d'abord la clé d'API OpenAI dans **Édition > Réglages**.
C'est le seul endroit où elle se règle ; l'outil en ligne de commande la lit au
même endroit. Elle est enregistrée en clair dans `~/.config/panacee/openai.key`,
lisible par vous seul.

- **Champ de directive vide :** correction de l'orthographe, de la grammaire et du sens.
- **Champ rempli :** réécriture selon la directive (« reformule plus poliment »,
  « style administratif »...), sur la sélection ou sur tout le texte. Rien ne
  change avant de cliquer sur « Adopter ».

| Raccourci | Action |
|---|---|
| Ctrl+K ou F7 | corriger avec le dernier moteur utilisé, ou reformuler ; arrêter |
| Ctrl+Entrée | accepter la correction |
| Ctrl+I | ignorer |
| Ctrl+D | ajouter au dictionnaire personnel |
| Ctrl+T | signaler aussi la typographie et le style |
| Ctrl+Maj+D | chercher le mot dans les dictionnaires |
| Alt+↑ / Alt+↓ | faute précédente / suivante |
| Ctrl+Maj+Entrée | tout corriger |
| Ctrl+Maj+C | copier et fermer |

## Dictionnaires

Définitions, synonymes, conjugaison et cooccurrences du français, hors ligne.
**Ctrl+Maj+D** cherche le mot sous le curseur ou la sélection ; le clic droit aussi.
Sans le correcteur :

    build/panacee --dictionnaire chevaux

Cherchez un mot même conjugué, au pluriel ou sans accents. Chaque mot affiché est
cliquable. Alt+1 à Alt+4 : onglets ; Alt+← et Alt+→ : mots déjà vus ; Ctrl+L : champ
de recherche ; Échap : fermer.

La conjugaison fonctionne tout de suite. Le reste demande une base d'environ 135 Mo,
trop grosse pour le dépôt, à fabriquer une fois (700 Mo à télécharger, 6 minutes) :

    outils/dictionnaire/construire.sh /un/dossier/de/travail build

Elle est rangée dans `data/dico`, que le dossier de compilation désigne par un lien.
Il faut aussi le pilote SQLite de Qt : `sudo apt install libqt6sql6-sqlite`.

Les cooccurrences sont des paires de mots liés par la syntaxe (verbe et complément, nom et
adjectif...), relevées par l'analyseur du moteur local et classées par logDice.

## Firefox

1. Dans Panacée, **Édition > Réglages > Firefox et Thunderbird > Activer**. À refaire
   si vous déplacez le programme.
2. Dans Firefox, ouvrez `about:debugging#/runtime/this-firefox`, puis **Charger un
   module complémentaire temporaire** et choisissez `build/panacee-firefox.xpi`.

Placez le curseur dans un champ de texte, puis cliquez sur l'icône de Panacée, ou
clic droit > **Corriger avec Panacée**, ou Ctrl+Maj+F7. La correction démarre
aussitôt ; **Remplacer dans Firefox** remet le texte dans le champ. Si une partie
du champ est sélectionnée, seule cette partie est corrigée.

L'extension n'a accès à une page que lorsque vous la sollicitez. Elle ne lit pas
les champs de mot de passe et laisse de côté les messages cités. Limites : pas de
cadres venant d'un autre site, ni d'éditeurs dessinés comme Google Docs.

Chargée ainsi, l'extension disparaît à la fermeture de Firefox. Pour la garder,
elle doit être signée par Mozilla (gratuit, avec un compte développeur) :

1. sur <https://addons.mozilla.org/developers/addon/submit/distribution>, choisir la distribution
   « par vous-même » (non répertoriée) ;
2. envoyer `build/panacee-firefox.xpi`, compatible avec Firefox pour ordinateur seulement ;
3. répondre « non » à la question sur le code source : rien n'est compilé ni minifié ;
4. télécharger le fichier signé et l'ouvrir dans Firefox.

Mozilla refuse deux fois le même numéro : augmenter `version` dans
`connecteurs/firefox/manifest.json` avant chaque nouvel envoi. L'identifiant
`connecteur-firefox@panacee` ne doit pas changer, l'application ne répond qu'à lui.

Essai de bout en bout, dans un Firefox invisible au profil jetable :

    python3 tests/firefox/essai.py build/panacee-firefox.xpi build/hote-essai

## Thunderbird

1. Dans Panacée, le même réglage **Firefox et Thunderbird > Activer**.
2. Dans Thunderbird : **Modules complémentaires et thèmes**, roue dentée, **Installer un
   module depuis un fichier**, puis `build/panacee-thunderbird.xpi`. Il reste installé.

Dans la fenêtre de rédaction : bouton **Panacée**, clic droit > **Corriger avec Panacée**,
ou Ctrl+Maj+F7. Les citations, les messages transférés et la signature sont laissés de
côté ; la mise en forme est gardée et Ctrl+Z annule. Essayé avec Thunderbird 153 en paquet.
La version snap d'Ubuntu n'a pas été essayée ; pour la remplacer :
`sudo outils/thunderbird-sans-snap.sh`.

    python3 tests/thunderbird/essai.py build/panacee-thunderbird.xpi build/hote-essai

## LibreOffice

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

## Claws Mail

Fermez Claws Mail, puis dans Panacée **Édition > Réglages > Claws Mail > Activer**. Panacée
devient son « programme externe » d'édition ; un réglage précédent est remis si vous
désactivez.

Dans la fenêtre de rédaction : Ctrl+Maj+X, ou **Édition > Éditer avec un programme
externe**. Seul ce que vous écrivez est montré ; citations et signature ne changent pas.
Claws Mail bloque l'envoi pendant la correction et garde le message si Panacée s'arrête.
Il ne transmet pas la sélection : c'est tout le message qui est vérifié.

    tests/claws/essai.sh build/panacee

## Ligne de commande

    build/panacee-cli check lettre.txt
    build/panacee-cli check --json --moteur local message-bilingue.txt
    build/panacee-cli check --moteur maison message-bilingue.txt
    build/panacee-cli check --json --moteur ia -m gpt-6.1-terra lettre.txt

    build/panacee-cli check --moteur ia lettre.txt      # local, maison, grammalecte ou ia

    build/panacee-cli style lettre.txt                  # typographie et style, en français

**Confidentialité :** avec l'IA, le texte à corriger est envoyé à OpenAI. La requête demande
de ne pas le stocker (`store: false`), mais OpenAI peut garder des journaux de
surveillance des abus jusqu'à 30 jours.

## Évaluer

    build/panacee-cli bench --moteur ia -n 3 -m gpt-6.2-sol -m gpt-6.1-terra bench/corpus_*.tsv

    build/panacee-cli bench --moteur local bench/complexes_fr.tsv bench/complexes_en.tsv
    build/panacee-cli bench --moteur maison bench/mise_au_point_fr.tsv

Voir le [plan et la procédure de mesure](docs/correction-locale.md) et le
[comparatif avant/après](docs/comparaison-locale.md). Les jeux `complexes_fr`,
`complexes_en` et `decoupage` servent aux essais de développement.

`bench/mise_au_point_fr.tsv` sert à régler le moteur local ; `corpus_fr.tsv` et
`controle_fr.tsv` ne servent qu'à le contrôler, sans jamais regarder leurs phrases.

Format d'un corpus : `id<TAB>thème<TAB>texte`, où une faute s'écrit
`{fautif=>juste|autre forme juste}`. Une phrase sans accolades est correcte :
toute correction y compte comme fausse alerte.

## Moteur local

La correction s’exécute en C++ sans réseau de neurones. Les modèles et les lexiques sont livrés
avec le programme. Aucun téléchargement ni entraînement n’est nécessaire à l’usage.

1. Le découpage conserve les phrases entières, dans la limite de 12 000 caractères par bloc.
   La détection utilise les mots fréquents et les suites de trois lettres. Elle tient compte des
   citations et écarte notamment les URL, les adresses et les extraits de code reconnus.
2. Chaque langue a son propre lexique et son analyseur de dépendances. Les deux partagent
   la détection des incises, relatives et complétives. Une seconde lecture permet de retrouver
   le sujet et le verbe de la principale sans perdre les accords de la proposition insérée.
3. En français, le moteur compare les formes que l’on confond d’après le contexte, les accords
   et le mode verbal. Il dispose d’un analyseur spécialisé pour les propositions imbriquées.
   Grammalecte peut ensuite proposer des compléments. Si deux corrections voisines se
   contredisent, le texte initial est aussi examiné.
4. En anglais, Panacée traite notamment le nombre du sujet, les auxiliaires, les participes,
   les verbes ordinaires au présent, les articles, certains possessifs et les prépositions.
   Les noms collectifs ambigus et plusieurs constructions admettant des variantes sont laissés en paix.

Les règles se trouvent dans `data/moteur/regles.txt` et `data/moteur/en/regles.txt`.
La syntaxe commune est expliquée en tête du fichier français. La commande `--moteur maison`
utilise les deux moteurs de Panacée seuls. `--moteur local` ajoute Grammalecte pour le français,
et `--moteur grammalecte` ne traite que les passages français.

Les règles se modifient sans recompiler. Avant d'en ajouter une, regardez ce qu'elle
relève dans des textes réels, une phrase par ligne :

    build/panacee-entraineur motifs data/moteur/{lexique,analyseur}.bin data/moteur/regles.txt phrases.txt

Pour reconstruire les données françaises de base, exécutez cette commande depuis le dépôt.

    outils/entrainer.sh /un/dossier/de/travail build

Les [outils de fabrication bilingues](docs/correction-locale.md) reconstruisent le lexique
et l’analyseur anglais, l’analyseur des accords français, la détection de langue et les
seuils de fusion. Les résultats sont écrits dans le dossier de travail.

    outils/local/entrainer.sh /un/dossier/de/travail build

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
| Wiktionnaire (liste de mots) | CC BY-SA 4.0 |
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
