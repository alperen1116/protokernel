/* init - PID 1: sets up the environment, starts the login shell and respawns it. */
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/wait.h>

int main(void) {
    setenv("PATH", "/bin:/usr/bin:/usr/local/bin", 1);
    setenv("HOME", "/home/user", 1);
    setenv("USER", "root", 1);
    setenv("SHELL", "/bin/2shell", 1);
    setenv("TERM", "linux", 1);
    setsid();
    signal(SIGINT, SIG_IGN);                 /* Ctrl+C must never kill init */
    signal(SIGQUIT, SIG_IGN);
    for (;;) {
        pid_t pid = fork();
        if (pid == 0) {
            setpgid(0, 0);                       /* the shell gets its own foreground group */
            tcsetpgrp(0, getpid());
            signal(SIGINT, SIG_DFL);
            signal(SIGQUIT, SIG_DFL);
            chdir("/home/user");
            char *a[] = { "/bin/2shell", 0 };
            execv(a[0], a);
            printf("init: cannot run %s\n", a[0]);
            _exit(127);
        }
        if (pid < 0) { printf("init: fork failed\n"); sleep(1); continue; }
        int st;
        while (waitpid(-1, &st, 0) != pid) ;      /* also reaps orphaned children */
        printf("\ninit: shell exited (status %d), restarting\n", WEXITSTATUS(st));
    }
}
