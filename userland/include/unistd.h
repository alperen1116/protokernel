#ifndef _UNISTD_H
#define _UNISTD_H
#include <stddef.h>
#include <sys/types.h>
#define STDIN_FILENO 0
#define STDOUT_FILENO 1
#define STDERR_FILENO 2
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2
#define F_OK 0
#define X_OK 1
#define W_OK 2
#define R_OK 4
ssize_t read(int, void *, size_t); ssize_t write(int, const void *, size_t);
int open(const char *, int, ...); int close(int); off_t lseek(int, off_t, int);
int dup(int); int dup2(int, int); int pipe(int[2]);
pid_t fork(void); int execve(const char *, char *const[], char *const[]);
int execv(const char *, char *const[]); int execvp(const char *, char *const[]);
void _exit(int) __attribute__((noreturn));
char *getcwd(char *, size_t); int chdir(const char *);
pid_t getpid(void); pid_t getppid(void); pid_t getpgrp(void);
uid_t getuid(void); uid_t geteuid(void); gid_t getgid(void);
int setpgid(pid_t, pid_t); pid_t setsid(void);
int gethostname(char *, size_t); int isatty(int);
int unlink(const char *); int rmdir(const char *); int access(const char *, int);
int ftruncate(int, off_t); int truncate(const char *, off_t);
unsigned sleep(unsigned); int usleep(unsigned);
void sync(void);
int tcsetpgrp(int, pid_t); pid_t tcgetpgrp(int);
long syscall(long, long, long, long, long);
extern char **environ;
#endif
