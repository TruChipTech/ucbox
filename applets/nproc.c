/* SPDX-License-Identifier: MIT */
/* nproc - number of processing units */
#include "libuc.h"

//group:system
//summary:number of CPUs
//applet:nproc nproc_main
//usage:[--all]
//usage:Print the number of available CPUs (--all: installed CPUs).
//example:make -j$(nproc)

int nproc_main(int argc, char **argv)
{
	long n = sysconf((argc > 1 && !strcmp(argv[1], "--all"))
			 ? _SC_NPROCESSORS_CONF : _SC_NPROCESSORS_ONLN);
	printf("%ld\n", n > 0 ? n : 1);
	return 0;
}
