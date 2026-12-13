/* SPDX-License-Identifier: MIT */
/* basename - strip directory and suffix from a path */
#include "libuc.h"

//group:files
//summary:strip directory and suffix from a path
//applet:basename basename_main
//usage:NAME [SUFFIX]
//usage:Print NAME without leading directories (and SUFFIX).
//usage:  basename /usr/lib/libc.so .so   ->  libc
//example:basename /usr/lib/libc.so        # libc.so
//example:basename /tmp/photo.jpg .jpg     # photo

int basename_main(int argc, char **argv)
{
	char *s, *e;
	size_t len, sl;

	if (argc < 2 || argc > 3)
		return uc_usage();
	s = argv[1];
	len = strlen(s);
	while (len > 1 && s[len - 1] == '/')
		s[--len] = 0;
	e = strrchr(s, '/');
	if (e && e[1])
		s = e + 1;
	len = strlen(s);
	if (argc == 3 && (sl = strlen(argv[2])) < len && !strcmp(s + len - sl, argv[2]))
		s[len - sl] = 0;
	puts(s);
	return 0;
}
