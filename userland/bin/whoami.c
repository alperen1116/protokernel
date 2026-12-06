#include <stdio.h>
#include <stdlib.h>
#include <pwd.h>
#include <unistd.h>
int main(void) {
    struct passwd *pw = getpwuid(getuid());
    puts(pw ? pw->pw_name : getenv("USER") ? getenv("USER") : "root");
    return 0;
}
