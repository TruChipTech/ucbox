/* SPDX-License-Identifier: MIT */
/* true - do nothing, successfully */
#include "libuc.h"

//group:shell
//summary:exit with success
//applet:true true_main
//usage:
//usage:Do nothing and exit with status 0.
//example:while true; do date; sleep 1; done

int true_main(int argc, char **argv)
{
	return 0;
}
