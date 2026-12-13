/* SPDX-License-Identifier: MIT */
/* dirname - strip the last component of a path */
#include "libuc.h"

//group:files
//summary:strip the last path component
//applet:dirname dirname_main
//usage:NAME...
//usage:Print each NAME with its last component removed.
//usage:  dirname /usr/lib/libc.so   ->  /usr/lib
//example:dirname /usr/lib/libc.so         # /usr/lib
//example:dirname file.txt                 # .

int dirname_main(int argc, char **argv)
{
	int i;
	if (argc < 2)
		return uc_usage();
	for (i = 1; i < argc; i++) {
		char *s = argv[i];
		size_t n = strlen(s);
		while (n > 1 && s[n - 1] == '/') n--;      /* trailing slashes */
		while (n > 0 && s[n - 1] != '/') n--;      /* last component */
		while (n > 1 && s[n - 1] == '/') n--;      /* separator */
		if (n == 0)
			puts(".");
		else
			printf("%.*s\n", (int)n, s);
	}
	return 0;
}
