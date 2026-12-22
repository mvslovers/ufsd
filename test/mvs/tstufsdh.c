/* TSTUFSDH.C - a 100 MB file on a running server (#211)
**
** MVS-only: drives UFSD through libufs.  The server needs a filesystem the
** test does not make itself:
**
**   /DIND100  4096-byte blocks, 26000 blocks or more, freshly formatted
**
** A system without it skips the test with a message and passes.  A 100 MB file
** has 25600 blocks of 4096 bytes: 16 direct, 1024 through the single indirect
** block and the rest through the double indirect block.  The run takes about
** ten minutes for the write and as long for the read.
*/

#include <mbtcheck.h>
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

/* 100 MB with 4096-byte blocks: written, read back, compared, removed. */
static void
test_100mb(UFS *ufs)
{
    enum { MB100 = 100 * 1024 * 1024 };
    unsigned char *buf  = (unsigned char *)malloc(CHUNK);
    unsigned char *want = (unsigned char *)malloc(CHUNK);
    UFSDLIST       st;

    CHECK(buf != NULL && want != NULL, "100 MB: buffers");
    if (!buf || !want) goto out;

    CHECK_EQ(put_file(ufs, "/DIND100/big", MB100, 11, buf), (unsigned)MB100,
             "100 MB: written");
    CHECK_EQ(ufs_stat(ufs, "/DIND100/big", &st), UFSD_RC_OK, "100 MB: stat");
    CHECK_EQ(st.filesize, (unsigned)MB100, "100 MB: size");
    CHECK_EQ(check_file(ufs, "/DIND100/big", MB100, 11, buf, want), 0,
             "100 MB: read back as written");
    CHECK_EQ(ufs_remove(ufs, "/DIND100/big"), UFSD_RC_OK, "100 MB: removed");
out:
    free(buf);
    free(want);
}

int
main(int argc, char **argv)
{
    UFS *ufs;
    int  rc;

    (void)argc;

    rc = clib_apf_setup(argv[0]);
    if (rc) {
        printf("TSTUFSDH: APF setup failed, RC=%d\n", rc);
        return 8;
    }
    ufs = ufsnew();
    if (!ufs) {
        printf("TSTUFSDH: ufsnew() failed -- UFSD running?\n");
        return 8;
    }

    if (mounted(ufs, "/DIND100"))
        test_100mb(ufs);
    else
        printf("TSTUFSDH: /DIND100 is not mounted, test skipped\n");

    ufsfree(&ufs);
    return mbt_test_summary("TSTUFSDH");
}
