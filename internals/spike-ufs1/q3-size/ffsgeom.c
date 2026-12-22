/* FFSGEOM.C - geometry table for the size study (ufsd#209 q3)
**
** SPIKE CODE, host only. Runs the spike's own ffs_mkfs (the same source that
** cc370 builds) against a device that swallows every write, and prints what
** it laid out for a matrix of device sizes and block/fragment/group choices.
** memsize.py turns the table into storage figures using the structure sizes
** cc370 reports. Output: tab-separated, one row per case.
*/
#include <stdio.h>
#include <string.h>
#include "ffs.h"

static int
nullw(void *a, u32 d, const void *b, u32 s)
{
    (void)a; (void)d; (void)b; (void)s;
    return 0;
}

static int
nullr(void *a, u32 d, void *b, u32 s)
{
    (void)a; (void)d; (void)b; (void)s;
    return 1;
}

struct dev { const char *name; unsigned long long bytes; };

int
main(void)
{
    /* track capacity x tracks of the device; the 32,767-track cap of MVS
    ** 3.8j (MVS-DASD-0001) bounds the largest volume */
    static const struct dev devs[] = {
        { "3330-1",   13030ULL * 19 * 404 },
        { "3330-11",  13030ULL * 19 * 808 },
        { "3350",     19069ULL * 30 * 555 },
        { "3375",     35616ULL * 12 * 959 },
        { "3380",     47476ULL * 15 * 885 },
        { "3380-E",   47476ULL * 15 * 1770 },
        { "32767trk", 56664ULL * 32767 },
    };
    /* bsize, fsize, nbpi, group size in MB (0: 32 KB cylinders, as makefs
    ** lays them out, groups as large as one block holds), pseudo-cylinder
    ** size in sectors */
    static const struct { u32 b, f, nbpi, mb; u32 nsect; const char *tag; } cfg[] = {
        { 4096, 1024, 4096, 16, 2048, "4K/1K 16MB nbpi4096" },
        { 4096, 1024, 4096, 24, 2048, "4K/1K 24MB nbpi4096" },
        { 4096, 1024, 4096,  8, 2048, "4K/1K 8MB nbpi4096" },
        { 4096, 1024, 8192, 16, 2048, "4K/1K 16MB nbpi8192" },
        { 4096, 1024, 4096,  0,   64, "4K/1K 32KB-cyl nbpi4096" },
        { 4096,  512, 4096, 12, 2048, "4K/512 12MB nbpi4096" },
        { 4096,  512, 4096,  8, 2048, "4K/512 8MB nbpi4096" },
        { 4096, 2048, 4096, 16, 2048, "4K/2K 16MB nbpi4096" },
        { 4096, 2048, 4096, 32, 2048, "4K/2K 32MB nbpi4096" },
        { 4096, 4096, 4096, 32, 2048, "4K/4K 32MB nbpi4096" },
        { 8192, 1024, 4096, 16, 2048, "8K/1K 16MB nbpi4096" },
        { 8192, 1024, 4096, 48, 2048, "8K/1K 48MB nbpi4096" },
        { 8192, 2048, 4096, 32, 2048, "8K/2K 32MB nbpi4096" },
    };
    unsigned i, j;

    printf("device\tdevbytes\tcfg\tbsize\tfsize\tnbpi\tncg\tcpg\tfpg\tipg\tcgsize\t"
           "cssize\tsize\tdsize\tnbfree\tnifree\tdblkno\n");
    for (i = 0; i < sizeof(devs) / sizeof(devs[0]); i++) {
        for (j = 0; j < sizeof(cfg) / sizeof(cfg[0]); j++) {
            struct ffs_mkparm p;
            struct ffs_io io;
            struct fs fs;
            int rc;

            memset(&p, 0, sizeof(p));
            p.nfrags = (u32)(devs[i].bytes / cfg[j].f);
            p.bsize = cfg[j].b;
            p.fsize = cfg[j].f;
            p.nbpi = cfg[j].nbpi;
            p.fpg_target = (u32)((unsigned long long)cfg[j].mb * 1048576ULL /
                                 cfg[j].f);
            p.ntrak = 1;
            p.nsect = cfg[j].nsect;
            p.minfree = 5;
            io.read = nullr;
            io.write = nullw;
            io.arg = NULL;
            rc = ffs_mkfs(&p, &io, &fs);
            if (rc != 0) {
                printf("%s\t%llu\t%s\tERR %d\n", devs[i].name, devs[i].bytes,
                       cfg[j].tag, rc);
                continue;
            }
            printf("%s\t%llu\t%s\t%u\t%u\t%u\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\n",
                   devs[i].name, devs[i].bytes, cfg[j].tag, cfg[j].b, cfg[j].f,
                   cfg[j].nbpi, fs.fs_ncg, fs.fs_cpg, fs.fs_fpg, fs.fs_ipg,
                   fs.fs_cgsize, fs.fs_cssize, fs.fs_size, fs.fs_dsize,
                   fs.fs_cstotal.cs_nbfree, fs.fs_cstotal.cs_nifree,
                   fs.fs_dblkno);
        }
    }
    return 0;
}
