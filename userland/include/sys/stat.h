#ifndef _SYS_STAT_H
#define _SYS_STAT_H
#include <sys/types.h>
struct stat {
    unsigned long st_dev, st_ino, st_nlink;
    unsigned st_mode, st_uid, st_gid; int __pad;
    unsigned long st_rdev; long st_size, st_blksize, st_blocks;
    long __rest[9];
};
#define S_IFMT 0170000
#define S_IFDIR 0040000
#define S_IFCHR 0020000
#define S_IFREG 0100000
#define S_IFIFO 0010000
#define S_ISDIR(m) (((m) & S_IFMT) == S_IFDIR)
#define S_ISREG(m) (((m) & S_IFMT) == S_IFREG)
#define S_ISCHR(m) (((m) & S_IFMT) == S_IFCHR)
#define S_ISFIFO(m) (((m) & S_IFMT) == S_IFIFO)
int stat(const char *, struct stat *); int lstat(const char *, struct stat *);
int fstat(int, struct stat *);
int mkdir(const char *, mode_t); int chmod(const char *, mode_t);
mode_t umask(mode_t);
#endif
