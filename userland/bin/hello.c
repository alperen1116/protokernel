#include <stdio.h>
int main(int argc, char **argv) {
    printf("hello from user space (ELF64)\n");
    for (int i = 0; i < argc; i++) printf("arg%d: %s\n", i, argv[i]);
    return 0;
}
