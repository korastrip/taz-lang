# TODO — ce qu'il reste à faire

État au 2026-12-01. Détails par owner dans `coord/STATUS.md`, demandes ouvertes dans `coord/REQUESTS.md` (19), spec complète dans `docs/SPEC.md`.

## Priorité 1 : chemin critique (tout le reste attend ça)

- [ ] `runtime/tz_runtime.c` : implémenter tout `runtime/tz_runtime.h` (panic, arithmétique vérifiée, str, strbuf, listes/maps/opt/res via les macros, refcount)
- [ ] `src/codegen.c` : lowering + génération C (un .c/.h par module, refcount explicite, `/* file.tz:N */`, `_tN`, `static`, seulement le code atteignable depuis main, sortie déterministe)
- [ ] `taz run examples/reference.tz` affiche `gros total : 385`
- [ ] `grammar/lexical.peg`, `grammar/syntax.peg`, `grammar/taz.peg` (aucun n'existe), en tranchant les 5 questions de syntaxe de l'agent editor (`coord/REQUESTS.md`)

## Milestone 1 : squelette
- [x] Arborescence, Makefile, lexer, `taz check` sur le programme de référence
- [ ] Fichiers PEG (voir ci-dessus)

## Milestone 2 : cœur du langage
- [x] Parser, type checker
- [ ] Codegen + runtime (voir ci-dessus)
- [ ] Bugs checker : `tests/run/core_if_else_chain.tz`, `tests/run/core_stdin.tz`
- [ ] Analyser les 10 échecs de `taz check` : `generic_enum`, `mod_std_multi`, les 8 `std_*`
- [ ] Aligner `tests/run/ffi_c_constant.tz` sur la syntaxe `@impc "h.h" { … }` choisie par le compilateur

## Milestone 3 : toolchain
- [ ] `taz run` avec cache (`$XDG_CACHE_HOME/taz`, `~/Library/Caches/taz`, `%LOCALAPPDATA%\taz`), clé = hash source + imports + version + flags + runtime embarqué
- [ ] Override `TAZ_CACHE_DIR`
- [ ] Backend TinyCC (tcc/libtcc), fallback cc → gcc → clang → cl
- [ ] `taz build -o app` (-O2, `--chaos`), `taz emit -o dir` (copie aussi runtime + `tz_<mod>.c` + `platform_*.c`), `taz test`
- [ ] Embarquer `runtime/` et `lib/tz/` dans le binaire, override `TAZ_HOME`
- [ ] Shebang `#!/usr/bin/env taz`
- [ ] `-DTZ_CHAOS=1` pour run/test, `0` pour build sauf `--chaos`
- [ ] `build.bat` (MSVC) pour Windows

## Milestone 4 : données
- [ ] Codegen + tests d'exécution : str et interpolation, listes, maps, structs, enums, match, optionnels, refcount sans fuite

## Milestone 5 : erreurs et modules
- [ ] Codegen `T!`, `try`, `@imp`, `pub`
- [ ] Driver : compiler les `runtime/tz_<mod>.c` importés (transitivement), lier `-lm`, `-lsqlite3` si `tz/sqlite`
- [ ] Demandes stdlib : `in` comme nom de membre, noms builtin comme membres (`chaos.int`, `row.str`, `Json.int`), ABI des externs, builtins `s.slice` etc.
- [ ] Faire passer `taz check` sur tous les `lib/tz/*.tz`, puis retirer `// pending:` des tests `std_*`

## Milestone 6 : interop C
- [ ] `@impc`, `unsafe`, `ptr[T]` (codegen)
- [ ] `taz.toml` (links, include paths, overrides par plateforme)
- [ ] `taz bind header.h`
- [ ] Wrapper `tz/sqlite` testé de bout en bout (le côté C est fait)

## Milestone 7 : polish
- [ ] Génériques monomorphisés en codegen
- [ ] Passe qualité sur les messages d'erreur
- [ ] CI verte sur Linux, macOS, Windows (x86-64 + ARM64) — le workflow existe déjà dans `.github/workflows/ci.yml`
- [ ] Timings : `taz run` à froid < 150 ms (tcc), en cache < 10 ms (`scripts/bench_run.sh`)

## Demandes ouvertes des autres agents vers le compilateur
- [ ] Codes de sortie 0/1/2 partout (fait pour `check`, à faire pour run/build/emit)
- [ ] Limite de profondeur dans le parser (le fuzzer monte à ~200 000 niveaux d'imbrication)
- [ ] Format des floats (`3.0`, `0.30000000000000004`) et messages de panic exacts (`integer overflow`, `division by zero`, `index out of bounds`, `float to int conversion out of range`, `shift count out of range`, `unwrap of none`)
- [ ] Répondre aux 19 entrées de `coord/REQUESTS.md` (cocher au fur et à mesure)

## Stdlib
- [x] Côté C des 9 modules + couche `platform_*` (8295 checks OK sous sanitizers)
- [x] Côté Taz écrit (`lib/tz/*.tz`), doc `docs/stdlib.md`
- [ ] Vérifier avec le vrai compilateur + `tests/runtime/run.sh real` contre le vrai `tz_runtime.c`
- [ ] Compiler `platform_win32.c` sur Windows (jamais compilé)

## Lib CLI (`tz/cli`)
- [x] `lib/tz/cli.tz` et `docs/cli.md` écrits
- [ ] Le compiler et le faire tourner (besoins : struct récursif via liste, noms builtin comme méthodes, `panic`, `m[k]` → `V?`, champ map dans un struct, ranges calculées)
- [ ] Tests golden `tests/run/std_cli*` (toutes les écritures `-title=x`, `-title x`, `--title x`, `-t x`…, sous-commandes, erreurs, `--help`)
- [ ] `examples/cli_todo.tz`

## Tests
- [x] Runner, script qualité, fuzzer, script de timing, CI, 123 tests run + 48 tests erreurs
- [ ] Premier vrai passage dès que le codegen existe : `scripts/run_tests.sh`, `scripts/quality.sh`, `scripts/fuzz.sh`, puis remplir `coord/BUGS.md`
- [ ] Relire les messages d'erreur attendus (`--bless` après lecture des diffs)
- [ ] Débloquer les tests `// pending:` (21 run, 4 erreurs) une fois la syntaxe tranchée

## Bench
- [x] 9 benchmarks en Taz/Go/C/Rust/Python + runner `bench/run.sh`, références C/Go/Rust/Python mesurées (`bench/RESULTS.md`)
- [ ] Relancer avec Taz quand `taz build` marche : `make BUILD=build/bench && bench/run.sh`, corriger la syntaxe des `bench/*/main.tz` si le checker la rejette
- [ ] Vérifier dans le C émis : helpers d'arithmétique `static inline`, refcount en lisant des structs dans une liste, copies dans l'interpolation et `acc + "ab"`, hash calculé plusieurs fois dans les maps
- [ ] Objectif : surcoût de l'arithmétique vérifiée dans la marge de Rust avec `overflow-checks` (0–25 %)
- [ ] Remonter les problèmes de perf du C généré dans `coord/BUGS.md`

## Extension Zed
- [x] Grammaire tree-sitter + extension (`editors/zed/`)
- [ ] Réaligner sur `grammar/*.peg` une fois écrits
- [ ] Plus tard : brancher un language server (`taz check`)

## Docs
- [ ] `README.md` : installation + tour de 5 minutes (n'existe pas encore)
- [ ] Garder `DESIGN.md` à jour
