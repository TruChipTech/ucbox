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
	char *line = NULL;
	size_t cap = 0;
	ssize_t n;
	int rc = 0;

	for (argv = uc_args(argc - 1, argv + 1); *argv; argv++) {
		FILE *f = uc_fopen_read(*argv);
		if (!f) { rc = 1; continue; }
		while ((n = getline(&line, &cap, f)) > 0) {
			int nl = line[n - 1] == '\n';
			ssize_t i;
			for (i = n - nl - 1; i >= 0; i--)
				putchar(line[i]);
			if (nl) putchar('\n');
		}
		uc_fclose(f);
	}
	free(line);
	return rc;
}
