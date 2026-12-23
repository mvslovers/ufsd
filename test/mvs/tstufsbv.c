/* TSTUFSBV.C - no block is handed out twice, against a running server (#178)
**
** MVS-only: drives UFSD through libufs.  The MVS counterpart of TSTUFSBA, which
** runs the same property on the host against a RAM volume (#169).
**
** The fault of #169 was a free block scan that put a block back into the free
** block cache which a write had just taken, so a later write got the same
** physical block again: roughly one file in twenty of 32 KB ended with one
** block that held the content of a block of another file.  The write was
** acknowledged and the file had the right size; only reading the blocks back
** shows it.  This test is that check, kept: it writes 32 KB files through
** libufs to the working area of a standard UFSD (/u/ibmuser), reads every block back,
** compares it with what was written, and names every file that has a block
** wrong, with the block, and whose block it holds.
**
** The files go in rounds of ROUND files.  A round is written, read back and
** removed, so that the blocks it frees refill the free block cache of the
** next one; the scan that refills the cache is where the fault was.  Pass 1
** writes in calls of one 4096-byte block, pass 2 in calls that do not start
** and end on a block boundary.  Every block starts with its file's number and
** its own number, so a block that landed in the wrong place says where it
** came from.
**
** It passes against UFSD 1.5.2 and later and fails against 1.4.0 and 1.5.1
** (ten wrong files in 200 on a container with one CPU).  Without a mounted
** /u/ibmuser it fails: a guard that skips itself guards nothing.
**
** The test leaves /u/ibmuser as it found it: every name it makes it removes.
*/

#include <mbtcheck.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <mvs/apf.h>
#include "libufs.h"

#define HOME        "/u/ibmuser"
#define WORK        HOME "/BLKSHR"
#define FBYTES      32768U      /* bytes per file                           */
#define ROUND       20U         /* files per round                          */
#define PASS1_FILES 200U        /* pass 1: calls of 4096 bytes              */
#define PASS2_FILES 60U         /* pass 2: calls of 1000 bytes, a skew first */
#define MAXFILES    (PASS1_FILES + PASS2_FILES)
#define UNIT        4096U       /* the unit a file is compared in           */
#define SHOW        20U         /* wrong blocks listed with their names     */

static unsigned g_listed;       /* wrong blocks listed so far               */

static void
fill_block(unsigned char *p, unsigned len, unsigned id, unsigned idx)
{
    unsigned x = id * 7919U + idx * 104729U + 1U;

    p[0] = (unsigned char)(id >> 8);
    p[1] = (unsigned char)id;
    p[2] = (unsigned char)(idx >> 8);
    p[3] = (unsigned char)idx;
    for (unsigned k = 4; k < len; k++) {
        x = x * 1103515245U + 12345U;
        p[k] = (unsigned char)(x >> 16);
    }
}

/* What file `id` holds, block by block of the file system's size. */
static void
fill_file(unsigned char *p, unsigned id)
{
    for (unsigned b = 0; b * UNIT < FBYTES; b++)
        fill_block(p + (size_t)b * UNIT, UNIT, id, b);
}

static void
path_of(char *path, size_t sz, unsigned id)
{
    snprintf(path, sz, WORK "/f%04u", id);
}

/* Writes file `id` in calls of `chunk` bytes, the first one of `skew` bytes
** when that is not 0.  Returns 0, or 1 when a call wrote less than asked. */
static int
write_file(UFS *ufs, unsigned id, unsigned char *want, unsigned chunk,
           unsigned skew)
{
    UFSFILE *fp;
    char     path[32];
    unsigned off = 0;
    unsigned n;
    int      bad = 0;

    fill_file(want, id);
    path_of(path, sizeof path, id);
    fp = ufs_fopen(ufs, path, "w");
    if (!fp) return 1;
    while (off < FBYTES) {
        n = off == 0 && skew != 0 ? skew : chunk;
        if (n > FBYTES - off) n = FBYTES - off;
        if (ufs_fwrite(want + off, 1, n, fp) < n) {
            bad = 1;
            break;
        }
        off += n;
    }
    ufs_fclose(&fp);
    return bad;
}

/* Says what a wrong block holds: the block of another file, if it is one. */
static void
report_block(const char *path, unsigned id, unsigned b,
             const unsigned char *got)
{
    unsigned char *probe;
    unsigned       oid = ((unsigned)got[0] << 8) | got[1];
    unsigned       oidx = ((unsigned)got[2] << 8) | got[3];

    if (g_listed++ >= SHOW) return;
    probe = (unsigned char *)malloc(UNIT);
    if (probe && oid < MAXFILES && oidx * UNIT < FBYTES) {
        fill_block(probe, UNIT, oid, oidx);
        if (memcmp(probe, got, UNIT) == 0) {
            printf("TSTUFSBV: %s: block %u holds block %u of " WORK "/f%04u\n",
                   path, b, oidx, oid);
            free(probe);
            return;
        }
    }
    printf("TSTUFSBV: %s: block %u is not what was written (file %u)\n",
           path, b, id);
    free(probe);
}

/* Reads file `id` back and returns the number of blocks that differ, plus
** one when the file is short or longer than written. */
static unsigned
verify_file(UFS *ufs, unsigned id, unsigned char *buf, unsigned char *want)
{
    UFSFILE *fp;
    char     path[32];
    unsigned got = 0;
    unsigned n;
    unsigned bad = 0;
    unsigned char extra;

    fill_file(want, id);
    path_of(path, sizeof path, id);
    fp = ufs_fopen(ufs, path, "r");
    if (!fp) {
        printf("TSTUFSBV: %s: cannot be opened\n", path);
        return 1;
    }
    while (got < FBYTES) {
        n = ufs_fread(buf + got, 1, FBYTES - got, fp);
        if (n == 0) break;
        got += n;
    }
    if (got == FBYTES && ufs_fread(&extra, 1, 1, fp) != 0) {
        printf("TSTUFSBV: %s: longer than the %u bytes written\n", path, FBYTES);
        bad++;
    }
    ufs_fclose(&fp);
    if (got != FBYTES) {
        printf("TSTUFSBV: %s: %u bytes read, %u written\n", path, got, FBYTES);
        return bad + 1;
    }
    for (unsigned b = 0; b * UNIT < FBYTES; b++) {
        if (memcmp(buf + (size_t)b * UNIT, want + (size_t)b * UNIT,
                   UNIT) != 0) {
            report_block(path, id, b, buf + (size_t)b * UNIT);
            bad++;
        }
    }
    return bad;
}

/* The files first..first+nfiles-1, ROUND at a time: written, read back,
** removed.  Returns the number of files with a wrong block. */
static unsigned
run_pass(UFS *ufs, unsigned first, unsigned nfiles, unsigned chunk,
         unsigned skew, unsigned *wblocks, unsigned *errors)
{
    unsigned char *buf  = (unsigned char *)malloc(FBYTES);
    unsigned char *want = (unsigned char *)malloc(FBYTES);
    unsigned       files_bad = 0;
    char           path[32];

    if (!buf || !want) {
        free(buf);
        free(want);
        (*errors)++;
        return 0;
    }
    for (unsigned r = 0; r < nfiles; r += ROUND) {
        unsigned end = r + ROUND < nfiles ? r + ROUND : nfiles;
        for (unsigned i = r; i < end; i++)
            *errors += (unsigned)write_file(ufs, first + i, want, chunk, skew);
        for (unsigned i = r; i < end; i++) {
            unsigned nb = verify_file(ufs, first + i, buf, want);
            if (nb) {
                files_bad++;
                *wblocks += nb;
            }
        }
        for (unsigned i = r; i < end; i++) {
            path_of(path, sizeof path, first + i);
            if (ufs_remove(ufs, path) != UFSD_RC_OK) (*errors)++;
        }
    }
    free(buf);
    free(want);
    return files_bad;
}

/* Removes what a failed run may have left. */
static void
clean(UFS *ufs)
{
    UFSDLIST st;
    char     path[32];

    if (ufs_stat(ufs, WORK, &st) != UFSD_RC_OK) return;
    for (unsigned i = 0; i < MAXFILES; i++) {
        path_of(path, sizeof path, i);
        (void)ufs_remove(ufs, path);
    }
    (void)ufs_rmdir(ufs, WORK);
}

int
main(int argc, char **argv)
{
    UFS      *ufs;
    UFSSTATFS s;
    UFSDLIST  st;
    unsigned  bad1;
    unsigned  bad2;
    unsigned  wblocks = 0;
    unsigned  errors = 0;
    unsigned  need;
    time_t    t0;
    int       rc;

    (void)argc;

    rc = clib_apf_setup(argv[0]);
    if (rc) {
        printf("TSTUFSBV: APF setup failed, RC=%d\n", rc);
        return 8;
    }
    ufs = ufsnew();
    if (!ufs) {
        printf("TSTUFSBV: ufsnew() failed -- UFSD running?\n");
        return 8;
    }
    /* HOME is writable for its owner only; the image's IBMUSER, as in TSTUFSNV. */
    (void)ufs_setuser(ufs, "IBMUSER", "SYS1");

    if (ufs_stat(ufs, HOME, &st) != UFSD_RC_OK) {
        CHECK(0, HOME " is mounted");
        ufsfree(&ufs);
        return mbt_test_summary("TSTUFSBV");
    }
    /* STATFS is newer than the server this test also has to run against
    ** (1.4.0, 1.5.1): the room check is made when it answers. */
    if (ufs_statfs(ufs, HOME, &s) == UFSD_RC_OK && s.bsize != 0) {
        need = ROUND * (FBYTES / s.bsize + 2U) + 64U;
        printf("TSTUFSBV: " HOME " has %u-byte blocks, %u free, a round needs %u\n",
               s.bsize, s.bfree, need);
        CHECK(s.bfree >= need, HOME " has room for one round");
    }
    if (mbt_failed) {
        ufsfree(&ufs);
        return mbt_test_summary("TSTUFSBV");
    }

    clean(ufs);
    t0 = time(NULL);
    CHECK_EQ(ufs_mkdir(ufs, WORK), UFSD_RC_OK, "mkdir " WORK);

    bad1 = run_pass(ufs, 0U, PASS1_FILES, 4096U, 0U, &wblocks, &errors);
    printf("TSTUFSBV: pass 1: %u files of %u bytes in calls of 4096, "
           "%u with a wrong block\n", PASS1_FILES, FBYTES, bad1);
    bad2 = run_pass(ufs, PASS1_FILES, PASS2_FILES, 1000U, 777U, &wblocks,
                    &errors);
    printf("TSTUFSBV: pass 2: %u files of %u bytes in calls of 1000 after "
           "one of 777, %u with a wrong block\n", PASS2_FILES, FBYTES, bad2);
    printf("TSTUFSBV: %ld seconds elapsed\n", (long)(time(NULL) - t0));
    if (g_listed > SHOW)
        printf("TSTUFSBV: %u more wrong blocks not listed\n", g_listed - SHOW);

    CHECK_EQ(errors, 0U, "every file was written, opened and removed");
    CHECK_EQ(bad1, 0U, "pass 1: no file has a wrong block");
    CHECK_EQ(bad2, 0U, "pass 2: no file has a wrong block");
    CHECK_EQ(wblocks, 0U, "no block holds anything but what was written");

    clean(ufs);
    CHECK(ufs_stat(ufs, WORK, &st) != UFSD_RC_OK, WORK " is removed");
    ufsfree(&ufs);
    return mbt_test_summary("TSTUFSBV");
}
