/* main.c - start-up, prompt and the interactive loop. */
#include "2shell.h"

int last_status = 0;
int interactive = 0;
int should_exit = 0;
int exit_code   = 0;

/* ------------------------------------------------------------------ */
/* Interactive mode and main()                                         */
/* ------------------------------------------------------------------ */

void on_sigint(int sig) {
    (void)sig;
    ssize_t r = write(STDOUT_FILENO, "\n", 1);
    (void)r;
    rl_replace_line("", 0);
    rl_on_new_line();
    rl_redisplay();
    last_status = 130;
}

/* Y2K prompt:  [2Shell] ~/path >>     (">>" turns red and shows !N after an error) */
static void build_prompt(char *out, size_t size) {
    char cwd[PATH_MAX], shortp[PATH_MAX + 2], status[32] = "";
    const char *shown = cwd, *home = getenv("HOME");

    if (!getcwd(cwd, sizeof cwd)) strcpy(cwd, "?");
    if (home) {
        size_t n = strlen(home);
        if (n > 1 && strncmp(cwd, home, n) == 0 && (cwd[n] == '\0' || cwd[n] == '/')) {
            snprintf(shortp, sizeof shortp, "~%s", cwd + n);
            shown = shortp;
        }
    }
    if (last_status) snprintf(status, sizeof status, RED "!%d " RESET, last_status);

    snprintf(out, size,
             "\001\033]0;2Shell: %s\007\002"               /* terminal window title */
             BLUE "[" CYAN "2Shell" BLUE "]" RESET " "
             YELLOW "%s" RESET " %s%s>>" RESET " ",
             shown, shown, status, last_status ? RED : MAGENTA);
}

static void usage(void) {
    puts("Usage: 2shell [-c COMMAND] [FILE]\n"
         "  -c COMMAND   run COMMAND and exit\n"
         "  FILE         run the commands in FILE\n"
         "  -l, --login  act as a login shell\n"
         "  -v, --version, -h, --help");
}

static void interactive_loop(int login) {
    char prompt[PATH_MAX * 2 + 256], hist_path[PATH_MAX + 32] = "", rc_path[PATH_MAX + 32];
    const char *home = getenv("HOME");

    if (home) {
        snprintf(rc_path, sizeof rc_path, "%s/.2shellrc", home);
        run_file(rc_path);   /* missing file is fine */
        snprintf(hist_path, sizeof hist_path, "%s/.2shell_history", home);
    }
    using_history();
    stifle_history(2000);
    if (hist_path[0]) read_history(hist_path);

    rl_catch_signals = 0;
    signal(SIGINT, on_sigint);
    signal(SIGQUIT, SIG_IGN);
    signal(SIGTSTP, SIG_IGN);   /* no job control: Ctrl+Z is ignored */

    if (!login) printf("2Shell %s - Y2K edition. Type 'help' for help.\n", VERSION);

    while (!should_exit) {
        while (waitpid(-1, NULL, WNOHANG) > 0) {}   /* reap finished background jobs */
        build_prompt(prompt, sizeof prompt);
        char *input = readline(prompt);
        if (!input) { puts("exit"); break; }
        if (*input) {
            HIST_ENTRY *last = history_length ? history_get(history_length) : NULL;
            if (!last || strcmp(last->line, input) != 0) add_history(input);
        }
        run_line(input);
        free(input);
    }
    if (hist_path[0]) {
        write_history(hist_path);
        chmod(hist_path, 0600);
    }
}

int main(int argc, char **argv) {
    int login = argv[0] && argv[0][0] == '-';
    int force_interactive = 0;
    const char *cmdstr = NULL, *script = NULL;

    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "-c")) {
            if (i + 1 >= argc) { fprintf(stderr, "2Shell: error: -c needs an argument\n"); return 2; }
            cmdstr = argv[i + 1];
            break;
        } else if (!strcmp(a, "-l") || !strcmp(a, "--login")) login = 1;
        else if (!strcmp(a, "-i")) force_interactive = 1;
        else if (!strcmp(a, "-v") || !strcmp(a, "--version")) { puts("2Shell " VERSION); return 0; }
        else if (!strcmp(a, "-h") || !strcmp(a, "--help")) { usage(); return 0; }
        else if (!strcmp(a, "--")) { if (i + 1 < argc) script = argv[i + 1]; break; }
        else if (a[0] == '-' && a[1]) continue;   /* ignore other options, e.g. -e, -x */
        else { script = a; break; }
    }

    if (!getenv("PATH")) setenv("PATH", "/usr/local/bin:/usr/bin:/bin", 1);

    if (cmdstr) {
        run_line(cmdstr);
    } else if (script) {
        if (run_file(script) < 0) {
            fprintf(stderr, "2Shell: error: %s: %s\n", script, strerror(errno));
            return 127;
        }
    } else if (force_interactive || isatty(STDIN_FILENO)) {
        interactive = 1;
        interactive_loop(login);
    } else {
        run_stream(stdin);
    }
    return should_exit ? exit_code : last_status;
}
