/* SPDX-License-Identifier: MIT */
/* xargs - build and run command lines from standard input */
#include "libuc.h"
#include <ctype.h>
#include <sys/wait.h>

//group:text
//summary:build command lines from stdin
//applet:xargs xargs_main
//usage:[-0rt] [-n N] [-I STR] [-d DELIM] [-P N] [COMMAND [ARG]...]
//usage:Run COMMAND (default echo) with arguments read from stdin.
//usage:Input is split on blanks and newlines; quotes and \ are honoured.
//usage:  -0      items are NUL-terminated (pairs with find -print0)
//usage:  -d C    items are terminated by character C
//usage:  -n N    at most N items per command line
//usage:  -I STR  run once per line, replacing STR in the arguments
//usage:  -r      do not run COMMAND when input is empty
//usage:  -t      print each command line to stderr before running it
//usage:  -P N    run up to N commands in parallel
//example:find . -name "*.tmp" | xargs rm
//example:find . -print0 | xargs -0 ls -ld
//example:cat urls.txt | xargs -n 1 -P 4 wget
//example:ls *.png | xargs -I{} cp {} backup/{}

static char **items;
static int nitems, capitems, trace, rc, maxprocs = 1, running;

static void add_item(const char *s, size_t n)
{
	if (nitems == capitems)
		items = xrealloc(items, sizeof(char *) * (capitems = capitems ? capitems * 2 : 64));
	items[nitems++] = strndup(s, n);
}

static void reap(int block)
{
	while (running > 0) {
		int st;
		pid_t p = waitpid(-1, &st, block ? 0 : WNOHANG);
		if (p <= 0) break;
		running--;
		if (WIFEXITED(st) && WEXITSTATUS(st) == 255) { fprintf(stderr, "xargs: command exited with 255\n"); exit(124); }
		if (!WIFEXITED(st) || WEXITSTATUS(st)) rc = 123;
		block = 0;
	}
}

static void run(char **cmd, int ncmd, char **args, int nargs, const char *repl)
{
	char **argv = xmalloc(sizeof(char *) * (ncmd + nargs + 1));
	int i, k = 0;
	for (i = 0; i < ncmd; i++) {
		if (repl && nargs) {
			const char *p = strstr(cmd[i], repl);
			if (p) {
				size_t rl = strlen(repl);
				char *out = xstrdup("");
				const char *s = cmd[i];
				while ((p = strstr(s, repl))) {
					char *n = xasprintf("%s%.*s%s", out, (int)(p - s), s, args[0]);
					free(out);
					out = n;
					s = p + rl;
				}
				argv[k++] = xasprintf("%s%s", out, s);
				free(out);
				continue;
			}
		}
		argv[k++] = cmd[i];
	}
	if (!repl)
		for (i = 0; i < nargs; i++)
			argv[k++] = args[i];
	argv[k] = NULL;
	if (trace) {
		for (i = 0; i < k; i++)
			fprintf(stderr, "%s%s", i ? " " : "", argv[i]);
		fputc('\n', stderr);
	}
	while (running >= maxprocs)
		reap(1);
	if (uc_spawn(argv) > 0)
		running++;
	free(argv);
}

int xargs_main(int argc, char **argv)
{
	int c, maxn = 0, noempty = 0, delim = -1, i;
	const char *repl = NULL;
	char *line = NULL;
	size_t cap = 0;
	ssize_t n;
	char **cmd;
	int ncmd;
	static char *defcmd[] = { "echo", NULL };

	while ((c = getopt(argc, argv, "+0rtn:I:d:P:x")) != -1) {
		switch (c) {
		case '0': delim = 0; break;
		case 'r': noempty = 1; break;
		case 't': trace = 1; break;
		case 'n': maxn = (int)uc_atoll(optarg); break;
		case 'I': repl = optarg; maxn = 1; break;
		case 'd': delim = (unsigned char)optarg[0]; break;
		case 'P': maxprocs = (int)uc_atoll(optarg); if (maxprocs < 1) maxprocs = 1; break;
		case 'x': break;
		default: return uc_usage();
		}
	}
	cmd = optind < argc ? argv + optind : defcmd;
	ncmd = optind < argc ? argc - optind : 1;

	if (repl || delim >= 0) {
		int d = repl && delim < 0 ? '\n' : delim;
		while ((n = getdelim(&line, &cap, d, stdin)) > 0) {
			if (line[n - 1] == d) line[--n] = 0;
			if (repl && !n) continue;
			add_item(line, n);
		}
	} else {
		/* blank-separated with quote handling */
		int ch, q = 0, have = 0;
		char *buf = NULL;
		size_t bl = 0, bc = 0;
		while ((ch = getchar()) != EOF) {
			if (!q && (ch == '\'' || ch == '"')) { q = ch; have = 1; continue; }
			if (q && ch == q) { q = 0; continue; }
			if (!q && ch == '\\') { ch = getchar(); if (ch == EOF) break; }
			else if (!q && isspace(ch)) {
				if (have) { add_item(buf ? buf : "", bl); bl = 0; have = 0; }
				continue;
			}
			if (bl + 1 >= bc) buf = xrealloc(buf, bc = bc * 2 + 64);
			buf[bl++] = ch;
			have = 1;
		}
		if (q) uc_die("unmatched %s quote", q == '"' ? "double" : "single");
		if (have) add_item(buf ? buf : "", bl);
		free(buf);
	}
	if (!nitems) {
		if (!noempty && !repl)
			run(cmd, ncmd, NULL, 0, NULL);
	} else {
		int per = maxn > 0 ? maxn : 4096;
		for (i = 0; i < nitems; i += per) {
			run(cmd, ncmd, items + i, nitems - i < per ? nitems - i : per, repl);
		}
	}
	while (running)
		reap(1);
	return rc;
}
