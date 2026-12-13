/* SPDX-License-Identifier: MIT */
/* id - print user and group ids */
#include "libuc.h"
#include <pwd.h>
#include <grp.h>

//group:system
//summary:print user and group ids
//applet:id id_main
//usage:[-ugGnr] [USER]
//usage:Print user and group information for USER (default: current).
//usage:  -u  user id only     -g  group id only    -G  all group ids
//usage:  -n  print names instead of numbers (with -u/-g/-G)
//usage:  -r  real instead of effective id
//example:id
//example:id -un
//example:id -Gn alice

static void pr_name(int is_group, unsigned id, int names)
{
	if (names) {
		if (is_group) {
			struct group *g = getgrgid(id);
			if (g) { fputs(g->gr_name, stdout); return; }
		} else {
			struct passwd *p = getpwuid(id);
			if (p) { fputs(p->pw_name, stdout); return; }
		}
	}
	printf("%u", id);
}

int id_main(int argc, char **argv)
{
	int c, ou = 0, og = 0, oG = 0, on = 0, orl = 0, n = 0, i;
	uid_t uid;
	gid_t gid, groups[256];
	struct passwd *pw = NULL;
	struct group *g;

	while ((c = getopt(argc, argv, "ugGnr")) != -1) {
		switch (c) {
		case 'u': ou = 1; break;
		case 'g': og = 1; break;
		case 'G': oG = 1; break;
		case 'n': on = 1; break;
		case 'r': orl = 1; break;
		default: return uc_usage();
		}
	}
	if (optind < argc) {
		pw = getpwnam(argv[optind]);
		if (!pw)
			uc_die("'%s': no such user", argv[optind]);
		uid = pw->pw_uid;
		gid = pw->pw_gid;
		n = 256;
		if (getgrouplist(pw->pw_name, gid, groups, &n) < 0)
			n = 256;
	} else {
		uid = orl ? getuid() : geteuid();
		gid = orl ? getgid() : getegid();
		n = getgroups(256, groups);
		if (n < 0) n = 0;
	}
	if (ou) { pr_name(0, uid, on); putchar('\n'); return 0; }
	if (og) { pr_name(1, gid, on); putchar('\n'); return 0; }
	if (oG) {
		pr_name(1, gid, on);
		for (i = 0; i < n; i++)
			if (groups[i] != gid) { putchar(' '); pr_name(1, groups[i], on); }
		putchar('\n');
		return 0;
	}
	printf("uid=%u", uid);
	if ((pw = getpwuid(uid))) printf("(%s)", pw->pw_name);
	printf(" gid=%u", gid);
	if ((g = getgrgid(gid))) printf("(%s)", g->gr_name);
	if (n > 0) {
		fputs(" groups=", stdout);
		for (i = 0; i < n; i++) {
			printf(i ? ",%u" : "%u", groups[i]);
			if ((g = getgrgid(groups[i]))) printf("(%s)", g->gr_name);
		}
	}
	putchar('\n');
	return 0;
}
