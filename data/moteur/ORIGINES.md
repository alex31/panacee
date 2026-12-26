# Sources du moteur local de Panacée

Les fichiers distribués sont des lexiques compilés, des poids statistiques et des règles. Les textes sources des corpus d’entraînement ne sont pas inclus.

## Ressources bilingues

Les lots **Universal Dependencies r2.16** sont produits par les équipes de chaque corpus. Les liens ci-dessous donnent le dépôt, les auteurs, les références bibliographiques et les conditions propres à cette version.

| Corpus | Utilisation | Licence indiquée par le projet |
|---|---|---|
| [UD English EWT](https://github.com/UniversalDependencies/UD_English-EWT/tree/r2.16) | Lexique, analyseur anglais et détection de langue | [CC BY-SA 4.0](https://creativecommons.org/licenses/by-sa/4.0/) |
| [UD French GSD](https://github.com/UniversalDependencies/UD_French-GSD/tree/r2.16) | Analyseur français, détection et réglage de la fusion | [CC BY-SA 4.0](https://creativecommons.org/licenses/by-sa/4.0/) |
| [UD French Sequoia](https://github.com/UniversalDependencies/UD_French-Sequoia/tree/r2.16) | Analyseur français, détection et réglage de la fusion | [LGPL-LR](https://github.com/UniversalDependencies/UD_French-Sequoia/blob/r2.16/LICENSE.txt) |
| [UD French ParisStories](https://github.com/UniversalDependencies/UD_French-ParisStories/tree/r2.16) | Analyseur français et détection | [CC BY-SA 4.0](https://creativecommons.org/licenses/by-sa/4.0/) |
| [UD French Rhapsodie](https://github.com/UniversalDependencies/UD_French-Rhapsodie/tree/r2.16) | Analyseur français et détection | [CC BY-SA 4.0](https://creativecommons.org/licenses/by-sa/4.0/) |
| [UniMorph, English](https://github.com/unimorph/eng) | Paradigmes de flexion anglais | [CC BY-SA 3.0](https://creativecommons.org/licenses/by-sa/3.0/) |

Les phrases de [Tatoeba](https://tatoeba.org/) en français et en anglais, produites par les contributeurs du projet ([CC BY 2.0](https://creativecommons.org/licenses/by/2.0/)), et les débats parlementaires [Europarl v10](https://www.statmt.org/europarl/) de Philipp Koehn et de ses collaborateurs fournissent des fréquences, des contextes pour les confusions et des exemples de correction. La fabrication utilise les exports par langue de Tatoeba et les fichiers monolingues d’Europarl.

### Français

- [Grammalecte / Dicollecte](https://grammalecte.net/), [lexique 7.7](https://grammalecte.net/dic/lexique-grammalecte-fr-v7.7.zip) sous MPL 2.0. Les deux octets réservés par analyse sont initialisés à zéro.
- [Wiktionnaire français](https://fr.wiktionary.org/), contributeurs du Wiktionnaire, extrait par [Kaikki](https://kaikki.org/frwiktionary/) et Wiktextract, sous [CC BY-SA 4.0](https://creativecommons.org/licenses/by-sa/4.0/). La liste des mots et les indices tirés des définitions complètent le lexique.
- `associations.bin` contient des catégories et des paires de lemmes dérivées du dictionnaire de Panacée sous CC BY-SA 4.0. Les cooccurrences ont été extraites du Wiktionnaire, de Tatoeba et d’Europarl. Les textes des définitions et des exemples restent dans le dictionnaire.

### Anglais

[CMU Pronouncing Dictionary](https://github.com/cmusphinx/cmudict), copyright 1993–2015 Carnegie Mellon University. La [licence et les mentions](en/CMUdict-LICENSE) sont livrées avec les données. Les phonèmes sont normalisés en retirant l’accent tonique. Les graphies à initiale de prononciation variable restent sans code. Les entrées complètent les graphies connues et guident le choix de l’article.

## Transformations

Panacée transforme les annotations en catégories grammaticales et compte les suites de lettres. Certaines variantes d’entraînement changent le nombre du verbe, d’autres substituent des groupes nominaux entiers en renumérotant les arcs. Les lexiques sont indexés par lemme. Les poids sont calculés puis quantifiés. Les ressources d’entraînement et leurs empreintes figurent dans `outils/local/sources.sha256`. Les fichiers recensés dans `outils/local/duel.sha256` servent uniquement à l’évaluation indépendante et ne sont pas livrés avec le moteur.

Les règles et le code de Panacée sont sous GPL-3.0-or-later. Le mode local complet utilise Grammalecte installé séparément pour le français.
