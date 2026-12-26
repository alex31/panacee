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

Panacée transforme les annotations en catégories grammaticales et compte les suites de lettres. Les variantes d’entraînement changent le nombre d’un verbe et conservent les dépendances de la phrase d’origine. Les lexiques sont indexés par lemme. Les poids sont calculés puis quantifiés. Les sources exactes, leurs empreintes et les scripts de fabrication figurent dans `outils/local/` du dépôt Panacée.

## Ressources françaises antérieures

- [Grammalecte / Dicollecte](https://grammalecte.net/), lexique 7.7 sous MPL 2.0.
- Corpus Universal Dependencies français ci-dessus pour l’analyse de base.
- [Wiktionnaire](https://fr.wiktionary.org/), liste de mots sous CC BY-SA 4.0.
- [Tatoeba](https://tatoeba.org/), phrases sous CC BY 2.0.
- [Europarl v10](https://www.statmt.org/europarl/), phrases des débats parlementaires.

Les règles et le code de Panacée sont sous GPL-3.0-or-later. Grammalecte est un programme facultatif installé séparément. Il est lancé localement pour le français.
