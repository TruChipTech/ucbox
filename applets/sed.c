/* SPDX-License-Identifier: MIT */
/* sed - stream editor */
#include "libuc.h"
#include <regex.h>

//group:text
//summary:stream editor
//applet:sed sed_main
//usage:[-nrEs] [-i[SUFFIX]] [-e SCRIPT]... [-f FILE] [SCRIPT] [FILE]...
//usage:Edit text streams with SCRIPT commands, line by line.
//usage:  -n          do not print the pattern space automatically
//usage:  -e SCRIPT   add commands      -f FILE  read commands from FILE
//usage:  -r, -E      extended regular expressions
//usage:  -i[SUFFIX]  edit files in place (keep backup with SUFFIX)
//usage:  -s          treat files separately ($ = last line of each)
//usage:Addresses: N  $  /RE/  \cREc  ADDR1,ADDR2  ADDR!  (I flag: no case)
//usage:Commands:  s/RE/REPL/[gpiN]  y/SRC/DST/  p d q Q = n N h H g G x
//usage:           a TEXT  i TEXT  c TEXT  { ... }  :LABEL  b LABEL  t LABEL
//usage:  sed -n '/err/p' log      sed 's/foo/bar/g' -i file      sed 1,5d
//example:sed 's/foo/bar/g' file
//example:sed -i.bak 's/^#\(Port\)/\1/' sshd_config
//example:sed -n '10,20p' file
//example:sed '/^$/d' file                 # delete empty lines
//example:sed -E 's/([0-9]+)-([0-9]+)/\2-\1/' file
//example:sed -n '$=' file                 # count lines

struct addr {
	int type;           /* 0 none, 1 line, 2 last, 3 regex */
	long line;
	regex_t *re;
};

struct cmd {
	struct addr a1, a2;
	int naddr, neg, active;
	char c;
	regex_t *re;
	char *text;         /* replacement, a/i/c text, label */
	int gflag, pflag, nth;
	unsigned char *ymap;
	int jump;           /* '{': index after matching '}'; b/t: target */
};

struct sb { char *s; size_t n, cap; };

static struct cmd *cmds;
static int ncmds, nflag, ere, separate;
static regex_t *last_re;
static struct sb ps, hs, appendq;
static FILE *out;
static unsigned long lineno;
static int quit_now;

/* input with one line of look-ahead so that "$" can be detected */
static char **files;
static int nfiles, fidx;
static FILE *cur;
static char *nextl;
static size_t nextcap;
static ssize_t nextlen = -2;   /* -2: not fetched */

static void sb_set(struct sb *b, const char *s, size_t n)
{
	if (n + 1 > b->cap)
		b->s = xrealloc(b->s, b->cap = n + 64);
	memcpy(b->s, s, n);
	b->s[b->n = n] = 0;
}

static void sb_add(struct sb *b, const char *s, size_t n)
{
	if (b->n + n + 1 > b->cap)
		b->s = xrealloc(b->s, b->cap = (b->n + n) * 2 + 64);
	memcpy(b->s + b->n, s, n);
	b->s[b->n += n] = 0;
}

static ssize_t fetch(void)
{
	for (;;) {
		ssize_t n;
		if (!cur) {
			if (fidx >= nfiles)
				return -1;
			cur = uc_fopen_read(files[fidx++]);
			if (!cur)
				continue;
		}
		n = getline(&nextl, &nextcap, cur);
		if (n >= 0) {
			if (n && nextl[n - 1] == '\n')
				nextl[--n] = 0;
			return n;
		}
		uc_fclose(cur);
		cur = NULL;
	}
}

static int read_line(struct sb *b)
{
	if (nextlen == -2)
		nextlen = fetch();
	if (nextlen < 0)
		return 0;
	sb_set(b, nextl, nextlen);
	nextlen = fetch();
	lineno++;
	return 1;
}

static int is_last(void)
{
	if (nextlen == -2)
		nextlen = fetch();
	return nextlen < 0;
}

/* ------------------------------------------------------------ parsing */

static char *read_delim(const char **pp, char delim, int is_re)
{
	const char *p = *pp;
	struct sb b = { 0 };
	sb_add(&b, "", 0);
	for (; *p && *p != delim; p++) {
		if (*p == '\\' && p[1]) {
			p++;
			if (*p == delim) sb_add(&b, p, 1);
			else if (*p == 'n') sb_add(&b, "\n", 1);
			else if (*p == 't' && is_re) sb_add(&b, "\t", 1);
			else { sb_add(&b, "\\", 1); sb_add(&b, p, 1); }
		} else if (*p == '\n' && is_re) {
			uc_die("unterminated address regex");
		} else {
			sb_add(&b, p, 1);
		}
	}
	if (*p != delim)
		uc_die("unterminated '%c' expression", delim);
	*pp = p + 1;
	return b.s;
}

static regex_t *compile(const char *s, int icase)
{
	regex_t *re;
	int e;
	if (!*s) {
		if (!last_re) uc_die("no previous regular expression");
		return last_re;
	}
	re = xmalloc(sizeof(*re));
	e = regcomp(re, s, (ere ? REG_EXTENDED : 0) | (icase ? REG_ICASE : 0));
	if (e) {
		char msg[128];
		regerror(e, re, msg, sizeof(msg));
		uc_die("bad regex '%s': %s", s, msg);
	}
	return last_re = re;
}

static int parse_addr(const char **pp, struct addr *a)
{
	const char *p = *pp;
	if (*p >= '0' && *p <= '9') {
		a->type = 1;
		a->line = strtol(p, (char **)&p, 10);
	} else if (*p == '$') {
		a->type = 2;
		p++;
	} else if (*p == '/' || *p == '\\') {
		char d = *p == '\\' ? *++p : '/';
		char *r;
		int ic = 0;
		p++;
		r = read_delim(&p, d, 1);
		if (*p == 'I') { ic = 1; p++; }
		a->type = 3;
		a->re = compile(r, ic);
		free(r);
	} else {
		return 0;
	}
	*pp = p;
	return 1;
}

static char *read_text(const char **pp)
{
	const char *p = *pp;
	struct sb b = { 0 };
	sb_add(&b, "", 0);
	while (*p == ' ' || *p == '\t') p++;
	if (*p == '\\') {
		p++;
		if (*p == '\n') p++;
	}
	for (; *p && *p != '\n'; p++) {
		if (*p == '\\' && p[1]) {
			p++;
			sb_add(&b, p, 1);
		} else {
			sb_add(&b, p, 1);
		}
	}
	*pp = p;
	return b.s;
}

static char *read_label(const char **pp)
{
	const char *p = *pp, *s;
	while (*p == ' ' || *p == '\t') p++;
	s = p;
	while (*p && *p != '\n' && *p != ';' && *p != '}') p++;
	*pp = p;
	while (p > s && (p[-1] == ' ' || p[-1] == '\t')) p--;
	return strndup(s, p - s);
}

static void parse(const char *p)
{
	int stack[64], depth = 0, i, j;

	for (;;) {
		struct cmd *c;
		while (*p == ' ' || *p == '\t' || *p == '\n' || *p == ';') p++;
		if (!*p) break;
		if (*p == '#') { while (*p && *p != '\n') p++; continue; }
		cmds = xrealloc(cmds, sizeof(*cmds) * (ncmds + 1));
		c = &cmds[ncmds];
		memset(c, 0, sizeof(*c));
		if (parse_addr(&p, &c->a1)) {
			c->naddr = 1;
			if (*p == ',') {
				p++;
				if (!parse_addr(&p, &c->a2)) uc_die("bad address");
				c->naddr = 2;
			}
		}
		while (*p == ' ' || *p == '\t') p++;
		if (*p == '!') { c->neg = 1; p++; while (*p == ' ') p++; }
		c->c = *p++;
		switch (c->c) {
		case '{':
			if (depth >= 64) uc_die("too many nested blocks");
			stack[depth++] = ncmds;
			break;
		case '}':
			if (!depth) uc_die("unexpected '}'");
			cmds[stack[--depth]].jump = ncmds + 1;
			break;
		case 's': {
			char d = *p++, *r;
			int ic = 0;
			if (!d || d == '\n' || d == '\\') uc_die("bad s command");
			r = read_delim(&p, d, 1);
			c->text = read_delim(&p, d, 0);
			for (;; p++) {
				if (*p == 'g') c->gflag = 1;
				else if (*p == 'p') c->pflag = 1;
				else if (*p == 'i' || *p == 'I') ic = 1;
				else if (*p >= '1' && *p <= '9') c->nth = strtol(p, (char **)&p, 10), p--;
				else break;
			}
			c->re = compile(r, ic);
			free(r);
			break;
		}
		case 'y': {
			char d = *p++, *a, *b;
			size_t k;
			a = read_delim(&p, d, 0);
			b = read_delim(&p, d, 0);
			if (strlen(a) != strlen(b)) uc_die("y: strings differ in length");
			c->ymap = xmalloc(256);
			for (k = 0; k < 256; k++) c->ymap[k] = k;
			for (k = 0; a[k]; k++) c->ymap[(unsigned char)a[k]] = b[k];
			free(a);
			free(b);
			break;
		}
		case 'a': case 'i': case 'c':
			c->text = read_text(&p);
			break;
		case ':':
			if (c->naddr) uc_die(": doesn't want addresses");
			c->text = read_label(&p);
			if (!*c->text) uc_die("missing label");
			break;
		case 'b': case 't': case 'T':
			c->text = read_label(&p);
			break;
		case 'p': case 'P': case 'd': case 'D': case 'q': case 'Q': case '=':
		case 'n': case 'N': case 'h': case 'H': case 'g': case 'G': case 'x':
		case 'l':
			break;
		default:
			uc_die("unknown command '%c'", c->c);
		}
		ncmds++;
	}
	if (depth)
		uc_die("unmatched '{'");
	/* resolve branch targets */
	for (i = 0; i < ncmds; i++) {
		if (!strchr("btT", cmds[i].c))
			continue;
		cmds[i].jump = ncmds;
		if (!*cmds[i].text)
			continue;
		for (j = 0; j < ncmds; j++)
			if (cmds[j].c == ':' && !strcmp(cmds[j].text, cmds[i].text))
				break;
		if (j == ncmds)
			uc_die("can't find label '%s'", cmds[i].text);
		cmds[i].jump = j;
	}
}

/* ------------------------------------------------------------ execution */

static int match_addr(struct addr *a)
{
	switch (a->type) {
	case 1: return (long)lineno == a->line;
	case 2: return is_last();
	case 3: return regexec(a->re, ps.s, 0, NULL, 0) == 0;
	}
	return 0;
}

static int selected(struct cmd *c)
{
	int r;
	if (c->naddr == 0)
		r = 1;
	else if (c->naddr == 1)
		r = match_addr(&c->a1);
	else if (!c->active) {
		r = match_addr(&c->a1);
		if (r) {
			c->active = 1;
			if (c->a2.type == 1 && c->a2.line <= (long)lineno)
				c->active = 0;
			if (c->a2.type == 2 && is_last())
				c->active = 0;
		}
	} else {
		r = 1;
		if (c->a2.type == 1) {
			if ((long)lineno >= c->a2.line) c->active = 0;
		} else if (match_addr(&c->a2)) {
			c->active = 0;
		}
	}
	return c->neg ? !r : r;
}

static int subst(struct cmd *c)
{
	struct sb o = { 0 };
	regmatch_t m[10];
	size_t off = 0, len = ps.n;
	int count = 0, did = 0, eflags = 0, nth = c->nth ? c->nth : 1;

	sb_add(&o, "", 0);
	while (off <= len && regexec(c->re, ps.s + off, 10, m, eflags) == 0) {
		size_t so = off + m[0].rm_so, eo = off + m[0].rm_eo;
		count++;
		sb_add(&o, ps.s + off, so - off);
		if (count >= nth && (count == nth || c->gflag)) {
			const char *r;
			for (r = c->text; *r; r++) {
				if (*r == '&') {
					sb_add(&o, ps.s + so, eo - so);
				} else if (*r == '\\' && r[1] >= '0' && r[1] <= '9') {
					int k = *++r - '0';
					if (m[k].rm_so >= 0)
						sb_add(&o, ps.s + off + m[k].rm_so, m[k].rm_eo - m[k].rm_so);
				} else if (*r == '\\' && r[1]) {
					r++;
					sb_add(&o, *r == 'n' ? "\n" : *r == 't' ? "\t" : r, 1);
				} else {
					sb_add(&o, r, 1);
				}
			}
			did = 1;
		} else {
			sb_add(&o, ps.s + so, eo - so);
		}
		if (eo == so) {
			if (so < len) sb_add(&o, ps.s + so, 1);
			off = so + 1;
		} else {
			off = eo;
		}
		eflags = REG_NOTBOL;
		if (did && !c->gflag)
			break;
	}
	if (off < len)
		sb_add(&o, ps.s + off, len - off);
	if (did) {
		free(ps.s);
		ps = o;
	} else {
		free(o.s);
	}
	return did;
}

static void emit(const char *s)
{
	fputs(s, out);
	putc('\n', out);
}

static void flush_append(void)
{
	if (appendq.n) {
		fputs(appendq.s, out);
		appendq.n = 0;
		appendq.s[0] = 0;
	}
}

/* returns 1 to auto-print, 0 to suppress */
static int run_cycle(void)
{
	int pc = 0, tflag = 0;
	while (pc < ncmds) {
		struct cmd *c = &cmds[pc];
		if (c->c == ':' || c->c == '}') { pc++; continue; }
		if (!selected(c)) {
			pc = c->c == '{' ? c->jump : pc + 1;
			continue;
		}
		pc++;
		switch (c->c) {
		case '{': break;
		case 's':
			if (subst(c)) {
				tflag = 1;
				if (c->pflag) emit(ps.s);
			}
			break;
		case 'y': {
			size_t i;
			for (i = 0; i < ps.n; i++)
				ps.s[i] = c->ymap[(unsigned char)ps.s[i]];
			break;
		}
		case 'p': emit(ps.s); break;
		case 'P': {
			char *nl = strchr(ps.s, '\n');
			fprintf(out, "%.*s\n", nl ? (int)(nl - ps.s) : (int)ps.n, ps.s);
			break;
		}
		case 'l': {
			size_t i;
			for (i = 0; i < ps.n; i++) {
				unsigned char ch = ps.s[i];
				if (ch == '\\') fputs("\\\\", out);
				else if (ch == '\n') fputs("\\n", out);
				else if (ch == '\t') fputs("\\t", out);
				else if (ch < 32 || ch >= 127) fprintf(out, "\\%03o", ch);
				else putc(ch, out);
			}
			fputs("$\n", out);
			break;
		}
		case 'd': return 0;
		case 'D': {
			char *nl = strchr(ps.s, '\n');
			if (!nl) return 0;
			sb_set(&ps, nl + 1, strlen(nl + 1));
			pc = 0;
			continue;
		}
		case 'q': quit_now = 1; return 1;
		case 'Q': quit_now = 1; return 0;
		case '=': fprintf(out, "%lu\n", lineno); break;
		case 'a':
			sb_add(&appendq, c->text, strlen(c->text));
			sb_add(&appendq, "\n", 1);
			break;
		case 'i': emit(c->text); break;
		case 'c':
			if (c->naddr < 2 || !c->active)
				emit(c->text);
			return 0;
		case 'n':
			if (is_last()) { quit_now = 1; return !nflag; }
			if (!nflag) emit(ps.s);
			flush_append();
			read_line(&ps);
			break;
		case 'N': {
			struct sb t = { 0 };
			if (is_last()) { quit_now = 1; return !nflag; }
			flush_append();
			read_line(&t);
			sb_add(&ps, "\n", 1);
			sb_add(&ps, t.s, t.n);
			free(t.s);
			break;
		}
		case 'h': sb_set(&hs, ps.s, ps.n); break;
		case 'H': if (!hs.s) sb_set(&hs, "", 0); sb_add(&hs, "\n", 1); sb_add(&hs, ps.s, ps.n); break;
		case 'g': sb_set(&ps, hs.s ? hs.s : "", hs.n); break;
		case 'G': sb_add(&ps, "\n", 1); sb_add(&ps, hs.s ? hs.s : "", hs.n); break;
		case 'x': { struct sb t = ps; ps = hs; hs = t; if (!ps.s) sb_set(&ps, "", 0); break; }
		case 'b': pc = c->jump; break;
		case 't': if (tflag) { tflag = 0; pc = c->jump; } break;
		case 'T': if (!tflag) pc = c->jump; else tflag = 0; break;
		}
	}
	return !nflag;
}

static void process(void)
{
	while (!quit_now && read_line(&ps)) {
		int pr = run_cycle();
		if (pr)
			emit(ps.s);
		flush_append();
	}
}

int sed_main(int argc, char **argv)
{
	int c, rc = 0, inplace = 0, i;
	const char *suffix = NULL;
	struct sb script = { 0 };

	sb_add(&script, "", 0);
	while ((c = getopt(argc, argv, "nrEsi::e:f:u")) != -1) {
		switch (c) {
		case 'n': nflag = 1; break;
		case 'r': case 'E': ere = 1; break;
		case 's': separate = 1; break;
		case 'i': inplace = separate = 1; suffix = optarg; break;
		case 'e':
			sb_add(&script, optarg, strlen(optarg));
			sb_add(&script, "\n", 1);
			break;
		case 'f': {
			char *d = strcmp(optarg, "-") ? uc_read_file(optarg, NULL) : NULL;
			if (!d) uc_pdie("%s", optarg);
			sb_add(&script, d, strlen(d));
			sb_add(&script, "\n", 1);
			free(d);
			break;
		}
		case 'u': break;
		default: return uc_usage();
		}
	}
	if (!script.n) {
		if (optind >= argc) return uc_usage();
		sb_add(&script, argv[optind], strlen(argv[optind]));
		optind++;
	}
	parse(script.s);
	sb_set(&appendq, "", 0);
	sb_set(&hs, "", 0);
	out = stdout;

	if (!inplace) {
		files = uc_args(argc - optind, argv + optind);
		for (nfiles = 0; files[nfiles]; nfiles++);
		if (separate) {
			char **all = files;
			int n = nfiles;
			for (i = 0; i < n && !quit_now; i++) {
				files = all + i;
				nfiles = 1;
				fidx = 0;
				nextlen = -2;
				lineno = 0;
				process();
			}
		} else {
			process();
		}
		return rc;
	}
	if (optind >= argc)
		uc_die("-i needs file arguments");
	for (i = optind; i < argc; i++) {
		char *tmp = xasprintf("%s.sedXXXXXX", argv[i]);
		struct stat st;
		int fd;
		if (stat(argv[i], &st) < 0) { uc_pwarn("%s", argv[i]); rc = 1; free(tmp); continue; }
		fd = mkstemp(tmp);
		if (fd < 0 || !(out = fdopen(fd, "w"))) { uc_pwarn("%s", tmp); rc = 1; free(tmp); continue; }
		files = argv + i;
		nfiles = 1;
		fidx = 0;
		nextlen = -2;
		lineno = 0;
		quit_now = 0;
		process();
		fchmod(fd, st.st_mode & 07777);
		if (fclose(out) != 0) { uc_pwarn("%s", tmp); unlink(tmp); rc = 1; free(tmp); continue; }
		if (suffix) {
			char *bak = xasprintf("%s%s", argv[i], suffix);
			if (rename(argv[i], bak) < 0) uc_pwarn("%s", bak);
			free(bak);
		}
		if (rename(tmp, argv[i]) < 0) { uc_pwarn("%s", argv[i]); unlink(tmp); rc = 1; }
		free(tmp);
	}
	return rc;
}
