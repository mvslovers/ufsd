/* TSTUFSTR - FTRUNCATE must not free a block that the inode on the disk still
** names (#479)
**
** A file made shorter gives back fragments, data blocks and indirect blocks.
** The inode on the disk must have stopped naming them before the allocator
** gets them: else a second file can take them while the first one still has
** them.  Each run of this test fails one thing inside one FTRUNCATE, the n-th
** read, the n-th write, the n-th allocation of storage or (where the request
** takes blocks) the allocation of the n-th block, for every n the request has.
** A write also fails after it reached the disk ("torn"), and like that with
** every later write of the same record failing as well ("stuck").
** The requests: shorter with direct blocks, with a short last fragment, with
** single and double indirect blocks, cut at the root of a tree and in the
** middle of it, and longer for a file whose short last fragment has to move.
**
** What is checked is the image, not the mount:
**  - before every write of the request, and of the reads that follow it when
**    the server goes on: no block an inode or an indirect block names is free
**    or named twice (the server may end at any of these points);
**  - after a second file has taken every free block: the same, the second
**    file and the neighbor read back, and the first one still holds what it
**    held below the new length.  (Blocks that the counts of the disk leave out
**    are not given out, see image_free_blocks().)
** Blocks that nobody names and that are not free are allowed (fsck_ffs gets
** them back), but not on a disk marked clean.
**
** Each run is made twice: the server goes on after the failed request, or it
** ends there (what was only in storage is lost) and the disk is mounted
** again.  Without a failure the image has no inconsistency at all, the file
** grown again reads zeros behind the cut, and the block writes of the request
** do not exceed the figure given with it.
**
** Runs on the host only, over the RAM volume of ufsvol.h.
*/

#include "ufsvol.h"

#define NREC      256U
#define NIND      (BSZ / 4U)            /* pointers in an indirect block     */
#define DBL       (12U + NIND)          /* first block of the double tree    */
#define BIGLEN    (10U * BSZ)           /* /w/big: reading it evicts all     */
#define NFAR      4U

enum { ID_A = 1, ID_B, ID_V, ID_BIG, ID_N, ID_Z };

/* ---- the failure of one run -------------------------------------------- */

enum { F_READ, F_WRITE, F_TORN, F_STUCK, F_ALLOC, F_SPACE, F_KINDS };

static const char *const g_kind_name[F_KINDS]
    = { "read", "write", "torn write", "stuck write", "alloc", "block" };

static int      g_kind;                 /* what fails                        */
static unsigned g_nth;                  /* which one, 1-based                */
static unsigned g_seen;                 /* how many there were               */
static unsigned g_hit;                  /* the failure happened              */
static int      g_armed;                /* inside the request                */
static unsigned g_bad_on_way;           /* bad states of the disk on the way */
static unsigned g_stuck;                /* this record takes no more writes  */

static int
nth_is_it(int kind)
{
    if (!g_armed || kind != g_kind) return 0;
    g_seen++;
    if (g_seen != g_nth) return 0;
    g_hit = 1U;
    return 1;
}

static void
look_at_disk(void)
{
    g_chk_quiet = 1;
    (void)check_image("on the way");
    g_chk_quiet = 0;
    if (g_chk_shared != 0U) g_bad_on_way++;
}

static int
on_read(unsigned sector)
{
    (void)sector;
    return nth_is_it(F_READ);
}

/* Asked before the write: the image is what the disk holds if the server ends
** here. */
static int
on_write(unsigned sector, const void *buf)
{
    look_at_disk();
    if (nth_is_it(F_WRITE)) return 1;
    if (g_stuck != 0U && sector == g_stuck) return 1;
    if (nth_is_it(F_TORN) || nth_is_it(F_STUCK)) {
        memcpy(g_img + (size_t)sector * BSZ, buf, BSZ);
        if (g_kind == F_STUCK) g_stuck = sector;
        return 1;
    }
    return 0;
}

void *cl_malloc(size_t n);
void *cl_calloc(size_t n, size_t size);

void *
cl_malloc(size_t n)
{
    return nth_is_it(F_ALLOC) ? NULL : malloc(n);
}

void *
cl_calloc(size_t n, size_t size)
{
    return nth_is_it(F_ALLOC) ? NULL : calloc(n, size);
}

/* ---- the requests -------------------------------------------------------- */

typedef struct scen {
    const char *name;
    unsigned    dense;          /* blocks of /w/a written from the start    */
    unsigned    tail;           /* bytes in the last of them, 0: all        */
    unsigned    far[NFAR];      /* more blocks far behind them, 0 ends      */
    unsigned    newlen;         /* the length the request sets              */
    unsigned    max_writes;     /* block writes allowed                     */
} SCEN;

static const SCEN g_scen[] = {
    { "direct blocks, two stay",
      8U, 0U,    { 0U },                    2U * BSZ,             4U },
    { "direct blocks, to nothing",
      8U, 0U,    { 0U },                    0U,                   4U },
    { "short last fragment gets shorter",
      3U, 3000U, { 0U },                    2U * BSZ + 100U,      5U },
    { "whole blocks and the fragments of one",
      6U, 0U,    { 0U },                    2U * BSZ + 100U,      5U },
    { "single indirect, cut inside it",
      20U, 0U,   { 0U },                    15U * BSZ,            5U },
    { "single indirect, cut inside a block",
      20U, 0U,   { 0U },                    15U * BSZ + 100U,     6U },
    { "single indirect, the whole tree goes",
      20U, 0U,   { 0U },                    12U * BSZ,            4U },
    { "single indirect to a short direct block",
      20U, 0U,   { 0U },                    3U * BSZ + 100U,      5U },
    { "double indirect, cut inside the first lower block",
      1U, 0U,    { DBL, DBL + 1U, DBL + 2U, DBL + NIND },
                                            (DBL + 1U) * BSZ,     6U },
    { "double indirect, the second lower block goes",
      1U, 0U,    { DBL, DBL + NIND },       (DBL + NIND) * BSZ,   5U },
    { "double indirect, the whole tree goes",
      1U, 0U,    { DBL, DBL + NIND },       DBL * BSZ,            4U },
    { "double indirect, nothing left below the cut",
      1U, 0U,    { DBL + 5U },              (DBL + 2U) * BSZ,     4U },
    { "double indirect, the cut falls into a hole",
      1U, 0U,    { DBL, DBL + 2U * NIND }, (DBL + NIND + 3U) * BSZ,  5U },
    { "both trees, to two blocks",
      14U, 0U,   { DBL + 1U },              2U * BSZ,             4U },
    { "longer, the short last fragment moves",
      3U, 1000U, { 0U },                    6U * BSZ,             8U },
};

#define NSCEN (sizeof g_scen / sizeof g_scen[0])

static unsigned
old_size(const SCEN *s)
{
    unsigned i;
    unsigned far = 0U;

    for (i = 0U; i < NFAR && s->far[i] != 0U; i++) far = s->far[i];
    if (far != 0U) return (far + 1U) * BSZ;
    return (s->dense - 1U) * BSZ + (s->tail != 0U ? s->tail : BSZ);
}

static int
grows(const SCEN *s)
{
    return s->newlen > old_size(s);
}

/* ---- the volume ---------------------------------------------------------- */

static unsigned char *g_snap;           /* /w with the neighbors            */

static void
pattern(unsigned char *p, unsigned pos, unsigned len, int id)
{
    for (unsigned k = 0; k < len; k++) {
        unsigned at = pos + k;

        p[k] = (unsigned char)(at * 31U + (at >> 8) + (at >> 16)
                               + (unsigned)id * 97U);
    }
}

static void
set_pos(int fd, unsigned pos)
{
    g_gfiles[g_sess.fd_table[fd].gfile_idx].position = pos;
}

/* len bytes of pattern `id` at `pos`, in one request. */
static int
write_at(int fd, unsigned pos, unsigned len, int id)
{
    unsigned char buf[CHUNK];
    unsigned      w = 0;

    pattern(buf, pos, len, id);
    set_pos(fd, pos);
    return srv_write(fd, buf, len, &w) == UFSD_RC_OK && w == len;
}

/* The first `blocks` blocks of a new file, the last one with `tail` bytes
** (0: a whole block).  Returns the open file. */
static int
make_dense(const char *path, unsigned blocks, unsigned tail, int id)
{
    int fd = srv_open(path);

    if (fd < 0) return -1;
    for (unsigned i = 0; i < blocks; i++)
        if (!write_at(fd, i * BSZ,
                      (i + 1U == blocks && tail != 0U) ? tail : BSZ, id))
            return -1;
    return fd;
}

static void
make_volume(void)
{
    UFS *ufs = start_work(NREC);
    int  v;
    int  big;

    CHECK(ufs != NULL, "the directory is made");
    v   = make_dense("/w/v", 1U, 0U, ID_V);
    big = make_dense("/w/big", BIGLEN / BSZ, 0U, ID_BIG);
    CHECK(v >= 0 && big >= 0, "the neighbor files are made");
    srv_close(v);
    srv_close(big);
    ufsfree(&ufs);
    unmount_vol();
    g_snap = (unsigned char *)malloc((size_t)NREC * BSZ);
    memcpy(g_snap, g_img, (size_t)NREC * BSZ);
}

/* ---- the image ----------------------------------------------------------- */

/* The free whole blocks of the bitmaps of the image.  *hidden: how many of
** them the totals or the group summaries of the image do not count.  A server
** that ends between the writes of the groups, the summaries and the superblock
** leaves that, and the next one does not give those blocks out until UFSFSCK
** has put the counts right. */
static unsigned
image_free_blocks(unsigned *hidden)
{
    SBI      s;
    unsigned n = 0;
    unsigned lost = 0;

    read_sb(&s);
    for (unsigned c = 0; c < s.ncg; c++) {
        unsigned rec = (cgstart_of(&s, c) + s.cblkno) / s.frag;
        const unsigned char *cg = g_img + (size_t)rec * BSZ;
        const unsigned char *fm = cg + f2_get32(cg + CG_FREEOFF);
        unsigned at = s.csaddr * s.fsize + c * 16U;
        unsigned counted = f2_get32(g_img + at + 4U);
        unsigned here = 0;

        for (unsigned k = 0; k + s.frag <= s.fpg
                             && s.fpg * c + k + s.frag <= s.size;
             k += s.frag) {
            unsigned freecnt = 0;

            for (unsigned i = 0; i < s.frag; i++)
                freecnt += (fm[(k + i) >> 3] >> ((k + i) & 7U)) & 1U;
            if (freecnt == s.frag) here++;
        }
        n += here;
        if (here > counted) lost += here - counted;
    }
    if (n > s.nbfree && n - s.nbfree > lost) lost = n - s.nbfree;
    if (hidden) *hidden = lost;
    return n;
}

static unsigned
ptr_of(unsigned frag, unsigned i)
{
    if (frag == 0U || frag / 4U >= NREC) return 0U;
    return f2_get32(rec_at(frag) + 4U * i);
}

/* The inode of the image. */
static const unsigned char *
image_inode(unsigned ino)
{
    unsigned rec;
    unsigned off;

    f2_ino_at(g_disk.f2, BSZ, ino, &rec, &off);
    return g_img + (size_t)rec * BSZ + off;
}

/* The fragment of block lbn of the file on the image. */
static unsigned
image_block(unsigned ino, unsigned lbn)
{
    const unsigned char *di = image_inode(ino);
    unsigned             l;

    if (lbn < 12U) return f2_get32(di + DI_DB + 4U * lbn);
    l = lbn - 12U;
    if (l < NIND)
        return ptr_of(f2_get32(di + DI_DB + 4U * 12U), l);
    l -= NIND;
    return ptr_of(ptr_of(f2_get32(di + DI_DB + 4U * 13U), l / NIND),
                  l % NIND);
}

/* The bytes of block lbn of /w/a that were written, 0: a hole. */
static unsigned
written_in(const SCEN *s, unsigned lbn)
{
    if (lbn < s->dense)
        return (lbn + 1U == s->dense && s->tail != 0U) ? s->tail : BSZ;
    for (unsigned i = 0U; i < NFAR && s->far[i] != 0U; i++)
        if (s->far[i] == lbn) return BSZ;
    return 0U;
}

/* Every block of /w/a that was written holds its data below `len`. */
static int
image_keeps(const SCEN *s, unsigned ino, unsigned len)
{
    unsigned char want[BSZ];

    for (unsigned lbn = 0U; lbn * BSZ < len; lbn++) {
        unsigned n = written_in(s, lbn);
        unsigned frag;

        if (n == 0U) continue;
        if (n > len - lbn * BSZ) n = len - lbn * BSZ;
        frag = image_block(ino, lbn);
        if (frag == 0U || frag / 4U >= NREC) return 0;
        pattern(want, lbn * BSZ, n, ID_A);
        if (memcmp(rec_at(frag) + (frag % 4U) * 1024U, want, n) != 0) return 0;
    }
    return 1;
}

/* /w/a after the run: what it held below the new length is there.  A shorter
** request leaves the old size or the new one, a longer one something in
** between; without a failure it is the new one. */
static int
file_is_bad(const SCEN *s, unsigned ino, int whole)
{
    unsigned size = f2_get32(image_inode(ino) + DI_SIZE_LO);
    unsigned old  = old_size(s);
    unsigned keep = s->newlen < old ? s->newlen : old;

    if (whole && size != s->newlen) return 1;
    if (grows(s)) {
        if (size < old || size > s->newlen) return 1;
    } else if (size != old && size != s->newlen) {
        return 1;
    }
    return !image_keeps(s, ino, keep);
}

/* ---- one request --------------------------------------------------------- */

static int
truncate_to(int fd, unsigned len)
{
    UFSCALL u;

    memset(&u, 0, sizeof u);
    u.func = UFSREQ_FTRUNCATE;
    u.token = TOKEN;
    *(unsigned *)u.data       = (unsigned)fd;
    *(unsigned *)(u.data + 4) = len;
    u.data_len = 8U;
    serve(&u);
    return u.rc == UFSD_RC_OK;
}

/* Everything before the request. */
static int
prepare(const SCEN *s, int *fd, unsigned *ino, unsigned *victim)
{
    UFS        *ufs = ufsnew();
    UFSDLIST    st;
    UFSD_DINODE d;
    int         ok;

    *fd = make_dense("/w/a", s->dense, s->tail, ID_A);
    ok = *fd >= 0;
    for (unsigned i = 0U; ok && i < NFAR && s->far[i] != 0U; i++)
        ok = write_at(*fd, s->far[i] * BSZ, BSZ, ID_A);
    /* the fragments behind the short end are taken: growing has to move */
    if (ok && grows(s)) {
        int n = make_dense("/w/n", 1U, 500U, ID_N);

        ok = n >= 0;
        srv_close(n);
    }
    ok = ok && ufs_stat(ufs, "/w/a", &st) == UFSD_RC_OK
         && inode_of(ufs, "/w/v", &d) == 0;
    if (ok) {
        *ino    = st.inode_number;
        *victim = d.addr[0];
    }
    ufsfree(&ufs);
    return ok && ufsd_fs_sync(&g_disk) == UFSD_RC_OK;
}

/* Leaves `room` free blocks on the volume. */
static int
fill_up(unsigned room)
{
    int      fd = srv_open("/w/z");
    unsigned i  = 0;

    if (fd < 0) return 0;
    g_disk.f2->minfree = 0U;
    while (free_blocks() > room) {
        /* the 13th block of /w/z takes two: stop short of it when one is
        ** all there is to take */
        if (i == 12U && free_blocks() == room + 1U) break;
        if (!write_at(fd, i * BSZ, BSZ, ID_Z)) return 0;
        i++;
    }
    if (free_blocks() > room) {
        int fd2 = srv_open("/w/z2");

        if (fd2 < 0 || !write_at(fd2, 0U, BSZ, ID_Z)) return 0;
        srv_close(fd2);
    }
    srv_close(fd);
    return free_blocks() == room && ufsd_fs_sync(&g_disk) == UFSD_RC_OK;
}

/* Every free block goes to a second file.  Returns its length. */
static unsigned
take_all(UFS *ufs)
{
    g_disk.f2->minfree = 0U;
    return put_file(ufs, "/w/b", NREC * BSZ, ID_B);
}

/* ---- the runs ------------------------------------------------------------ */

typedef struct tally {
    unsigned failed;        /* runs whose request reported an error          */
    unsigned on_way;        /* runs with a bad disk during or after it       */
    unsigned at_end;        /* runs with a bad disk after the second file    */
    unsigned second_bad;    /* the second file or a neighbor is not intact   */
    unsigned first_bad;     /* /w/a lost what it held                        */
    unsigned not_taken;     /* free blocks that no file took                 */
    unsigned lost_clean;    /* blocks lost and the disk says clean           */
} TALLY;

typedef struct mode {
    const char *name;
    unsigned    bc_max;
    int         cold;       /* the request finds nothing in storage          */
} MODE;

static const MODE g_mode[] = {
    { "8 buffers",             8U, 0 },
    { "8 buffers, cold",       8U, 1 },
    { "1 buffer, cold",        1U, 1 },
};

#define NMODE (sizeof g_mode / sizeof g_mode[0])

/* Ten blocks come through the block buffer, whatever it held is pushed out. */
static int
read_big(void)
{
    UFS     *ufs = ufsnew();
    UFSFILE *fp = ufs_fopen(ufs, "/w/big", "r");
    unsigned char buf[CHUNK];
    unsigned got = 0;
    unsigned n;

    if (fp) {
        while ((n = ufs_fread(buf, 1, sizeof buf, fp)) != 0U) got += n;
        ufs_fclose(&fp);
    }
    ufsfree(&ufs);
    return got == BIGLEN;
}

/* The request with the failure of the run armed, and a look at the disk it
** leaves.  When the server goes on, it serves reads next: what they push out
** of the block buffer must not be a bad disk either.  Returns 1 when the
** request succeeded. */
static int
armed_request(const SCEN *s, int fd, int ends, unsigned *writes)
{
    unsigned before = g_writes;
    int      done;
    int      done2;

    g_seen       = 0U;
    g_hit        = 0U;
    g_bad_on_way = 0U;
    g_stuck      = 0U;
    g_rfail = on_read;
    g_wfail = on_write;
    g_armed = 1;
    done = truncate_to(fd, s->newlen);
    g_armed = 0;
    *writes = g_writes - before;
    look_at_disk();
    if (!ends) {
        /* with a record stuck in the buffer, a read can fail */
        done2 = read_big();
        CHECK(done2 || g_stuck != 0U, "the server reads on");
        look_at_disk();
    }
    g_rfail = NULL;
    g_wfail = NULL;
    return done;
}

/* The block of /w/v, on the image. */
static int
neighbor_is_bad(unsigned victim)
{
    unsigned char want[BSZ];

    pattern(want, 0U, BSZ, ID_V);
    return memcmp(rec_at(victim), want, BSZ) != 0;
}

/* The volume of a run: mounted, with /w/a. */
static int
set_up(const SCEN *s, const MODE *m, int *fd, unsigned *ino, unsigned *victim)
{
    memcpy(g_img, g_snap, (size_t)NREC * BSZ);
    g_bc_max = m->bc_max;
    return mount_vol() && prepare(s, fd, ino, victim);
}

static void
go_cold(const MODE *m)
{
    if (!m->cold) return;
    CHECK(ufsd_fs_sync(&g_disk) == UFSD_RC_OK, "sync");
    ufsd_cg_discard(&g_disk);
    ufsd_bc_discard(&g_disk);
}

/* One run.  Returns 0 when the request has no n-th read, write, allocation or
** block: then nothing failed. */
static int
one_run(const SCEN *s, const MODE *m, int ends, TALLY *t)
{
    UFS     *ufs;
    unsigned ino = 0;
    unsigned victim = 0;
    unsigned writes;
    unsigned len;
    unsigned errors;
    unsigned hidden;
    int      fd = -1;
    int      done;

    if (!set_up(s, m, &fd, &ino, &victim)
        || (g_kind == F_SPACE && !fill_up(g_nth - 1U))) {
        CHECK(0, "the file of the run is set up");
        return 0;
    }
    go_cold(m);

    done = armed_request(s, fd, ends, &writes);
    if (g_kind == F_SPACE) g_hit = !done;
    if (ends) {
        server_ends();
        if (!mount_vol()) {
            CHECK(0, "the volume is mounted again");
            return 0;
        }
    }
    if (!g_hit) CHECK(done, "without a failure the request works");

    (void)image_free_blocks(&hidden);
    ufs = ufsnew();
    len = take_all(ufs);
    ufsfree(&ufs);
    server_stops();

    g_chk_quiet = 1;
    errors = check_image("at the end");
    g_chk_quiet = 0;
    if (!done) t->failed++;
    if (image_free_blocks(NULL) > hidden) t->not_taken++;
    if (g_bad_on_way != 0U) t->on_way++;
    if (g_chk_shared != 0U) t->at_end++;
    if (errors != 0U && g_img[F2_SB_AT + SB_CLEAN] != 0U) t->lost_clean++;

    if (!mount_vol()) {
        CHECK(0, "the volume is mounted for the look at the files");
        return 0;
    }
    ufs = ufsnew();
    if ((len != 0U && check_file_keep(ufs, "/w/b", len, len, ID_B) != 0U)
        || neighbor_is_bad(victim))
        t->second_bad++;
    if (file_is_bad(s, ino, !g_hit)) t->first_bad++;
    ufsfree(&ufs);
    server_stops();
    return g_hit != 0U;
}

static void
runs_of(const SCEN *s, const MODE *m, int ends)
{
    TALLY    t;
    unsigned n[F_KINDS];
    char     how[160];
    char     msg[260];

    memset(&t, 0, sizeof t);
    for (g_kind = 0; g_kind < F_KINDS; g_kind++) {
        n[g_kind] = 0U;
        /* a shorter file takes no block */
        if (g_kind == F_SPACE && !grows(s)) continue;
        for (g_nth = 1U; g_nth < 100U; g_nth++)
            if (!one_run(s, m, ends, &t)) break;
        n[g_kind] = g_nth - 1U;
    }

    snprintf(how, sizeof how, "%s, %s, the server %s", s->name, m->name,
             ends ? "ends" : "goes on");
    printf("  %s:", how);
    for (unsigned i = 0; i < F_KINDS; i++)
        printf(" %u %ss", n[i], g_kind_name[i]);
    printf("; %u failed; bad disk %u on the way, %u at the end\n",
           t.failed, t.on_way, t.at_end);

    snprintf(msg, sizeof msg, "%s: writes were failed", how);
    CHECK(n[F_WRITE] > 0U && n[F_TORN] > 0U && n[F_STUCK] > 0U
          && t.failed > 0U && (!m->cold || n[F_READ] > 0U), msg);
    snprintf(msg, sizeof msg, "%s: the disk never names a free block or a "
             "block of another file on the way", how);
    CHECK_EQ(t.on_way, 0U, msg);
    snprintf(msg, sizeof msg, "%s: nor at the end", how);
    CHECK_EQ(t.at_end, 0U, msg);
    snprintf(msg, sizeof msg, "%s: every free block the counts name is taken",
             how);
    CHECK_EQ(t.not_taken, 0U, msg);
    snprintf(msg, sizeof msg, "%s: the second file and the neighbor are "
             "intact", how);
    CHECK_EQ(t.second_bad, 0U, msg);
    snprintf(msg, sizeof msg, "%s: the first file keeps what it had", how);
    CHECK_EQ(t.first_bad, 0U, msg);
    snprintf(msg, sizeof msg, "%s: no disk with lost blocks says clean", how);
    CHECK_EQ(t.lost_clean, 0U, msg);
}

/* /w/a, grown back to what it was: its data below the cut, zeros behind. */
static unsigned
reads_wrong(const SCEN *s, unsigned len)
{
    UFS          *ufs = ufsnew();
    UFSFILE      *fp = ufs_fopen(ufs, "/w/a", "r");
    unsigned char buf[CHUNK];
    unsigned char want[CHUNK];
    unsigned      keep = s->newlen < old_size(s) ? s->newlen : old_size(s);
    unsigned      off;
    unsigned      bad = 0U;

    if (!fp) {
        ufsfree(&ufs);
        return 1U;
    }
    for (off = 0U; off < len; off += CHUNK) {
        unsigned n = len - off < CHUNK ? len - off : CHUNK;
        unsigned w = written_in(s, off / BSZ);

        memset(want, 0, sizeof want);
        if (off < keep && w != 0U) {
            if (w > keep - off) w = keep - off;
            pattern(want, off, w, ID_A);
        }
        if (ufs_fread(buf, 1, n, fp) != n || memcmp(buf, want, n) != 0) bad++;
    }
    ufs_fclose(&fp);
    ufsfree(&ufs);
    return bad;
}

/* The request without a failure. */
static void
plain_run(const SCEN *s, const MODE *m)
{
    unsigned ino = 0;
    unsigned victim = 0;
    unsigned writes = 0;
    unsigned before;
    unsigned back = old_size(s) > s->newlen ? old_size(s) : s->newlen;
    int      fd = -1;
    char     msg[220];

    g_kind = F_WRITE;
    g_nth  = 0U;                        /* no write is the 0th */
    if (!set_up(s, m, &fd, &ino, &victim)) {
        CHECK(0, "the file of the run is set up");
        return;
    }
    go_cold(m);
    before = image_block(ino, s->dense - 1U);

    snprintf(msg, sizeof msg, "%s, %s: the request works", s->name, m->name);
    CHECK(armed_request(s, fd, 0, &writes), msg);
    printf("  block writes, %s, %s: %u\n", s->name, m->name, writes);
    snprintf(msg, sizeof msg, "%s, %s: at most %u block writes", s->name,
             m->name, s->max_writes);
    CHECK(writes != 0U && writes <= s->max_writes, msg);

    g_chk_quiet = 0;
    snprintf(msg, sizeof msg, "%s, %s: every block is accounted for", s->name,
             m->name);
    CHECK_EQ(check_image(s->name), 0U, msg);
    snprintf(msg, sizeof msg, "%s, %s: the file has its new size and data",
             s->name, m->name);
    CHECK(!file_is_bad(s, ino, 1), msg);
    if (grows(s)) {
        snprintf(msg, sizeof msg, "%s, %s: the short end has moved", s->name,
                 m->name);
        CHECK(image_block(ino, s->dense - 1U) != before, msg);
    } else {
        snprintf(msg, sizeof msg, "%s, %s: the file grows back", s->name,
                 m->name);
        CHECK(truncate_to(fd, back), msg);
    }
    snprintf(msg, sizeof msg, "%s, %s: it reads its data and zeros", s->name,
             m->name);
    CHECK_EQ(reads_wrong(s, back), 0U, msg);
    snprintf(msg, sizeof msg, "%s, %s: nor after growing back", s->name,
             m->name);
    CHECK_EQ(audit_errors(s->name), 0U, msg);
    server_stops();
}

int
main(void)
{
    make_volume();
    for (unsigned i = 0; i < NSCEN; i++)
        for (unsigned m = 0; m < NMODE; m++)
            plain_run(&g_scen[i], &g_mode[m]);
    for (unsigned i = 0; i < NSCEN; i++)
        for (unsigned m = 0; m < NMODE; m++) {
            runs_of(&g_scen[i], &g_mode[m], 0);
            runs_of(&g_scen[i], &g_mode[m], 1);
        }
    free(g_snap);
    free(g_img);
    return mbt_test_summary("TSTUFSTR");
}
