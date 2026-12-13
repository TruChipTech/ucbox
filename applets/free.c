/* SPDX-License-Identifier: MIT */
/* free - display memory usage */
#include "libuc.h"

//group:system
//summary:memory usage
//applet:free free_main
//usage:[-bkmgh] [-t]
//usage:Show total, used and free memory and swap.
//usage:  -b/-k/-m/-g  bytes, KiB (default), MiB, GiB
//usage:  -h           human-readable
//usage:  -t           add a total line
//example:free -h
//example:free -m -t

static unsigned long long field(const char *buf, const char *key)
{
	const char *p = strstr(buf, key);
	return p ? strtoull(p + strlen(key), NULL, 10) * 1024 : 0;
}

static int unit = 10, human;

static void col(unsigned long long v)
{
	char b[16];
	if (human) printf(" %11s", uc_human(v, b));
	else printf(" %11llu", v >> unit);
}

int free_main(int argc, char **argv)
{
	char *m = uc_read_file("/proc/meminfo", NULL);
	unsigned long long total, fr, avail, buffers, cached, shared, sw_t, sw_f, sreclaim, used, bc;
	int c, tot = 0;

	while ((c = getopt(argc, argv, "bkmghtw")) != -1) {
		switch (c) {
		case 'b': unit = 0; break;
		case 'k': unit = 10; break;
		case 'm': unit = 20; break;
		case 'g': unit = 30; break;
		case 'h': human = 1; break;
		case 't': tot = 1; break;
		case 'w': break;
		default: return uc_usage();
		}
	}
	if (!m)
		uc_pdie("/proc/meminfo");
	total = field(m, "MemTotal:");
	fr = field(m, "MemFree:");
	avail = field(m, "MemAvailable:");
	buffers = field(m, "Buffers:");
	cached = field(m, "\nCached:");
	sreclaim = field(m, "SReclaimable:");
	shared = field(m, "Shmem:");
	sw_t = field(m, "SwapTotal:");
	sw_f = field(m, "SwapFree:");
	bc = buffers + cached + sreclaim;
	used = total - fr - bc;
	if (used > total) used = total - fr;
	if (!avail) avail = fr + bc;

	printf("%-7s %11s %11s %11s %11s %11s %11s\n", "", "total", "used", "free",
	       "shared", "buff/cache", "available");
	printf("%-7s", "Mem:");
	col(total); col(used); col(fr); col(shared); col(bc); col(avail);
	printf("\n%-7s", "Swap:");
	col(sw_t); col(sw_t - sw_f); col(sw_f);
	putchar('\n');
	if (tot) {
		printf("%-7s", "Total:");
		col(total + sw_t); col(used + sw_t - sw_f); col(fr + sw_f);
		putchar('\n');
	}
	return 0;
}
