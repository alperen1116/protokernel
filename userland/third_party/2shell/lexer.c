/* lexer.c - turns one command into words and operators.
 *
 * It stops after the first ; && || or & so that the shell can run that part
 * before it reads the next one (that is why "X=1; echo $X" works).
 */
#include "2shell.h"

void err(const char *fmt, ...) {
    va_list ap;
    fflush(stdout);
    fprintf(stderr, "2Shell: error: ");
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
}

/* ------------------------------------------------------------------ */
/* Lexer: turns a line into words and operators.                       */
/* Handles quotes, backslashes, $VAR, ${VAR}, $?, $$, $(cmd), ~, *?[]  */
/* ------------------------------------------------------------------ */

typedef struct {
    char   w[WORDMAX];        /* the word itself                     */
    char   pat[2 * WORDMAX];  /* same word, as a glob pattern        */
    size_t wl, pl;
    int    active;            /* a word is being built (maybe empty) */
    int    glob;              /* unquoted * ? [ seen                 */
    int    bad;               /* error already reported              */
    int    dry;               /* skipped command: do not run $(...) or glob */
    Tok   *t;
    int   *n;
} Lex;

static void lx_reset(Lex *L) {
    L->wl = L->pl = 0;
    L->active = L->glob = 0;
}

static void lx_push(Lex *L, int kind, char *s) {
    if (*L->n >= MAXTOK) {
        if (!L->bad) err("line too long (too many words)");
        L->bad = 1;
        free(s);
        return;
    }
    L->t[*L->n].kind = kind;
    L->t[*L->n].s = s;
    (*L->n)++;
}

/* literal=1: the character must not act as a glob character */
static void lx_add(Lex *L, char c, int literal) {
    if (L->wl >= WORDMAX - 1 || L->pl >= 2 * WORDMAX - 3) {
        if (!L->bad) err("word too long");
        L->bad = 1;
        return;
    }
    L->w[L->wl++] = c;
    if (literal && strchr("*?[\\", c)) L->pat[L->pl++] = '\\';
    L->pat[L->pl++] = c;
    L->active = 1;
}

static void lx_flush(Lex *L) {
    if (!L->active) return;
    L->w[L->wl] = '\0';
    L->pat[L->pl] = '\0';
    if (L->glob && !L->dry) {
        glob_t g;
        memset(&g, 0, sizeof g);
        if (glob(L->pat, 0, NULL, &g) == 0 && g.gl_pathc > 0) {
            for (size_t i = 0; i < g.gl_pathc; i++)
                lx_push(L, T_WORD, strdup(g.gl_pathv[i]));
        } else {
            lx_push(L, T_WORD, strdup(L->w));
        }
        globfree(&g);
    } else {
        lx_push(L, T_WORD, strdup(L->w));
    }
    lx_reset(L);
}

/* Append an expanded value. Unquoted values are split at whitespace. */
static void lx_value(Lex *L, const char *v, int quoted) {
    for (; *v; v++) {
        if (!quoted && isspace((unsigned char)*v)) lx_flush(L);
        else lx_add(L, *v, 1);
    }
}

/* p points at '('. Returns the matching ')' or NULL. */
static const char *find_close(const char *p) {
    int depth = 0;
    for (; *p; p++) {
        if (*p == '(') depth++;
        else if (*p == ')') { if (--depth == 0) return p; }
        else if (*p == '\'') { p++; while (*p && *p != '\'') p++; if (!*p) return NULL; }
        else if (*p == '"') {
            p++;
            while (*p && *p != '"') { if (*p == '\\' && p[1]) p++; p++; }
            if (!*p) return NULL;
        }
    }
    return NULL;
}

/* Run "inner" in a child shell and return its output (caller frees). */
static char *cmd_subst(const char *inner) {
    int fd[2];
    if (pipe(fd) < 0) { err("pipe: %s", strerror(errno)); return strdup(""); }
    fflush(NULL);
    pid_t pid = fork();
    if (pid < 0) {
        err("fork: %s", strerror(errno));
        close(fd[0]); close(fd[1]);
        return strdup("");
    }
    if (pid == 0) {
        close(fd[0]);
        dup2(fd[1], STDOUT_FILENO);
        close(fd[1]);
        signal(SIGINT, SIG_DFL);
        interactive = 0;
        run_line(inner);
        fflush(NULL);
        _exit(should_exit ? exit_code : last_status);
    }
    close(fd[1]);
    size_t cap = 4096, len = 0;
    char *buf = malloc(cap);
    for (;;) {
        ssize_t r = read(fd[0], buf + len, cap - len - 1);
        if (r < 0) { if (errno == EINTR) continue; break; }
        if (r == 0) break;
        len += (size_t)r;
        if (cap - len < 2) {
            if (cap > (64u << 20)) break;
            cap *= 2;
            buf = realloc(buf, cap);
        }
    }
    close(fd[0]);
    int st;
    while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
    buf[len] = '\0';
    while (len > 0 && buf[len - 1] == '\n') buf[--len] = '\0';
    return buf;
}

/* *pp points just after a '$'. */
static void lx_expand(Lex *L, const char **pp, int quoted) {
    const char *p = *pp, *val = NULL;
    char name[256], num[32];

    if (*p == '?') {
        snprintf(num, sizeof num, "%d", last_status);
        val = num; p++;
    } else if (*p == '$') {
        snprintf(num, sizeof num, "%d", (int)getpid());
        val = num; p++;
    } else if (*p == '(') {
        const char *end = find_close(p);
        if (!end) {
            err("unterminated $(");
            L->bad = 1;
            *pp = p + strlen(p);
            return;
        }
        char *inner = strndup(p + 1, (size_t)(end - p - 1));
        char *out = L->dry ? strdup("") : cmd_subst(inner);
        lx_value(L, out, quoted);
        free(inner); free(out);
        *pp = end + 1;
        return;
    } else if (*p == '{') {
        const char *e = strchr(p, '}');
        if (!e || (size_t)(e - p - 1) >= sizeof name) {
            err("bad variable substitution");
            L->bad = 1;
            *pp = p + strlen(p);
            return;
        }
        memcpy(name, p + 1, (size_t)(e - p - 1));
        name[e - p - 1] = '\0';
        val = getenv(name);
        p = e + 1;
    } else if (isalpha((unsigned char)*p) || *p == '_') {
        size_t i = 0;
        while ((isalnum((unsigned char)*p) || *p == '_') && i < sizeof name - 1)
            name[i++] = *p++;
        name[i] = '\0';
        val = getenv(name);
    } else {
        lx_add(L, '$', 1);
        *pp = p;
        return;
    }
    if (val) lx_value(L, val, quoted);
    *pp = p;
}

int lex(const char *s, Tok *t, int *n, const char **end, int dry) {
    Lex *L = malloc(sizeof *L);
    const char *p = s;
    int rc = 0, stop = 0;
    L->t = t; L->n = n; L->bad = 0; L->dry = dry;
    lx_reset(L);

    while (*p && !L->bad && !stop) {
        char c = *p;

        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') { lx_flush(L); p++; continue; }
        if (c == '#' && !L->active) { p += strlen(p); break; }

        if (c == '\'') {
            p++; L->active = 1;
            while (*p && *p != '\'') lx_add(L, *p++, 1);
            if (!*p) { err("unterminated quote"); rc = -1; break; }
            p++; continue;
        }
        if (c == '"') {
            p++; L->active = 1;
            while (*p && *p != '"') {
                if (*p == '\\' && p[1] && strchr("\"\\$`", p[1])) { p++; lx_add(L, *p++, 1); }
                else if (*p == '$') { p++; lx_expand(L, &p, 1); }
                else lx_add(L, *p++, 1);
            }
            if (!*p) { err("unterminated quote"); rc = -1; break; }
            p++; continue;
        }
        if (c == '\\') {
            if (p[1]) { lx_add(L, p[1], 1); p += 2; } else p++;
            continue;
        }
        if (c == '$') { p++; lx_expand(L, &p, 0); continue; }
        if (c == '~' && !L->active &&
            (p[1] == '/' || p[1] == '\0' || isspace((unsigned char)p[1]))) {
            const char *h = getenv("HOME");
            if (h) { for (; *h; h++) lx_add(L, *h, 1); }
            else lx_add(L, '~', 1);
            p++; continue;
        }
        if (c == '*' || c == '?' || c == '[') {
            L->glob = 1; lx_add(L, c, 0); p++; continue;
        }
        if (c == '|' || c == '&' || c == ';' || c == '<' || c == '>') {
            /* "2>" and "2>>" and "2>&1" */
            if (c == '>' && L->active && L->wl == 1 && L->w[0] == '2' && !L->glob) {
                lx_reset(L);
                if (p[1] == '&' && p[2] == '1') { lx_push(L, T_ERR2OUT, NULL); p += 3; }
                else if (p[1] == '>')           { lx_push(L, T_ERRAPP, NULL);  p += 2; }
                else                            { lx_push(L, T_ERR, NULL);     p += 1; }
                continue;
            }
            lx_flush(L);
            switch (c) {
            case '|': if (p[1] == '|') { lx_push(L, T_OR, NULL);  p += 2; stop = 1; }
                      else             { lx_push(L, T_PIPE, NULL); p += 1; } break;
            case '&': if (p[1] == '&') { lx_push(L, T_AND, NULL); p += 2; }
                      else             { lx_push(L, T_BG, NULL);  p += 1; }
                      stop = 1; break;
            case ';': lx_push(L, T_SEMI, NULL); p++; stop = 1; break;
            case '<': lx_push(L, T_IN, NULL);   p++; break;
            case '>': if (p[1] == '>') { lx_push(L, T_APP, NULL); p += 2; }
                      else             { lx_push(L, T_OUT, NULL); p += 1; } break;
            }
            continue;
        }
        lx_add(L, c, 1);
        p++;
    }
    if (rc == 0 && !L->bad) lx_flush(L);
    if (L->bad) rc = -1;
    *end = p;
    free(L);
    return rc;
}
