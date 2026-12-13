/* SPDX-License-Identifier: MIT */
/* uniq - report or omit repeated lines */
#include "libuc.h"

//group:text
//summary:collapse repeated lines
//applet:uniq uniq_main
//usage:[-cdui] [-f N] [-s N] [INPUT [OUTPUT]]
//usage:Collapse adjacent identical lines.
//usage:  -c    prefix lines with their repeat count
//usage:  -d    print only duplicated lines
//usage:  -u    print only unique lines
//usage:  -i    ignore case
//usage:  -f N  skip the first N fields when comparing
//usage:  -s N  skip the first N characters when comparing
//example:sort access.log | uniq -c | sort -rn | head
//example:uniq -d list.txt

static int skipf, skipc, icase;

static const char *key(const char *s)
{
	int i;
	for (i = 0; i < skipf; i++) {
		while (*s == ' ' || *s == '\t') s++;
		while (*s && *s != ' ' && *s != '\t' && *s != '\n') s++;
	}
	for (i = 0; i < skipc && *s && *s != '\n'; i++) s++;
	return s;
}

int uniq_main(int argc, char **argv)
{
	int c, cnt = 0, dup = 0, uni = 0;
	char *prev = NULL, *line = NULL;
	size_t pcap = 0, cap = 0;
	unsigned long count = 0;
	FILE *in = stdin;
	ssize_t n;

	while ((c = getopt(argc, argv, "cduif:s:")) != -1) {
		switch (c) {
		case 'c': cnt = 1; break;
		case 'd': dup = 1; break;
		case 'u': uni = 1; break;
		case 'i': icase = 1; break;
		case 'f': skipf = (int)uc_atoll(optarg); break;
		case 's': skipc = (int)uc_atoll(optarg); break;
		default: return uc_usage();
		}
	}
	if (optind < argc && !(in = uc_fopen_read(argv[optind])))
		return 1;
	if (optind + 1 < argc && !freopen(argv[optind + 1], "w", stdout))
		uc_pdie("%s", argv[optind + 1]);

	for (;;) {
		n = getline(&line, &cap, in);
		if (n > 0 && line[n - 1] != '\n') {
			if ((size_t)n + 2 > cap) line = xrealloc(line, cap = n + 2);
			line[n++] = '\n';
			line[n] = 0;
		}
		if (prev && n > 0 && !(icase ? strcasecmp(key(prev), key(line)) : strcmp(key(prev), key(line)))) {
			count++;
			continue;
		}
		if (prev && ((!dup && !uni) || (dup && count > 1) || (uni && count == 1))) {
			if (cnt) printf("%7lu %s", count, prev);
			else fputs(prev, stdout);
		}
		if (n <= 0)
			break;
		{ char *t = prev; size_t tc = pcap; prev = line; pcap = cap; line = t; cap = tc; }
		count = 1;
	}
	free(prev);
	free(line);
	uc_fclose(in);
	return 0;
}
