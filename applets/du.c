/* SPDX-License-Identifier: MIT */
/* du - estimate file space usage */
#include "libuc.h"
#include <dirent.h>

//group:files
//summary:disk usage of files and directories
//applet:du du_main
//usage:[-ashkbcx] [-d DEPTH] [FILE]...
//usage:Show disk usage of each FILE, recursing into directories.
//usage:Hard-linked files are counted once.
//usage:  -a        show every file, not just directories
//usage:  -s        show only a total for each argument
//usage:  -h        human-readable sizes (1.5K, 20M)
//usage:  -k        sizes in KiB (default)
//usage:  -b        apparent size in bytes rather than disk usage
//usage:  -c        print a grand total
//usage:  -x        stay on one filesystem
//usage:  -d DEPTH  print only up to DEPTH levels deep
//example:du -sh *                         # size of each entry
//example:du -h -d 1 /var
//example:du -sch logs/ cache/             # with grand total

static int o_all, o_human, o_bytes, o_xdev, maxdepth = -1;
static dev_t root_dev;

/* tiny open-addressing set of (dev, ino) for hard-link dedup */
struct devino { dev_t dev; ino_t ino; };
static struct devino *seen;
static size_t seen_cap, seen_n;

static int seen_before(dev_t dev, ino_t ino)
{
	size_t i;
	if (seen_n * 2 >= seen_cap) {
		size_t oc = seen_cap, j;
		struct devino *old = seen;
		seen_cap = oc ? oc * 2 : 256;
		seen = xzalloc(seen_cap * sizeof(*seen));
		seen_n = 0;
		for (j = 0; j < oc; j++)
			if (old[j].ino)
				seen_before(old[j].dev, old[j].ino);
		free(old);
	}
	for (i = (ino * 31 + dev) % seen_cap; seen[i].ino; i = (i + 1) % seen_cap)
		if (seen[i].ino == ino && seen[i].dev == dev)
			return 1;
	seen[i].dev = dev;
	seen[i].ino = ino;
	seen_n++;
	return 0;
}

static void show(unsigned long long size, const char *path)
{
	char b[16];
	if (o_human)
		printf("%s\t%s\n", uc_human(size, b), path);
	else if (o_bytes)
		printf("%llu\t%s\n", size, path);
	else
		printf("%llu\t%s\n", (size + 1023) / 1024, path);
}

static unsigned long long du(const char *path, int depth, int *rc)
{
	struct stat st;
	unsigned long long total;

	if (lstat(path, &st) < 0) {
		uc_pwarn("%s", path);
		*rc = 1;
		return 0;
	}
	if (depth == 0)
		root_dev = st.st_dev;
	if (o_xdev && st.st_dev != root_dev)
		return 0;
	if (st.st_nlink > 1 && !S_ISDIR(st.st_mode) && seen_before(st.st_dev, st.st_ino))
		return 0;
	total = o_bytes ? (unsigned long long)st.st_size : (unsigned long long)st.st_blocks * 512;

	if (S_ISDIR(st.st_mode)) {
		DIR *d = opendir(path);
		struct dirent *de;
		if (!d) {
			uc_pwarn("cannot read directory '%s'", path);
			*rc = 1;
		} else {
			while ((de = readdir(d))) {
				char *p;
				if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, ".."))
					continue;
				p = uc_path_join(path, de->d_name);
				total += du(p, depth + 1, rc);
				free(p);
			}
			closedir(d);
		}
	}
	if (maxdepth < 0 || depth <= maxdepth)
		if (depth == 0 || S_ISDIR(st.st_mode) || o_all)
			show(total, path);
	return total;
}

int du_main(int argc, char **argv)
{
	int c, rc = 0, grand = 0;
	unsigned long long total = 0;

	while ((c = getopt(argc, argv, "ashkbcxd:m")) != -1) {
		switch (c) {
		case 'a': o_all = 1; break;
		case 's': maxdepth = 0; break;
		case 'h': o_human = 1; break;
		case 'k': o_human = 0; break;
		case 'b': o_bytes = 1; break;
		case 'c': grand = 1; break;
		case 'x': o_xdev = 1; break;
		case 'd': maxdepth = (int)uc_atoll(optarg); break;
		case 'm': break;
		default: return uc_usage();
		}
	}
	if (optind == argc) {
		total = du(".", 0, &rc);
	} else {
		for (; optind < argc; optind++)
			total += du(argv[optind], 0, &rc);
	}
	if (grand)
		show(total, "total");
	return rc;
}
