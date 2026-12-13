/* SPDX-License-Identifier: MIT */
/* ln - make links */
#include "libuc.h"

//group:files
//summary:make hard or symbolic links
//applet:ln ln_main
//usage:[-sfnv] TARGET [LINK]   or   ln [-sfnv] TARGET... DIR
//usage:Create a link to TARGET named LINK (default: in current directory).
//usage:  -s  make symbolic links instead of hard links
//usage:  -f  remove existing destination files
//usage:  -n  treat a LINK that is a symlink to a directory as a file
//usage:  -v  print each link created
//example:ln -s /opt/app/bin/app /usr/local/bin/app
//example:ln -sf new-target existing-link
//example:ln file hardlink

int ln_main(int argc, char **argv)
{
	int c, sym = 0, force = 0, nodir = 0, verbose = 0, rc = 0, i, isdir;
	struct stat st;
	const char *dest;

	while ((c = getopt(argc, argv, "sfnv")) != -1) {
		switch (c) {
		case 's': sym = 1; break;
		case 'f': force = 1; break;
		case 'n': nodir = 1; break;
		case 'v': verbose = 1; break;
		default: return uc_usage();
		}
	}
	argc -= optind;
	argv += optind;
	if (argc < 1)
		return uc_usage();
	if (argc == 1) {
		dest = ".";
	} else {
		dest = argv[--argc];
	}
	isdir = (nodir ? lstat(dest, &st) : stat(dest, &st)) == 0 && S_ISDIR(st.st_mode);
	if (argc > 1 && !isdir)
		uc_die("target '%s' is not a directory", dest);
	for (i = 0; i < argc; i++) {
		char *l = isdir ? uc_path_join(dest, uc_basename(argv[i])) : xstrdup(dest);
		if (force)
			unlink(l);
		if ((sym ? symlink(argv[i], l) : link(argv[i], l)) < 0) {
			uc_pwarn("cannot create link '%s'", l);
			rc = 1;
		} else if (verbose) {
			printf("'%s' -> '%s'\n", l, argv[i]);
		}
		free(l);
	}
	return rc;
}
