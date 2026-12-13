/* SPDX-License-Identifier: MIT */
/* uname - print system information */
#include "libuc.h"
#include <sys/utsname.h>

//group:system
//summary:print system information
//applet:uname uname_main
//usage:[-asnrvmo]
//usage:Print system information (default: -s).
//usage:  -a  all of the below      -s  kernel name     -n  host name
//usage:  -r  kernel release        -v  kernel version  -m  machine
//usage:  -o  operating system
//example:uname -a
//example:uname -r

int uname_main(int argc, char **argv)
{
	struct utsname u;
	int c, f = 0, first = 1, i;
	const char *v[6];

	while ((c = getopt(argc, argv, "asnrvmpio")) != -1) {
		switch (c) {
		case 'a': f = 0x3f; break;
		case 's': f |= 1; break;
		case 'n': f |= 2; break;
		case 'r': f |= 4; break;
		case 'v': f |= 8; break;
		case 'm': case 'p': case 'i': f |= 16; break;
		case 'o': f |= 32; break;
		default: return uc_usage();
		}
	}
	if (!f) f = 1;
	if (uname(&u) < 0)
		uc_pdie("uname");
	v[0] = u.sysname; v[1] = u.nodename; v[2] = u.release;
	v[3] = u.version; v[4] = u.machine; v[5] = "GNU/Linux";
	for (i = 0; i < 6; i++)
		if (f & (1 << i)) {
			printf(first ? "%s" : " %s", v[i]);
			first = 0;
		}
	putchar('\n');
	return 0;
}
