/* SPDX-License-Identifier: MIT */
/* mkdir - make directories */
#include "libuc.h"

//group:files
//summary:make directories
//applet:mkdir mkdir_main
//usage:[-pv] [-m MODE] DIR...
//usage:Create directories.
//usage:  -p       create parents as needed, no error if existing
//usage:  -m MODE  set permissions (octal or symbolic like u=rwx,go=rx)
//usage:  -v       print each directory created
//example:mkdir -p a/b/c
//example:mkdir -m 700 private

int mkdir_main(int argc, char **argv)
{
	int c, parents = 0, verbose = 0, rc = 0;
	mode_t mode = 0777;
	const char *ms = NULL;

	while ((c = getopt(argc, argv, "pvm:")) != -1) {
		switch (c) {
		case 'p': parents = 1; break;
		case 'v': verbose = 1; break;
		case 'm': ms = optarg; break;
		default: return uc_usage();
		}
	}
	if (ms && uc_parse_mode(ms, S_IFDIR | 0777, &mode) < 0)
		uc_die("invalid mode '%s'", ms);
	if (optind >= argc)
		return uc_usage();
	for (; optind < argc; optind++) {
		const char *d = argv[optind];
		int r = parents ? uc_mkdir_p(d, mode) : mkdir(d, mode);
		if (r < 0) {
			uc_pwarn("cannot create directory '%s'", d);
			rc = 1;
			continue;
		}
		if (ms)
			chmod(d, mode);
		if (verbose)
			printf("created directory '%s'\n", d);
	}
	return rc;
}
