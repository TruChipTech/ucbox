/* SPDX-License-Identifier: MIT */
/* hexdump - display file contents in hex */
#include "libuc.h"

//group:text
//summary:hex + ASCII dump of data
//applet:hexdump hexdump_main
//usage:[-Cc] [-n LEN] [-s SKIP] [-w WIDTH] [FILE]...
//usage:Show data as offset, hex bytes and printable text (canonical
//usage:format by default). On a terminal, zero bytes are dimmed and
//usage:printable bytes are highlighted. Repeated lines collapse to '*'.
//usage:  -C        canonical hex+ASCII display (default)
//usage:  -c        always use color, even when not a terminal
//usage:  -n LEN    dump only LEN bytes          -v  show repeated lines
//usage:  -s SKIP   skip SKIP bytes first (K/M/G suffixes allowed)
//usage:  -w WIDTH  bytes per line (default 16)
//applet:xxd hexdump_main
//usage:[-n LEN] [-s SKIP] [-w WIDTH] [FILE]...
//usage:Hex dump (same as hexdump -C).
//example:hexdump file.bin
//example:hexdump -n 64 -s 512 disk.img
//example:xxd -w 8 data

static int color, width = 16;

static void line(unsigned long long off, const unsigned char *b, int n)
{
	int i;
	printf(color ? "\033[33m%08llx" UC_RESET "  " : "%08llx  ", off);
	for (i = 0; i < width; i++) {
		if (i < n) {
			if (color)
				printf(b[i] == 0 ? "\033[2m%02x" UC_RESET " " :
				       (b[i] >= 32 && b[i] < 127) ? "\033[32m%02x" UC_RESET " " : "%02x ", b[i]);
			else
				printf("%02x ", b[i]);
		} else {
			fputs("   ", stdout);
		}
		if (i % 8 == 7 && i + 1 < width) putchar(' ');
	}
	fputs(" |", stdout);
	for (i = 0; i < n; i++) {
		int p = b[i] >= 32 && b[i] < 127;
		if (color && p) printf("\033[32m%c" UC_RESET, b[i]);
		else if (color) fputs("\033[2m.\033[0m", stdout);
		else putchar(p ? b[i] : '.');
	}
	puts("|");
}

int hexdump_main(int argc, char **argv)
{
	int c, rc = 0, verbose = 0, star = 0, have_prev = 0;
	unsigned long long limit = (unsigned long long)-1, skip = 0, off = 0;
	unsigned char *buf, *prev;
	int fill = 0;
	char **files;

	color = uc_use_color(1);
	while ((c = getopt(argc, argv, "Ccvn:s:w:")) != -1) {
		switch (c) {
		case 'C': break;
		case 'c': color = 1; break;
		case 'v': verbose = 1; break;
		case 'n': limit = uc_atosize(optarg); break;
		case 's': skip = uc_atosize(optarg); break;
		case 'w': width = (int)uc_atoll(optarg); if (width < 1 || width > 256) uc_die("bad width"); break;
		default: return uc_usage();
		}
	}
	buf = xmalloc(width);
	prev = xmalloc(width);
	for (files = uc_args(argc - optind, argv + optind); *files; files++) {
		FILE *f = uc_fopen_read(*files);
		int ch;
		if (!f) { rc = 1; continue; }
		while (skip && (ch = getc(f)) != EOF) { skip--; off++; }
		while (limit && (ch = getc(f)) != EOF) {
			buf[fill++] = ch;
			limit--;
			if (fill == width) {
				if (!verbose && have_prev && !memcmp(buf, prev, width)) {
					if (!star) { puts("*"); star = 1; }
				} else {
					line(off, buf, fill);
					star = 0;
				}
				memcpy(prev, buf, width);
				have_prev = 1;
				off += fill;
				fill = 0;
			}
		}
		uc_fclose(f);
	}
	if (fill) {
		line(off, buf, fill);
		off += fill;
	}
	printf(color ? "\033[33m%08llx" UC_RESET "\n" : "%08llx\n", off);
	return rc;
}
