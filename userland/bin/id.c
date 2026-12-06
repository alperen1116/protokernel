#include <stdio.h>
#include <pwd.h>
#include <unistd.h>
int main(void) {
    struct passwd *pw = getpwuid(getuid());
    const char *n = pw ? pw->pw_name : "root";
    printf("uid=%u(%s) gid=%u(%s) groups=%u(%s)\n", getuid(), n, getgid(), n, getgid(), n);
    return 0;
}
