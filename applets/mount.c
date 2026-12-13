/* SPDX-License-Identifier: MIT */
/* mount - mount a filesystem */
#include "libuc.h"
#include <sys/mount.h>

//group:system
//summary:mount filesystems
//applet:mount mount_main
//usage:[-a] [-r] [-t TYPE] [-o OPTS] [DEVICE] [DIR]
//usage:Mount DEVICE on DIR, or list mounts when run without arguments.
//usage:With only DEVICE or DIR, the rest is taken from /etc/fstab.
//usage:  -a       mount everything in /etc/fstab (except noauto)
//usage:  -r       read-only (same as -o ro)
//usage:  -t TYPE  filesystem type (ext4, vfat, tmpfs, proc, ...)
//usage:  -o OPTS  comma separated: ro rw remount bind rbind move nosuid
//usage:           nodev noexec sync noatime nodiratime relatime
//usage:           strictatime defaults; others are passed to the fs
//usage:  mount -t tmpfs -o size=64m tmpfs /tmp
//example:mount                            # list mounts
//example:mount /dev/sdb1 /mnt
//example:mount -t tmpfs -o size=64m tmpfs /tmp
//example:mount -o remount,ro /
//example:mount -a                         # everything in /etc/fstab
//example:mount -o bind /src /dst

static const struct { const char *name; unsigned long set, clear; } opts[] = {
	{"defaults", 0, 0}, {"auto", 0, 0}, {"noauto", 0, 0}, {"user", 0, 0},
	{"nouser", 0, 0}, {"_netdev", 0, 0}, {"nofail", 0, 0},
	{"ro", MS_RDONLY, 0}, {"rw", 0, MS_RDONLY},
	{"nosuid", MS_NOSUID, 0}, {"suid", 0, MS_NOSUID},
	{"nodev", MS_NODEV, 0}, {"dev", 0, MS_NODEV},
	{"noexec", MS_NOEXEC, 0}, {"exec", 0, MS_NOEXEC},
	{"sync", MS_SYNCHRONOUS, 0}, {"async", 0, MS_SYNCHRONOUS},
	{"remount", MS_REMOUNT, 0}, {"bind", MS_BIND, 0},
	{"rbind", MS_BIND | MS_REC, 0}, {"move", MS_MOVE, 0},
	{"noatime", MS_NOATIME, 0}, {"atime", 0, MS_NOATIME},
	{"nodiratime", MS_NODIRATIME, 0}, {"diratime", 0, MS_NODIRATIME},
	{"relatime", MS_RELATIME, 0}, {"norelatime", 0, MS_RELATIME},
	{"strictatime", MS_STRICTATIME, 0}, {"mand", MS_MANDLOCK, 0},
	{"private", MS_PRIVATE, 0}, {"shared", MS_SHARED, 0},
	{"slave", MS_SLAVE, 0}, {"unbindable", MS_UNBINDABLE, 0},
	{"rprivate", MS_PRIVATE | MS_REC, 0}, {"rshared", MS_SHARED | MS_REC, 0},
};

/* split OPTS into mount flags and a data string for the filesystem */
static unsigned long parse_opts(const char *o, char *data, size_t dsz, int *noauto)
{
	unsigned long flags = 0;
	char *copy = xstrdup(o), *tok, *save = NULL;
	size_t dl = strlen(data), i;
	for (tok = strtok_r(copy, ",", &save); tok; tok = strtok_r(NULL, ",", &save)) {
		for (i = 0; i < ARRAY_SIZE(opts); i++)
			if (!strcmp(tok, opts[i].name)) {
				flags = (flags | opts[i].set) & ~opts[i].clear;
				break;
			}
		if (!strcmp(tok, "noauto") && noauto)
			*noauto = 1;
		if (i == ARRAY_SIZE(opts) && dl + strlen(tok) + 2 < dsz)
			dl += sprintf(data + dl, "%s%s", dl ? "," : "", tok);
	}
	free(copy);
	return flags;
}

static int do_mount(const char *dev, const char *dir, const char *type,
		    const char *o, int ro)
{
	char data[1024] = "";
	unsigned long flags = parse_opts(o ? o : "", data, sizeof(data), NULL);
	if (ro)
		flags |= MS_RDONLY;
	if (!type || !strcmp(type, "auto")) {
		/* try every filesystem the kernel knows */
		char *fs = uc_read_file("/proc/filesystems", NULL), *line, *save = NULL;
		int ok = -1;
		if (!fs)
			uc_pdie("/proc/filesystems");
		for (line = strtok_r(fs, "\n", &save); line && ok < 0; line = strtok_r(NULL, "\n", &save)) {
			if (!strncmp(line, "nodev", 5))
				continue;
			while (*line == '\t' || *line == ' ') line++;
			ok = mount(dev, dir, line, flags, *data ? data : NULL);
		}
		free(fs);
		if (ok < 0 && (flags & (MS_BIND | MS_MOVE | MS_REMOUNT)))
			ok = mount(dev, dir, NULL, flags, *data ? data : NULL);
		if (ok < 0) {
			uc_pwarn("mounting %s on %s failed", dev, dir);
			return 1;
		}
		return 0;
	}
	if (mount(dev, dir, type, flags, *data ? data : NULL) < 0) {
		uc_pwarn("mounting %s on %s failed", dev, dir);
		return 1;
	}
	return 0;
}

int mount_main(int argc, char **argv)
{
	int c, all = 0, ro = 0, rc = 0;
	const char *type = NULL;
	char optbuf[1024] = "";
	FILE *f;
	struct uc_mnt m;
	char *buf = NULL;
	size_t cap = 0;

	while ((c = getopt(argc, argv, "art:o:vfnwi")) != -1) {
		switch (c) {
		case 'a': all = 1; break;
		case 'r': ro = 1; break;
		case 'w': ro = 0; break;
		case 't': type = optarg; break;
		case 'o':
			if (strlen(optbuf) + strlen(optarg) + 2 < sizeof(optbuf)) {
				if (*optbuf) strcat(optbuf, ",");
				strcat(optbuf, optarg);
			}
			break;
		case 'v': case 'f': case 'n': case 'i': break;
		default: return uc_usage();
		}
	}
	argc -= optind;
	argv += optind;

	if (!argc && !all) {
		if (!(f = fopen("/proc/mounts", "r")))
			uc_pdie("/proc/mounts");
		while (uc_mnt_next(f, &m, &buf, &cap) == 0)
			if (!type || !strcmp(type, m.type))
				printf("%s on %s type %s (%s)\n", m.dev, m.dir, m.type, m.opts);
		fclose(f);
		return 0;
	}
	if (all || argc == 1) {
		if (!(f = fopen("/etc/fstab", "r")))
			uc_pdie("/etc/fstab");
		while (uc_mnt_next(f, &m, &buf, &cap) == 0) {
			int noauto = 0;
			char d[8] = "";
			parse_opts(m.opts, d, sizeof(d), &noauto);
			if (all) {
				if (noauto || !strcmp(m.type, "swap") || !strcmp(m.dir, "/"))
					continue;
				if (type && strcmp(type, m.type))
					continue;
				rc |= do_mount(m.dev, m.dir, m.type, *optbuf ? optbuf : m.opts, ro);
			} else if (!strcmp(argv[0], m.dev) || !strcmp(argv[0], m.dir)) {
				char o[2100];
				snprintf(o, sizeof(o), "%s%s%s", m.opts, *optbuf ? "," : "", optbuf);
				rc = do_mount(m.dev, m.dir, type ? type : m.type, o, ro);
				fclose(f);
				return rc;
			}
		}
		fclose(f);
		if (!all) {
			uc_warn("%s not found in /etc/fstab", argv[0]);
			return 1;
		}
		return rc;
	}
	return do_mount(argv[0], argv[1], type, optbuf, ro);
}
