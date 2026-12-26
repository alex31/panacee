# Correction locale avant et après

Référence `eb60ee7`. Les deux mesures utilisent le fournisseur local avec Grammalecte installé. Les flèches vont de la référence à la nouvelle version. Le taux indique la proportion des fautes attendues dont le remplacement est exact. Une mauvaise correction touche une faute sans la réparer. Les autres modifications sont situées hors des fautes attendues et comptent comme fausses alertes sur les jeux annotés.

## Corpus existants et jeux construits

| Jeu | Fautes | Corrigées avant | Corrigées après | Taux avant | Taux après | Mal corrigées | Autres modifications |
|---|---:|---:|---:|---:|---:|---:|---:|
| Contrôle FR | 230 | 176 | 177 | 76,5 % | 77,0 % | 1 → 2 | 13 → 11 |
| Corpus FR | 54 | 40 | 40 | 74,1 % | 74,1 % | 2 → 3 | 0 → 0 |
| Corpus EN | 16 | 0 | 9 | 0,0 % | 56,3 % | 0 → 0 | 0 → 0 |
| Phrases complexes FR | 36 | 5 | 36 | 13,9 % | 100,0 % | 0 → 0 | 8 → 0 |
| Phrases complexes EN | 34 | 0 | 34 | 0,0 % | 100,0 % | 0 → 0 | 6 → 0 |
| Découpage et mélange des langues | 8 | 4 | 8 | 50,0 % | 100,0 % | 0 → 0 | 2 → 0 |
| Patrons FR | 720 | 256 | 720 | 35,6 % | 100,0 % | 24 → 0 | 125 → 0 |
| Patrons EN | 288 | 0 | 288 | 0,0 % | 100,0 % | 0 → 0 | 6 → 0 |

Les trois premières lignes utilisent les corpus préexistants. Les autres jeux ont servi à la mise au point. Les patrons font varier le nombre, le nom et le verbe dans des structures répétées. Ces résultats illustrent la couverture des constructions visées, sans prédire les performances sur un texte libre.

## Accords dans les phrases publiques modifiées

Une seule faute est ajoutée dans chaque phrase retenue. La mesure porte sur le verbe admissible le plus éloigné de son sujet. En anglais, cet essai porte sur is/are, was/were, has/have et does/do. Les sélections des deux langues diffèrent. On compare chaque ligne dans le temps.

| Jeu | Fautes | Corrigées avant | Corrigées après | Taux avant | Taux après | Mal corrigées | Autres modifications |
|---|---:|---:|---:|---:|---:|---:|---:|
| PUD FR | 847 | 524 | 606 | 61,9 % | 71,5 % | 0 → 0 | 121 → 102 |
| GSD FR | 285 | 210 | 228 | 73,7 % | 80,0 % | 2 → 1 | 53 → 44 |
| Sequoia FR | 240 | 151 | 181 | 62,9 % | 75,4 % | 3 → 1 | 38 → 35 |
| PUD EN | 407 | 0 | 267 | 0,0 % | 65,6 % | 0 → 0 | 9 → 1 |
| EWT EN | 359 | 0 | 264 | 0,0 % | 73,5 % | 0 → 0 | 8 → 7 |

### Par distance entre la tête du sujet et le verbe

Les unités sont les mots syntaxiques Universal Dependencies, ponctuation comprise. Les totaux sont pondérés par le nombre de cas de chaque corpus. Les textes parallèles PUD sont comptés dans leur langue respective.

| Jeu | Fautes | Corrigées avant | Corrigées après | Taux avant | Taux après | Mal corrigées | Autres modifications |
|---|---:|---:|---:|---:|---:|---:|---:|
| FR · adjacents | 487 | 400 | 432 | 82,1 % | 88,7 % | 1 → 0 | 59 → 49 |
| FR · 1 à 4 unités | 587 | 393 | 443 | 67,0 % | 75,5 % | 4 → 2 | 81 → 70 |
| FR · 5 unités ou plus | 298 | 92 | 140 | 30,9 % | 47,0 % | 0 → 0 | 72 → 62 |
| FR · ensemble | 1372 | 885 | 1015 | 64,5 % | 74,0 % | 5 → 2 | 212 → 181 |
| EN · adjacents | 606 | 0 | 458 | 0,0 % | 75,6 % | 0 → 0 | 15 → 4 |
| EN · 1 à 4 unités | 107 | 0 | 55 | 0,0 % | 51,4 % | 0 → 0 | 1 → 4 |
| EN · 5 unités ou plus | 53 | 0 | 18 | 0,0 % | 34,0 % | 0 → 0 | 1 → 0 |
| EN · ensemble | 766 | 0 | 531 | 0,0 % | 69,3 % | 0 → 0 | 17 → 8 |

## Contrôle sur les originaux non modifiés

Les corpus publics peuvent contenir des erreurs. Les changements proposés sur ces originaux ne sont donc pas tous des faux positifs. Les signalements sans remplacement sont comptés à part.

| Jeu | Phrases | Changements | Signalements sans remplacement | Phrases avec alerte |
|---|---:|---:|---:|---:|
| PUD FR | 1000 | 74 → 75 | 17 → 15 | 86 → 85 |
| GSD FR | 416 | 58 → 57 | 20 → 19 | 65 → 64 |
| Sequoia FR | 456 | 34 → 35 | 31 → 28 | 55 → 55 |
| PUD EN | 1000 | 33 → 14 | 136 → 8 | 55 → 22 |
| EWT EN | 2077 | 190 → 47 | 543 → 45 | 380 → 79 |

## Durée par phrase en millisecondes

Deux appels de chauffe précèdent les mesures. Les appels sont séquentiels, le temps écoulé inclut Grammalecte quand il intervient. L’ancienne version écartait les passages identifiés comme anglais. Ses durées en anglais correspondent souvent à cette seule détection.

| Jeu | Médiane avant | Médiane après | 95ᵉ percentile avant | 95ᵉ percentile après |
|---|---:|---:|---:|---:|
| controle_fr | 2,30 | 2,40 | 7,63 | 9,35 |
| complexes_fr | 1,75 | 1,94 | 2,61 | 2,54 |
| complexes_en | 0,01 | 0,11 | 75,17 | 0,20 |
| PUD FR | 3,73 | 3,95 | 50,31 | 50,28 |
| GSD FR | 3,30 | 3,40 | 71,81 | 66,15 |
| Sequoia FR | 3,48 | 3,73 | 80,58 | 73,28 |
| PUD EN | 0,01 | 0,28 | 86,93 | 0,65 |
| EWT EN | 0,02 | 0,31 | 123,95 | 14,00 |
