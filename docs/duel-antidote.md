# Panacée local et Antidote 10 sur des textes réservés

[Ouvrir le tableau interactif hors ligne](duel-interactif.html) · [Mesures avant et après](comparaison-syntaxe.md)

**Sur le second échantillon, les deux correcteurs retrouvent presque autant de corrections ciblées.** Panacée en retrouve quatre de plus en français et trois de moins en anglais. Leurs propositions diffèrent souvent. En anglais, 45 fautes ne sont réparées que par Panacée et 48 que par Antidote.

Les mesures utilisent le vrai Antidote 10 installé sous Linux, avec ses modules français et anglais. Panacée fonctionne en mode `local`, avec Grammalecte 2.1.2 en français. Chaque moteur reçoit les textes d’origine. Aucune proposition d’Antidote ne participe à la correction de Panacée. Aucun appel à une API d’IA n’a été effectué.

## Second échantillon, réservé à la version finale

Une faute est injectée par phrase. Chaque phrase est aussi présentée intacte dans un lot distinct. La référence de départ de Panacée est `33789e3`.

| Langue | Fautes | Panacée avant | Panacée final | Antidote 10 | Écart final en corrections |
|---|---:|---:|---:|---:|---:|
| Français | 414 | 344 (83,1 %) | **340 (82,1 %)** | 336 (81,2 %) | +4 |
| Anglais | 439 | 143 (32,6 %) | **353 (80,4 %)** | 356 (81,1 %) | −3 |

Le taux mesure la restitution du mot ou du groupe attendu à l’endroit de la faute. Une modification ailleurs dans la phrase est comptée séparément. La colonne « Phrase rétablie » exige en plus l’absence d’autre modification.

| Langue et moteur | Justes | Mauvais remplacement | Manquées | Autres changements | Phrases rétablies |
|---|---:|---:|---:|---:|---:|
| Français · Panacée | 340 | 15 | 59 | 46 | 309 |
| Français · Antidote | 336 | 14 | 64 | 91 | 296 |
| Anglais · Panacée | 353 | 0 | 86 | 15 | 341 |
| Anglais · Antidote | 356 | 13 | 70 | 171 | 264 |

| Originaux sans faute ajoutée | Panacée avant, phrases modifiées | Panacée final, phrases modifiées | Antidote, phrases modifiées | Modifications Panacée / Antidote |
|---|---:|---:|---:|---:|
| Français, 414 phrases | 25 | 30 (7,2 %) | 60 (14,5 %) | 36 / 72 |
| Anglais, 439 phrases | 6 | 20 (4,6 %) | 130 (29,6 %) | 20 / 175 |

Les originaux peuvent contenir des erreurs, des variantes régionales ou des choix typographiques. Le nombre de modifications sur les originaux mesure donc l’intervention du correcteur. Une vérification humaine serait nécessaire pour distinguer toutes les corrections justifiées des fausses alertes. Le protocole compte uniquement les changements appliqués. Les signalements sans remplacement sont conservés à part dans les fichiers de mesures.

### Détail par famille

| Famille | Fautes FR | Panacée FR | Antidote FR | Fautes EN | Panacée EN | Antidote EN |
|---|---:|---:|---:|---:|---:|---:|
| Accord sujet-verbe à 5 unités ou plus | 14 | 14 | 13 | 39 | 23 | 17 |
| Accord sujet-verbe à 0–4 unités | 80 | 67 | 68 | 80 | 66 | 50 |
| Nombre du nom | 80 | 78 | 69 | 80 | 73 | 69 |
| Forme verbale | 80 | 64 | 76 | 80 | 70 | 75 |
| Confusion de mots | 80 | 50 | 37 | 80 | 57 | 71 |
| Inversion de deux lettres | 80 | 67 | 73 | 80 | 64 | 74 |

Sur le français, Panacée régresse de quatre corrections face à sa propre référence sur cet échantillon. Les confusions passent de 59 à 50 et les formes verbales de 68 à 64. Les accords éloignés progressent de 8 à 14, sur seulement 14 exemples. Sur le premier échantillon, Antidote garde l’avantage sur les accords français éloignés, avec 72 corrections contre 65 sur 80. La taille et la composition des sous-groupes limitent la portée des écarts.

| Langue | Correction exacte par les deux | Panacée seul | Antidote seul | Aucun des deux |
|---|---:|---:|---:|---:|
| Français | 300 | 40 | 36 | 38 |
| Anglais | 308 | 45 | 48 | 38 |

[Mesures avant](mesures-syntaxe/duel-2-reference.tsv) · [Version intermédiaire](mesures-syntaxe/duel-2-initial.tsv) · [Mesures finales](mesures-syntaxe/duel-2-final.tsv)

## Premier échantillon et origine du second

Le premier passage a révélé une lacune importante sur le nombre du nom anglais. La version intermédiaire retrouvait 2 formes sur 80. L’accord après un déterminant, un quantifieur ou un numéral a ensuite été travaillé sur des exemples construits et sur le lot de développement English EWT. La version finale retrouve 72 formes sur ces mêmes 80 et 73 sur les 80 nouvelles. Seul le second échantillon reste indépendant de cette décision.

| Jeu | Panacée avant | Premier passage à l’aveugle | Panacée après reprise | Antidote 10 |
|---|---:|---:|---:|---:|
| 480 fautes FR | 384 | 406 (84,6 %) | 406 (84,6 %) | 401 (83,5 %) |
| 449 fautes EN | 152 | 285 (63,5 %) | 355 (79,1 %) | 362 (80,6 %) |
| 480 témoins FR, phrases modifiées | 40 | 42 | 42 | 80 |
| 449 témoins EN, phrases modifiées | 6 | 17 | 20 | 128 |

Sur les 480 fautes françaises, le premier passage produit 13 remplacements inadéquats à l’endroit visé, contre 2 pour Antidote. Les phrases rétablies intégralement sont respectivement 366 et 335. En anglais, la première version en rétablit 275, la version finale 340 et Antidote 270.

[Mesures avant](mesures-syntaxe/duel-1-reference.tsv) · [Premier passage](mesures-syntaxe/duel-1-initial.tsv) · [Nouveau passage](mesures-syntaxe/duel-1-final.tsv)

## Corpus historiques et relevés d’IA

Ces deux corpus français ont été notés sans examiner les phrases ni les erreurs individuelles. Les fausses alertes ci-dessous sont les modifications en dehors des fautes annotées, toutes phrases confondues.

| Correcteur | 54 fautes | 230 fautes | Fausses alertes sur les deux jeux |
|---|---:|---:|---:|
| Panacée local avant | 40 (74,1 %) | 177 (77,0 %) | 0 / 11 |
| Panacée local final | 42 (77,8 %) | 184 (80,0 %) | 0 / 16 |
| Antidote 10 seul, mesure directe | 44 (81,5 %) | 180 (78,3 %) | 1 / 10 |

Le relevé historique d’Antidote redonne également 44 corrections exactes sur 54 et une fausse alerte. Il compte 6 remplacements inadéquats contre 1 dans la nouvelle mesure directe. Dans le protocole direct, seules les corrections appliquées par la touche Entrée dans Antidote sont observables. Un conseil affiché mais non appliqué ne compte pas comme un remplacement.

Sur ce même petit jeu, les [réponses d’IA archivées](mesures-syntaxe/releves-ia.tsv) montrent qu’un grand modèle de langue peut dépasser les 44 corrections. Le relevé `gpt-6.2-sol (low)` atteint 160/162 (98,8 %) et aucune fausse alerte sur trois passages. Le relevé `gpt-6.1-terra (low)` atteint 155/162 (95,7 %) et deux fausses alertes. Les 162 observations sont trois répétitions des mêmes 54 fautes. Aucun relevé d’IA correspondant aux 230 fautes ou aux nouveaux échantillons n’a été utilisé. Les fichiers JSON bruts sont propres au poste de mesure et exclus du dépôt.

## Construction indépendante

- Les [questions FQB](https://universaldependencies.org/treebanks/fr_fqb/index.html), le [corpus parallèle ParTUT](https://universaldependencies.org/treebanks/fr_partut/index.html) et [GUM](https://universaldependencies.org/treebanks/en_gum/index.html) proviennent d’Universal Dependencies r2.16. Aucun de ces trois corpus n’a été utilisé pour entraîner les modèles. Les fichiers sources restent dans le dossier de mesure. Les licences signalées sont LGPL-LR pour FQB et CC BY-NC-SA 4.0 pour ParTUT et GUM.
- Le premier échantillon français réunit 283 questions FQB et 197 phrases ParTUT. Le second en réunit 266 et 148, dans le reste du vivier. En anglais, les documents de test de GUM sont réservés au premier passage, ceux du volet `dev` au second.
- Le [générateur](../outils/local/duel.py) utilise uniquement les annotations UD, des transformations graphiques et des listes de flexions explicites. Il ne consulte aucun des deux moteurs. Les originaux ont de 8 à 45 mots après normalisation. On retire notamment les doublons, les textes contenant une URL et les phrases annotées avec une coquille.
- Une suite commune de huit mots après normalisation Unicode, de la casse et de la ponctuation entraîne l’exclusion de la phrase. La comparaison porte sur les lots UD déjà utilisés, les variantes d’accords, les fichiers de textes Tatoeba et Europarl et les bancs du projet. Ce filtre retire 195 phrases françaises et 6 anglaises au premier passage. Le second passage exclut aussi les phrases proches des originaux du premier. Cette vérification ne porte pas sur les données internes d’Antidote, qui ne sont pas connues.
- La sélection déterministe prend au plus 80 phrases par famille, en commençant par les accords à distance, avec une seule variante par original. La distance compte les mots syntaxiques entre la tête du sujet et le verbe, ponctuation comprise. Les formes verbales testent le remplacement d’un participe par un infinitif en français, et d’une base verbale par une troisième personne en anglais. Ces proportions ne représentent pas la fréquence naturelle des fautes.
- Le programme de mesure soumet aux deux correcteurs les mêmes paragraphes dans le même ordre, avec au plus 32 phrases et 5 000 unités UTF-16 par lot. Les originaux et leurs variantes sont séparés. Le [barème commun](../src/core/corpus.cpp) exige le remplacement prévu. Les choix alternatifs, les explications et les corrections stylistiques ne reçoivent aucun point.
- Des interruptions d’Antidote ont nécessité une reprise après les derniers lots complets. Les identifiants, les effectifs et les empreintes des fichiers ont été vérifiés avant le calcul des résultats. Aucune phrase n’a été exclue pour cause d’échec d’un correcteur.

## Reproduire la sélection des textes

Les tableaux ne contiennent que des agrégats. Les textes sources et le connecteur
de mesure Antidote ne sont pas distribués. Pour reconstituer les originaux et leurs
variantes, suivre le [guide du moteur](syntaxe-locale.md) pour le dossier des sources,
puis préparer les deux lots comme suit.

```bash
sources=/chemin/vers/les-sources-de-fabrication
duel=$(mktemp -d)
outils="$PWD/outils/local"
(cd "$sources" && python3 "$outils/sources.py" test)
(cd "$duel" && python3 "$outils/sources.py" duel)
python3 outils/local/duel.py "$sources" "$duel"
python3 outils/local/duel.py "$sources" "$duel" --confirmation
```
