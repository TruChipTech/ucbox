/* SPDX-License-Identifier: MIT */
/* umount - unmount filesystems */
#include "libuc.h"
#include <sys/mount.h>

//group:system
//summary:unmount filesystems
//applet:umount umount_main
//usage:[-flr] -a | DIR|DEVICE...
//usage:Unmount filesystems.
//usage:  -a  unmount everything in /proc/mounts, newest first (with -r,
//usage:      what can't be unmounted - such as / - is made read-only)
//usage:  -f  force (e.g. unreachable NFS server)
//usage:  -l  lazy: detach now, clean up when no longer busy
//usage:  -r  remount read-only if unmounting fails
//example:umount /mnt
//example:umount -l /mnt/busy

int umount_main(int argc, char **argv)
{
	int c, flags = 0, ro = 0, rc = 0, all = 0;

	while ((c = getopt(argc, argv, "aflrnvi")) != -1) {
		switch (c) {
		case 'a': all = 1; break;
		case 'f': flags |= MNT_FORCE; break;
		case 'l': flags |= MNT_DETACH; break;
		case 'r': ro = 1; break;
		case 'n': case 'v': case 'i': break;
		default: return uc_usage();
		}
	}
	if (all) {
		FILE *f = fopen("/proc/mounts", "r");
		struct uc_mnt m;
		char *buf = NULL, **dirs = NULL;
		size_t cap = 0;
		int n = 0;
		if (!f)
			uc_pdie("/proc/mounts");
		while (uc_mnt_next(f, &m, &buf, &cap) == 0) {
			dirs = xrealloc(dirs, sizeof(char *) * (n + 1));
			dirs[n++] = xstrdup(m.dir);
		}
		fclose(f);
		sync();
		while (n-- > 0) {
			if (strcmp(dirs[n], "/") && umount2(dirs[n], flags) == 0)
				continue;
			if (ro && mount(NULL, dirs[n], NULL, MS_REMOUNT | MS_RDONLY, NULL) == 0)
				continue;
			if (strcmp(dirs[n], "/") && errno != EINVAL && errno != ENOENT) {
				uc_pwarn("can't unmount %s", dirs[n]);
				rc = 1;
			}
		}
		return rc;
	}
	if (optind >= argc)
		return uc_usage();
	for (; optind < argc; optind++) {
		if (umount2(argv[optind], flags) == 0)
			continue;
		if (ro && mount(NULL, argv[optind], NULL, MS_REMOUNT | MS_RDONLY, NULL) == 0) {
			uc_warn("%s busy - remounted read-only", argv[optind]);
			continue;
		}
		uc_pwarn("can't unmount %s", argv[optind]);
		rc = 1;
	}
	return rc;
}
