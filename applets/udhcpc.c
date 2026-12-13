/* SPDX-License-Identifier: MIT */
/* udhcpc - DHCP client */
#include "libuc.h"
#include <arpa/inet.h>
#include <net/if.h>
#include <net/route.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdint.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <netpacket/packet.h>

//group:network
//summary:DHCP client: get an IPv4 address automatically
//applet:udhcpc udhcpc_main
//usage:[-i IFACE] [-fqnb] [-t N] [-T SECS] [-H NAME] [-s SCRIPT]
//usage:Get an address, netmask, router and DNS servers by DHCP and apply
//usage:them; then stay in the background to renew the lease.
//usage:  -i IFACE   interface (default eth0)
//usage:  -q         exit after obtaining a lease (no renewal)
//usage:  -f         stay in the foreground
//usage:  -n         exit with failure if no lease is obtained
//usage:  -b         go to the background if no lease yet, keep trying
//usage:  -t N       requests per attempt (default 3)   -T SECS  timeout (default 3)
//usage:  -H NAME    send NAME as host name (default: system host name)
//usage:  -s SCRIPT  run SCRIPT (deconfig|bound|renew|leasefail) instead of
//usage:             configuring the interface itself; it gets the variables
//usage:             interface ip subnet mask router dns domain lease broadcast mtu serverid
//usage:Without -s: sets address/netmask, default route, /etc/resolv.conf.
//example:udhcpc -i eth0
//example:udhcpc -i eth0 -q -n               # one-shot, fail if no server
//example:udhcpc -i wlan0 -b                 # don't block boot

/* packet layout sent/received on an AF_PACKET socket (no Ethernet header) */
struct ip4 { uint8_t vihl, tos; uint16_t len, id, frag; uint8_t ttl, proto; uint16_t csum; uint32_t src, dst; } __attribute__((packed));
struct udp4 { uint16_t sport, dport, len, csum; } __attribute__((packed));
struct dhcp {
	uint8_t op, htype, hlen, hops;
	uint32_t xid;
	uint16_t secs, flags;
	uint32_t ciaddr, yiaddr, siaddr, giaddr;
	uint8_t chaddr[16];
	char sname[64], file[128];
	uint32_t cookie;
	uint8_t opt[308];
} __attribute__((packed));
struct pkt { struct ip4 ip; struct udp4 udp; struct dhcp d; } __attribute__((packed));

enum { DISCOVER = 1, OFFER, REQUEST, DECLINE, ACK, NAK, RELEASE };

struct lease {
	uint32_t ip, server, mask, router, bcast;
	uint32_t dns[4];
	int ndns, mtu;
	unsigned long time;
	char domain[128];
};

static const char *ifname = "eth0", *script;
static char hostname[64];
static int ifindex, sock = -1;
static unsigned char mac[6];
static uint32_t xid;

static uint16_t csum(const void *p, size_t n)
{
	const uint16_t *w = p;
	uint32_t s = 0;
	for (; n > 1; n -= 2) s += *w++;
	if (n) s += *(const uint8_t *)w;
	s = (s >> 16) + (s & 0xffff);
	s += s >> 16;
	return (uint16_t)~s;
}

static const char *ipstr(uint32_t a)
{
	static char b[4][16];
	static int k;
	struct in_addr in = { a };
	k = (k + 1) % 4;
	snprintf(b[k], 16, "%s", inet_ntoa(in));
	return b[k];
}

static void iface_setup(void)
{
	struct ifreq ifr;
	int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
	struct sockaddr_ll ll;

	memset(&ifr, 0, sizeof(ifr));
	snprintf(ifr.ifr_name, IFNAMSIZ, "%s", ifname);
	if (ioctl(fd, SIOCGIFINDEX, &ifr) < 0)
		uc_pdie("%s", ifname);
	ifindex = ifr.ifr_ifindex;
	if (ioctl(fd, SIOCGIFHWADDR, &ifr) < 0)
		uc_pdie("%s: hardware address", ifname);
	memcpy(mac, ifr.ifr_hwaddr.sa_data, 6);
	if (ioctl(fd, SIOCGIFFLAGS, &ifr) == 0 && !(ifr.ifr_flags & IFF_UP)) {
		ifr.ifr_flags |= IFF_UP | IFF_RUNNING;
		if (ioctl(fd, SIOCSIFFLAGS, &ifr) < 0)
			uc_pdie("%s: up", ifname);
	}
	close(fd);

	sock = socket(AF_PACKET, SOCK_DGRAM | SOCK_CLOEXEC, htons(0x0800));
	if (sock < 0)
		uc_pdie("packet socket (are you root?)");
	memset(&ll, 0, sizeof(ll));
	ll.sll_family = AF_PACKET;
	ll.sll_protocol = htons(0x0800);
	ll.sll_ifindex = ifindex;
	if (bind(sock, (struct sockaddr *)&ll, sizeof(ll)) < 0)
		uc_pdie("bind %s", ifname);
}

static uint8_t *opt_add(uint8_t *p, uint8_t code, uint8_t len, const void *data)
{
	*p++ = code;
	*p++ = len;
	memcpy(p, data, len);
	return p + len;
}

static void send_msg(int type, uint32_t ciaddr, uint32_t req_ip, uint32_t server)
{
	struct pkt k;
	struct sockaddr_ll to;
	uint8_t *p, t = (uint8_t)type, cid[7];
	static const uint8_t params[] = { 1, 3, 6, 12, 15, 26, 28, 51, 54, 58, 59 };

	memset(&k, 0, sizeof(k));
	k.d.op = 1;
	k.d.htype = 1;
	k.d.hlen = 6;
	k.d.xid = xid;
	k.d.flags = htons(0x8000);   /* ask the server to broadcast replies */
	k.d.ciaddr = ciaddr;
	memcpy(k.d.chaddr, mac, 6);
	k.d.cookie = htonl(0x63825363);
	p = k.d.opt;
	p = opt_add(p, 53, 1, &t);
	cid[0] = 1;
	memcpy(cid + 1, mac, 6);
	p = opt_add(p, 61, 7, cid);
	if (req_ip) p = opt_add(p, 50, 4, &req_ip);
	if (server) p = opt_add(p, 54, 4, &server);
	if (*hostname) p = opt_add(p, 12, (uint8_t)strlen(hostname), hostname);
	p = opt_add(p, 55, sizeof(params), params);
	*p = 255;

	k.udp.sport = htons(68);
	k.udp.dport = htons(67);
	k.udp.len = htons(sizeof(k.udp) + sizeof(k.d));
	k.ip.vihl = 0x45;
	k.ip.ttl = 64;
	k.ip.proto = 17;
	k.ip.src = ciaddr;
	k.ip.dst = 0xffffffff;
	k.ip.len = htons(sizeof(k));
	k.ip.csum = csum(&k.ip, sizeof(k.ip));

	memset(&to, 0, sizeof(to));
	to.sll_family = AF_PACKET;
	to.sll_protocol = htons(0x0800);
	to.sll_ifindex = ifindex;
	to.sll_halen = 6;
	memset(to.sll_addr, 0xff, 6);
	if (sendto(sock, &k, sizeof(k), 0, (struct sockaddr *)&to, sizeof(to)) < 0)
		uc_pwarn("send");
}

/* wait for a reply of one of the wanted types; returns its type or 0 */
static int recv_msg(int ms, int want1, int want2, struct lease *L)
{
	unsigned char buf[2048];
	struct timespec t0, t;
	clock_gettime(CLOCK_MONOTONIC, &t0);
	for (;;) {
		struct pollfd pfd = { sock, POLLIN, 0 };
		long left;
		ssize_t n;
		struct ip4 *ip = (struct ip4 *)buf;
		struct udp4 *u;
		struct dhcp *d;
		uint8_t *o, *end;
		int type = 0;

		clock_gettime(CLOCK_MONOTONIC, &t);
		left = ms - ((t.tv_sec - t0.tv_sec) * 1000 + (t.tv_nsec - t0.tv_nsec) / 1000000);
		if (left <= 0 || poll(&pfd, 1, (int)left) <= 0)
			return 0;
		n = recv(sock, buf, sizeof(buf), 0);
		if (n < (ssize_t)(sizeof(*ip) + sizeof(*u) + 240) || ip->proto != 17)
			continue;
		u = (struct udp4 *)(buf + (ip->vihl & 15) * 4);
		if (u->dport != htons(68))
			continue;
		d = (struct dhcp *)(u + 1);
		if (d->op != 2 || d->xid != xid || d->cookie != htonl(0x63825363) ||
		    memcmp(d->chaddr, mac, 6))
			continue;
		memset(L, 0, sizeof(*L));
		L->ip = d->yiaddr;
		o = d->opt;
		end = buf + n;
		while (o < end && *o != 255) {
			uint8_t code = *o, len;
			if (code == 0) { o++; continue; }
			if (o + 2 > end || o + 2 + o[1] > end) break;
			len = o[1];
			o += 2;
			switch (code) {
			case 53: type = o[0]; break;
			case 54: if (len >= 4) memcpy(&L->server, o, 4); break;
			case 1: if (len >= 4) memcpy(&L->mask, o, 4); break;
			case 3: if (len >= 4) memcpy(&L->router, o, 4); break;
			case 28: if (len >= 4) memcpy(&L->bcast, o, 4); break;
			case 6: {
				int k;
				for (k = 0; k + 4 <= len && L->ndns < 4; k += 4)
					memcpy(&L->dns[L->ndns++], o + k, 4);
				break;
			}
			case 15: snprintf(L->domain, sizeof(L->domain), "%.*s", len, (char *)o); break;
			case 26: if (len >= 2) L->mtu = o[0] << 8 | o[1]; break;
			case 51: if (len >= 4) L->time = (unsigned long)o[0] << 24 | o[1] << 16 | o[2] << 8 | o[3]; break;
			}
			o += len;
		}
		if (type == want1 || type == want2)
			return type;
	}
}

/* ------------------------------------------------------------ applying */

static void set_addr(int fd, unsigned long req, uint32_t a)
{
	struct ifreq ifr;
	struct sockaddr_in *sin = (struct sockaddr_in *)&ifr.ifr_addr;
	memset(&ifr, 0, sizeof(ifr));
	snprintf(ifr.ifr_name, IFNAMSIZ, "%s", ifname);
	sin->sin_family = AF_INET;
	sin->sin_addr.s_addr = a;
	if (ioctl(fd, req, &ifr) < 0)
		uc_pwarn("%s: set address", ifname);
}

static int prefix_of(uint32_t mask)
{
	int n = 0;
	uint32_t m = ntohl(mask);
	while (m & 0x80000000u) { n++; m <<= 1; }
	return n;
}

static void run_script(const char *action, const struct lease *L)
{
	pid_t p;
	fflush(NULL);
	p = fork();
	if (p == 0) {
		char dns[80] = "";
		int k;
		setenv("interface", ifname, 1);
		if (L) {
			for (k = 0; k < L->ndns; k++)
				snprintf(dns + strlen(dns), sizeof(dns) - strlen(dns), "%s%s", k ? " " : "", ipstr(L->dns[k]));
			setenv("ip", ipstr(L->ip), 1);
			if (L->mask) {
				char m[16];
				setenv("subnet", ipstr(L->mask), 1);
				snprintf(m, sizeof(m), "%d", prefix_of(L->mask));
				setenv("mask", m, 1);
			}
			if (L->router) setenv("router", ipstr(L->router), 1);
			if (L->bcast) setenv("broadcast", ipstr(L->bcast), 1);
			if (L->server) setenv("serverid", ipstr(L->server), 1);
			if (*dns) setenv("dns", dns, 1);
			if (*L->domain) setenv("domain", L->domain, 1);
			if (L->time) { char b[24]; snprintf(b, sizeof(b), "%lu", L->time); setenv("lease", b, 1); }
			if (L->mtu) { char b[12]; snprintf(b, sizeof(b), "%d", L->mtu); setenv("mtu", b, 1); }
		}
		execl(script, script, action, (char *)NULL);
		_exit(127);
	}
	if (p > 0)
		uc_wait(p);
}

static void apply(const struct lease *L, int renew)
{
	int fd, k;
	FILE *f;
	struct rtentry rt;

	if (script) {
		run_script(renew ? "renew" : "bound", L);
		return;
	}
	fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
	set_addr(fd, SIOCSIFADDR, L->ip);
	if (L->mask)
		set_addr(fd, SIOCSIFNETMASK, L->mask);
	set_addr(fd, SIOCSIFBRDADDR, L->bcast ? L->bcast : (L->ip | ~L->mask));
	if (L->mtu >= 576) {
		struct ifreq ifr;
		snprintf(ifr.ifr_name, IFNAMSIZ, "%s", ifname);
		ifr.ifr_mtu = L->mtu;
		ioctl(fd, SIOCSIFMTU, &ifr);
	}
	if (L->router) {
		memset(&rt, 0, sizeof(rt));
		((struct sockaddr_in *)&rt.rt_dst)->sin_family = AF_INET;
		((struct sockaddr_in *)&rt.rt_genmask)->sin_family = AF_INET;
		((struct sockaddr_in *)&rt.rt_gateway)->sin_family = AF_INET;
		((struct sockaddr_in *)&rt.rt_gateway)->sin_addr.s_addr = L->router;
		rt.rt_flags = RTF_UP | RTF_GATEWAY;
		rt.rt_dev = (char *)ifname;
		if (ioctl(fd, SIOCADDRT, &rt) < 0 && errno != EEXIST)
			uc_pwarn("default route via %s", ipstr(L->router));
	}
	close(fd);
	if (L->ndns && (f = fopen("/etc/resolv.conf", "w"))) {
		fprintf(f, "# written by udhcpc (%s)\n", ifname);
		if (*L->domain) fprintf(f, "search %s\n", L->domain);
		for (k = 0; k < L->ndns; k++)
			fprintf(f, "nameserver %s\n", ipstr(L->dns[k]));
		fclose(f);
	}
}

/* ------------------------------------------------------------ protocol */

static int obtain(int tries, int timeout, struct lease *L)
{
	int i, r;
	struct lease offer;
	for (i = 0; i < tries; i++) {
		xid = (uint32_t)(getpid() ^ time(NULL) ^ (i << 16));
		send_msg(DISCOVER, 0, 0, 0);
		if (!recv_msg(timeout * 1000, OFFER, 0, &offer))
			continue;
		send_msg(REQUEST, 0, offer.ip, offer.server);
		r = recv_msg(timeout * 1000, ACK, NAK, L);
		if (r == ACK) {
			if (!L->server) L->server = offer.server;
			return 1;
		}
	}
	return 0;
}

static void daemonize(void)
{
	pid_t p = fork();
	int fd;
	if (p < 0) uc_pdie("fork");
	if (p > 0) exit(0);
	setsid();
	fd = open("/dev/null", O_RDWR);
	if (fd >= 0) { dup2(fd, 0); dup2(fd, 1); if (fd > 2) close(fd); }
}

int udhcpc_main(int argc, char **argv)
{
	int c, quit = 0, fg = 0, fail_exit = 0, bg = 0, tries = 3, timeout = 3;
	struct lease L;

	gethostname(hostname, sizeof(hostname) - 1);
	while ((c = getopt(argc, argv, "i:qfnbt:T:H:s:")) != -1) {
		switch (c) {
		case 'i': ifname = optarg; break;
		case 'q': quit = 1; break;
		case 'f': fg = 1; break;
		case 'n': fail_exit = 1; break;
		case 'b': bg = 1; break;
		case 't': tries = (int)uc_atoll(optarg); break;
		case 'T': timeout = (int)uc_atoll(optarg); break;
		case 'H': snprintf(hostname, sizeof(hostname), "%s", optarg); break;
		case 's': script = optarg; break;
		default: return uc_usage();
		}
	}
	if (!strcmp(hostname, "(none)")) hostname[0] = 0;
	iface_setup();
	if (script)
		run_script("deconfig", NULL);
	printf("udhcpc: sending discover on %s\n", ifname);
	fflush(stdout);
	while (!obtain(tries, timeout, &L)) {
		if (script) run_script("leasefail", NULL);
		if (fail_exit) {
			uc_warn("no lease on %s", ifname);
			return 1;
		}
		if (bg && !fg) {
			printf("udhcpc: no lease on %s yet, continuing in the background\n", ifname);
			daemonize();
			bg = 0;
		}
		uc_sleep(20);
	}
	for (;;) {
		unsigned long lease = L.time ? L.time : 3600, slept = 0;
		printf("udhcpc: lease of %s obtained from %s, lease time %lu\n",
		       ipstr(L.ip), ipstr(L.server), lease);
		fflush(stdout);
		apply(&L, 0);
		if (quit)
			return 0;
		if (!fg) {
			daemonize();
			fg = 1;
		}
		/* renew at 1/2 of the lease, retry until 7/8, then start over */
		for (;;) {
			struct lease N;
			unsigned long wait = slept == 0 ? lease / 2 : (lease - slept) / 4;
			if (wait < 10) wait = 10;
			uc_sleep((double)wait);
			slept += wait;
			xid = (uint32_t)(getpid() ^ time(NULL));
			send_msg(REQUEST, L.ip, 0, 0);
			if (recv_msg(timeout * 1000, ACK, NAK, &N) == ACK) {
				if (!N.server) N.server = L.server;
				L = N;
				lease = L.time ? L.time : 3600;
				slept = 0;
				apply(&L, 1);
				continue;
			}
			if (slept >= lease * 7 / 8)
				break;
		}
		while (!obtain(tries, timeout, &L))
			uc_sleep(20);
	}
}
