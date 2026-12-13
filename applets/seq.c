/* SPDX-License-Identifier: MIT */
/* seq - print a sequence of numbers */
#include "libuc.h"

//group:text
//summary:print a sequence of numbers
//applet:seq seq_main
//usage:[-w] [-s SEP] [-f FMT] [FIRST [INCREMENT]] LAST
//usage:Print numbers from FIRST (default 1) to LAST, step INCREMENT.
//usage:  -s SEP  separator (default newline)
//usage:  -w      pad with leading zeros to equal width
//usage:  -f FMT  printf-style floating point format, e.g. %.2f
//example:seq 5
//example:seq 0 5 100
//example:seq -w 1 10
//example:seq -s, 1 5

int seq_main(int argc, char **argv)
{
	const char *sep = "\n", *fmt = NULL;
	int c, width = 0, prec = 0, i, w = 0;
	double first = 1, inc = 1, last, x;
	char *dot;
	unsigned long long k;

	/* allow negative numbers as arguments */
	while (optind < argc && argv[optind][0] == '-' &&
	       !(argv[optind][1] >= '0' && argv[optind][1] <= '9') && argv[optind][1] != '.') {
		if ((c = getopt(argc, argv, "ws:f:")) == -1) break;
		if (c == 'w') width = 1;
		else if (c == 's') sep = optarg;
		else if (c == 'f') fmt = optarg;
		else return uc_usage();
	}
	argc -= optind;
	argv += optind;
	if (argc < 1 || argc > 3)
		return uc_usage();
	for (i = 0; i < argc; i++) {
		char *e;
		strtod(argv[i], &e);
		if (*e || e == argv[i])
			uc_die("invalid number '%s'", argv[i]);
		if ((dot = strchr(argv[i], '.')) && (int)strlen(dot + 1) > prec)
			prec = strlen(dot + 1);
	}
	last = strtod(argv[argc - 1], NULL);
	if (argc > 1) first = strtod(argv[0], NULL);
	if (argc > 2) inc = strtod(argv[1], NULL);
	if (inc == 0)
		uc_die("increment must not be zero");
	if (width) {
		char b[64];
		int a = snprintf(b, sizeof(b), "%.*f", prec, first);
		int l = snprintf(b, sizeof(b), "%.*f", prec, last);
		w = a > l ? a : l;
	}
	for (k = 0;; k++) {
		x = first + k * inc;
		if ((inc > 0 && x > last + 1e-10) || (inc < 0 && x < last - 1e-10))
			break;
		if (k)
			fputs(sep, stdout);
		if (fmt)
			printf(fmt, x);
		else
			printf("%0*.*f", w, prec, x);
	}
	if (k)
		putchar('\n');
	return 0;
}
