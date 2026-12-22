/* FFSDRV.C - link driver for the size measurement (ufsd#209 q3)
**
** SPIKE CODE. Never run: it only names every public entry point of the
** allocator so ld370 links the complete code into one load module whose map
** gives the size. The calls are in a branch the compiler cannot remove.
*/
#include <stdlib.h>
#include "ffs.h"

int
main(int argc, char **argv)
{
    struct ffs f;
    struct dinode di;
    struct ffs_io io;
    u32 a = 0, b = 0;
    int err = 0, moved = 0;

    (void)argv;
    if (argc > 1000) {
        io.read = NULL;
        io.write = NULL;
        io.arg = NULL;
        err |= ffs_mount(&f, &io, 4);
        err |= ffs_alloc(&f, 0, 4096, &a);
        err |= ffs_realloccg(&f, a, a, 1024, 2048, &b, &moved);
        ffs_blkfree(&f, a, 1024, &err);
        err |= ffs_valloc(&f, 2, 1, &a);
        err |= ffs_vfree(&f, a, 1);
        err |= (int)ffs_blkpref(&f, 2, 0, 0, di.di_db);
        err |= (int)ffs_dirpref(&f);
        ffs_fragacct(&f, 0, di.di_db, 1);
        err |= ffs_balloc(&f, 2, &di, 0, 4096, &a);
        err |= ffs_free_all(&f, 2, &di);
        err |= (int)ffs_memsize(&f);
        err |= ffs_sync(&f);
        ffs_unmount(&f);
    }
    return err;
}
