/* SPDX-License-Identifier: MIT */
/* sh - small POSIX-style command shell */
#include "libuc.h"
#include <ctype.h>
#include <dirent.h>
#include <fnmatch.h>
#include <glob.h>
#include <pwd.h>
#include <signal.h>
#include <sys/wait.h>
#if FEATURE_SH_EDIT
#include <termios.h>
#endif

//group:shell
//summary:command shell
//applet:sh sh_main
//usage:[-ex] [-c CMD [NAME [ARG]...] | FILE [ARG]...]
//usage:Command shell. Interactive with line editing, history (~/.ucsh_history)
//usage:and TAB completion; built-in commands run without fork/exec.
//usage:Grammar: pipelines | && || ; & ! ( ) { }  if/elif/else/fi
//usage:  while/until/do/done  for/in  case/esac  NAME() { ... }
//usage:Expansion: $VAR ${VAR} ${VAR:-x} ${VAR:=x} ${VAR:+x} ${#VAR}
//usage:  ${VAR#p} ${VAR%p} $(cmd) `cmd` $((arith)) ~ * ? [..] "..." '...'
//usage:Redirection: < > >> 2> 2>&1 >&2 <> <<EOF <<-EOF
//usage:Built-ins: cd pwd exit export unset set shift . source eval exec read
//usage:  return local break continue wait umask type history true false :
//usage:  -c CMD  run CMD             -e  exit on first failing command
//usage:  -x      trace commands      -i  force interactive mode
//usage:  -l      login shell: read /etc/profile and ~/.profile first
//example:sh script.sh arg1 arg2
//example:sh -c "for f in *.txt; do wc -l \"$f\"; done"
//example:sh -ex build.sh                  # stop on error, trace

/* ================================================================ data */

struct sb { char *s; size_t n, cap; };
struct strv { char **v; int n, cap; };

enum { T_WORD, T_NL, T_SEMI, T_DSEMI, T_AMP, T_PIPE, T_AND, T_OR, T_LP, T_RP, T_REDIR, T_EOF };
enum { R_IN, R_OUT, R_APP, R_RDWR, R_DUP, R_HEREDOC };
enum { N_CMD, N_PIPE, N_AND, N_OR, N_SEQ, N_BG, N_NOT, N_IF, N_WHILE, N_UNTIL,
       N_FOR, N_CASE, N_SUB, N_GROUP, N_FUNC };

struct redir {
	int fd, type, quoted;
	char *word, *body;
	struct redir *next;
};

struct caseitem {
	struct strv pats;
	struct node *body;
	struct caseitem *next;
};

struct node {
	int type;
	struct node *a, *b, *c;
	struct strv words;
	struct redir *redir;
	char *name;
	struct node **list;     /* pipeline members */
	int nlist, has_in;
	struct caseitem *cases;
};

struct lexer {
	const char *src;
	size_t pos;
	int peeked, ttype, eof, quiet;
	char *tstr;
	struct redir *tredir;
	struct redir *pend[16];
	int npend;
	jmp_buf jb;
};

struct func { char *name; struct node *body; struct func *next; };
struct local { char *name, *old; int depth; struct local *next; };

static struct lexer *L;
static struct func *funcs;
static struct local *locals;
static char *arg0 = "sh";
static char **pargs;
static int npargs;
static int last_status, cs_status, interactive, opt_e, opt_x;
static int cond_depth, loop_depth, func_depth, brk_n, cont, ret_flag;
static pid_t shell_pid, last_bg;

static int run_node(struct node *n, int flags);
static int eval_string(const char *s, int top);
#define EX_NOFORK 1

/* ================================================================ utils */

static void sb_addn(struct sb *b, const char *s, size_t n)
{
	if (b->n + n + 1 > b->cap)
		b->s = xrealloc(b->s, b->cap = (b->n + n) * 2 + 32);
	memcpy(b->s + b->n, s, n);
	b->s[b->n += n] = 0;
}
static void sb_addc(struct sb *b, char c) { sb_addn(b, &c, 1); }
static void sb_adds(struct sb *b, const char *s) { sb_addn(b, s, strlen(s)); }
static char *sb_take(struct sb *b) { char *s = b->s ? b->s : xstrdup(""); b->s = NULL; b->n = b->cap = 0; return s; }

static void sv_push(struct strv *v, char *s)
{
	if (v->n + 2 > v->cap)
		v->v = xrealloc(v->v, sizeof(char *) * (v->cap = v->cap * 2 + 8));
	v->v[v->n++] = s;
	v->v[v->n] = NULL;
}

static int is_name_start(int c) { return c == '_' || isalpha(c); }
static int is_name_char(int c) { return c == '_' || isalnum(c); }

static void sh_warn(const char *fmt, ...)
{
	va_list ap;
	fflush(stdout);
	fputs("sh: ", stderr);
	va_start(ap, fmt);
	vfprintf(stderr, fmt, ap);
	va_end(ap);
	fputc('\n', stderr);
}

/* ================================================================ lexer */

static NORETURN void syntax(int incomplete, const char *fmt, ...)
{
	if (!L->quiet && !(incomplete && interactive)) {
		va_list ap;
		fputs("sh: syntax error: ", stderr);
		va_start(ap, fmt);
		vfprintf(stderr, fmt, ap);
		va_end(ap);
		fputc('\n', stderr);
	}
	longjmp(L->jb, incomplete ? 2 : 1);
}

static void scan_dquote(void);

static void scan_parens(void)
{
	int depth = 1;
	const char *s = L->src;
	while (depth) {
		char c = s[L->pos];
		if (!c) syntax(1, "unterminated $(");
		L->pos++;
		if (c == '(') depth++;
		else if (c == ')') depth--;
		else if (c == '\\' && s[L->pos]) L->pos++;
		else if (c == '\'') {
			while (s[L->pos] && s[L->pos] != '\'') L->pos++;
			if (!s[L->pos]) syntax(1, "unterminated quote");
			L->pos++;
		} else if (c == '"') scan_dquote();
	}
}

static void scan_dquote(void)
{
	const char *s = L->src;
	for (;;) {
		char c = s[L->pos];
		if (!c) syntax(1, "unterminated quote");
		L->pos++;
		if (c == '"') return;
		if (c == '\\' && s[L->pos]) L->pos++;
		else if (c == '$' && s[L->pos] == '(') { L->pos++; scan_parens(); }
		else if (c == '`') {
			while (s[L->pos] && s[L->pos] != '`') {
				if (s[L->pos] == '\\' && s[L->pos + 1]) L->pos++;
				L->pos++;
			}
			if (!s[L->pos]) syntax(1, "unterminated `");
			L->pos++;
		}
	}
}

static void scan_word(void)
{
	const char *s = L->src;
	for (;;) {
		char c = s[L->pos];
		if (!c || strchr(" \t\n;&|<>()", c))
			return;
		L->pos++;
		if (c == '\\') {
			if (!s[L->pos]) syntax(1, "trailing backslash");
			L->pos++;
		} else if (c == '\'') {
			while (s[L->pos] && s[L->pos] != '\'') L->pos++;
			if (!s[L->pos]) syntax(1, "unterminated quote");
			L->pos++;
		} else if (c == '"') {
			scan_dquote();
		} else if (c == '`') {
			while (s[L->pos] && s[L->pos] != '`') {
				if (s[L->pos] == '\\' && s[L->pos + 1]) L->pos++;
				L->pos++;
			}
			if (!s[L->pos]) syntax(1, "unterminated `");
			L->pos++;
		} else if (c == '$' && s[L->pos] == '(') {
			L->pos++;
			scan_parens();
		} else if (c == '$' && s[L->pos] == '{') {
			while (s[L->pos] && s[L->pos] != '}') L->pos++;
			if (!s[L->pos]) syntax(1, "unterminated ${");
			L->pos++;
		}
	}
}

static char *unquote_simple(const char *w, int *quoted)
{
	struct sb b = { 0 };
	sb_adds(&b, "");
	*quoted = 0;
	for (; *w; w++) {
		if (*w == '\'' || *w == '"') { *quoted = 1; continue; }
		if (*w == '\\' && w[1]) { *quoted = 1; w++; }
		sb_addc(&b, *w);
	}
	return sb_take(&b);
}

static void read_heredocs(void)
{
	int i;
	const char *s = L->src;
	for (i = 0; i < L->npend; i++) {
		struct redir *r = L->pend[i];
		struct sb body = { 0 };
		int strip = r->type == R_HEREDOC + 100;
		sb_adds(&body, "");
		for (;;) {
			size_t st = L->pos, e;
			const char *line;
			if (!s[st]) syntax(1, "here-document '%s' not terminated", r->word);
			e = st;
			while (s[e] && s[e] != '\n') e++;
			line = s + st;
			if (strip) while (*line == '\t' && line < s + e) line++;
			L->pos = s[e] ? e + 1 : e;
			if ((size_t)(s + e - line) == strlen(r->word) && !strncmp(line, r->word, s + e - line))
				break;
			sb_addn(&body, line, s + e - line);
			sb_addc(&body, '\n');
		}
		if (strip) r->type = R_HEREDOC;
		r->body = sb_take(&body);
	}
	L->npend = 0;
}

static int lex_redir(int fd)
{
	const char *s = L->src;
	struct redir *r = xzalloc(sizeof(*r));
	size_t start;
	char c = s[L->pos++];
	r->fd = fd;
	if (c == '<') {
		if (fd < 0) r->fd = 0;
		if (s[L->pos] == '<') {
			L->pos++;
			r->type = R_HEREDOC;
			if (s[L->pos] == '-') { L->pos++; r->type = R_HEREDOC + 100; }
		} else if (s[L->pos] == '&') { L->pos++; r->type = R_DUP; }
		else if (s[L->pos] == '>') { L->pos++; r->type = R_RDWR; }
		else r->type = R_IN;
	} else {
		if (fd < 0) r->fd = 1;
		if (s[L->pos] == '>') { L->pos++; r->type = R_APP; }
		else if (s[L->pos] == '&') { L->pos++; r->type = R_DUP; }
		else { if (s[L->pos] == '|') L->pos++; r->type = R_OUT; }
	}
	while (s[L->pos] == ' ' || s[L->pos] == '\t') L->pos++;
	start = L->pos;
	scan_word();
	if (L->pos == start)
		syntax(!s[L->pos], "missing redirection target");
	r->word = strndup(s + start, L->pos - start);
	if (r->type == R_HEREDOC || r->type == R_HEREDOC + 100) {
		char *d = unquote_simple(r->word, &r->quoted);
		free(r->word);
		r->word = d;
		if (L->npend < 16) L->pend[L->npend++] = r;
	}
	L->tredir = r;
	return T_REDIR;
}

static int next_token(void)
{
	const char *s = L->src;
	size_t start;
	char c;
again:
	while (s[L->pos] == ' ' || s[L->pos] == '\t' ||
	       (s[L->pos] == '\\' && s[L->pos + 1] == '\n'))
		L->pos += s[L->pos] == '\\' ? 2 : 1;
	c = s[L->pos];
	if (!c) {
		if (L->npend) syntax(1, "here-document not terminated");
		return T_EOF;
	}
	if (c == '#') {
		while (s[L->pos] && s[L->pos] != '\n') L->pos++;
		goto again;
	}
	if (c == '\n') { L->pos++; read_heredocs(); return T_NL; }
	if (c == ';') { L->pos++; if (s[L->pos] == ';') { L->pos++; return T_DSEMI; } return T_SEMI; }
	if (c == '&') { L->pos++; if (s[L->pos] == '&') { L->pos++; return T_AND; } return T_AMP; }
	if (c == '|') { L->pos++; if (s[L->pos] == '|') { L->pos++; return T_OR; } return T_PIPE; }
	if (c == '(') { L->pos++; return T_LP; }
	if (c == ')') { L->pos++; return T_RP; }
	if (c == '<' || c == '>') return lex_redir(-1);
	start = L->pos;
	scan_word();
	if ((s[L->pos] == '<' || s[L->pos] == '>') && L->pos - start < 3) {
		size_t i;
		for (i = start; i < L->pos && isdigit((unsigned char)s[i]); i++);
		if (i == L->pos)
			return lex_redir(atoi(s + start));
	}
	L->tstr = strndup(s + start, L->pos - start);
	return T_WORD;
}

/* ================================================================ parser */

static int peek(void)
{
	if (!L->peeked) {
		L->ttype = next_token();
		L->peeked = 1;
	}
	return L->ttype;
}
static void consume(void) { L->peeked = 0; }
static int is_kw(const char *kw) { return peek() == T_WORD && !strcmp(L->tstr, kw); }
static void skip_nl(void) { while (peek() == T_NL) consume(); }

static const char *tokname(int t)
{
	static const char *n[] = { "word", "newline", ";", ";;", "&", "|", "&&", "||", "(", ")", "redirection", "end of file" };
	if (t == T_WORD) return L->tstr;
	return n[t];
}

static void expect_kw(const char *kw)
{
	if (!is_kw(kw))
		syntax(peek() == T_EOF, "expected '%s' before '%s'", kw, tokname(peek()));
	consume();
}

static int is_reserved(const char *w)
{
	static const char *kw[] = { "then", "else", "elif", "fi", "do", "done", "esac", "}", "in", NULL };
	int i;
	for (i = 0; kw[i]; i++)
		if (!strcmp(w, kw[i])) return 1;
	return 0;
}

static int at_list_end(void)
{
	int t = peek();
	if (t == T_EOF || t == T_RP || t == T_DSEMI) return 1;
	return t == T_WORD && is_reserved(L->tstr) && strcmp(L->tstr, "in");
}

static struct node *mk(int type)
{
	struct node *n = xzalloc(sizeof(*n));
	n->type = type;
	return n;
}

static struct node *mk2(int type, struct node *a, struct node *b)
{
	struct node *n = mk(type);
	n->a = a;
	n->b = b;
	return n;
}

static struct node *parse_andor(void);
static struct node *parse_command(void);

static struct node *parse_list(void)
{
	struct node *head = NULL;
	skip_nl();
	while (!at_list_end()) {
		struct node *n = parse_andor();
		int t = peek();
		if (t == T_AMP) { consume(); n = mk2(N_BG, n, NULL); }
		else if (t == T_SEMI || t == T_NL) consume();
		head = head ? mk2(N_SEQ, head, n) : n;
		if (t != T_AMP && t != T_SEMI && t != T_NL)
			break;
		skip_nl();
	}
	return head;
}

static void add_redir(struct node *n, struct redir *r)
{
	struct redir **p = &n->redir;
	while (*p) p = &(*p)->next;
	*p = r;
}

static struct node *parse_if_rest(void)
{
	struct node *n = mk(N_IF);
	n->a = parse_list();
	expect_kw("then");
	n->b = parse_list();
	if (is_kw("elif")) {
		consume();
		n->c = parse_if_rest();
		return n;
	}
	if (is_kw("else")) {
		consume();
		n->c = parse_list();
	}
	expect_kw("fi");
	return n;
}

static struct node *parse_simple(void)
{
	struct node *n = mk(N_CMD);
	for (;;) {
		int t = peek();
		if (t == T_WORD) {
			sv_push(&n->words, L->tstr);
			consume();
			if (n->words.n == 1 && !n->redir && peek() == T_LP) {
				struct node *f = mk(N_FUNC);
				consume();
				if (peek() != T_RP) syntax(peek() == T_EOF, "expected ')'");
				consume();
				skip_nl();
				f->name = n->words.v[0];
				f->a = parse_command();
				return f;
			}
		} else if (t == T_REDIR) {
			add_redir(n, L->tredir);
			consume();
		} else {
			break;
		}
	}
	return n;
}

static struct node *parse_command(void)
{
	struct node *n;
	int t = peek();
	if (t == T_LP) {
		consume();
		n = mk(N_SUB);
		n->a = parse_list();
		if (peek() != T_RP) syntax(peek() == T_EOF, "expected ')'");
		consume();
	} else if (is_kw("{")) {
		consume();
		n = mk(N_GROUP);
		n->a = parse_list();
		expect_kw("}");
	} else if (is_kw("if")) {
		consume();
		n = parse_if_rest();
	} else if (is_kw("while") || is_kw("until")) {
		n = mk(L->tstr[0] == 'w' ? N_WHILE : N_UNTIL);
		consume();
		n->a = parse_list();
		expect_kw("do");
		n->b = parse_list();
		expect_kw("done");
	} else if (is_kw("for")) {
		consume();
		n = mk(N_FOR);
		if (peek() != T_WORD || !is_name_start((unsigned char)L->tstr[0]))
			syntax(peek() == T_EOF, "bad for loop variable");
		n->name = L->tstr;
		consume();
		skip_nl();
		if (is_kw("in")) {
			consume();
			n->has_in = 1;
			while (peek() == T_WORD) {
				sv_push(&n->words, L->tstr);
				consume();
			}
			if (peek() != T_SEMI && peek() != T_NL)
				syntax(peek() == T_EOF, "expected ';' or newline in for");
			consume();
		} else if (peek() == T_SEMI) {
			consume();
		}
		skip_nl();
		expect_kw("do");
		n->b = parse_list();
		expect_kw("done");
	} else if (is_kw("case")) {
		struct caseitem **tail;
		consume();
		n = mk(N_CASE);
		if (peek() != T_WORD) syntax(peek() == T_EOF, "expected word after case");
		n->name = L->tstr;
		consume();
		skip_nl();
		expect_kw("in");
		skip_nl();
		tail = &n->cases;
		while (!is_kw("esac")) {
			struct caseitem *ci = xzalloc(sizeof(*ci));
			if (peek() == T_LP) consume();
			for (;;) {
				if (peek() != T_WORD) syntax(peek() == T_EOF, "expected case pattern");
				sv_push(&ci->pats, L->tstr);
				consume();
				if (peek() == T_PIPE) { consume(); continue; }
				if (peek() != T_RP) syntax(peek() == T_EOF, "expected ')' after pattern");
				consume();
				break;
			}
			ci->body = parse_list();
			*tail = ci;
			tail = &ci->next;
			if (peek() == T_DSEMI) { consume(); skip_nl(); }
			else if (!is_kw("esac")) syntax(peek() == T_EOF, "expected ';;' or 'esac'");
		}
		consume();
	} else if (t == T_WORD || t == T_REDIR) {
		if (t == T_WORD && is_reserved(L->tstr))
			syntax(0, "unexpected '%s'", L->tstr);
		return parse_simple();
	} else {
		syntax(t == T_EOF, "unexpected '%s'", tokname(t));
	}
	while (peek() == T_REDIR) {
		add_redir(n, L->tredir);
		consume();
	}
	return n;
}

static struct node *parse_pipeline(void)
{
	int neg = 0;
	struct node *n;
	if (is_kw("!")) { consume(); neg = 1; }
	n = parse_command();
	if (peek() == T_PIPE) {
		struct node *p = mk(N_PIPE);
		p->list = xmalloc(sizeof(struct node *));
		p->list[p->nlist++] = n;
		while (peek() == T_PIPE) {
			consume();
			skip_nl();
			p->list = xrealloc(p->list, sizeof(struct node *) * (p->nlist + 1));
			p->list[p->nlist++] = parse_command();
		}
		n = p;
	}
	return neg ? mk2(N_NOT, n, NULL) : n;
}

static struct node *parse_andor(void)
{
	struct node *n = parse_pipeline();
	while (peek() == T_AND || peek() == T_OR) {
		int t = L->ttype;
		consume();
		skip_nl();
		n = mk2(t == T_AND ? N_AND : N_OR, n, parse_pipeline());
	}
	return n;
}

/* one complete command line: and-or lists up to a newline */
static struct node *parse_complete(void)
{
	struct node *head = NULL;
	skip_nl();
	if (peek() == T_EOF) {
		L->eof = 1;
		return NULL;
	}
	for (;;) {
		struct node *n = parse_andor();
		int t = peek();
		if (t == T_AMP) { consume(); n = mk2(N_BG, n, NULL); t = peek(); }
		else if (t == T_SEMI) { consume(); t = peek(); }
		head = head ? mk2(N_SEQ, head, n) : n;
		if (t == T_NL) { consume(); break; }
		if (t == T_EOF) break;
		if (t != T_WORD && t != T_REDIR && t != T_LP)
			syntax(0, "unexpected '%s'", tokname(t));
	}
	return head;
}

/* ================================================================ variables */

static char numbuf[32];

static const char *getvar(const char *name)
{
	if (!name[1] || isdigit((unsigned char)name[0])) {
		switch (name[0]) {
		case '?': snprintf(numbuf, sizeof(numbuf), "%d", last_status); return numbuf;
		case '$': snprintf(numbuf, sizeof(numbuf), "%d", (int)shell_pid); return numbuf;
		case '!': if (!last_bg) return ""; snprintf(numbuf, sizeof(numbuf), "%d", (int)last_bg); return numbuf;
		case '#': snprintf(numbuf, sizeof(numbuf), "%d", npargs); return numbuf;
		case '-': snprintf(numbuf, sizeof(numbuf), "%s%s%s", opt_e ? "e" : "", opt_x ? "x" : "", interactive ? "i" : ""); return numbuf;
		}
		if (isdigit((unsigned char)name[0])) {
			int i = atoi(name);
			if (i == 0) return arg0;
			return i <= npargs ? pargs[i - 1] : NULL;
		}
	}
	return getenv(name);
}

static void setvar(const char *name, const char *val)
{
	if (setenv(name, val, 1) < 0)
		sh_warn("%s: invalid variable name", name);
}

/* ================================================================ arithmetic */

static const char *ap;
static int arith_err;

static long long a_expr(int minprec);

static void a_skip(void) { while (isspace((unsigned char)*ap)) ap++; }

static long long a_primary(void)
{
	a_skip();
	if (*ap == '(') {
		long long v;
		ap++;
		v = a_expr(0);
		a_skip();
		if (*ap == ')') ap++; else arith_err = 1;
		return v;
	}
	if (*ap == '-') { ap++; return -a_primary(); }
	if (*ap == '+') { ap++; return a_primary(); }
	if (*ap == '!') { ap++; return !a_primary(); }
	if (*ap == '~') { ap++; return ~a_primary(); }
	if (isdigit((unsigned char)*ap)) {
		char *e;
		long long v = strtoll(ap, &e, 0);
		ap = e;
		return v;
	}
	if (is_name_start((unsigned char)*ap)) {
		char name[128];
		size_t n = 0;
		const char *v;
		while (is_name_char((unsigned char)*ap) && n < sizeof(name) - 1) name[n++] = *ap++;
		name[n] = 0;
		v = getvar(name);
		return v ? strtoll(v, NULL, 0) : 0;
	}
	arith_err = 1;
	return 0;
}

static int a_op(int *prec, int *len)
{
	static const struct { const char *op; int prec; } ops[] = {
		{"||", 1}, {"&&", 2}, {"==", 6}, {"!=", 6}, {"<=", 7}, {">=", 7},
		{"<<", 8}, {">>", 8}, {"|", 3}, {"^", 4}, {"&", 5}, {"<", 7}, {">", 7},
		{"+", 9}, {"-", 9}, {"*", 10}, {"/", 10}, {"%", 10},
	};
	size_t i;
	for (i = 0; i < ARRAY_SIZE(ops); i++) {
		size_t l = strlen(ops[i].op);
		if (!strncmp(ap, ops[i].op, l)) {
			*prec = ops[i].prec;
			*len = (int)l;
			return (int)i + 1;
		}
	}
	return 0;
}

static long long a_expr(int minprec)
{
	long long l = a_primary(), r;
	for (;;) {
		int prec, len, op;
		a_skip();
		op = a_op(&prec, &len);
		if (!op || prec < minprec)
			break;
		ap += len;
		r = a_expr(prec + 1);
		switch (op) {
		case 1: l = l || r; break;
		case 2: l = l && r; break;
		case 3: l = l == r; break;
		case 4: l = l != r; break;
		case 5: l = l <= r; break;
		case 6: l = l >= r; break;
		case 7: l = l << r; break;
		case 8: l = l >> r; break;
		case 9: l = l | r; break;
		case 10: l = l ^ r; break;
		case 11: l = l & r; break;
		case 12: l = l < r; break;
		case 13: l = l > r; break;
		case 14: l = l + r; break;
		case 15: l = l - r; break;
		case 16: l = l * r; break;
		case 17: case 18:
			if (!r) { sh_warn("division by zero"); arith_err = 1; return 0; }
			l = op == 17 ? l / r : l % r;
			break;
		}
	}
	return l;
}

/* ================================================================ expansion */

struct exp {
	struct sb lit, pat;
	int have, globby, split;
	struct strv *out;
};

static void exp_raw(struct exp *e, const char *s, int heredoc);
static char *expand_one(const char *raw);

static void ex_addc(struct exp *e, char c, int quoted)
{
	sb_addc(&e->lit, c);
	if (quoted && strchr("*?[]\\", c))
		sb_addc(&e->pat, '\\');
	sb_addc(&e->pat, c);
	if (!quoted && strchr("*?[", c))
		e->globby = 1;
	e->have = 1;
}

static void ex_end(struct exp *e)
{
	if (!e->have)
		return;
	if (e->out) {
		glob_t g;
		size_t i;
		if (e->split && e->globby && glob(e->pat.s, 0, NULL, &g) == 0) {
			for (i = 0; i < g.gl_pathc; i++)
				sv_push(e->out, xstrdup(g.gl_pathv[i]));
			globfree(&g);
		} else {
			sv_push(e->out, xstrdup(e->lit.s ? e->lit.s : ""));
		}
		e->lit.n = e->pat.n = 0;
		if (e->lit.s) e->lit.s[0] = 0;
		if (e->pat.s) e->pat.s[0] = 0;
	}
	e->have = e->globby = 0;
}

static void ex_value(struct exp *e, const char *v, int quoted)
{
	const char *ifs = getenv("IFS");
	if (!ifs) ifs = " \t\n";
	if (!v) return;
	if (quoted) e->have = 1;
	for (; *v; v++) {
		if (!quoted && e->split && strchr(ifs, *v)) {
			ex_end(e);
			continue;
		}
		ex_addc(e, *v, quoted);
	}
}

static char *cmd_subst(const char *cmd)
{
	int p[2];
	pid_t pid;
	struct sb out = { 0 };
	char buf[4096];
	ssize_t n;

	if (pipe(p) < 0) { sh_warn("pipe: %s", strerror(errno)); return xstrdup(""); }
	fflush(NULL);
	pid = fork();
	if (pid == 0) {
		close(p[0]);
		dup2(p[1], 1);
		close(p[1]);
		signal(SIGINT, SIG_DFL);
		interactive = 0;
		exit(eval_string(cmd, 0));
	}
	close(p[1]);
	while ((n = read(p[0], buf, sizeof(buf))) != 0) {
		if (n < 0) { if (errno == EINTR) continue; break; }
		sb_addn(&out, buf, n);
	}
	close(p[0]);
	if (pid > 0)
		cs_status = last_status = uc_wait(pid);
	while (out.n && out.s[out.n - 1] == '\n')
		out.s[--out.n] = 0;
	return sb_take(&out);
}

/* find the end of a ${...} or $(...) starting after the opener */
static const char *match_close(const char *s, char open, char close)
{
	int depth = 1;
	for (; *s; s++) {
		if (*s == '\\' && s[1]) { s++; continue; }
		if (*s == '\'' && open == '(') { s = strchr(s + 1, '\''); if (!s) return NULL; continue; }
		if (*s == open) depth++;
		else if (*s == close && !--depth) return s;
	}
	return NULL;
}

static char *strip_pattern(const char *val, const char *pat, int suffix, int longest)
{
	size_t len = strlen(val), k, i;
	char *t = xstrdup(val);
	for (k = 0; k <= len; k++) {
		if (!suffix) {          /* ${v#p}: shortest prefix, ${v##p}: longest */
			char c;
			int m;
			i = longest ? len - k : k;
			c = t[i];
			t[i] = 0;
			m = fnmatch(pat, t, 0) == 0;
			t[i] = c;
			if (m) {
				memmove(t, t + i, len - i + 1);
				return t;
			}
		} else {                /* ${v%p}: shortest suffix, ${v%%p}: longest */
			i = longest ? k : len - k;
			if (fnmatch(pat, val + i, 0) == 0) {
				t[i] = 0;
				return t;
			}
		}
	}
	return t;
}

/* $... at s (pointing at '$'); returns pointer past the expansion */
static const char *ex_dollar(struct exp *e, const char *s, int quoted)
{
	char name[256];
	size_t n = 0;
	const char *v;

	if (s[1] == '(' && s[2] == '(') {
		const char *end = match_close(s + 3, '(', ')');
		if (end && end[1] == ')') {
			char *expr = strndup(s + 3, end - s - 3), *ex = expand_one(expr);
			long long r;
			ap = ex;
			arith_err = 0;
			r = a_expr(0);
			a_skip();
			if (*ap || arith_err) sh_warn("arithmetic syntax error: %s", expr);
			snprintf(numbuf, sizeof(numbuf), "%lld", r);
			ex_value(e, numbuf, quoted);
			free(expr);
			free(ex);
			return end + 2;
		}
	}
	if (s[1] == '(') {
		const char *end = match_close(s + 2, '(', ')');
		char *cmd, *out;
		if (!end) { ex_addc(e, '$', quoted); return s + 1; }
		cmd = strndup(s + 2, end - s - 2);
		out = cmd_subst(cmd);
		ex_value(e, out, quoted);
		free(cmd);
		free(out);
		return end + 1;
	}
	if (s[1] == '{') {
		const char *end = match_close(s + 2, '{', '}'), *p = s + 2;
		char *word = NULL, op[3] = "";
		int length = 0, colon;
		if (!end) { ex_addc(e, '$', quoted); return s + 1; }
		if (*p == '#' && p + 1 < end) { length = 1; p++; }
		if (is_name_start((unsigned char)*p))
			while (p < end && is_name_char((unsigned char)*p) && n < sizeof(name) - 1) name[n++] = *p++;
		else if (isdigit((unsigned char)*p))
			while (p < end && isdigit((unsigned char)*p) && n < sizeof(name) - 1) name[n++] = *p++;
		else if (p < end && strchr("?$!#@*-", *p))
			name[n++] = *p++;
		name[n] = 0;
		if (!n) { sh_warn("bad substitution"); return end + 1; }
		v = getvar(name);
		if (!strcmp(name, "@") || !strcmp(name, "*")) {
			struct sb j = { 0 };
			int i;
			sb_adds(&j, "");
			for (i = 0; i < npargs; i++) { if (i) sb_addc(&j, ' '); sb_adds(&j, pargs[i]); }
			v = NULL;
			ex_value(e, j.s, quoted);
			free(j.s);
			return end + 1;
		}
		if (length) {
			snprintf(numbuf, sizeof(numbuf), "%zu", v ? strlen(v) : (size_t)0);
			ex_value(e, numbuf, quoted);
			return end + 1;
		}
		colon = *p == ':';
		if (colon) p++;
		if (p < end && strchr("-=+?#%", *p)) {
			op[0] = *p++;
			if ((op[0] == '#' || op[0] == '%') && *p == op[0]) op[1] = *p++;
		}
		if (p < end || op[0]) {
			char *raw = strndup(p, end - p);
			word = expand_one(raw);
			free(raw);
		}
		{
			int unset = !v || (colon && !*v);
			switch (op[0]) {
			case '-': if (unset) v = word; break;
			case '=': if (unset) { setvar(name, word); v = getvar(name); } break;
			case '+': v = unset ? "" : word; break;
			case '?':
				if (unset) {
					sh_warn("%s: %s", name, word && *word ? word : "parameter not set");
					if (!interactive) exit(1);
					v = "";
				}
				break;
			case '#': case '%':
				if (v) {
					char *r = strip_pattern(v, word, op[0] == '%', op[1] != 0);
					ex_value(e, r, quoted);
					free(r);
					free(word);
					return end + 1;
				}
				break;
			}
			ex_value(e, v, quoted);
		}
		free(word);
		return end + 1;
	}
	if (is_name_start((unsigned char)s[1])) {
		s++;
		while (is_name_char((unsigned char)*s) && n < sizeof(name) - 1) name[n++] = *s++;
		name[n] = 0;
		ex_value(e, getvar(name), quoted);
		return s;
	}
	if (s[1] && strchr("?$!#-0123456789", s[1])) {
		name[0] = s[1];
		name[1] = 0;
		ex_value(e, getvar(name), quoted);
		return s + 2;
	}
	if (s[1] == '@' || s[1] == '*') {
		int i;
		if (quoted && s[1] == '@') {
			for (i = 0; i < npargs; i++) {
				if (i && e->out && e->split) ex_end(e);
				else if (i) ex_value(e, " ", 1);
				ex_value(e, pargs[i], 1);
			}
		} else {
			for (i = 0; i < npargs; i++) {
				if (i) ex_value(e, " ", quoted);
				ex_value(e, pargs[i], quoted);
			}
		}
		return s + 2;
	}
	ex_addc(e, '$', quoted);
	return s + 1;
}

static const char *ex_backtick(struct exp *e, const char *s, int quoted)
{
	struct sb cmd = { 0 };
	char *out;
	sb_adds(&cmd, "");
	for (s++; *s && *s != '`'; s++) {
		if (*s == '\\' && s[1] && strchr("$`\\", s[1])) s++;
		sb_addc(&cmd, *s);
	}
	out = cmd_subst(cmd.s);
	ex_value(e, out, quoted);
	free(out);
	free(cmd.s);
	return *s ? s + 1 : s;
}

static void exp_raw(struct exp *e, const char *s, int heredoc)
{
	const char *start = s;
	while (*s) {
		char c = *s;
		if (heredoc) {
			if (c == '\\' && s[1] && strchr("$`\\\n", s[1])) {
				if (s[1] != '\n') ex_addc(e, s[1], 1);
				s += 2;
			} else if (c == '$') s = ex_dollar(e, s, 1);
			else if (c == '`') s = ex_backtick(e, s, 1);
			else { ex_addc(e, c, 1); s++; }
			continue;
		}
		if (c == '\'') {
			e->have = 1;
			for (s++; *s && *s != '\''; s++)
				ex_addc(e, *s, 1);
			if (*s) s++;
		} else if (c == '"') {
			if (!npargs && !strncmp(s, "\"$@\"", 4)) {   /* "$@" with no args: no field */
				s += 4;
				continue;
			}
			e->have = 1;
			for (s++; *s && *s != '"';) {
				if (*s == '\\' && s[1] && strchr("$`\"\\\n", s[1])) {
					if (s[1] != '\n') ex_addc(e, s[1], 1);
					s += 2;
				} else if (*s == '$') s = ex_dollar(e, s, 1);
				else if (*s == '`') s = ex_backtick(e, s, 1);
				else { ex_addc(e, *s, 1); s++; }
			}
			if (*s) s++;
		} else if (c == '\\') {
			if (s[1] == '\n') { s += 2; continue; }
			if (s[1]) ex_addc(e, s[1], 1);
			s += s[1] ? 2 : 1;
		} else if (c == '$') {
			s = ex_dollar(e, s, 0);
		} else if (c == '`') {
			s = ex_backtick(e, s, 0);
		} else if (c == '~' && s == start) {
			const char *end = s + 1, *home = NULL;
			char user[128];
			size_t ul;
			while (*end && *end != '/' && *end != ':') end++;
			ul = end - s - 1;
			if (ul == 0) home = getenv("HOME");
			else if (ul < sizeof(user)) {
				struct passwd *pw;
				memcpy(user, s + 1, ul);
				user[ul] = 0;
				pw = getpwnam(user);
				if (pw) home = pw->pw_dir;
			}
			if (home) {
				for (; *home; home++) ex_addc(e, *home, 1);
				s = end;
			} else {
				ex_addc(e, c, 0);
				s++;
			}
		} else {
			ex_addc(e, c, 0);
			s++;
		}
	}
}

/* expand words with field splitting and globbing */
static struct strv expand_words(char **words, int n)
{
	struct strv out = { 0 };
	struct exp e;
	int i;
	memset(&e, 0, sizeof(e));
	e.out = &out;
	e.split = 1;
	sb_adds(&e.lit, "");
	sb_adds(&e.pat, "");
	sv_push(&out, NULL);
	out.n = 0;
	for (i = 0; i < n; i++) {
		exp_raw(&e, words[i], 0);
		ex_end(&e);
	}
	free(e.lit.s);
	free(e.pat.s);
	return out;
}

/* expand to a single string (no splitting, no globbing) */
static char *expand_one(const char *raw)
{
	struct exp e;
	memset(&e, 0, sizeof(e));
	sb_adds(&e.lit, "");
	sb_adds(&e.pat, "");
	exp_raw(&e, raw, 0);
	free(e.pat.s);
	return sb_take(&e.lit);
}

static char *expand_pattern(const char *raw)
{
	struct exp e;
	memset(&e, 0, sizeof(e));
	sb_adds(&e.lit, "");
	sb_adds(&e.pat, "");
	exp_raw(&e, raw, 0);
	free(e.lit.s);
	return sb_take(&e.pat);
}

static char *expand_heredoc(const char *body)
{
	struct exp e;
	memset(&e, 0, sizeof(e));
	sb_adds(&e.lit, "");
	sb_adds(&e.pat, "");
	exp_raw(&e, body, 1);
	free(e.pat.s);
	return sb_take(&e.lit);
}

/* ================================================================ redirection */

struct saved { int fd, copy; };

static int heredoc_fd(struct redir *r)
{
	int p[2];
	pid_t pid;
	char *body = r->quoted ? xstrdup(r->body) : expand_heredoc(r->body);
	size_t len = strlen(body);
	if (pipe(p) < 0) { free(body); return -1; }
	if (len < 60000) {  /* fits in the pipe buffer: no helper process */
		uc_write_all(p[1], body, len);
		close(p[1]);
		free(body);
		return p[0];
	}
	fflush(NULL);
	pid = fork();
	if (pid == 0) {
		close(p[0]);
		uc_write_all(p[1], body, strlen(body));
		_exit(0);
	}
	close(p[1]);
	free(body);
	if (pid < 0) { close(p[0]); return -1; }
	return p[0];
}

static int apply_redirs(struct redir *r, struct saved *sv, int *nsv)
{
	fflush(stdout);
	fflush(stderr);
	for (; r; r = r->next) {
		int fd = -1, isdup = 0;
		char *t = NULL;
		if (r->type == R_HEREDOC) {
			fd = heredoc_fd(r);
		} else {
			t = expand_one(r->word);
			switch (r->type) {
			case R_IN: fd = open(t, O_RDONLY); break;
			case R_OUT: fd = open(t, O_WRONLY | O_CREAT | O_TRUNC, 0666); break;
			case R_APP: fd = open(t, O_WRONLY | O_CREAT | O_APPEND, 0666); break;
			case R_RDWR: fd = open(t, O_RDWR | O_CREAT, 0666); break;
			case R_DUP:
				isdup = 1;
				if (!strcmp(t, "-")) fd = -2;
				else if (isdigit((unsigned char)t[0])) fd = atoi(t);
				else { sh_warn("%s: bad file descriptor", t); free(t); return -1; }
				break;
			}
		}
		if (fd == -1) {
			sh_warn("%s: %s", t ? t : "here-document", strerror(errno));
			free(t);
			return -1;
		}
		free(t);
		if (sv && *nsv < 32) {
			sv[*nsv].fd = r->fd;
			sv[*nsv].copy = fcntl(r->fd, F_DUPFD_CLOEXEC, 10);
			(*nsv)++;
		}
		if (fd == -2) {
			close(r->fd);
		} else if (fd != r->fd) {
			if (dup2(fd, r->fd) < 0) {
				sh_warn("%d: %s", fd, strerror(errno));
				if (!isdup) close(fd);
				return -1;
			}
			if (!isdup) close(fd);
		}
	}
	return 0;
}

static void restore_redirs(struct saved *sv, int n)
{
	fflush(stdout);
	fflush(stderr);
	while (n-- > 0) {
		if (sv[n].copy >= 0) {
			dup2(sv[n].copy, sv[n].fd);
			close(sv[n].copy);
		} else {
			close(sv[n].fd);
		}
	}
}

/* ================================================================ processes */

static pid_t fork_child(void)
{
	pid_t pid;
	fflush(NULL);
	pid = fork();
	if (pid < 0) {
		sh_warn("fork: %s", strerror(errno));
	} else if (pid == 0) {
		signal(SIGINT, SIG_DFL);
		signal(SIGQUIT, SIG_DFL);
		signal(SIGTERM, SIG_DFL);
		signal(SIGTSTP, SIG_DFL);
		interactive = 0;
	}
	return pid;
}

static int wait_fg(pid_t pid)
{
	int st;
	if (pid < 0)
		return 127;
	while (waitpid(pid, &st, 0) < 0)
		if (errno != EINTR)
			return 127;
	if (WIFSIGNALED(st)) {
		if (WTERMSIG(st) == SIGINT && isatty(2)) fputc('\n', stderr);
		else if (WTERMSIG(st) != SIGPIPE && WTERMSIG(st) != SIGINT)
			fprintf(stderr, "%s%s\n", strsignal(WTERMSIG(st)), WCOREDUMP(st) ? " (core dumped)" : "");
		return 128 + WTERMSIG(st);
	}
	return WEXITSTATUS(st);
}

static void reap_children(int report)
{
	int st;
	pid_t p;
	while ((p = waitpid(-1, &st, WNOHANG)) > 0)
		if (report && p == last_bg)
			fprintf(stderr, "[%d] Done (%d)\n", (int)p,
				WIFEXITED(st) ? WEXITSTATUS(st) : 128 + WTERMSIG(st));
}

/* ================================================================ builtins */

static int bi_true(int argc, char **argv) { return 0; }
static int bi_false(int argc, char **argv) { return 1; }

static int bi_cd(int argc, char **argv)
{
	const char *d = argc > 1 ? argv[1] : getenv("HOME");
	char buf[PATH_MAX], *old = getcwd(buf, sizeof(buf)) ? xstrdup(buf) : NULL;
	int print = 0;
	if (d && !strcmp(d, "-")) {
		d = getenv("OLDPWD");
		print = 1;
	}
	if (!d) { sh_warn("cd: no directory"); free(old); return 1; }
	if (chdir(d) < 0) {
		sh_warn("cd: %s: %s", d, strerror(errno));
		free(old);
		return 1;
	}
	if (old) setvar("OLDPWD", old);
	if (getcwd(buf, sizeof(buf))) {
		setvar("PWD", buf);
		if (print) puts(buf);
	}
	free(old);
	return 0;
}

static int bi_pwd(int argc, char **argv)
{
	char buf[PATH_MAX];
	if (!getcwd(buf, sizeof(buf))) { sh_warn("pwd: %s", strerror(errno)); return 1; }
	puts(buf);
	return 0;
}

static int bi_exit(int argc, char **argv)
{
	exit(argc > 1 ? atoi(argv[1]) & 255 : last_status);
}

static int bi_return(int argc, char **argv)
{
	if (!func_depth) { sh_warn("return: not in a function"); return 1; }
	ret_flag = 1;
	return argc > 1 ? atoi(argv[1]) & 255 : last_status;
}

static int bi_break(int argc, char **argv)
{
	int n = argc > 1 ? atoi(argv[1]) : 1;
	if (!loop_depth) { sh_warn("%s: only meaningful in a loop", argv[0]); return 1; }
	if (n < 1) n = 1;
	if (n > loop_depth) n = loop_depth;
	if (argv[0][0] == 'b') brk_n = n;
	else cont = n;
	return 0;
}

static int bi_shift(int argc, char **argv)
{
	int n = argc > 1 ? atoi(argv[1]) : 1;
	if (n < 0 || n > npargs) { sh_warn("shift: count out of range"); return 1; }
	pargs += n;
	npargs -= n;
	return 0;
}

extern char **environ;

static int bi_export(int argc, char **argv)
{
	int i;
	if (argc < 2 || !strcmp(argv[1], "-p")) {
		char **e;
		for (e = environ; *e; e++) {
			char *eq = strchr(*e, '=');
			if (eq) printf("export %.*s='%s'\n", (int)(eq - *e), *e, eq + 1);
		}
		return 0;
	}
	for (i = 1; i < argc; i++) {
		char *eq = strchr(argv[i], '=');
		if (eq) {
			*eq = 0;
			setvar(argv[i], eq + 1);
			*eq = '=';
		} else if (!getenv(argv[i])) {
			setvar(argv[i], "");
		}
	}
	return 0;
}

static int bi_local(int argc, char **argv)
{
	int i;
	if (!func_depth) { sh_warn("local: not in a function"); return 1; }
	for (i = 1; i < argc; i++) {
		char *eq = strchr(argv[i], '=');
		struct local *l = xzalloc(sizeof(*l));
		const char *old;
		if (eq) *eq = 0;
		old = getenv(argv[i]);
		l->name = xstrdup(argv[i]);
		l->old = old ? xstrdup(old) : NULL;
		l->depth = func_depth;
		l->next = locals;
		locals = l;
		setvar(argv[i], eq ? eq + 1 : "");
		if (eq) *eq = '=';
	}
	return 0;
}

static int bi_unset(int argc, char **argv)
{
	int i, fn = 0;
	for (i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "-f")) { fn = 1; continue; }
		if (!strcmp(argv[i], "-v")) { fn = 0; continue; }
		if (fn) {
			struct func **f = &funcs;
			while (*f && strcmp((*f)->name, argv[i])) f = &(*f)->next;
			if (*f) *f = (*f)->next;
		} else {
			unsetenv(argv[i]);
		}
	}
	return 0;
}

static int bi_set(int argc, char **argv)
{
	int i;
	if (argc < 2) {
		char **e;
		for (e = environ; *e; e++) puts(*e);
		return 0;
	}
	for (i = 1; i < argc; i++) {
		const char *a = argv[i];
		if (!strcmp(a, "--")) { i++; break; }
		if ((a[0] == '-' || a[0] == '+') && a[1]) {
			int on = a[0] == '-';
			for (a++; *a; a++) {
				if (*a == 'e') opt_e = on;
				else if (*a == 'x') opt_x = on;
				else if (*a == 'o') { if (argv[i + 1]) i++; }
				else if (!strchr("ufhmnv", *a)) { sh_warn("set: -%c: unknown option", *a); return 1; }
			}
			continue;
		}
		break;
	}
	if (i < argc || (i > 1 && !strcmp(argv[i - 1], "--"))) {
		int n = argc - i, k;
		char **np = xmalloc(sizeof(char *) * (n + 1));
		for (k = 0; k < n; k++) np[k] = xstrdup(argv[i + k]);
		np[n] = NULL;
		pargs = np;
		npargs = n;
	}
	return 0;
}

static int bi_eval(int argc, char **argv)
{
	struct sb b = { 0 };
	int i, r;
	sb_adds(&b, "");
	for (i = 1; i < argc; i++) {
		if (i > 1) sb_addc(&b, ' ');
		sb_adds(&b, argv[i]);
	}
	r = eval_string(b.s, 0);
	free(b.s);
	return r;
}

static int bi_source(int argc, char **argv)
{
	char *data, *path = NULL;
	int r;
	if (argc < 2) { sh_warn("%s: filename argument required", argv[0]); return 2; }
	if (!strchr(argv[1], '/')) {
		/* search PATH, then the current directory */
		const char *p = getenv("PATH");
		while (p && *p && !path) {
			size_t l = strcspn(p, ":");
			char *f = xasprintf("%.*s/%s", (int)l, p, argv[1]);
			if (access(f, R_OK) == 0) path = f; else free(f);
			p += l;
			if (*p) p++;
		}
	}
	data = uc_read_file(path ? path : argv[1], NULL);
	free(path);
	if (!data) { sh_warn("%s: %s", argv[1], strerror(errno)); return 1; }
	r = eval_string(data, 0);
	free(data);
	return r;
}

static int bi_read(int argc, char **argv)
{
	int i = 1, raw = 0, nv, k;
	const char *prompt = NULL, *ifs = getenv("IFS");
	struct sb line = { 0 };
	char c, *p;
	ssize_t n;

	for (; i < argc && argv[i][0] == '-'; i++) {
		if (!strcmp(argv[i], "-r")) raw = 1;
		else if (!strcmp(argv[i], "-p") && i + 1 < argc) prompt = argv[++i];
		else if (!strcmp(argv[i], "--")) { i++; break; }
		else break;
	}
	if (!ifs) ifs = " \t\n";
	if (prompt && isatty(0)) { fputs(prompt, stderr); fflush(stderr); }
	sb_adds(&line, "");
	for (;;) {
		n = read(0, &c, 1);
		if (n <= 0) break;
		if (c == '\\' && !raw) {
			if (read(0, &c, 1) <= 0) break;
			if (c == '\n') continue;
			sb_addc(&line, c);
			continue;
		}
		if (c == '\n') break;
		sb_addc(&line, c);
	}
	nv = argc - i;
	p = line.s;
	if (nv == 0) {
		setvar("REPLY", p);
	} else {
		for (k = 0; k < nv; k++) {
			char *start;
			while (*p && strchr(ifs, *p) && isspace((unsigned char)*p)) p++;
			start = p;
			if (k == nv - 1) {
				char *e = p + strlen(p);
				while (e > p && strchr(ifs, e[-1]) && isspace((unsigned char)e[-1])) e--;
				*e = 0;
			} else {
				while (*p && !strchr(ifs, *p)) p++;
				if (*p) *p++ = 0;
			}
			setvar(argv[i + k], start);
		}
	}
	free(line.s);
	return n <= 0 && line.n == 0 ? 1 : (n <= 0);
}

static int bi_wait(int argc, char **argv)
{
	int st = 0, i;
	if (argc > 1) {
		for (i = 1; i < argc; i++) st = wait_fg((pid_t)atoi(argv[i]));
		return st;
	}
	while (wait(&st) > 0)
		;
	return 0;
}

static int bi_umask(int argc, char **argv)
{
	mode_t m;
	if (argc < 2) {
		m = umask(0);
		umask(m);
		printf("%04o\n", (unsigned)m);
		return 0;
	}
	if (uc_parse_mode(argv[1], 0, &m) < 0) { sh_warn("umask: bad mode"); return 1; }
	umask(m);
	return 0;
}

#if FEATURE_SH_EDIT
static int bi_history(int argc, char **argv);
#endif
static int bi_type(int argc, char **argv);

static const struct { const char *name; int (*fn)(int, char **); } builtins[] = {
	{":", bi_true}, {".", bi_source}, {"break", bi_break}, {"cd", bi_cd},
	{"continue", bi_break}, {"eval", bi_eval}, {"exit", bi_exit},
	{"export", bi_export}, {"false", bi_false},
#if FEATURE_SH_EDIT
	{"history", bi_history},
#endif
	{"local", bi_local}, {"pwd", bi_pwd}, {"read", bi_read}, {"return", bi_return},
	{"set", bi_set}, {"shift", bi_shift}, {"source", bi_source}, {"true", bi_true},
	{"type", bi_type}, {"umask", bi_umask}, {"unset", bi_unset}, {"wait", bi_wait},
};

static int find_builtin(const char *name)
{
	size_t i;
	for (i = 0; i < ARRAY_SIZE(builtins); i++)
		if (!strcmp(builtins[i].name, name))
			return (int)i;
	return -1;
}

static struct func *find_func(const char *name)
{
	struct func *f;
	for (f = funcs; f; f = f->next)
		if (!strcmp(f->name, name))
			return f;
	return NULL;
}

static char *path_lookup(const char *name)
{
	const char *p = getenv("PATH");
	if (!p) p = "/usr/local/bin:/usr/bin:/bin";
	while (*p) {
		size_t l = strcspn(p, ":");
		char *f = xasprintf("%.*s/%s", (int)(l ? l : 1), l ? p : ".", name);
		struct stat st;
		if (stat(f, &st) == 0 && S_ISREG(st.st_mode) && access(f, X_OK) == 0)
			return f;
		free(f);
		p += l;
		if (*p) p++;
	}
	return NULL;
}

static int bi_type(int argc, char **argv)
{
	int i, rc = 0;
	for (i = 1; i < argc; i++) {
		char *p;
		if (find_func(argv[i])) printf("%s is a function\n", argv[i]);
		else if (find_builtin(argv[i]) >= 0 || !strcmp(argv[i], "exec"))
			printf("%s is a shell builtin\n", argv[i]);
		else if (ucbox_has_applet(argv[i]) && FEATURE_PREFER_APPLETS)
			printf("%s is a ucbox built-in command\n", argv[i]);
		else if ((p = path_lookup(argv[i]))) { printf("%s is %s\n", argv[i], p); free(p); }
		else if (ucbox_has_applet(argv[i])) printf("%s is a ucbox built-in command\n", argv[i]);
		else { printf("%s: not found\n", argv[i]); rc = 1; }
	}
	return rc;
}

/* small, state-free commands that run inside the shell process */
static int is_inproc(const char *name)
{
	static const char *n[] = { "echo", "printf", "test", "[", NULL };
	int i;
	for (i = 0; n[i]; i++)
		if (!strcmp(name, n[i]))
			return ucbox_has_applet(name);
	return 0;
}

static int run_inproc(int argc, char **argv)
{
	jmp_buf jb;
	int r;
	fflush(stdout);
	uc_exit_jmp = &jb;
	r = setjmp(jb);
	if (r) {
		r--;
	} else {
		optind = 0;
		r = ucbox_run(argc, argv);
	}
	uc_exit_jmp = NULL;
	applet_name = "sh";
	fflush(stdout);
	clearerr(stdout);
	return r;
}

/* ================================================================ execution */

static int is_assignment(const char *w)
{
	const char *p = w;
	if (!is_name_start((unsigned char)*p)) return 0;
	while (is_name_char((unsigned char)*p)) p++;
	return *p == '=';
}

static void trace(char **argv)
{
	int i;
	fputs("+", stderr);
	for (i = 0; argv[i]; i++) fprintf(stderr, " %s", argv[i]);
	fputc('\n', stderr);
}

static int call_func(struct func *f, int argc, char **argv)
{
	char **op = pargs;
	int on = npargs, st;
	pargs = argv + 1;
	npargs = argc - 1;
	func_depth++;
	st = run_node(f->body, 0);
	if (ret_flag) {
		ret_flag = 0;
		st = last_status;
	}
	while (locals && locals->depth == func_depth) {
		struct local *l = locals;
		locals = l->next;
		if (l->old) setvar(l->name, l->old);
		else unsetenv(l->name);
		free(l->name);
		free(l->old);
		free(l);
	}
	func_depth--;
	pargs = op;
	npargs = on;
	return st;
}

static int run_simple(struct node *n, int flags)
{
	struct strv args, assigns = { 0 };
	struct saved sv[32];
	int nsv = 0, i = 0, st, b, k;
	struct func *f;
	pid_t pid;

	cs_status = 0;
	while (i < n->words.n && is_assignment(n->words.v[i])) {
		char *eq = strchr(n->words.v[i], '='), *val = expand_one(eq + 1);
		sv_push(&assigns, xasprintf("%.*s=%s", (int)(eq - n->words.v[i]), n->words.v[i], val));
		free(val);
		i++;
	}
	/* export/local NAME=$x: no field splitting of the values */
	if (i < n->words.n && (!strcmp(n->words.v[i], "export") || !strcmp(n->words.v[i], "local"))) {
		memset(&args, 0, sizeof(args));
		for (k = i; k < n->words.n; k++)
			sv_push(&args, expand_one(n->words.v[k]));
	} else {
		args = expand_words(n->words.v + i, n->words.n - i);
	}
	if (opt_x && (args.n || assigns.n)) {
		struct strv all = { 0 };
		for (k = 0; k < assigns.n; k++) sv_push(&all, assigns.v[k]);
		for (k = 0; k < args.n; k++) sv_push(&all, args.v[k]);
		trace(all.v);
		free(all.v);
	}
	if (args.n == 0) {
		for (k = 0; k < assigns.n; k++) {
			char *eq = strchr(assigns.v[k], '=');
			*eq = 0;
			setvar(assigns.v[k], eq + 1);
		}
		if (n->redir) {
			if (apply_redirs(n->redir, sv, &nsv) < 0) st = 1;
			else st = cs_status;
			restore_redirs(sv, nsv);
			return st;
		}
		return cs_status;
	}

	if (!strcmp(args.v[0], "exec")) {
		if (apply_redirs(n->redir, NULL, NULL) < 0)
			return 1;
		if (args.n == 1)
			return 0;
		for (k = 0; k < assigns.n; k++) putenv(assigns.v[k]);
		fflush(NULL);
		uc_exec(args.v + 1);
	}

	f = find_func(args.v[0]);
	b = f ? -1 : find_builtin(args.v[0]);
	if (f || b >= 0 || is_inproc(args.v[0])) {
		for (k = 0; k < assigns.n; k++) putenv(assigns.v[k]);
		if (apply_redirs(n->redir, sv, &nsv) < 0) {
			restore_redirs(sv, nsv);
			return 1;
		}
		if (f) st = call_func(f, args.n, args.v);
		else if (b >= 0) st = builtins[b].fn(args.n, args.v);
		else st = run_inproc(args.n, args.v);
		restore_redirs(sv, nsv);
		return st;
	}

	if (flags & EX_NOFORK) {
		pid = 0;
	} else {
		pid = fork_child();
		if (pid < 0) return 127;
	}
	if (pid == 0) {
		for (k = 0; k < assigns.n; k++) putenv(assigns.v[k]);
		if (apply_redirs(n->redir, NULL, NULL) < 0)
			_exit(1);
		applet_name = "sh";
		uc_exec(args.v);
	}
	return wait_fg(pid);
}

static int run_pipe(struct node *n)
{
	int i, prev = -1, p[2], st = 0;
	pid_t *pids = xmalloc(sizeof(pid_t) * n->nlist);
	for (i = 0; i < n->nlist; i++) {
		int last = i == n->nlist - 1;
		if (!last && pipe(p) < 0) {
			sh_warn("pipe: %s", strerror(errno));
			break;
		}
		pids[i] = fork_child();
		if (pids[i] == 0) {
			if (prev >= 0) { dup2(prev, 0); close(prev); }
			if (!last) { close(p[0]); dup2(p[1], 1); close(p[1]); }
			exit(run_node(n->list[i], EX_NOFORK));
		}
		if (prev >= 0) close(prev);
		if (!last) { close(p[1]); prev = p[0]; }
	}
	for (i = 0; i < n->nlist; i++) {
		int s = wait_fg(pids[i]);
		if (i == n->nlist - 1) st = s;
	}
	free(pids);
	return st;
}

static int loop_ctl(void)
{
	/* returns 1 to leave the current loop */
	if (brk_n) { brk_n--; return 1; }
	if (cont) {
		if (cont > 1) { cont--; return 1; }
		cont = 0;
	}
	return ret_flag != 0;
}

static int run_compound(struct node *n, int flags)
{
	int st = 0, c, i;
	pid_t pid;
	switch (n->type) {
	case N_SEQ:
		run_node(n->a, 0);
		if (brk_n || cont || ret_flag) return last_status;
		return run_node(n->b, flags);
	case N_AND: case N_OR:
		cond_depth++;
		st = run_node(n->a, 0);
		cond_depth--;
		if (brk_n || cont || ret_flag) return st;
		if ((st == 0) == (n->type == N_AND))
			st = run_node(n->b, flags);
		return st;
	case N_NOT:
		cond_depth++;
		st = !run_node(n->a, 0);
		cond_depth--;
		return st;
	case N_PIPE:
		return run_pipe(n);
	case N_BG:
		pid = fork_child();
		if (pid == 0) {
			signal(SIGINT, SIG_IGN);
			signal(SIGQUIT, SIG_IGN);
			exit(run_node(n->a, EX_NOFORK));
		}
		if (pid > 0) {
			last_bg = pid;
			if (isatty(2) && isatty(0)) fprintf(stderr, "[%d]\n", (int)pid);
		}
		return 0;
	case N_SUB:
		if (flags & EX_NOFORK)
			exit(run_node(n->a, EX_NOFORK));
		pid = fork_child();
		if (pid == 0)
			exit(run_node(n->a, EX_NOFORK));
		return wait_fg(pid);
	case N_GROUP:
		return run_node(n->a, flags);
	case N_IF:
		cond_depth++;
		c = run_node(n->a, 0);
		cond_depth--;
		if (brk_n || cont || ret_flag) return c;
		if (c == 0) return run_node(n->b, flags);
		return n->c ? run_node(n->c, flags) : 0;
	case N_WHILE: case N_UNTIL:
		loop_depth++;
		for (;;) {
			cond_depth++;
			c = run_node(n->a, 0);
			cond_depth--;
			if (brk_n || cont || ret_flag) { if (loop_ctl()) break; continue; }
			if ((c == 0) != (n->type == N_WHILE)) break;
			st = run_node(n->b, 0);
			if ((brk_n || cont || ret_flag) && loop_ctl()) break;
		}
		loop_depth--;
		return st;
	case N_FOR: {
		struct strv items;
		if (n->has_in) {
			items = expand_words(n->words.v, n->words.n);
		} else {
			memset(&items, 0, sizeof(items));
			for (i = 0; i < npargs; i++) sv_push(&items, xstrdup(pargs[i]));
		}
		loop_depth++;
		for (i = 0; i < items.n; i++) {
			setvar(n->name, items.v[i]);
			st = run_node(n->b, 0);
			if ((brk_n || cont || ret_flag) && loop_ctl()) break;
		}
		loop_depth--;
		return st;
	}
	case N_CASE: {
		char *w = expand_one(n->name);
		struct caseitem *ci;
		for (ci = n->cases; ci; ci = ci->next) {
			for (i = 0; i < ci->pats.n; i++) {
				char *p = expand_pattern(ci->pats.v[i]);
				int m = fnmatch(p, w, 0) == 0;
				free(p);
				if (m) {
					free(w);
					return run_node(ci->body, flags);
				}
			}
		}
		free(w);
		return 0;
	}
	case N_FUNC: {
		struct func *f = find_func(n->name);
		if (!f) {
			f = xzalloc(sizeof(*f));
			f->name = n->name;
			f->next = funcs;
			funcs = f;
		}
		f->body = n->a;
		return 0;
	}
	}
	return 0;
}

static int run_node(struct node *n, int flags)
{
	int st;
	if (!n)
		return 0;
	if (n->type == N_CMD) {
		st = run_simple(n, flags);
	} else if (n->redir && n->type != N_SUB) {
		struct saved sv[32];
		int nsv = 0;
		if (apply_redirs(n->redir, sv, &nsv) < 0) st = 1;
		else st = run_compound(n, 0);
		restore_redirs(sv, nsv);
	} else if (n->redir) { /* subshell with redirections */
		pid_t pid = fork_child();
		if (pid == 0) {
			if (apply_redirs(n->redir, NULL, NULL) < 0) _exit(1);
			exit(run_node(n->a, EX_NOFORK));
		}
		st = wait_fg(pid);
	} else {
		st = run_compound(n, flags);
	}
	last_status = st;
	if (opt_e && st && !cond_depth && !ret_flag &&
	    (n->type == N_CMD || n->type == N_PIPE || n->type == N_SUB))
		exit(st);
	return st;
}

/* parse and run a string; top: syntax errors are fatal (scripts) */
static int eval_string(const char *s, int top)
{
	struct lexer lx, *saved = L;
	volatile int st = 0;
	memset(&lx, 0, sizeof(lx));
	lx.src = s;
	L = &lx;
	for (;;) {
		struct node *n;
		volatile int r = setjmp(lx.jb);
		if (r) {
			st = last_status = 2;
			if (top && !interactive)
				exit(2);
			break;
		}
		n = parse_complete();
		if (!n && lx.eof)
			break;
		L = saved;           /* nested evals get their own lexer */
		st = run_node(n, 0);
		L = &lx;
		if (ret_flag || brk_n || cont)
			break;
	}
	L = saved;
	return st;
}

/* 0: complete, 1: needs more input, 2: syntax error */
static int check_complete(const char *s)
{
	struct lexer lx, *saved = L;
	int r;
	memset(&lx, 0, sizeof(lx));
	lx.src = s;
	lx.quiet = 1;
	L = &lx;
	r = setjmp(lx.jb);
	if (!r) {
		while (parse_complete() || !lx.eof)
			;
	}
	L = saved;
	return r == 2 ? 1 : r ? 2 : 0;
}

/* ================================================================ interactive */

static char *expand_prompt(const char *ps)
{
	struct sb b = { 0 };
	char buf[PATH_MAX];
	sb_adds(&b, "");
	for (; *ps; ps++) {
		if (*ps != '\\' || !ps[1]) { sb_addc(&b, *ps); continue; }
		switch (*++ps) {
		case 'u': {
			struct passwd *pw = getpwuid(geteuid());
			sb_adds(&b, pw ? pw->pw_name : "?");
			break;
		}
		case 'h': case 'H':
			if (gethostname(buf, sizeof(buf)) == 0) {
				buf[sizeof(buf) - 1] = 0;
				if (*ps == 'h') buf[strcspn(buf, ".")] = 0;
				sb_adds(&b, buf);
			}
			break;
		case 'w': case 'W':
			if (getcwd(buf, sizeof(buf))) {
				const char *home = getenv("HOME");
				size_t hl = home ? strlen(home) : 0;
				if (*ps == 'W') sb_adds(&b, strcmp(buf, "/") ? uc_basename(buf) : "/");
				else if (hl > 1 && !strncmp(buf, home, hl) && (buf[hl] == '/' || !buf[hl])) {
					sb_addc(&b, '~');
					sb_adds(&b, buf + hl);
				} else sb_adds(&b, buf);
			}
			break;
		case '$': sb_addc(&b, geteuid() ? '$' : '#'); break;
		case 'n': sb_addc(&b, '\n'); break;
		case 'e': sb_addc(&b, 033); break;
		case 'a': sb_addc(&b, 7); break;
		case '[': case ']': break;
		case '\\': sb_addc(&b, '\\'); break;
		default: sb_addc(&b, '\\'); sb_addc(&b, *ps);
		}
	}
	return sb_take(&b);
}

#if FEATURE_SH_EDIT
#define HIST_MAX 500
static char *hist[HIST_MAX];
static int nhist;
static char *hist_file;

static void hist_add(const char *line)
{
	size_t l = strlen(line);
	if (!l || (nhist && !strcmp(hist[nhist - 1], line)))
		return;
	if (nhist == HIST_MAX) {
		free(hist[0]);
		memmove(hist, hist + 1, sizeof(char *) * (HIST_MAX - 1));
		nhist--;
	}
	hist[nhist++] = xstrdup(line);
	if (hist_file) {
		FILE *f = fopen(hist_file, "a");
		if (f) { fprintf(f, "%s\n", line); fclose(f); }
	}
}

static void hist_load(void)
{
	const char *home = getenv("HOME");
	FILE *f;
	char *line = NULL;
	size_t cap = 0;
	ssize_t n;
	if (!home) return;
	hist_file = xasprintf("%s/.ucsh_history", home);
	if (!(f = fopen(hist_file, "r"))) return;
	while ((n = getline(&line, &cap, f)) > 0) {
		if (line[n - 1] == '\n') line[n - 1] = 0;
		if (!*line) continue;
		if (nhist == HIST_MAX) { free(hist[0]); memmove(hist, hist + 1, sizeof(char *) * (HIST_MAX - 1)); nhist--; }
		hist[nhist++] = xstrdup(line);
	}
	free(line);
	fclose(f);
	if (nhist >= HIST_MAX - 1) { /* compact the file */
		int i;
		if ((f = fopen(hist_file, "w"))) {
			for (i = 0; i < nhist; i++) fprintf(f, "%s\n", hist[i]);
			fclose(f);
		}
	}
}

/* store a multi-line command as one history line: newlines become "; "
 * except after words that continue a command (do, then, |, && ...) */
static char *join_lines(const char *s)
{
	static const char *soft[] = { "do", "then", "else", "{", "in", "|", "&&", "||", ";", "(", NULL };
	struct sb b = { 0 };
	int i;
	sb_adds(&b, "");
	for (; *s; s++) {
		int keep = 0;
		if (*s != '\n') {
			sb_addc(&b, *s);
			continue;
		}
		while (b.n && b.s[b.n - 1] == ' ')
			b.s[--b.n] = 0;
		if (!b.n)
			continue;
		for (i = 0; soft[i]; i++) {
			size_t l = strlen(soft[i]);
			if (b.n >= l && !strcmp(b.s + b.n - l, soft[i]) &&
			    (!isalpha((unsigned char)soft[i][0]) || b.n == l ||
			     strchr(" \t;|&(", b.s[b.n - l - 1])))
				keep = 1;
		}
		sb_adds(&b, keep ? " " : "; ");
	}
	return sb_take(&b);
}

static int bi_history(int argc, char **argv)
{
	int i;
	for (i = 0; i < nhist; i++) printf("%5d  %s\n", i + 1, hist[i]);
	return 0;
}

static struct termios tio_orig;

static int cols_of(const char *s, int n)
{
	int c = 0, i;
	for (i = 0; i < n; i++)
		if (((unsigned char)s[i] & 0xc0) != 0x80) c++;
	return c;
}

static void le_refresh(const char *prompt, const char *buf, int len, int pos)
{
	struct sb o = { 0 };
	int back = cols_of(buf + pos, len - pos);
	sb_adds(&o, "\r");
	sb_adds(&o, prompt);
	sb_addn(&o, buf, len);
	sb_adds(&o, "\033[K");
	if (back) {
		char t[16];
		snprintf(t, sizeof(t), "\033[%dD", back);
		sb_adds(&o, t);
	}
	uc_write_all(2, o.s, o.n);
	free(o.s);
}

static int cmp_str(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

static void cand_add(struct strv *c, const char *word, const char *name, const char *prefix_dir, int isdir)
{
	char *s;
	if (strncmp(name, word, strlen(word)))
		return;
	s = xasprintf("%s%s%s", prefix_dir, name, isdir ? "/" : "");
	sv_push(c, s);
}

/* TAB completion of commands (first word) or file names */
static void complete(char *buf, int *len, int *pos, int cap, const char *prompt, int again)
{
	int start = *pos, k, cmdpos;
	char word[1024];
	struct strv c = { 0 };
	size_t wl, common, i;

	while (start > 0 && !strchr(" \t;|&<>()", buf[start - 1])) start--;
	if (*pos - start >= (int)sizeof(word)) return;
	memcpy(word, buf + start, *pos - start);
	word[*pos - start] = 0;
	wl = strlen(word);
	for (k = start - 1; k >= 0 && (buf[k] == ' ' || buf[k] == '\t'); k--);
	cmdpos = k < 0 || strchr(";|&(", buf[k]);

	if (cmdpos && !strchr(word, '/')) {
		const char *p = getenv("PATH"), *a;
		size_t j;
		for (j = 0; j < ARRAY_SIZE(builtins); j++) cand_add(&c, word, builtins[j].name, "", 0);
		for (k = 0; (a = ucbox_applet_at(k)); k++) cand_add(&c, word, a, "", 0);
		while (p && *p) {
			size_t l = strcspn(p, ":");
			char *d = strndup(p, l);
			DIR *dir = opendir(d);
			struct dirent *de;
			if (dir) {
				while ((de = readdir(dir)))
					if (de->d_name[0] != '.') cand_add(&c, word, de->d_name, "", 0);
				closedir(dir);
			}
			free(d);
			p += l;
			if (*p) p++;
		}
	} else {
		char *slash = strrchr(word, '/'), *dir, *base, *pre;
		DIR *d;
		struct dirent *de;
		if (slash) {
			pre = strndup(word, slash - word + 1);
			dir = slash == word ? xstrdup("/") : strndup(word, slash - word);
			base = slash + 1;
		} else {
			pre = xstrdup("");
			dir = xstrdup(".");
			base = word;
		}
		if (dir[0] == '~') {
			char *e = expand_one(dir);
			free(dir);
			dir = e;
		}
		if ((d = opendir(dir))) {
			while ((de = readdir(d))) {
				struct stat st;
				char *full;
				if (de->d_name[0] == '.' && base[0] != '.') continue;
				if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
				full = uc_path_join(dir, de->d_name);
				cand_add(&c, base, de->d_name, pre, stat(full, &st) == 0 && S_ISDIR(st.st_mode));
				free(full);
			}
			closedir(d);
		}
		free(dir);
		free(pre);
	}
	if (!c.n) {
		uc_write_all(2, "\a", 1);
		return;
	}
	qsort(c.v, c.n, sizeof(char *), cmp_str);
	for (i = 1, k = 1; i < (size_t)c.n; i++)  /* unique */
		if (strcmp(c.v[i], c.v[k - 1])) c.v[k++] = c.v[i];
	c.n = k;
	common = strlen(c.v[0]);
	for (i = 1; i < (size_t)c.n; i++) {
		size_t j = 0;
		while (j < common && c.v[i][j] == c.v[0][j]) j++;
		common = j;
	}
	if (common > wl || c.n == 1) {
		struct sb ins = { 0 };
		size_t j;
		sb_adds(&ins, "");
		for (j = wl; j < common; j++) {
			if (strchr(" '\"\\$&;|<>()*?", c.v[0][j])) sb_addc(&ins, '\\');
			sb_addc(&ins, c.v[0][j]);
		}
		if (c.n == 1 && c.v[0][common - 1] != '/') sb_addc(&ins, ' ');
		if (*len + (int)ins.n < cap) {
			memmove(buf + *pos + ins.n, buf + *pos, *len - *pos);
			memcpy(buf + *pos, ins.s, ins.n);
			*len += ins.n;
			*pos += ins.n;
		}
		free(ins.s);
	} else if (again) {
		int w = 0, tw = uc_term_width(), per;
		for (i = 0; i < (size_t)c.n; i++) {
			const char *s = strrchr(c.v[i], '/');
			int l = (int)strlen(s && s[1] ? s + 1 : c.v[i]);
			if (l > w) w = l;
		}
		w += 2;
		per = tw / w ? tw / w : 1;
		fputs("\r\n", stderr);
		for (i = 0; i < (size_t)c.n; i++) {
			const char *s = c.v[i] + strlen(c.v[i]);
			if (s > c.v[i] && s[-1] == '/') s--;
			while (s > c.v[i] && s[-1] != '/') s--;
			fprintf(stderr, "%-*s", w, s);
			if ((int)(i % per) == per - 1 || i + 1 == (size_t)c.n) fputs("\r\n", stderr);
		}
	} else {
		uc_write_all(2, "\a", 1);
	}
	for (i = 0; i < (size_t)c.n; i++) free(c.v[i]);
	free(c.v);
	(void)prompt;
}

/* returns 0 with a line, -1 on EOF */
static int read_line_edit(const char *prompt, struct sb *out)
{
	char buf[4096], *scratch = NULL;
	int len = 0, pos = 0, hidx = nhist, lasttab = 0;
	struct termios raw;
	unsigned char ch;

	tcgetattr(0, &tio_orig);
	raw = tio_orig;
	raw.c_lflag &= ~(ICANON | ECHO | ISIG | IEXTEN);
	raw.c_iflag &= ~(IXON | ICRNL | INLCR);
	raw.c_cc[VMIN] = 1;
	raw.c_cc[VTIME] = 0;
	tcsetattr(0, TCSADRAIN, &raw);
	uc_write_all(2, prompt, strlen(prompt));

	for (;;) {
		ssize_t r = read(0, &ch, 1);
		int tab = 0;
		if (r <= 0) {
			if (r < 0 && errno == EINTR) continue;
			len = -1;
			break;
		}
		if (ch == '\r' || ch == '\n') break;
		switch (ch) {
		case 3: /* ^C */
			uc_write_all(2, "^C", 2);
			len = 0;
			goto done;
		case 4: /* ^D */
			if (!len) { len = -1; goto done; }
			if (pos < len) {
				int n = 1;
				while (pos + n < len && ((unsigned char)buf[pos + n] & 0xc0) == 0x80) n++;
				memmove(buf + pos, buf + pos + n, len - pos - n);
				len -= n;
			}
			break;
		case 127: case 8:
			if (pos > 0) {
				int n = 1;
				while (pos - n > 0 && ((unsigned char)buf[pos - n] & 0xc0) == 0x80) n++;
				memmove(buf + pos - n, buf + pos, len - pos);
				pos -= n;
				len -= n;
			}
			break;
		case 1: pos = 0; break;
		case 5: pos = len; break;
		case 2: while (pos > 0 && ((unsigned char)buf[--pos] & 0xc0) == 0x80) {} break;
		case 6: if (pos < len) { pos++; while (pos < len && ((unsigned char)buf[pos] & 0xc0) == 0x80) pos++; } break;
		case 11: len = pos; break;
		case 21: memmove(buf, buf + pos, len - pos); len -= pos; pos = 0; break;
		case 23: {
			int s = pos;
			while (s > 0 && buf[s - 1] == ' ') s--;
			while (s > 0 && buf[s - 1] != ' ') s--;
			memmove(buf + s, buf + pos, len - pos);
			len -= pos - s;
			pos = s;
			break;
		}
		case 12: uc_write_all(2, "\033[H\033[2J", 7); break;
		case 9:
			complete(buf, &len, &pos, sizeof(buf) - 1, prompt, lasttab);
			tab = 1;
			break;
		case 16: ch = 'A'; goto hist_nav;
		case 14: ch = 'B'; goto hist_nav;
		case 27: {
			unsigned char seq[3];
			if (read(0, seq, 1) <= 0 || read(0, seq + 1, 1) <= 0) break;
			if (seq[0] == '[' && seq[1] >= '0' && seq[1] <= '9') {
				if (read(0, seq + 2, 1) <= 0) break;
				if (seq[2] == '~') {
					if (seq[1] == '3' && pos < len) {
						int n = 1;
						while (pos + n < len && ((unsigned char)buf[pos + n] & 0xc0) == 0x80) n++;
						memmove(buf + pos, buf + pos + n, len - pos - n);
						len -= n;
					} else if (seq[1] == '1' || seq[1] == '7') pos = 0;
					else if (seq[1] == '4' || seq[1] == '8') pos = len;
				}
				break;
			}
			if (seq[0] != '[' && seq[0] != 'O') break;
			ch = seq[1];
			if (ch == 'C') { if (pos < len) { pos++; while (pos < len && ((unsigned char)buf[pos] & 0xc0) == 0x80) pos++; } break; }
			if (ch == 'D') { while (pos > 0 && ((unsigned char)buf[--pos] & 0xc0) == 0x80) {} break; }
			if (ch == 'H') { pos = 0; break; }
			if (ch == 'F') { pos = len; break; }
			if (ch != 'A' && ch != 'B') break;
		hist_nav:
			if (ch == 'A' && hidx > 0) {
				if (hidx == nhist) { free(scratch); scratch = strndup(buf, len); }
				hidx--;
			} else if (ch == 'B' && hidx < nhist) {
				hidx++;
			} else {
				break;
			}
			{
				const char *h = hidx == nhist ? (scratch ? scratch : "") : hist[hidx];
				len = (int)strlen(h);
				if (len > (int)sizeof(buf) - 1) len = sizeof(buf) - 1;
				memcpy(buf, h, len);
				pos = len;
			}
			break;
		}
		default:
			if (ch >= 32 && len < (int)sizeof(buf) - 1) {
				if (pos == len) {
					/* typing at the end: just echo (cheap on serial) */
					buf[pos++] = ch;
					len++;
					uc_write_all(2, &ch, 1);
					lasttab = 0;
					continue;
				}
				memmove(buf + pos + 1, buf + pos, len - pos);
				buf[pos++] = ch;
				len++;
			}
		}
		lasttab = tab;
		le_refresh(prompt, buf, len, pos);
	}
done:
	tcsetattr(0, TCSADRAIN, &tio_orig);
	uc_write_all(2, "\n", 1);
	free(scratch);
	if (len < 0)
		return -1;
	sb_addn(out, buf, len);
	return 0;
}
#endif

static int read_line_plain(FILE *in, const char *prompt, struct sb *out)
{
	char *line = NULL;
	size_t cap = 0;
	ssize_t n;
	if (prompt) { fputs(prompt, stderr); fflush(stderr); }
	n = getline(&line, &cap, in);
	if (n < 0) { free(line); return -1; }
	if (n && line[n - 1] == '\n') line[--n] = 0;
	sb_addn(out, line, n);
	free(line);
	return 0;
}

static int repl(FILE *in)
{
	const char *ps1, *ps2, *defps1 = NULL;
#if FEATURE_SH_EDIT
	int use_edit = 0;
#endif
	static char defps1_color[] = "\\[\\e[1;32m\\]\\u@\\h\\[\\e[0m\\]:\\[\\e[1;34m\\]\\w\\[\\e[0m\\]\\$ ";
	static char defps1_root[] = "\\[\\e[1;31m\\]\\u@\\h\\[\\e[0m\\]:\\[\\e[1;34m\\]\\w\\[\\e[0m\\]# ";

	if (interactive) {
#if FEATURE_SH_EDIT
		use_edit = isatty(0) && isatty(2);
		hist_load();
#endif
		defps1 = uc_use_color(2) ? (geteuid() ? defps1_color : defps1_root) : "\\u@\\h:\\w\\$ ";
	}
	for (;;) {
		struct sb cmd = { 0 };
		int r, first = 1;
		sb_adds(&cmd, "");
		if (interactive) reap_children(1);
		for (;;) {
			struct sb line = { 0 };
			char *prompt = NULL;
			if (interactive) {   /* PS1/PS2 may change at any time */
				ps1 = getenv("PS1");
				ps2 = getenv("PS2");
				prompt = expand_prompt(first ? (ps1 ? ps1 : defps1) : (ps2 ? ps2 : "> "));
			}
#if FEATURE_SH_EDIT
			r = use_edit ? read_line_edit(prompt, &line) : read_line_plain(in, prompt, &line);
#else
			r = read_line_plain(in, prompt, &line);
#endif
			free(prompt);
			if (r < 0) {
				free(line.s);
				if (cmd.n) {
					if (!interactive) eval_string(cmd.s, 1);
					else sh_warn("syntax error: unexpected end of file");
				}
				free(cmd.s);
				if (interactive) fputs("exit\n", stderr);
				return last_status;
			}
			if (!first) sb_addc(&cmd, '\n');
			if (line.s) sb_adds(&cmd, line.s);
			free(line.s);
			first = 0;
			r = check_complete(cmd.s);
			if (r != 1)
				break;
		}
#if FEATURE_SH_EDIT
		if (interactive) {
			char *h = join_lines(cmd.s), *p = h;
			while (*p == ' ') p++;
			if (*p) hist_add(p);
			free(h);
		}
#endif
		if (r == 2 && interactive) {
			eval_string(cmd.s, 0);   /* prints the error */
		} else {
			eval_string(cmd.s, 1);
		}
		free(cmd.s);
		fflush(stdout);
	}
}

int sh_main(int argc, char **argv)
{
	int i = 1, force_i = 0;
	const char *cmd = NULL;
	char buf[PATH_MAX];

	shell_pid = getpid();
	applet_name = "sh";
	arg0 = argv[0];
	for (; i < argc && argv[i][0] == '-' && argv[i][1]; i++) {
		const char *p;
		if (!strcmp(argv[i], "--")) { i++; break; }
		for (p = argv[i] + 1; *p; p++) {
			switch (*p) {
			case 'c':
				if (i + 1 >= argc) uc_die("-c requires an argument");
				cmd = argv[++i];
				goto opts_done_inner;
			case 'e': opt_e = 1; break;
			case 'x': opt_x = 1; break;
			case 'i': force_i = 1; break;
			case 'l': uc_login = 1; break;
			case 's': break;
			default: return uc_usage();
			}
		}
		continue;
	opts_done_inner:
		i++;
		break;
	}
	if (!getenv("PWD") && getcwd(buf, sizeof(buf)))
		setvar("PWD", buf);

	if (cmd) {
		if (i < argc) arg0 = argv[i++];
		pargs = argv + i;
		npargs = argc - i;
		return eval_string(cmd, 1);
	}
	if (i < argc) {
		char *data = uc_read_file(argv[i], NULL);
		if (!data) {
			sh_warn("%s: %s", argv[i], strerror(errno));
			return 127;
		}
		arg0 = argv[i];
		pargs = argv + i + 1;
		npargs = argc - i - 1;
		/* skip a #! line */
		return eval_string(data, 1);
	}
	pargs = argv + i;
	npargs = 0;
	interactive = force_i || (isatty(0) && isatty(2));
	if (uc_login) {   /* login shell: /etc/profile, then ~/.profile */
		const char *home = getenv("HOME");
		char *files[2], *d;
		int k;
		files[0] = xstrdup("/etc/profile");
		files[1] = home ? xasprintf("%s/.profile", home) : NULL;
		for (k = 0; k < 2; k++)
			if (files[k] && (d = uc_read_file(files[k], NULL))) {
				eval_string(d, 0);
				free(d);
			}
	}
	if (interactive) {
		const char *rc = getenv("ENV"), *home = getenv("HOME");
		char *rcfile = NULL;
		signal(SIGINT, SIG_IGN);
		signal(SIGQUIT, SIG_IGN);
		signal(SIGTERM, SIG_IGN);
		signal(SIGTSTP, SIG_IGN);
		if (rc) rcfile = expand_one(rc);
		else if (home) rcfile = xasprintf("%s/.ucshrc", home);
		if (rcfile && access(rcfile, R_OK) == 0) {
			char *d = uc_read_file(rcfile, NULL);
			if (d) { eval_string(d, 0); free(d); }
		}
		free(rcfile);
	}
	return repl(stdin);
}
