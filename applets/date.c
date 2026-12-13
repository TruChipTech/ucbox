/* SPDX-License-Identifier: MIT */
/* date - print or set the system date and time */
#include "libuc.h"
#include <sys/time.h>

//group:system
//summary:print or set the date
//applet:date date_main
//usage:[-uRI] [-d DATE] [-r FILE] [-s DATE] [+FORMAT]
//usage:Print the date and time, optionally in FORMAT (see strftime).
//usage:  -u       use UTC
//usage:  -d DATE  show DATE instead of now: "YYYY-MM-DD [HH:MM[:SS]]",
//usage:           "@EPOCH", "HH:MM", now, yesterday, tomorrow
//usage:  -r FILE  show modification time of FILE
//usage:  -s DATE  set the system clock (needs root)
//usage:  -R       RFC 5322 format      -I  ISO 8601 date (-Iseconds too)
//usage:  date +%s        date -d @0 -u        date +'%Y-%m-%d %H:%M'
//example:date +%Y-%m-%d
//example:date -u -d @1700000000
//example:date -d "2025-01-01 12:00" +%s
//example:date -r file.txt                 # file modification time

int date_main(int argc, char **argv)
{
	int c, utc = 0;
	time_t t = time(NULL);
	const char *fmt = "%a %b %e %H:%M:%S %Z %Y", *set = NULL;
	char buf[512];
	struct tm tm;
	struct stat st;

	while ((c = getopt(argc, argv, "ud:r:s:RI::")) != -1) {
		switch (c) {
		case 'u': utc = 1; break;
		case 'd':
			if (uc_parse_date(optarg, &t) < 0) uc_die("invalid date '%s'", optarg);
			break;
		case 'r':
			if (stat(optarg, &st) < 0) uc_pdie("%s", optarg);
			t = st.st_mtime;
			break;
		case 's': set = optarg; break;
		case 'R': fmt = "%a, %d %b %Y %H:%M:%S %z"; break;
		case 'I':
			fmt = (optarg && optarg[0] == 's') ? "%Y-%m-%dT%H:%M:%S%z" :
			      (optarg && optarg[0] == 'm') ? "%Y-%m-%dT%H:%M%z" :
			      (optarg && optarg[0] == 'h') ? "%Y-%m-%dT%H%z" : "%Y-%m-%d";
			break;
		default: return uc_usage();
		}
	}
	if (utc)
		setenv("TZ", "UTC0", 1);
	if (set) {
		struct timeval tv = { 0, 0 };
		if (uc_parse_date(set, &t) < 0) uc_die("invalid date '%s'", set);
		tv.tv_sec = t;
		if (settimeofday(&tv, NULL) < 0) uc_pdie("cannot set date");
	}
	if (optind < argc) {
		if (argv[optind][0] != '+')
			return uc_usage();
		fmt = argv[optind] + 1;
	}
	if (utc) gmtime_r(&t, &tm);
	else localtime_r(&t, &tm);
	if (!*fmt) { putchar('\n'); return 0; }
	if (!strftime(buf, sizeof(buf), fmt, &tm))
		buf[0] = 0;
	puts(buf);
	return 0;
}
