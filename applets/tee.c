/* SPDX-License-Identifier: MIT */
/* tee - copy stdin to stdout and files */
#include "libuc.h"
#include <signal.h>

//group:text
//summary:copy stdin to stdout and files
//applet:tee tee_main
//usage:[-ai] [FILE]...
//usage:Copy standard input to standard output and to each FILE.
//usage:  -a  append to FILEs instead of overwriting
//usage:  -i  ignore interrupt signals
//example:make 2>&1 | tee build.log
//example:echo line | tee -a log.txt

int tee_main(int argc, char **argv)
{
	int c, flags = O_WRONLY | O_CREAT | O_TRUNC, i, n, rc = 0;
	int *fds;
	char buf[8192];
	ssize_t r;

	while ((c = getopt(argc, argv, "ai")) != -1) {
		if (c == 'a') flags = O_WRONLY | O_CREAT | O_APPEND;
		else if (c == 'i') signal(SIGINT, SIG_IGN);
		else return uc_usage();
	}
	argv += optind;
	n = argc - optind;
	fds = xmalloc(sizeof(int) * (n + 1));
	fds[0] = 1;
	for (i = 0; i < n; i++) {
		fds[i + 1] = open(argv[i], flags, 0666);
		if (fds[i + 1] < 0) { uc_pwarn("%s", argv[i]); rc = 1; }
	}
	while ((r = read(0, buf, sizeof(buf))) != 0) {
		if (r < 0) {
			if (errno == EINTR) continue;
			uc_pdie("read error");
		}
		for (i = 0; i <= n; i++)
			if (fds[i] >= 0 && uc_write_all(fds[i], buf, r) < 0) {
				uc_pwarn("%s", i ? argv[i - 1] : "stdout");
				fds[i] = -1;
				rc = 1;
			}
	}
	return rc;
}
