/* TSTUFSBA.C - no block is handed out twice (#169, #171)
**
** Host-only.  A client writes files through libufs; the request goes to the
** real file layer (src/ufsd#fil.c), the real format 2 allocator and block
** map (src/ufsd#u1*.c) and the real block buffer and group cache.  Only the
** two ends are stand-ins: libufs_transport() plays the SVC routine and
** ufsd_dispatch's response copying, and ufsd_blk_read/write keep the volume
** in a RAM image.  The volume is formatted the way UFSFMT formats a format 2
** disk, from ufsfmt_f2_geometry().
**
** The property under test: after every batch of writes
**
**   - each block read back equals the block written,
**   - no fragment is claimed by two inodes (data blocks and indirect blocks),
**   - every bitmap, counter and summary of the groups agrees with the inodes
**     (the checker of ufsf2chk.h does what fsck_ffs does for the blocks),
**   - when the files are removed again, every fragment is back in the free
**     count.
**
** Why it first failed (format 1): the free block scan only counted the
** blocks an inode on disk points to, so the blocks do_fwrite had assigned in
** its in-memory copy of the inode were handed out a second time.  A format 2
** disk has no scan and no free cache: the allocator marks a fragment used in
** the group's bitmap when it hands it out.  What the test keeps is the
** outcome the bug broke, and the places where one call takes several blocks:
** the calls of libufs are at most 4096 bytes, and a call takes two blocks
** when it does not start on a block boundary; a file's tail is a run of
** fragments that moves when it grows; past 12 blocks the indirect block
** comes into play.  test_full_volume() runs calls into a volume with fewer
** free blocks than the call needs.
**
** What was format 1 only is gone: the V7 free chain and the two states of a
** volume with and without it, the free cache and its overflow, REBUILD, the
** scan counter, a freed block read as a chain block, and the 512-byte block
** size.
**
** The fixture (the RAM volume, the stand-ins, the checker) is ufsvol.h,
** shared with TSTUFSDI and TSTUFSFT.
*/

#include "ufsvol.h"

/* ============================================================
** What a test run is made of
** ============================================================ */

typedef struct run {
    const char *label;
    unsigned    nrec;       /* volume size in blocks of 4096 bytes      */
    int         nfiles;
    unsigned    fbytes;     /* bytes per file                           */
    unsigned    chunk;      /* bytes per ufs_fwrite call                */
    unsigned    skew;       /* a first call of this many bytes, so the
                            ** calls that follow start off a boundary  */
} RUN;

static void
write_file(UFS *ufs, const RUN *r, int i, unsigned char *want,
           unsigned *errors)
{
    UFSFILE *fp;
    char     path[32];
    unsigned off = 0, n;

    fill(want, r->fbytes, i, 1);
    snprintf(path, sizeof path, "/w/t%d", i);
    fp = ufs_fopen(ufs, path, "w");
    if (!fp) { (*errors)++; return; }
    while (off < r->fbytes) {
        n = off == 0 && r->skew != 0 ? r->skew : r->chunk;
        if (n > r->fbytes - off) n = r->fbytes - off;
        if (ufs_fwrite(want + off, 1, n, fp) < n) {
            (*errors)++;
            break;
        }
        off += n;
    }
    ufs_fclose(&fp);
}

/* Reads file i back and returns the number of blocks that differ. */
static unsigned
verify_file(UFS *ufs, const RUN *r, int i, unsigned char *buf,
            unsigned char *want, unsigned *errors)
{
    UFSFILE *fp;
    char     path[32];
    unsigned got = 0, n, b, bad = 0;

    fill(want, r->fbytes, i, 1);
    snprintf(path, sizeof path, "/w/t%d", i);
    fp = ufs_fopen(ufs, path, "r");
    if (!fp) { (*errors)++; return 0; }
    while (got < r->fbytes) {
        n = ufs_fread(buf + got, 1, r->fbytes - got, fp);
        if (n == 0) break;
        got += n;
    }
    ufs_fclose(&fp);
    if (got != r->fbytes) (*errors)++;
    for (b = 0; b * BSZ < r->fbytes; b++) {
        n = r->fbytes - b * BSZ < BSZ ? r->fbytes - b * BSZ : BSZ;
        if (memcmp(buf + (size_t)b * BSZ, want + (size_t)b * BSZ, n) != 0)
            bad++;
    }
    return bad;
}

/* Writes the files in batches; each batch is checked, read back block by
** block and removed.  *inconsistent is the sum of what the checker found;
** *leaked is the fragments the removed files did not give back.  Returns the
** number of blocks that read back wrong. */
static unsigned
run_files(UFS *ufs, const RUN *r, unsigned *inconsistent, unsigned *leaked,
          unsigned *errors)
{
    unsigned char *buf  = (unsigned char *)malloc(r->fbytes);
    unsigned char *want = (unsigned char *)malloc(r->fbytes);
    unsigned       bad = 0, base = 0;
    int            b0, i, end;
    char           path[32];

    *inconsistent = 0;
    *leaked       = 0;
    for (b0 = 0; b0 < r->nfiles; b0 += 20) {
        end = b0 + 20 < r->nfiles ? b0 + 20 : r->nfiles;
        for (i = b0; i < end; i++)
            write_file(ufs, r, i, want, errors);

        *inconsistent += audit_errors(r->label);

        for (i = b0; i < end; i++)
            bad += verify_file(ufs, r, i, buf, want, errors);

        for (i = b0; i < end; i++) {
            snprintf(path, sizeof path, "/w/t%d", i);
            if (ufs_remove(ufs, path) != UFSD_RC_OK) (*errors)++;
        }
        /* The first batch has made the directory what it stays; from then
        ** on the free count after the removals is the same. */
        if (b0 == 0) base = free_frags();
        else if (free_frags() != base) *leaked += 1U;
    }
    free(buf);
    free(want);
    return bad;
}

static void
scenario(const RUN *r)
{
    char     msg[160];
    UFS     *ufs = start_work(r->nrec);
    unsigned errors = 0, bad, inconsistent, leaked;

    CHECK(ufs != NULL, "session and /w");
    if (ufs == NULL) return;

    bad = run_files(ufs, r, &inconsistent, &leaked, &errors);
    printf("  %s: %u wrong blocks, %u inconsistencies, %u batches that "
           "leaked, %u errors\n", r->label, bad, inconsistent, leaked, errors);

    snprintf(msg, sizeof msg, "%s: no request failed", r->label);
    CHECK_EQ(errors, 0, msg);
    snprintf(msg, sizeof msg, "%s: every block reads back as written", r->label);
    CHECK_EQ(bad, 0, msg);
    snprintf(msg, sizeof msg, "%s: no fragment claimed twice, the groups agree "
             "with the inodes", r->label);
    CHECK_EQ(inconsistent, 0, msg);
    snprintf(msg, sizeof msg, "%s: removing the files gives every fragment back",
             r->label);
    CHECK_EQ(leaked, 0, msg);
    ufsfree(&ufs);
}

#define KB32   32768U
#define KB96   98304U

static void
test_libufs_calls(void)
{
    static const RUN runs[] = {
        /* 8-block files: direct blocks only, one block per call.        */
        { "calls of 200",                       2048, 200, KB32,  200, 0 },
        { "calls of 256",                       2048, 200, KB32,  256, 0 },
        { "calls of 3000",                      2048, 200, KB32, 3000, 0 },
        { "calls of 4096",                      2048, 200, KB32, 4096, 0 },
        /* 24 blocks per file: the single indirect block comes into play. */
        { "24-block files, calls of 4096",      2048,  40, KB96, 4096, 0 },
        /* calls off a block boundary: every call takes two blocks.      */
        { "calls of 4096 off the boundary",     2048, 200, KB32, 4096, 100 },
        /* a tail of fragments that grows and moves with every call.     */
        { "5000 bytes, calls of 300",           2048, 200, 5000,  300, 0 },
        { "37000 bytes, calls of 1000",         2048, 200, 37000, 1000, 0 },
        { "37000 bytes, calls of 4096 off the boundary",
                                                2048, 200, 37000, 4096, 1000 },
    };
    unsigned i;

    for (i = 0; i < sizeof runs / sizeof runs[0]; i++)
        scenario(&runs[i]);
}

/* The request buffer holds 4096 bytes and the server holds the client to
** that.  If this limit ever goes, calls of many blocks become possible and
** the property tests above must grow to cover them. */
static void
test_oversize_refused(void)
{
    UFS           *ufs = start_work(2048U);
    unsigned char *data;
    unsigned       before, w = 99;
    int            fd, rc;

    CHECK(ufs != NULL, "oversize: session and /w");
    if (!ufs) return;
    data = (unsigned char *)calloc(1, 8192U);

    before = free_frags();
    fd = srv_open("/w/big");
    rc = srv_write(fd, data, 8192U, &w);
    srv_close(fd);
    CHECK_EQ(rc, UFSD_RC_INVALID, "oversize: a count above 4096 is refused");
    CHECK_EQ(w, 0, "oversize: nothing is reported written");
    CHECK_EQ(free_frags(), before, "oversize: no fragment was taken");
    audit_image("oversize");
    ufsfree(&ufs);
    free(data);
}

/* Writes files of 8 blocks, a block to a call, until a write is refused.
** Returns the number of files, the last of them cut short. */
static unsigned
fill_volume(unsigned char *data)
{
    unsigned nfile = 0, w, n;
    char     path[32];
    int      fd, rc = UFSD_RC_OK;

    while (rc == UFSD_RC_OK && nfile < 2000U) {
        snprintf(path, sizeof path, "/w/f%u", nfile++);
        fd = srv_open(path);
        if (fd < 0) break;
        for (n = 0; n < 8U && rc == UFSD_RC_OK; n++)
            rc = srv_write(fd, data, BSZ, &w);
        srv_close(fd);
    }
    return nfile;
}

/* A call that needs more blocks than are left stops with NOSPACE and keeps
** what it wrote; none of the blocks it took is handed out a second time, and
** removing the file gives all of them back. */
static void
test_full_volume(void)
{
    UFS            *ufs = start_work(1100U);
    unsigned char  *data;
    unsigned        w = 0, total = 0, nfile, base;
    int             fd, rc = UFSD_RC_OK, calls = 0;
    UFSDLIST        st;
    UFSFILE        *fp;
    unsigned char  *got;

    CHECK(ufs != NULL, "full volume: session and /w");
    if (!ufs) return;
    data = (unsigned char *)malloc(BSZ);
    got  = (unsigned char *)malloc(64U * BSZ);
    fill(data, BSZ, 1, 1);

    /* The name exists before the volume is filled: a name that has to be
    ** added later might need a directory block of its own. */
    srv_close(srv_open("/w/over"));
    nfile = fill_volume(data);
    CHECK(nfile > 10U, "full volume: files until the volume is full");
    CHECK(usable_frags() <= 0, "full volume: nothing above the reserve is left");
    audit_image("full volume");

    /* Give 8 blocks back, then ask for more than that, off the boundary. */
    CHECK_EQ(ufs_remove(ufs, "/w/f0"), UFSD_RC_OK, "full volume: f0 removed");
    CHECK(usable_frags() >= 8 * 4 - 4, "full volume: its 8 blocks are free");
    base = free_frags();

    fd = srv_open("/w/over");
    while (calls < 40) {
        rc = srv_write(fd, data, 100U, &w);          /* off the boundary */
        if (rc != UFSD_RC_OK) break;
        total += w;
        rc = srv_write(fd, data, BSZ, &w);           /* a call of two blocks */
        if (rc != UFSD_RC_OK) { total += w; break; }
        total += w;
        calls++;
    }
    srv_close(fd);
    printf("  full volume: %u bytes written, rc %d\n", total, rc);
    CHECK_EQ(rc, UFSD_RC_NOSPACE, "full volume: the call ends with NOSPACE");
    CHECK(total >= 7U * BSZ && total <= 9U * BSZ + 2U * BSZ,
          "full volume: about the 8 free blocks were written");
    CHECK(usable_frags() <= 0, "full volume: nothing left above the reserve");
    CHECK_EQ(ufs_stat(ufs, "/w/over", &st), UFSD_RC_OK, "full volume: stat");
    CHECK_EQ(st.filesize, total, "full volume: the size is what was written");
    audit_image("full volume, after the refused call");

    fp = ufs_fopen(ufs, "/w/over", "r");
    CHECK(fp != NULL, "full volume: the file opens");
    if (fp) {
        unsigned n, off = 0, okpat = 1;
        unsigned char pat[BSZ];

        /* The file holds the 100 bytes and the 4096 bytes alternately. */
        while (off < total && okpat) {
            n = ufs_fread(got, 1, 100U, fp);
            if (n == 0) break;
            fill(pat, BSZ, 1, 1);
            if (memcmp(got, pat, n) != 0) okpat = 0;
            off += n;
            if (off >= total) break;
            n = ufs_fread(got, 1, BSZ, fp);
            if (n == 0) break;
            if (memcmp(got, pat, n) != 0) okpat = 0;
            off += n;
        }
        CHECK(off == total && okpat, "full volume: what was written reads back");
        ufs_fclose(&fp);
    }

    CHECK_EQ(ufs_remove(ufs, "/w/over"), UFSD_RC_OK, "full volume: removed");
    CHECK_EQ(free_frags(), base, "full volume: every fragment it took is back");
    audit_image("full volume, after the removal");
    ufsfree(&ufs);
    free(data);
    free(got);
}

/* The space of a removed file is handed out again, and only that space: the
** files that stay read back as written.  The volume is full, so the only
** blocks the new file may get are the ones the removed file gave back. */
static void
test_freed_space_reused(void)
{
    UFS           *ufs = start_work(1100U);
    unsigned char *data, *want, *got;
    unsigned       w, nfile, i, bad = 0, wrote = 0;
    int            fd, rc = UFSD_RC_OK;
    UFSFILE       *fp;
    char           path[32];

    CHECK(ufs != NULL, "reuse: session and /w");
    if (!ufs) return;
    data = (unsigned char *)malloc(BSZ);
    want = (unsigned char *)malloc(8U * BSZ);
    got  = (unsigned char *)malloc(8U * BSZ);
    fill(data, BSZ, 3, 1);

    srv_close(srv_open("/w/g"));
    nfile = fill_volume(data);
    CHECK(nfile > 10U, "reuse: the volume fills up");
    CHECK(usable_frags() <= 0, "reuse: nothing above the reserve is left");

    CHECK_EQ(ufs_remove(ufs, "/w/f1"), UFSD_RC_OK, "reuse: f1 removed");
    fd = srv_open("/w/g");
    for (i = 0; i < 16U && rc == UFSD_RC_OK; i++) {
        rc = srv_write(fd, data, BSZ, &w);
        wrote += w;
    }
    srv_close(fd);
    printf("  reuse: %u bytes written into the space of f1, rc %d\n", wrote, rc);
    CHECK_EQ(rc, UFSD_RC_NOSPACE, "reuse: the new file gets the freed space and no more");
    CHECK(wrote >= 7U * BSZ && wrote <= 9U * BSZ,
          "reuse: about the 8 blocks f1 held");
    audit_image("reuse");

    /* Every file that stays reads back as written: none lost a block to g. */
    for (i = 2; i + 1U < nfile; i++) {
        snprintf(path, sizeof path, "/w/f%u", i);
        fp = ufs_fopen(ufs, path, "r");
        if (!fp) { bad++; continue; }
        w = ufs_fread(got, 1, 8U * BSZ, fp);
        ufs_fclose(&fp);
        if (w != 8U * BSZ) { bad++; continue; }
        for (w = 0; w < 8U; w++) memcpy(want + (size_t)w * BSZ, data, BSZ);
        if (memcmp(got, want, 8U * BSZ) != 0) bad++;
    }
    CHECK_EQ(bad, 0, "reuse: the other files are as they were written");
    ufsfree(&ufs);
    free(data);
    free(want);
    free(got);
}

int
main(void)
{
    printf("TSTUFSBA: block allocation (#169, #171)\n");
    test_libufs_calls();
    test_oversize_refused();
    test_full_volume();
    test_freed_space_reused();
    return mbt_test_summary("TSTUFSBA");
}
