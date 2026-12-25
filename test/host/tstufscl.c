/* TSTUFSCL - the clean mark of a format 2 disk when a block cannot be written
** or read, or a request gets no work buffer
**
** At UNMOUNT and at the stop of the server the storage layer closes the mount
** and then detaches the block buffer and the group cache, which write once
** more what is still changed.  The superblock on the disk may say "clean"
** only when every write went through.  Each case fails one kind of write and
** reads the superblock from the image after the detach: not from the mount.
**
** A write that fails earlier counts too: inside a request, after which every
** later write works again, and at the mount, when the clean mark is taken off
** the disk.  So does a read that fails inside a request: the request ends
** there, and half of it can be on the disk.  So does a work buffer a request
** cannot get.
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

/* ---- a write that fails before the close ------------------------------- */

/* Every write is good again: the close writes all of it, and says that it
** did not mark the disk. */
static void
kept_not_clean(const char *what)
{
    char msg[120];
    int  rc;

    g_wfail = NULL;
    g_fail_rrec = 0U;
    rc = stop();
    snprintf(msg, sizeof msg, "%s: the close says the disk is not marked", what);
    CHECK_EQ(rc, UFSD_FS_NOTCLEAN, msg);
    snprintf(msg, sizeof msg, "%s: the disk says not clean", what);
    CHECK_EQ(disk_clean(), 0U, msg);
}

/* A whole record, written at once: with and without the block buffer. */
static void
test_early_whole(int buffered)
{
    static unsigned char blk[BSZ];

    start(buffered);
    fail(fail_rec, NREC - 1U, 1U);
    CHECK_EQ(ufsd_bc_write(&g_disk, NREC - 1U, blk), UFSD_RC_IO,
             "the write of a whole record fails");
    kept_not_clean("a whole record failed earlier");
}

/* A part of a record without the block buffer: the write fails, or the read
** before it does, and then the change never reaches the disk. */
static void
test_early_part(void)
{
    start(0);
    fail(fail_rec, NREC - 1U, 1U);
    CHECK_EQ(ufsd_bc_update(&g_disk, NREC - 1U, 0U, "x", 1U, 0), UFSD_RC_IO,
             "the write of a part of a record fails");
    kept_not_clean("an unbuffered update failed earlier");

    start(0);
    g_fail_rrec = NREC - 1U;
    CHECK_EQ(ufsd_bc_update(&g_disk, NREC - 1U, 0U, "x", 1U, 0), UFSD_RC_IO,
             "the read of a part of a record fails");
    kept_not_clean("an unbuffered update could not read");

    start(1);
    g_fail_rrec = NREC - 1U;
    CHECK_EQ(ufsd_bc_update(&g_disk, NREC - 1U, 0U, "x", 1U, 0), UFSD_RC_IO,
             "a part of a record that is not buffered cannot be read");
    kept_not_clean("a buffered update could not read");
}

/* A record that waits in the block buffer, and a group that waits in its
** cache: the write fails once and works at the next flush. */
static void
test_early_flush(int buffered)
{
    void *cgp;
    int   err = 0;

    if (buffered) {
        start(1);
        CHECK(ufsd_bc_update(&g_disk, NREC - 1U, 0U, "x", 1U, 0)
              == UFSD_RC_OK, "a record is changed in the block buffer");
        fail(fail_rec, NREC - 1U, 1U);
        CHECK_EQ(ufsd_bc_flush(&g_disk), UFSD_RC_IO, "its flush fails");
        kept_not_clean("a flush of the block buffer failed earlier");
    }

    start(buffered);
    cgp = ufsd_cg_get(&g_disk, 0U, &err);
    CHECK(cgp != NULL && ufsd_cg_put(&g_disk, cgp, 1) == UFSD_RC_OK,
          "a group is changed");
    fail(fail_rec, group_rec(0U), 1U);
    CHECK_EQ(ufsd_cg_flush(&g_disk), UFSD_RC_IO, "its flush fails");
    kept_not_clean("a flush of the group cache failed earlier");
}

/* ---- every write of a few requests, one per run ------------------------ */

static unsigned g_nth;                  /* fail_nth(): counted from 1        */
static unsigned g_seen;

static int
fail_nth(unsigned sector, const void *buf)
{
    (void)sector;
    (void)buf;
    if (++g_seen != g_nth) return 0;
    g_hits++;
    return 1;
}

static void
requests(void)
{
    UFS *ufs = ufsnew();

    CHECK(ufs != NULL, "session");
    if (!ufs) return;
    (void)ufs_mkdir(ufs, "/d");
    (void)put_file(ufs, "/d/b", 3000U, 2);
    (void)put_file(ufs, "/a", 60000U, 3);       /* over an indirect block */
    (void)ufs_remove(ufs, "/d/b");
    ufsfree(&ufs);
}

static void
test_each_write(int buffered)
{
    unsigned runs = 0U;
    unsigned marked = 0U;
    unsigned other = 0U;
    char     msg[120];

    for (g_nth = 1U; ; g_nth++) {
        int rc;

        start(buffered);
        fail(fail_nth, 0U, 0U);
        g_seen = 0U;
        requests();
        if (g_hits == 0U) break;        /* there is no n-th write */
        g_wfail = NULL;
        rc = stop();
        runs++;
        if (disk_clean() != 0U) marked++;
        if (rc != UFSD_FS_NOTCLEAN) other++;
    }
    g_wfail = NULL;
    CHECK_EQ(stop(), UFSD_RC_OK, "no write failed: the close is ok");
    CHECK_EQ(disk_clean(), 1U, "no write failed: the disk says clean");

    printf("  %s block buffer: %u runs, one failed write each\n",
           buffered ? "with" : "without", runs);
    CHECK(runs > 10U, "the requests write");
    snprintf(msg, sizeof msg, "%s block buffer: no run leaves the disk clean",
             buffered ? "with" : "without");
    CHECK_EQ(marked, 0U, msg);
    snprintf(msg, sizeof msg, "%s block buffer: every close says so",
             buffered ? "with" : "without");
    CHECK_EQ(other, 0U, msg);
}

/* ---- a read that fails before the close -------------------------------- */

static int
fail_read_nth(unsigned sector)
{
    (void)sector;
    if (++g_seen != g_nth) return 0;
    g_hits++;
    return 1;
}

/* The requests of test_each_write(), one failed read per run.  The mount is
** taken anew before them, so that the caches are empty and the requests read
** from the disk; with nbuf = 1 the block buffer and the group cache give up a
** record for almost every other one. */
static void
test_each_read(int buffered, unsigned nbuf)
{
    unsigned runs = 0U;
    unsigned marked = 0U;
    unsigned broken = 0U;
    unsigned other = 0U;
    char     how[60];
    char     msg[120];

    snprintf(how, sizeof how, "%s block buffer, %s caches",
             buffered ? "with" : "without", nbuf ? "small" : "usual");
    for (g_nth = 1U; ; g_nth++) {
        int rc;

        g_bc_max = g_cg_max = nbuf;
        start(buffered);
        CHECK_EQ(stop(), UFSD_RC_OK, "the file is on the disk");
        CHECK(mount_vol(), "mounted with empty caches");
        if (!buffered)
            CHECK(ufsd_bc_detach(&g_stc, &g_disk) == UFSD_RC_OK && !g_disk.bc,
                  "the mount runs without a block buffer");
        g_rfail = fail_read_nth;
        g_seen  = 0U;
        g_hits  = 0U;
        requests();
        g_rfail = NULL;
        if (g_hits == 0U) break;        /* there is no n-th read */
        rc = stop();
        runs++;
        if (disk_clean() != 0U) {
            /* stop() gave the mount back; the check needs its geometry */
            marked++;
            if (ufsd_fs_mount(&g_disk) == UFSD_RC_OK) {
                if (check_image(how) != 0U) broken++;
                ufsd_f2_umount(&g_disk);
            }
        }
        if (rc != UFSD_FS_NOTCLEAN) other++;
    }
    CHECK_EQ(stop(), UFSD_RC_OK, "no read failed: the close is ok");
    CHECK_EQ(disk_clean(), 1U, "no read failed: the disk says clean");
    g_bc_max = g_cg_max = 0U;

    printf("  %s: %u runs, one failed read each, %u left clean (%u of them "
           "inconsistent)\n", how, runs, marked, broken);
    CHECK(runs > 3U, "the requests read");
    snprintf(msg, sizeof msg, "%s: no run leaves the disk clean", how);
    CHECK_EQ(marked, 0U, msg);
    snprintf(msg, sizeof msg, "%s: every close says so", how);
    CHECK_EQ(other, 0U, msg);
}

/* The two places a read goes through: a record of the block buffer, with and
** without one, and a group of the group cache. */
static void
test_read_record(int buffered)
{
    static unsigned char blk[BSZ];

    start(buffered);
    g_fail_rrec = NREC - 1U;
    CHECK_EQ(ufsd_bc_read(&g_disk, NREC - 1U, blk), UFSD_RC_IO,
             "the read of a record fails");
    kept_not_clean(buffered ? "a buffered read failed earlier"
                            : "an unbuffered read failed earlier");
}

static void
test_read_group(void)
{
    int err = 0;

    start(1);
    CHECK(g_disk.f2->ncg > 1U, "the volume has two groups");
    g_fail_rrec = group_rec(1U);
    CHECK(ufsd_cg_get(&g_disk, 1U, &err) == NULL, "the read of a group fails");
    CHECK_EQ(err, UFSD_RC_IO, "it says so");
    kept_not_clean("the read of a group failed earlier");
}

/* The read fails only because the record that has to give up its slot, one of
** another disk, cannot be written.  The request breaks off all the same. */
static void
test_read_evict(void)
{
    static unsigned char blk[BSZ];
    UFSD_DISK            other;

    g_bc_max = 1U;
    start(1);
    CHECK_EQ(ufsd_fs_sync(&g_disk), UFSD_RC_OK, "nothing waits");
    memset(&other, 0, sizeof other);
    other.blksize = BSZ;
    other.flags   = UFSD_DISK_OPEN;
    CHECK_EQ(ufsd_bc_attach(&g_stc, &other), UFSD_RC_OK, "a second disk");
    CHECK_EQ(ufsd_bc_update(&other, NREC - 1U, 0U, "x", 1U, 0), UFSD_RC_OK,
             "its record takes the slot");
    fail(fail_rec, NREC - 1U, 1U);
    CHECK_EQ(ufsd_bc_read(&g_disk, NREC - 2U, blk), UFSD_RC_IO,
             "the read finds no slot");
    CHECK_EQ(g_hits, 1U, "because the other record cannot be written");
    g_wfail = NULL;
    (void)ufsd_bc_detach(&g_stc, &other);
    kept_not_clean("a read failed for a record of another disk");
    g_bc_max = 0U;
}

/* A mount for reading only was never written: a read that fails on it says
** nothing about the disk, and UNMOUNT does not report it (UFSD182W). */
static void
test_read_only(void)
{
    static unsigned char blk[BSZ];
    unsigned             writes;

    format(NREC);
    unmount_vol();
    CHECK_EQ(disk_clean(), 1U, "a clean disk");

    memset(&g_disk, 0, sizeof g_disk);
    g_disk.blksize = BSZ;
    g_disk.flags   = UFSD_DISK_OPEN | UFSD_DISK_RDONLY;
    g_disk.format  = (unsigned char)UFSD_FMT_2;
    CHECK_EQ(ufsd_fs_mount(&g_disk), UFSD_RC_OK, "mounted for reading");
    writes = g_writes;
    g_fail_rrec = NREC - 1U;
    CHECK_EQ(ufsd_bc_read(&g_disk, NREC - 1U, blk), UFSD_RC_IO,
             "the read of a record fails");
    g_fail_rrec = 0U;
    CHECK_EQ(ufsd_fs_close(&g_disk), UFSD_RC_OK,
             "read-only: the close has nothing to say");
    CHECK_EQ(g_writes - writes, 0U, "read-only: nothing is written");
    CHECK_EQ(disk_clean(), 1U, "read-only: the disk still says clean");
    ufsd_f2_umount(&g_disk);
}

/* ---- a work buffer that cannot be allocated ---------------------------- */

/* format 2 takes its buffers through these (clalloc.c): the n-th allocation
** from here on gets none, 0 is never. */
static unsigned g_anth;
static unsigned g_aseen;
static unsigned g_ahits;

static void
no_storage_at(unsigned n)
{
    g_anth  = n;
    g_aseen = 0U;
    g_ahits = 0U;
}

static int
no_storage(void)
{
    if (++g_aseen != g_anth) return 0;
    g_ahits++;
    return 1;
}

void *cl_malloc(size_t n);
void *cl_calloc(size_t n, size_t size);

void *
cl_malloc(size_t n)
{
    return no_storage() ? NULL : malloc(n);
}

void *
cl_calloc(size_t n, size_t size)
{
    return no_storage() ? NULL : calloc(n, size);
}

/* A symbolic link too long for its inode (60 bytes and more), and requests
** that write through it, so that its target is read inside them. */
static void
link_requests(void)
{
    static const char dir[] =
        "/a-directory-with-a-name-long-enough-that-the-link-to-it-needs-a-block";
    char  target[120];
    UFS  *ufs = ufsnew();

    CHECK(ufs != NULL, "session");
    if (!ufs) return;
    (void)ufs_mkdir(ufs, dir);
    (void)ufs_symlink(ufs, dir, "/s");
    (void)put_file(ufs, "/s/f", 3000U, 4);
    (void)ufs_readlink(ufs, "/s", target, sizeof target);
    (void)ufs_remove(ufs, "/s/f");
    (void)ufs_remove(ufs, "/s");
    ufsfree(&ufs);
}

/* A file cut inside its indirect block: the only write here that reads one
** into a buffer of its own. */
static void
cut_requests(void)
{
    static unsigned char data[60000];
    UFS     *ufs = ufsnew();
    UFSFILE *fp;

    CHECK(ufs != NULL, "session");
    if (!ufs) return;
    fp = ufs_fopen(ufs, "/c", "w");
    if (fp) {
        (void)ufs_fwrite(data, 1, sizeof data, fp);
        (void)ufs_ftruncate(fp, 50000U);
        ufs_fclose(&fp);
    }
    ufsfree(&ufs);
}

/* One allocation of the requests fails per run.  As test_each_read(). */
static void
test_each_alloc(void (*reqs)(void), const char *what, unsigned nbuf)
{
    unsigned runs = 0U;
    unsigned marked = 0U;
    unsigned broken = 0U;
    unsigned other = 0U;
    unsigned n;
    char     how[60];
    char     msg[120];

    snprintf(how, sizeof how, "%s, %s caches", what, nbuf ? "small" : "usual");
    for (n = 1U; ; n++) {
        unsigned hits;
        int      rc;

        g_bc_max = g_cg_max = nbuf;
        start(1);
        CHECK_EQ(stop(), UFSD_RC_OK, "the file is on the disk");
        CHECK(mount_vol(), "mounted with empty caches");
        no_storage_at(n);
        reqs();
        hits = g_ahits;
        no_storage_at(0U);
        if (hits == 0U) break;          /* there is no n-th allocation */
        rc = stop();
        runs++;
        if (disk_clean() != 0U) {
            marked++;
            if (ufsd_fs_mount(&g_disk) == UFSD_RC_OK) {
                if (check_image(how) != 0U) broken++;
                ufsd_f2_umount(&g_disk);
            }
        }
        if (rc != UFSD_FS_NOTCLEAN) other++;
    }
    CHECK_EQ(stop(), UFSD_RC_OK, "no allocation failed: the close is ok");
    CHECK_EQ(disk_clean(), 1U, "no allocation failed: the disk says clean");
    g_bc_max = g_cg_max = 0U;

    printf("  %s: %u runs, one failed allocation each, %u left clean (%u of "
           "them inconsistent)\n", how, runs, marked, broken);
    CHECK(runs > 3U, "the requests allocate");
    snprintf(msg, sizeof msg, "%s: no run leaves the disk clean", how);
    CHECK_EQ(marked, 0U, msg);
    snprintf(msg, sizeof msg, "%s: every close says so", how);
    CHECK_EQ(other, 0U, msg);
}

/* The buffer of a link that takes a whole new block.  No request carries a
** target that long, so the storage layer is called directly. */
static void
test_alloc_long_link(void)
{
    static char target[3501];
    UFSD_DINODE dino;

    memset(target, 'x', sizeof target - 1U);
    memset(&dino, 0, sizeof dino);
    dino.mode = UFSD_IFLNK | 0777U;
    start(1);
    no_storage_at(1U);
    CHECK_EQ(ufsd_fs_link_make(&g_disk, target,
                               (unsigned)(sizeof target - 1U), &dino),
             UFSD_RC_IO, "no storage for the block of a long link");
    CHECK_EQ(g_ahits, 1U, "because the allocation failed");
    no_storage_at(0U);
    kept_not_clean("the buffer of a long link");
}

/* As test_read_only(): a mount that is never written has nothing to report. */
static void
test_alloc_read_only(void)
{
    UFSD_DINODE dino;
    unsigned    writes;

    format(NREC);
    unmount_vol();

    memset(&g_disk, 0, sizeof g_disk);
    g_disk.blksize = BSZ;
    g_disk.flags   = UFSD_DISK_OPEN | UFSD_DISK_RDONLY;
    g_disk.format  = (unsigned char)UFSD_FMT_2;
    CHECK_EQ(ufsd_fs_mount(&g_disk), UFSD_RC_OK, "mounted for reading");
    writes = g_writes;
    no_storage_at(1U);
    CHECK_EQ(ufsd_fs_ino_read(&g_disk, UFSD_ROOT_INO, &dino), UFSD_RC_IO,
             "no storage to read an inode");
    no_storage_at(0U);
    CHECK_EQ(ufsd_fs_close(&g_disk), UFSD_RC_OK,
             "read-only: the close has nothing to say");
    CHECK_EQ(g_writes - writes, 0U, "read-only: nothing is written");
    CHECK_EQ(disk_clean(), 1U, "read-only: the disk still says clean");
    ufsd_f2_umount(&g_disk);
}

/* ---- the write of "not clean" at the mount ----------------------------- */

static unsigned g_hit_writes;           /* g_writes when fail_unmark() hit   */

/* The superblock that takes the mark off. */
static int
fail_unmark(unsigned sector, const void *buf)
{
    if (sector != SB_REC || ((const unsigned char *)buf)[SB_CLEAN] != 0U
        || g_times == 0U)
        return 0;
    g_times--;
    g_hits++;
    g_hit_writes = g_writes;
    return 1;
}

static int
tear_unmark(unsigned sector, const void *buf)
{
    if (!fail_unmark(sector, buf)) return 0;
    memcpy(g_img + (size_t)sector * BSZ, buf, BSZ);
    return 1;
}

static void
test_attach(int torn)
{
    unsigned char *before;

    format(NREC);
    unmount_vol();
    CHECK_EQ(disk_clean(), 1U, "a clean disk");
    before = (unsigned char *)malloc((size_t)NREC * BSZ);
    CHECK(before != NULL, "copy of the image");
    if (!before) return;
    memcpy(before, g_img, (size_t)NREC * BSZ);

    fail(torn ? tear_unmark : fail_unmark, SB_REC, 1U);
    CHECK(!mount_vol(), "the mount for writing fails");
    CHECK_EQ(g_attach_rc, UFSD_RC_IO, "it says that a write failed");
    CHECK_EQ(g_hits, 1U, "the mark was tried once");
    CHECK_EQ(g_writes - g_hit_writes, 0U, "nothing is written after it");
    CHECK(g_disk.bc == NULL && g_disk.cg == NULL && g_stc.bcache == NULL
          && g_stc.cgcache == NULL, "the caches are given back");
    if (torn)
        CHECK_EQ(disk_clean(), 0U, "the torn superblock stays as it is");
    else
        CHECK(memcmp(before, g_img, (size_t)NREC * BSZ) == 0,
              "the disk is as it was, and says clean");
    ufsd_f2_umount(&g_disk);
    g_wfail = NULL;

    if (!torn) {
        CHECK(mount_vol(), "the next mount works");
        CHECK_EQ(disk_clean(), 0U, "it takes the mark off");
        CHECK_EQ(stop(), UFSD_RC_OK, "and the close is ok");
        CHECK_EQ(disk_clean(), 1U, "the disk says clean again");
    }
    free(before);
}

/* ---- the cases at the close -------------------------------------------- */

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

    /* The next write that still carries the mark fails too: taking it back
    ** must not depend on another part of the superblock being written
    ** first.  With the block buffer no such write is left. */
    start(buffered);
    fail(tear_mark, SB_REC, 2U);
    not_clean("the clean mark reaches the disk, two writes of it fail");
    CHECK_EQ(g_hits, 1U, "nothing writes the mark again");
}

int
main(void)
{
    for (int buffered = 1; buffered >= 0; buffered--) {
        test_good(buffered);
        test_group(buffered, ~0U);
        test_group(buffered, 1U);
        test_summary(buffered);
        test_mark(buffered);
        test_early_whole(buffered);
        test_early_flush(buffered);
        test_each_write(buffered);
        test_read_record(buffered);
        test_each_read(buffered, 0U);
        test_each_read(buffered, 1U);
    }
    test_read_group();
    test_read_evict();
    test_read_only();
    test_each_alloc(requests, "files", 0U);
    test_each_alloc(requests, "files", 1U);
    test_each_alloc(link_requests, "symbolic link", 0U);
    test_each_alloc(link_requests, "symbolic link", 1U);
    test_each_alloc(cut_requests, "truncate", 0U);
    test_each_alloc(cut_requests, "truncate", 1U);
    test_alloc_long_link();
    test_alloc_read_only();
    test_attach(0);
    test_attach(1);
    test_early_part();
    test_was_not_clean();
    test_group_lost();
    test_buffered_record(~0U);
    test_buffered_record(1U);

    free(g_img);
    return mbt_test_summary("TSTUFSCL");
}
