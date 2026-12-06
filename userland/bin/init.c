/* init - PID 1: sets up the environment, starts the Neutron desktop first, then the login shell, and respawns them.
 *
 * Boot order:  nwm (Neutron Desktop Environment)  ->  nsh on the console  ->  nwm again ...
 * If the desktop cannot start (no framebuffer) or the user leaves it ("Exit to Console",
 * Ctrl+Alt+Backspace), the console shell runs; leaving that shell (exit) starts the desktop again. */
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/wait.h>

static pid_t launch(const char *path) {
    pid_t pid = fork();
    if (pid == 0) {
        setpgid(0, 0);                       /* own foreground process group */
        tcsetpgrp(0, getpid());
        signal(SIGINT, SIG_DFL);
        signal(SIGQUIT, SIG_DFL);
        chdir("/home/user");
        char *a[] = { (char *)path, 0 };
        execv(a[0], a);
        printf("init: cannot run %s\n", path);
        _exit(127);
    }
    return pid;
}

static int run(const char *path) {
    pid_t pid = launch(path);
    if (pid < 0) { printf("init: fork failed\n"); sleep(1); return -1; }
    int st;
    while (waitpid(-1, &st, 0) != pid) ;      /* also reaps orphaned children */
    return WEXITSTATUS(st);
}

int main(void) {
    setenv("PATH", "/bin:/usr/bin:/usr/local/bin", 1);
    setenv("HOME", "/home/user", 1);
    setenv("USER", "root", 1);
    setenv("SHELL", "/bin/nsh", 1);
    setenv("TERM", "linux", 1);
    setsid();
    signal(SIGINT, SIG_IGN);                 /* Ctrl+C must never kill init */
    signal(SIGQUIT, SIG_IGN);
    for (;;) {
        printf("init: starting the Neutron desktop\n");
        int st = run("/bin/nwm");
        if (st != 0) printf("init: desktop not available (status %d), starting the console shell\n", st);
        else printf("init: left the desktop, starting the console shell (type 'exit' to return to it)\n");
        st = run("/bin/nsh");
        printf("\ninit: shell exited (status %d)\n", st);
    }
}
