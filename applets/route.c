/* SPDX-License-Identifier: MIT */
/* route - show and change the IPv4 routing table */
#include "libuc.h"
#include <arpa/inet.h>
#include <net/route.h>
#include <netinet/in.h>
#include <sys/ioctl.h>
#include <sys/socket.h>

//group:network
//summary:show and change the IPv4 routing table
//applet:route route_main
//usage:[-n] | add|del [-net|-host] TARGET[/PREFIX] [netmask MASK] [gw GW] [metric N] [dev IFACE]
//usage:Show the kernel routing table, or add/delete a route.
//usage:TARGET may be "default" (0.0.0.0/0).
//usage:  -n  numeric output (no "default" / "*")
//example:route -n
//example:route add default gw 192.168.1.1
//example:route add -net 10.8.0.0/16 gw 10.0.0.1 dev eth0
//example:route del default

static void fill(struct sockaddr *sa, const char *s)
{
	struct sockaddr_in *sin = (struct sockaddr_in *)sa;
	memset(sin, 0, sizeof(*sin));
	sin->sin_family = AF_INET;
	if (strcmp(s, "default") && inet_aton(s, &sin->sin_addr) == 0)
		uc_die("invalid address '%s'", s);
}

static int show(int numeric)
{
	FILE *f = fopen("/proc/net/route", "r");
	char line[256];
	if (!f)
		uc_pdie("/proc/net/route");
	puts("Kernel IP routing table");
	printf("%-15s %-15s %-15s %-5s %-6s %-6s %s\n", "Destination", "Gateway",
	       "Genmask", "Flags", "Metric", "Ref", "Iface");
	if (!fgets(line, sizeof(line), f)) { fclose(f); return 0; }   /* header */
	while (fgets(line, sizeof(line), f)) {
		char dev[32], fs[8] = "", d[16], g[16], m[16];
		unsigned dst, gw, flags, ref, use, metric, mask;
		struct in_addr a;
		int k = 0;
		if (sscanf(line, "%31s %x %x %x %u %u %u %x", dev, &dst, &gw, &flags,
			   &ref, &use, &metric, &mask) != 8)
			continue;
		if (flags & RTF_UP) fs[k++] = 'U';
		if (flags & RTF_GATEWAY) fs[k++] = 'G';
		if (flags & RTF_HOST) fs[k++] = 'H';
		if (flags & RTF_REJECT) fs[k++] = '!';
		a.s_addr = dst; snprintf(d, sizeof(d), "%s", (!numeric && !dst) ? "default" : inet_ntoa(a));
		a.s_addr = gw;  snprintf(g, sizeof(g), "%s", (!numeric && !gw) ? "*" : inet_ntoa(a));
		a.s_addr = mask; snprintf(m, sizeof(m), "%s", inet_ntoa(a));
		printf("%-15s %-15s %-15s %-5s %-6u %-6u %s\n", d, g, m, fs, metric, ref, dev);
	}
	fclose(f);
	return 0;
}

int route_main(int argc, char **argv)
{
	struct rtentry rt;
	int i, add, host = 0, fd;
	char target[64], *slash;
	char dev[32] = "";

	if (argc < 2) return show(0);
	if (!strcmp(argv[1], "-n")) return show(1);
	if (!strcmp(argv[1], "add")) add = 1;
	else if (!strcmp(argv[1], "del")) add = 0;
	else return uc_usage();
	i = 2;
	if (i < argc && (!strcmp(argv[i], "-net") || !strcmp(argv[i], "-host")))
		host = argv[i++][1] == 'h';
	if (i >= argc)
		return uc_usage();
	memset(&rt, 0, sizeof(rt));
	snprintf(target, sizeof(target), "%s", argv[i++]);
	slash = strchr(target, '/');
	if (slash) *slash++ = 0;
	fill(&rt.rt_dst, target);
	fill(&rt.rt_genmask, "0.0.0.0");
	if (slash) {
		int p = atoi(slash);
		((struct sockaddr_in *)&rt.rt_genmask)->sin_addr.s_addr =
			p ? htonl(0xffffffffu << (32 - p)) : 0;
	} else if (host) {
		fill(&rt.rt_genmask, "255.255.255.255");
	}
	rt.rt_flags = RTF_UP | (host ? RTF_HOST : 0);
	for (; i < argc; i++) {
		if (!strcmp(argv[i], "gw") && i + 1 < argc) {
			fill(&rt.rt_gateway, argv[++i]);
			rt.rt_flags |= RTF_GATEWAY;
		} else if (!strcmp(argv[i], "netmask") && i + 1 < argc) {
			fill(&rt.rt_genmask, argv[++i]);
		} else if (!strcmp(argv[i], "metric") && i + 1 < argc) {
			rt.rt_metric = (short)(uc_atoll(argv[++i]) + 1);
		} else if (!strcmp(argv[i], "dev") && i + 1 < argc) {
			snprintf(dev, sizeof(dev), "%s", argv[++i]);
			rt.rt_dev = dev;
		} else {
			return uc_usage();
		}
	}
	fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
	if (fd < 0 || ioctl(fd, add ? SIOCADDRT : SIOCDELRT, &rt) < 0)
		uc_pdie("route %s %s", add ? "add" : "del", target);
	return 0;
}
