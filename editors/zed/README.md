# Taz for Zed

Zed extension for the Taz language: errors underlined as you type (the
`taz lsp` language server runs `taz check` on the current buffer), syntax
highlighting (including `{expr}` string interpolation), bracket matching,
auto-indentation, outline (functions, methods, structs and their fields, enums
and their variants, types), text objects, and a run button on `fn main()`.

```
editors/zed/
  extension.toml              extension manifest: grammar + language server
  Cargo.toml, src/taz.rs      starts `taz lsp` (compiled to WebAssembly by Zed)
  update-grammar-rev.sh       sets the grammar repository + commit in extension.toml
  languages/taz/
    config.toml               file types, comments, brackets, tab size
    highlights.scm  brackets.scm  indents.scm  outline.scm
    textobjects.scm  runnables.scm
    tasks.json                `taz run` / `taz check` / `taz test` tasks
  icon_themes/taz.json        icon theme "Taz Dark" / "Taz Light": the logo on .tz files
  icons/taz.svg
```

The grammar itself lives in [`tree-sitter-taz/`](../../tree-sitter-taz) at the
root of this repository.

## File icon

Zed gives files their icons through icon themes, not through the language
configuration, so the extension ships one: **Taz Dark** / **Taz Light**, which
only defines the icon of `.tz` files (the Taz logo); every other file keeps
the icon of Zed's default theme. Select it with the command palette,
`icon theme selector: toggle`, or in the settings:

```json
{ "icon_theme": { "mode": "system", "light": "Taz Light", "dark": "Taz Dark" } }
```

An icon theme replaces the one in use: with another icon theme (Material,
Catppuccin...), `.tz` files keep that theme's generic icon.

## Diagnostics (language server)

The extension starts `taz lsp`, which checks the buffer on every change and on
save, and reports the errors of `taz check` (with their hints) where they are.
It needs a `taz` that has the `lsp` command on the `PATH` Zed sees (for example
`~/.local/bin/taz`, from `make` in this repository). To use another binary:

```json
// Zed settings
{ "lsp": { "taz": { "binary": { "path": "/path/to/taz" } } } }
```

`zed: open log` shows "taz not found in PATH" if Zed cannot find it.

The server also answers:

- completion: keywords and snippets (`for`, `if`, `match`, `fn`...), builtins,
  the functions, structs, enums and constants of the file, local variables,
  members of an imported module after `io.`, fields and methods after `p.`
  (from the type the checker inferred for `p`), list/map/str/optional methods,
  enum variants after `Color.`, module paths inside `@imp "`; the project's
  files that are not imported yet are offered too, and picking one adds its
  `@imp "./file"` line at the top;
- hover: signature and the `//` comment above a declaration, type of a variable;
- signature help inside a call's parentheses;
- go to definition, including into the project's other files.

Completion uses the result of the last check that parsed: while a line is
being typed (`p.`), the types known before that line are kept.

Zed compiles `src/taz.rs` to WebAssembly when it installs the extension; that
needs Rust installed with rustup (Zed adds the `wasm32-wasip1` target itself).

## How Zed finds the grammar

Zed never builds a grammar from `grammar.js`. When it installs an extension it
runs, for each `[grammars.<name>]` entry:

```
git init; git remote add origin <repository>
git fetch --depth 1 origin <rev>
git checkout <rev>
```

then compiles `<path>/src/parser.c` and `<path>/src/scanner.c` to WebAssembly
with its own clang (wasi-sdk). Consequences:

- `rev` must be a **commit SHA** (a branch name does not work with this fetch),
  and that commit must contain the generated `tree-sitter-taz/src/parser.c`.
  Uncommitted changes in your working tree are invisible to Zed.
- `repository` is the published repository; a `file://` URL to a local
  clone works too while you work on the grammar (see below).
- `path = "tree-sitter-taz"` selects the grammar's subdirectory inside the taz
  repository (supported by Zed's manifest, `GrammarManifestEntry.path`).

```toml
[grammars.taz]
repository = "https://github.com/korastrip/taz-lang"
rev = "<commit sha that contains tree-sitter-taz/>"
path = "tree-sitter-taz"
```

## Install as a dev extension

1. Commit `tree-sitter-taz/` (including `src/parser.c`, `src/scanner.c` and
   `src/tree_sitter/`) and `editors/zed/`.
2. Point the manifest at that commit:
   ```sh
   editors/zed/update-grammar-rev.sh
   ```
   It writes `repository = "file://<this checkout>"` and the SHA of the last
   commit that touched `tree-sitter-taz/` into `extension.toml`. (The edited
   `extension.toml` does not need to be committed for a dev install, Zed reads
   the extension directory as it is on disk.)
3. In Zed, open the command palette and run `zed: install dev extension`, then
   select the `editors/zed` directory.
4. Open any `.tz` file (or a file whose first line is `#!/usr/bin/env taz`);
   the language selector in the status bar should say "Taz".

If something goes wrong, `zed: open log` shows the grammar fetch/compile errors.
After the grammar `repository` changes (it used to be a `file://` URL), delete
`editors/zed/grammars/` once: Zed refuses to reuse a clone of another
repository ("already exists, but is not a git clone of ...").
Zed needs a C toolchain download (wasi-sdk) the first time it compiles a
grammar; that happens automatically.

## After changing the grammar or the queries

- **Queries only** (`languages/taz/*.scm`, `config.toml`, `tasks.json`) or
  `src/taz.rs`: run `zed: rebuild dev extension` (or reinstall it from the
  Extensions page). No commit needed.
- **Language server** (`src/lsp.c` in the compiler): rebuild `taz`, copy it to
  your `PATH`, then `editor: restart language server` in Zed.
- **Grammar** (`tree-sitter-taz/grammar.js` or `src/scanner.c`):
  ```sh
  cd tree-sitter-taz
  npm install            # once: installs the pinned tree-sitter CLI
  npx tree-sitter generate
  npx tree-sitter test   # corpus tests
  ./script/parse-repo.sh # every .tz file in the repo parses without errors
  ```
  Commit `tree-sitter-taz/`, run `editors/zed/update-grammar-rev.sh`, then
  `zed: rebuild dev extension`.
- If node names change, check the queries still compile against the grammar:
  ```sh
  cd tree-sitter-taz
  for q in ../editors/zed/languages/taz/*.scm; do npx tree-sitter query "$q" ../examples/reference.tz >/dev/null || echo "bad: $q"; done
  ```
  `tree-sitter-taz/queries/highlights.scm` is a copy of the Zed one, used by
  `tree-sitter highlight`; keep them in sync.

## Running code

`runnables.scm` tags every top-level `fn main()` with `taz-main`, which puts a
run button in the gutter. Clicking it runs the matching task from
`languages/taz/tasks.json`:

```json
{ "label": "taz run $ZED_STEM", "command": "taz", "args": ["run", "\"$ZED_FILE\""], "tags": ["taz-main"] }
```

`taz` must be on the `PATH` Zed sees. The same tasks (`taz run`, `taz check`,
`taz test`) are also available from `task: spawn`. To customize them, copy the
entries into your project's `.zed/tasks.json`.

## Notes

- Interpolated expressions are parsed natively by the grammar (`interpolation`
  nodes), so there is no `injections.scm` (Zed rejects one without captures).
- Zed applies the **last** matching pattern in `highlights.scm`, while the
  tree-sitter CLI applies the first. The file is written for Zed (general rules
  first, specific ones after).
- Publishing to the Zed extension registry will need a `LICENSE` file in the
  extension directory and a top-level `repository` key.

## Future work

- Language server hook: once `taz` grows an LSP mode (diagnostics from
  `taz check`, go to definition), add a `[language_servers.taz]` entry and a
  small Rust extension (`src/lib.rs`, `[lib]`) that launches it.
