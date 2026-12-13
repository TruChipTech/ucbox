/* SPDX-License-Identifier: MIT */
/* sleep - pause for a while */
#include "libuc.h"

//group:system
//summary:pause for a duration
//applet:sleep sleep_main
//usage:DURATION...
//usage:Pause for the sum of all DURATIONs.
//usage:A DURATION is a number with an optional unit, and units combine:
//usage:  ms  s (default)  m  h  d       e.g. 0.5  10s  1m30s  2h
//usage:  sleep 1m30s       sleep 250ms
//example:sleep 2
//example:sleep 1m30s
//example:sleep 0.25

int sleep_main(int argc, char **argv)
{
	double total = 0, d;
	int i;
	if (argc < 2)
		return uc_usage();
	for (i = 1; i < argc; i++) {
		if (uc_parse_duration(argv[i], &d) < 0)
			uc_die("invalid duration '%s'", argv[i]);
		total += d;
	}
	uc_sleep(total);
	return 0;
}
