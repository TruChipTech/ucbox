/* SPDX-License-Identifier: MIT */
/* wget - download a file over HTTP */
#include "libuc.h"
#include <ctype.h>
#include <netdb.h>
#include <poll.h>
#include <sys/socket.h>

//group:network
//summary:download files over HTTP
//applet:wget wget_main
//usage:[-q] [-O FILE] [-T SECS] [-U AGENT] URL
//usage:Download URL (http:// only; redirects are followed) to a file
//usage:named after the URL, or index.html.
//usage:  -O FILE   save as FILE ("-" for standard output)
//usage:  -q        quiet               -T SECS  network timeout (default 30)
//usage:  -U AGENT  User-Agent header
//example:wget http://10.0.2.2:8000/file.txt
//example:wget -O - -q http://example.com/ | head

static int timeout_ms = 30000, quiet;

static int connect_to(const char *host, const char *port)
{
	struct addrinfo hints, *ai, *a;
	int fd = -1, r;
	memset(&hints, 0, sizeof(hints));
	hints.ai_socktype = SOCK_STREAM;
	if ((r = getaddrinfo(host, port, &hints, &ai)) != 0)
		uc_die("%s: %s", host, gai_strerror(r));
	for (a = ai; a; a = a->ai_next) {
		struct pollfd p;
		int err = 0;
		socklen_t el = sizeof(err);
		fd = socket(a->ai_family, a->ai_socktype | SOCK_CLOEXEC | SOCK_NONBLOCK, a->ai_protocol);
		if (fd < 0)
			continue;
		if (connect(fd, a->ai_addr, a->ai_addrlen) < 0 && errno != EINPROGRESS) {
			close(fd); fd = -1; continue;
		}
		p.fd = fd;
		p.events = POLLOUT;
		if (poll(&p, 1, timeout_ms) == 1 && getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el) == 0 && !err) {
			fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) & ~O_NONBLOCK);
			break;
		}
		close(fd);
		fd = -1;
		errno = err ? err : ETIMEDOUT;
	}
	freeaddrinfo(ai);
	if (fd < 0)
		uc_pdie("cannot connect to %s:%s", host, port);
	return fd;
}

static ssize_t rd(int fd, void *b, size_t n)
{
	struct pollfd p = { fd, POLLIN, 0 };
	int r = poll(&p, 1, timeout_ms);
	if (r == 0) { errno = ETIMEDOUT; return -1; }
	if (r < 0) return -1;
	return read(fd, b, n);
}

int wget_main(int argc, char **argv)
{
	int c, redirects = 0;
	const char *out = NULL, *agent = "ucbox-wget/" UC_VERSION;
	char *url;
	double secs;

	while ((c = getopt(argc, argv, "qO:T:U:")) != -1) {
		switch (c) {
		case 'q': quiet = 1; break;
		case 'O': out = optarg; break;
		case 'T':
			if (uc_parse_duration(optarg, &secs) < 0) return uc_usage();
			timeout_ms = (int)(secs * 1000);
			break;
		case 'U': agent = optarg; break;
		default: return uc_usage();
		}
	}
	if (optind >= argc)
		return uc_usage();
	url = xstrdup(argv[optind]);

	for (;;) {
		char host[256], port[8] = "80", *path, *p, *hdr, *body;
		char req[2048], buf[16384];
		size_t hl = 0, cap = 0;
		long long clen = -1, got = 0;
		int fd, status, ofd;
		ssize_t n;

		if (!strncmp(url, "https://", 8))
			uc_die("https is not supported (no TLS): %s", url);
		p = strncmp(url, "http://", 7) ? url : url + 7;
		path = strchr(p, '/');
		snprintf(host, sizeof(host), "%.*s", path ? (int)(path - p) : (int)strlen(p), p);
		if (!path) path = "/";
		if ((p = strrchr(host, ':')) && !strchr(host, ']')) {
			snprintf(port, sizeof(port), "%s", p + 1);
			*p = 0;
		}
		if (!quiet)
			fprintf(stderr, "Connecting to %s:%s\n", host, port);
		fd = connect_to(host, port);
		snprintf(req, sizeof(req),
			 "GET %s HTTP/1.0\r\nHost: %s%s%s\r\nUser-Agent: %s\r\nAccept: */*\r\nConnection: close\r\n\r\n",
			 path, host, strcmp(port, "80") ? ":" : "", strcmp(port, "80") ? port : "", agent);
		if (uc_write_all(fd, req, strlen(req)) < 0)
			uc_pdie("send");

		/* read the response header */
		hdr = NULL;
		body = NULL;
		while (!body) {
			if (hl + 4096 + 1 > cap) hdr = xrealloc(hdr, cap = cap * 2 + 8192);
			n = rd(fd, hdr + hl, cap - hl - 1);
			if (n <= 0) uc_die("%s: connection closed before the response header", host);
			hl += n;
			hdr[hl] = 0;
			body = strstr(hdr, "\r\n\r\n");
		}
		*body = 0;
		body += 4;
		if (sscanf(hdr, "HTTP/%*s %d", &status) != 1)
			uc_die("bad response from %s", host);
		for (p = hdr; (p = strchr(p, '\n')); ) {
			p++;
			if (!strncasecmp(p, "Content-Length:", 15)) clen = atoll(p + 15);
			if (!strncasecmp(p, "Location:", 9) && status >= 300 && status < 400) {
				char *l = p + 9, *e;
				while (*l == ' ') l++;
				e = l + strcspn(l, "\r\n");
				*e = 0;
				if (*l == '/') {
					char *nu = xasprintf("http://%s:%s%s", host, port, l);
					free(url); url = nu;
				} else {
					free(url); url = xstrdup(l);
				}
				*e = '\r';
			}
		}
		if (status >= 300 && status < 400 && status != 304) {
			close(fd);
			free(hdr);
			if (++redirects > 5) uc_die("too many redirects");
			if (!quiet) fprintf(stderr, "Redirected to %s\n", url);
			continue;
		}
		if (status != 200) {
			char *e = strchr(hdr, '\r');
			if (e) *e = 0;
			uc_die("server returned error: %s", hdr);
		}
		if (!out) {
			const char *b = strrchr(path, '/');
			char *q;
			b = b ? b + 1 : path;
			out = *b ? xstrdup(b) : "index.html";
			if ((q = strchr(out, '?'))) *q = 0;
		}
		if (!strcmp(out, "-")) {
			ofd = 1;
		} else {
			ofd = open(out, O_WRONLY | O_CREAT | O_TRUNC, 0644);
			if (ofd < 0) uc_pdie("%s", out);
			if (!quiet) fprintf(stderr, "Saving to '%s'\n", out);
		}
		if (hl - (body - hdr) > 0) {
			got = hl - (body - hdr);
			uc_write_all(ofd, body, got);
		}
		while ((n = rd(fd, buf, sizeof(buf))) > 0) {
			if (uc_write_all(ofd, buf, n) < 0) uc_pdie("write");
			got += n;
		}
		if (n < 0) uc_pdie("receive");
		close(fd);
		if (ofd != 1) close(ofd);
		if (clen >= 0 && got != clen)
			uc_die("incomplete download: %lld of %lld bytes", got, clen);
		if (!quiet && ofd != 1)
			fprintf(stderr, "'%s' saved (%lld bytes)\n", out, got);
		return 0;
	}
}
