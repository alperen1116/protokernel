/*
 * Neutron Shell (nsh) - shared declarations.
 * Source files: lexer.c (reads a line), exec.c (runs it), main.c (prompt, loop).
 */
#ifndef NSH_H
#define NSH_H

#define _GNU_SOURCE
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <glob.h>
#include <limits.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#include <readline/readline.h>
#include <readline/history.h>

#ifndef VERSION
#define VERSION "2.0"
#endif

#define MAXTOK   4096
#define MAXARG   256
#define MAXCMD   32
#define WORDMAX  8192

/* Neutron colour theme. \001 and \002 hide colour codes from readline. */
#define BLUE     "\001\033[1;34m\002"
#define CYAN     "\001\033[1;36m\002"
#define YELLOW   "\001\033[1;33m\002"
#define MAGENTA  "\001\033[1;35m\002"
#define RED      "\001\033[1;31m\002"
#define GREEN    "\001\033[1;32m\002"
#define BADGE    "\001\033[44;1;37m\002"
#define RESET    "\001\033[0m\002"
#define BANNER_ON  "\033[1;36m"
#define BANNER_OFF "\033[0m"

extern char **environ;

enum { T_WORD, T_PIPE, T_OR, T_AND, T_BG, T_SEMI,
       T_IN, T_OUT, T_APP, T_ERR, T_ERRAPP, T_ERR2OUT, T_END };

typedef struct { int kind; char *s; } Tok;

typedef struct {
    char *argv[MAXARG];
    int   argc;
    char *in, *out, *err;
    int   out_app, err_app, err2out;
} Cmd;

/* shell state (defined in main.c) */
extern int last_status;
extern int interactive;
extern int should_exit;
extern int exit_code;

/* lexer.c */
__attribute__((format(printf, 1, 2)))
void err(const char *fmt, ...);
int  lex(const char *s, Tok *t, int *n, const char **end, int dry);

/* exec.c */
int  alias_expand(const char *name, char ***words);
void run_line(const char *line);
void run_stream(FILE *f);
int  run_file(const char *path);

/* main.c */
void on_sigint(int sig);

#endif
