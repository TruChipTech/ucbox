/* SPDX-License-Identifier: MIT */
/* env - run a program in a modified environment */
#include "libuc.h"

//group:system
//summary:run a command in a modified environment
//applet:env env_main
//usage:[-i] [-u NAME]... [-0] [NAME=VALUE]... [COMMAND [ARG]...]
//usage:Set environment variables and run COMMAND, or print the environment.
//usage:  -i       start with an empty environment
//usage:  -u NAME  remove NAME from the environment
//usage:  -0       end output lines with NUL
//example:env                              # print environment
//example:env -i PATH=/bin sh               # clean environment
//example:env LANG=C sort file

extern char **environ;

int env_main(int argc, char **argv)
{
	int c, end = '\n';
	char **e;

	while ((c = getopt(argc, argv, "+iu:0")) != -1) {
		switch (c) {
		case 'i': clearenv(); break;
		case 'u': unsetenv(optarg); break;
		case '0': end = 0; break;
		default: return uc_usage();
		}
	}
	if (optind < argc && !strcmp(argv[optind], "-")) {
		clearenv();
		optind++;
	}
	for (; optind < argc && strchr(argv[optind], '='); optind++)
		putenv(argv[optind]);
	if (optind < argc) {
		fflush(stdout);
		uc_exec(argv + optind);
	}
	for (e = environ; e && *e; e++)
		printf("%s%c", *e, end);
	return 0;
}
