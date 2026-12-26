/* TSTUFSWA - no inode goes to disk ahead of its cylinder group (#491)
**
** A request allocates blocks in a cylinder group and puts the inode that
** names them into the block buffer.  When the group cannot be written, that
** inode must not reach the disk: not when a later request needs its buffer,
** and not when the server stops or the disk is unmounted.
**
** Each run lets every write of every cylinder group fail, makes one request
** that allocates, and then ends in one of these ways:
**
**   reads, stop     other requests read and write, then UNMOUNT or stop
**                   (ufsd_fs_close and the two detaches, as ufsd#ini.c)
**   stop            UNMOUNT or stop right after the request
**   reads, abend    the abend path with no request in flight
**   reads, healed   the groups can be written again, then more reads and stop
**   reads, lost     a group cache of one buffer: a second group is used, the
**                   unwritten one is dropped; then writes work again
**
** with 8 block buffers (the file of the request has its inode in another
** record than the files read afterwards) and with 1.
**
** What is checked is the image: before every write and at the end, no inode
** names a block that the group on the disk has as free.  Blocks that stay
** allocated and belong to no file are allowed (UFSFSCK REPAIR frees them).
**
** Runs on the host only, over the RAM volume of ufsvol.h.
*/

#include "ufsvol.h"

#define NREC        512U            /* 2 MB: two groups                   */
#define BIGLEN      (12U * BSZ)     /* /w/big: reading it takes 8 buffers */
#define NSPREAD     40U             /* files between /w/big and /w/a      */

enum { ID_A = 1, ID_BIG, ID_F };

static unsigned g_cgrec[16];
static unsigned g_ncg;
static int      g_failing;          /* group writes fail                  */
static unsigned g_refused;          /* how many did                       */
static unsigned g_bad_on_way;

void *cl_malloc(size_t n);
void *cl_calloc(size_t n, size_t size);

void *
cl_malloc(size_t n)
{
    return malloc(n);
}

void *
cl_calloc(size_t n, size_t size)
{
    return calloc(n, size);
}

/* ---- the image ----------------------------------------------------------- */

/* Direct pointers behind the end of a file whose fragment is free: those
** check_image() reports as past the end, but does not claim. */
static unsigned
past_end_free(void)
{
    SBI      s;
    unsigned n = 0;

    read_sb(&s);
    for (unsigned ino = 2; ino < s.ncg * s.ipg; ino++) {
        const unsigned char *di;
        unsigned             rec;
        unsigned             off;
        unsigned             size;

        f2_ino_at(g_disk.f2, BSZ, ino, &rec, &off);
        di = g_img + (size_t)rec * BSZ + off;
        if (f2_get16(di + DI_MODE) == 0U) continue;
        if ((f2_get16(di + DI_MODE) & 0170000U) == 0120000U) continue;
        size = f2_get32(di + DI_SIZE_LO);
        for (unsigned lbn = 0; lbn < 12U; lbn++) {
            unsigned             p = f2_get32(di + DI_DB + 4U * lbn);
            const unsigned char *cg;
            const unsigned char *fm;

            if (p == 0U || lbn * BSZ < size || p / s.fpg >= s.ncg) continue;
            cg = g_img + (size_t)((cgstart_of(&s, p / s.fpg) + s.cblkno)
                                  / s.frag) * BSZ;
            fm = cg + f2_get32(cg + CG_FREEOFF);
            n += (fm[(p % s.fpg) >> 3] >> ((p % s.fpg) & 7U)) & 1U;
        }
    }
    return n;
}

/* Blocks the disk has both named and free (or named twice). */
static unsigned
named_free(void)
{
    g_chk_quiet = 1;
    (void)check_image("on the way");
    g_chk_quiet = 0;
    return g_chk_shared + past_end_free();
}

/* Asked before the write: the image is what the disk holds if the server ends
** here. */
static int
on_write(unsigned sector, const void *buf)
{
    (void)buf;
    if (named_free() != 0U) g_bad_on_way++;
    for (unsigned c = 0; g_failing && c < g_ncg; c++)
        if (g_cgrec[c] == sector) { g_refused++; return 1; }
    return 0;
}

/* ---- the requests -------------------------------------------------------- */

typedef struct scen {
    const char *name;
    unsigned    have;           /* bytes of /w/a before the request        */
    unsigned    far_lbn;        /* one more block behind them, 0: none     */
    unsigned    pos;            /* where the request writes                */
    unsigned    len;
    int         other;          /* 0 write /w/a, 1 mkdir, 2 new file,
                                   3 FTRUNCATE larger                      */
} SCEN;

static const SCEN g_scen[] = {
    { "a direct block is appended", BSZ,       0U, BSZ,       BSZ,      0 },
    { "a hole is filled",           BSZ,       5U, 2U * BSZ,  BSZ,      0 },
    { "a fragment grows",           1000U,     0U, 1000U,     1000U,    0 },
    { "a block is appended through the indirect block",
                                    13U * BSZ, 0U, 13U * BSZ, BSZ,      0 },
    { "a directory is made",        BSZ,       0U, 0U,        0U,       1 },
    { "a new file is written",      BSZ,       0U, 0U,        BSZ,      2 },
    { "FTRUNCATE larger",           BSZ,       0U, 0U,        3U * BSZ, 3 },
};

#define NSCEN (sizeof g_scen / sizeof g_scen[0])

static int
write_at(int fd, unsigned pos, unsigned len)
{
    unsigned char buf[CHUNK];
    unsigned      w = 0;

    fill(buf, len, ID_A, (int)(pos / CHUNK));
    g_gfiles[g_sess.fd_table[fd].gfile_idx].position = pos;
    return srv_write(fd, buf, len, &w) == UFSD_RC_OK && w == len;
}

static int
request(const SCEN *s, UFS *ufs, int fd)
{
    UFSCALL u;

    switch (s->other) {
    case 1:
        return ufs_mkdir(ufs, "/w/d") == UFSD_RC_OK;
    case 2:
        fd = srv_open("/w/new");
        return fd >= 0 && write_at(fd, 0U, s->len);
    case 3:
        memset(&u, 0, sizeof u);
        u.func  = UFSREQ_FTRUNCATE;
        u.token = TOKEN;
        *(unsigned *)u.data       = (unsigned)fd;
        *(unsigned *)(u.data + 4) = s->len;
        u.data_len = 8U;
        serve(&u);
        return u.rc == UFSD_RC_OK;
    default:
        return write_at(fd, s->pos, s->len);
    }
}

/* /w/big, then the files between it and /w/a, and /w/a last: its inode is in
** a record of its own, and its short last block can grow where it is. */
static int
prepare(const SCEN *s, UFS *ufs, unsigned *ino)
{
    char     path[32];
    UFSDLIST a;
    UFSDLIST big;
    unsigned ra;
    unsigned rbig;
    unsigned off;
    int      fd;
    int      ok;

    ok = put_file(ufs, "/w/big", BIGLEN, ID_BIG) == BIGLEN;
    for (unsigned i = 0; ok && i < NSPREAD; i++) {
        snprintf(path, sizeof path, "/w/f%02u", i);
        (void)put_file(ufs, path, 0U, ID_F);
        ok = ufs_stat(ufs, path, &a) == UFSD_RC_OK;
    }
    fd = ok ? srv_open("/w/a") : -1;
    ok = fd >= 0;
    for (unsigned at = 0; ok && at < s->have; at += BSZ)
        ok = write_at(fd, at, s->have - at < BSZ ? s->have - at : BSZ);
    if (ok && s->far_lbn != 0U) ok = write_at(fd, s->far_lbn * BSZ, BSZ);
    if (!ok || ufs_stat(ufs, "/w/a", &a) != UFSD_RC_OK
        || ufs_stat(ufs, "/w/big", &big) != UFSD_RC_OK)
        return -1;
    *ino = a.inode_number;
    f2_ino_at(g_disk.f2, BSZ, a.inode_number, &ra, &off);
    f2_ino_at(g_disk.f2, BSZ, big.inode_number, &rbig, &off);
    CHECK(ra != rbig, "the two inodes are in different records");

    /* the request finds nothing in storage */
    if (ufsd_fs_sync(&g_disk) != UFSD_RC_OK) return -1;
    ufsd_cg_discard(&g_disk);
    ufsd_bc_discard(&g_disk);
    return fd;
}

/* What the server does next: reads that need every buffer, lookups, and a
** request of another file that writes.  Returns 1 when /w/big read back. */
static int
more_requests(UFS *ufs)
{
    char     path[32];
    UFSDLIST st;
    int      ok;

    ok = check_file_keep(ufs, "/w/big", BIGLEN, BIGLEN, ID_BIG) == 0U;
    for (unsigned i = 0; i < NSPREAD; i += 7U) {
        snprintf(path, sizeof path, "/w/f%02u", i);
        (void)ufs_stat(ufs, path, &st);
    }
    (void)put_file(ufs, "/w/f00", 100U, ID_F);
    return check_file_keep(ufs, "/w/big", BIGLEN, BIGLEN, ID_BIG) == 0U && ok;
}

/* ---- the ends ------------------------------------------------------------ */

enum { E_READS_STOP, E_STOP, E_READS_ABEND, E_HEALED, E_LOST, E_COUNT };

static const char *const g_end_name[E_COUNT]
    = { "reads, stop", "stop", "reads, abend", "reads, healed",
        "reads, lost" };

/* UNMOUNT and stop (ufsd#ini.c): close or abort, then the two detaches.
** Returns what the block buffer said. */
static int
stop_disk(int abend)
{
    int rc;

    if (abend)
        (void)ufsd_fs_abort(&g_disk, 0);
    else
        (void)ufsd_fs_close(&g_disk);
    rc = ufsd_bc_detach(&g_stc, &g_disk);
    (void)ufsd_cg_detach(&g_stc, &g_disk);
    ufsd_f2_umount(&g_disk);
    return rc;
}

/* Every group is asked for once: with a cache of one buffer the unwritten one
** has to give way. */
static void
use_other_groups(void)
{
    for (unsigned c = 0; c < g_ncg; c++) {
        int   err = 0;
        void *cg = ufsd_cg_get(&g_disk, c, &err);

        if (cg) (void)ufsd_cg_put(&g_disk, cg, 0);
    }
}

static unsigned
disk_size_of(unsigned ino)
{
    unsigned rec;
    unsigned off;

    f2_ino_at(g_disk.f2, BSZ, ino, &rec, &off);
    return f2_get32(g_img + (size_t)rec * BSZ + off + DI_SIZE_LO);
}

/* What the server does after the failed request, up to the stop.  *size is
** the size /w/a has in storage at that point. */
static void
go_on(int end, UFS *ufs, unsigned ino, unsigned *size, const char *how)
{
    char        msg[200];
    UFSD_DINODE d;

    if (end == E_LOST) {
        use_other_groups();
        g_failing = 0;
        snprintf(msg, sizeof msg, "%s: the group is lost", how);
        CHECK(ufsd_cg_flush(&g_disk) == UFSD_RC_IO, msg);
    }
    if (end != E_STOP) {
        snprintf(msg, sizeof msg, "%s: the server reads on", how);
        CHECK(more_requests(ufs), msg);
    }
    if (end == E_HEALED) {
        g_failing = 0;
        snprintf(msg, sizeof msg, "%s: and reads on once more", how);
        CHECK(more_requests(ufs), msg);
    }
    if (ufsd_fs_ino_read(&g_disk, ino, &d) == UFSD_RC_OK) *size = d.filesize;
}

static void
one_run(const SCEN *s, unsigned nbuf, int end)
{
    char     how[120];
    char     msg[200];
    UFS     *ufs;
    unsigned ino = 0;
    unsigned size = 0;
    int      fd;
    int      rc;

    snprintf(how, sizeof how, "%s, BLKBUF(%u), %s", s->name, nbuf,
             g_end_name[end]);
    g_bc_max = nbuf;
    g_cg_max = end == E_LOST ? 1U : 4U;
    ufs = start_work(NREC);
    fd  = ufs ? prepare(s, ufs, &ino) : -1;
    if (fd < 0) {
        CHECK(0, "the files of the run are set up");
        return;
    }
    g_ncg = g_disk.f2->ncg;
    for (unsigned c = 0; c < g_ncg; c++)
        g_cgrec[c] = (f2_cgstart(g_disk.f2, c) + g_disk.f2->cblkno)
                     >> g_disk.f2->fragshift;
    g_refused    = 0U;
    g_bad_on_way = 0U;
    g_failing    = 1;
    g_wfail      = on_write;

    (void)request(s, ufs, fd);
    snprintf(msg, sizeof msg, "%s: a group write failed", how);
    CHECK(g_refused != 0U, msg);

    go_on(end, ufs, ino, &size, how);
    ufsfree(&ufs);
    rc = stop_disk(end == E_READS_ABEND);
    g_wfail = NULL;

    /* mounted again only to have the geometry for the check */
    if (!mount_vol()) {
        CHECK(0, "the volume is mounted for the check");
        return;
    }
    snprintf(msg, sizeof msg, "%s: the disk never names a free block on the "
             "way", how);
    CHECK_EQ(g_bad_on_way, 0U, msg);
    snprintf(msg, sizeof msg, "%s: nor after the end", how);
    CHECK_EQ(named_free(), 0U, msg);
    if (end == E_HEALED) {
        snprintf(msg, sizeof msg, "%s: the stop writes what was held back",
                 how);
        CHECK(rc == UFSD_RC_OK && disk_size_of(ino) == size, msg);
    }
    server_stops();
}

int
main(void)
{
    static const unsigned nbuf[2] = { 8U, 1U };

    for (unsigned i = 0; i < NSCEN; i++)
        for (unsigned m = 0; m < 2U; m++)
            for (int end = 0; end < E_COUNT; end++)
                one_run(&g_scen[i], nbuf[m], end);
    free(g_img);
    return mbt_test_summary("TSTUFSWA");
}
