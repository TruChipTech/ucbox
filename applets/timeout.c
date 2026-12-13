/* SPDX-License-Identifier: MIT */
/* timeout - run a command with a time limit */
#include "libuc.h"
#include <signal.h>
#include <sys/time.h>
#include <sys/wait.h>

//group:system
//summary:run a command with a time limit
//applet:timeout timeout_main
//usage:[-s SIG] [-k DURATION] [-p] DURATION COMMAND [ARG]...
//usage:Run COMMAND and send it SIG (default TERM) if it is still running
//usage:after DURATION (e.g. 10, 1.5, 2m, 1h30m). Exits 124 on timeout.
//usage:  -s SIG       signal to send
//usage:  -k DURATION  send KILL if still running DURATION after SIG
//usage:  -p           preserve the command's exit status on timeout
//example:timeout 10 ping host
//example:timeout -s INT -k 5 1m ./long-job
//example:timeout 2m30s make

static volatile sig_atomic_t fired;
static void on_alarm(int s) { fired = 1; }

static void arm(double secs)
{
	struct itimerval it;
	memset(&it, 0, sizeof(it));
	it.it_value.tv_sec = (time_t)secs;
	it.it_value.tv_usec = (suseconds_t)((secs - (double)(time_t)secs) * 1e6);
	if (!it.it_value.tv_sec && !it.it_value.tv_usec)
		it.it_value.tv_usec = 1;
	setitimer(ITIMER_REAL, &it, NULL);
}

int timeout_main(int argc, char **argv)
{
	int c, sig = SIGTERM, preserve = 0, st, timed_out = 0;
	double dur, kdur = -1;
	pid_t pid;
	struct sigaction sa;

	while ((c = getopt(argc, argv, "+s:k:pv")) != -1) {
		switch (c) {
		case 's':
			if ((sig = uc_parse_signal(optarg)) < 0) uc_die("unknown signal '%s'", optarg);
			break;
		case 'k':
			if (uc_parse_duration(optarg, &kdur) < 0) uc_die("invalid duration '%s'", optarg);
			break;
		case 'p': preserve = 1; break;
		case 'v': break;
		default: return uc_usage();
		}
	}
	if (argc - optind < 2)
		return uc_usage();
	if (uc_parse_duration(argv[optind], &dur) < 0)
		uc_die("invalid duration '%s'", argv[optind]);

	memset(&sa, 0, sizeof(sa));
	sa.sa_handler = on_alarm;
	sigaction(SIGALRM, &sa, NULL);

	pid = uc_spawn(argv + optind + 1);
	if (pid < 0)
		return 125;
	if (dur > 0)
		arm(dur);
	for (;;) {
		pid_t r = waitpid(pid, &st, 0);
		if (r == pid)
			break;
		if (r < 0 && errno == EINTR && fired) {
			fired = 0;
			if (!timed_out) {
				timed_out = 1;
				kill(pid, sig);
				if (kdur >= 0)
					arm(kdur);
			} else {
				kill(pid, SIGKILL);
			}
		} else if (r < 0 && errno != EINTR) {
			return 125;
		}
	}
	if (timed_out && !preserve)
		return 124;
	return WIFEXITED(st) ? WEXITSTATUS(st) : 128 + WTERMSIG(st);
}
