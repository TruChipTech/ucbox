/* SPDX-License-Identifier: MIT */
/* pwd - print working directory */
#include "libuc.h"

//group:system
//summary:print working directory
//applet:pwd pwd_main
//usage:[-LP]
//usage:Print the current working directory.
//usage:  -L  logical path from $PWD (default, if valid)
//usage:  -P  physical path with all symlinks resolved
//example:pwd
//example:pwd -P

int pwd_main(int argc, char **argv)
{
	char buf[PATH_MAX];
	int c, phys = 0;
	const char *p;
	struct stat a, b;

	while ((c = getopt(argc, argv, "LP")) != -1) {
		if (c == 'P') phys = 1;
		else if (c == 'L') phys = 0;
		else return uc_usage();
	}
	p = getenv("PWD");
	if (!phys && p && *p == '/' && stat(p, &a) == 0 && stat(".", &b) == 0 &&
	    a.st_ino == b.st_ino && a.st_dev == b.st_dev) {
		puts(p);
		return 0;
	}
	if (!getcwd(buf, sizeof(buf)))
		uc_pdie("getcwd");
	puts(buf);
	return 0;
}
