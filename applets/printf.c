/* SPDX-License-Identifier: MIT */
/* printf - format and print data */
#include "libuc.h"

//group:text
//summary:formatted output
//applet:printf printf_main
//usage:FORMAT [ARG]...
//usage:Print ARGs according to FORMAT (like C printf). The FORMAT is
//usage:reused until all ARGs are consumed.
//usage:Conversions: %d %i %o %u %x %X %c %s %b %e %f %g %%
//usage:(%b expands backslash escapes in its argument)
//example:printf "%-10s %5d\n" name 42
//example:printf "%s\n" a b c              # format is reused
//example:printf "%x\n" 255

static int rc;

static long long getint(const char *s)
{
	char *e;
	long long v;
	if (*s == '\'' || *s == '"')
		return (unsigned char)s[1];
	errno = 0;
	v = strtoll(s, &e, 0);
	if (*e || errno) {
		uc_warn("invalid number '%s'", s);
		rc = 1;
	}
	return v;
}

int printf_main(int argc, char **argv)
{
	const char *fmt;
	char **args;
	int nargs, used;

	rc = 0;
	if (argc < 2)
		return uc_usage();
	fmt = argv[1];
	args = argv + 2;
	nargs = argc - 2;
	do {
		const char *p;
		used = 0;
		for (p = fmt; *p; p++) {
			if (*p == '\\' && p[1]) {
				const char *s = p + 1;
				int c = uc_unescape(&s, 0);
				if (c == -1) return rc;
				if (c == -2) { putchar('\\'); putchar(p[1]); }
				else putchar(c);
				p = s - 1;
				continue;
			}
			if (*p != '%') { putchar(*p); continue; }
			if (p[1] == '%') { putchar('%'); p++; continue; }
			{
				char spec[64];
				size_t sl = 0;
				const char *arg;
				int star[2], nstar = 0;
				spec[sl++] = '%';
				p++;
				while (*p && strchr("-+ #0", *p) && sl < 40) spec[sl++] = *p++;
				if (*p == '*') {
					star[nstar++] = used < nargs ? (int)getint(args[used++]) : 0;
					spec[sl++] = '*'; p++;
				}
				while (*p >= '0' && *p <= '9' && sl < 40) spec[sl++] = *p++;
				if (*p == '.') {
					spec[sl++] = *p++;
					if (*p == '*') {
						star[nstar++] = used < nargs ? (int)getint(args[used++]) : 0;
						spec[sl++] = '*'; p++;
					}
					while (*p >= '0' && *p <= '9' && sl < 40) spec[sl++] = *p++;
				}
				while (*p && strchr("hlLqjzt", *p)) p++;
				if (!*p) break;
				arg = used < nargs ? args[used++] : NULL;
				switch (*p) {
				case 'd': case 'i': case 'o': case 'u': case 'x': case 'X': {
					long long v = arg ? getint(arg) : 0;
					spec[sl++] = 'l'; spec[sl++] = 'l'; spec[sl++] = *p; spec[sl] = 0;
					if (nstar == 2) printf(spec, star[0], star[1], v);
					else if (nstar == 1) printf(spec, star[0], v);
					else printf(spec, v);
					break;
				}
				case 'e': case 'E': case 'f': case 'F': case 'g': case 'G': case 'a': case 'A': {
					double v = arg ? strtod(arg, NULL) : 0;
					spec[sl++] = *p; spec[sl] = 0;
					if (nstar == 2) printf(spec, star[0], star[1], v);
					else if (nstar == 1) printf(spec, star[0], v);
					else printf(spec, v);
					break;
				}
				case 'c':
					spec[sl++] = 'c'; spec[sl] = 0;
					if (nstar == 1) printf(spec, star[0], arg ? arg[0] : 0);
					else printf(spec, arg ? arg[0] : 0);
					break;
				case 's':
					spec[sl++] = 's'; spec[sl] = 0;
					if (nstar == 2) printf(spec, star[0], star[1], arg ? arg : "");
					else if (nstar == 1) printf(spec, star[0], arg ? arg : "");
					else printf(spec, arg ? arg : "");
					break;
				case 'b': {
					const char *s = arg ? arg : "";
					while (*s) {
						int c;
						if (*s != '\\' || !s[1]) { putchar(*s++); continue; }
						s++;
						c = uc_unescape(&s, 1);
						if (c == -1) return rc;
						if (c == -2) { putchar('\\'); putchar(s[-1]); }
						else putchar(c);
					}
					break;
				}
				default:
					uc_warn("invalid conversion '%%%c'", *p);
					return 1;
				}
			}
		}
		args += used;
		nargs -= used;
	} while (nargs > 0 && used > 0);
	return rc;
}
