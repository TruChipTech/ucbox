/* SPDX-License-Identifier: MIT */
/* false - do nothing, unsuccessfully */
#include "libuc.h"

//group:shell
//summary:exit with failure
//applet:false false_main
//usage:
//usage:Do nothing and exit with status 1.
//example:false || echo "runs because false failed"

int false_main(int argc, char **argv)
{
	return 1;
}
