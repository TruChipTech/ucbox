/* SPDX-License-Identifier: MIT */
/* clear - clear the terminal */
#include "libuc.h"

//group:system
//summary:clear the terminal
//applet:clear clear_main
//usage:[-x]
//usage:Clear the terminal screen and scrollback.
//usage:  -x  keep the scrollback buffer
//example:clear
//example:clear -x                         # keep scrollback

int clear_main(int argc, char **argv)
{
	const char *s = (argc > 1 && !strcmp(argv[1], "-x"))
		? "\033[H\033[2J" : "\033[H\033[2J\033[3J";
	uc_write_all(1, s, strlen(s));
	return 0;
}
