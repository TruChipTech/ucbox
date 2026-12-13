/* SPDX-License-Identifier: MIT */
/* rmdir - remove empty directories */
#include "libuc.h"

//group:files
//summary:remove empty directories
//applet:rmdir rmdir_main
//usage:[-pv] DIR...
//usage:Remove empty directories.
//usage:  -p  also remove each now-empty parent (a/b/c -> a/b, a)
//usage:  -v  print each directory removed
//example:rmdir empty_dir
//example:rmdir -p a/b/c

int rmdir_main(int argc, char **argv)
{
	int c, parents = 0, verbose = 0, rc = 0;

	while ((c = getopt(argc, argv, "pv")) != -1) {
		if (c == 'p') parents = 1;
		else if (c == 'v') verbose = 1;
		else return uc_usage();
	}
	if (optind >= argc)
		return uc_usage();
	for (; optind < argc; optind++) {
		char *p = xstrdup(argv[optind]);
		for (;;) {
			char *s;
			size_t l = strlen(p);
			while (l > 1 && p[l - 1] == '/')
				p[--l] = 0;
			if (rmdir(p) < 0) {
				uc_pwarn("cannot remove '%s'", p);
				rc = 1;
				break;
			}
			if (verbose)
				printf("removed directory '%s'\n", p);
			if (!parents || !(s = strrchr(p, '/')) || s == p)
				break;
			*s = 0;
		}
		free(p);
	}
	return rc;
}
