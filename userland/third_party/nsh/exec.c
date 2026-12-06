/* exec.c - built-in commands and running pipelines. */
#include <pwd.h>
#include "nsh.h"

/* ------------------------------------------------------------------ */
/* Built-in commands                                                   */
/* ------------------------------------------------------------------ */

static const char *builtin_names[] = {
    "cd", "exit", "help", "pwd", "export", "unset", "history",
    "source", ".", "alias", "unalias", "type", NULL
};

static int is_builtin(const char *name) {
    for (int i = 0; builtin_names[i]; i++)
        if (strcmp(name, builtin_names[i]) == 0) return 1;
    return 0;
}

static int is_assignment(const char *s) {
    if (!(isalpha((unsigned char)*s) || *s == '_')) return 0;
    while (*s && *s != '=') {
        if (!(isalnum((unsigned char)*s) || *s == '_')) return 0;
        s++;
    }
    return *s == '=';
}

static void do_assignment(const char *s) {
    const char *eq = strchr(s, '=');
    char name[256];
    size_t n = (size_t)(eq - s);
    if (n >= sizeof name) { err("variable name too long"); return; }
    memcpy(name, s, n);
    name[n] = '\0';
    setenv(name, eq + 1, 1);
}

static int bi_cd(char **a) {
    const char *dir = a[1];
    char old[PATH_MAX], cwd[PATH_MAX];
    int print = 0;

    if (a[1] && a[2]) { err("cd: too many arguments"); return 1; }
    if (!dir) {
        dir = getenv("HOME");
        if (!dir) { err("cd: HOME is not set"); return 1; }
    } else if (strcmp(dir, "-") == 0) {
        dir = getenv("OLDPWD");
        if (!dir) { err("cd: OLDPWD is not set"); return 1; }
        print = 1;
    }
    if (!getcwd(old, sizeof old)) old[0] = '\0';
    if (chdir(dir) != 0) { err("cd: %s: %s", dir, strerror(errno)); return 1; }
    if (old[0]) setenv("OLDPWD", old, 1);
    if (getcwd(cwd, sizeof cwd)) {
        setenv("PWD", cwd, 1);
        if (print) puts(cwd);
    }
    return 0;
}

static int bi_pwd(void) {
    char cwd[PATH_MAX];
    if (!getcwd(cwd, sizeof cwd)) { err("pwd: %s", strerror(errno)); return 1; }
    puts(cwd);
    return 0;
}

static int bi_export(char **a) {
    if (!a[1]) {
        for (char **e = environ; e && *e; e++) puts(*e);
        return 0;
    }
    for (int i = 1; a[i]; i++) {
        if (strchr(a[i], '=')) {
            if (is_assignment(a[i])) do_assignment(a[i]);
            else { err("export: not a valid identifier: %s", a[i]); return 1; }
        }
    }
    return 0;
}

static int bi_unset(char **a) {
    for (int i = 1; a[i]; i++) unsetenv(a[i]);
    return 0;
}

static int bi_history(void) {
    HIST_ENTRY **h = history_list();
    if (!h) return 0;
    for (int i = 0; h[i]; i++) printf("%5d  %s\n", i + history_base, h[i]->line);
    return 0;
}

static int bi_exit(char **a) {
    if (a[1]) {
        char *e;
        long v = strtol(a[1], &e, 10);
        if (*e) { err("exit: %s: numeric argument required", a[1]); v = 2; }
        exit_code = (int)(v & 255);
    } else {
        exit_code = last_status;
    }
    should_exit = 1;
    return exit_code;
}

/* Small fastfetch-style logo: a neutron-star atom. */
static const char *logo[7] = {
    "    .---.    ",
    "  .'  .  '.  ",
    " /  .-N-.  \\ ",
    "|  ( * * )  |",
    " \\  '-.-'  / ",
    "  '.  '  .'  ",
    "    '---'    ",
};

static int bi_help(void) {
    int color = isatty(STDOUT_FILENO);
    const char *c_line  = color ? "\033[1;36m" : "";   /* cyan    */
    const char *c_blue  = color ? "\033[1;34m" : "";   /* blue    */
    const char *c_text  = color ? "\033[1;37m" : "";   /* white   */
    const char *c_key   = color ? "\033[1;33m" : "";   /* yellow  */
    const char *c_off   = color ? "\033[0m" : "";
    const char *row_color[7] = { c_line, c_blue, c_blue, c_text, c_blue, c_blue, c_line };

    char host[128] = "localhost";
    gethostname(host, sizeof host - 1);
    const char *user = getenv("USER");
    if (!user) { struct passwd *pw = getpwuid(getuid()); user = pw ? pw->pw_name : "user"; }

    char info[7][160];
    snprintf(info[0], sizeof info[0], "%s%s%s@%s%s%s", c_line, user, c_off, c_line, host, c_off);
    snprintf(info[1], sizeof info[1], "%s----------------------%s", c_line, c_off);
    snprintf(info[2], sizeof info[2], "%sShell%s    Neutron Shell %s (nsh)", c_key, c_off, VERSION);
    snprintf(info[3], sizeof info[3], "%sTheme%s    Neutron blue", c_key, c_off);
    snprintf(info[4], sizeof info[4], "%sBuilt in%s cd pwd export unset alias unalias type history source exit help", c_key, c_off);
    snprintf(info[5], sizeof info[5], "%sConfig%s   ~/.nshrc", c_key, c_off);
    snprintf(info[6], sizeof info[6], "%sHistory%s  ~/.nsh_history", c_key, c_off);

    putchar('\n');
    for (int i = 0; i < 7; i++)
        printf("  %s%s%s   %s\n", row_color[i], logo[i], c_off, info[i]);

    printf("\n%sSyntax%s\n", c_key, c_off);
    puts("  cmd | cmd         pipes");
    puts("  > >> < 2> 2>>     redirection (2>&1 also works)");
    puts("  ; && || &         command lists and background jobs");
    puts("  \"..\" '..' \\x      quotes and escapes");
    puts("  $VAR ${VAR} $? $(cmd) ~ * ? [..]   expansions");
    puts("  NAME=value        set a variable;  alias ll='ls -l'  defines a shortcut");
    printf("%sKeys%s\n", c_key, c_off);
    puts("  Up/Down history   Tab completion   Ctrl+C cancel   Ctrl+D exit");
    puts("  Try: neofetch  top  find  sort  calc  (type 'ls /bin' for all commands)\n");
    return 0;
}

/* ---- aliases ---- */
#define MAXALIAS 32
#define ALWORDS 8
static struct { char name[32]; char *w[ALWORDS]; int nw; char *body; } aliases[MAXALIAS];
static int naliases;

static int alias_find(const char *n) {
    for (int i = 0; i < naliases; i++) if (!strcmp(aliases[i].name, n)) return i;
    return -1;
}
static void alias_set(const char *name, const char *val) {
    int i = alias_find(name);
    if (i < 0) {
        if (naliases >= MAXALIAS) { err("alias: table full"); return; }
        i = naliases++;
        snprintf(aliases[i].name, sizeof aliases[i].name, "%s", name);
    } else free(aliases[i].body);
    aliases[i].body = strdup(val);
    aliases[i].nw = 0;
    for (char *p = strtok(aliases[i].body, " \t"); p && aliases[i].nw < ALWORDS; p = strtok(NULL, " \t"))
        aliases[i].w[aliases[i].nw++] = p;
}
/* If argv[0] is an alias, return its words (they stay valid until the alias changes). */
int alias_expand(const char *name, char ***words) {
    int i = alias_find(name);
    if (i < 0 || !aliases[i].nw) return 0;
    *words = aliases[i].w;
    return aliases[i].nw;
}
static int bi_alias(char **a) {
    if (!a[1]) {
        for (int i = 0; i < naliases; i++) {
            printf("alias %s='", aliases[i].name);
            for (int k = 0; k < aliases[i].nw; k++) printf("%s%s", k ? " " : "", aliases[i].w[k]);
            puts("'");
        }
        return 0;
    }
    for (int i = 1; a[i]; i++) {
        char *eq = strchr(a[i], '=');
        if (!eq) {
            int k = alias_find(a[i]);
            if (k < 0) { err("alias: %s: not found", a[i]); return 1; }
            printf("alias %s='", aliases[k].name);
            for (int j = 0; j < aliases[k].nw; j++) printf("%s%s", j ? " " : "", aliases[k].w[j]);
            puts("'");
        } else {
            char name[32];
            size_t n = (size_t)(eq - a[i]);
            if (n == 0 || n >= sizeof name) { err("alias: bad name"); return 1; }
            memcpy(name, a[i], n); name[n] = 0;
            alias_set(name, eq + 1);
        }
    }
    return 0;
}
static int bi_unalias(char **a) {
    int rc = 0;
    for (int i = 1; a[i]; i++) {
        int k = alias_find(a[i]);
        if (k < 0) { err("unalias: %s: not found", a[i]); rc = 1; continue; }
        free(aliases[k].body);
        aliases[k] = aliases[--naliases];
    }
    return rc;
}
static int bi_type(char **a) {
    int rc = 0;
    for (int i = 1; a[i]; i++) {
        if (alias_find(a[i]) >= 0) { printf("%s is an alias\n", a[i]); continue; }
        if (is_builtin(a[i])) { printf("%s is a shell builtin\n", a[i]); continue; }
        char *path = getenv("PATH"), full[PATH_MAX];
        int found = 0;
        if (strchr(a[i], '/')) { if (access(a[i], X_OK) == 0) { printf("%s is %s\n", a[i], a[i]); found = 1; } }
        else if (path) {
            char *dup = strdup(path);
            for (char *d = strtok(dup, ":"); d && !found; d = strtok(NULL, ":")) {
                snprintf(full, sizeof full, "%s/%s", d, a[i]);
                if (access(full, X_OK) == 0) { printf("%s is %s\n", a[i], full); found = 1; }
            }
            free(dup);
        }
        if (!found) { printf("%s: not found\n", a[i]); rc = 1; }
    }
    return rc;
}

static int run_builtin(char **a) {
    const char *n = a[0];
    if (!strcmp(n, "cd"))      return bi_cd(a);
    if (!strcmp(n, "pwd"))     return bi_pwd();
    if (!strcmp(n, "export"))  return bi_export(a);
    if (!strcmp(n, "unset"))   return bi_unset(a);
    if (!strcmp(n, "history")) return bi_history();
    if (!strcmp(n, "exit"))    return bi_exit(a);
    if (!strcmp(n, "help"))    return bi_help();
    if (!strcmp(n, "alias"))   return bi_alias(a);
    if (!strcmp(n, "unalias")) return bi_unalias(a);
    if (!strcmp(n, "type"))    return bi_type(a);
    if (!strcmp(n, "source") || !strcmp(n, ".")) {
        if (!a[1]) { err("%s: file name required", n); return 2; }
        if (run_file(a[1]) < 0) { err("%s: %s: %s", n, a[1], strerror(errno)); return 1; }
        return last_status;
    }
    return 127;
}

/* ------------------------------------------------------------------ */
/* Running commands                                                    */
/* ------------------------------------------------------------------ */

static int apply_redirs(const Cmd *c) {
    int fd;
    if (c->in) {
        fd = open(c->in, O_RDONLY);
        if (fd < 0) { err("%s: %s", c->in, strerror(errno)); return -1; }
        dup2(fd, STDIN_FILENO); close(fd);
    }
    if (c->out) {
        fd = open(c->out, O_WRONLY | O_CREAT | (c->out_app ? O_APPEND : O_TRUNC), 0666);
        if (fd < 0) { err("%s: %s", c->out, strerror(errno)); return -1; }
        dup2(fd, STDOUT_FILENO); close(fd);
    }
    if (c->err) {
        fd = open(c->err, O_WRONLY | O_CREAT | (c->err_app ? O_APPEND : O_TRUNC), 0666);
        if (fd < 0) { err("%s: %s", c->err, strerror(errno)); return -1; }
        dup2(fd, STDERR_FILENO); close(fd);
    } else if (c->err2out) {
        dup2(STDOUT_FILENO, STDERR_FILENO);
    }
    return 0;
}

static int decode_status(int st, int report) {
    if (WIFEXITED(st)) return WEXITSTATUS(st);
    if (WIFSIGNALED(st)) {
        int sig = WTERMSIG(st);
        if (report) {
            if (sig == SIGINT) fputc('\n', stderr);
            else if (sig != SIGPIPE)
                fprintf(stderr, "%s%s\n", strsignal(sig), WCOREDUMP(st) ? " (core dumped)" : "");
        }
        return 128 + sig;
    }
    return 1;
}

static int run_pipeline(Cmd *c, int n, int bg) {
    /* One command, no background: builtins and NAME=value run in the shell itself */
    if (n == 1 && !bg && c[0].argc > 0) {
        char **a = c[0].argv;
        if (c[0].argc == 1 && is_assignment(a[0])) { do_assignment(a[0]); return 0; }
        if (is_builtin(a[0])) {
            int s0 = dup(0), s1 = dup(1), s2 = dup(2), st;
            if (apply_redirs(&c[0]) < 0) st = 1;
            else st = run_builtin(a);
            fflush(stdout);
            dup2(s0, 0); dup2(s1, 1); dup2(s2, 2);
            close(s0); close(s1); close(s2);
            return st;
        }
    }

    pid_t pids[MAXCMD];
    int started = 0, prev = -1, failed = 0;

    for (int i = 0; i < n; i++) {
        int fd[2] = { -1, -1 };
        if (i < n - 1 && pipe(fd) < 0) { err("pipe: %s", strerror(errno)); failed = 1; break; }
        fflush(NULL);
        pid_t pid = fork();
        if (pid < 0) {
            err("fork: %s", strerror(errno));
            if (fd[0] != -1) { close(fd[0]); close(fd[1]); }
            failed = 1;
            break;
        }
        if (pid == 0) {
            signal(SIGINT, bg ? SIG_IGN : SIG_DFL);
            signal(SIGQUIT, SIG_DFL);
            if (prev != -1) { dup2(prev, STDIN_FILENO); close(prev); }
            else if (bg && !c[i].in) {
                int z = open("/dev/null", O_RDONLY);
                if (z >= 0) { dup2(z, STDIN_FILENO); close(z); }
            }
            if (fd[1] != -1) { dup2(fd[1], STDOUT_FILENO); close(fd[1]); close(fd[0]); }
            if (apply_redirs(&c[i]) < 0) _exit(1);
            if (c[i].argc == 0) _exit(0);
            if (is_builtin(c[i].argv[0])) {
                int st = run_builtin(c[i].argv);
                fflush(NULL);
                _exit(st);
            }
            execvp(c[i].argv[0], c[i].argv);
            if (errno == ENOENT) {
                err("command not found: %s", c[i].argv[0]);
                _exit(127);
            }
            err("%s: %s", c[i].argv[0], strerror(errno));
            _exit(126);
        }
        pids[started++] = pid;
        if (prev != -1) close(prev);
        if (fd[1] != -1) close(fd[1]);
        prev = fd[0];
    }
    if (prev != -1) close(prev);

    if (bg) {
        if (interactive && started > 0) fprintf(stderr, "[%d]\n", (int)pids[started - 1]);
        return failed ? 1 : 0;
    }

    int status = failed ? 1 : 0;
    if (interactive) signal(SIGINT, SIG_IGN);
    for (int i = 0; i < started; i++) {
        int st;
        while (waitpid(pids[i], &st, 0) < 0 && errno == EINTR) {}
        if (i == started - 1 && !failed) status = decode_status(st, 1);
    }
    if (interactive) signal(SIGINT, on_sigint);
    return status;
}

static void syntax(const char *near) {
    err("syntax error near %s", near);
    last_status = 2;
}

static const char *tokname(int k) {
    switch (k) {
    case T_PIPE: return "'|'";
    case T_OR:   return "'||'";
    case T_AND:  return "'&&'";
    case T_BG:   return "'&'";
    case T_SEMI: return "';'";
    default:     return "end of line";
    }
}

/* Run one pipeline taken from t[0..n). Returns the list operator that ended
 * it (T_END at end of line), or -1 after a syntax error. */
static int run_segment(Tok *t, int n, int skip) {
    Cmd cmds[MAXCMD];
    int nc = 0, i = 0;
    memset(&cmds[0], 0, sizeof cmds[0]);

    for (; i < n; i++) {
        int k = t[i].kind;
        Cmd *c = &cmds[nc];
        if (k == T_WORD) {
            if (c->argc >= MAXARG - 1) { err("too many arguments"); last_status = 2; return -1; }
            char **aw;
            int an;
            if (c->argc == 0 && (an = alias_expand(t[i].s, &aw)) > 0 && strcmp(aw[0], t[i].s) != 0) {
                for (int q = 0; q < an && c->argc < MAXARG - 1; q++) c->argv[c->argc++] = aw[q];
                continue;
            }
            c->argv[c->argc++] = t[i].s;
        } else if (k == T_ERR2OUT) {
            c->err2out = 1;
        } else if (k == T_IN || k == T_OUT || k == T_APP || k == T_ERR || k == T_ERRAPP) {
            if (i + 1 >= n || t[i + 1].kind != T_WORD) { syntax("redirection"); return -1; }
            char *target = t[++i].s;
            if (k == T_IN) c->in = target;
            else if (k == T_OUT || k == T_APP) { c->out = target; c->out_app = (k == T_APP); }
            else { c->err = target; c->err_app = (k == T_ERRAPP); }
        } else if (k == T_PIPE) {
            if (c->argc == 0 && !c->in && !c->out && !c->err && !c->err2out) {
                syntax("'|'"); return -1;
            }
            if (++nc >= MAXCMD) { err("pipeline too long"); last_status = 2; return -1; }
            memset(&cmds[nc], 0, sizeof cmds[nc]);
        } else {
            break;   /* ; && || & */
        }
    }

    int op = (i < n) ? t[i].kind : T_END;
    Cmd *c = &cmds[nc];
    if (c->argc == 0 && !c->in && !c->out && !c->err && !c->err2out) {
        syntax(nc > 0 ? "'|'" : tokname(op));
        return -1;
    }
    nc++;
    if (!skip) last_status = run_pipeline(cmds, nc, op == T_BG);
    return op;
}

/* Read and run a line one part at a time, so that variables set by an
 * earlier part (X=1; echo $X) and $? are already correct for the next. */
void run_line(const char *line) {
    Tok *t = calloc(MAXTOK, sizeof *t);
    const char *p = line;
    int prev_op = T_SEMI;

    while (!should_exit) {
        int skip = (prev_op == T_AND && last_status != 0) ||
                   (prev_op == T_OR  && last_status == 0);
        int n = 0;
        const char *end = p;
        int rc = lex(p, t, &n, &end, skip);
        int op = T_END;

        if (rc == 0 && n == 0) {
            if (prev_op == T_AND || prev_op == T_OR) syntax("end of line");
            break;
        }
        if (rc < 0) last_status = 2;
        else op = run_segment(t, n, skip);

        for (int i = 0; i < n; i++) { free(t[i].s); t[i].s = NULL; }
        if (rc < 0 || op < 0 || op == T_END) break;
        prev_op = op;
        p = end;
    }
    free(t);
}

void run_stream(FILE *f) {
    char *line = NULL;
    size_t cap = 0;
    while (!should_exit && getline(&line, &cap, f) >= 0) run_line(line);
    free(line);
}

int run_file(const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    run_stream(f);
    fclose(f);
    return 0;
}
