/* SPDX-License-Identifier: MIT */
/* cp - copy files and directories */
#include "libuc.h"

//group:files
//summary:copy files and directories
//applet:cp cp_main
//usage:[-rRapfnuvL] SOURCE... DEST
//usage:Copy SOURCE to DEST, or multiple SOURCEs into directory DEST.
//usage:Regular files are copied with zero-copy sendfile() when possible.
//usage:  -r,-R  copy directories recursively (symlinks copied as links)
//usage:  -a     archive: same as -rp
//usage:  -p     preserve mode, ownership and timestamps
//usage:  -f     remove an unwritable destination and retry
//usage:  -n     never overwrite existing files
//usage:  -u     copy only when SOURCE is newer than DEST
//usage:  -v     print each file as it is copied
//usage:  -L     always follow symlinks in SOURCE
//example:cp file.txt backup.txt
//example:cp -a /etc /mnt/backup/         # recursive, preserve everything
//example:cp -ru src/ dst/                 # copy only newer files
//example:cp -v *.conf /etc/app/

int cp_main(int argc, char **argv)
{
	int c, flags = 0, rc = 0, i, isdir;
	struct stat st;
	char *dest;

	while ((c = getopt(argc, argv, "rRapfnuvLdP")) != -1) {
		switch (c) {
		case 'r': case 'R': flags |= UC_CP_RECURSIVE; break;
		case 'a': flags |= UC_CP_RECURSIVE | UC_CP_PRESERVE; break;
		case 'p': flags |= UC_CP_PRESERVE; break;
		case 'f': flags |= UC_CP_FORCE; break;
		case 'n': flags |= UC_CP_NOCLOBBER; break;
		case 'u': flags |= UC_CP_UPDATE; break;
		case 'v': flags |= UC_CP_VERBOSE; break;
		case 'L': flags |= UC_CP_DEREF; break;
		case 'd': case 'P': break;
		default: return uc_usage();
		}
	}
	argc -= optind;
	argv += optind;
	if (argc < 2)
		return uc_usage();
	/* without -r, command-line symlinks are followed */
	if (!(flags & UC_CP_RECURSIVE))
		flags |= UC_CP_DEREF;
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
			rc |= uc_copy(argv[i], t, flags);
			free(t);
			free(src);
		} else {
			rc |= uc_copy(argv[i], dest, flags);
		}
	}
	return rc;
}
