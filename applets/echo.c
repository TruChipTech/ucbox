/* SPDX-License-Identifier: MIT */
/* echo - display a line of text */
#include "libuc.h"

//group:text
//summary:print a line of text
//applet:echo echo_main
//usage:[-neE] [STRING]...
//usage:Print STRINGs separated by spaces, followed by a newline.
//usage:  -n  no trailing newline
//usage:  -e  interpret escapes: \n \t \\ \a \b \e \f \r \v \c \0NNN \xHH
//usage:  -E  do not interpret escapes (default)
//example:echo "Hello, $USER"
//example:echo -n "no newline"
//example:echo -e "col1\tcol2\nrow2"

int echo_main(int argc, char **argv)
{
	int nl = 1, esc = 0, i = 1;

	for (; i < argc && argv[i][0] == '-' && argv[i][1]; i++) {
		const char *p = argv[i] + 1;
		if (strspn(p, "neE") != strlen(p))
			break;
		for (; *p; p++)
			if (*p == 'n') nl = 0;
			else if (*p == 'e') esc = 1;
			else esc = 0;
	}
	for (; i < argc; i++) {
		const char *s = argv[i];
		if (!esc) {
			fputs(s, stdout);
		} else {
			while (*s) {
				int c;
				if (*s != '\\' || !s[1]) { putchar(*s++); continue; }
				s++;
				c = uc_unescape(&s, 1);
				if (c == -1) return 0;
				if (c == -2) { putchar('\\'); putchar(s[-1]); continue; }
				putchar(c);
			}
		}
		if (i + 1 < argc)
			putchar(' ');
	}
	if (nl)
		putchar('\n');
	return 0;
}
