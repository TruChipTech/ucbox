/* SPDX-License-Identifier: MIT */
/* chown, chgrp - change file owner and group */
#include "libuc.h"
#include <pwd.h>
#include <grp.h>

//group:files
//summary:change file owner and group
//applet:chown chown_main
//usage:[-Rhv] OWNER[:GROUP] FILE...
//usage:Change owner (and group) of FILEs. Names or numeric ids accepted.
//usage:  -R  recurse into directories
//usage:  -h  change symlinks themselves, not their targets
//usage:  -v  report every file processed
//applet:chgrp chgrp_main
//usage:[-Rhv] GROUP FILE...
//usage:Change the group of FILEs.
//usage:  -R  recurse into directories
//usage:  -h  change symlinks themselves, not their targets
//usage:  -v  report every file processed
//example:chown root:root /etc/app.conf
//example:chown -R www:www /srv/www
//example:chgrp staff notes.txt

static uid_t uid = (uid_t)-1;
static gid_t gid = (gid_t)-1;
static int nofollow, verbose;

static uid_t get_uid(const char *s)
{
	struct passwd *pw = getpwnam(s);
	char *e;
	unsigned long v;
	if (pw) return pw->pw_uid;
	v = strtoul(s, &e, 10);
	if (*e || !*s) uc_die("invalid user '%s'", s);
	return v;
}

static gid_t get_gid(const char *s)
{
	struct group *gr = getgrnam(s);
	char *e;
	unsigned long v;
	if (gr) return gr->gr_gid;
	v = strtoul(s, &e, 10);
	if (*e || !*s) uc_die("invalid group '%s'", s);
	return v;
}

static int do_chown(const char *p, const struct stat *st, int d, int post, void *ctx)
{
	int r = (nofollow || (S_ISLNK(st->st_mode) && d > 0))
		? lchown(p, uid, gid) : chown(p, uid, gid);
	if (r < 0) {
		uc_pwarn("cannot change ownership of '%s'", p);
		return -1;
	}
	if (verbose)
		printf("ownership of '%s' changed\n", p);
	return 0;
}

static int run(int argc, char **argv, int grp)
{
	int c, rec = 0, rc = 0;
	char *spec, *colon;

	while ((c = getopt(argc, argv, "RhvfH")) != -1) {
		if (c == 'R') rec = 1;
		else if (c == 'h') nofollow = 1;
		else if (c == 'v') verbose = 1;
		else if (c != 'f' && c != 'H') return uc_usage();
	}
	if (argc - optind < 2)
		return uc_usage();
	spec = argv[optind++];
	if (grp) {
		gid = get_gid(spec);
	} else {
		colon = strchr(spec, ':');
		if (!colon) colon = strchr(spec, '.');
		if (colon) {
			*colon++ = 0;
			if (*colon) gid = get_gid(colon);
		}
		if (*spec) uid = get_uid(spec);
	}
	for (; optind < argc; optind++) {
		struct stat st;
		if (rec) {
			rc |= uc_walk(argv[optind], 0, do_chown, NULL);
		} else if (lstat(argv[optind], &st) < 0) {
			uc_pwarn("%s", argv[optind]);
			rc = 1;
		} else {
			rc |= do_chown(argv[optind], &st, 0, 0, NULL) < 0;
		}
	}
	return rc;
}

int chown_main(int argc, char **argv) { return run(argc, argv, 0); }
int chgrp_main(int argc, char **argv) { return run(argc, argv, 1); }
