/* SPDX-License-Identifier: MIT */
/* printenv - print environment variables */
#include "libuc.h"

//group:system
//summary:print environment variables
//applet:printenv printenv_main
//usage:[-0] [NAME]...
//usage:Print all environment variables, or the values of NAMEs.
//usage:  -0  end each entry with NUL instead of newline
//example:printenv HOME
//example:printenv

extern char **environ;

int printenv_main(int argc, char **argv)
{
	int c, rc = 0, end = '\n';
	char **e;

	while ((c = getopt(argc, argv, "0")) != -1) {
		if (c == '0') end = 0;
		else return uc_usage();
	}
	if (optind == argc) {
		for (e = environ; *e; e++)
			printf("%s%c", *e, end);
		return 0;
	}
	for (; optind < argc; optind++) {
		const char *v = getenv(argv[optind]);
		if (v) printf("%s%c", v, end);
		else rc = 1;
	}
	return rc;
}
