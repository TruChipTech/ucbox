/* SPDX-License-Identifier: MIT */
/* stat - display file status */
#include "libuc.h"
#include <pwd.h>
#include <grp.h>

//group:files
//summary:show detailed file status
//applet:stat stat_main
//usage:[-L] [-c FORMAT] FILE...
//usage:Show detailed file status.
//usage:  -L         follow symbolic links
//usage:  -c FORMAT  custom output; sequences:
//usage:     %n name   %s size    %b blocks  %a octal mode  %A mode string
//usage:     %u uid    %U user    %g gid     %G group       %i inode
//usage:     %h links  %F type    %d device  %m mtime epoch %y mtime
//usage:     %x atime  %z ctime   %X %Z epoch atime/ctime   %N name -> target
//example:stat file
//example:stat -c "%n %s bytes, mode %a" *

static const char *ftype(mode_t m)
{
	if (S_ISREG(m)) return "regular file";
	if (S_ISDIR(m)) return "directory";
	if (S_ISLNK(m)) return "symbolic link";
	if (S_ISCHR(m)) return "character special file";
	if (S_ISBLK(m)) return "block special file";
	if (S_ISFIFO(m)) return "fifo";
	if (S_ISSOCK(m)) return "socket";
	return "unknown";
}

static void ptime(const struct timespec *t)
{
	char b[64];
	struct tm tm;
	localtime_r(&t->tv_sec, &tm);
	strftime(b, sizeof(b), "%Y-%m-%d %H:%M:%S", &tm);
	printf("%s.%09ld", b, t->tv_nsec);
	strftime(b, sizeof(b), " %z", &tm);
	fputs(b, stdout);
}

static void format(const char *fmt, const char *name, struct stat *st)
{
	struct passwd *pw;
	struct group *gr;
	char m[11];
	for (; *fmt; fmt++) {
		if (*fmt == '\\' && fmt[1]) {
			const char *s = fmt + 1;
			int c = uc_unescape(&s, 0);
			if (c >= 0) { putchar(c); fmt = s - 1; continue; }
		}
		if (*fmt != '%' || !fmt[1]) { putchar(*fmt); continue; }
		switch (*++fmt) {
		case 'n': fputs(name, stdout); break;
		case 'N':
			fputs(name, stdout);
			if (S_ISLNK(st->st_mode)) {
				char t[PATH_MAX];
				ssize_t l = readlink(name, t, sizeof(t) - 1);
				if (l >= 0) { t[l] = 0; printf(" -> %s", t); }
			}
			break;
		case 's': printf("%lld", (long long)st->st_size); break;
		case 'b': printf("%lld", (long long)st->st_blocks); break;
		case 'a': printf("%o", (unsigned)(st->st_mode & 07777)); break;
		case 'A': uc_mode_string(st->st_mode, m); fputs(m, stdout); break;
		case 'u': printf("%u", st->st_uid); break;
		case 'g': printf("%u", st->st_gid); break;
		case 'U': pw = getpwuid(st->st_uid); pw ? (void)fputs(pw->pw_name, stdout) : (void)fputs("UNKNOWN", stdout); break;
		case 'G': gr = getgrgid(st->st_gid); gr ? (void)fputs(gr->gr_name, stdout) : (void)fputs("UNKNOWN", stdout); break;
		case 'i': printf("%lu", (unsigned long)st->st_ino); break;
		case 'h': printf("%lu", (unsigned long)st->st_nlink); break;
		case 'F': fputs(ftype(st->st_mode), stdout); break;
		case 'd': printf("%lu", (unsigned long)st->st_dev); break;
		case 'm': case 'Y': printf("%lld", (long long)st->st_mtime); break;
		case 'X': printf("%lld", (long long)st->st_atime); break;
		case 'Z': printf("%lld", (long long)st->st_ctime); break;
		case 'y': ptime(&st->st_mtim); break;
		case 'x': ptime(&st->st_atim); break;
		case 'z': ptime(&st->st_ctim); break;
		case '%': putchar('%'); break;
		default: putchar('%'); putchar(*fmt);
		}
	}
	putchar('\n');
}

int stat_main(int argc, char **argv)
{
	int c, follow = 0, rc = 0;
	const char *fmt = NULL;

	while ((c = getopt(argc, argv, "Lc:")) != -1) {
		if (c == 'L') follow = 1;
		else if (c == 'c') fmt = optarg;
		else return uc_usage();
	}
	if (optind >= argc)
		return uc_usage();
	for (; optind < argc; optind++) {
		struct stat st;
		const char *f = argv[optind];
		if ((follow ? stat(f, &st) : lstat(f, &st)) < 0) {
			uc_pwarn("cannot stat '%s'", f);
			rc = 1;
			continue;
		}
		if (fmt) {
			format(fmt, f, &st);
			continue;
		}
		format("  File: %N\n"
		       "  Size: %s\tBlocks: %b\tLinks: %h\t%F\n"
		       "Device: %d\tInode: %i\n"
		       "Access: (%a/%A)  Uid: (%u/%U)  Gid: (%g/%G)\n"
		       "Access: %x\nModify: %y\nChange: %z", f, &st);
	}
	return rc;
}
