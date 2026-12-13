/* SPDX-License-Identifier: MIT */
/* mv - move or rename files */
#include "libuc.h"

//group:files
//summary:move or rename files
//applet:mv mv_main
//usage:[-fnuv] SOURCE... DEST
//usage:Rename SOURCE to DEST, or move SOURCEs into directory DEST.
//usage:Works across filesystems (copies, then removes the source).
//usage:  -f  do not prompt (default)
//usage:  -n  never overwrite existing files
//usage:  -u  move only when SOURCE is newer than DEST
//usage:  -v  print each file as it is moved
//example:mv old.txt new.txt
//example:mv *.log archive/
//example:mv -n src dst                    # never overwrite

static int move(const char *src, const char *dst, int noclob, int update, int verbose)
{
	struct stat ss, ds;
	if (lstat(src, &ss) < 0) {
		uc_pwarn("%s", src);
		return 1;
	}
	if (lstat(dst, &ds) == 0) {
		if (noclob)
			return 0;
		if (update && ds.st_mtime >= ss.st_mtime)
			return 0;
	}
	if (rename(src, dst) == 0) {
		if (verbose)
			printf("renamed '%s' -> '%s'\n", src, dst);
		return 0;
	}
	if (errno != EXDEV) {
		uc_pwarn("cannot move '%s' to '%s'", src, dst);
		return 1;
	}
	/* different filesystem: copy everything, then delete the source */
	if (S_ISDIR(ds.st_mode) && !S_ISDIR(ss.st_mode)) {
		uc_warn("cannot overwrite directory '%s'", dst);
		return 1;
	}
	if (uc_copy(src, dst, UC_CP_RECURSIVE | UC_CP_PRESERVE | UC_CP_FORCE))
		return 1;
	if (verbose)
		printf("copied '%s' -> '%s'\n", src, dst);
	return uc_remove_tree(src, 0);
}

int mv_main(int argc, char **argv)
{
	int c, noclob = 0, update = 0, verbose = 0, rc = 0, i, isdir;
	struct stat st;
	char *dest;

	while ((c = getopt(argc, argv, "fniuv")) != -1) {
		switch (c) {
		case 'n': noclob = 1; break;
		case 'u': update = 1; break;
		case 'v': verbose = 1; break;
		case 'f': case 'i': break;
		default: return uc_usage();
		}
	}
	argc -= optind;
	argv += optind;
	if (argc < 2)
		return uc_usage();
	dest = argv[argc - 1];
	isdir = stat(dest, &st) == 0 && S_ISDIR(st.st_mode);
	if (argc > 2 && !isdir)
		uc_die("target '%s' is not a directory", dest);
	for (i = 0; i < argc - 1; i++) {
		if (isdir) {
			char *src = xstrdup(argv[i]), *t;
			size_t l = strlen(src);
			while (l > 1 && src[l - 1] == '/')
				src[--l] = 0;
			t = uc_path_join(dest, uc_basename(src));
			rc |= move(argv[i], t, noclob, update, verbose);
			free(t);
			free(src);
		} else {
			rc |= move(argv[i], dest, noclob, update, verbose);
		}
	}
	return rc;
}
