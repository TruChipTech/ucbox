/* SPDX-License-Identifier: MIT */
/* truncate - shrink or extend a file */
#include "libuc.h"

//group:files
//summary:shrink or extend files
//applet:truncate truncate_main
//usage:[-c] -s [+-]SIZE FILE...
//usage:Set the size of FILEs (created if missing). SIZE takes K/M/G suffixes.
//usage:  -s SIZE   set to SIZE; +SIZE extends, -SIZE shrinks by that much
//usage:  -c        do not create missing files
//example:truncate -s 0 big.log             # empty a file
//example:truncate -s 1G disk.img          # sparse file
//example:truncate -s +100M disk.img

int truncate_main(int argc, char **argv)
{
	int c, nocreate = 0, rc = 0, rel = 0;
	const char *s = NULL;
	unsigned long long size;

	while ((c = getopt(argc, argv, "cs:")) != -1) {
		if (c == 'c') nocreate = 1;
		else if (c == 's') s = optarg;
		else return uc_usage();
	}
	if (!s || optind >= argc)
		return uc_usage();
	if (*s == '+' || *s == '-')
		rel = *s++;
	size = uc_atosize(s);
	for (; optind < argc; optind++) {
		struct stat st;
		off_t n = size;
		int fd = open(argv[optind], O_WRONLY | (nocreate ? 0 : O_CREAT), 0666);
		if (fd < 0) {
			if (!(nocreate && errno == ENOENT)) { uc_pwarn("%s", argv[optind]); rc = 1; }
			continue;
		}
		if (rel && fstat(fd, &st) == 0)
			n = rel == '+' ? st.st_size + (off_t)size
			    : (st.st_size > (off_t)size ? st.st_size - (off_t)size : 0);
		if (ftruncate(fd, n) < 0) { uc_pwarn("%s", argv[optind]); rc = 1; }
		close(fd);
	}
	return rc;
}
