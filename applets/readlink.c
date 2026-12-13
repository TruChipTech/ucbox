/* SPDX-License-Identifier: MIT */
/* readlink - print symbolic link target */
#include "libuc.h"

//group:files
//summary:print a symbolic link target
//applet:readlink readlink_main
//usage:[-fn] FILE...
//usage:Print the target of symbolic links.
//usage:  -f  canonicalize: follow every symlink, print absolute path
//usage:  -n  no trailing newline
//example:readlink /usr/bin/sh
//example:readlink -f ../some/path

int readlink_main(int argc, char **argv)
{
	char buf[PATH_MAX];
	int c, f = 0, n = 0, rc = 0;
	while ((c = getopt(argc, argv, "fnv")) != -1) {
		if (c == 'f') f = 1;
		else if (c == 'n') n = 1;
		else if (c != 'v') return uc_usage();
	}
	if (optind >= argc)
		return uc_usage();
	for (; optind < argc; optind++) {
		if (f) {
			if (!realpath(argv[optind], buf)) { rc = 1; continue; }
		} else {
			ssize_t l = readlink(argv[optind], buf, sizeof(buf) - 1);
			if (l < 0) { rc = 1; continue; }
			buf[l] = 0;
		}
		fputs(buf, stdout);
		if (!n) putchar('\n');
	}
	return rc;
}
