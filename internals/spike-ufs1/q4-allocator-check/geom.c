/* GEOM.C - geometry and storage per mount of the two layouts (ufsd#230)
**
** SPIKE CODE, host only. Lets ffs_mkfs lay out an image of the given size in
** memory with the 1 MB pseudo cylinders of the spike and with the 32 KB
** cylinders makefs writes, mounts both and prints what the layout costs:
** groups, the group block, the summary area, the bytes one mount holds with
** one and four cached groups (ffs_memsize), and the bytes of the whole
** device that no file can use (everything below the first data block of each
** group, plus the summary area).
**
** usage: geom MB
*/
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ffs.h"

static u8 *g_mem;
static u32 g_bytes;

static int
rd(void *a, u32 dbn, void *buf, u32 size)
{
    (void)a;
    if ((unsigned long)dbn * 512UL + size > g_bytes)
        return 1;
    memcpy(buf, g_mem + (unsigned long)dbn * 512UL, size);
    return 0;
}

static int
wr(void *a, u32 dbn, const void *buf, u32 size)
{
    (void)a;
    if ((unsigned long)dbn * 512UL + size > g_bytes)
        return 1;
    memcpy(g_mem + (unsigned long)dbn * 512UL, buf, size);
    return 0;
}

int
main(int argc, char **argv)
{
    unsigned mb = argc > 1 ? (unsigned)atoi(argv[1]) : 128, i;
    static const struct { const char *name; u32 nsect, fpg; } lay[] = {
        { "1 MB pseudo cylinders, 16 MB groups", 2048, 16384 },
        { "32 KB cylinders (makefs)", 64, 0 },
    };
    struct ffs_io io = { rd, wr, NULL };

    printf("device %u MB, 4096-byte blocks, 1024-byte fragments, one inode per 8192 bytes\n", mb);
    printf("%-38s %4s %6s %6s %7s %7s %9s %9s %12s\n", "layout", "ncg", "cpg", "fpg",
           "cgsize", "cssize", "mem 1 grp", "mem 4 grp", "not data");
    for (i = 0; i < 2; i++) {
        struct ffs_mkparm p;
        struct ffs f;
        struct fs fs;
        u32 m1, m4, lost;

        g_bytes = mb * 1048576U;
        g_mem = (u8 *)calloc(g_bytes, 1);
        memset(&p, 0, sizeof(p));
        p.nfrags = g_bytes / 1024U;
        p.bsize = 4096; p.fsize = 1024; p.nbpi = 8192; p.minfree = 5;
        p.ntrak = 1; p.nsect = lay[i].nsect; p.fpg_target = lay[i].fpg;
        if (ffs_mkfs(&p, &io, &fs) != FFS_OK) {
            printf("%-38s mkfs refused\n", lay[i].name);
            continue;
        }
        if (ffs_mount(&f, &io, 1) != FFS_OK)
            return 1;
        ffs_unmount(&f);
        m1 = 1416U + 4096U + (u32)fs.fs_cssize + 1U * ((u32)fs.fs_cgsize + 12U);
        m4 = 1416U + 4096U + (u32)fs.fs_cssize + 4U * ((u32)fs.fs_cgsize + 12U);
        lost = (u32)(g_bytes - (u32)fs.fs_dsize * 1024U);
        printf("%-38s %4d %6d %6d %7d %7d %9u %9u %9u KB (%.2f %%)\n", lay[i].name,
               fs.fs_ncg, fs.fs_cpg, fs.fs_fpg, fs.fs_cgsize, fs.fs_cssize, m1, m4,
               lost / 1024U, 100.0 * lost / g_bytes);
        free(g_mem);
    }
    return 0;
}
