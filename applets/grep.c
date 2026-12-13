/* SPDX-License-Identifier: MIT */
/* grep - print lines matching a pattern */
#include "libuc.h"
#include <regex.h>

//group:text
//summary:search text for patterns
//applet:grep grep_main
//usage:[-EFivwxcnlLhHoqsr] [-A N] [-B N] [-C N] [-m N] [-e PAT]... [-f FILE] PATTERN [FILE]...
//usage:Search FILEs (or stdin) for lines matching PATTERN.
//usage:Matches are highlighted on a terminal (unless NO_COLOR is set).
//usage:  -E  extended regex          -F  fixed strings, not regex
//usage:  -i  ignore case             -v  select non-matching lines
//usage:  -w  match whole words       -x  match whole lines
//usage:  -c  print count per file    -n  print line numbers
//usage:  -l  print names of matching files   -L  of non-matching files
//usage:  -h  never print file names  -H  always print file names
//usage:  -o  print only the matched parts
//usage:  -q  quiet, exit status only -s  no messages about bad files
//usage:  -r  search directories recursively
//usage:  -A N / -B N / -C N   print N lines of context after/before/both
//usage:  -m N  stop after N matching lines
//usage:  -e PAT  add a pattern       -f FILE  read patterns from FILE
//example:grep -rn TODO src/
//example:grep -i error /var/log/syslog
//example:grep -v "^#" config.conf          # strip comments
//example:grep -oE "[0-9]+\.[0-9]+\.[0-9]+\.[0-9]+" access.log
//example:grep -C 2 panic dmesg.txt        # with context

static int o_fixed, o_icase, o_inv, o_word, o_line, o_count, o_num, o_list;
static int o_nolist, o_only, o_quiet, o_silent, o_rec, o_names = -1, color;
static int after, before, ecflags = 0;
static long maxcount = -1;
static char **pats;
static int npats;
static regex_t *res;
static int status = 1;

static void add_pat(const char *p)
{
	/* a pattern with newlines is several patterns */
	const char *nl;
	do {
		nl = strchr(p, '\n');
		pats = xrealloc(pats, sizeof(char *) * (npats + 1));
		pats[npats++] = nl ? strndup(p, nl - p) : xstrdup(p);
		p = nl + 1;
	} while (nl);
}

static int is_word(int c) { return c == '_' || (c >= '0' && c <= '9') || ((c | 32) >= 'a' && (c | 32) <= 'z'); }

/* find first match at or after s; returns 1 and sets so/eo (offsets from line) */
static int find(const char *line, const char *s, int notbol, regoff_t *so, regoff_t *eo)
{
	int i, found = 0;
	regoff_t bs = 0, be = 0;
	for (i = 0; i < npats; i++) {
		const char *p = s;
		for (;;) {
			regoff_t ms, me;
			if (o_fixed) {
				const char *m = o_icase ? strcasestr(p, pats[i]) : strstr(p, pats[i]);
				if (!m) break;
				ms = m - line;
				me = ms + strlen(pats[i]);
			} else {
				regmatch_t rm;
				if (regexec(&res[i], p, 1, &rm, (notbol || p != line) ? REG_NOTBOL : 0))
					break;
				ms = (p - line) + rm.rm_so;
				me = (p - line) + rm.rm_eo;
			}
			if ((o_line && (ms != 0 || line[me])) ||
			    (o_word && ((ms > 0 && is_word((unsigned char)line[ms - 1])) ||
					is_word((unsigned char)line[me])))) {
				if (!line[ms]) break;
				p = line + ms + 1;   /* retry later in the line */
				continue;
			}
			if (!found || ms < bs || (ms == bs && me > be)) {
				bs = ms;
				be = me;
				found = 1;
			}
			break;
		}
	}
	if (found) { *so = bs; *eo = be; }
	return found;
}

static void prefix(const char *name, unsigned long ln, char sepc)
{
	if (o_names) {
		if (color) printf("\033[35m%s\033[36m%c" UC_RESET, name, sepc);
		else printf("%s%c", name, sepc);
	}
	if (o_num) {
		if (color) printf("\033[32m%lu\033[36m%c" UC_RESET, ln, sepc);
		else printf("%lu%c", ln, sepc);
	}
}

static void print_match_line(const char *line, size_t len, const char *name, unsigned long ln)
{
	regoff_t so, eo;
	const char *p = line;
	if (o_only) {
		while (*p && find(line, p, 0, &so, &eo)) {
			if (eo == so) { p = line + so + 1; continue; }
			prefix(name, ln, ':');
			if (color) printf("\033[1;31m%.*s" UC_RESET "\n", (int)(eo - so), line + so);
			else printf("%.*s\n", (int)(eo - so), line + so);
			p = line + eo;
		}
		return;
	}
	prefix(name, ln, ':');
	if (color && !o_inv) {
		while (*p && find(line, p, 0, &so, &eo) && eo > so) {
			fwrite(p, 1, line + so - p, stdout);
			printf("\033[1;31m%.*s" UC_RESET, (int)(eo - so), line + so);
			p = line + eo;
		}
		fwrite(p, 1, line + len - p, stdout);
	} else {
		fwrite(line, 1, len, stdout);
	}
	putchar('\n');
}

static int grep_file(FILE *f, const char *name)
{
	char *line = NULL, **ring = NULL;
	size_t cap = 0;
	ssize_t n;
	unsigned long ln = 0, count = 0, last_printed = 0;
	int pending_after = 0, rb = 0, rn = 0, any_printed = 0;

	if (before)
		ring = xzalloc(sizeof(char *) * before);
	while ((n = getline(&line, &cap, f)) > 0) {
		regoff_t so, eo;
		int m;
		if (line[n - 1] == '\n')
			line[--n] = 0;
		ln++;
		m = find(line, line, 0, &so, &eo) ^ o_inv;
		if (m) {
			count++;
			status = 0;
			if (o_quiet)
				exit(0);
			if (o_list || o_nolist)
				break;
			if (!o_count) {
				/* separator between non-adjacent context groups */
				if ((before || after) && any_printed && ln - rn > last_printed + 1)
					puts(color ? "\033[36m--" UC_RESET : "--");
				for (; rn > 0; rn--) {
					int idx = (rb - rn + before) % before;
					prefix(name, ln - rn, '-');
					puts(ring[idx]);
				}
				/* rn is now 0: buffered lines were printed */
				print_match_line(line, n, name, ln);
				last_printed = ln;
				any_printed = 1;
				pending_after = after;
			}
			if (maxcount >= 0 && (long)count >= maxcount)
				break;
		} else if (pending_after > 0) {
			prefix(name, ln, '-');
			puts(line);
			last_printed = ln;
			pending_after--;
		} else if (before) {
			free(ring[rb]);
			ring[rb] = xstrdup(line);
			rb = (rb + 1) % before;
			if (rn < before) rn++;
		}
	}
	if (o_count) {
		if (o_names) printf("%s:", name);
		printf("%lu\n", count);
	}
	if (o_list && count)
		puts(name);
	if (o_nolist && !count)
		puts(name);
	if (ring) {
		int i;
		for (i = 0; i < before; i++) free(ring[i]);
		free(ring);
	}
	free(line);
	return 0;
}

static void grep_path(const char *path);

static int walk_cb(const char *p, const struct stat *st, int depth, int post, void *ctx)
{
	if (S_ISREG(st->st_mode))
		grep_path(p);
	return 0;
}

static void grep_path(const char *path)
{
	FILE *f;
	struct stat st;
	if (o_rec && strcmp(path, "-") && stat(path, &st) == 0 && S_ISDIR(st.st_mode)) {
		uc_walk(path, 0, walk_cb, NULL);
		return;
	}
	f = strcmp(path, "-") ? fopen(path, "r") : stdin;
	if (!f) {
		if (!o_silent) uc_pwarn("%s", path);
		status = 2;
		return;
	}
	grep_file(f, strcmp(path, "-") ? path : "(standard input)");
	uc_fclose(f);
}

int grep_main(int argc, char **argv)
{
	int c, i, nf;
	char **files;

	while ((c = getopt(argc, argv, "EFGivwxcnlLhHoqsrRA:B:C:m:e:f:yUIZ")) != -1) {
		switch (c) {
		case 'E': ecflags |= REG_EXTENDED; break;
		case 'F': o_fixed = 1; break;
		case 'G': ecflags &= ~REG_EXTENDED; break;
		case 'i': case 'y': o_icase = 1; break;
		case 'v': o_inv = 1; break;
		case 'w': o_word = 1; break;
		case 'x': o_line = 1; break;
		case 'c': o_count = 1; break;
		case 'n': o_num = 1; break;
		case 'l': o_list = 1; break;
		case 'L': o_nolist = 1; break;
		case 'h': o_names = 0; break;
		case 'H': o_names = 1; break;
		case 'o': o_only = 1; break;
		case 'q': o_quiet = 1; break;
		case 's': o_silent = 1; break;
		case 'r': case 'R': o_rec = 1; break;
		case 'A': after = (int)uc_atoll(optarg); break;
		case 'B': before = (int)uc_atoll(optarg); break;
		case 'C': after = before = (int)uc_atoll(optarg); break;
		case 'm': maxcount = (long)uc_atoll(optarg); break;
		case 'e': add_pat(optarg); break;
		case 'f': {
			size_t len;
			char *d = uc_read_file(optarg, &len);
			if (!d) uc_pdie("%s", optarg);
			if (len && d[len - 1] == '\n') d[len - 1] = 0;
			add_pat(d);
			free(d);
			break;
		}
		case 'U': case 'I': case 'Z': break;
		default: return uc_usage();
		}
	}
	if (!npats) {
		if (optind >= argc)
			return uc_usage();
		add_pat(argv[optind++]);
	}
	color = uc_use_color(1);
	if (!o_fixed) {
		res = xmalloc(sizeof(regex_t) * npats);
		for (i = 0; i < npats; i++) {
			int e = regcomp(&res[i], pats[i], ecflags | (o_icase ? REG_ICASE : 0));
			if (e) {
				char msg[128];
				regerror(e, &res[i], msg, sizeof(msg));
				uc_die("bad pattern '%s': %s", pats[i], msg);
			}
		}
	}
	nf = argc - optind;
	if (nf == 0 && o_rec) {
		static char *dot[] = { ".", NULL };
		files = dot;
		nf = 2; /* force names */
	} else {
		files = uc_args(nf, argv + optind);
	}
	if (o_names < 0)
		o_names = nf > 1 || o_rec;
	for (i = 0; files[i]; i++)
		grep_path(files[i]);
	return status;
}
