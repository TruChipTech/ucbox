# The ucbox shell (`sh`)

`sh` is a small POSIX-style command shell. It is meant both for scripts
(boot scripts, installers, build steps) and for interactive use on small
systems.

* [Starting the shell](#starting-the-shell)
* [Interactive use](#interactive-use)
* [Grammar](#grammar)
* [Expansions](#expansions)
* [Redirections](#redirections)
* [Built-in commands](#built-in-commands)
* [Variables](#variables)
* [Running other commands](#running-other-commands)
* [Differences from a full POSIX shell](#differences-from-a-full-posix-shell)

---

## Starting the shell

```
sh                         interactive (when stdin and stderr are terminals)
sh FILE [ARG]...           run a script; $0 = FILE, $1... = ARGs
sh -c 'CMD' [NAME [ARG]...]  run CMD; $0 = NAME
sh -e ...                  exit when a command fails
sh -x ...                  print each command before running it
sh -i                      force interactive mode
```

When it starts interactively, the shell runs the file named by `$ENV`, or
`~/.ucshrc` if `ENV` is not set.

---

## Interactive use

Line editing (when built with `FEATURE_SH_EDIT`):

| Key | Action |
|---|---|
| ← → / Ctrl-B Ctrl-F | Move cursor |
| Home End / Ctrl-A Ctrl-E | Start / end of line |
| ↑ ↓ / Ctrl-P Ctrl-N | Previous / next history entry |
| Backspace, Delete, Ctrl-D | Delete character (Ctrl-D on an empty line exits) |
| Ctrl-U / Ctrl-K | Delete to start / end of line |
| Ctrl-W | Delete previous word |
| Ctrl-L | Clear screen |
| Ctrl-C | Cancel the current line |
| TAB | Complete a command (first word) or a file name; press twice to list matches |

History is kept in `~/.ucsh_history` (last 500 entries). Commands typed
over several lines are stored as one line, joined with `;` where needed,
so they work when recalled. `history` lists the entries.

**Prompt.** `PS1` (default: a colored `user@host:dir$ `) and `PS2`
(default `> `, shown while a command is incomplete) understand:

| Sequence | Meaning |
|---|---|
| `\u` | user name |
| `\h` / `\H` | host name (short / full) |
| `\w` / `\W` | current directory (with `~` / last part only) |
| `\$` | `#` for root, `$` otherwise |
| `\n` `\e` `\a` `\\` | newline, escape, bell, backslash |
| `\[` `\]` | accepted and ignored |

```sh
PS1='\e[1;33m\w\e[0m \$ '
```

Background jobs (`cmd &`) print their PID. Their exit is reported before
the next prompt. Ctrl-C interrupts the foreground command, not the shell.

---

## Grammar

```sh
cmd1 | cmd2 | cmd3             # pipeline (status of the last command)
! cmd                          # invert status
cmd1 && cmd2 || cmd3           # and / or lists
cmd1 ; cmd2                    # sequence
cmd &                          # background
( cmds )                       # subshell
{ cmds; }                      # group in the current shell

if cond; then ...; elif cond; then ...; else ...; fi
while cond; do ...; done
until cond; do ...; done
for name in word...; do ...; done
for name; do ...; done         # loops over "$@"
case word in
    pat1|pat2) ... ;;
    *.txt)     ... ;;
esac

name() { body; }               # function definition
```

* `#` starts a comment.
* A `\` at the end of a line continues the command on the next line.
* Commands may span lines wherever the grammar expects more input (after
  `|`, `&&`, `then`, inside quotes, ...).

---

## Expansions

Words are expanded in this order: tilde, parameters, command substitution
and arithmetic (left to right), then field splitting and file name globbing
of unquoted results, then quote removal.

| Form | Result |
|---|---|
| `~`, `~user` | home directory |
| `$name`, `${name}` | variable value |
| `$1`…`$9`, `${10}` | positional parameters |
| `$#` `$@` `$*` | count / all parameters (`"$@"` keeps each one as a separate word) |
| `$?` `$$` `$!` `$0` `$-` | last status, shell PID, last background PID, script name, options |
| `${name:-word}` | `word` if `name` is unset or empty |
| `${name-word}` | `word` if `name` is unset |
| `${name:=word}` | as `:-`, and also assign it |
| `${name:+word}` | `word` if `name` is set and not empty |
| `${name:?msg}` | error if unset or empty |
| `${#name}` | length of the value |
| `${name#pat}` `${name##pat}` | remove shortest / longest matching prefix |
| `${name%pat}` `${name%%pat}` | remove shortest / longest matching suffix |
| `$(cmd)`, `` `cmd` `` | output of `cmd` with trailing newlines removed |
| `$((expr))` | integer arithmetic |
| `*` `?` `[abc]` `[a-z]` `[!x]` | file name globbing (left unchanged if nothing matches) |

Quoting: `'...'` keeps everything literally. `"..."` keeps everything
except `$`, `` ` `` and `\` before `$ ` `` ` `` `" \ newline`. A `\` outside
quotes escapes the next character.

**Arithmetic** supports integers with the C operators
`+ - * / % << >> < <= > >= == != & ^ | && || ! ~`, unary `-`/`+`,
parentheses, and variable names (`$((i + 1))` or `$((i+1))`).

```sh
file=/var/log/app.log.gz
echo ${file##*/}        # app.log.gz
echo ${file%.gz}        # /var/log/app.log
echo ${#file}           # 19
echo $(( (3 + 4) * 2 )) # 14
```

---

## Redirections

| Form | Meaning |
|---|---|
| `< file` | stdin from file |
| `> file`, `>\| file` | stdout to file (truncate) |
| `>> file` | stdout to file (append) |
| `<> file` | open read/write on stdin |
| `N> file`, `N>> file`, `N< file` | the same for file descriptor N |
| `2>&1`, `>&2`, `N>&M` | duplicate a descriptor |
| `N>&-` | close a descriptor |
| `<<WORD` | here-document up to a line `WORD` (with expansion) |
| `<<'WORD'` | here-document without expansion |
| `<<-WORD` | here-document, leading tabs removed |

Redirections work on simple commands, compound commands
(`while ... done > out`), groups and subshells.

```sh
make > build.log 2>&1
while read -r line; do echo "> $line"; done < input.txt
cat <<EOF > config.ini
user=$USER
home=$HOME
EOF
```

---

## Built-in commands

These run inside the shell process:

| Command | Description |
|---|---|
| `cd [DIR\|-]` | Change directory (`-` = previous, none = `$HOME`); sets `PWD`, `OLDPWD` |
| `pwd` | Print current directory |
| `exit [N]` | Exit the shell |
| `export [NAME[=VALUE]]...` | Set variables; without arguments, list them |
| `unset [-f] NAME...` | Remove variables (or functions with `-f`) |
| `local NAME[=VALUE]...` | Function-local variable, restored when the function returns |
| `set [-ex] [+ex] [-- ARG...]` | Set options / positional parameters; alone: list variables |
| `shift [N]` | Shift positional parameters |
| `. FILE`, `source FILE` | Run FILE in the current shell (searched in `PATH` if it has no `/`) |
| `eval ARG...` | Run the arguments as a command |
| `exec [CMD [ARG]...]` | Replace the shell with CMD; without CMD, apply redirections permanently |
| `read [-r] [-p PROMPT] [NAME...]` | Read a line and split it into variables (`REPLY` if none) |
| `return [N]` | Return from a function |
| `break [N]`, `continue [N]` | Loop control (N levels) |
| `wait [PID]...` | Wait for background jobs |
| `umask [MODE]` | Show or set the file creation mask |
| `type NAME...` | Show whether NAME is a function, built-in, ucbox command or file |
| `history` | Show command history (interactive builds) |
| `true`, `false`, `:` | Return 0 / 1 / 0 |

`echo`, `printf`, `test` and `[` also run inside the shell process, without
starting a new process, which makes scripts with many tests fast.

---

## Variables

The shell uses the process environment for variables, so every variable
is visible to the commands it starts (as if `export` had been used).
`VAR=value cmd` sets a variable only for that command.

| Variable | Use |
|---|---|
| `PATH` | Command search path |
| `HOME` | `cd` with no argument, `~` |
| `PS1`, `PS2` | Prompts |
| `IFS` | Field separators for splitting and `read` (default space, tab, newline) |
| `ENV` | Start-up file for interactive shells |
| `PWD`, `OLDPWD` | Set by `cd` |

---

## Running other commands

For a command name without `/`, the shell looks in this order:

1. functions
2. shell built-ins
3. ucbox commands (with `FEATURE_PREFER_APPLETS`, the default). They run in a
   forked child without `exec`, so they work even if no links are installed.
4. `PATH`
5. ucbox commands (if `FEATURE_PREFER_APPLETS` is off)

Exit status `127` means "not found" and `126` means "found but cannot be
run". A command killed by a signal gives `128+N`.

---

## Differences from a full POSIX shell

To stay small, these are not supported:

* job control (`fg`, `bg`, `jobs`, Ctrl-Z)
* `trap`, `getopts`, `alias`, `readonly`, `times`, `ulimit`
* `$LINENO`, `${name/pat/rep}` and other non-POSIX extensions
* arithmetic assignment operators (`$((i += 1))`, `$((i++))`)
* `[[ ... ]]` (use `test` / `[`)

Other differences:

* All variables are exported (see [Variables](#variables)).
* In a non-interactive shell reading commands from a pipe, input is
  buffered, so a command in the script that reads from stdin does not see
  the remaining lines of the script.
