/* SPDX-License-Identifier: MIT */
/* sync - flush filesystem buffers */
#include "libuc.h"

//group:files
//summary:flush cached data to disk
//applet:sync sync_main
//usage:[FILE]...
//usage:Write cached data to disk (all filesystems, or just FILEs).
//example:sync
//example:sync data.db

int sync_main(int argc, char **argv)
{
	int i, rc = 0;
	if (argc < 2) {
		sync();
		return 0;
	}
	for (i = 1; i < argc; i++) {
		int fd = open(argv[i], O_RDONLY | O_NONBLOCK);
		if (fd < 0 || fsync(fd) < 0) {
			uc_pwarn("%s", argv[i]);
			rc = 1;
		}
		if (fd >= 0)
			close(fd);
	}
	return rc;
}
