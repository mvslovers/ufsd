/* TSTUFSIB - a block appended through an indirect block must not be named on
** the disk before it is marked allocated (#490)
**
** A file larger than 48 KB grows by a block: the pointer goes into an
** indirect block, the allocation into a cylinder group.  Each run of this
** test fails one thing inside one request that appends such a block, the n-th
** read, the n-th write, the n-th allocation of storage or the allocation of
** the n-th block (the volume has room for n-1), for every n the request has.
** A write also fails after it reached the disk ("torn"), and like that with
** every later write of the same record failing as well ("stuck").
** The requests: single and double indirect, with the indirect blocks there
** and newly made, one write over two new blocks, and FTRUNCATE to a larger
** size.
**
** Before the request every free block of the volume is filled with pointers
** to the block of another file, so that an indirect block entered before it
** was written shows.
**
** What is checked is the image, not the mount:
**  - before every write of the request, and of the reads that follow it when
**    the server goes on: no block an inode or an indirect block names is free
**    or named twice (the server may end at any of these points);
**  - after a second file has taken every free block: the same, the second
**    file and the neighbor read back, and the first one still holds what it
**    held before the request.
** Blocks that nobody names and that are not free are allowed (fsck_ffs gets
** them back).
**
** Each run is made twice: the server goes on after the failed request, or it
** ends there (what was only in storage is lost) and the disk is mounted
** again.  The block writes of each request without a failure are counted and
** must not exceed the figure given with it.
**
** Runs on the host only, over the RAM volume of ufsvol.h.
*/

#include "ufsvol.h"

#define NREC      256U
#define NIND      (BSZ / 4U)            /* pointers in an indirect block     */
#define DBL       (12U + NIND)          /* first block of the double tree    */
#define BIGLEN    (10U * BSZ)           /* /w/big: reading it evicts all     */

enum { ID_A = 1, ID_B, ID_V, ID_BIG, ID_APPEND, ID_Z };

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

enum { OP_WRITE, OP_TRUNC };

typedef struct scen {
    const char *name;
    int         op;
    unsigned    dense;          /* blocks of /w/a written from the start    */
    unsigned    far_lbn;        /* one more block far behind them, 0: none  */
    unsigned    pos;            /* where the write starts                   */
    unsigned    len;            /* bytes to write, or the new length        */
    unsigned    max_writes;     /* block writes allowed                     */
} SCEN;

static const SCEN g_scen[] = {
    { "single indirect, the block is there",
      OP_WRITE, 13U, 0U,        13U * BSZ,           BSZ,  6U },
    { "single indirect, the block is new",
      OP_WRITE, 12U, 0U,        12U * BSZ,           BSZ,  6U },
    { "double indirect, both levels there",
      OP_WRITE,  1U, DBL,       (DBL + 1U) * BSZ,    BSZ,  6U },
    { "double indirect, the lower level is new",
      OP_WRITE,  1U, DBL,       (DBL + NIND) * BSZ,  BSZ,  7U },
    { "double indirect, the whole tree is new",
      OP_WRITE,  1U, 0U,        DBL * BSZ,           BSZ,  7U },
    { "two new blocks in one write, single indirect there",
      OP_WRITE, 13U, 0U,        13U * BSZ + 2000U,   BSZ,  9U },
    { "two new blocks in one write, single indirect new",
      OP_WRITE, 12U, 0U,        12U * BSZ + 2000U,   BSZ,  9U },
    { "two new blocks in one write, into the double tree",
      OP_WRITE,  1U, DBL - 2U,  (DBL - 1U) * BSZ + 2000U, BSZ, 10U },
    { "two new blocks in one write, double indirect there",
      OP_WRITE,  1U, DBL,       (DBL + 1U) * BSZ + 2000U, BSZ,  9U },
    { "FTRUNCATE larger, single indirect there",
      OP_TRUNC, 13U, 0U,        0U,                  15U * BSZ,  6U },
    { "FTRUNCATE larger, the lower double level is new",
      OP_TRUNC,  1U, DBL,       0U, (DBL + NIND + 1U) * BSZ,  7U },
};

#define NSCEN (sizeof g_scen / sizeof g_scen[0])

/* The last byte plus one the request gives the file. */
static unsigned
size_after(const SCEN *s)
{
    return s->op == OP_TRUNC ? s->len : s->pos + s->len;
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

/* The first `blocks` blocks of a new file.  Returns the open file. */
static int
make_dense(const char *path, unsigned blocks, int id)
{
    int fd = srv_open(path);

    if (fd < 0) return -1;
    for (unsigned i = 0; i < blocks; i++)
        if (!write_at(fd, i * BSZ, BSZ, id)) return -1;
    return fd;
}

static void
make_volume(void)
{
    UFS *ufs = start_work(NREC);
    int  v;
    int  big;

    CHECK(ufs != NULL, "the directory is made");
    v   = make_dense("/w/v", 1U, ID_V);
    big = make_dense("/w/big", BIGLEN / BSZ, ID_BIG);
    CHECK(v >= 0 && big >= 0, "the neighbor files are made");
    srv_close(v);
    srv_close(big);
    ufsfree(&ufs);
    unmount_vol();
    g_snap = (unsigned char *)malloc((size_t)NREC * BSZ);
    memcpy(g_snap, g_img, (size_t)NREC * BSZ);
}

/* The server ends: what was not written is lost. */
static void
server_ends(void)
{
    ufsd_cg_discard(&g_disk);
    ufsd_bc_discard(&g_disk);
    (void)ufsd_bc_detach(&g_stc, &g_disk);
    (void)ufsd_cg_detach(&g_stc, &g_disk);
    ufsd_f2_umount(&g_disk);
}

static void
server_stops(void)
{
    (void)ufsd_fs_close(&g_disk);
    (void)ufsd_bc_detach(&g_stc, &g_disk);
    (void)ufsd_cg_detach(&g_stc, &g_disk);
    ufsd_f2_umount(&g_disk);
}

/* ---- the image ----------------------------------------------------------- */

/* The bitmaps of the image: the number of free blocks; with `fill` not 0,
** every free block is filled with pointers to fragment `fill`. */
static unsigned
image_free_blocks(unsigned fill)
{
    SBI      s;
    unsigned n = 0;

    read_sb(&s);
    for (unsigned c = 0; c < s.ncg; c++) {
        unsigned rec = (cgstart_of(&s, c) + s.cblkno) / s.frag;
        const unsigned char *cg = g_img + (size_t)rec * BSZ;
        const unsigned char *fm = cg + f2_get32(cg + CG_FREEOFF);

        for (unsigned k = 0; k + s.frag <= s.fpg
                             && s.fpg * c + k + s.frag <= s.size;
             k += s.frag) {
            unsigned freecnt = 0;

            for (unsigned i = 0; i < s.frag; i++)
                freecnt += (fm[(k + i) >> 3] >> ((k + i) & 7U)) & 1U;
            if (freecnt != s.frag) continue;
            n++;
            if (fill != 0U) {
                unsigned char *b = g_img
                                   + (size_t)((s.fpg * c + k) / s.frag) * BSZ;

                for (unsigned i = 0; i < NIND; i++)
                    f2_put32(b + 4U * i, fill);
            }
        }
    }
    return n;
}

static unsigned
ptr_of(unsigned frag, unsigned i)
{
    if (frag == 0U || frag / 4U >= NREC) return 0U;
    return f2_get32(rec_at(frag) + 4U * i);
}

/* The inode of the image: its size, and the fragment of block lbn. */
static const unsigned char *
image_inode(unsigned ino)
{
    unsigned rec;
    unsigned off;

    f2_ino_at(g_disk.f2, BSZ, ino, &rec, &off);
    return g_img + (size_t)rec * BSZ + off;
}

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

/* Bytes pos .. pos+len-1 of the file on the image are pattern `id`. */
static int
image_holds(unsigned ino, unsigned pos, unsigned len, int id)
{
    unsigned char want[CHUNK];

    while (len != 0U) {
        unsigned off  = pos % BSZ;
        unsigned n    = BSZ - off < len ? BSZ - off : len;
        unsigned frag = image_block(ino, pos / BSZ);

        if (frag == 0U || frag / 4U >= NREC) return 0;
        pattern(want, pos, n, id);
        if (memcmp(rec_at(frag) + off, want, n) != 0) return 0;
        pos += n;
        len -= n;
    }
    return 1;
}

/* /w/a after the run: what it held before the request is there, the size lies
** between the old and the new one, and without a failure it is all there. */
static int
file_is_bad(const SCEN *s, unsigned ino, int whole)
{
    unsigned size    = f2_get32(image_inode(ino) + DI_SIZE_LO);
    unsigned oldsize = (s->far_lbn != 0U ? s->far_lbn + 1U : s->dense) * BSZ;
    unsigned end     = size_after(s);

    if (end < oldsize) end = oldsize;
    if (size < oldsize || size > end || (whole && size != end)) return 1;
    if (!image_holds(ino, 0U, s->dense * BSZ, ID_A)) return 1;
    if (s->far_lbn != 0U
        && !image_holds(ino, s->far_lbn * BSZ, BSZ, ID_A))
        return 1;
    if (whole && s->op == OP_WRITE
        && !image_holds(ino, s->pos, s->len, ID_APPEND))
        return 1;
    return 0;
}

/* ---- one request --------------------------------------------------------- */

/* Everything before the request. */
static int
prepare(const SCEN *s, int *fd, unsigned *ino, unsigned *victim)
{
    UFS        *ufs = ufsnew();
    UFSDLIST    st;
    UFSD_DINODE d;
    int         ok;

    *fd = make_dense("/w/a", s->dense, ID_A);
    ok = *fd >= 0
         && (s->far_lbn == 0U
             || write_at(*fd, s->far_lbn * BSZ, BSZ, ID_A))
         && ufs_stat(ufs, "/w/a", &st) == UFSD_RC_OK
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

/* The request under test.  Returns 1 when it succeeded. */
static int
request(const SCEN *s, int fd)
{
    UFSCALL u;

    if (s->op == OP_WRITE) return write_at(fd, s->pos, s->len, ID_APPEND);
    memset(&u, 0, sizeof u);
    u.func = UFSREQ_FTRUNCATE;
    u.token = TOKEN;
    *(unsigned *)u.data       = (unsigned)fd;
    *(unsigned *)(u.data + 4) = s->len;
    u.data_len = 8U;
    serve(&u);
    return u.rc == UFSD_RC_OK;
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
    unsigned writes;        /* block writes of the request without a failure */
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

/* Ten blocks come through the block buffer, whatever it held is pushed out. */
static int
read_big(void)
{
    UFS     *ufs = ufsnew();
    UFSFILE *fp = ufs_fopen(ufs, "/w/big", "r");
    unsigned char buf[CHUNK];
    unsigned got = 0;
    unsigned n;

    while (fp && (n = ufs_fread(buf, 1, sizeof buf, fp)) != 0U) got += n;
    if (fp) ufs_fclose(&fp);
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
    done = request(s, fd);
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
    int      fd = -1;
    int      done;

    memcpy(g_img, g_snap, (size_t)NREC * BSZ);
    g_bc_max = m->bc_max;
    if (!mount_vol() || !prepare(s, &fd, &ino, &victim)
        || (g_kind == F_SPACE && !fill_up(g_nth - 1U))) {
        CHECK(0, "the file of the run is set up");
        return 0;
    }
    (void)image_free_blocks(victim);
    if (m->cold) {
        CHECK(ufsd_fs_sync(&g_disk) == UFSD_RC_OK, "sync");
        ufsd_cg_discard(&g_disk);
        ufsd_bc_discard(&g_disk);
    }

    done = armed_request(s, fd, ends, &writes);
    if (g_kind == F_SPACE) g_hit = !done;
    if (ends) {
        server_ends();
        if (!mount_vol()) {
            CHECK(0, "the volume is mounted again");
            return 0;
        }
    }
    if (!g_hit) {
        CHECK(done, "without a failure the request works");
        t->writes = writes;
    }

    ufs = ufsnew();
    len = take_all(ufs);
    ufsfree(&ufs);
    server_stops();

    g_chk_quiet = 1;
    (void)check_image("at the end");
    g_chk_quiet = 0;
    if (!done) t->failed++;
    if (image_free_blocks(0U) != 0U) t->not_taken++;
    if (g_bad_on_way != 0U) t->on_way++;
    if (g_chk_shared != 0U) t->at_end++;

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

    snprintf(msg, sizeof msg, "%s: writes, allocations and blocks were "
             "failed", how);
    CHECK(n[F_WRITE] > 0U && n[F_TORN] > 0U && n[F_STUCK] > 0U
          && n[F_ALLOC] > 0U && n[F_SPACE] > 0U
          && t.failed > 0U && (!m->cold || n[F_READ] > 0U), msg);
    snprintf(msg, sizeof msg, "%s: the disk never names a free block or a "
             "block of another file on the way", how);
    CHECK_EQ(t.on_way, 0U, msg);
    snprintf(msg, sizeof msg, "%s: nor at the end", how);
    CHECK_EQ(t.at_end, 0U, msg);
    snprintf(msg, sizeof msg, "%s: every free block is taken", how);
    CHECK_EQ(t.not_taken, 0U, msg);
    snprintf(msg, sizeof msg, "%s: the second file and the neighbor are "
             "intact", how);
    CHECK_EQ(t.second_bad, 0U, msg);
    snprintf(msg, sizeof msg, "%s: the first file keeps what it had", how);
    CHECK_EQ(t.first_bad, 0U, msg);
}

/* The block writes of a request without a failure. */
static void
count_writes(const SCEN *s)
{
    TALLY t;
    char  msg[200];

    memset(&t, 0, sizeof t);
    g_kind = F_WRITE;
    g_nth  = 0U;                        /* no write is the 0th */
    (void)one_run(s, &g_mode[0], 0, &t);
    printf("  block writes, %s: %u\n", s->name, t.writes);
    snprintf(msg, sizeof msg, "%s: at most %u block writes", s->name,
             s->max_writes);
    CHECK(t.writes != 0U && t.writes <= s->max_writes, msg);
}

int
main(void)
{
    make_volume();
    for (unsigned i = 0; i < NSCEN; i++)
        count_writes(&g_scen[i]);
    for (unsigned i = 0; i < NSCEN; i++)
        for (unsigned m = 0; m < sizeof g_mode / sizeof g_mode[0]; m++) {
            runs_of(&g_scen[i], &g_mode[m], 0);
            runs_of(&g_scen[i], &g_mode[m], 1);
        }
    free(g_snap);
    free(g_img);
    return mbt_test_summary("TSTUFSIB");
}
