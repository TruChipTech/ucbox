/* SPDX-License-Identifier: MIT */
/* df - report filesystem disk space usage */
#include "libuc.h"
#include <sys/statvfs.h>

//group:files
//summary:filesystem space usage
//applet:df df_main
//usage:[-ahkTi] [PATH]...
//usage:Show free and used space of mounted filesystems (or those holding
//usage:PATHs). Pseudo filesystems with no blocks are hidden unless -a.
//usage:  -a  include pseudo filesystems
//usage:  -h  human-readable sizes
//usage:  -k  sizes in 1K blocks (default)
//usage:  -T  show filesystem type
//usage:  -i  show inode usage instead of blocks
//example:df -h
//example:df -hT /home
//example:df -i                            # inode usage

static int o_all, o_human, o_type, o_inode;

static void num(unsigned long long v, int w)
{
	char b[16];
	if (o_human && !o_inode)
		printf(" %*s", w, uc_human(v, b));
	else
		printf(" %*llu", w, o_inode ? v : v / 1024);
}

static int show(struct uc_mnt *m)
{
	struct statvfs s;
	unsigned long long total, avail, used, fr;
	int pct;

	if (statvfs(m->dir, &s) < 0)
		return 1;
	if (!o_all && s.f_blocks == 0)
		return 0;
	if (o_inode) {
		total = s.f_files;
		fr = s.f_ffree;
		avail = s.f_favail;
	} else {
		total = (unsigned long long)s.f_blocks * s.f_frsize;
		fr = (unsigned long long)s.f_bfree * s.f_frsize;
		avail = (unsigned long long)s.f_bavail * s.f_frsize;
	}
	used = total - fr;
	pct = (used + avail) ? (int)((used * 100 + (used + avail) - 1) / (used + avail)) : 0;
	printf("%-20s", m->dev);
	if (strlen(m->dev) > 20)
		printf("\n%-20s", "");
	if (o_type)
		printf(" %-8s", m->type);
	num(total, 10);
	num(used, 10);
	num(avail, 10);
	printf(" %4d%% %s\n", pct, m->dir);
	return 0;
}

int df_main(int argc, char **argv)
{
	int c, rc = 0;
	FILE *f;
	struct uc_mnt m;
	char *buf = NULL;
	size_t cap = 0;

	while ((c = getopt(argc, argv, "ahkTiP")) != -1) {
		switch (c) {
		case 'a': o_all = 1; break;
		case 'h': o_human = 1; break;
		case 'k': o_human = 0; break;
		case 'T': o_type = 1; break;
		case 'i': o_inode = 1; break;
		case 'P': break;
		default: return uc_usage();
		}
	}
	f = fopen("/proc/mounts", "r");
	if (!f)
		f = fopen("/etc/mtab", "r");
	if (!f)
		uc_pdie("cannot read mount table");

	printf("%-20s", "Filesystem");
	if (o_type)
		printf(" %-8s", "Type");
	if (o_inode)
		printf(" %10s %10s %10s %5s %s\n", "Inodes", "IUsed", "IFree", "IUse%", "Mounted on");
	else
		printf(" %10s %10s %10s %5s %s\n", o_human ? "Size" : "1K-blocks",
		       "Used", "Available", "Use%", "Mounted on");

	if (optind == argc) {
		while (uc_mnt_next(f, &m, &buf, &cap) == 0)
			show(&m);
	} else {
		for (; optind < argc; optind++) {
			struct stat ps, ms;
			struct uc_mnt best;
			char fs[256] = "", dir[PATH_MAX] = "", type[64] = "", rp[PATH_MAX];
			size_t bestlen = 0;
			if (stat(argv[optind], &ps) < 0 || !realpath(argv[optind], rp)) {
				uc_pwarn("%s", argv[optind]);
				rc = 1;
				continue;
			}
			rewind(f);
			/* same device, and the longest mount point that is a prefix
			 * of the path (ignores bind mounts elsewhere) */
			while (uc_mnt_next(f, &m, &buf, &cap) == 0) {
				size_t l = strlen(m.dir);
				int prefix = !strncmp(rp, m.dir, l) && (rp[l] == '/' || !rp[l] || l == 1);
				if (stat(m.dir, &ms) < 0 || ms.st_dev != ps.st_dev)
					continue;
				if ((prefix && l >= bestlen) || !*dir) {
					if (prefix) bestlen = l;
					snprintf(fs, sizeof(fs), "%s", m.dev);
					snprintf(dir, sizeof(dir), "%s", m.dir);
					snprintf(type, sizeof(type), "%s", m.type);
				}
			}
			if (!*dir) {
				uc_warn("%s: no filesystem found", argv[optind]);
				rc = 1;
				continue;
			}
			best.dev = fs;
			best.dir = dir;
			best.type = type;
			best.opts = "";
			o_all = 1;
			rc |= show(&best);
		}
	}
	fclose(f);
	free(buf);
	return rc;
}
