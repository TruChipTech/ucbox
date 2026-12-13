/* SPDX-License-Identifier: MIT */
/* rm - remove files or directories */
#include "libuc.h"

//group:files
//summary:remove files and directories
//applet:rm rm_main
//usage:[-rRfdv] FILE...
//usage:Remove FILEs. Refuses to remove '/', '.' and '..'.
//usage:  -r,-R  remove directories and their contents recursively
//usage:  -f     ignore missing files, never fail on them
//usage:  -d     remove empty directories
//usage:  -v     print each removed file
//example:rm file.txt
//example:rm -rf build/
//example:rm -v *.tmp

int rm_main(int argc, char **argv)
{
	int c, rec = 0, force = 0, dir = 0, verbose = 0, rc = 0;
	struct stat st;

	while ((c = getopt(argc, argv, "rRfdvi")) != -1) {
		switch (c) {
		case 'r': case 'R': rec = 1; break;
		case 'f': force = 1; break;
		case 'd': dir = 1; break;
		case 'v': verbose = 1; break;
		case 'i': break;
		default: return uc_usage();
		}
	}
	if (optind >= argc)
		return force ? 0 : uc_usage();
	for (; optind < argc; optind++) {
		const char *p = argv[optind], *b = uc_basename(p);
		char rp[PATH_MAX];
		if (!strcmp(b, ".") || !strcmp(b, "..") ||
		    (realpath(p, rp) && !strcmp(rp, "/"))) {
			uc_warn("refusing to remove '%s'", p);
			rc = 1;
			continue;
		}
		if (lstat(p, &st) < 0) {
			if (!force || errno != ENOENT) {
				uc_pwarn("cannot remove '%s'", p);
				rc = 1;
			}
			continue;
		}
		if (S_ISDIR(st.st_mode)) {
			if (rec) {
				rc |= uc_remove_tree(p, verbose);
				continue;
			}
			if (!dir) {
				uc_warn("cannot remove '%s': is a directory", p);
				rc = 1;
				continue;
			}
			if (rmdir(p) < 0) {
				uc_pwarn("cannot remove '%s'", p);
				rc = 1;
				continue;
			}
		} else if (unlink(p) < 0) {
			uc_pwarn("cannot remove '%s'", p);
			rc = 1;
			continue;
		}
		if (verbose)
			printf("removed '%s'\n", p);
	}
	return rc;
}
