/* SPDX-License-Identifier: MIT */
/* tty - print the terminal connected to standard input */
#include "libuc.h"

//group:system
//summary:print the name of the terminal
//applet:tty tty_main
//usage:[-s]
//usage:Print the file name of the terminal on standard input
//usage:("not a tty" and status 1 if there is none).
//usage:  -s  print nothing, only set the exit status
//example:tty
//example:tty -s && echo interactive

int tty_main(int argc, char **argv)
{
	const char *t;
	int silent = argc > 1 && !strcmp(argv[1], "-s");
	t = ttyname(0);
	if (!silent)
		puts(t ? t : "not a tty");
	return t ? 0 : 1;
}
