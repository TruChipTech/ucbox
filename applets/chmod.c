/* SPDX-License-Identifier: MIT */
/* chmod - change file permissions */
#include "libuc.h"

//group:files
//summary:change file permissions
//applet:chmod chmod_main
//usage:[-Rvc] MODE FILE...
//usage:Change permissions of FILEs. MODE is octal (755) or symbolic
//usage:([ugoa]*[+-=][rwxXst]*, comma separated, e.g. u+x,go-w).
//usage:  -R  recurse into directories
//usage:  -v  report every file processed
//usage:  -c  report only files whose mode changed
//example:chmod 755 script.sh
//example:chmod u+x,go-w file
//example:chmod -R a+rX public/            # X: execute only for dirs/executables

static const char *modestr;
static int verbose, changes;

static int do_chmod(const char *p, const struct stat *st, int d, int post, void *ctx)
{
	mode_t m;
	if (S_ISLNK(st->st_mode))
		return 0;
	if (uc_parse_mode(modestr, st->st_mode, &m) < 0)
		uc_die("invalid mode '%s'", modestr);
	if (chmod(p, m) < 0) {
		uc_pwarn("cannot change mode of '%s'", p);
		return -1;
	}
	if (verbose || (changes && (st->st_mode & 07777) != m))
		printf("mode of '%s' %s to %04o\n", p,
		       (st->st_mode & 07777) != m ? "changed" : "retained", (unsigned)m);
	return 0;
}

int chmod_main(int argc, char **argv)
{
	int c, rec = 0, rc = 0;
	struct stat st;

	/* allow "chmod -w file" where -w is a mode, not an option */
	while (optind < argc && argv[optind][0] == '-' &&
	       strchr("Rvcf", argv[optind][1]) && argv[optind][1]) {
		if ((c = getopt(argc, argv, "Rvcf")) == -1) break;
		if (c == 'R') rec = 1;
		else if (c == 'v') verbose = 1;
		else if (c == 'c') changes = 1;
		else if (c != 'f') return uc_usage();
	}
	if (argc - optind < 2)
		return uc_usage();
	modestr = argv[optind++];
	for (; optind < argc; optind++) {
		if (rec) {
			rc |= uc_walk(argv[optind], 0, do_chmod, NULL);
		} else if (stat(argv[optind], &st) < 0) {
			uc_pwarn("%s", argv[optind]);
			rc = 1;
		} else {
			rc |= do_chmod(argv[optind], &st, 0, 0, NULL) < 0;
		}
	}
	return rc;
}
