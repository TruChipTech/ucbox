/* SPDX-License-Identifier: MIT */
/* watch - run a command repeatedly, showing its output */
#include "libuc.h"
#include <signal.h>

//group:system
//summary:run a command repeatedly
//applet:watch watch_main
//usage:[-n SECS] [-t] [-c COUNT] [-e] COMMAND [ARG]...
//usage:Run COMMAND every 2 seconds and show its output full screen.
//usage:A single COMMAND argument is run by the shell (pipes allowed).
//usage:  -n SECS   interval (fractions and units allowed: 0.5, 1m)
//usage:  -t        no header line
//usage:  -c COUNT  stop after COUNT runs
//usage:  -e        exit when COMMAND fails
//example:watch -n 1 free -h
//example:watch "ps | grep app"
//example:watch -n 0.5 -c 20 date

static volatile sig_atomic_t stop;
static void on_int(int s) { stop = 1; }

int watch_main(int argc, char **argv)
{
	int c, header = 1, exit_err = 0, st = 0;
	long count = -1, runs = 0;
	double interval = 2;
	char **cmd, *shcmd[4], hdr[512];
	size_t hl = 0;
	int i;

	while ((c = getopt(argc, argv, "+n:tc:e")) != -1) {
		switch (c) {
		case 'n':
			if (uc_parse_duration(optarg, &interval) < 0) uc_die("invalid interval '%s'", optarg);
			if (interval < 0.1) interval = 0.1;
			break;
		case 't': header = 0; break;
		case 'c': count = (long)uc_atoll(optarg); break;
		case 'e': exit_err = 1; break;
		default: return uc_usage();
		}
	}
	if (optind >= argc)
		return uc_usage();
	if (argc - optind == 1) {
		shcmd[0] = "sh";
		shcmd[1] = "-c";
		shcmd[2] = argv[optind];
		shcmd[3] = NULL;
		cmd = shcmd;
	} else {
		cmd = argv + optind;
	}
	for (i = optind; i < argc && hl < sizeof(hdr) - 2; i++)
		hl += snprintf(hdr + hl, sizeof(hdr) - hl, "%s%s", i > optind ? " " : "", argv[i]);
	signal(SIGINT, on_int);
	while (!stop && (count < 0 || runs < count)) {
		pid_t pid;
		fputs("\033[H\033[2J", stdout);
		if (header) {
			char tb[64];
			time_t t = time(NULL);
			struct tm tm;
			localtime_r(&t, &tm);
			strftime(tb, sizeof(tb), "%Y-%m-%d %H:%M:%S", &tm);
			printf("Every %.1fs: %-*.*s %s\n\n", interval,
			       uc_term_width() - 33 > 0 ? uc_term_width() - 33 : 10,
			       uc_term_width() - 33 > 0 ? uc_term_width() - 33 : 10, hdr, tb);
		}
		fflush(stdout);
		pid = uc_spawn(cmd);
		st = pid > 0 ? uc_wait(pid) : 127;
		runs++;
		if (exit_err && st) {
			printf("\ncommand exited with status %d\n", st);
			return st;
		}
		if (count < 0 || runs < count)
			uc_sleep(interval);
	}
	return st;
}
