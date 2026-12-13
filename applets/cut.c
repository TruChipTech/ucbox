/* SPDX-License-Identifier: MIT */
/* cut - select parts of lines */
#include "libuc.h"

//group:text
//summary:select fields or columns of lines
//applet:cut cut_main
//usage:-b LIST | -c LIST | -f LIST [-d DELIM] [-s] [FILE]...
//usage:Print selected parts of each line.
//usage:LIST is comma separated: N, N-M, N- or -M (1-based).
//usage:  -b LIST  select bytes           -c LIST  select characters
//usage:  -f LIST  select fields          -d DELIM field delimiter (TAB)
//usage:  -s       with -f, skip lines without delimiters
//usage:  -D STR   output delimiter for -f (default: DELIM)
//example:cut -d: -f1,7 /etc/passwd       # user and shell
//example:cut -c1-10 file                  # first 10 characters
//example:echo a,b,c | cut -d, -f2-         # b,c

struct range { unsigned long lo, hi; };
static struct range *ranges;
static int nranges;

static void parse_list(const char *s)
{
	while (*s) {
		char *e;
		struct range r = { 1, (unsigned long)-1 };
		if (*s != '-') {
			r.lo = strtoul(s, &e, 10);
			if (e == s || !r.lo) uc_die("invalid list");
			s = e;
			r.hi = r.lo;
		}
		if (*s == '-') {
			s++;
			if (*s >= '0' && *s <= '9') {
				r.hi = strtoul(s, &e, 10);
				s = e;
			} else {
				r.hi = (unsigned long)-1;
			}
		}
		if (*s == ',') s++;
		else if (*s) uc_die("invalid list");
		ranges = xrealloc(ranges, sizeof(*ranges) * (nranges + 1));
		ranges[nranges++] = r;
	}
}

static int sel(unsigned long n)
{
	int i;
	for (i = 0; i < nranges; i++)
		if (n >= ranges[i].lo && n <= ranges[i].hi)
			return 1;
	return 0;
}

int cut_main(int argc, char **argv)
{
	int c, mode = 0, suppress = 0, rc = 0;
	char delim = '\t';
	const char *odelim = NULL;
	char *line = NULL;
	size_t cap = 0;
	ssize_t n;

	while ((c = getopt(argc, argv, "b:c:f:d:sD:n")) != -1) {
		switch (c) {
		case 'b': case 'c': case 'f': mode = c; parse_list(optarg); break;
		case 'd': delim = optarg[0]; break;
		case 's': suppress = 1; break;
		case 'D': odelim = optarg; break;
		case 'n': break;
		default: return uc_usage();
		}
	}
	if (!mode)
		return uc_usage();
	for (argv = uc_args(argc - optind, argv + optind); *argv; argv++) {
		FILE *f = uc_fopen_read(*argv);
		if (!f) { rc = 1; continue; }
		while ((n = getline(&line, &cap, f)) > 0) {
			if (line[n - 1] == '\n') line[--n] = 0;
			if (mode == 'f') {
				unsigned long fld = 1;
				char *p = line, *e;
				int first = 1;
				if (!strchr(line, delim)) {
					if (!suppress) puts(line);
					continue;
				}
				for (;;) {
					e = strchr(p, delim);
					if (sel(fld)) {
						if (!first) {
							if (odelim) fputs(odelim, stdout);
							else putchar(delim);
						}
						fwrite(p, 1, e ? (size_t)(e - p) : strlen(p), stdout);
						first = 0;
					}
					if (!e) break;
					p = e + 1;
					fld++;
				}
				putchar('\n');
			} else {
				unsigned long pos = 0;
				ssize_t i;
				for (i = 0; i < n; i++) {
					unsigned char ch = line[i];
					if (mode == 'b' || (ch & 0xc0) != 0x80) pos++;
					if (sel(pos)) putchar(ch);
				}
				putchar('\n');
			}
		}
		uc_fclose(f);
	}
	free(line);
	return rc;
}
