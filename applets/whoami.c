/* SPDX-License-Identifier: MIT */
/* whoami - print effective user name */
#include "libuc.h"
#include <pwd.h>

//group:system
//summary:print the effective user name
//applet:whoami whoami_main
//usage:
//usage:Print the name of the effective user.
//example:whoami

int whoami_main(int argc, char **argv)
{
	struct passwd *pw = getpwuid(geteuid());
	if (pw)
		puts(pw->pw_name);
	else
		printf("%u\n", (unsigned)geteuid());
	return 0;
}
