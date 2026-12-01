# TODO — ce qu'il reste à faire

Positionnement (2026-12-02) : Taz est fait d'abord pour écrire des CLI (petits binaires natifs, démarrage instantané, `tz/cli` et `tz/color` inclus). Les sections « Outils CLI » et « Réseau (client) » sont les priorités.

État au 2026-12-01 (mis à jour après codegen). Détails par owner dans `coord/STATUS.md`, demandes ouvertes dans `coord/REQUESTS.md` (19), spec complète dans `docs/SPEC.md`.

## Priorité 1 : chemin critique (tout le reste attend ça)

- [x] `runtime/tz_runtime.c` : implémenter tout `runtime/tz_runtime.h` (8295 checks stdlib OK avec `tests/runtime/run.sh real`)
- [x] `src/codegen.c` : lowering + génération C (un `<mod>.tz.c/.h` par module, refcount explicite, `/* file.tz:N */`, `_tN`, `static`, code atteignable seulement, déterministe)
- [x] `taz run examples/reference.tz` affiche `gros total : 385`
- [x] `grammar/lexical.peg`, `grammar/syntax.peg`, `grammar/taz.peg` (`make grammar`), 5 questions de l'agent editor tranchées (`coord/REQUESTS.md`)

## Milestone 1 : squelette
- [x] Arborescence, Makefile, lexer, `taz check` sur le programme de référence
- [x] Fichiers PEG (voir ci-dessus)

## Milestone 2 : cœur du langage
- [x] Parser, type checker
- [x] Codegen + runtime (voir ci-dessus)
- [x] Bugs checker : `tests/run/core_if_else_chain.tz` (else-if dans le parser), `tests/run/core_stdin.tz` (appel `io.input("")`)
- [x] Analyser les 10 échecs de `taz check` : `generic_enum` (crash checker), `mod_std_multi` + `std_*` (`in` membre, fonctions `int/float/bool`, `pub let` calculés, `m[k]` → `V?` dans json.tz)
- [x] Aligner les tests `ffi_*` sur la syntaxe `@impc "h.h" { … }` choisie par le compilateur

## Milestone 3 : toolchain
- [x] `taz run` avec cache (`$XDG_CACHE_HOME/taz`, `~/Library/Caches/taz`, `%LOCALAPPDATA%\taz`), clé = hash du C généré + runtime + version + compilateur + flags
- [x] Override `TAZ_CACHE_DIR`
- [x] Backend TinyCC (tcc en ligne de commande, essayé en premier ; fallback cc → gcc → clang → cl). Les 128 programmes passent avec tcc (Linux, Docker). libtcc en mémoire écarté : 13 ms à froid suffisent et le binaire reste en cache (DESIGN.md)
- [x] `taz build -o app` (-O2, `--chaos`), `taz emit -o dir` (copie aussi runtime + `tz_<mod>.c` + `platform_*.c`), `taz test`
- [x] Embarquer `runtime/` et `lib/tz/` dans le binaire (`src/tools/embed.c`), override `TAZ_HOME`
- [x] Shebang `#!/usr/bin/env taz` (`taz file.tz args` = run)
- [x] `-DTZ_CHAOS=1` pour run/test, `0` pour build sauf `--chaos`
- [x] `build.bat` (MSVC) pour Windows (écrit ; pas de Windows ici pour l'essayer, la CI le lance)

## Milestone 4 : données
- [x] Codegen + tests d'exécution : str et interpolation, listes, maps, structs, enums, match, optionnels, refcount sans fuite (`leaks --atExit` : 0 fuite sur tous les tests)

## Milestone 5 : erreurs et modules
- [x] Codegen `T!`, `try`, `@imp`, `pub`
- [x] Driver : compiler les `runtime/tz_<mod>.c` importés (transitivement), lier `-lm`, `-lsqlite3` si `tz/sqlite`
- [x] Demandes stdlib : `in` comme nom de membre, noms builtin comme membres (`chaos.int`, `row.str`, `Json.int`), ABI des externs, builtins `s.slice` etc.
- [x] Faire passer `taz check` sur tous les `lib/tz/*.tz`, puis retirer `// pending:` des tests `std_*`

## Milestone 6 : interop C
- [x] `@impc`, `unsafe`, `ptr[T]` (codegen ; conversions vérifiées vers les types C étroits, `str` passé en `const char *`, retour `str` copié)
- [x] `taz.toml` (`links`, `includes`, `libdirs`, `cflags`, sections `[macos]`/`[linux]`/`[windows]`/`[unix]` qui remplacent la valeur globale ; test `tests/project/zlib`)
- [x] `taz bind header.h [-o out.tz]` (fonctions, types opaques, enums, typedefs scalaires, `#define` numériques, macros d'annotation, `OF(())` ; le reste est signalé ; sqlite3.h : 225 fonctions ; test `tests/bind/`)
- [x] Wrapper `tz/sqlite` testé de bout en bout (`std_sqlite` passe, sans fuite)

## Milestone 7 : polish
- [x] Génériques monomorphisés en codegen
- [x] Passe qualité sur les messages d'erreur (relecture des 49 tests d'erreurs, 5 messages améliorés, lignes très longues tronquées autour de l'erreur, cycle d'import complet)
- [ ] CI verte sur GitHub (il faut pousser). Reproduit en local : macOS arm64 (natif), Linux arm64 (Docker : gcc, clang, tcc, valgrind, LSan ; tests 177/177, qualité 128/128), Windows x86-64 (mingw + Wine : 123/124, `std_os` appelle `sh`), Linux x86-64 (Docker émulé : tout passe après correction de `os.run` sur une commande absente)
- [x] Timings (`scripts/bench_run.sh`) : avec tcc (Linux) 13 ms à froid (< 150 ms) et 0,8 ms en cache (< 10 ms) ; avec cc sur macOS 500 ms à froid, 2–4 ms en cache

## Demandes ouvertes des autres agents vers le compilateur
- [x] Codes de sortie 0/1/2 partout
- [x] Limite de profondeur dans le parser (500 niveaux)
- [x] Format des floats (`3.0`, `0.30000000000000004`) et messages de panic exacts (`integer overflow`, `division by zero`, `index out of bounds`, `float to int conversion out of range`, `shift count out of range`, `unwrap of none`)
- [x] Répondre aux entrées de `coord/REQUESTS.md` (reste `build.bat`, voir Milestone 3)

## Stdlib
- [x] Côté C des 9 modules + couche `platform_*` (8295 checks OK sous sanitizers)
- [x] Côté Taz écrit (`lib/tz/*.tz`), doc `docs/stdlib.md`
- [x] Vérifier avec le vrai compilateur + `tests/runtime/run.sh real` contre le vrai `tz_runtime.c`
- [x] Compiler `platform_win32.c` sur Windows : compile en strict avec mingw-w64 ; sous Wine, `taz.exe` compile et fait tourner 123/124 tests (`std_os` appelle `sh`, absent de Wine)

## Réseau (`tz/http`) : client seulement
Un CLI appelle des API ; il ne sert pas de pages. Le client est dans le périmètre, le serveur non.
- [x] Client `tz/http` : `http.get(url) -> Response!`, `http.post(url, body)`, `http.request(...)` (méthode, en-têtes, timeout), `Response { status, headers, body }`, erreurs en `T!` ; côté C sur libcurl, emballé comme `tz/sqlite` (pas de pointeurs côté Taz) ; `-lcurl` ajouté par le driver quand `tz/http` est importé
- [x] Helpers JSON : `http.getjson(url) -> json.Json!`, `http.postjson(url, value)`, `r.json()`, `r.check(...)`
- [x] Tests contre un serveur local (`tests/http/`, dans `make test`), exemple `examples/http_get.tz` (client de l'API GitHub), doc dans `docs/stdlib.md`
- [ ] Hors périmètre pour l'instant : serveur HTTP (sockets serveur, plusieurs connexions, pas de fonctions en valeur pour un `serve(handler)`) ; à reconsidérer seulement si le langage sort du créneau CLI

## Lib CLI (`tz/cli`)
- [x] `lib/tz/cli.tz` et `docs/cli.md` écrits
- [x] Le compiler et le faire tourner (bug d'ordre des définitions de types récursifs corrigé dans le codegen)
- [x] Tests golden `tests/run/std_cli*` : `std_cli_flags` (27 lignes de commande), `std_cli_sub` (sous-commandes, aide, version, erreurs), `std_cli_run`/`std_cli_greet` (`run()`, code 2, stderr)
- [x] `examples/cli_todo.tz` (add/list/done/clear, fichier texte, testé à la main)

## Outils CLI (la priorité de Taz)
Taz est d'abord un langage pour écrire des outils en ligne de commande : ce qui suit passe avant le reste.
- [x] Complétion shell générée par `tz/cli` : `app --completion bash|zsh|fish` (sous-commandes imbriquées, flags de la commande et des parents ; testé dans bash et zsh)
- [x] Flags lus depuis l'environnement : `app.env("token", "APP_TOKEN")` (ligne de commande > variable > config > défaut), affiché dans l'aide
- [x] Fichier de config : `app.configfile(path)` + `cli.configdir(name)`, sous-ensemble de TOML (chaînes, nombres, booléens, listes, sections `[sub]`), erreurs avec fichier et ligne
- [ ] Interaction : `term.confirm("Continuer ?")` `[y/N]`, `term.password("Mot de passe")` (saisie masquée), `term.select("Choix", items)`, `term.ask(question, défaut)` ; plain text quand stdin n'est pas un terminal
- [ ] Affichage : tableaux alignés (`term.table(rows)`, compatible couleurs via `color.width`), barre de progression, spinner, largeur du terminal (`term.width()`)
- [ ] Signaux : Ctrl-C propre (`os.oninterrupt` ou drapeau `os.interrupted()`) pour nettoyer avant de quitter, code 130
- [ ] Sorties : `io.printjson`, mode `--json` facile à ajouter dans `tz/cli`, codes de sortie documentés (0 ok, 1 erreur, 2 usage)
- [ ] Distribution : workflow GitHub réutilisable qui compile un CLI Taz pour macOS (arm64, x86-64), Linux (x86-64, arm64) et Windows et publie une release ; `taz build --static` sous Linux ; doc « publier un CLI »
- [ ] Exemples complets : `examples/cli_todo.tz` (fait), un client d'API (avec `tz/http`), un outil qui pilote d'autres commandes (comme easy-docker)

## Tests
- [x] Runner, script qualité, fuzzer, script de timing, CI, 123 tests run + 48 tests erreurs
- [x] Premier vrai passage : `run_tests.sh` (164 OK, 9 pending), `quality.sh` (tout OK), `fuzz.sh` (2 crashs trouvés et corrigés, 4000 entrées propres ensuite)
- [x] Relire les messages d'erreur attendus (relus, 4 messages corrigés dans le compilateur, `try_outside_result` réécrit, le reste blessé)
- [x] Débloquer les tests `// pending:` (tous tranchés : 0 test en attente ; `std_json.out` corrigé : un `\\` en trop)

## Bench
- [x] 9 benchmarks en Taz/Go/C/Rust/Python + runner `bench/run.sh`, références C/Go/Rust/Python mesurées (`bench/RESULTS.md`)
- [x] Relancer avec Taz : `make BUILD=build/bench && bench/run.sh` (`bench/RESULTS.md` à jour ; `bench/maps` passe à `m[k].unwrap()`)
- [x] Vérifier dans le C émis : arithmétique vérifiée et indexation passées en `static inline` (structs 40 → 15 ms, loops 216 → 108 ms, lists 149 → 71 ms)
- [ ] Objectif : surcoût dans la marge de Rust avec `overflow-checks` (0–25 %) : atteint sur fib, loops, structs, maps, mandelbrot, nbody ; strings 1,25× (limite) ; reste lists (1,5×, aliasing `len`/`data` sur `[int]`), voir `coord/BUGS.md`
- [x] Remonter les problèmes de perf du C généré dans `coord/BUGS.md`

## Extension Zed
- [x] Grammaire tree-sitter + extension (`editors/zed/`)
- [x] Réaligner sur `grammar/*.peg` (précédences à la Go, blocs `@impc { }` ; 37 tests du corpus OK ; à refaire : commit puis `editors/zed/update-grammar-rev.sh`)
- [x] Language server : `taz lsp` (diagnostiques de `taz check` en direct), branché dans l'extension Zed (`editors/zed/src/taz.rs`) ; test `tests/lsp/`. Reste à faire plus tard : complétion, survol, aller à la définition

## Docs
- [x] `README.md` : installation + tour de 5 minutes (exemples vérifiés)
- [ ] Garder `DESIGN.md` à jour
