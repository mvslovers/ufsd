/* UFSBIG.H - what TSTUFSDB and TSTUFSDH share (#211)
**
** Files of pseudo-random content written and compared through libufs.  Block
** i of the file `id` is a byte stream that depends on both, so a block that
** lands in the wrong place, or twice, shows when the file is read back.
**
** Included once per test program; the functions are static.
*/

#ifndef UFSBIG_H
#define UFSBIG_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <mvs/apf.h>
#include "libufs.h"

#define CHUNK 4096U

/* Block i of file `id` is a pseudo-random byte stream that depends on both. */
static void
fill(unsigned char *p, unsigned len, int id, unsigned idx)
{
    unsigned x = (unsigned)id * 7919U + idx * 104729U + 1U;
    unsigned k;

    for (k = 0; k < len; k++) {
        x = x * 1103515245U + 12345U;
        p[k] = (unsigned char)(x >> 16);
    }
}

/* Writes nbytes in calls of 4096; returns the bytes written. */
static unsigned
put_file(UFS *ufs, const char *path, unsigned nbytes, int id,
         unsigned char *buf)
{
    UFSFILE *fp = ufs_fopen(ufs, path, "w");
    unsigned off = 0, n, w;

    if (!fp) return 0;
    while (off < nbytes) {
        n = nbytes - off < CHUNK ? nbytes - off : CHUNK;
        fill(buf, n, id, off / CHUNK);
        w = ufs_fwrite(buf, 1, n, fp);
        off += w;
        if (w < n) break;
    }
    ufs_fclose(&fp);
    return off;
}

/* Number of calls that read back wrong or short, plus one for a file that is
** longer than nbytes. */
static unsigned
check_file(UFS *ufs, const char *path, unsigned nbytes, int id,
           unsigned char *buf, unsigned char *want)
{
    UFSFILE *fp = ufs_fopen(ufs, path, "r");
    unsigned off = 0, n, got, bad = 0;

    if (!fp) return 1;
    while (off < nbytes) {
        n = nbytes - off < CHUNK ? nbytes - off : CHUNK;
        got = ufs_fread(buf, 1, n, fp);
        fill(want, n, id, off / CHUNK);
        if (got != n || memcmp(buf, want, n) != 0) {
            bad++;
            if (got != n) break;
        }
        off += n;
    }
    if (ufs_fread(buf, 1, 1, fp) != 0) bad++;
    ufs_fclose(&fp);
    return bad;
}

static int
mounted(UFS *ufs, const char *path)
{
    UFSDLIST st;

    return ufs_stat(ufs, path, &st) == UFSD_RC_OK;
}

#endif /* UFSBIG_H */
