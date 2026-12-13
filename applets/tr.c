/* SPDX-License-Identifier: MIT */
/* tr - translate or delete characters */
#include "libuc.h"
#include <ctype.h>

//group:text
//summary:translate or delete characters
//applet:tr tr_main
//usage:[-cds] SET1 [SET2]
//usage:Translate, squeeze and/or delete characters from stdin to stdout.
//usage:SETs support ranges (a-z), escapes (\n \t \\ \NNN) and classes:
//usage:[:alpha:] [:digit:] [:alnum:] [:upper:] [:lower:] [:space:]
//usage:[:punct:] [:xdigit:] [:blank:] [:cntrl:] [:print:] [:graph:]
//usage:  -c  complement SET1
//usage:  -d  delete characters in SET1
//usage:  -s  squeeze repeats of characters in the last SET into one
//usage:  tr a-z A-Z      tr -d '\r'      tr -s ' '
//example:tr a-z A-Z < in > out
//example:tr -d '\r' < dos.txt > unix.txt
//example:tr -s ' ' < file
//example:tr -cd '[:alnum:]\n' < file

static int expand(const char *s, unsigned char *out)
{
	int n = 0;
	static const struct { const char *name; int (*fn)(int); } cls[] = {
		{"alpha", isalpha}, {"digit", isdigit}, {"alnum", isalnum},
		{"upper", isupper}, {"lower", islower}, {"space", isspace},
		{"punct", ispunct}, {"xdigit", isxdigit}, {"blank", isblank},
		{"cntrl", iscntrl}, {"print", isprint}, {"graph", isgraph},
	};
	while (*s && n < 4096) {
		int c;
		if (s[0] == '[' && s[1] == ':') {
			size_t i;
			const char *e = strstr(s, ":]");
			int found = 0;
			for (i = 0; e && i < ARRAY_SIZE(cls); i++)
				if ((size_t)(e - s - 2) == strlen(cls[i].name) &&
				    !strncmp(s + 2, cls[i].name, e - s - 2)) {
					for (c = 0; c < 256 && n < 4096; c++)
						if (cls[i].fn(c)) out[n++] = c;
					found = 1;
				}
			if (found) { s = e + 2; continue; }
		}
		if (*s == '\\' && s[1]) {
			s++;
			c = uc_unescape(&s, 0);
			if (c < 0) c = s[-1];
		} else {
			c = (unsigned char)*s++;
		}
		if (*s == '-' && s[1]) {
			int hi;
			s++;
			if (*s == '\\' && s[1]) { s++; hi = uc_unescape(&s, 0); if (hi < 0) hi = s[-1]; }
			else hi = (unsigned char)*s++;
			if (hi < c) uc_die("range out of order");
			for (; c <= hi && n < 4096; c++) out[n++] = c;
			continue;
		}
		out[n++] = c;
	}
	return n;
}

int tr_main(int argc, char **argv)
{
	int c, comp = 0, del = 0, sq = 0, n1, n2 = 0, i, last = -1;
	static unsigned char s1[4096], s2[4096];
	int map[256];
	char inset[256] = { 0 }, sqset[256] = { 0 };
	unsigned char buf[8192];
	ssize_t n;

	while ((c = getopt(argc, argv, "cdsC")) != -1) {
		switch (c) {
		case 'c': case 'C': comp = 1; break;
		case 'd': del = 1; break;
		case 's': sq = 1; break;
		default: return uc_usage();
		}
	}
	argc -= optind;
	argv += optind;
	if (argc < 1 || argc > 2 || (!del && !sq && argc != 2))
		return uc_usage();
	n1 = expand(argv[0], s1);
	if (argc > 1)
		n2 = expand(argv[1], s2);
	for (i = 0; i < n1; i++)
		inset[s1[i]] = 1;
	if (comp) {
		for (i = 0, n1 = 0; i < 256; i++)
			if (!inset[i]) s1[n1++] = i;
		memset(inset, 0, sizeof(inset));
		for (i = 0; i < n1; i++) inset[s1[i]] = 1;
	}
	for (i = 0; i < 256; i++)
		map[i] = i;
	if (!del && n2) {
		for (i = 0; i < n1; i++)
			map[s1[i]] = s2[i < n2 ? i : n2 - 1];
	}
	if (sq) {
		const unsigned char *s = (argc > 1) ? s2 : s1;
		int ns = (argc > 1) ? n2 : n1;
		for (i = 0; i < ns; i++) sqset[s[i]] = 1;
	}
	while ((n = read(0, buf, sizeof(buf))) > 0) {
		unsigned char ob[8192];
		ssize_t j, o = 0;
		for (j = 0; j < n; j++) {
			int ch = buf[j];
			if (del && inset[ch]) continue;
			ch = map[ch];
			if (sq && sqset[ch] && ch == last) continue;
			last = ch;
			ob[o++] = ch;
		}
		uc_write_all(1, ob, o);
	}
	return 0;
}
