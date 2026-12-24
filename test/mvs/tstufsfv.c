/* TSTUFSFV.C - FTRUNCATE against a running server (#214)
**
** MVS-only: drives UFSD through libufs.  The host test (test/host/tstufsft.c)
** has the same cases against RAM volumes and also audits the volume; this test
** is the check that the server on MVS answers the same way, on the filesystem
** a standard UFSD has mounted (the MVS/CE image's UFSDPRM0), and on the small
** one TSTUFSDB uses:
**
**   /u/ibmuser   read/write, one owner     (the working area, HOME/FTTEST)
**   /DIND        512-byte blocks, about 3000 blocks, freshly formatted: room
**                for the double indirect cases
**   /www         read-only                 (a read-only filesystem)
**
** Free blocks are counted with ufs_statfs() before and after every step, so
** the test is independent of the block size: a file of n bytes holds its data
** blocks and the indirect blocks that lead to them, and a cut gives back
** exactly the difference.  A filesystem that is not mounted is skipped with a
** message.  The double indirect cases need room for two files of 16 + n + 200
** blocks (n entries per indirect block); on a filesystem with less free they
** are skipped.
**
** The test leaves the working filesystem as it found it: every name it makes
** it removes, and the free blocks are counted before and after.
*/

#include <mbtcheck.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <mvs/apf.h>
#include "libufs.h"
#include "../common/ftutil.h"

#define HOME  "/u/ibmuser"
#define BIGFS "/DIND"
#define OTHER "/www"
#define OWNER "IBMUSER"

/* ============================================================
** Helpers
** ============================================================ */

static unsigned g_bsize;        /* block size of the working filesystem */
static int      g_f2;           /* it is format 2 (names of 255)        */
static char     g_home[32];     /* the filesystem under test            */
static char     g_work[48];     /* its working directory                */

#define free_blocks(u)  ft_free_blocks((u), g_home)
#define blocks_for(n)   ft_blocks_for(g_bsize, (n))

/* What a file of n bytes holds, in whole free blocks that statfs counts.
** Format 1 holds exactly blocks_for(n): 16 direct blocks, every block of the
** file a whole block.  Format 2 has 12 direct blocks, and a file of fewer than
** 12 blocks keeps its last block in fragments of a block that may be shared
** with other fragments: it holds blocks_for(n) at most and one block less at
** the least (the fragments come from a block that was already split).  A
** direct count of 12 puts the first indirect block at 13 blocks. */
static unsigned
held_hi(unsigned n)
{
    unsigned data, held, ind;

    if (!g_f2) return blocks_for(n);
    ind  = g_bsize / 4U;
    data = n / g_bsize + (n % g_bsize ? 1U : 0U);
    held = data;
    if (data > 12U) held++;
    if (data > 12U + ind) {
        held++;
        held += (data - 12U - ind + ind - 1U) / ind;
    }
    return held;
}

static unsigned
held_lo(unsigned n)
{
    unsigned hi = held_hi(n);

    return (g_f2 && n % g_bsize != 0U && n < 12U * g_bsize) ? hi - 1U : hi;
}

/* A file that grows by a hole takes no block in format 1.  Format 2 allocates
** the block the new size ends in, as FFS does for a file that is made longer,
** and the indirect block that leads to it: two blocks at most for the sizes
** here.  `w` is the free count from before the growth. */
#define GROWN(w)        (free_blocks(ufs) == (w) || (g_f2 && (w) - free_blocks(ufs) <= 2U))

/* taken: blocks the filesystem gave up since the count was made. */
#define HELD(taken, n)  ((taken) >= held_lo(n) && (taken) <= held_hi(n))

/* The path of a name in the working directory; four results stay valid, so
** one call may use two. */
static const char *
wp(const char *name)
{
    static char buf[4][80];
    static unsigned next;
    char *b = buf[next++ % 4U];

    snprintf(b, 80, "%s/%s", g_work, name);
    return b;
}

static void
clean(UFS *ufs)
{
    static const char *names[] = {
        "t", "g", "e", "h", "r", "p", "s", "b", "o", "x"
    };
    unsigned i;

    for (i = 0; i < sizeof names / sizeof names[0]; i++)
        (void)ufs_remove(ufs, wp(names[i]));
    (void)ufs_rmdir(ufs, g_work);
}

/* ============================================================
** Shrink
** ============================================================ */

/* A file of `from` bytes is cut to `to`: size, blocks held, what is left. */
static void
cut(UFS *ufs, unsigned from, unsigned to)
{
    UFSFILE *fp;
    unsigned free0 = free_blocks(ufs);
    char     msg[96];

    fp = ufs_fopen(ufs, wp("t"), "w");
    snprintf(msg, sizeof msg, "cut %u -> %u: opened", from, to);
    CHECK(fp != NULL, msg);
    if (!fp) return;
    snprintf(msg, sizeof msg, "cut %u -> %u: written", from, to);
    CHECK_EQ(ft_put_handle(fp, from, 3), from, msg);
    snprintf(msg, sizeof msg, "cut %u -> %u: written, blocks taken", from, to);
    CHECK(HELD(free0 - free_blocks(ufs), from), msg);

    snprintf(msg, sizeof msg, "cut %u -> %u: ftruncate", from, to);
    CHECK_EQ(ufs_ftruncate(fp, to), UFSD_RC_OK, msg);
    ufs_fclose(&fp);

    snprintf(msg, sizeof msg, "cut %u -> %u: size", from, to);
    CHECK_EQ(ft_size_of(ufs, wp("t")), to, msg);
    snprintf(msg, sizeof msg, "cut %u -> %u: holds the blocks it needs", from, to);
    CHECK(HELD(free0 - free_blocks(ufs), to), msg);
    snprintf(msg, sizeof msg, "cut %u -> %u: reads as written", from, to);
    CHECK_EQ(ft_check_file(ufs, wp("t"), to, to, 3), 0, msg);

    CHECK_EQ(ufs_remove(ufs, wp("t")), UFSD_RC_OK, "cut: removed");
    snprintf(msg, sizeof msg, "cut %u -> %u: the rest goes with the file", from, to);
    CHECK_EQ(free_blocks(ufs), free0, msg);
}

static void
test_shrink(UFS *ufs, unsigned bfree)
{
    unsigned b = g_bsize;
    unsigned n = b / 4U;
    unsigned need;

    printf("--- shrink ---\n");
    /* Direct blocks and the single indirect range. */
    cut(ufs, 40U * b, 0);
    cut(ufs, 40U * b, 1U);
    cut(ufs, 40U * b, 3U * b + 7U);
    cut(ufs, 40U * b, 16U * b);
    cut(ufs, 40U * b, 16U * b + 1U);
    cut(ufs, 10U * b + 100U, 3U * b + 7U);
    cut(ufs, 5U * b + 100U, 5U * b);
    cut(ufs, 5U * b + 100U, 5U * b + 99U);

    /* Across the double indirect boundary: 16 + n + 200 blocks. */
    need = 2U * (16U + n + 200U + 8U);
    if (bfree < need + 100U) {
        printf("TSTUFSFV: %u blocks free, the double indirect cases need %u: "
               "skipped\n", bfree, need + 100U);
        return;
    }
    cut(ufs, (16U + n + 200U) * b, 0);
    cut(ufs, (16U + n + 200U) * b, (16U + n) * b);
    cut(ufs, (16U + n + 200U) * b, (16U + n + 1U) * b);
    cut(ufs, (16U + n + 200U) * b, (16U + n) * b - 1U);
    cut(ufs, (16U + n + 200U) * b, 20U * b + 5U);
}

/* ============================================================
** Grow and holes
** ============================================================ */

static void
test_grow(UFS *ufs)
{
    UFSFILE      *fp;
    unsigned      free0, w;
    unsigned char buf[5000], tail[10], got[5010];

    printf("--- grow ---\n");
    free0 = free_blocks(ufs);

    /* 1000 bytes, then 5000: the hole starts inside a block. */
    fp = ufs_fopen(ufs, wp("g"), "w");
    CHECK(fp != NULL, "grow: opened");
    if (!fp) return;
    CHECK_EQ(ft_put_handle(fp, 1000U, 4), 1000U, "grow: written");
    w = free_blocks(ufs);
    CHECK_EQ(ufs_ftruncate(fp, 5000U), UFSD_RC_OK, "grow: to 5000");
    CHECK(GROWN(w), "grow: no block taken");
    ufs_fclose(&fp);
    CHECK_EQ(ft_size_of(ufs, wp("g")), 5000U, "grow: size");
    CHECK_EQ(ft_check_file(ufs, wp("g"), 5000U, 1000U, 4), 0,
             "grow: reads as written, then zeros");

    /* An empty file to 100000 bytes. */
    fp = ufs_fopen(ufs, wp("e"), "w");
    CHECK(fp != NULL, "grow: empty file");
    if (fp) {
        w = free_blocks(ufs);
        CHECK_EQ(ufs_ftruncate(fp, 100000U), UFSD_RC_OK, "grow: empty to 100000");
        CHECK(GROWN(w), "grow: empty, no block taken");
        ufs_fclose(&fp);
        CHECK_EQ(ft_size_of(ufs, wp("e")), 100000U, "grow: empty, size");
        CHECK_EQ(ft_check_file(ufs, wp("e"), 100000U, 0, 4), 0,
                 "grow: empty, reads as zeros");
    }

    /* Cut in the middle of a block, grow again: what was cut stays gone. */
    fp = ufs_fopen(ufs, wp("r"), "w");
    CHECK(fp != NULL, "regrow: opened");
    if (fp) {
        CHECK_EQ(ft_put_handle(fp, 1500U, 6), 1500U, "regrow: written");
        CHECK_EQ(ufs_ftruncate(fp, 700U), UFSD_RC_OK, "regrow: cut to 700");
        CHECK_EQ(ufs_ftruncate(fp, 1500U), UFSD_RC_OK, "regrow: back to 1500");
        ufs_fclose(&fp);
        CHECK_EQ(ft_check_file(ufs, wp("r"), 1500U, 700U, 6), 0,
                 "regrow: 700 bytes of data, then zeros");
    }

    /* A write past a hole: the position did not move with the size. */
    fp = ufs_fopen(ufs, wp("p"), "w");
    CHECK(fp != NULL, "hole: opened");
    if (fp) {
        ft_fill(buf, 5000U, 8, 0);
        CHECK_EQ(ufs_fwrite(buf, 1, 5000U, fp), 5000U, "hole: 5000 bytes written");
        CHECK_EQ(ufs_ftruncate(fp, 0), UFSD_RC_OK, "hole: cut to zero");
        memset(tail, 0xA5, sizeof tail);
        CHECK_EQ(ufs_fwrite(tail, 1, 10U, fp), 10U, "hole: ten bytes at 5000");
        ufs_fclose(&fp);
        CHECK_EQ(ft_size_of(ufs, wp("p")), 5010U, "hole: size");
        fp = ufs_fopen(ufs, wp("p"), "r");
        CHECK(fp != NULL, "hole: opened for reading");
        if (fp) {
            memset(got, 0xFF, sizeof got);
            CHECK_EQ(ufs_fread(got, 1, 5010U, fp), 5010U, "hole: read through the holes");
            memset(buf, 0, 5000U);
            CHECK(memcmp(got, buf, 5000U) == 0, "hole: zeros before the data");
            CHECK(memcmp(got + 5000U, tail, 10U) == 0, "hole: the data after them");
            ufs_fclose(&fp);
        }
    }

    /* The same size changes nothing. */
    fp = ufs_fopen(ufs, wp("s"), "w");
    CHECK(fp != NULL, "same: opened");
    if (fp) {
        CHECK_EQ(ft_put_handle(fp, 3U * g_bsize + 5U, 3), 3U * g_bsize + 5U, "same: written");
        w = free_blocks(ufs);
        CHECK_EQ(ufs_ftruncate(fp, 3U * g_bsize + 5U), UFSD_RC_OK, "same: to its size");
        CHECK_EQ(free_blocks(ufs), w, "same: no block changed hands");
        ufs_fclose(&fp);
        CHECK_EQ(ft_check_file(ufs, wp("s"), 3U * g_bsize + 5U, 3U * g_bsize + 5U, 3), 0,
                 "same: reads as written");
    }

    (void)ufs_remove(ufs, wp("g"));
    (void)ufs_remove(ufs, wp("e"));
    (void)ufs_remove(ufs, wp("r"));
    (void)ufs_remove(ufs, wp("p"));
    (void)ufs_remove(ufs, wp("s"));
    CHECK_EQ(free_blocks(ufs), free0, "grow: the filesystem is as it was");
}

/* ============================================================
** Refusals
** ============================================================ */

/* A handle made from a descriptor the server knows, for requests libufs does
** not make itself (a directory, an fd that is not open). */
static UFSFILE *
handle_for(const UFS *ufs, int fd)
{
    UFSFILE *fp = (UFSFILE *)calloc(1, sizeof(UFSFILE));

    if (fp) {
        memcpy(fp->eye, "LIBUFSFP", 8);
        fp->token = ufs->token;
        fp->fd    = fd;
    }
    return fp;
}

/* A file of the read-only filesystem, if it holds one, opened for reading:
** the cut is refused. */
static void
test_readonly_fs(UFS *ufs)
{
    UFSDDESC *od = ufs_diropen(ufs, OTHER, NULL);
    UFSDLIST *e;
    UFSFILE  *rp = NULL;
    char      path[80];

    if (od == NULL) return;
    e = ufs_dirread(od);
    while (e != NULL && rp == NULL) {
        if (e->name[0] != '.') {
            snprintf(path, sizeof path, "%s/%s", OTHER, e->name);
            rp = ufs_fopen(ufs, path, "r");
        }
        e = rp == NULL ? ufs_dirread(od) : NULL;
    }
    ufs_dirclose(&od);
    if (rp == NULL) return;
    CHECK_EQ(ufs_ftruncate(rp, 0), UFSD_RC_INVALID,
             "errors: a file on the read-only filesystem");
    ufs_fclose(&rp);
}

static void
test_errors(UFS *ufs, int have_other)
{
    UFSFILE      *fp, *bad;
    UFSDDESC     *dd;
    unsigned      free0;
    unsigned char b[10];

    printf("--- refusals ---\n");
    free0 = free_blocks(ufs);

    fp = ufs_fopen(ufs, wp("x"), "w");
    CHECK(fp != NULL, "errors: opened");
    if (!fp) return;
    CHECK_EQ(ft_put_handle(fp, 2000U, 2), 2000U, "errors: written");

    /* An fd that is not open: the table has 64 slots and this session uses
    ** few of them. */
    bad = handle_for(ufs, 63);
    CHECK(bad != NULL, "errors: handle for an fd that is not open");
    if (bad) {
        CHECK_EQ(ufs_ftruncate(bad, 10U), UFSD_RC_BADFD, "errors: BADFD");
        bad->fd = 64;
        CHECK_EQ(ufs_ftruncate(bad, 10U), UFSD_RC_BADFD, "errors: BADFD, fd past the table");
        free(bad);
    }
    CHECK_EQ(ufs_ftruncate(NULL, 10U), UFSD_RC_BADFD, "errors: no handle");

    /* A directory. */
    dd = ufs_diropen(ufs, g_work, NULL);
    CHECK(dd != NULL, "errors: directory opened");
    if (dd) {
        bad = handle_for(ufs, (int)dd->rec);
        CHECK(bad != NULL, "errors: handle for a directory");
        if (bad) {
            CHECK_EQ(ufs_ftruncate(bad, 0), UFSD_RC_ISDIR, "errors: ISDIR");
            free(bad);
        }
        ufs_dirclose(&dd);
    }

    /* A file opened for reading. */
    {
        UFSFILE *rp = ufs_fopen(ufs, wp("x"), "r");

        CHECK(rp != NULL, "errors: opened for reading");
        if (rp) {
            CHECK_EQ(ufs_ftruncate(rp, 0), UFSD_RC_INVALID, "errors: a read-only open");
            CHECK_EQ(ufs_ftruncate(rp, 99999U), UFSD_RC_INVALID,
                     "errors: a read-only open, growing");
            CHECK_EQ(ufs_fread(b, 1, 10U, rp), 10U, "errors: the handle still reads");
            ufs_fclose(&rp);
        }
    }
    if (have_other) test_readonly_fs(ufs);
    CHECK_EQ(ft_size_of(ufs, wp("x")), 2000U, "errors: the size is as it was");

    /* A length the file cannot reach: only where the block map ends below
    ** 4 GB (blocks of 2048 bytes or less). */
    if (g_bsize <= 2048U) {
        unsigned n   = g_bsize / 4U;
        unsigned max = (16U + n + n * n) * g_bsize;

        CHECK_EQ(ufs_ftruncate(fp, max), UFSD_RC_OK, "errors: the largest size");
        CHECK_EQ(ufs_ftruncate(fp, max + 1U), UFSD_RC_NOSPACE,
                 "errors: one byte past the largest size");
        CHECK_EQ(ufs_ftruncate(fp, 0xFFFFFFFFU), UFSD_RC_NOSPACE, "errors: 4 GB - 1");
        CHECK_EQ(ufs_ftruncate(fp, 2000U), UFSD_RC_OK, "errors: back to 2000");
    }
    CHECK_EQ(ft_put_handle(fp, 10U, 2), 10U, "errors: the handle still writes");
    ufs_fclose(&fp);
    CHECK_EQ(ufs_remove(ufs, wp("x")), UFSD_RC_OK, "errors: removed");
    CHECK_EQ(free_blocks(ufs), free0, "errors: the filesystem is as it was");
}

/* ============================================================
** Write-behind, and an unlinked file that is still open
** ============================================================ */

static void
test_open(UFS *ufs)
{
    UFSFILE *fp;
    unsigned free0, i;

    printf("--- open files ---\n");
    free0 = free_blocks(ufs);

    /* 100 bytes sit in libufs's write-behind buffer when the cut comes. */
    fp = ufs_fopen(ufs, wp("b"), "w");
    CHECK(fp != NULL, "writebehind: opened");
    if (fp) {
        for (i = 0; i < 100U; i++) ufs_fputc((INT32)('a' + i % 26U), fp);
        CHECK_EQ(ufs_ftruncate(fp, 50U), UFSD_RC_OK, "writebehind: cut to 50");
        ufs_fclose(&fp);
        CHECK_EQ(ft_size_of(ufs, wp("b")), 50U, "writebehind: 100 bytes written, cut to 50");
    }
    fp = ufs_fopen(ufs, wp("b"), "w");
    CHECK(fp != NULL, "writebehind: opened again");
    if (fp) {
        for (i = 0; i < 100U; i++) ufs_fputc('x', fp);
        CHECK_EQ(ufs_ftruncate(fp, 200U), UFSD_RC_OK, "writebehind: grown to 200");
        ufs_fclose(&fp);
        CHECK_EQ(ft_size_of(ufs, wp("b")), 200U, "writebehind: 100 bytes written, grown to 200");
    }
    CHECK_EQ(ufs_remove(ufs, wp("b")), UFSD_RC_OK, "writebehind: removed");

    /* A file whose last name is gone while it is open can still be cut, and
    ** gives everything back at its last close. */
    fp = ufs_fopen(ufs, wp("o"), "w");
    CHECK(fp != NULL, "unlinked: opened");
    if (fp) {
        unsigned used;

        CHECK_EQ(ft_put_handle(fp, 40U * g_bsize, 5), 40U * g_bsize, "unlinked: written");
        CHECK_EQ(ufs_remove(ufs, wp("o")), UFSD_RC_OK, "unlinked: removed while open");
        used = free0 - free_blocks(ufs);
        CHECK_EQ(used, blocks_for(40U * g_bsize), "unlinked: its blocks are still held");
        CHECK_EQ(ufs_ftruncate(fp, 20U * g_bsize), UFSD_RC_OK, "unlinked: cut while open");
        CHECK_EQ(free0 - free_blocks(ufs), blocks_for(20U * g_bsize),
                 "unlinked: 20 blocks still held");
        ufs_fclose(&fp);
        CHECK_EQ(free_blocks(ufs), free0, "unlinked: the last close gives everything back");
    }
}

/* The whole test on one filesystem; the double indirect cases need room for
** two files of 16 + n + 200 blocks, and skip themselves without it. */
static void
run(UFS *ufs, const char *home, int have_other)
{
    UFSSTATFS s;
    unsigned  free0;

    if (ufs_statfs(ufs, home, &s) != UFSD_RC_OK) {
        printf("TSTUFSFV: %s is not mounted, skipped\n", home);
        return;
    }
    g_bsize = s.bsize;
    g_f2    = (s.namemax == 255U);
    snprintf(g_home, sizeof g_home, "%s", home);
    snprintf(g_work, sizeof g_work, "%s/FTTEST", home);
    printf("TSTUFSFV: %s has %u-byte blocks, %u free\n", home, g_bsize, s.bfree);

    clean(ufs);
    free0 = free_blocks(ufs);
    CHECK_EQ(ufs_mkdir(ufs, g_work), UFSD_RC_OK, "work directory");

    test_shrink(ufs, free0);
    test_grow(ufs);
    test_errors(ufs, have_other);
    test_open(ufs);

    clean(ufs);
    CHECK_EQ(free_blocks(ufs), free0, "the filesystem is as it was found");
}

int
main(int argc, char **argv)
{
    UFS       *ufs;
    UFSDLIST   st;
    int        rc;
    int        have_other;

    (void)argc;

    rc = clib_apf_setup(argv[0]);
    if (rc) {
        printf("TSTUFSFV: APF setup failed, RC=%d\n", rc);
        return 8;
    }
    ufs = ufsnew();
    if (!ufs) {
        printf("TSTUFSFV: ufsnew() failed -- UFSD running?\n");
        return 8;
    }
    (void)ufs_setuser(ufs, OWNER, "SYS1");

    have_other = ufs_stat(ufs, OTHER, &st) == UFSD_RC_OK;
    if (!have_other)
        printf("TSTUFSFV: %s is not mounted, the read-only check is skipped\n", OTHER);

    run(ufs, HOME, have_other);
    run(ufs, BIGFS, have_other);

    ufsfree(&ufs);
    return mbt_test_summary("TSTUFSFV");
}
