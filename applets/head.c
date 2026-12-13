/* SPDX-License-Identifier: MIT */
/* head - output the first part of files */
#include "libuc.h"

//group:text
//summary:print the first lines of files
//applet:head head_main
//usage:[-n LINES | -c BYTES | -LINES] [-qv] [FILE]...
//usage:Print the first 10 lines of each FILE (or stdin).
//usage:  -n N   print the first N lines (-N works too)
//usage:  -c N   print the first N bytes (K/M/G suffixes allowed)
//usage:  -q     never print file name headers
//usage:  -v     always print file name headers
//example:head -n 5 file
//example:head -c 1K binary.dat | hexdump
//example:head -3 *.txt

int head_main(int argc, char **argv)
{
	unsigned long long n = 10;
	int c, bytes = 0, quiet = 0, verbose = 0, rc = 0, i, nf;
	char **files;

	if (argc > 1 && argv[1][0] == '-' && argv[1][1] >= '0' && argv[1][1] <= '9') {
		n = uc_atosize(argv[1] + 1);
		argv[1] = argv[0];      /* drop the -N argument */
		argv++;
		argc--;
	}
	while ((c = getopt(argc, argv, "n:c:qv")) != -1) {
		switch (c) {
		case 'n': n = uc_atosize(optarg); bytes = 0; break;
		case 'c': n = uc_atosize(optarg); bytes = 1; break;
		case 'q': quiet = 1; break;
		case 'v': verbose = 1; break;
		default: return uc_usage();
		}
	}
	nf = argc - optind;
	files = uc_args(nf, argv + optind);
	for (i = 0; files[i]; i++) {
		FILE *f = uc_fopen_read(files[i]);
		unsigned long long k = 0;
		int ch;
		if (!f) { rc = 1; continue; }
		if (verbose || (nf > 1 && quiet != 1))
			printf("%s==> %s <==\n", i ? "\n" : "", strcmp(files[i], "-") ? files[i] : "standard input");
		while (k < n && (ch = getc_unlocked(f)) != EOF) {
			putchar_unlocked(ch);
			if (bytes || ch == '\n')
				k++;
		}
		uc_fclose(f);
	}
	return rc;
}
