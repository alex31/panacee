# Mesures de la correction locale bilingue

La référence est `33789e3`. Chaque flèche relie le résultat avant les modifications à celui obtenu après. Les deux modes tournent hors ligne. Le mode `maison` utilise seulement Panacée. Le mode `local` ajoute Grammalecte 2.1.2 en français. Aucune API d’IA ni aucun avis d’Antidote ne sont utilisés ici.

Le taux est la part de fautes dont la première correction correspond au corrigé. Les remplacements inadéquats à l’endroit attendu et les autres modifications sont comptés séparément. Sur les corpus annotés de Panacée, ces dernières comptent comme fausses alertes.

| Jeu | Fautes | Maison avant → après | Local avant → après | Taux local avant → après |
|---|---:|---:|---:|---:|
| Corpus FR | 54 | 37 → 39 | 40 → 42 | 74,1 % → 77,8 % |
| Contrôle FR | 230 | 155 → 165 | 177 → 184 | 77,0 % → 80,0 % |
| Corpus EN | 16 | 9 → 14 | 9 → 14 | 56,3 % → 87,5 % |
| Mise au point FR | 465 | 405 → 446 | 434 → 451 | 93,3 % → 97,0 % |
| FR · accords éloignés | 298 | 140 → 231 | 140 → 232 | 47,0 % → 77,9 % |
| FR · tous les accords | 1372 | 985 → 1172 | 1015 → 1201 | 74,0 % → 87,5 % |
| EN · accords éloignés | 53 | 18 → 36 | 18 → 36 | 34,0 % → 67,9 % |
| EN · tous les accords | 766 | 531 → 624 | 531 → 624 | 69,3 % → 81,5 % |

Les accords éloignés ont au moins cinq unités syntaxiques entre le sujet et le verbe. Les [conditions du test](syntaxe-locale.md) et le [face-à-face indépendant](duel-antidote.md) précisent les limites des comparaisons.

## Moteur maison

### Corpus existants et jeux construits

| Jeu | Fautes | Corrigées avant | Corrigées après | Taux avant | Taux après | Mal corrigées | Autres modifications |
|---|---:|---:|---:|---:|---:|---:|---:|
| Contrôle FR | 230 | 155 | 165 | 67,4 % | 71,7 % | 2 → 0 | 9 → 13 |
| Corpus FR | 54 | 37 | 39 | 68,5 % | 72,2 % | 3 → 3 | 0 → 0 |
| Corpus EN | 16 | 9 | 14 | 56,3 % | 87,5 % | 0 → 0 | 0 → 0 |
| Mise au point FR | 465 | 405 | 446 | 87,1 % | 95,9 % | 3 → 2 | 1 → 0 |
| Phrases complexes FR | 36 | 36 | 36 | 100,0 % | 100,0 % | 0 → 0 | 0 → 0 |
| Phrases complexes EN | 34 | 34 | 34 | 100,0 % | 100,0 % | 0 → 0 | 0 → 0 |
| Nouveaux cas FR | 40 | 5 | 40 | 12,5 % | 100,0 % | 1 → 0 | 0 → 0 |
| Nouveaux cas EN | 51 | 21 | 51 | 41,2 % | 100,0 % | 0 → 0 | 0 → 0 |
| Groupes nominaux EN | 20 | 0 | 20 | 0,0 % | 100,0 % | 0 → 0 | 7 → 0 |
| Découpage et mélange des langues | 8 | 8 | 8 | 100,0 % | 100,0 % | 0 → 0 | 0 → 0 |
| Patrons FR | 720 | 720 | 720 | 100,0 % | 100,0 % | 0 → 0 | 0 → 0 |
| Patrons EN | 288 | 288 | 288 | 100,0 % | 100,0 % | 0 → 0 | 0 → 0 |

Les trois premières lignes utilisent les corpus préexistants. Les autres jeux ont servi à la mise au point. Les patrons font varier le nombre, le nom et le verbe dans des structures répétées. Ces résultats illustrent la couverture des constructions visées, sans prédire les performances sur un texte libre.

### Accords dans les phrases publiques modifiées

Une seule faute est ajoutée dans chaque phrase retenue. La mesure porte sur le verbe admissible le plus éloigné de son sujet. En anglais, cet essai porte sur is/are, was/were, has/have et does/do. Les sélections des deux langues diffèrent. On compare chaque ligne dans le temps.

| Jeu | Fautes | Corrigées avant | Corrigées après | Taux avant | Taux après | Mal corrigées | Autres modifications |
|---|---:|---:|---:|---:|---:|---:|---:|
| PUD FR | 847 | 584 | 722 | 68,9 % | 85,2 % | 0 → 2 | 46 → 65 |
| GSD FR | 285 | 222 | 245 | 77,9 % | 86,0 % | 1 → 1 | 21 → 28 |
| Sequoia FR | 240 | 179 | 205 | 74,6 % | 85,4 % | 1 → 0 | 12 → 14 |
| PUD EN | 407 | 267 | 331 | 65,6 % | 81,3 % | 0 → 0 | 1 → 7 |
| EWT EN | 359 | 264 | 293 | 73,5 % | 81,6 % | 0 → 0 | 7 → 15 |

### Par distance entre la tête du sujet et le verbe

Les unités sont les mots syntaxiques Universal Dependencies, ponctuation comprise. Les totaux sont pondérés par le nombre de cas de chaque corpus. Les textes parallèles PUD sont comptés dans leur langue respective.

| Jeu | Fautes | Corrigées avant | Corrigées après | Taux avant | Taux après | Mal corrigées | Autres modifications |
|---|---:|---:|---:|---:|---:|---:|---:|
| FR · adjacents | 487 | 421 | 440 | 86,4 % | 90,3 % | 0 → 0 | 26 → 31 |
| FR · 1 à 4 unités | 587 | 424 | 501 | 72,2 % | 85,3 % | 2 → 1 | 34 → 48 |
| FR · 5 unités ou plus | 298 | 140 | 231 | 47,0 % | 77,5 % | 0 → 2 | 19 → 28 |
| FR · ensemble | 1372 | 985 | 1172 | 71,8 % | 85,4 % | 2 → 3 | 79 → 107 |
| EN · adjacents | 606 | 458 | 509 | 75,6 % | 84,0 % | 0 → 0 | 4 → 16 |
| EN · 1 à 4 unités | 107 | 55 | 79 | 51,4 % | 73,8 % | 0 → 0 | 4 → 5 |
| EN · 5 unités ou plus | 53 | 18 | 36 | 34,0 % | 67,9 % | 0 → 0 | 0 → 1 |
| EN · ensemble | 766 | 531 | 624 | 69,3 % | 81,5 % | 0 → 0 | 8 → 22 |

### Contrôle sur les originaux non modifiés

Les corpus publics peuvent contenir des erreurs. Les changements proposés sur ces originaux ne sont donc pas tous des faux positifs. Les signalements sans remplacement sont comptés à part.

| Jeu | Phrases | Changements | Signalements sans remplacement | Phrases avec alerte |
|---|---:|---:|---:|---:|
| PUD FR | 1000 | 51 → 75 | 15 → 17 | 61 → 82 |
| GSD FR | 416 | 37 → 46 | 19 → 18 | 47 → 54 |
| Sequoia FR | 456 | 19 → 21 | 28 → 28 | 40 → 42 |
| PUD EN | 1000 | 14 → 36 | 8 → 8 | 22 → 44 |
| EWT EN | 2077 | 46 → 99 | 45 → 42 | 79 → 122 |

### Durée par phrase en millisecondes

Deux appels de chauffe précèdent les mesures. Les appels sont séquentiels. Le temps écoulé inclut Grammalecte quand il intervient. Les durées dépendent de la machine et de sa charge.

| Jeu | Médiane avant | Médiane après | 95ᵉ percentile avant | 95ᵉ percentile après |
|---|---:|---:|---:|---:|
| controle_fr | 0,65 | 0,71 | 1,77 | 1,40 |
| complexes_fr | 0,48 | 0,57 | 0,88 | 0,98 |
| complexes_en | 0,11 | 0,19 | 0,19 | 0,39 |
| PUD FR | 0,83 | 1,00 | 10,45 | 1,99 |
| GSD FR | 0,80 | 0,96 | 32,12 | 2,31 |
| Sequoia FR | 0,77 | 0,93 | 57,97 | 2,45 |
| PUD EN | 0,37 | 0,57 | 0,67 | 1,01 |
| EWT EN | 0,21 | 0,26 | 0,87 | 0,89 |

## Panacée local avec Grammalecte en français

### Corpus existants et jeux construits

| Jeu | Fautes | Corrigées avant | Corrigées après | Taux avant | Taux après | Mal corrigées | Autres modifications |
|---|---:|---:|---:|---:|---:|---:|---:|
| Contrôle FR | 230 | 177 | 184 | 77,0 % | 80,0 % | 2 → 0 | 11 → 16 |
| Corpus FR | 54 | 40 | 42 | 74,1 % | 77,8 % | 3 → 3 | 0 → 0 |
| Corpus EN | 16 | 9 | 14 | 56,3 % | 87,5 % | 0 → 0 | 0 → 0 |
| Mise au point FR | 465 | 434 | 451 | 93,3 % | 97,0 % | 5 → 2 | 2 → 0 |
| Phrases complexes FR | 36 | 36 | 36 | 100,0 % | 100,0 % | 0 → 0 | 0 → 0 |
| Phrases complexes EN | 34 | 34 | 34 | 100,0 % | 100,0 % | 0 → 0 | 0 → 0 |
| Nouveaux cas FR | 40 | 15 | 40 | 37,5 % | 100,0 % | 3 → 0 | 3 → 0 |
| Nouveaux cas EN | 51 | 21 | 51 | 41,2 % | 100,0 % | 0 → 0 | 0 → 0 |
| Groupes nominaux EN | 20 | 0 | 20 | 0,0 % | 100,0 % | 0 → 0 | 7 → 0 |
| Découpage et mélange des langues | 8 | 8 | 8 | 100,0 % | 100,0 % | 0 → 0 | 0 → 0 |
| Patrons FR | 720 | 720 | 720 | 100,0 % | 100,0 % | 0 → 0 | 0 → 0 |
| Patrons EN | 288 | 288 | 288 | 100,0 % | 100,0 % | 0 → 0 | 0 → 0 |

Les trois premières lignes utilisent les corpus préexistants. Les autres jeux ont servi à la mise au point. Les patrons font varier le nombre, le nom et le verbe dans des structures répétées. Ces résultats illustrent la couverture des constructions visées, sans prédire les performances sur un texte libre.

### Accords dans les phrases publiques modifiées

Une seule faute est ajoutée dans chaque phrase retenue. La mesure porte sur le verbe admissible le plus éloigné de son sujet. En anglais, cet essai porte sur is/are, was/were, has/have et does/do. Les sélections des deux langues diffèrent. On compare chaque ligne dans le temps.

| Jeu | Fautes | Corrigées avant | Corrigées après | Taux avant | Taux après | Mal corrigées | Autres modifications |
|---|---:|---:|---:|---:|---:|---:|---:|
| PUD FR | 847 | 606 | 739 | 71,5 % | 87,2 % | 0 → 2 | 102 → 96 |
| GSD FR | 285 | 228 | 252 | 80,0 % | 88,4 % | 1 → 1 | 44 → 47 |
| Sequoia FR | 240 | 181 | 210 | 75,4 % | 87,5 % | 1 → 0 | 35 → 29 |
| PUD EN | 407 | 267 | 331 | 65,6 % | 81,3 % | 0 → 0 | 1 → 7 |
| EWT EN | 359 | 264 | 293 | 73,5 % | 81,6 % | 0 → 0 | 7 → 15 |

### Par distance entre la tête du sujet et le verbe

Les unités sont les mots syntaxiques Universal Dependencies, ponctuation comprise. Les totaux sont pondérés par le nombre de cas de chaque corpus. Les textes parallèles PUD sont comptés dans leur langue respective.

| Jeu | Fautes | Corrigées avant | Corrigées après | Taux avant | Taux après | Mal corrigées | Autres modifications |
|---|---:|---:|---:|---:|---:|---:|---:|
| FR · adjacents | 487 | 432 | 454 | 88,7 % | 93,2 % | 0 → 0 | 49 → 49 |
| FR · 1 à 4 unités | 587 | 443 | 515 | 75,5 % | 87,7 % | 2 → 1 | 70 → 70 |
| FR · 5 unités ou plus | 298 | 140 | 232 | 47,0 % | 77,9 % | 0 → 2 | 62 → 53 |
| FR · ensemble | 1372 | 1015 | 1201 | 74,0 % | 87,5 % | 2 → 3 | 181 → 172 |
| EN · adjacents | 606 | 458 | 509 | 75,6 % | 84,0 % | 0 → 0 | 4 → 16 |
| EN · 1 à 4 unités | 107 | 55 | 79 | 51,4 % | 73,8 % | 0 → 0 | 4 → 5 |
| EN · 5 unités ou plus | 53 | 18 | 36 | 34,0 % | 67,9 % | 0 → 0 | 0 → 1 |
| EN · ensemble | 766 | 531 | 624 | 69,3 % | 81,5 % | 0 → 0 | 8 → 22 |

### Contrôle sur les originaux non modifiés

Les corpus publics peuvent contenir des erreurs. Les changements proposés sur ces originaux ne sont donc pas tous des faux positifs. Les signalements sans remplacement sont comptés à part.

| Jeu | Phrases | Changements | Signalements sans remplacement | Phrases avec alerte |
|---|---:|---:|---:|---:|
| PUD FR | 1000 | 75 → 99 | 15 → 17 | 85 → 105 |
| GSD FR | 416 | 57 → 65 | 19 → 18 | 64 → 69 |
| Sequoia FR | 456 | 35 → 39 | 28 → 28 | 55 → 59 |
| PUD EN | 1000 | 14 → 36 | 8 → 8 | 22 → 44 |
| EWT EN | 2077 | 47 → 99 | 45 → 42 | 79 → 122 |

### Durée par phrase en millisecondes

Deux appels de chauffe précèdent les mesures. Les appels sont séquentiels. Le temps écoulé inclut Grammalecte quand il intervient. Les durées dépendent de la machine et de sa charge.

| Jeu | Médiane avant | Médiane après | 95ᵉ percentile avant | 95ᵉ percentile après |
|---|---:|---:|---:|---:|
| controle_fr | 2,28 | 2,35 | 9,04 | 4,15 |
| complexes_fr | 2,03 | 1,68 | 2,76 | 2,29 |
| complexes_en | 0,10 | 0,18 | 0,20 | 0,31 |
| PUD FR | 3,67 | 3,78 | 47,62 | 31,21 |
| GSD FR | 3,28 | 3,37 | 62,98 | 36,93 |
| Sequoia FR | 3,30 | 3,52 | 71,81 | 33,19 |
| PUD EN | 0,35 | 0,59 | 0,72 | 1,04 |
| EWT EN | 0,26 | 0,43 | 12,75 | 6,66 |
