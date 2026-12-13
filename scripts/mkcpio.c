/* SPDX-License-Identifier: MIT */
/*
 * mkcpio - write a "newc" cpio archive (Linux initramfs format) from a
 * description, so files can be owned by root and device nodes can be
 * included without running as root. Built for and run on the build host.
 *
 *   mkcpio SPECFILE > archive.cpio
 *
 * SPECFILE lines (paths without spaces):
 *   dir   NAME MODE UID GID
 *   file  NAME SOURCE MODE UID GID
 *   slink NAME TARGET MODE UID GID
 *   nod   NAME MODE UID GID c|b MAJOR MINOR
 * MODE is octal. Empty lines and lines starting with '#' are ignored.
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static unsigned long ino = 721;
static unsigned long long offset;
static unsigned long mtime;

static void put(const void *p, size_t n)
{
	if (fwrite(p, 1, n, stdout) != n) {
		perror("mkcpio: write");
		exit(1);
	}
	offset += n;
}

static void pad(void)
{
	static const char z[4];
	if (offset & 3)
		put(z, 4 - (offset & 3));
}

static void header(const char *name, unsigned long mode, unsigned long uid,
		   unsigned long gid, unsigned long size, unsigned long rmaj,
		   unsigned long rmin)
{
	char h[200];
	size_t nl = strlen(name) + 1;
	snprintf(h, sizeof(h), "070701%08lX%08lX%08lX%08lX%08lX%08lX%08lX%08lX%08lX%08lX%08lX%08lX%08lX",
		 ino++, mode, uid, gid, 1UL, mtime, size, 0UL, 0UL, rmaj, rmin,
		 (unsigned long)nl, 0UL);
	put(h, 110);
	put(name, nl);
	pad();
}

int main(int argc, char **argv)
{
	FILE *spec;
	char line[4096];
	int no = 0;
	const char *sde = getenv("SOURCE_DATE_EPOCH");

	if (argc != 2) {
		fprintf(stderr, "usage: mkcpio SPECFILE > archive.cpio\n");
		return 1;
	}
	mtime = sde ? strtoul(sde, NULL, 10) : (unsigned long)time(NULL);
	spec = strcmp(argv[1], "-") ? fopen(argv[1], "r") : stdin;
	if (!spec) {
		fprintf(stderr, "mkcpio: %s: %s\n", argv[1], strerror(errno));
		return 1;
	}
	while (fgets(line, sizeof(line), spec)) {
		char type[16], name[2048], arg[2048], dt;
		unsigned long mode, uid, gid, maj, min;
		no++;
		if (line[0] == '#' || line[0] == '\n')
			continue;
		if (sscanf(line, "%15s", type) != 1)
			continue;
		if (!strcmp(type, "dir") &&
		    sscanf(line, "%*s %2047s %lo %lu %lu", name, &mode, &uid, &gid) == 4) {
			header(name, 0040000 | mode, uid, gid, 0, 0, 0);
		} else if (!strcmp(type, "nod") &&
			   sscanf(line, "%*s %2047s %lo %lu %lu %c %lu %lu", name, &mode, &uid,
				  &gid, &dt, &maj, &min) == 7) {
			header(name, (dt == 'b' ? 0060000 : 0020000) | mode, uid, gid, 0, maj, min);
		} else if (!strcmp(type, "slink") &&
			   sscanf(line, "%*s %2047s %2047s %lo %lu %lu", name, arg, &mode, &uid, &gid) == 5) {
			header(name, 0120000 | mode, uid, gid, strlen(arg), 0, 0);
			put(arg, strlen(arg));
			pad();
		} else if (!strcmp(type, "file") &&
			   sscanf(line, "%*s %2047s %2047s %lo %lu %lu", name, arg, &mode, &uid, &gid) == 5) {
			FILE *f = fopen(arg, "rb");
			char buf[65536];
			size_t n;
			long size;
			if (!f || fseek(f, 0, SEEK_END) < 0 || (size = ftell(f)) < 0) {
				fprintf(stderr, "mkcpio: %s: %s\n", arg, strerror(errno));
				return 1;
			}
			rewind(f);
			header(name, 0100000 | mode, uid, gid, (unsigned long)size, 0, 0);
			while ((n = fread(buf, 1, sizeof(buf), f)) > 0)
				put(buf, n);
			fclose(f);
			pad();
		} else {
			fprintf(stderr, "mkcpio: %s:%d: bad line\n", argv[1], no);
			return 1;
		}
	}
	header("TRAILER!!!", 0, 0, 0, 0, 0, 0);
	while (offset % 512)   /* pad to a block like cpio(1) does */
		put("", 1);
	return 0;
}
