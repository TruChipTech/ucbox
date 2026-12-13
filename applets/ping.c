/* SPDX-License-Identifier: MIT */
/* ping - send ICMP echo requests */
#include "libuc.h"
#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/ip_icmp.h>
#include <poll.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/time.h>

//group:network
//summary:send ICMP echo requests to a host
//applet:ping ping_main
//usage:[-q] [-c COUNT] [-i SECS] [-W SECS] [-s SIZE] HOST
//usage:Send ICMP echo requests to HOST and report replies and round-trip
//usage:times. Uses unprivileged ICMP sockets when allowed, raw otherwise.
//usage:  -c COUNT  stop after COUNT requests     -i SECS  interval (default 1)
//usage:  -W SECS   wait for replies after the last request (default 2)
//usage:  -s SIZE   payload bytes (default 56)    -q       only the summary
//example:ping -c 3 10.0.2.2
//example:ping -i 0.2 -c 10 router.local

static volatile sig_atomic_t stop;
static void on_int(int s) { stop = 1; }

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

static double now_ms(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec * 1000.0 + t.tv_nsec / 1e6;
}

int ping_main(int argc, char **argv)
{
	int c, fd, raw = 0, quiet = 0, size = 56, one = 1;
	long count = -1, sent = 0, recvd = 0;
	double interval = 1, wait = 2, tmin = 1e9, tmax = 0, tsum = 0, next;
	struct addrinfo hints, *ai;
	struct sockaddr_in to;
	uint16_t ident = (uint16_t)getpid();
	unsigned char pkt[65536], buf[65536];
	char ip[INET_ADDRSTRLEN];

	while ((c = getopt(argc, argv, "qc:i:W:w:s:")) != -1) {
		switch (c) {
		case 'q': quiet = 1; break;
		case 'c': count = (long)uc_atoll(optarg); break;
		case 'i': if (uc_parse_duration(optarg, &interval) < 0) return uc_usage(); break;
		case 'W': case 'w': if (uc_parse_duration(optarg, &wait) < 0) return uc_usage(); break;
		case 's': size = (int)uc_atoll(optarg); if (size < 8 || size > 65000) uc_die("bad size"); break;
		default: return uc_usage();
		}
	}
	if (optind >= argc)
		return uc_usage();
	memset(&hints, 0, sizeof(hints));
	hints.ai_family = AF_INET;
	if (getaddrinfo(argv[optind], NULL, &hints, &ai) != 0)
		uc_die("unknown host '%s'", argv[optind]);
	to = *(struct sockaddr_in *)ai->ai_addr;
	freeaddrinfo(ai);
	inet_ntop(AF_INET, &to.sin_addr, ip, sizeof(ip));

	fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, IPPROTO_ICMP);
	if (fd < 0) {
		fd = socket(AF_INET, SOCK_RAW | SOCK_CLOEXEC, IPPROTO_ICMP);
		if (fd < 0)
			uc_pdie("socket (need root or net.ipv4.ping_group_range)");
		raw = 1;
	}
	setsockopt(fd, IPPROTO_IP, IP_RECVTTL, &one, sizeof(one));
	signal(SIGINT, on_int);
	printf("PING %s (%s): %d data bytes\n", argv[optind], ip, size);

	next = now_ms();
	for (;;) {
		double t = now_ms(), deadline;
		struct pollfd pfd;
		if (!stop && (count < 0 || sent < count) && t >= next) {
			struct icmphdr *h = (struct icmphdr *)pkt;
			double ts = now_ms();
			memset(pkt, 0, sizeof(struct icmphdr) + size);
			h->type = ICMP_ECHO;
			h->un.echo.id = htons(ident);
			h->un.echo.sequence = htons((uint16_t)sent);
			memcpy(pkt + sizeof(*h), &ts, sizeof(ts));
			h->checksum = csum(pkt, sizeof(*h) + size);
			if (sendto(fd, pkt, sizeof(*h) + size, 0, (struct sockaddr *)&to, sizeof(to)) < 0)
				uc_pwarn("sendto %s", ip);
			sent++;
			next += interval * 1000;
		}
		if (stop)
			break;
		deadline = (count >= 0 && sent >= count) ? next - interval * 1000 + wait * 1000 : next;
		if (count >= 0 && sent >= count && (recvd >= count || now_ms() >= deadline))
			break;
		pfd.fd = fd;
		pfd.events = POLLIN;
		t = deadline - now_ms();
		if (poll(&pfd, 1, t > 0 ? (int)t + 1 : 0) > 0) {
			struct msghdr mh;
			struct iovec iov = { buf, sizeof(buf) };
			char cbuf[128];
			struct cmsghdr *cm;
			struct sockaddr_in from;
			ssize_t n;
			int ttl = -1, off = 0;
			struct icmphdr *h;
			memset(&mh, 0, sizeof(mh));
			mh.msg_name = &from;
			mh.msg_namelen = sizeof(from);
			mh.msg_iov = &iov;
			mh.msg_iovlen = 1;
			mh.msg_control = cbuf;
			mh.msg_controllen = sizeof(cbuf);
			n = recvmsg(fd, &mh, 0);
			if (n <= 0)
				continue;
			for (cm = CMSG_FIRSTHDR(&mh); cm; cm = CMSG_NXTHDR(&mh, cm))
				if (cm->cmsg_level == IPPROTO_IP && cm->cmsg_type == IP_TTL)
					memcpy(&ttl, CMSG_DATA(cm), sizeof(int));
			if (raw) {
				off = (buf[0] & 0x0f) * 4;
				ttl = buf[8];
			}
			if (n < off + (ssize_t)sizeof(*h) + (ssize_t)sizeof(double))
				continue;
			h = (struct icmphdr *)(buf + off);
			if (h->type != ICMP_ECHOREPLY || (raw && ntohs(h->un.echo.id) != ident))
				continue;
			{
				double ts, rtt;
				memcpy(&ts, buf + off + sizeof(*h), sizeof(ts));
				rtt = now_ms() - ts;
				recvd++;
				tsum += rtt;
				if (rtt < tmin) tmin = rtt;
				if (rtt > tmax) tmax = rtt;
				if (!quiet)
					printf("%zd bytes from %s: seq=%u ttl=%d time=%.3f ms\n",
					       n - off, inet_ntoa(from.sin_addr), ntohs(h->un.echo.sequence),
					       ttl, rtt);
				fflush(stdout);
			}
		}
	}
	printf("\n--- %s ping statistics ---\n%ld packets transmitted, %ld received, %ld%% packet loss\n",
	       argv[optind], sent, recvd, sent ? (sent - recvd) * 100 / sent : 0);
	if (recvd)
		printf("round-trip min/avg/max = %.3f/%.3f/%.3f ms\n", tmin, tsum / recvd, tmax);
	return recvd ? 0 : 1;
}
