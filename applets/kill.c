/* SPDX-License-Identifier: MIT */
/* kill - send signals to processes */
#include "libuc.h"
#include <signal.h>

//group:system
//summary:send signals to processes
//applet:kill kill_main
//usage:[-s SIG | -SIG] PID...   or   kill -l [SIG]
//usage:Send a signal (default TERM) to processes.
//usage:SIG is a name (TERM, SIGKILL, hup) or number.
//usage:  -l [N]  list signal names, or the name of signal N
//usage:  kill -9 1234      kill -s HUP 42      kill -l
//example:kill 1234
//example:kill -9 1234
//example:kill -s HUP $(cat /run/app.pid)
//example:kill -l

int kill_main(int argc, char **argv)
{
	int sig = SIGTERM, i = 1, rc = 0;

	if (argc < 2)
		return uc_usage();
	if (!strcmp(argv[1], "-l") || !strcmp(argv[1], "-L")) {
		if (argc > 2) {
			int s = uc_parse_signal(argv[2]);
			const char *n;
			if (s > 128) s -= 128;
			n = uc_signal_name(s);
			if (!n) uc_die("unknown signal '%s'", argv[2]);
			if (argv[2][0] >= '0' && argv[2][0] <= '9') puts(n);
			else printf("%d\n", s);
			return 0;
		}
		for (i = 1; i < 32; i++)
			if (uc_signal_name(i))
				printf("%2d) %-8s%s", i, uc_signal_name(i), i % 6 == 0 ? "\n" : " ");
		putchar('\n');
		return 0;
	}
	if (!strcmp(argv[1], "-s") || !strcmp(argv[1], "-n")) {
		if (argc < 3) return uc_usage();
		sig = uc_parse_signal(argv[2]);
		i = 3;
	} else if (argv[1][0] == '-' && argv[1][1] && strcmp(argv[1], "--")) {
		sig = uc_parse_signal(argv[1] + 1);
		i = 2;
	} else if (!strcmp(argv[1], "--")) {
		i = 2;
	}
	if (sig < 0)
		uc_die("unknown signal");
	if (i >= argc)
		return uc_usage();
	for (; i < argc; i++) {
		char *e;
		long pid = strtol(argv[i], &e, 10);
		if (*e || e == argv[i]) {
			uc_warn("invalid pid '%s'", argv[i]);
			rc = 1;
		} else if (kill((pid_t)pid, sig) < 0) {
			uc_pwarn("(%ld)", pid);
			rc = 1;
		}
	}
	return rc;
}
