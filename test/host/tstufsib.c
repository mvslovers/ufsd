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
#include "ufsfail.h"

#define ID_APPEND ID_N           /* what a write request puts there */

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

/* ---- the image ----------------------------------------------------------- */

/* Record `rec` of the image, filled with pointers to fragment `frag`. */
static void
fill_with_pointers(unsigned rec, unsigned frag)
{
    for (unsigned i = 0; i < NIND; i++)
        f2_put32(g_img + (size_t)rec * BSZ + 4U * i, frag);
}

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
            if (fill != 0U)
                fill_with_pointers((s.fpg * c + k) / s.frag, fill);
        }
    }
    return n;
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

/* The request under test.  Returns 1 when it succeeded. */
static int
request(const SCEN *s, int fd)
{
    if (s->op == OP_WRITE) return write_at(fd, s->pos, s->len, ID_APPEND);
    return truncate_to(fd, s->len);
}

/* ---- the runs ------------------------------------------------------------ */

/* The request with the failure of the run armed.  Returns 1 when it
** succeeded, *writes the block writes it took. */
static int
armed_request(const SCEN *s, int fd, int ends, unsigned *writes)
{
    unsigned before = g_writes;
    int      done;

    arm();
    done = request(s, fd);
    g_armed = 0;
    *writes = g_writes - before;
    disarm(ends);
    return done;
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
    if (!after_request(ends, done)) return 0;
    if (!g_hit) t->writes = writes;

    len = take_and_check(t, done, &errors);
    if (image_free_blocks(0U) != 0U) t->not_taken++;

    ufs = look_at_files(t, len, victim);
    if (!ufs) return 0;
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
    report_runs(how, n, &t);
    snprintf(msg, sizeof msg, "%s: writes, allocations and blocks were "
             "failed", how);
    CHECK(n[F_WRITE] > 0U && n[F_TORN] > 0U && n[F_STUCK] > 0U
          && n[F_ALLOC] > 0U && n[F_SPACE] > 0U
          && t.failed > 0U && (!m->cold || n[F_READ] > 0U), msg);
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
