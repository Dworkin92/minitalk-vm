# myVM — Journal de développement

> Journal minimal, mis à jour à chaque séance.
> Convention : les entrées les plus récentes en **tête** de liste.

---

## Réalisé (état courant)

**v0.7 — objets du langage (arrays), 24 tests OK** *(validé sur MinGW le 30/12/2026 ; `NEW_ARRAY`/`ARRAY_GET`/`ARRAY_SET`/`ARRAY_LEN`, `OBJ_ARRAYBUF`, arrays imbriqués correctement collectés)*

**v0.6 — D8 : fenêtre de registres + CALL/RETURN, 22 tests OK** *(validé sur MinGW le 28/12/2026 ; la VM devient une machine à appels : fenêtres par appel, récursion, croissance de pile, GC racines=pile+pool+code)*

**v0.5 — constant pool + `LOAD_CONST`, 17 tests OK** *(validé sur MinGW le 28/12/2026 ; `constant_zone` active, porte de sortie des grands entiers et des valeurs non immédiates)*

**v0.4 — sweep réel / free-list + OP_DIV/OP_MOD, 16 tests OK** *(validé sur MinGW le 28/11/2026 ; le heap libère et réutilise réellement la mémoire, arithmétique entière complète)*

**v0.3 — NaN-boxing des valeurs, 12 tests OK** *(validé sur MinGW le 31/10/2026 ; `Value` = 64 bits taggués, GC à test de tag O(1))*

**v0.2 — encodage compact 64 bits, 11 tests OK** *(validé sur MinGW le 31/10/2026, compilation sans warning du premier coup ; code publié sur GitHub : `Dworkin92/minitalk-vm`)*

**v0.1 — VM minimale fonctionnelle, 10 tests OK** *(code publié sur GitHub : `Dworkin92/minitalk-vm`)*

- VM à registres (32), bytecode en instructions fixes de 16 octets.
- Opcodes : `HALT, LOAD, ADD, SUB, MUL, JUMP, JUMP_IF, PRINT`.
- Heap en 3 zones (objets / constantes / code), tableau de 1024 pages de 16 Mo par zone, allocation à la demande.
- Chunks contigus avec `ChunkHeader` de 8 octets (`size` totale), alignement 8 octets.
- Bytecode chargé comme objet (`CodeObject` + instructions dans `code_zone`), exécution validée (`R3 = 30`, boucle somme 0→5 = 15).
- GC mark-and-sweep avec garde-fou `heap_is_ptr` (racines explicites).
- 10 tests unitaires, sortie détaillée, tous verts.

---

## Historique

### Mercredi 30 décembre 2026 (v0.7 : objets du langage — arrays)

- **Chantier 5 réalisé** (§9 item 6). Fichiers modifiés (7) : `types.h`, `memory.h`, `memory.c`, `vm.c`, `utils.h`, `test.c`, `main.c` (bannière enfin à jour + type du chunk elements). `value.h`, `vm.h`, `loader.h/c` ne changent pas.
- **Nouveaux opcodes** : `OP_NEW_ARRAY` (15, taille dans l'immédiat, éléments initialisés à nil), `OP_ARRAY_GET` (16, index dans un slot, type + bornes vérifiés), `OP_ARRAY_SET` (17), `OP_ARRAY_LEN` (18). Le bytecode sait désormais créer et manipuler des structures de données.
- **`OBJ_ARRAYBUF` (type 8)** pour les chunks de données d'array : `Value[]` **traversés par `gc_mark`** (comme le pool de constantes) — la « subtilité connue » du 28/12 est réglée proprement : les arrays imbriqués sont correctement collectés.
- **Bug latent attrapé à la relecture** (le 2e du genre !) : depuis la v0.4, `gc_mark` sur un `OBJ_ARRAY` marquait les *valeurs* des éléments mais **jamais le chunk `elements` lui-même** → un sweep réel pouvait libérer le buffer d'un array vivant (`arr->elements` dangling). Jamais tiré car aucun test ne réutilisait la mémoire après un `gc_collect` sur un array. Correctif : `gc_mark(heap, value_ptr(arr->elements))` explicite. Leçon : le pattern « on traverse les enfants » doit toujours se demander *qui marque le conteneur des enfants*.
- **Tests 23-24** : `test_new_array_ops` (création, SET/GET, LEN, élément non écrit = nil, array dans le heap) ; `test_gc_nested_arrays` — array dans array (PTR dans un chunk `ARRAYBUF`), garbage isolé et **recyclé** (le probe doit retomber sur son adresse), inner intact et toujours atteignable par `outer[0]` → **24 tests au total**.
- **Validation par simulation** : programmes des tests + scénario GC imbriqué par trace — et leçon de methodologie : la simulation n'avait pas pu attraper le bug du chunk elements (elle modélisait le GC par objets, pas par chunks) ; c'est la relecture C qui l'a trouvé. Prochaine évolution de la simulation : modéliser le heap par chunks avec types.
- **À faire côté Jean-Marc** : ✅ **fait** — après correction des macros `ARRAY_*` (immédiat manquant, attrapé par le compilateur MinGW) : **24/24 tests OK** (0.061 s). Commit v0.7 + push à effectuer.

### Lundi 28 décembre 2026, après-midi (v0.6 : D8 — fenêtre de registres + CALL/RETURN)

- **Le grand chantier est réalisé** — la VM devient une machine à appels. Fichiers modifiés (9) : `types.h`, `memory.h`, `memory.c`, `vm.h` (réécrit), `vm.c` (réécrit), `loader.h`, `loader.c`, `utils.h`, `test.c`. **`main.c` et `value.h` ne changent pas.**
- **Ce qui disparaît** : les 32 registres universels (`Register`, `vm->registers`, `vm->ip`) — tous les accès passent par la fenêtre : `vm->base[slot]`, les opérandes 4 bits devenant des offsets relatifs à `base` (§10 enfin réel).
- **Implémentation** :
  - `Frame` C **hors slots** (§10 respecté) : `return_pc`, `caller_base` **en offset**, `caller_code`, `func_slot`. **Le point clé anti-bug : jamais de pointeur vers la pile dans une frame** — la pile est realloc-able (croissance ×2), un `caller_base` pointeur serait invalidé au beau milieu d'une récursion ;
  - `CALL r_f, k` : fonction au slot `r_f` (PTR `CodeObject`), args aux slots `r_f+1..r_f+k` ; la fenêtre callee démarre à `base + r_f + 1` → ses slots 0..k-1 sont les arguments ; retour posé dans le slot `r_f` du caller ;
  - `CodeObject.max_stacksize` par prototype (§10) ; croissance de la pile (×2, depuis 64 slots) et des frames (×2, depuis 16) à la demande ;
  - `LOAD_EXT`/`STORE_EXT` : offset 40 bits via l'immédiat, bornes vérifiées — l'échappatoire des fenêtres > 16 slots ;
  - `vm_new_function(vm, code, length, max_stacksize)` : fonctions appelables, référencées par `value_ptr(co)` — posées dans le **constant pool** (les constantes peuvent enfin être des fonctions) ;
  - `vm_gc_collect(vm)` : racines = code + bytecode + pool + **pile entière** ; `gc_mark` apprend à traverser `OBJ_CONST` (le compte d'éléments se déduit de la taille totale du chunk — D3 encore utile). Conservateur sur les fenêtres recyclées : documenté, sûr ;
  - `vm_load_bytecode` : fenêtre par défaut 16 slots (API préservée).
- **Simulation complète** (interpréteur VM entier en JS, pas des fragments) : elle a attrapé un bug de scénario (mon `ADD` écrasait le slot d'argument au lieu de l'additionner). Validés : `double(21)=42`, **`fact(5)=120` en récursion**, croissance de pile pendant l'appel + **restauration par offsets** (le vrai piège), 2e appel propre, EXT, GC racines, re-exécution après GC.
- **Tests** : les 11/12/16/17 passent de `vm->registers` à `vm->base` (comportement constant, programmes inchangés) ; **5 nouveaux tests 18-22** : `test_call_simple`, `test_call_recursive_fact` (récursion !), `test_stack_growth`, `test_load_store_ext`, `test_gc_stack_roots` (le bytecode d'une fonction ne doit pas finir en free-list ; re-exécution après GC) → **22 tests au total**.
- **Bug attrapé à la validation (le retour du `0xC0000005` !)** : les 21 premiers tests verts, crash d'accès mémoire au test 22. Postmortem : le **tampon d'instructions** était typé `OBJ_CODE` depuis la v0.1 — et depuis la v0.4, `gc_mark` *traverse* les `OBJ_CODE` en lisant leurs données comme un `CodeObject`. Il lisait donc un **mot d'instruction** comme le champ `co->code` et déréférençait du bytecode comme une adresse (le `LOAD_CONST(1,0)` ≈ 0xA08 → écriture près de l'adresse 0 → `0xC0000005`, signature parfaite). Le bug dormait depuis la v0.4 : **aucun test ne marquait jamais un `CodeObject` avant le test 22** — le premier client de la branche `OBJ_CODE` de `gc_mark`. Correctif : nouveau type **`OBJ_CODEBUF`** pour les tampons d'instructions (marqués mais jamais traversés) ; fichiers retouchés : `memory.h`, `loader.c`. Leçon consignée : la simulation JS n'a pas attrapé celui-là — elle modélisait le GC par *noms* de chunks, pas par *types* ; la prochaine simulation GC modélisera le dispatch par type de chunk.
- **Subtilité connue relevée au passage** (pas un bug aujourd'hui) : les chunks de données d'array (`ArrayObject.elements`) sont typés `OBJ_INT` dans `main.c`/`test.c` alors qu'ils contiennent des `Value` — marqués mais non traversés ; sans effet tant que leurs éléments ne référencent pas d'objets *avec descendance* (arrays imbriqués). À typer proprement (`OBJ_ARRAYBUF` ?) quand les objets du langage arriveront.
- **À faire côté Jean-Marc** : ✅ **fait** — après le correctif `OBJ_CODEBUF` : **22/22 tests OK** sur MinGW (0.058 s). Commit v0.6 + push à effectuer.

### Lundi 28 décembre 2026 (v0.5 : constant pool + `LOAD_CONST`)

- **Chantier 4 réalisé**. Fichiers modifiés (8) : `types.h`, `memory.h`, `vm.h`, `vm.c`, `loader.h`, `loader.c`, `utils.h`, `test.c`.
- **Design** :
  - `OP_LOAD_CONST` (opcode 10) : `R[reg1] = pool[immediate]`, l'immédiat 40 bits servant d'**index** (vérifié aux bornes, diagnostic + arrêt sinon) ;
  - `vm_load_constants(vm, constants, count)` : alloue le pool dans **`constant_zone`** (nouveau type `OBJ_CONST`), `memcpy` des `Value` ; la VM stocke `constants` + `constant_count` ;
  - porte de sortie des constantes **> ±549 milliards** (l'immédiat 40 bits) et des **valeurs non immédiates** : doubles, nil, booleans — et plus tard strings/objets ;
  - NB GC consigné : si des constantes deviennent des pointeurs, le pool devra compter dans les racines du `gc_collect` (comme le `CodeObject`).
- **Section pédagogique ajoutée au cahier §4.5** (demande de Jean-Marc après l'exploration du 26/12) : pourquoi le NaN-boxing marche (IEEE 754, espace quiet NaN), ce qu'il coûte (densité, pas de `long double` boxé), et la porte de sortie « objets typés du heap » si la densité manque un jour.
- **Nouveau test 17** `test_load_const` : constante entière **10^12** (impossible en immédiat), double, nil, true, pool dans `constant_zone` → **17 tests au total**.
- **À faire côté Jean-Marc** : ✅ **fait** — **17/17 tests OK** sur MinGW du premier coup. Commit v0.5 + push à effectuer.

### Dimanche 26 décembre 2026 — exploration « VM concurrente » (piste ÉCARTÉE)

- Jean-Marc a exploré une refonte radicale de la VM : exécution concurrente (threads, mémoire locale/partagée, sémaphores, ticks, swap, ordonnanceur), manipulation directe des types de base (char, int16/32/64, float, double, long double, strings, bytearrays), multiples zones (code, constantes, tas, pile).
- **Cadrage effectué** : cible backend/serveur concurrent, ticks déterministes ; typage : le NaN-boxing a été réexpliqué en détail et le choix est confirmé — **valeurs universelles dynamiques, langage dynamique**. La réconciliation types denses/dynamisme était identifiée : types de base = objets typés du heap (buffers bruts : bytearrays, typed arrays), la `Value` restant tagguée ; le `long double` vivrait dans le heap.
- **Décision : piste écartée** (coût/per complexité bien trop élevés pour les projets actuels). On **rester sur le design actuel** : myVM v0.4 (NaN-boxing + GC réel + fenêtre D8 à venir).
- Ce qui aurait survécu en cas de refonte : encodage compact, heap chunké/free-list, zones, méthode de travail. La discussion reste valable comme point de départ **si** un futur projet exige vraiment la concurrence.
- Leçon utile : le NaN-boxing mérite une section pédagogique dans le cahier (l'explication IEEE 754 de cette séance) — les valeurs universelles ont un coût (densité mémoire, pas de types bruts) qu'il faut connaître avant d'ajouter des types au langage.

- **Complément v0.4 (suite de séance)** : ajout de **`OP_DIV`/`OP_MOD`** (opcodes 8/9, repérés par Jean-Marc en relisant `types.h` — il manquaient à côté d'ADD/SUB/MUL). Sémantique C99 : division entière tronquée vers zéro (`-20/6 = -3`), reste au signe du dividende (`-20%6 = -2`) ; **diviseur nul → diagnostic + `exit(1)`** (pas d'infini IEEE, même choix strict que MiniTalk ; les exceptions viendront avec la fenêtre D8). Fichiers modifiés : `types.h`, `vm.c`, `utils.h`, `test.c` (nouveau test 16 `test_div_mod` : positifs, négatifs, borne `6/1`). **16 tests au total.** ✅ *Validé sur MinGW le 28/11 au soir : 16/16 OK (après correction d'un bug dans mon propre test — opérandes inversés dans `INST_DIV(8, 2, 1)` : les arguments sont des numéros de registres, pas des constantes ; le diviseur 1 est maintenant chargé explicitement dans R9).*

### Samedi 28 novembre 2026 (v0.4 : sweep réel / free-list)

- **Chantier 3 réalisé** : le sweep libère désormais **réellement** la mémoire. Fichiers modifiés : `memory.h`, `memory.c`, `test.c` (les 8 autres ne changent pas). Livrés en **cartes de téléchargement individuelles** (première application de la convention de livraison du 31/10).
- **Design** :
  - free-list **par page** (`MemoryPage.free_list`), chunks libres chaînés par leur premier mot de données — aucun champ header ajouté, D3 préservée (le parcours `h += h->size` reste cohérent) ;
  - **fusion (coalescing)** : les runs de chunks morts adjacents fusionnent en un seul gros chunk libre, gratuite grâce au parcours séquentiel du sweep ;
  - **rembobinage** : un run mort qui touche le sommet recule `free_ptr` au lieu d'entrer en free-list ;
  - allocation : **free-list d'abord (premier ajuste, avec scission du reliquat si ≥ 16 octets)**, puis bump-pointer ; reliquat < 16 absorbé dans le chunk (slack assumé) ;
  - **conséquence rendue obligatoire** : `gc_mark` traverse les `OBJ_CODE` (le tableau d'instructions est marqué comme enfant) — depuis que le sweep détruit, un bytecode non racine serait écrasé.
- **Deux vrais bugs attrapés avant livraison** :
  1. *(relecture du C)* **entrées de free-list périmées entre cycles GC** : un chunk déjà libéré, re-fusionné au cycle suivant, serait re-chaîné → doublons → chevauchements. Correctif : la free-list est **reconstruite à chaque sweep** (vidée en tête de page ; tout chunk libre est non-marqué donc repart obligatoirement dans un run) ;
  2. *(simulation)* LIFO de la free-list : le dernier run fermé est en tête de liste — comportement vérifié et assumé, pas de bug.
- **Validation par simulation JS (2 passes)** : rembobinage, réutilisation en milieu de page, fusion + scission (96→72→24→0), exact fit, slack absorbé, cycles GC répétés, deux runs séparés par un survivant (pas de fausse fusion), **aucun chevauchement** (assertions dédiées), intégrité des survivants.
- **Nouveaux tests 13-15** : `test_free_list_bump_rewind` (rembobinage + réutilisation), `test_free_list_reuse_midpage` (fusion b+c, réutilisation + reliquat de scission, survivants intacts), `test_free_list_exact_fit` (72 octets exacts dans un run fusionné, 64 octets utilisables) → **15 tests au total**.
- **À faire côté Jean-Marc** : ✅ **fait** — 14/15 au premier essai (seul échec : un bug dans mon propre test — `strcpy` d'une chaîne trop courte, et latente : 64+NUL aurait débordé le chunk), corrigé et republicé, **15/15 tests OK** au second. Commit v0.4 + push à effectuer.

### Samedi 31 octobre 2026 — séance 3 (v0.3 : NaN-boxing)

- **Chantier 2 réalisé : NaN-boxing des valeurs** (`value.h`, nouveau fichier — le projet passe à 11 fichiers) :
  - `Value` = `uint64_t` : les **doubles** vivent dans leurs bits natifs IEEE 754 ; int 48 bits signés, pointeur heap, nil, true, false vivent dans l'espace **quiet NaN** (tag sur 3 bits en 50..48, payload 48 bits) ;
  - `gc_mark` prend un `Value` et ne suit que les `TAG_PTR` : **test O(1)** — le garde-fou `heap_is_ptr` (D5) quitte le chemin du GC (conservé pour tests/debug) ;
  - `gc_mark_roots`/`gc_collect` prennent des tableaux de `Value` (`value_ptr(...)` pour les racines) ;
  - registres VM = `Value` taggués ; `JUMP_IF` saute sur nil/false/int 0 (`value_is_falsy`) ; `PRINT` affiche selon le type ; programmes v0.2 inchangés ;
  - tests remaniés (racines en `Value`, array mixte int+ptr) + **nouveau test 3 `test_nan_boxing`** : round-trips int/ptr/double/nil/bool, bornes ±2^47, NaN canonisé, infini, falsy → **12 tests au total**.
- **Validation par simulation JS** — deux cas limites attrapés avant l'écriture du C :
  1. **les infinis** (`0x7FF0000000000000`, exposant 0x7FF + mantisse nulle) tombaient à tort dans l'espace taggué → clause « mantisse nulle = double » ajoutée au test de type ;
  2. vérification qu'aucune collision `int(0)`/NaN canonique n'existe (résolue par des tags commençant à 1, jamais 0).
  - Aussi validés : canonisation de tout NaN en `VALUE_QNAN`, rejet des pointeurs ≥ 2^48, extension de signe 48 bits (même formule portable que v0.2), GC qui marque uniquement le ptr d'un array mixte, boucle VM = 15 avec registres taggués.
- **Correction post-livraison (copier/coller)** : premiers essais de compilation côté Jean-Marc en échec — le canvas source est intègre (vérifié octet par octet), ce sont les **rétro-lignes des macros multi-lignes** (`CHECK`, `VALUE_IS_DOUBLE`) et une longue ligne de macro (`INS_IMM`) qui ont été abîmées à la copie dans l'éditeur. Durcissement définitif : toutes les macros multi-lignes remplacées par des **fonctions `static inline`** (`check_fail` + alias `CHECK` mono-ligne, `value_is_double/int/ptr` + alias courts, `ins_imm` + alias `INS_IMM`) → le code n'a plus **aucune** rétro-ligne fragile. Leçon consignée : zéro macro multi-lignes dans ce projet (la console/copie Windows de Jean-Marc n'est pas fiable pour elles).
- Code complet livré dans le canvas **« myVM v0.3 – NaN-boxing des valeurs »** (version durcie). Cahier : §4.5 ajouté (« écrit, en attente de validation »), tableaux fichiers/objectifs mis à jour.
- **À faire côté Jean-Marc** : ✅ **fait** — après recopie de la version durcie : compilation MinGW propre, **12/12 tests OK**, `sizeof(Value) = 8`, démo `Affichage type : 42 3.5 nil true`, array mixte `[100, ptr, 200]` GC-sans-crash. Commit v0.3 + push à effectuer.

### Samedi 31 octobre 2026 — séance 2 (v0.2 : encodage compact)

- **Chantier 1 réalisé : encodage compact 64 bits** (révision de D2, à comportement constant — programmes et tests v0.1 inchangés) :
  - `Instruction` = `uint64_t` : `opcode 8 | reg1 4 | reg2 4 | reg3 4 | flags 4 | immediate 40` ; registres adressables 0..15 (transition D8) ;
  - décodage par macros `INS_*` dans `types.h`, exécution dans `vm_run` (aucune struct reconstituée) ; extension de signe 40 bits **portable** (`(v ^ S) - S`) ;
  - `ins_encode()` valide toutes les bornes (opcode, regs ≤ 15, flags ≤ 15, immédiat 40 bits signé) ; les macros `INST_*` deviennent des assembleuses — **les programmes des tests 9/10 et de `main` n'ont pas une ligne de changée** ;
  - nouveau test 2 `test_instruction_encoding` : round-trip champs, immédiat négatif, bornes `INS_IMM_MIN/MAX`, cohérence des 8 macros → **11 tests au total**.
- **Validation par simulation JS** (pas de compilateur C ici) :
  - **bug réel attrapé avant l'écriture du C** : l'extension de signe de l'immédiat n'était pas faite au décodage (`-4` décodé `2^40-4`) → corrigé par la formule portable ;
  - round-trip complet OK, rejets hors bornes OK, programmes addition (R3=30) et boucle (somme=15) exécutés en encodé/décodé → identiques.
- Code complet des 10 fichiers livré dans le canvas **« myVM v0.2 – encodage compact 64 bits »**.
- **À faire côté Jean-Marc** : ✅ **fait** — compilation MinGW sans warning du premier coup, `sizeof(Instruction) = 8`, **11/11 tests OK** (le diagnostic `allocation > page` du test 5 étant le comportement attendu). Commit v0.2 + push à effectuer.
- Retravail du début du cahier (déjà acté plus haut dans la journée) : transition v0.1 → D8 explicite, tableau d'objectifs à 3 colonnes. **§4.2 mis à jour** : format compact documenté comme « écrit, en attente de validation ».

### Samedi 31 octobre 2026

- **Réordonnancement de la feuille de route** : l'**encodage compact 64 bits** (révision de D2) passe en **chantier 1**, avant le NaN-boxing. Motif (décision de Jean-Marc, validée ensemble) : chaque opcode ajouté par les chantiers futurs (LOAD_CONST, CALL, NEW_ARRAY…) ne sera écrit qu'**une seule fois, dans son format définitif** — sinon il faudrait tout réécrire au moment d'une bascule tardive. L'encodage est orthogonal aux autres chantiers (Value, mémoire, appels) donc aucun ne le bloque et il n'en bloque aucun.
- **Plan v0.2 — encodage compact** :
  - `Instruction` devient un `uint64_t` : `opcode 8 | reg1 4 | reg2 4 | reg3 4 | flags 4 | immediate 40` ;
  - décodage dans `vm_step` (pas de struct reconstituée) ; macros `INST_*` deviennent des assembleuses de mots 64 bits ;
  - **critère de réussite : les 10 tests existants repassent sans modification** (chantier à comportement constant) ;
  - ajout d'un test round-trip encode/decode de chaque champ (immédiat négatif inclus) ;
  - vigilance : immédiat limité à 40 bits signés (±549 755 813 888) — les constantes plus grandes passeront par le constant pool (à venir, devenu aussi la porte de sortie des gros immediats).
- Retravail du **début du cahier d'architecture** (incohérent avec D8) : en-tête explicite sur la transition registres universels → fenêtre Lua, tableau d'objectifs à 3 colonnes (Statut v0.1 / Cible D8), vue d'ensemble étiquetée v0.1 + paragraphe cible D8.

### Mercredi 28 octobre 2026

- **Publication du code** : dépôt GitHub **`minitalk-vm`** créé (nom : cohérence `minitalk-*`, composant après projet). Contenu : `src/` (10 fichiers v0.1), README bilingue (EN principal / FR), licence **GPLv3**, `.gitignore` (`bin/`, `obj/`, `*.depend`, `*.layout`). Premier commit `v0.1`, push en **SSH** (remote initialement en HTTPS, corrigé par `git remote set-url`).
- **Débat d'architecture : registres vs pile** — doute légitime sur la complexité du compilateur (allocation de registres par coloration). Étude du modèle **Lua 5 : fenêtre de registres** = pile physique unique découpée en tranches par appel. Bénéfice clé : bytecode dense d'une VM à registres, mais allocation de registres **triviale** (pile LIFO de slots, aucune analyse de durée de vie) ; `CALL`/`RETURN` = création/destruction de la fenêtre.
- **Décision D8 arbitrée** (consignée au cahier, §10) : fenêtre de registres + `CALL`/`RETURN` fusionnés en un seul chantier. Points clés :
  - `pc`, `base`, `top`, `stack_limit` dans la structure VM, **jamais** dans les slots ;
  - slots = données uniquement (arguments en tête, puis locaux, puis temporaires — convention du compilateur, invisible pour la VM) ;
  - **16 slots** par fenêtre (opérande 4 bits, préparation de l'encodage 64 bits compact) + échappatoire `LOAD_EXT`/`STORE_EXT` (offset 16 bits) au-delà de 15 ;
  - garde de débordement à chaque `CALL` (`base + max_stacksize(callee) < stack_limit`, croissance de la pile sinon) ;
  - les 32 registres universels actuels disparaîtront au profit de la pile ; l'instruction 16 octets est conservée telle quelle dans un premier temps (seule la sémantique des opérandes change : offsets relatifs à `base`).
- **Plan réordonné** : valider la fenêtre avec l'instruction actuelle **avant** l'encodage compact 64 bits (un chantier à la fois, sinon les bugs se masquent mutuellement).

### Vendredi 10 octobre 2026

- **Cadrage** : VM à registres inspirée de Lua, instructions 64 bits prévues, pages 16 Mo, 32 registres, NaN-boxing, constant pool, GC mark-and-sweep. Choix : partir sur une version minimale (entiers + opérations de base), C pur sans GLib.
- **VM minimale** : `types.h`, `vm.h/c`, `loader.h/c`, `utils.h`, programme d'exemple `R3 = 10 + 20` → OK.
- **Ajout `MUL`**, sauts `JUMP`/`JUMP_IF`, premiers tests (`test.c`).
- **Modèle mémoire revu** : abandon de la liste chaînée de pages au profit d'un tableau de 1024 pointeurs de pages par zone (accès O(1), parcours GC simple), chunks contigus pour le GC. Ajout des zones `constant_zone` puis `code_zone`.
- **Bytecode = objet** : `CodeObject` dans `code_zone`, le bytecode devient un objet à part entière (préparation des métadonnées futures : noms de fonctions, infos de debug).
- **Debugging (séance chargée)** — trois bugs réels trouvés et corrigés :
  1. *Sortie mojibake* (`Cha├«ne`) : encodage console Windows, réglé côté terminal.
  2. *`0xC0000005` (access violation)* : `gc_mark` déréférençait des **entiers bruts** (`array->data[i] = 100`) comme des pointeurs → ajout de `heap_is_ptr()`, le GC ne suit que les vrais pointeurs du heap.
  3. *Débordement silencieux* : une allocation > 16 Mo débordait de la page → `heap_alloc` retourne `NULL` + diagnostic.
- **Leçons de structuration** :
  - `enum` opcode = 4 octets chez MinGW → opcodes en `#define`, champ `opcode` en `uint8_t`.
  - `sizeof(Instruction)` = 16, pas 12 : une struct avec `int64_t` est arrondie au multiple de 8 → champ `flags` + `pad[3]` explicites, taille déterministe testée.
  - `ChunkHeader.size` = **taille totale** (header + données) → test d'en-tête corrigé en conséquence.
  - Macros `INST_*` passées en **initializers désignés C99** (ordre des champs immaterial).
  - Un seul `main()` (dans `main.c`) ; `test.c` expose `run_all_tests()`.
- **Tests restructurés** : 10 tests, message par test (`[n] nom ... OK`), `CHECK` avec fichier/ligne. Un bug dans le programme de test de boucle lui-même (`R1 += R2` au lieu de `R1 += 1`) a été attrapé par simulation avant livraison.
- **Résultat final** : compilation MinGW propre, 10/10 tests OK, GC sans crash, boucle bytecode validée.
- **Documentation** : création du cahier d'architecture et de ce journal.

---

## Reste à faire

### Prioritaire
1. **Validation v0.4** (compilation MinGW, 15/15 tests attendus), puis :
2. **Constant pool** : activer `constant_zone` + opcode `LOAD_CONST` (index dans le pool) — porte de sortie des constantes trop grandes pour l'immédiat 40 bits.
3. **Fenêtre de registres (D8) + `CALL`/`RETURN`** : pile d'exécution, frames, `base`/`top`/`stack_limit` dans la VM, 16 slots par fenêtre + `LOAD_EXT`/`STORE_EXT`, racines GC = pile. Chantier fusionné — voir cahier §10.

### Plus tard
6. **Objets du langage** : `NEW_ARRAY`, `GET_FIELD`, `SET_FIELD` ; marquage récursif générique des champs par objet.
7. Dispatch dynamique + tables de méthodes (nature dynamique du langage).
8. Optimisations GC : générationnel, incrémental.
9. Frontend : parseur + compilateur AST → bytecode, format de fichier binaire (magic, version, constant pool, code).

---

*Mise à jour suivante : dernier chantier du cahier — §11, chunks multi-pages (allocations > 16 Mo).*

---

## Conventions de travail (VM)

- **Livraison de code : uniquement les fichiers modifiés** (consigne du 31/10/2026, clôture de séance) — plus de livraison complète des 10-11 fichiers à chaque version ; économie de tokens et de copier-coller.
- **Mode de livraison : une carte de téléchargement par fichier** (acté le 31/10/2026) — le canvas de code sert de vue de référence, mais la copie se fait depuis les fichiers téléchargés (identiques octet par octet), jamais depuis la vue rendue (cause première des erreurs de compilation v0.3). Le fichier téléchargé remplace directement son homologue dans `src/`.
- **Zéro macro multi-lignes** dans le code C (leçon du copier-coller abîmé) : fonctions `static inline` + alias mono-ligne.
- Validation par simulation JS avant l'écriture du C, puis compilation MinGW par Jean-Marc (critère : tous les tests verts).
- ASCII pur dans tout le code ; le journal/cahier restent en français avec accents.