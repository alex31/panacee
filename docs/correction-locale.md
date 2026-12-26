# Correction locale bilingue, première étape

Ce document décrit la version `33789e3`. Pour le moteur actuel, consulter le [nouveau plan et les mesures](syntaxe-locale.md) et la [comparaison indépendante](duel-antidote.md). Les commandes de cette page se rapportent aux scripts de la révision historique.

La version de référence est `eb60ee7`. Le [tableau comparatif](comparaison-locale.md) porte sur le parcours « Corriger en local », avec Grammalecte 2.1.2 pour le français. Toutes les corrections ont été obtenues hors ligne, sans Antidote ni API d’IA.

[Mesures détaillées avant](local-avant.tsv) · [Mesures détaillées après](local-apres.tsv)

## Plan d’action réalisé

| Étape | Modification | Vérification |
|---|---|---|
| 1. Référence | Compilation séparée de la version initiale et du nouveau code | Mêmes corpus, fournisseur et méthode de notation |
| 2. Découpage et langue | Phrases entières, citations, mots fréquents et trigrammes de lettres | Bloc bilingue, fin de ligne de courriel, phrase de 327 caractères, émojis et positions UTF-16 |
| 3. Propositions | Analyse des incises, relatives et complétives, y compris les relatives anglaises sans pronom | Sujet éloigné, coordination, subjonctif, temps composés et COD antéposé |
| 4. Fusion | Seuils par règle et distance, vérification de l’original en cas de conflit | Alertes en cascade, corrections indépendantes, alternatives et secours sans Python |
| 5. Anglais | Lexique, analyseur et règles de construction indépendants du français | Auxiliaires, présent, formes contractées, possessifs, articles et exceptions |
| 6. Entraînement ciblé | Exemples corrects et fautifs avec un nom intercalé de nombre opposé | Lots officiels distincts pour l’entraînement, le réglage et les mesures |
| 7. Livraison | Données incluses dans la compilation et l’installation | Tests unitaires, sélection bilingue dans la fenêtre, acceptation, annulation et comparaison |

## Comportement

Le mode `local` détecte la langue par phrase. Le mode `maison` effectue le même travail sans appeler Grammalecte. Le mode `grammalecte` s’applique seulement au français. Ces trois chemins n’utilisent ni clé d’API ni service distant.

Le découpage est propre au fournisseur local. Une phrase peut dépasser les 300 caractères visés par la fenêtre, avec une limite de secours à 12 000 unités UTF-16. Les erreurs restent positionnées dans le texte original. Les coordonnées retournées par les analyses abrégées, les substitutions de plusieurs mots et Grammalecte sont ramenées à ces positions.

Une phrase comme « Il faut que le mécanicien qui a réparé les freins prend le volant » est d’abord lue au complet. Pour choisir le mode du dernier verbe, Panacée relit aussi « Il faut que le mécanicien prend le volant ». Le déclencheur du subjonctif redevient visible et la suggestion devient « prenne ». L’analyse de « qui a réparé les freins » reste disponible pour les erreurs internes. Le même mécanisme rapproche « The files » de « are missing » dans « The files the engineer reviewed are missing ».

En français, l’analyseur général reste disponible. Un second modèle intervient dans les structures imbriquées. Les deux utilisent les mêmes étiquettes. Lorsqu’un sujet nominal moins évident n’est justifié que par l’arbre, une seconde analyse vérifie que le verbe corrigé lui reste rattaché. Les formes lexicalement ambiguës, les collectifs et les coordinations incertaines appellent l’abstention.

Grammalecte relit le français après les corrections de Panacée. En présence d’alertes proches, il peut aussi relire le texte initial. L’arbitrage conserve les positions de départ et les alternatives compatibles. Par exemple, passer de « a montré » à « à montré » peut déclencher une transformation indue en « à montrer ». Une telle cascade est rejetée en l’absence de confirmation. Les seuils de la [table de fiabilité](../src/local/fiabilite.tsv) reposent sur 1 888 phrases originales et 1 943 variantes. Les groupes de moins de 15 observations se rabattent sur une famille plus large.

Le premier moteur anglais couvre notamment `be`, `have`, `do`, la troisième personne du présent, les modaux, les participes et plusieurs constructions fréquentes. Le fichier [des règles anglaises](../data/moteur/en/regles.txt) utilise la même syntaxe que [le fichier français](../data/moteur/regles.txt).

## Données et limites

- Les [origines et licences](../data/moteur/ORIGINES.md) sont livrées avec les données. Le lecteur anglais exploite 536 968 formes. L’ajout de l’anglais et du modèle spécialisé français représente environ 18 Mio de fichiers compressés. Les deux langues sont chargées à la demande.
- Les variantes d’entraînement ajoutent une erreur par phrase retenue. Sur 6 148 variantes françaises, 1 622 comportent un nom ou un pronom intercalé de nombre opposé. En anglais, ces effectifs sont 1 213 et 235. Le lecteur conserve les étiquettes et les dépendances de l’original.
- Les jeux publics de mesure proviennent des lots de test [PUD français](https://universaldependencies.org/treebanks/fr_pud/index.html), [PUD anglais](https://universaldependencies.org/treebanks/en_pud/index.html), [GSD](https://universaldependencies.org/treebanks/fr_gsd/index.html), [Sequoia](https://universaldependencies.org/treebanks/fr_sequoia/index.html) et [EWT](https://universaldependencies.org/treebanks/en_ewt/index.html). PUD et EWT ont déjà été explorés dans l’étude préalable. Les jeux construits ont guidé le développement. Les corpus généralistes français du dépôt sont évalués sans en afficher les phrases.
- Les accords artificiels mesurent la restitution de la forme originale. Ils ne reproduisent pas toute la variété des erreurs spontanées. Un complément ambigu, une ellipse, une construction rare ou une erreur de sens peuvent encore échapper au moteur. L’anglais n’offre pas de vérification orthographique exhaustive. Le style et les dictionnaires restent français.
- Les bornes de la seconde lecture évitent de multiplier les analyses sur les énumérations ou les blocs sans ponctuation. La détection de langue peut hésiter sur une phrase très courte. Les noms collectifs britanniques et les inversions ambiguës sont volontairement traités avec prudence.

## Vérifications de livraison

- Les sept suites CTest passent, soit 485 cas avec les initialisations et nettoyages Qt. Les tests de communication utilisent des serveurs factices.
- La fenêtre a été testée sur une sélection bilingue avec un émoji. La correction globale et son annulation laissent le reste du document inchangé.
- Une installation dans un préfixe temporaire a été utilisée hors du dossier de compilation, avec une configuration vide. Cinq exemples ont été exécutés dans trois configurations, en mode maison, en local avec Grammalecte et en local sans Python.
- Les tests instrumentés du moteur et du fournisseur local passent sous AddressSanitizer, UndefinedBehaviorSanitizer et LeakSanitizer. Un essai complémentaire sur 1 500 suites de mots générées vérifie que les 942 suggestions sont ordonnées, sans chevauchement et correspondent au texte UTF-16. Cet essai ne note pas leur qualité linguistique.
- Les modèles compilés et les tables de détection et d’arbitrage ont été reconstruits à l’identique à partir des sources en cache.

## Reproduire les mesures

Il faut un dépôt Git contenant la révision de référence, les dépendances de compilation de Panacée, `pkg-config`, Python 3.10 ou plus récent et le module système Grammalecte. Depuis la racine du dépôt, choisir un dossier de travail distinct du code source. Le premier lancement lit les fichiers publics manquants et vérifie leurs [empreintes](../outils/local/sources.sha256).

```sh
outils/local/comparer.sh /tmp/panacee-corpus
outils/local/comparer.sh /tmp/panacee-corpus --hors-ligne
```

Le [script de comparaison](../outils/local/comparer.sh) compile deux versions en mode Release dans un dossier temporaire annoncé au démarrage. Il produit `avant.tsv`, `apres.tsv` et `comparaison.md`. Il passe par le fournisseur direct, sauf pour `bench/decoupage.tsv` qui utilise la session de la fenêtre. La notation fait appel à `Corpus::score`. Le temps mesuré varie avec la machine et la charge.

Le [générateur de fautes](../outils/local/accords_ud.py) considère les verbes conjugués dont le sujet précède le prédicat, avec un nombre connu et sans coordination explicite de ce sujet. Parmi les liens exploitables d’une phrase, il retient le plus long et inverse le nombre du verbe. Les annotations ne sont pas transmises au correcteur. Les [patrons](../outils/local/patrons.py) sont générés séparément.

## Reconstruire les données

La fabrication des données bilingues est indépendante de la mesure. Elle réutilise le lexique et le correcteur français existants. La fabrication de ces deux fichiers est décrite dans le [guide du projet](../README.md).

```sh
cmake -S . -B build -G Ninja
outils/local/entrainer.sh /tmp/panacee-corpus build
outils/local/entrainer.sh /tmp/panacee-corpus build --hors-ligne
```

Le [script d’entraînement](../outils/local/entrainer.sh) écrit dans `sortie/` du dossier choisi. Il n’écrase pas les données du dépôt. Les deux commandes montrent le premier lancement puis la variante hors ligne, une fois les sources présentes. La calibration de Grammalecte est facultative à cette étape.

| Fichier produit sous `sortie/` | Destination dans le dépôt |
|---|---|
| `langues.bin` | `data/langues.bin` |
| `moteur/accords.bin` | `data/moteur/accords.bin` |
| `moteur/en/lexique.bin` et `moteur/en/analyseur.bin` | `data/moteur/en/` |
| `fiabilite.tsv` | `src/local/fiabilite.tsv` |

Après mise à jour des données, relancer la configuration puis la compilation. Les fichiers de règles sont copiés à la configuration. Les tables de langue et de fiabilité sont intégrées par Qt.
