/* SPDX-License-Identifier: MIT */
/* cat - concatenate files */
#include "libuc.h"

//group:files
//summary:concatenate files
//applet:cat cat_main
//usage:[-nbsEA] [FILE]...
//usage:Concatenate FILEs (or stdin, also for "-") to standard output.
//usage:  -n  number all output lines
//usage:  -b  number non-empty lines
//usage:  -s  squeeze repeated empty lines into one
//usage:  -E  show '$' at the end of each line
//usage:  -A  show non-printing characters (^X, M-X) and line ends
//example:cat a.txt b.txt > both.txt
//example:cat -n main.c                    # numbered lines
//example:cat -A file                      # reveal tabs, CRs, control chars

static void showchar(int c)
{
	if (c >= 128) { fputs("M-", stdout); c -= 128; }
	if (c < 32 && c != '\t') printf("^%c", c + 64);
	else if (c == 127) fputs("^?", stdout);
	else putchar(c);
}

int cat_main(int argc, char **argv)
{
	int c, num = 0, nonblank = 0, squeeze = 0, ends = 0, show = 0, rc = 0;
	int prev_blank = 0;
	unsigned long line_no = 0;
	char *line = NULL;
	size_t cap = 0;

	while ((c = getopt(argc, argv, "nbsEAuv")) != -1) {
		switch (c) {
		case 'n': num = 1; break;
		case 'b': nonblank = num = 1; break;
		case 's': squeeze = 1; break;
		case 'E': ends = 1; break;
		case 'A': case 'v': show = ends = 1; break;
		case 'u': break;
		default: return uc_usage();
		}
	}
	for (argv = uc_args(argc - optind, argv + optind); *argv; argv++) {
		if (!(num | squeeze | ends | show)) {
			int fd = uc_open_read(*argv);
			if (fd < 0) { rc = 1; continue; }
			fflush(stdout);
			if (uc_copyfd(fd, 1) < 0) { uc_pwarn("%s", *argv); rc = 1; }
			if (fd) close(fd);
		} else {
			FILE *f = uc_fopen_read(*argv);
			ssize_t n;
			if (!f) { rc = 1; continue; }
			while ((n = getline(&line, &cap, f)) > 0) {
				int blank = line[0] == '\n';
				ssize_t i;
				if (squeeze && blank && prev_blank)
					continue;
				prev_blank = blank;
				if (num && !(nonblank && blank))
					printf("%6lu\t", ++line_no);
				for (i = 0; i < n; i++) {
					if (line[i] == '\n') {
						if (ends) putchar('$');
						putchar('\n');
					} else if (show) {
						showchar((unsigned char)line[i]);
					} else {
						putchar(line[i]);
					}
				}
			}
			uc_fclose(f);
		}
	}
	free(line);
	return rc;
}
