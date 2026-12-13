/* SPDX-License-Identifier: MIT */
/* hostname - show or set the system host name */
#include "libuc.h"

//group:system
//summary:show or set the host name
//applet:hostname hostname_main
//usage:[-s] [-F FILE] [NAME]
//usage:Print the host name, or set it to NAME (needs root).
//usage:  -s       short name (up to the first '.')
//usage:  -F FILE  set the name from the first line of FILE
//example:hostname
//example:hostname -s
//example:hostname myhost                  # as root

int hostname_main(int argc, char **argv)
{
	char buf[256];
	int c, s = 0;
	char *from = NULL;

	while ((c = getopt(argc, argv, "sF:")) != -1) {
		if (c == 's') s = 1;
		else if (c == 'F') from = optarg;
		else return uc_usage();
	}
	if (from) {
		char *d = uc_read_file(from, NULL);
		if (!d)
			uc_pdie("%s", from);
		d[strcspn(d, "\r\n")] = 0;
		if (!*d)
			uc_die("%s: empty", from);
		if (sethostname(d, strlen(d)) < 0)
			uc_pdie("cannot set hostname");
		return 0;
	}
	if (optind < argc) {
		if (sethostname(argv[optind], strlen(argv[optind])) < 0)
			uc_pdie("cannot set hostname");
		return 0;
	}
	if (gethostname(buf, sizeof(buf)) < 0)
		uc_pdie("gethostname");
	buf[sizeof(buf) - 1] = 0;
	if (s && strchr(buf, '.'))
		*strchr(buf, '.') = 0;
	puts(buf);
	return 0;
}
