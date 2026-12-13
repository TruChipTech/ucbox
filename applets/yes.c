/* SPDX-License-Identifier: MIT */
/* yes - repeatedly print a line */
#include "libuc.h"

//group:text
//summary:print a string forever
//applet:yes yes_main
//usage:[STRING]...
//usage:Print STRING (default "y") forever, one per line.
//example:yes | ./installer
//example:yes n | head -3

int yes_main(int argc, char **argv)
{
	char buf[8192];
	size_t len = 0, n = 0;
	int i;

	if (argc < 2) {
		strcpy(buf, "y\n");
		len = 2;
	} else {
		for (i = 1; i < argc; i++) {
			size_t l = strlen(argv[i]);
			if (len + l + 2 > sizeof(buf) / 2)
				uc_die("argument too long");
			if (i > 1)
				buf[len++] = ' ';
			memcpy(buf + len, argv[i], l);
			len += l;
		}
		buf[len++] = '\n';
	}
	/* fill the buffer with copies for fewer write() calls */
	for (n = len; n + len <= sizeof(buf); n += len)
		memcpy(buf + n, buf, len);
	while (uc_write_all(1, buf, n) >= 0)
		;
	return 1;
}
