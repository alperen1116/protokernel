/* stat FILE... : size, type and mode */
#include <stdio.h>
#include <sys/stat.h>
int main(int argc, char **argv) {
    int rc = 0;
    for (int i = 1; i < argc; i++) {
        struct stat st;
        if (stat(argv[i], &st) < 0) { perror(argv[i]); rc = 1; continue; }
        const char *t = S_ISDIR(st.st_mode) ? "directory" : S_ISCHR(st.st_mode) ? "character device" : S_ISFIFO(st.st_mode) ? "fifo" : "regular file";
        printf("  File: %s\n  Size: %ld\tBlocks: %ld\t%s\nInode: %lu\tLinks: %lu\tMode: %04o\n   Uid: %u\tGid: %u\n",
               argv[i], st.st_size, st.st_blocks, t, st.st_ino, st.st_nlink, st.st_mode & 07777, st.st_uid, st.st_gid);
    }
    return rc;
}
