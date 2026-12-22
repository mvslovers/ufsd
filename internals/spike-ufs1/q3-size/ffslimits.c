/* FFSLIMITS.C - how large a group can be for a block, fragment and inode
** density (ufsd#209 q3). SPIKE CODE, host only. Asks ffs_mkfs for groups of
** 8 to 64 MB with 1 MB pseudo cylinders and prints what it could lay out: the
** largest group whose block fits in one block (cgsize <= bsize). */
#include <stdio.h>
#include <string.h>
#include "ffs.h"

static int
nw(void *a, u32 d, const void *b, u32 s)
{
    (void)a; (void)d; (void)b; (void)s;
    return 0;
}

int
main(void)
{
    static const u32 bs[] = { 4096, 8192 }, fs_[] = { 512, 1024, 2048, 4096 };
    static const u32 nbpi[] = { 2048, 4096, 8192, 16384 };
    static const u32 want[] = { 8, 16, 24, 32, 48, 64 };
    unsigned a, b, c, d;

    printf("bsize fsize nbpi : asked MB -> got MB (ipg, group block bytes)\n");
    for (a = 0; a < 2; a++)
        for (b = 0; b < 4; b++)
            for (c = 0; c < 4; c++) {
                printf("%5u %5u %5u :", bs[a], fs_[b], nbpi[c]);
                for (d = 0; d < 6; d++) {
                    struct ffs_mkparm p;
                    struct ffs_io io;
                    struct fs fs;
                    int rc;

                    io.read = NULL;
                    io.write = nw;
                    io.arg = NULL;
                    memset(&p, 0, sizeof(p));
                    p.nfrags = 1U << 21;          /* big enough, writes go nowhere */
                    p.bsize = bs[a];
                    p.fsize = fs_[b];
                    p.nbpi = nbpi[c];
                    p.ntrak = 1;
                    p.nsect = 2048;
                    p.minfree = 5;
                    p.fpg_target = want[d] * 1048576U / fs_[b];
                    rc = ffs_mkfs(&p, &io, &fs);
                    if (rc)
                        printf("  %2u->err", want[d]);
                    else
                        printf("  %2u->%2u (%u, %u)", want[d],
                               (u32)((unsigned long long)fs.fs_fpg * fs_[b] /
                                     1048576ULL),
                               (u32)fs.fs_ipg, (u32)fs.fs_cgsize);
                }
                printf("\n");
            }
    return 0;
}
