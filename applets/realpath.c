/* SPDX-License-Identifier: MIT */
/* realpath - print resolved absolute path */
#include "libuc.h"

//group:files
//summary:print the resolved absolute path
//applet:realpath realpath_main
//usage:[-q] FILE...
//usage:Print the absolute path of each FILE with symlinks resolved.
//usage:  -q  quiet: no error messages
//example:realpath ../file.txt

int realpath_main(int argc, char **argv)
{
	char buf[PATH_MAX];
	int c, q = 0, rc = 0;
	while ((c = getopt(argc, argv, "q")) != -1) {
		if (c == 'q') q = 1;
		else return uc_usage();
	}
	if (optind >= argc)
		return uc_usage();
	for (; optind < argc; optind++) {
		if (realpath(argv[optind], buf)) puts(buf);
		else { if (!q) uc_pwarn("%s", argv[optind]); rc = 1; }
	}
	return rc;
}
