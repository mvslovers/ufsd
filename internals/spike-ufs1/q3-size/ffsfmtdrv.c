/* FFSFMTDRV.C - link driver for the mkfs half (see ffsdrv.c) */
#include <stdlib.h>
#include "ffs.h"

int
main(int argc, char **argv)
{
    struct ffs_mkparm p;
    struct ffs_io io;
    struct fs fs;

    (void)argv;
    if (argc > 1000) {
        p.nfrags = 0;
        io.read = NULL;
        io.write = NULL;
        io.arg = NULL;
        return ffs_mkfs(&p, &io, &fs);
    }
    return 0;
}
