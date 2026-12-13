/* SPDX-License-Identifier: MIT */
/* tail - output the last part of files */
#include "libuc.h"

//group:text
//summary:print the last lines, follow files
//applet:tail tail_main
//usage:[-n [+]LINES | -c [+]BYTES | -LINES] [-fqv] [-s SECS] [FILE]...
//usage:Print the last 10 lines of each FILE (or stdin).
//usage:  -n N   last N lines; +N starts at line N
//usage:  -c N   last N bytes; +N starts at byte N
//usage:  -f     keep reading as the file grows (handles truncation)
//usage:  -s S   with -f, poll every S seconds (default 1)
//usage:  -q/-v  never/always print file name headers
//example:tail -n 20 log
//example:tail -f /var/log/messages
//example:tail -n +2 data.csv              # skip header

static int out_tail(FILE *f, unsigned long long n, int bytes, int from)
{
	char **ring;
	char *line = NULL;
	size_t cap = 0;
	ssize_t len;
	unsigned long long k = 0, i;
	int ch;

	if (from) { /* +N: skip N-1 units then copy the rest */
		while (k + 1 < n && (ch = getc(f)) != EOF)
			if (bytes || ch == '\n')
				k++;
		while ((ch = getc(f)) != EOF)
			putchar(ch);
		return 0;
	}
	if (!n)
		return 0;
	if (bytes) {
		struct stat st;
		char *buf;
		unsigned long long pos = 0, total = 0;
		if (fstat(fileno(f), &st) == 0 && S_ISREG(st.st_mode)) {
			if ((unsigned long long)st.st_size > n)
				fseeko(f, st.st_size - n, SEEK_SET);
			while ((ch = getc(f)) != EOF)
				putchar(ch);
			return 0;
		}
		buf = xmalloc(n);
		while ((ch = getc(f)) != EOF) {
			buf[pos] = ch;
			pos = (pos + 1) % n;
			total++;
		}
		if (total < n) pos = 0;
		for (i = 0; i < (total < n ? total : n); i++)
			putchar(buf[(pos + i) % n]);
		free(buf);
		return 0;
	}
	ring = xzalloc(sizeof(char *) * n);
	while ((len = getline(&line, &cap, f)) > 0) {
		free(ring[k % n]);
		ring[k % n] = line;
		line = NULL;
		cap = 0;
		k++;
	}
	for (i = k > n ? k - n : 0; i < k; i++) {
		fputs(ring[i % n], stdout);
		free(ring[i % n]);
	}
	free(ring);
	free(line);
	return 0;
}

int tail_main(int argc, char **argv)
{
	unsigned long long n = 10;
	int c, bytes = 0, follow = 0, quiet = 0, verbose = 0, from = 0, rc = 0, i, nf;
	double interval = 1;
	char **files;
	const char *arg;

	if (argc > 1 && argv[1][0] == '-' && argv[1][1] >= '0' && argv[1][1] <= '9') {
		n = uc_atosize(argv[1] + 1);
		argv[1] = argv[0];      /* drop the -N argument */
		argv++;
		argc--;
	}
	while ((c = getopt(argc, argv, "n:c:fFqvs:")) != -1) {
		switch (c) {
		case 'n': case 'c':
			arg = optarg;
			from = *arg == '+';
			if (*arg == '+' || *arg == '-') arg++;
			n = uc_atosize(arg);
			bytes = c == 'c';
			break;
		case 'f': case 'F': follow = 1; break;
		case 'q': quiet = 1; break;
		case 'v': verbose = 1; break;
		case 's':
			if (uc_parse_duration(optarg, &interval) < 0) return uc_usage();
			break;
		default: return uc_usage();
		}
	}
	nf = argc - optind;
	files = uc_args(nf, argv + optind);
	for (i = 0; files[i]; i++) {
		FILE *f = uc_fopen_read(files[i]);
		if (!f) { rc = 1; continue; }
		if (verbose || (nf > 1 && !quiet))
			printf("%s==> %s <==\n", i ? "\n" : "", strcmp(files[i], "-") ? files[i] : "standard input");
		out_tail(f, n, bytes, from);
		if (follow && !files[i + 1]) {
			/* keep following the last file */
			int fd = fileno(f);
			off_t pos = ftello(f);
			struct stat st;
			char buf[4096];
			ssize_t r;
			if (pos < 0) pos = 0;
			fflush(stdout);
			if (fstat(fd, &st) == 0 && !S_ISFIFO(st.st_mode)) {
				for (;;) {
					lseek(fd, pos, SEEK_SET);
					while ((r = read(fd, buf, sizeof(buf))) > 0) {
						uc_write_all(1, buf, r);
						pos += r;
					}
					if (fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_size < pos) {
						uc_warn("%s: file truncated", files[i]);
						pos = 0;
						continue;
					}
					uc_sleep(interval);
				}
			}
		}
		uc_fclose(f);
	}
	return rc;
}
