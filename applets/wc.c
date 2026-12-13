/* SPDX-License-Identifier: MIT */
/* wc - count lines, words, bytes */
#include "libuc.h"
#include <ctype.h>

//group:text
//summary:count lines, words, bytes
//applet:wc wc_main
//usage:[-lwcmL] [FILE]...
//usage:Count lines, words and bytes in FILEs (or stdin).
//usage:  -l  lines     -w  words      -c  bytes
//usage:  -m  characters (UTF-8 aware)  -L  length of longest line
//example:wc -l *.c
//example:cat file | wc -w

static int o_l, o_w, o_c, o_m, o_L;

static void out(unsigned long long *v, const char *name)
{
	int first = 1;
	unsigned long long *p = v;
	int sel[5] = { o_l, o_w, o_m, o_c, o_L }, i;
	for (i = 0; i < 5; i++, p++)
		if (sel[i]) {
			printf(first ? "%7llu" : " %7llu", *p);
			first = 0;
		}
	if (name)
		printf(" %s", name);
	putchar('\n');
}

int wc_main(int argc, char **argv)
{
	int c, rc = 0, i, nf;
	unsigned long long tot[5] = { 0 };
	char **files;
	unsigned char buf[16384];

	while ((c = getopt(argc, argv, "lwcmL")) != -1) {
		switch (c) {
		case 'l': o_l = 1; break;
		case 'w': o_w = 1; break;
		case 'c': o_c = 1; break;
		case 'm': o_m = 1; break;
		case 'L': o_L = 1; break;
		default: return uc_usage();
		}
	}
	if (!(o_l | o_w | o_c | o_m | o_L))
		o_l = o_w = o_c = 1;
	nf = argc - optind;
	files = uc_args(nf, argv + optind);
	for (i = 0; files[i]; i++) {
		unsigned long long v[5] = { 0 }, linelen = 0;
		int fd = uc_open_read(files[i]), inword = 0, k;
		ssize_t n;
		if (fd < 0) { rc = 1; continue; }
		while ((n = read(fd, buf, sizeof(buf))) > 0) {
			ssize_t j;
			v[3] += n;
			for (j = 0; j < n; j++) {
				unsigned char ch = buf[j];
				if ((ch & 0xc0) != 0x80) { v[2]++; linelen++; }
				if (ch == '\n') {
					v[0]++;
					linelen--;
					if (linelen > v[4]) v[4] = linelen;
					linelen = 0;
				}
				if (isspace(ch)) inword = 0;
				else if (!inword) { inword = 1; v[1]++; }
			}
		}
		if (linelen > v[4]) v[4] = linelen;
		if (n < 0) { uc_pwarn("%s", files[i]); rc = 1; }
		if (fd) close(fd);
		for (k = 0; k < 4; k++) tot[k] += v[k];
		if (v[4] > tot[4]) tot[4] = v[4];
		out(v, nf ? files[i] : NULL);
	}
	if (nf > 1)
		out(tot, "total");
	return rc;
}
