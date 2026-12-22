# Panacée

Correcteur et dictionnaires pour Linux, en français et en anglais (C++/Qt 6).

**État : prototype.** La fenêtre de correction et l'extension Firefox
fonctionnent ; le moteur local est tout jeune. Prévu ensuite : connecteurs
Thunderbird et LibreOffice, fenêtre de dictionnaires.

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

Deux moteurs, au choix à côté du bouton **Corriger** (choix par défaut dans
**Édition > Réglages**) :

- **Local**, par défaut : gratuit, immédiat, rien ne quitte l'ordinateur. Français
  seulement, et il laisse passer bien plus de fautes que l'IA. Il est complété par
  Grammalecte s'il est installé (`sudo apt install python3-grammalecte`).
- **IA** : le texte est envoyé à OpenAI. Le bouton **Approfondir avec l'IA** reprend
  une correction locale. La réécriture passe toujours par l'IA.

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
| F7 | corriger ou reformuler |
| Ctrl+Entrée | accepter la correction |
| Ctrl+I | ignorer |
| Ctrl+D | ajouter au dictionnaire personnel |
| Alt+↑ / Alt+↓ | faute précédente / suivante |
| Ctrl+Maj+Entrée | tout corriger |
| Ctrl+Maj+C | copier et fermer |

## Firefox

1. Dans Panacée, **Édition > Réglages > Connecteur Firefox > Activer**. À refaire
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
elle doit être signée par Mozilla (gratuit, compte développeur, distribution
« non répertoriée ») : <https://addons.mozilla.org/developers/>.

Essai de bout en bout, dans un Firefox invisible au profil jetable :

    python3 tests/firefox/essai.py build/panacee-firefox.xpi build/hote-essai

## Ligne de commande

    build/panacee-cli check lettre.txt
    build/panacee-cli check --json -m gpt-6.1-terra lettre.txt

    build/panacee-cli check --moteur ia lettre.txt      # local, maison, grammalecte ou ia

**Confidentialité :** avec l'IA, le texte à corriger est envoyé à OpenAI. La requête demande
de ne pas le stocker (`store: false`), mais OpenAI peut garder des journaux de
surveillance des abus jusqu'à 30 jours.

## Évaluer

    build/panacee-cli bench -n 3 -m gpt-6.2-sol -m gpt-6.1-terra bench/corpus_*.tsv
    build/panacee-cli bench --replay bench/antidote10.json bench/corpus_*.tsv

    build/panacee-cli bench --moteur maison bench/corpus_fr.tsv

`bench/mise_au_point_fr.tsv` sert à régler le moteur local ; `corpus_fr.tsv` ne sert
qu'à le contrôler.

Format d'un corpus : `id<TAB>thème<TAB>texte`, où une faute s'écrit
`{fautif=>juste|autre forme juste}`. Une phrase sans accolades est correcte :
toute correction y compte comme fausse alerte.

`bench/antidote10.json` est un relevé fait à l'écran, à titre de comparaison.
Aucune donnée d'Antidote n'est utilisée par le programme.

## Moteur local

Écrit en C++, sans réseau de neurones. Pour chaque phrase :

1. découpage en mots et recherche dans un lexique de 475 000 formes ;
2. analyse en dépendances (sujet, COD, auxiliaire...) par transitions gloutonnes ;
3. comparaison de chaque mot aux formes que l'on confond avec lui, d'après le
   contexte et les accords. Une correction n'est proposée qu'au-delà d'un seuil
   propre à chaque situation (faute, accords réparés ou rompus, auxiliaire), réglé sur
   des phrases absentes de l'entraînement.

Les données entraînées sont dans `data/moteur`. Pour les reconstruire :

    outils/entrainer.sh /un/dossier/de/travail build

Si Grammalecte est installé, il relit ensuite le texte déjà corrigé (`src/local/fusion.*`).
Ses alertes les moins fiables sont écartées, et notre moteur donne son avis sur les autres.
La fiabilité de chaque règle se mesure ainsi, sur une phrase par ligne :

    build/panacee-entraineur abimer data/moteur/{lexique,analyseur,correcteur}.bin phrases.txt 0.1 > abimees.jsonl
    outils/fiabilite_grammalecte.py abimees.jsonl > alertes.jsonl

Méthodes : Goldberg et Nivre, *A Dynamic Oracle for Arc-Eager Dependency Parsing*
(COLING 2012) ; Rozovskaya et Roth, sur la correction par ensembles de confusion et
l'ajout de fautes artificielles (BEA 2012, EACL 2014).

## Organisation

- `src/moteur/` : moteur local et son entraînement
- `src/local/` : moteur local et Grammalecte réunis derrière `provider.h`
- `src/core/provider.h` : interface commune aux moteurs de correction
- `src/core/openaiprovider.*` : moteur OpenAI (API Responses)
- `src/core/textedit.*` : localisation des erreurs et différences mot à mot
- `src/core/corpus.*` : lecture des corpus et calcul des scores
- `src/core/checksession.*` : découpage du texte et requêtes en parallèle
- `src/core/config.*` : configuration commune (clé, modèle)
- `src/app/` : application Qt
- `src/app/connector*` : dialogue avec le navigateur
- `connecteurs/firefox/` : extension Firefox
- `src/cli/` : outil en ligne de commande

## Licence

GPL-3.0-or-later.

Données dont le moteur local est tiré :

| Source | Licence |
|---|---|
| Lexique Grammalecte / Dicollecte 7.7 | MPL 2.0 |
| UD French GSD, ParisStories, Rhapsodie | CC BY-SA 4.0 |
| UD French Sequoia | LGPL-LR |
| Tatoeba | CC BY 2.0 |
| Europarl v10 | voir statmt.org/europarl |

Antidote est une marque de Druide informatique, sans lien avec ce projet.
