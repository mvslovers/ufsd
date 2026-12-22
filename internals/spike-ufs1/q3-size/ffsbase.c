/* FFSBASE.C - baseline module: the C runtime and the libc members the
** allocator pulls in (calloc, free, malloc, memset, memcpy), nothing else.
** UFSD links these anyway, so allocator minus baseline is what a module that
** already has them pays for the allocator. SPIKE CODE, never run. */
#include <stdlib.h>
#include <string.h>

int
main(int argc, char **argv)
{
    char *p;

    (void)argv;
    if (argc > 1000) {
        p = (char *)calloc(1, 10);
        p = (char *)malloc(10);
        memset(p, 0, 10);
        memcpy(p, argv[0], 10);
        free(p);
    }
    return 0;
}
