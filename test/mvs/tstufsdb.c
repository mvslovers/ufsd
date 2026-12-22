/* TSTUFSDB.C - double indirect blocks and large directories on a running
** server (#211)
**
** MVS-only: drives UFSD through libufs.  The server needs a filesystem the
** test does not make itself (a mount is an operator or PARMLIB act):
**
**   /DIND     512-byte blocks, about 3000 blocks, freshly formatted
**
** (TSTUFSDH does the same with 100 MB on /DIND100.)  A system without it
** skips the test with a message and passes.  The last test fills the volume
** with one file, removes it and fills it again; the two files have to be as
** long as each other.  F UFSD,REBUILD between two runs has to give the same
** length: it is the same scan the allocator runs by itself.
**
** With 512-byte blocks an indirect block holds 128 entries: 16 direct blocks,
** then 128 through the single and 128 x 128 through the double indirect block.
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

/* A file across the boundary between the single and the double indirect
** block, in the sizes that matter (in blocks of 512 bytes). */
static void
test_boundary(UFS *ufs)
{
    static const unsigned nb[] = { 144, 145, 150, 272, 273, 400 };
    unsigned char *buf  = (unsigned char *)malloc(CHUNK);
    unsigned char *want = (unsigned char *)malloc(CHUNK);
    unsigned       i;
    char           path[48], msg[96];

    CHECK(buf != NULL && want != NULL, "boundary: buffers");
    if (!buf || !want) goto out;

    CHECK_EQ(ufs_mkdir(ufs, "/DIND/b"), UFSD_RC_OK, "boundary: mkdir /DIND/b");
    for (i = 0; i < sizeof nb / sizeof nb[0]; i++) {
        snprintf(path, sizeof path, "/DIND/b/f%u", nb[i]);
        snprintf(msg, sizeof msg, "boundary: %u blocks written", nb[i]);
        CHECK_EQ(put_file(ufs, path, nb[i] * 512U, (int)i, buf),
                 nb[i] * 512U, msg);
    }
    for (i = 0; i < sizeof nb / sizeof nb[0]; i++) {
        snprintf(path, sizeof path, "/DIND/b/f%u", nb[i]);
        snprintf(msg, sizeof msg, "boundary: %u blocks read back as written",
                 nb[i]);
        CHECK_EQ(check_file(ufs, path, nb[i] * 512U, (int)i, buf, want),
                 0, msg);
    }
    for (i = 0; i < sizeof nb / sizeof nb[0]; i++) {
        snprintf(path, sizeof path, "/DIND/b/f%u", nb[i]);
        snprintf(msg, sizeof msg, "boundary: %u blocks removed", nb[i]);
        CHECK_EQ(ufs_remove(ufs, path), UFSD_RC_OK, msg);
    }
    CHECK_EQ(ufs_rmdir(ufs, "/DIND/b"), UFSD_RC_OK, "boundary: rmdir /DIND/b");
out:
    free(buf);
    free(want);
}

/* A directory past its 16 direct blocks: 8 entries to a 512-byte block. */
static void
test_directory(UFS *ufs)
{
    UFSDLIST   st;
    UFSDDESC  *dd;
    unsigned   i, n, bad;
    char       path[48];
    UFSFILE   *fp;

    CHECK_EQ(ufs_mkdir(ufs, "/DIND/d"), UFSD_RC_OK, "directory: mkdir /DIND/d");

    bad = 0;
    for (i = 0; i < 300U; i++) {
        snprintf(path, sizeof path, "/DIND/d/e%04u", i);
        fp = ufs_fopen(ufs, path, "w");
        if (!fp) { bad++; continue; }
        ufs_fclose(&fp);
    }
    CHECK_EQ(bad, 0, "directory: 300 entries created");

    bad = 0;
    for (i = 0; i < 300U; i++) {
        snprintf(path, sizeof path, "/DIND/d/e%04u", i);
        if (ufs_stat(ufs, path, &st) != UFSD_RC_OK) bad++;
    }
    CHECK_EQ(bad, 0, "directory: every entry found by lookup");

    dd = ufs_diropen(ufs, "/DIND/d", NULL);
    CHECK(dd != NULL, "directory: opened for listing");
    n = 0;
    if (dd) {
        while (ufs_dirread(dd) != NULL) n++;
        ufs_dirclose(&dd);
    }
    CHECK_EQ(n, 302U, "directory: the listing shows 300 entries, . and ..");

    CHECK(ufs_rmdir(ufs, "/DIND/d") != UFSD_RC_OK,
          "directory: rmdir of a directory with entries is refused");

    bad = 0;
    for (i = 0; i < 300U; i++) {
        snprintf(path, sizeof path, "/DIND/d/e%04u", i);
        if (ufs_remove(ufs, path) != UFSD_RC_OK) bad++;
    }
    CHECK_EQ(bad, 0, "directory: every entry removed");
    CHECK_EQ(ufs_rmdir(ufs, "/DIND/d"), UFSD_RC_OK, "directory: rmdir");
}

/* The volume is filled by one file until the server answers NOSPACE; the file
** is removed and the volume filled again.  Every block the first file held,
** data and indirect, has to be found free again: the second file is as long
** as the first, and both read back as written.  The length is the capacity of
** the volume for one file, printed for whoever reads the run. */
static void
test_fill(UFS *ufs)
{
    unsigned char *buf  = (unsigned char *)malloc(CHUNK);
    unsigned char *want = (unsigned char *)malloc(CHUNK);
    unsigned       n1, n2;

    CHECK(buf != NULL && want != NULL, "fill: buffers");
    if (!buf || !want) goto out;

    n1 = put_file(ufs, "/DIND/fill", 8U * 1024U * 1024U, 21, buf);
    printf("TSTUFSDB: first file took %u bytes (%u blocks of 512)\n",
           n1, n1 / 512U);
    CHECK(n1 > 1024U * 1024U, "fill: the first file got most of the volume");
    CHECK_EQ(n1 % 512U, 0, "fill: whole blocks");
    CHECK_EQ(check_file(ufs, "/DIND/fill", n1, 21, buf, want), 0,
             "fill: the first file reads back as written");
    CHECK_EQ(ufs_remove(ufs, "/DIND/fill"), UFSD_RC_OK, "fill: removed");

    n2 = put_file(ufs, "/DIND/fill", 8U * 1024U * 1024U, 22, buf);
    printf("TSTUFSDB: second file took %u bytes (%u blocks of 512)\n",
           n2, n2 / 512U);
    CHECK_EQ(n2, n1, "fill: every block of the first file was given back");
    CHECK_EQ(check_file(ufs, "/DIND/fill", n2, 22, buf, want), 0,
             "fill: the second file reads back as written");
    CHECK_EQ(ufs_remove(ufs, "/DIND/fill"), UFSD_RC_OK, "fill: removed again");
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
        printf("TSTUFSDB: APF setup failed, RC=%d\n", rc);
        return 8;
    }
    ufs = ufsnew();
    if (!ufs) {
        printf("TSTUFSDB: ufsnew() failed -- UFSD running?\n");
        return 8;
    }

    if (mounted(ufs, "/DIND")) {
        test_boundary(ufs);
        test_directory(ufs);
        test_fill(ufs);
    } else {
        printf("TSTUFSDB: /DIND is not mounted, tests skipped\n");
    }

    ufsfree(&ufs);
    return mbt_test_summary("TSTUFSDB");
}
