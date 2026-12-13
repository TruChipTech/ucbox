/* SPDX-License-Identifier: MIT */
/* dmesg - print the kernel ring buffer */
#include "libuc.h"
#include <sys/klog.h>

//group:system
//summary:print kernel messages
//applet:dmesg dmesg_main
//usage:[-cr] [-n LEVEL]
//usage:Print kernel messages.
//usage:  -c        clear the buffer after printing
//usage:  -r        raw output: keep <N> level prefixes
//usage:  -n LEVEL  set console log level
//example:dmesg | tail
//example:dmesg -c > boot.log              # save and clear

int dmesg_main(int argc, char **argv)
{
	int c, clear = 0, raw = 0, level = -1, n, i, bol = 1;
	char *buf;

	while ((c = getopt(argc, argv, "crn:")) != -1) {
		switch (c) {
		case 'c': clear = 1; break;
		case 'r': raw = 1; break;
		case 'n': level = (int)uc_atoll(optarg); break;
		default: return uc_usage();
		}
	}
	if (level >= 0) {
		if (klogctl(8, NULL, level) < 0) uc_pdie("klogctl");
		return 0;
	}
	n = klogctl(10, NULL, 0);
	if (n < 16 * 1024) n = 16 * 1024;
	buf = xmalloc(n);
	n = klogctl(clear ? 4 : 3, buf, n);
	if (n < 0)
		uc_pdie("klogctl");
	for (i = 0; i < n; i++) {
		if (bol && !raw && buf[i] == '<') {
			int j = i + 1;
			while (j < n && buf[j] >= '0' && buf[j] <= '9') j++;
			if (j < n && buf[j] == '>') { i = j; bol = 0; continue; }
		}
		putchar(buf[i]);
		bol = buf[i] == '\n';
	}
	if (n && buf[n - 1] != '\n')
		putchar('\n');
	return 0;
}
