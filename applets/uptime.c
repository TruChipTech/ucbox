/* SPDX-License-Identifier: MIT */
/* uptime - show how long the system has been running */
#include "libuc.h"

//group:system
//summary:time since boot and load
//applet:uptime uptime_main
//usage:[-ps]
//usage:Show current time, uptime and load averages.
//usage:  -p  pretty format ("up 2 days, 3 hours, 5 minutes")
//usage:  -s  print the boot time
//example:uptime
//example:uptime -p

int uptime_main(int argc, char **argv)
{
	char *u = uc_read_file("/proc/uptime", NULL), *l = uc_read_file("/proc/loadavg", NULL);
	double up = u ? strtod(u, NULL) : 0, la[3] = { 0, 0, 0 };
	long secs = (long)up, d = secs / 86400, h = secs / 3600 % 24, m = secs / 60 % 60;
	time_t now = time(NULL);
	struct tm tm;
	char buf[64];
	int c, pretty = 0, since = 0;

	while ((c = getopt(argc, argv, "ps")) != -1) {
		if (c == 'p') pretty = 1;
		else if (c == 's') since = 1;
		else return uc_usage();
	}
	if (l) {
		char *p = l;
		la[0] = strtod(p, &p);
		la[1] = strtod(p, &p);
		la[2] = strtod(p, &p);
	}
	if (since) {
		time_t b = now - secs;
		localtime_r(&b, &tm);
		strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", &tm);
		puts(buf);
		return 0;
	}
	if (pretty) {
		fputs("up", stdout);
		if (d) printf(" %ld day%s,", d, d == 1 ? "" : "s");
		if (h) printf(" %ld hour%s,", h, h == 1 ? "" : "s");
		printf(" %ld minute%s\n", m, m == 1 ? "" : "s");
		return 0;
	}
	localtime_r(&now, &tm);
	strftime(buf, sizeof(buf), "%H:%M:%S", &tm);
	printf(" %s up ", buf);
	if (d) printf("%ld day%s, ", d, d == 1 ? "" : "s");
	if (h) printf("%2ld:%02ld, ", h, m);
	else printf("%ld min, ", m);
	printf(" load average: %.2f, %.2f, %.2f\n", la[0], la[1], la[2]);
	return 0;
}
