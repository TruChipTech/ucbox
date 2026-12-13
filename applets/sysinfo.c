/* SPDX-License-Identifier: MIT */
/* sysinfo - one-screen system overview */
#include "libuc.h"
#include <sys/utsname.h>
#include <sys/statvfs.h>
#include <dirent.h>
#include <ifaddrs.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <net/if.h>

//group:system
//summary:one-screen system overview
//applet:sysinfo sysinfo_main
//usage:[-j] [PATH]...
//usage:Show a one-screen overview: host, OS, kernel, uptime, load, CPU,
//usage:memory, swap, disk usage (of / and PATHs), processes and IPs.
//usage:  -j  machine-readable JSON output
//example:sysinfo
//example:sysinfo /home /data
//example:sysinfo -j | grep Memory

static int json, color, first_field = 1;

static unsigned long long meminfo(const char *m, const char *key)
{
	const char *p = m ? strstr(m, key) : NULL;
	return p ? strtoull(p + strlen(key), NULL, 10) * 1024 : 0;
}

static void jstr(const char *s)
{
	putchar('"');
	for (; *s; s++) {
		if (*s == '"' || *s == '\\') { putchar('\\'); putchar(*s); }
		else if ((unsigned char)*s < 32) printf("\\u%04x", *s);
		else putchar(*s);
	}
	putchar('"');
}

static void field(const char *key, const char *fmt, ...)
{
	char buf[1024];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(buf, sizeof(buf), fmt, ap);
	va_end(ap);
	if (json) {
		printf("%s\n  ", first_field ? "{" : ",");
		jstr(key);
		fputs(": ", stdout);
		jstr(buf);
	} else if (color) {
		printf("\033[1;36m%-11s\033[0m %s\n", key, buf);
	} else {
		printf("%-11s %s\n", key, buf);
	}
	first_field = 0;
}

static void usage_field(const char *key, unsigned long long used, unsigned long long total)
{
	char a[16], b[16], bar[64];
	int pct = total ? (int)(used * 100 / total) : 0, i, n = pct / 5;
	if (json) {
		printf("%s\n  ", first_field ? "{" : ",");
		jstr(key);
		printf(": {\"used\": %llu, \"total\": %llu, \"percent\": %d}", used, total, pct);
		first_field = 0;
		return;
	}
	for (i = 0; i < 20; i++)
		bar[i] = i < n ? '#' : '.';
	bar[20] = 0;
	if (color) {
		const char *c = pct >= 90 ? "\033[31m" : pct >= 70 ? "\033[33m" : "\033[32m";
		field(key, "%6s / %-6s %3d%%  %s[%.*s\033[2m%s\033[0m%s]", uc_human(used, a),
		      uc_human(total, b), pct, c, n, bar, bar + n, c);
	} else {
		field(key, "%6s / %-6s %3d%%  [%s]", uc_human(used, a), uc_human(total, b), pct, bar);
	}
}

static void disk(const char *path)
{
	struct statvfs s;
	char key[64];
	if (statvfs(path, &s) < 0 || !s.f_blocks)
		return;
	snprintf(key, sizeof(key), "Disk %s", path);
	usage_field(key, (unsigned long long)(s.f_blocks - s.f_bfree) * s.f_frsize,
		    (unsigned long long)(s.f_blocks - s.f_bfree + s.f_bavail) * s.f_frsize);
}

int sysinfo_main(int argc, char **argv)
{
	struct utsname u;
	char *os, *m, *cpu, *la, line[256] = "unknown", ips[1024] = "";
	unsigned long long mt, ma, st, sf;
	long secs, ncpu, nproc = 0;
	int c;
	DIR *d;
	struct dirent *de;
	struct ifaddrs *ifa, *i;

	while ((c = getopt(argc, argv, "j")) != -1) {
		if (c == 'j') json = 1;
		else return uc_usage();
	}
	color = !json && uc_use_color(1);
	uname(&u);
	field("Host", "%s", u.nodename);

	os = uc_read_file("/etc/os-release", NULL);
	if (os) {
		char *p = strstr(os, "PRETTY_NAME=");
		if (p) {
			p += 12;
			if (*p == '"') p++;
			snprintf(line, sizeof(line), "%.*s", (int)strcspn(p, "\"\n"), p);
		}
		free(os);
	}
	field("OS", "%s", line);
	field("Kernel", "%s %s %s", u.sysname, u.release, u.machine);

	m = uc_read_file("/proc/uptime", NULL);
	secs = m ? (long)strtod(m, NULL) : 0;
	free(m);
	field("Uptime", "%ldd %ldh %ldm", secs / 86400, secs / 3600 % 24, secs / 60 % 60);

	ncpu = sysconf(_SC_NPROCESSORS_ONLN);
	la = uc_read_file("/proc/loadavg", NULL);
	if (la) {
		la[strcspn(la, "\n")] = 0;
		*strrchr(la, ' ') = 0;
		*strrchr(la, ' ') = 0;
		field("Load", "%s  (%ld CPU%s)", la, ncpu, ncpu == 1 ? "" : "s");
		free(la);
	}

	cpu = uc_read_file("/proc/cpuinfo", NULL);
	if (cpu) {
		char *p = strstr(cpu, "model name");
		if (!p) p = strstr(cpu, "Hardware");
		if (!p) p = strstr(cpu, "cpu model");
		if (p && (p = strchr(p, ':'))) {
			p += 2;
			field("CPU", "%.*s", (int)strcspn(p, "\n"), p);
		}
		free(cpu);
	}

	m = uc_read_file("/proc/meminfo", NULL);
	mt = meminfo(m, "MemTotal:");
	ma = meminfo(m, "MemAvailable:");
	if (!ma) ma = meminfo(m, "MemFree:");
	st = meminfo(m, "SwapTotal:");
	sf = meminfo(m, "SwapFree:");
	free(m);
	usage_field("Memory", mt - ma, mt);
	if (st)
		usage_field("Swap", st - sf, st);
	disk("/");
	for (; optind < argc; optind++)
		disk(argv[optind]);

	if ((d = opendir("/proc"))) {
		while ((de = readdir(d)))
			if (de->d_name[0] >= '0' && de->d_name[0] <= '9') nproc++;
		closedir(d);
	}
	field("Processes", "%ld", nproc);

	if (getifaddrs(&ifa) == 0) {
		size_t l = 0;
		for (i = ifa; i; i = i->ifa_next) {
			char a[INET6_ADDRSTRLEN];
			if (!i->ifa_addr || (i->ifa_flags & IFF_LOOPBACK) || !(i->ifa_flags & IFF_UP))
				continue;
			if (i->ifa_addr->sa_family == AF_INET)
				inet_ntop(AF_INET, &((struct sockaddr_in *)i->ifa_addr)->sin_addr, a, sizeof(a));
			else
				continue;
			if (l < sizeof(ips) - 64)
				l += snprintf(ips + l, sizeof(ips) - l, "%s%s %s", l ? ", " : "", i->ifa_name, a);
		}
		freeifaddrs(ifa);
	}
	field("IPv4", "%s", *ips ? ips : "none");
	if (json)
		puts("\n}");
	return 0;
}
