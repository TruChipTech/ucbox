/* SPDX-License-Identifier: MIT */
/* ifconfig - show and configure network interfaces */
#include "libuc.h"
#include <ctype.h>
#include <arpa/inet.h>
#include <net/if.h>
#include <net/if_arp.h>
#include <netinet/in.h>
#include <sys/ioctl.h>
#include <sys/socket.h>

//group:network
//summary:show and configure network interfaces
//applet:ifconfig ifconfig_main
//usage:[-a] [IFACE [ADDR[/PREFIX]] [netmask MASK] [broadcast ADDR] [mtu N] [hw ether MAC] [up|down]]
//usage:Show network interfaces (active ones; all with -a or a name), or
//usage:configure one. Setting an address also brings the interface up.
//usage:  -a  show interfaces that are down too
//example:ifconfig                          # active interfaces
//example:ifconfig eth0 192.168.1.10/24 up
//example:ifconfig eth0 down
//example:ifconfig lo 127.0.0.1 up

static int sock;

static int ioc(unsigned long req, struct ifreq *ifr, const char *name)
{
	snprintf(ifr->ifr_name, IFNAMSIZ, "%s", name);
	return ioctl(sock, req, ifr);
}

static const char *ip_of(struct sockaddr *sa)
{
	return inet_ntoa(((struct sockaddr_in *)sa)->sin_addr);
}

static int set_ip(unsigned long req, const char *name, const char *addr)
{
	struct ifreq ifr;
	struct sockaddr_in *sin = (struct sockaddr_in *)&ifr.ifr_addr;
	memset(&ifr, 0, sizeof(ifr));
	sin->sin_family = AF_INET;
	if (inet_aton(addr, &sin->sin_addr) == 0)
		uc_die("invalid address '%s'", addr);
	if (ioc(req, &ifr, name) < 0)
		uc_pdie("%s: %s", name, addr);
	return 0;
}

static void stats(const char *name, unsigned long long *v)
{
	FILE *f = fopen("/proc/net/dev", "r");
	char line[512];
	memset(v, 0, sizeof(unsigned long long) * 4);
	if (!f)
		return;
	while (fgets(line, sizeof(line), f)) {
		char *c = strchr(line, ':'), *n = line;
		while (*n == ' ') n++;
		if (!c || (size_t)(c - n) != strlen(name) || strncmp(n, name, c - n))
			continue;
		/* rx bytes, rx packets ... (8 fields) tx bytes, tx packets */
		sscanf(c + 1, "%llu %llu %*u %*u %*u %*u %*u %*u %llu %llu",
		       &v[0], &v[1], &v[2], &v[3]);
	}
	fclose(f);
}

static void show(const char *name, int all)
{
	struct ifreq ifr;
	short flags;
	unsigned long long st[4];
	char h1[16], h2[16];
	FILE *f;
	char line[256];
	static const struct { short f; const char *n; } fl[] = {
		{IFF_UP, "UP"}, {IFF_BROADCAST, "BROADCAST"}, {IFF_LOOPBACK, "LOOPBACK"},
		{IFF_POINTOPOINT, "POINTOPOINT"}, {IFF_RUNNING, "RUNNING"},
		{IFF_NOARP, "NOARP"}, {IFF_PROMISC, "PROMISC"}, {IFF_MULTICAST, "MULTICAST"},
	};
	size_t i;

	if (ioc(SIOCGIFFLAGS, &ifr, name) < 0) {
		uc_pwarn("%s", name);
		return;
	}
	flags = ifr.ifr_flags;
	if (!all && !(flags & IFF_UP))
		return;
	printf("%-10s", name);
	if (ioc(SIOCGIFHWADDR, &ifr, name) == 0) {
		unsigned char *m = (unsigned char *)ifr.ifr_hwaddr.sa_data;
		if (ifr.ifr_hwaddr.sa_family == ARPHRD_LOOPBACK)
			printf("Link encap:Local Loopback");
		else if (ifr.ifr_hwaddr.sa_family == ARPHRD_ETHER)
			printf("Link encap:Ethernet  HWaddr %02x:%02x:%02x:%02x:%02x:%02x",
			       m[0], m[1], m[2], m[3], m[4], m[5]);
		else
			printf("Link encap:UNSPEC");
	}
	putchar('\n');
	if (ioc(SIOCGIFADDR, &ifr, name) == 0) {
		printf("          inet addr:%s", ip_of(&ifr.ifr_addr));
		if ((flags & IFF_BROADCAST) && ioc(SIOCGIFBRDADDR, &ifr, name) == 0)
			printf("  Bcast:%s", ip_of(&ifr.ifr_broadaddr));
		if (ioc(SIOCGIFNETMASK, &ifr, name) == 0)
			printf("  Mask:%s", ip_of(&ifr.ifr_netmask));
		putchar('\n');
	}
	/* IPv6 addresses: /proc/net/if_inet6 "ADDR IDX PREFIX SCOPE FLAGS NAME" */
	if ((f = fopen("/proc/net/if_inet6", "r"))) {
		while (fgets(line, sizeof(line), f)) {
			char hex[33], dev[IFNAMSIZ + 1];
			unsigned idx, plen, scope, fl6;
			unsigned char a[16];
			char out[INET6_ADDRSTRLEN];
			int k;
			if (sscanf(line, "%32s %x %x %x %x %16s", hex, &idx, &plen, &scope, &fl6, dev) != 6 ||
			    strcmp(dev, name))
				continue;
			for (k = 0; k < 16; k++)
				sscanf(hex + 2 * k, "%2hhx", &a[k]);
			inet_ntop(AF_INET6, a, out, sizeof(out));
			printf("          inet6 addr: %s/%u Scope:%s\n", out, plen,
			       scope == 0x20 ? "Link" : scope == 0x10 ? "Host" : "Global");
		}
		fclose(f);
	}
	printf("          ");
	for (i = 0; i < ARRAY_SIZE(fl); i++)
		if (flags & fl[i].f)
			printf("%s ", fl[i].n);
	if (ioc(SIOCGIFMTU, &ifr, name) == 0)
		printf(" MTU:%d", ifr.ifr_mtu);
	putchar('\n');
	stats(name, st);
	printf("          RX packets:%llu bytes:%llu (%s)  TX packets:%llu bytes:%llu (%s)\n\n",
	       st[1], st[0], uc_human(st[0], h1), st[3], st[2], uc_human(st[2], h2));
}

static void set_flags(const char *name, short on, short off)
{
	struct ifreq ifr;
	if (ioc(SIOCGIFFLAGS, &ifr, name) < 0)
		uc_pdie("%s", name);
	ifr.ifr_flags = (ifr.ifr_flags | on) & ~off;
	if (ioc(SIOCSIFFLAGS, &ifr, name) < 0)
		uc_pdie("%s", name);
}

int ifconfig_main(int argc, char **argv)
{
	int all = 0, i;
	const char *name;

	if (argc > 1 && !strcmp(argv[1], "-a")) {
		all = 1;
		argv++;
		argc--;
	}
	sock = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
	if (sock < 0)
		uc_pdie("socket");
	if (argc < 2) {
		/* every interface the kernel lists, in /proc/net/dev order */
		FILE *f = fopen("/proc/net/dev", "r");
		char line[512];
		if (!f)
			uc_pdie("/proc/net/dev");
		while (fgets(line, sizeof(line), f)) {
			char *c = strchr(line, ':'), *n = line;
			if (!c) continue;
			*c = 0;
			while (*n == ' ') n++;
			show(n, all);
		}
		fclose(f);
		return 0;
	}
	name = argv[1];
	if (argc == 2) {
		show(name, 1);
		return 0;
	}
	for (i = 2; i < argc; i++) {
		const char *a = argv[i];
		if (!strcmp(a, "up")) set_flags(name, IFF_UP | IFF_RUNNING, 0);
		else if (!strcmp(a, "down")) set_flags(name, 0, IFF_UP);
		else if (!strcmp(a, "netmask") && i + 1 < argc) set_ip(SIOCSIFNETMASK, name, argv[++i]);
		else if (!strcmp(a, "broadcast") && i + 1 < argc) {
			set_ip(SIOCSIFBRDADDR, name, argv[++i]);
			set_flags(name, IFF_BROADCAST, 0);
		} else if (!strcmp(a, "mtu") && i + 1 < argc) {
			struct ifreq ifr;
			ifr.ifr_mtu = (int)uc_atoll(argv[++i]);
			if (ioc(SIOCSIFMTU, &ifr, name) < 0) uc_pdie("%s: mtu", name);
		} else if (!strcmp(a, "hw") && i + 2 < argc && !strcmp(argv[i + 1], "ether")) {
			struct ifreq ifr;
			unsigned m[6];
			int k;
			if (sscanf(argv[i + 2], "%x:%x:%x:%x:%x:%x", &m[0], &m[1], &m[2], &m[3], &m[4], &m[5]) != 6)
				uc_die("invalid MAC '%s'", argv[i + 2]);
			memset(&ifr, 0, sizeof(ifr));
			ifr.ifr_hwaddr.sa_family = ARPHRD_ETHER;
			for (k = 0; k < 6; k++) ifr.ifr_hwaddr.sa_data[k] = (char)m[k];
			if (ioc(SIOCSIFHWADDR, &ifr, name) < 0) uc_pdie("%s: hw ether", name);
			i += 2;
		} else if (isdigit((unsigned char)a[0])) {
			char addr[64], *slash;
			snprintf(addr, sizeof(addr), "%s", a);
			slash = strchr(addr, '/');
			if (slash) *slash++ = 0;
			set_ip(SIOCSIFADDR, name, addr);
			if (slash) {
				int p = atoi(slash);
				struct in_addr m;
				if (p < 0 || p > 32) uc_die("invalid prefix '/%s'", slash);
				m.s_addr = p ? htonl(0xffffffffu << (32 - p)) : 0;
				set_ip(SIOCSIFNETMASK, name, inet_ntoa(m));
			}
			set_flags(name, IFF_UP | IFF_RUNNING, 0);
		} else {
			return uc_usage();
		}
	}
	return 0;
}
