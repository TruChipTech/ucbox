/* SPDX-License-Identifier: MIT */
/* getty - open a terminal, show /etc/issue and ask for a login name */
#include "libuc.h"
#include <ctype.h>
#include <signal.h>
#include <sys/ioctl.h>
#include <sys/utsname.h>
#include <termios.h>

//group:system
//summary:open a terminal and start login on it
//applet:getty getty_main
//usage:[-L] [-n] [-l PROG] [-f ISSUE] BAUD TTY [TERM]
//usage:Set up terminal TTY (e.g. ttyS0, tty1, console), print /etc/issue,
//usage:ask for a login name and run login. BAUD and TTY may be in either
//usage:order; BAUD 0 keeps the current speed.
//usage:  -L        local line: ignore modem control (carrier detect)
//usage:  -n        don't ask for a name, run PROG directly
//usage:  -l PROG   login program (default /bin/login)
//usage:  -f ISSUE  issue file (default /etc/issue)
//usage:Issue escapes: \n host  \l tty  \s system  \r release  \m machine
//usage:  \d date  \t time  \\ backslash
//example:/sbin/getty -L 115200 ttyS0 vt100     # in /etc/inittab
//example:/sbin/getty 0 console

static speed_t baud_of(long b)
{
	static const struct { long b; speed_t s; } t[] = {
		{9600, B9600}, {19200, B19200}, {38400, B38400}, {57600, B57600},
		{115200, B115200}, {230400, B230400}, {460800, B460800}, {921600, B921600},
		{4800, B4800}, {2400, B2400}, {1200, B1200},
	};
	size_t i;
	for (i = 0; i < ARRAY_SIZE(t); i++)
		if (t[i].b == b) return t[i].s;
	uc_die("unsupported speed %ld", b);
}

static void issue(const char *file, const char *tty)
{
	FILE *f = fopen(file, "r");
	struct utsname u;
	int c;
	char host[256] = "";
	time_t now = time(NULL);
	struct tm tm;
	char b[64];

	if (!f) return;
	uname(&u);
	gethostname(host, sizeof(host) - 1);
	localtime_r(&now, &tm);
	while ((c = getc(f)) != EOF) {
		if (c != '\\') { putchar(c); continue; }
		switch (c = getc(f)) {
		case 'n': fputs(host, stdout); break;
		case 'l': fputs(tty, stdout); break;
		case 's': fputs(u.sysname, stdout); break;
		case 'r': fputs(u.release, stdout); break;
		case 'v': fputs(u.version, stdout); break;
		case 'm': fputs(u.machine, stdout); break;
		case 'd': strftime(b, sizeof(b), "%a %b %e %Y", &tm); fputs(b, stdout); break;
		case 't': strftime(b, sizeof(b), "%H:%M:%S", &tm); fputs(b, stdout); break;
		case EOF: break;
		default: putchar(c);
		}
	}
	fclose(f);
}

int getty_main(int argc, char **argv)
{
	int c, local = 0, noname = 0, fd, i;
	const char *prog = "/bin/login", *ifile = "/etc/issue", *tty = NULL, *term = NULL;
	long baud = 0;
	char path[64], name[64];
	struct termios t;

	while ((c = getopt(argc, argv, "Lnl:f:ht:I:")) != -1) {
		switch (c) {
		case 'L': local = 1; break;
		case 'n': noname = 1; break;
		case 'l': prog = optarg; break;
		case 'f': ifile = optarg; break;
		case 'h': case 't': case 'I': break;
		default: return uc_usage();
		}
	}
	for (i = optind; i < argc; i++) {
		if (isdigit((unsigned char)argv[i][0]) && !tty && !baud && strspn(argv[i], "0123456789,") == strlen(argv[i]))
			baud = atol(argv[i]) ? atol(argv[i]) : -1;
		else if (!tty) tty = argv[i];
		else term = argv[i];
	}
	if (!tty)
		return uc_usage();
	snprintf(path, sizeof(path), tty[0] == '/' ? "%s" : "/dev/%s", tty);

	setsid();
	fd = open(path, O_RDWR | O_NOCTTY);
	if (fd < 0)
		uc_pdie("%s", path);
	if (ioctl(fd, TIOCSCTTY, 1) < 0) { /* already ours, or console */ }
	for (i = 0; i < 3; i++)
		dup2(fd, i);
	if (fd > 2)
		close(fd);
	signal(SIGHUP, SIG_DFL);
	if (tcgetattr(0, &t) == 0) {
		if (baud > 0) {
			cfsetispeed(&t, baud_of(baud));
			cfsetospeed(&t, baud_of(baud));
		}
		t.c_cflag |= CS8 | CREAD | HUPCL | (local ? CLOCAL : 0);
		t.c_iflag = ICRNL | IXON | BRKINT;
		t.c_oflag = OPOST | ONLCR;
		t.c_lflag = ICANON | ISIG | ECHO | ECHOE | ECHOK | IEXTEN;
		t.c_cc[VINTR] = 3; t.c_cc[VQUIT] = 28; t.c_cc[VERASE] = 127;
		t.c_cc[VKILL] = 21; t.c_cc[VEOF] = 4; t.c_cc[VMIN] = 1; t.c_cc[VTIME] = 0;
		tcsetattr(0, TCSAFLUSH, &t);
	}
	setenv("TERM", term ? term : "vt102", 1);

	if (noname) {
		execl(prog, prog, (char *)NULL);
		uc_pdie("%s", prog);
	}
	for (;;) {
		char host[256] = "ucbox";
		ssize_t n;
		putchar('\n');
		issue(ifile, tty);
		gethostname(host, sizeof(host) - 1);
		printf("%s login: ", host);
		fflush(stdout);
		n = read(0, name, sizeof(name) - 1);
		if (n <= 0)
			return 1;
		name[n] = 0;
		name[strcspn(name, "\r\n")] = 0;
		if (name[0] && name[0] != '-' && strspn(name, "abcdefghijklmnopqrstuvwxyz"
		    "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-") == strlen(name))
			break;
	}
	execl(prog, prog, "--", name, (char *)NULL);
	uc_pdie("%s", prog);
}
