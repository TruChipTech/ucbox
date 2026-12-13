# ucbox internals

This document explains how ucbox is put together and how to add a command.

* [Overview](#overview)
* [Start-up and dispatch](#start-up-and-dispatch)
* [Command source files](#command-source-files)
* [Adding a command](#adding-a-command)
* [The shared library (libuc)](#the-shared-library-libuc)
* [The shell](#the-shell)
* [Keeping it small](#keeping-it-small)
* [Coding conventions](#coding-conventions)

---

## Overview

```
   applets/*.c ──> scripts/genkconfig.sh ──> applets/Config.in
                                                   │
                         Config.in ── make menuconfig / defconfig ──> .config
                                                                        │
                                                        scripts/genconfig.sh
                                                         │        │        │
                                                  config.mk  config.h  applets.h   (build/)
                                                         │        │        │
              Makefile ──> compile src/*.c + enabled applets/*.c ──> link ──> ucbox
```

* **`Config.in`**: Kconfig for build options and features. It sources
  **`applets/Config.in`**, the command menus, which is generated from the
  applet sources.

* **`src/main.c`**: the dispatcher. It holds the sorted command table and
  the front-end options (`--list`, `--install`, `--config`, ...).
* **`src/libuc.c` / `libuc.h`**: helpers shared by commands: error
  messages, memory, file I/O, recursive copy/remove/walk, number, size,
  mode, date and duration parsing, terminal and process helpers.
* **`applets/*.c`**: one file per command (a few files provide two names).
* Everything is compiled with `-ffunction-sections -fdata-sections` and
  linked with `--gc-sections`, so code no enabled command uses is dropped,
  including unused libuc helpers.

---

## Start-up and dispatch

`main()` in `src/main.c`:

1. Takes the basename of `argv[0]`.
2. If it doesn't start with `ucbox`, looks it up as a command and runs it.
3. Otherwise, or if no such command exists, acts as the multi-call front
   end: handles `--options`, or runs `argv[1]` as the command.
4. Unknown names print an error and, with `FEATURE_SUGGEST`, up to six
   suggestions (Levenshtein distance ≤ 2, or prefix match).

`ucbox_run(argc, argv)` does the actual call:

* binary search in the sorted table (`bsearch`)
* sets `applet_name` and `applet_usage` (used by error and help messages)
* handles `--help` (except for `echo`, `test` and `[`, where it is an ordinary argument)
* calls `NAME_main(argc, argv)` and flushes stdout, turning write errors
  into a non-zero exit status

Other code can run commands through `ucbox_run()` or `uc_exec()`. This is
how the shell, `env`, `xargs`, `find -exec`, `timeout` and `watch` run
built-in commands without needing links.

---

## Command source files

Each command is an ordinary C file with special comments that the build
scripts read:

```c
/* SPDX-License-Identifier: MIT */
/* rev - reverse characters in each line */
#include "libuc.h"

//group:text
//summary:reverse each line
//applet:rev rev_main
//usage:[FILE]...
//usage:Print each line of FILEs with its characters reversed.
//example:echo hello | rev                 # olleh

int rev_main(int argc, char **argv)
{
	...
}
```

| Comment | Meaning |
|---|---|
| `//group:` | Kconfig menu: `files`, `text`, `system` or `shell` |
| `//summary:` | Short text shown after the name in `menuconfig` |
| `//applet:NAME FUNCTION` | Registers command `NAME`, implemented by `FUNCTION`. A file may have several. |
| `//usage:` (first line) | Synopsis, printed after `Usage: NAME `. |
| `//usage:` (more lines) | Description. Lines starting with spaces are option descriptions. These lines are compiled into the binary only with `FEATURE_HELP`, and also become the Kconfig help text. |
| `//example:` | Example for `docs/COMMANDS.md`; never compiled in. |

`scripts/genkconfig.sh` turns each file into a Kconfig symbol (`rev.c` →
`config REV`, default `y`) in `applets/Config.in`. `scripts/genconfig.sh`
collects the comments of the enabled files into `build/applets.h`:

```c
APPLET("rev", rev_main, "[FILE]...\nPrint each line of FILEs ...")
```

`main.c` includes that file twice: once to declare the functions, and
once to fill the table.

---

## Adding a command

1. **Create `applets/NAME.c`:**

   ```c
   /* SPDX-License-Identifier: MIT */
   /* tac - print lines in reverse order */
   #include "libuc.h"

   //group:text
   //summary:print lines in reverse order
   //applet:tac tac_main
   //usage:[FILE]...
   //usage:Print FILEs (or stdin) with the last line first.
   //example:tac log.txt

   int tac_main(int argc, char **argv)
   {
   	char **lines = NULL, *line = NULL;
   	size_t n = 0, cap = 0;
   	int rc = 0;

   	for (argv = uc_args(argc - 1, argv + 1); *argv; argv++) {
   		FILE *f = uc_fopen_read(*argv);   /* handles "-", prints errors */
   		if (!f) { rc = 1; continue; }
   		while (getline(&line, &cap, f) > 0) {
   			lines = xrealloc(lines, sizeof(char *) * (n + 1));
   			lines[n++] = xstrdup(line);
   		}
   		uc_fclose(f);
   	}
   	while (n--)
   		fputs(lines[n], stdout);
   	return rc;
   }
   ```

2. **That's all for configuration.** `make` regenerates
   `applets/Config.in`, adds `CONFIG_TAC` (default `y`) to `.config`, and
   the command shows up in `make menuconfig` under "Text processing". To
   keep it out of a profile, add `# CONFIG_TAC is not set` to that
   `configs/*_defconfig` file.

3. **Build, try, test:**

   ```sh
   make && ./ucbox tac --help && printf '1\n2\n' | ./ucbox tac
   ```

   Add cases to `tests/run.sh`:

   ```sh
   t "tac" "2
   1" 'printf "1\n2\n" | $U tac'
   ```

4. **Regenerate the docs:** `make docs`.

Guidelines:

* Parse options with `getopt()`. On a bad option, `return uc_usage();`.
* Report errors with `uc_warn()` / `uc_pwarn()` (`pwarn` appends
  `strerror(errno)`), keep going where it makes sense, and return `1`.
  Use `uc_die()` / `uc_pdie()` for fatal errors.
* Use `xmalloc()`, `xrealloc()`, `xstrdup()` and `xasprintf()`; they never
  return NULL.
* Don't keep state in static variables that would break if the shell ran
  the command twice in one process. Only `echo`, `printf` and `test` run
  that way, and they reset their state on entry.
* Check whether `libuc` already has what you need before writing a helper.
  If a helper is useful to two or more commands, put it in `libuc`.

---

## The shared library (libuc)

| Area | Functions |
|---|---|
| Messages | `uc_warn`, `uc_pwarn`, `uc_die`, `uc_pdie`, `uc_usage`, `uc_help`, `uc_exit` |
| Memory | `xmalloc`, `xzalloc`, `xrealloc`, `xstrdup`, `xasprintf` |
| Files | `uc_args` (argv or `{"-"}`), `uc_open_read`, `uc_fopen_read`, `uc_fclose`, `uc_write_all`, `uc_copyfd` (sendfile with fallback), `uc_read_file`, `uc_path_join`, `uc_basename`, `uc_mkdir_p` |
| Trees | `uc_walk` (recursive walk with pre/post callbacks), `uc_copy` (cp/mv engine: recursive, preserve, no-clobber, update), `uc_remove_tree` |
| Parsing | `uc_atoll`, `uc_atosize` (`10K`), `uc_parse_duration` (`1m30s`), `uc_parse_date` (`@epoch`, ISO, `yesterday`...), `uc_parse_mode` (octal and symbolic), `uc_parse_signal`, `uc_unescape` (`\n`, `\x41`, `\0101`) |
| Formatting | `uc_human` (`1.5K`), `uc_mode_string` (`-rwxr-xr-x`), `uc_signal_name` |
| Terminal | `uc_use_color` (tty, `NO_COLOR`, `TERM=dumb`), `uc_lscolor`, `uc_term_width` |
| Processes | `uc_exec` (built-in or `PATH`), `uc_spawn`, `uc_wait` |
| Other | `uc_mnt_next` (mount table parser), `uc_hash_main` (checksum command driver) |

**In-process execution.** `uc_exit()` and `uc_die()` jump to
`*uc_exit_jmp` instead of calling `exit()` when it is set. The shell uses
this to run `echo`, `printf` and `test` inside its own process: a fatal
error in those commands returns to the shell instead of ending it.

---

## System pieces

* **`applets/init.c`**: inittab parser (both formats), process spawning
  with controlling terminals, runlevels, respawn throttling, and the
  shutdown sequence. As PID 1 it waits for signals with `sigtimedwait()`
  (all handled signals stay blocked), so there are no races between a
  signal and the next wait. Run by a user, it acts as `telinit`.
* **`applets/mdev.c`**: rule parser, sysfs scan (`/sys/dev/{char,block}`),
  netlink uevent daemon and hotplug helper sharing one `handle()` function.
* **`scripts/mkrootfs.sh`**: creates the tree, writes init-specific files
  from here-documents, copies host programs with their libraries (`ldd`),
  applies the overlay, and creates the images. It only deletes inside an
  output directory that carries its `.ucbox-output` marker.
* **`scripts/mkcpio.c`**: newc cpio writer driven by a spec file
  (`dir`/`file`/`slink`/`nod`), so the initramfs has root-owned files and
  device nodes without root privileges.
* **`scripts/minikconf.awk`**: resolves Kconfig defaults, choices,
  `depends on` and `select` when no Kconfig frontend is installed. Its
  output is byte-identical to kconfig-conf for ucbox's Kconfig files.

---

## The shell

`applets/sh.c` is organized in layers:

1. **Lexer** (`next_token`, `scan_word`): splits input into words,
   operators and redirections. Words keep their quotes for the expansion
   step. Here-document bodies are read when the newline after `<<WORD`
   is reached.
2. **Parser**: recursive descent producing a tree of `struct node`
   (`N_CMD`, `N_PIPE`, `N_AND`, `N_IF`, `N_FOR`, `N_CASE`, `N_FUNC`, ...).
   Errors `longjmp` back with "syntax error" or "incomplete input". The
   interactive loop uses "incomplete" (`check_complete`) to decide whether
   to show `PS2` and read another line.
3. **Expansion** (`exp_raw`, `ex_dollar`): builds two buffers in parallel,
   the literal text and a glob pattern in which quoted characters are
   escaped. This handles quoting, field splitting and globbing in one pass.
4. **Execution** (`run_node`, `run_simple`, `run_pipe`): functions and
   built-ins run in-process with saved and restored file descriptors.
   Pipeline members and external commands are forked. `EX_NOFORK` lets the
   last command in a child replace the child instead of forking again.
5. **Line editor** (`read_line_edit`, `complete`): raw-mode terminal
   input, history and completion.

Commands are parsed and run one complete line at a time, so a function
defined earlier in a script is available to the lines that follow.

---

## Keeping it small

* `-Os`, function and data sections, `--gc-sections`, `-s`, no unwind
  tables, no build ID, and (with `HARDEN = n`) no stack protector or
  fortify checks.
* Static linking with musl gives the smallest self-contained binary. Most
  of the remaining size is libc: regular expressions (`grep`, `sed`),
  `printf`, `strtod`, `malloc` and time zones.
* Help text is about 20 KB. Builds without `FEATURE_HELP` print a short
  "invalid arguments" message instead.
* `make size` shows the size of each object file.
* Prefer `libuc` helpers over new code, and stdio/libc functions that
  other commands already use (they are linked in once).

---

## Coding conventions

* C99 with GNU extensions (`-std=gnu99`), Linux.
* Tabs for indentation, K&R braces.
* Every command builds warning-free with gcc and clang at `-Wall -Wextra`.
* Each command keeps its options compatible with common Unix usage.
  Extensions are added where they help and documented in `//usage:`.
