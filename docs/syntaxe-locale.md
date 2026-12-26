# Correction des phrases complexes en français et en anglais

Panacée corrige avec ses modèles C++ sur le processeur. Le mode `local` ajoute Grammalecte pour le français. Le mode `maison` isole les résultats des algorithmes de Panacée. Les modèles et les lexiques sont livrés avec le programme. La correction fonctionne sans clé d’API, sans compte distant et sans licence Antidote.

[Tableaux avant et après](comparaison-syntaxe.md) · [Comparaison indépendante avec Antidote 10](duel-antidote.md) · [Origine des ressources](../data/moteur/ORIGINES.md)

## Résultats à retenir

Par rapport à `33789e3`, le mode local corrige 232 des 298 accords français à distance contre 140 auparavant, et 36 des 53 accords anglais contre 18. Ce banc compte au moins cinq unités syntaxiques entre le sujet et le verbe. Le jeu anglais d’accords porte ici sur quatre couples de formes, avec un effectif réduit. Le face-à-face indépendant teste aussi des verbes ordinaires.

Sur le contrôle français de 230 fautes, le passage de 177 à 184 corrections exactes s’accompagne d’une hausse de 11 à 16 fausses alertes. Le moteur maison seul en corrige 165. L’apport de Grammalecte justifie de le conserver actif. Sur les 1 372 accords français injectés, il fait passer le résultat de 1 172 à 1 201. Le mode local suggère aussi 203 modifications sur les 1 872 originaux de ces corpus, contre 142 en mode maison. Ces originaux n’ont pas été certifiés exempts de fautes.

En anglais, le premier essai indépendant montrait une forte lacune dans l’accord en nombre du nom. Après correction, le second essai passe de 1 à 73 bonnes réponses sur 80 pour cette famille, avec 20 changements sur les 439 témoins anglais toutes familles confondues, contre 15 avant cet ajout.

## Prudence sur le texte courant

Les chiffres ci-dessus et ceux des documents liés décrivent la version 0.1.1. Sur des articles de Wikipédia, cette version modifiait trop d’accords justes : l’arbre rattache parfois le verbe à un nom éloigné, et la règle passait outre l’avis du modèle statistique. Désormais, l’arbre seul ne suffit plus :

- en français, le modèle statistique doit juger la correction plausible, sauf quand la construction ne laisse pas de doute (pronom ou nom collé au verbe, inversion, « entre… et… ») ;
- en anglais, le sujet doit être reconnu par la structure de la phrase, ou garder son lien avec le verbe quand on essaie l’autre flexion.

Mesures du moteur maison sur des articles qui n’ont pas servi au réglage. Chaque alerte a été jugée une à une, sans savoir quelle version l’avait produite. L’orthographe des mots inconnus et la typographie ne sont pas comptées.

| Texte | Mots | Fausses alertes | Vraies fautes signalées |
|---|---:|---:|---:|
| Français | 17 653 | 23 → 18 | 7 → 7 |
| Anglais | 17 469 | 16 → 8 | 1 → 1 |

Le prix, mesuré avec le mode local sur les fautes d’accord ajoutées aux corpus publics :

| Fautes d’accord ajoutées | Fautes | Corrigées, version 0.1.1 | Corrigées maintenant |
|---|---:|---:|---:|
| Français | 1 372 | 1 202 (87,6 %) | 1 152 (84,0 %) |
| Français, accords éloignés | 298 | 232 (77,9 %) | 212 (71,1 %) |
| Anglais | 766 | 624 (81,5 %) | 581 (75,8 %) |
| Anglais, accords éloignés | 53 | 36 (67,9 %) | 30 (56,6 %) |

## Plan d’action et choix techniques

| Étape | Réalisation | Vérification |
|---|---|---|
| 1. Établir la référence | Compiler la référence et la révision courante séparément, avec le même barème | Contrôles français et anglais à l’aveugle, mots et positions d’origine |
| 2. Aligner les mots | Séparer les contractions et possessifs anglais à l’entraînement et à la lecture | Apostrophes droites et courbes, mots composés, positions UTF-16 |
| 3. Améliorer l’analyse | Étiquetage Viterbi, contraintes lexicales et arbre de dépendances avec une racine unique | Étiquettes, rattachements, absence de cycles, contre-exemples avec attraction |
| 4. Résoudre le sujet | Partager la recherche du sujet, réduire les incises successives et reporter les indices vers l’original | Propositions emboîtées, coordinations, phrases inversées, sujets sans déterminant |
| 5. Étendre le français | Attributs et participes, complétives au subjonctif, antécédents locaux des pronoms objets | Participes suivis d’un infinitif, accords avec les verbes d’état, témoins ambigus |
| 6. Étendre l’anglais | Accords du nom et du verbe, auxiliaires, gérondifs, passif, articles et orthographe | Noms composés, pluriels irréguliers, verbes coordonnés, indénombrables |
| 7. Réentraîner et étalonner | Apprendre les confusions en contexte, réentraîner le correcteur français et recalculer la fiabilité des propositions de Grammalecte | Textes réservés, résultats avec et sans Grammalecte, apprentissage reproductible |
| 8. Vérifier la généralisation | Comparer les moteurs sur de nouveaux textes publics après avoir fixé les paramètres | Deux échantillons distincts, variantes fautives et témoins intacts, résultats par famille |

### Analyse des phrases

L’[étiqueteur](../src/moteur/parser.cpp) utilise un perceptron structuré du premier ordre. Les observations comprennent les formes et leurs ambiguïtés des deux côtés. Le décodage Viterbi conserve le meilleur préfixe par étiquette. Les classes fermées autorisées sont tirées du vocabulaire observé dans les lots d’apprentissage. Les auxiliaires français et les nombres ont quelques contraintes supplémentaires.

L’analyseur en dépendances utilise les transitions arc-eager, un [oracle dynamique](https://aclanthology.org/C12-1059/) et des compteurs de verbes conjugués, de délimiteurs et de subordonnants. Pendant l’apprentissage, les indices de nombre sont masqués sur environ la moitié des phrases. Le [générateur d’exemples](../outils/local/cibler.py) introduit des désaccords et substitue des groupes nominaux entiers de même nombre, avec un nom intercalé du nombre opposé. Il produit notamment 2 431 substitutions en français et 1 732 en anglais.

Un essai de [recherche en faisceau](https://aclanthology.org/P11-2033/) à quatre chemins avec mise à jour précoce a été écarté. Sur les lots de développement français à sept passages, l’exactitude des rattachements est passée de 87,6 % à 86,4 % et le débit mesuré d’environ 115 000 à 53 000 mots par seconde. La version distribuée conserve la sélection gloutonne des transitions. Elle emploie un seul analyseur par langue. L’ancien modèle français `accords.bin` n’est plus chargé ni livré.

La [lecture des propositions](../src/moteur/clauses.cpp) retire successivement les segments intercalés, depuis l’intérieur. Chaque lecture possède une table d’indices. Les deux langues suivent les [liens vers le sujet](../src/moteur/subject.cpp) en distinguant le sujet, ses compléments et les membres d’une coordination. Le calcul est borné à six réductions pour éviter des réanalyses excessives sur les listes ou les textes mal ponctués.

### Correction

- Le [correcteur français](../src/moteur/corrector.cpp) utilise les mêmes vues réduites à l’entraînement, à l’étalonnage et en correction. Le calcul des contextes est parallèle. La mise à jour des poids se fait dans l’ordre du corpus. L’entraînement emploie aussi 3 615 paires avec une erreur d’accord ciblée.
- Un [modèle de contexte](../src/moteur/usage.cpp) par langue compare les variantes d’une expression masquée. L’[apprentissage](../src/moteur/usage_train.cpp) utilise une régression logistique multinomiale et met de côté une ligne sur vingt. La forme proposée est contrôlée par le seuil de sa famille et, pour certaines constructions, par le lexique.
- En français, 73 268 indices provenant des définitions et des associations déjà classées par logDice dans le dictionnaire aident à choisir certains rattachements. Par exemple, les chanteuses peuvent accomplir l’action de chanter, les chansons en sont normalement l’objet. Les associations restent des indices et ne résolvent pas toutes les ambiguïtés. Les groupes nominaux multiples, les accords selon le sens et l’usage de politesse de « vous » justifient souvent une abstention.
- Le [lecteur anglais](../src/moteur/english.cpp) utilise les fréquences observées dans les textes, les flexions, des emplois dénombrables attestés et la prononciation initiale de CMUdict. Pour proposer une graphie inconnue, il exige qu’un candidat courant à une édition se détache. Les noms propres, les accents régionaux et certains pluriels collectifs restent difficiles.
- En français, l’[index des préfixes](../src/moteur/spelling.cpp) mutualise le calcul de la distance d’édition, y compris les lettres inversées, les accents et les consonnes doubles. Sur le contrôle français, le 95ᵉ percentile du temps du mode local passe de 9,04 à 4,15 ms par phrase dans cette mesure. Les temps médians de certains corpus publics augmentent avec les nouvelles analyses.
- Les modèles binaires des deux langues occupent environ 39,7 Mio sur disque, contre 42,7 Mio auparavant. Le lexique anglais contient 538 335 formes. Les données françaises d’associations sont extraites hors ligne et le moteur ne consulte pas la base SQLite à chaque phrase.

## Vérification et reproduction

Le banc d’avant et après exécute 10 481 phrases par version et par mode, dont des témoins, avec 4 100 fautes annotées. Les patrons construits et les jeux de mise au point mesurent la couverture des constructions travaillées. Leurs résultats ne constituent pas une estimation du taux de réussite en rédaction libre. Les jeux `corpus_fr`, `controle_fr` et `corpus_en` sont mesurés par agrégats. Les résultats du [second échantillon de comparaison](duel-antidote.md) donnent un contrôle supplémentaire sur d’autres sources.

Les sept suites CTest ont réussi. Les tests instrumentés du moteur et du fournisseur local passent sous AddressSanitizer, UndefinedBehaviorSanitizer et LeakSanitizer. Un contrôle complémentaire avec 2 400 entrées générées vérifie que les 4 070 signalements restent ordonnés et correspondent au texte, y compris avec des caractères supplémentaires Unicode. Les 3 246 arbres vérifiés ont chacun une racine unique et aucun cycle. Ce contrôle ne juge pas la qualité grammaticale. Une installation dans un préfixe temporaire a aussi été testée en français et en anglais.

### Compiler et mesurer

Les dépendances sont celles du [projet](../README.md), avec Python 3.10 ou plus récent et le module système Grammalecte. Pour les mesures de cette révision, la version de Grammalecte est 2.1.2. Le script de comparaison compile les deux versions en mode Release. Le dépôt doit contenir `33789e3`.

```bash
cmake -S . -B build -G Ninja
cmake --build build --parallel 6
ctest --test-dir build --output-on-failure
outils/local/comparer.sh /tmp/panacee-corpus
```

Le [script](../outils/local/comparer.sh) crée un dossier de comparaison et y écrit le rapport et les quatre tableaux de mesures. Les appels se font directement au fournisseur, sauf le test de découpage qui utilise la session de la fenêtre. Ajouter `--hors-ligne` au script de comparaison pour réutiliser exclusivement les fichiers vérifiés présents dans le dossier.

[Moteur maison avant](mesures-syntaxe/avant-maison.tsv) · [après](mesures-syntaxe/apres-maison.tsv) · [Mode local avant](mesures-syntaxe/avant-local.tsv) · [après](mesures-syntaxe/apres-local.tsv)

### Reconstruire les données

```bash
outils/local/entrainer.sh /tmp/panacee-corpus build
outils/local/entrainer.sh /tmp/panacee-corpus build --hors-ligne
```

La première commande récupère les sources publiques manquantes. La seconde permet de reconstruire les mêmes ressources à partir du cache. Les [empreintes des sources](../outils/local/sources.sha256) sont vérifiées dans les deux cas. Certaines adresses, notamment les exports Tatoeba, publient des fichiers qui évoluent. Conserver les archives vérifiées pour reproduire exactement la mesure. Une empreinte différente arrête la reconstruction.

Le [script bilingue](../outils/local/entrainer.sh) réutilise le lexique français livré, ou celui désigné par `PANACEE_LEXIQUE_FR`. Il régénère les associations si le dictionnaire de Panacée est présent, sinon il reprend le fichier livré. La reconstruction complète a été exécutée hors ligne. Les deux entraînements du correcteur français avec 8 et 12 fils ont produit le même fichier binaire sur le poste de mesure.

| Sous `sortie/` du dossier de travail | Destination dans le dépôt |
|---|---|
| `langues.bin` | `data/langues.bin` |
| `moteur/analyseur.bin`, `correcteur.bin`, `usage.bin`, `associations.bin` | `data/moteur/` |
| `moteur/en/lexique.bin`, `analyseur.bin`, `correcteur.bin`, `mots.bin`, `CMUdict-LICENSE` | `data/moteur/en/` |
| `fiabilite.tsv` | `src/local/fiabilite.tsv` |

Le script `outils/local/entrainer.sh` laisse les sorties dans le dossier de fabrication. Le script `outils/entrainer.sh` reconstruit en plus le lexique français d’origine et remplace les données du dépôt. Après changement des ressources, relancer la configuration puis la compilation. L’analyseur et son modèle doivent provenir de la même version.
