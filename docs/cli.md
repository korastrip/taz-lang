# tz/cli: command-line tools

`tz/cli` parses command-line arguments: typed flags, positional arguments,
nested subcommands, generated `--help`, `--version`, and readable errors with
"did you mean" suggestions. It is written in Taz on top of `tz/os`, `tz/io` and
`tz/string`.

```
@imp "tz/cli"
@imp "tz/io"

fn main() {
  app = cli.app("greet", "Say hello")
  app.str("name", "n", "world", "Who to greet")
  app.int("times", "t", 1, "How many times")
  app.bool("shout", "s", "Print in capitals")
  m = app.run()
  for (i in 0..<m.int("times")) {
    io.print("hello {m.str("name")}")
  }
}
```

## Flag spellings

Every one of these sets the flag `title` to `hey`:

```
-title=hey   -title hey   --title=hey   --title hey   -t hey   -t=hey
```

(`-title="hey"` typed in a shell is `-title=hey` once the shell has removed the
quotes, so it works too. tz/cli never strips quotes itself.)

| Rule | Detail |
|---|---|
| One or two dashes | A long name works after `-` or `--`. A short alias (one character) works after `-` only. |
| Value | Written after `=` or given as the next argument. The next argument is always taken, even if it starts with `-`, so `--count -3` works. |
| Bool flags | Presence means true: `--verbose`, `-v`. `--verbose=false` / `=true` / `=0` / `=1` (any case). `--no-verbose` sets false. A bool flag never takes the next argument. |
| Repeated flags | A `list` flag collects every value: `-I a -I b --include=c`. Any other flag given twice keeps the last value. |
| Short clusters | `-vx` is `-v -x` when both are bool shorts. The last letter of a cluster may be a value flag that takes the next argument: `-vo out.txt`. No attached values (`-n5` is an unknown flag; write `-n 5` or `-n=5`). A long name always wins over a cluster: if `vx` is a long name, `-vx` is that flag. |
| `--` | Ends flag parsing; everything after it is positional. |
| `-` | A lone dash is a positional (conventionally stdin). |
| Order | Flags and positionals can be mixed: `todo add "buy milk" --prio 2`. |

`-h`, `-help`, `--help` print help for the command they appear in. `--version`
(and `-version`) prints `name version` when a version is set.
`--completion bash|zsh|fish` (before any subcommand) prints a shell completion
script. These names are reserved: defining a flag called `help`, `version`,
`completion` or short `h` panics.

## Environment and config file

A flag that is not on the command line takes its value from its environment
variable (`app.env`), then from the config file (`app.configfile`), then its
default. The help shows `(env: VAR)`, and `m.has(name)` is true whatever the
source.

```
app.str("token", "t", "", "API token")
app.env("token", "GAT_TOKEN")
app.configfile(fs.join(cli.configdir("gat"), "config.toml"))
```

The config file is a small subset of TOML: `name = value` lines with
`"strings"` (escapes `\"`, `\\`, `\n`, `\t`), numbers, `true`/`false` or
`["lists", "of strings"]` for list flags, `# comments`, and `[sub]` /
`[sub.subsub]` sections for the flags of subcommands. A missing file is
ignored; an unknown name, a bad value or a syntax error is a parse error that
names the file and the line.

```toml
token = "abc123"
verbose = true
tag = ["prod", "eu"]

[deploy]
region = "us"
```

## Shell completion

```sh
gat --completion bash > /etc/bash_completion.d/gat     # or source it in ~/.bashrc
gat --completion zsh  > ~/.zsh/_gat                     # sourced after compinit
gat --completion fish > ~/.config/fish/completions/gat.fish
```

The scripts complete subcommand names (nested ones included), the flags of
the current command and of its parents, and fall back to file names.

## Defining an app

`cli.app(name, about) -> App` creates the root command. Definitions mutate the
app in place (an `App` shares its storage, like a list) and **panic** on
programmer errors (duplicate name, bad short alias, required positional after an
optional one...).

| Method | Defines |
|---|---|
| `app.str(name, short, def, help)` | string flag, default `def` |
| `app.int(name, short, def, help)` | int flag (`def: int`), value checked at parse time |
| `app.float(name, short, def, help)` | float flag (`def: float`) |
| `app.bool(name, short, help)` | bool flag, default false |
| `app.list(name, short, help)` | repeatable string flag, default `[]` |
| `app.require(name)` | makes a flag (or the `rest` positional) mandatory |
| `app.arg(name, help)` | required positional |
| `app.optarg(name, help)` | optional positional (after the required ones) |
| `app.rest(name, help)` | all remaining positionals, zero or more (one or more with `require`); must be last |
| `app.sub(name, about) -> App` | a subcommand, itself an `App` (flags, args, subs of its own) |
| `app.version(v)` | enables `--version` (shared by all subcommands) |
| `app.env(name, var)` | the flag also reads the environment variable `var` (a list flag splits it on commas) |
| `app.configfile(path)` | reads default flag values from a config file if it exists (see below) |
| `cli.configdir(name) -> str` | the usual place for it: `$XDG_CONFIG_HOME/name`, `%APPDATA%\name` on Windows, else `~/.config/name` |

`short` is `""` for no alias. Flags and positionals share one namespace per
command.

## Parsing

| Function | Result |
|---|---|
| `app.parse(args: [str]) -> Matches!` | pure: never prints, never exits. Errors are `err(message)`. For `--help`/`--version` it returns matches whose `help` field holds the text to print. |
| `app.run() -> Matches` | parses `os.args()`; prints help/version to stdout and exits 0, or prints the error and usage to stderr and exits 2. |
| `app.runwith(args: [str]) -> Matches` | same as `run` with explicit arguments. |
| `app.fail(msg)` | prints `error: msg`, the usage line and a `--help` hint to stderr, exits 2. Use it for your own validation errors. |
| `app.help() -> str` / `app.usage() -> str` | the generated help text / one-line usage. |

## Reading results

`Matches` has the fields `name` (command name), `help` (non-empty only when help
or version was requested) and `app` (the `App` of that level), and these methods.
Reading a name that was never defined, or with the wrong type, panics.

| Method | Returns |
|---|---|
| `m.str(name)` | string flag value or its default |
| `m.int(name)` / `m.float(name)` / `m.bool(name)` | typed flag value or default |
| `m.list(name)` | every value of a `list` flag, or the values of the `rest` positional |
| `m.pos(name)` | positional value (`""` if an optional one is absent) |
| `m.has(name)` | true if the flag or positional was given on the command line |
| `m.cmd()` | name of the subcommand that was invoked (`""` if none) |
| `m.sub()` | the `Matches` of that subcommand (panics if none) |
| `m.fail(msg)` | `fail` with the usage of this (sub)command |

## Subcommands

`app.sub(name, about)` returns a child `App`. When a command has subcommands, its
first positional must be a subcommand name (it has no positionals of its own),
and giving none is the error `missing command`. Subcommands nest to any depth:
`app remote add --name x url`.

Flags of a parent are **global** to its subcommands: they can be given before
the subcommand name or after it (`todo --file t.txt add x` and
`todo add x --file t.txt` are the same). Their values are stored in the parent's
matches, so read them from the parent: `m.str("file")`, not `m.sub().str("file")`.
A subcommand's own flags must come after its name.

## Help

Generated from the definitions, one aligned column for all sections:

```
A tiny todo manager

Usage: todo [options] <command>

Commands:
  add                Add a task
  list               List tasks
  done               Mark tasks as done

Options:
  -f, --file <str>   Todo file (default: todo.txt)
  -v, --verbose      Print more
  -h, --help         Show this help
      --version      Show the version
```

A subcommand's help shows its arguments, its options, then a `Global options:`
section with the flags inherited from its parents. Help text extras:
`(required)`, `(repeatable)`, `(default: x)` (only for non-empty / non-zero
defaults).

## Errors

`parse` returns `err(message)`; `run` prints it as `error: message`, followed by
the usage line of the (sub)command being parsed, and exits with status 2.

| Message | When |
|---|---|
| `unknown flag --titel (did you mean --title?)` | no such flag; the suggestion is the closest long name within edit distance 2 |
| `flag --title needs a value` | value flag at the end of the arguments |
| `invalid value "abc" for --count: expected an integer` | also `expected a number` (float), `expected true or false` (bool) |
| `flag --no-verbose does not take a value` | `--no-x=...` |
| `missing required flag --title` | after parsing, root first |
| `missing argument <file>` | required positional absent |
| `unexpected argument "x"` | more positionals than defined |
| `unknown command "ad" (did you mean "add"?)` | first positional of a command with subcommands |
| `missing command` | a command with subcommands was given none |

## Machine-readable output and exit codes

A `--json` flag is an ordinary bool flag; `json.print(value)` prints a JSON
value indented on stdout:

```
app.bool("json", "", "Print JSON instead of text")
m = app.run()
if (m.bool("json")) {
  json.print(json.frommap(stats))
} else {
  io.print(term.table(["NAME", "COUNT"], rows))
}
```

Exit codes of a Taz command-line tool:

| Code | When |
|---|---|
| 0 | success (`main` returned, or `main() -> int` returned 0) |
| 1 | `main() -> void!` returned an error (printed as `error: <message>`) |
| 2 | usage error: `run()` could not parse the arguments, or `fail(msg)` |
| 101 | panic (a bug: overflow, index out of bounds, `unwrap` of none...) |
| 130 | by convention after Ctrl-C (`os.catchinterrupt()`, then `os.exit(130)`) |

`main() -> int` returns its own code (truncated to 0..255).

## Publishing a tool

`taz build tool.tz -o tool` gives a native binary of a few dozen kilobytes
that only needs the C library (plus libcurl or SQLite if you use tz/http or
tz/sqlite). On Linux, `taz build --static` links everything in, so the binary
runs on any distribution. `taz build` compiles for the machine it runs on:
build each platform on that platform. The reusable GitHub workflow
`.github/workflows/release-cli.yml` of the Taz repository does it for macOS
(arm64, x86-64), Linux (x86-64, arm64, static) and Windows (x86-64), and
attaches the binaries to a GitHub release when you push a tag:

```yaml
# .github/workflows/release.yml in your tool's repository
on:
  push:
    tags: ["v*"]
jobs:
  release:
    uses: korastrip/taz-lang/.github/workflows/release-cli.yml@main
    with:
      entry: mytool.tz
      name: mytool
    permissions:
      contents: write
```

## Example: a small git-like tool

```
@imp "tz/cli"
@imp "tz/io"

fn main() {
  app = cli.app("gat", "A tiny git-like tool")
  app.version("0.1.0")
  app.bool("verbose", "v", "Print more")
  app.str("dir", "C", ".", "Run as if started in this directory")

  commit = app.sub("commit", "Record changes")
  commit.str("message", "m", "", "Commit message")
  commit.require("message")
  commit.bool("all", "a", "Stage modified files first")

  remote = app.sub("remote", "Manage remotes")
  add = remote.sub("add", "Add a remote")
  add.str("branch", "b", "main", "Branch to track")
  add.arg("name", "Remote name")
  add.arg("url", "Remote URL")
  remote.sub("list", "List remotes")

  log = app.sub("log", "Show history")
  log.int("max", "n", 10, "Number of entries")
  log.list("author", "", "Only these authors")
  log.rest("paths", "Limit to these paths")

  m = app.run()
  verbose = m.bool("verbose")
  s = m.sub()
  match (s.name) {
    "commit" => io.print("commit -m {s.str("message")} all={s.bool("all")}")
    "remote" => {
      r = s.sub()
      match (r.name) {
        "add" => io.print("remote {r.pos("name")} -> {r.pos("url")} ({r.str("branch")})")
        _ => io.print("origin")
      }
    }
    _ => io.print("log -n {s.int("max")} {len(s.list("paths"))} paths")
  }
}
```

```
$ gat -v remote add --branch dev origin https://example.com/x.git
$ gat commit -am "fix"           (cluster: -a, then -m takes "fix")
$ gat log -n 3 -- -weird-path
$ gat comit
error: unknown command "comit" (did you mean "commit"?)
Usage: gat [options] <command>
Run 'gat --help' for more information.
```

A complete tool is in `examples/cli_todo.tz`.
