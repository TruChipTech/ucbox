/* SPDX-License-Identifier: MIT */
/* sort - sort lines of text */
#include "libuc.h"
#include <ctype.h>

//group:text
//summary:sort lines
//applet:sort sort_main
//usage:[-rnhfubcz] [-k N[,M]] [-t SEP] [-o FILE] [FILE]...
//usage:Sort lines of all FILEs (or stdin) and print them.
//usage:  -r      reverse the result
//usage:  -n      numeric sort (-12.5 < 3)
//usage:  -h      human-numeric sort (1K < 2M < 1G)
//usage:  -f      ignore case
//usage:  -u      output only the first of equal lines
//usage:  -b      ignore leading blanks
//usage:  -c      only check whether input is sorted
//usage:  -z      lines end with NUL, not newline
//usage:  -k N,M  sort by fields N through M (1-based)
//usage:  -t SEP  field separator (default: blank to non-blank transition)
//usage:  -o FILE write the result to FILE (may be an input file)
//example:sort names.txt
//example:sort -n -r numbers.txt
//example:du -sh * | sort -h
//example:sort -t: -k3 -n /etc/passwd
//example:sort -u -o list.txt list.txt

static int o_rev, o_num, o_human, o_fold, o_blank, kstart, kend;
static int sep = -1;

static const char *field(const char *s, int n, const char **end)
{
	const char *p = s;
	int i;
	for (i = 1; i < n && *p; i++) {
		if (sep >= 0) {
			p = strchr(p, sep);
			if (!p) { p = s + strlen(s); break; }
			p++;
		} else {
			while (*p && isblank((unsigned char)*p)) p++;
			while (*p && !isblank((unsigned char)*p)) p++;
		}
	}
	*end = s + strlen(s);
	if (kend) {
		const char *q = p;
		for (; i <= kend && *q; i++) {
			if (sep >= 0) {
				const char *r = strchr(q, sep);
				if (!r) { q = s + strlen(s); break; }
				q = (i == kend) ? r : r + 1;
			} else {
				while (*q && isblank((unsigned char)*q)) q++;
				while (*q && !isblank((unsigned char)*q)) q++;
			}
		}
		*end = q;
	}
	return p;
}

static double human(const char *s)
{
	char *e;
	double v = strtod(s, &e);
	const char *u = "KMGTPE", *f;
	if (*e && (f = strchr(u, toupper((unsigned char)*e))))
		while (f-- >= u) v *= 1024;
	return v;
}

static int cmp(const void *a, const void *b)
{
	const char *x = *(char *const *)a, *y = *(char *const *)b;
	const char *xe = x + strlen(x), *ye = y + strlen(y);
	int r;
	if (kstart) {
		x = field(x, kstart, &xe);
		y = field(y, kstart, &ye);
	}
	if (o_blank || o_num || o_human) {
		while (x < xe && isblank((unsigned char)*x)) x++;
		while (y < ye && isblank((unsigned char)*y)) y++;
	}
	if (o_num || o_human) {
		double dx = o_human ? human(x) : strtod(x, NULL);
		double dy = o_human ? human(y) : strtod(y, NULL);
		r = dx < dy ? -1 : dx > dy;
	} else {
		size_t lx = xe - x, ly = ye - y;
		r = o_fold ? strncasecmp(x, y, lx < ly ? lx : ly) : memcmp(x, y, lx < ly ? lx : ly);
		if (!r) r = lx < ly ? -1 : lx > ly;
	}
	return o_rev ? -r : r;
}

static int cmp_full(const void *a, const void *b)
{
	int r = cmp(a, b);
	if (!r) {  /* last resort: whole line, so output is deterministic */
		r = strcmp(*(char *const *)a, *(char *const *)b);
		if (o_rev) r = -r;
	}
	return r;
}

int sort_main(int argc, char **argv)
{
	int c, uniq = 0, check = 0, rc = 0, eol = '\n';
	const char *outfile = NULL;
	char **lines = NULL, *line = NULL;
	size_t n = 0, cap = 0, lcap = 0, i;
	ssize_t len;

	while ((c = getopt(argc, argv, "rnhfubczk:t:o:sMV")) != -1) {
		switch (c) {
		case 'r': o_rev = 1; break;
		case 'n': o_num = 1; break;
		case 'h': o_human = 1; break;
		case 'f': o_fold = 1; break;
		case 'u': uniq = 1; break;
		case 'b': o_blank = 1; break;
		case 'c': check = 1; break;
		case 'z': eol = 0; break;
		case 'k': {
			char *e;
			kstart = strtol(optarg, &e, 10);
			while (*e && *e != ',') e++;
			if (*e == ',') kend = strtol(e + 1, NULL, 10);
			if (kstart < 1) uc_die("invalid key '%s'", optarg);
			break;
		}
		case 't': sep = (unsigned char)optarg[0]; break;
		case 'o': outfile = optarg; break;
		case 's': case 'M': case 'V': break;
		default: return uc_usage();
		}
	}
	for (argv = uc_args(argc - optind, argv + optind); *argv; argv++) {
		FILE *f = uc_fopen_read(*argv);
		if (!f) { rc = 2; continue; }
		while ((len = getdelim(&line, &lcap, eol, f)) > 0) {
			if (line[len - 1] == eol) line[len - 1] = 0;
			if (n == cap) lines = xrealloc(lines, (cap = cap ? cap * 2 : 1024) * sizeof(char *));
			lines[n++] = xstrdup(line);
		}
		uc_fclose(f);
	}
	free(line);
	if (check) {
		for (i = 1; i < n; i++)
			if (cmp(&lines[i - 1], &lines[i]) > (uniq ? -1 : 0)) {
				fprintf(stderr, "sort: disorder: %s\n", lines[i]);
				return 1;
			}
		return rc;
	}
	qsort(lines, n, sizeof(char *), uniq ? cmp : cmp_full);
	if (outfile && !freopen(outfile, "w", stdout))
		uc_pdie("%s", outfile);
	for (i = 0; i < n; i++) {
		if (uniq && i && !cmp(&lines[i - 1], &lines[i]))
			continue;
		fputs(lines[i], stdout);
		putchar(eol);
	}
	return rc;
}
