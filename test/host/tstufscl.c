/* TSTUFSCL - the clean mark of a format 2 disk when a write fails at close
**
** At UNMOUNT and at the stop of the server the storage layer closes the mount
** and then detaches the block buffer and the group cache, which write once
** more what is still changed.  The superblock on the disk may say "clean"
** only when every write went through.  Each case fails one kind of write and
** reads the superblock from the image after the detach: not from the mount.
**
** Runs on the host only, over the RAM volume of ufsvol.h.
*/

#include "ufsvol.h"

#define NREC      16384U                /* 64 MB, more than one group        */
#define SB_REC    (F2_SB_AT / BSZ)

/* ---- which writes fail ------------------------------------------------- */

static unsigned g_hits;                 /* writes the filter has failed      */
static unsigned g_times;                /* how many it may still fail        */
static unsigned g_at;                   /* fail_rec(): this record           */

static int
fail_rec(unsigned sector, const void *buf)
{
    (void)buf;
    if (sector != g_at || g_times == 0U) return 0;
    g_times--;
    g_hits++;
    return 1;
}

/* Only the write of the superblock that carries the clean mark. */
static int
fail_mark(unsigned sector, const void *buf)
{
    if (sector != SB_REC || ((const unsigned char *)buf)[SB_CLEAN] == 0U
        || g_times == 0U)
        return 0;
    g_times--;
    g_hits++;
    return 1;
}

/* The same, but the record reaches the disk and the write still reports an
** error: what a failed write leaves behind is not known. */
static int
tear_mark(unsigned sector, const void *buf)
{
    if (!fail_mark(sector, buf)) return 0;
    memcpy(g_img + (size_t)sector * BSZ, buf, BSZ);
    return 1;
}

static void
fail(int (*filter)(unsigned, const void *), unsigned rec, unsigned times)
{
    g_wfail = filter;
    g_at    = rec;
    g_times = times;
    g_hits  = 0U;
}

/* ---- the volume ------------------------------------------------------- */

static unsigned
disk_clean(void)
{
    return g_img[F2_SB_AT + SB_CLEAN];
}

static unsigned
group_rec(unsigned cgx)
{
    const UFSD_F2 *f = g_disk.f2;

    return F2_FBLK(f, f2_cgstart(f, cgx) + f->cblkno);
}

static unsigned
summary_rec(void)
{
    const UFSD_F2 *f = g_disk.f2;

    return (f->csaddr << f->fshift) / BSZ;
}

/* A fresh volume mounted read/write, with a file on it. */
static void
start(int buffered)
{
    UFS *ufs;

    format(NREC);
    if (!buffered)
        CHECK(ufsd_bc_detach(&g_stc, &g_disk) == UFSD_RC_OK && !g_disk.bc,
              "the mount runs without a block buffer");
    ufs = ufsnew();
    CHECK(ufs != NULL && put_file(ufs, "/a", 5000U, 1) == 5000U,
          "a file is written");
    ufsfree(&ufs);
    CHECK_EQ(disk_clean(), 0U, "mounted: the disk says not clean");
}

/* What UNMOUNT and the stop do (ufsd#ini.c).  Returns the answer of the
** close, the one UFSD130W is issued for. */
static int
stop(void)
{
    int rc = ufsd_fs_close(&g_disk);

    (void)ufsd_bc_detach(&g_stc, &g_disk);
    (void)ufsd_cg_detach(&g_stc, &g_disk);
    ufsd_f2_umount(&g_disk);
    return rc;
}

static void
not_clean(const char *what)
{
    char msg[120];
    int  rc = stop();

    snprintf(msg, sizeof msg, "%s: the close reports the error", what);
    CHECK_EQ(rc, UFSD_RC_IO, msg);
    snprintf(msg, sizeof msg, "%s: the disk says not clean", what);
    CHECK_EQ(disk_clean(), 0U, msg);
    g_wfail = NULL;
}

/* ---- the cases -------------------------------------------------------- */

static void
test_good(int buffered)
{
    start(buffered);
    CHECK_EQ(stop(), UFSD_RC_OK, "all writes go through: the close is ok");
    CHECK_EQ(disk_clean(), 1U, "all writes go through: the disk says clean");
}

/* A disk that was not clean when the mount began stays so. */
static void
test_was_not_clean(void)
{
    start(1);
    CHECK_EQ(stop(), UFSD_RC_OK, "first close");
    g_img[F2_SB_AT + SB_CLEAN] = 0U;
    CHECK(mount_vol(), "mounted again");
    CHECK_EQ(stop(), UFSD_RC_OK, "not clean at mount: the close is ok");
    CHECK_EQ(disk_clean(), 0U, "not clean at mount: still not clean");
}

/* A changed group whose record cannot be written at the close. */
static void
test_group(int buffered, unsigned times)
{
    void *cgp;
    int   err = 0;

    start(buffered);
    cgp = ufsd_cg_get(&g_disk, 0U, &err);
    CHECK(cgp != NULL && ufsd_cg_put(&g_disk, cgp, 1) == UFSD_RC_OK,
          "a group is changed");
    fail(fail_rec, group_rec(0U), times);
    not_clean(times == 1U ? "a group write fails once" : "a group write fails");
    CHECK(g_hits != 0U, "the write was tried");
}

/* A group dropped earlier to make room: the disk never gets it, though every
** write works again at the close. */
static void
test_group_lost(void)
{
    void *cgp;
    int   err = 0;

    g_cg_max = 1U;
    start(1);
    CHECK(g_disk.f2->ncg > 1U, "the volume has two groups");
    cgp = ufsd_cg_get(&g_disk, 0U, &err);
    CHECK(cgp != NULL && ufsd_cg_put(&g_disk, cgp, 1) == UFSD_RC_OK,
          "group 0 is changed");
    fail(fail_rec, group_rec(0U), 1U);
    cgp = ufsd_cg_get(&g_disk, 1U, &err);
    CHECK(cgp != NULL && ufsd_cg_put(&g_disk, cgp, 0) == UFSD_RC_OK,
          "group 1 takes the slot");
    CHECK_EQ(g_hits, 1U, "group 0 is lost");
    not_clean("a group was lost");
    g_cg_max = 0U;
}

/* The summaries of the groups (fs_csaddr) cannot be written. */
static void
test_summary(int buffered)
{
    UFS *ufs;

    start(buffered);
    CHECK(summary_rec() != SB_REC && summary_rec() != group_rec(0U),
          "the summaries have a record of their own");
    fail(fail_rec, summary_rec(), ~0U);
    ufs = ufsnew();
    CHECK(ufs != NULL, "session");
    (void)ufs_mkdir(ufs, "/d");         /* changes the summaries */
    ufsfree(&ufs);
    not_clean("the summary record fails");
    CHECK(g_hits != 0U, "the write was tried");
}

/* A record that waits in the block buffer. */
static void
test_buffered_record(unsigned times)
{
    start(1);
    CHECK(ufsd_bc_update(&g_disk, NREC - 1U, 0U, "x", 1U, 0) == UFSD_RC_OK,
          "a record is changed in the block buffer");
    fail(fail_rec, NREC - 1U, times);
    not_clean(times == 1U ? "a buffered record fails once"
                          : "a buffered record fails");
    CHECK(g_hits != 0U, "the write was tried");
}

/* The write of the clean mark itself fails.  The detach, whose writes work
** again, must not bring the mark to the disk after UFSD130W. */
static void
test_mark(int buffered)
{
    start(buffered);
    fail(fail_mark, SB_REC, 1U);
    not_clean("the write of the clean mark fails");
    CHECK_EQ(g_hits, 1U, "it was tried once");

    start(buffered);
    fail(tear_mark, SB_REC, 1U);
    not_clean("the clean mark reaches the disk, the write fails");
    CHECK_EQ(g_hits, 1U, "it was tried once");
}

int
main(void)
{
    int buffered;

    for (buffered = 1; buffered >= 0; buffered--) {
        test_good(buffered);
        test_group(buffered, ~0U);
        test_group(buffered, 1U);
        test_summary(buffered);
        test_mark(buffered);
    }
    test_was_not_clean();
    test_group_lost();
    test_buffered_record(~0U);
    test_buffered_record(1U);

    free(g_img);
    return mbt_test_summary("TSTUFSCL");
}
