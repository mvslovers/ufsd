/* TSTUFSOD - room a request adds to a file is on the disk before anything names
** it (#539)
**
** A request that extends a file, fills a hole or makes a directory or a long
** symbolic link takes new blocks or fragments.  Their data must be on the disk
** before an inode or an indirect block names them: otherwise a failed data
** write, or a server that ends in between, leaves a file that reads what the
** last owner of the block left there.
**
** Before each request every free fragment of the volume is filled with a mark.
** Each request is run once as it is, then once for every block write it makes,
** with that write failing: once, or for as long as the request runs.  The
** server goes on afterwards, or it ends there.
**
** What is checked:
**  - before every block write, and at the end: no block a file on the disk
**    holds contains the mark, and no fragment a file names is free or named
**    twice;
**  - what the file then reads never contains the mark, neither as it is, nor
**    after FTRUNCATE into the block and beyond it, a write behind the end and
**    another write into the block;
**  - the file can be written again, opened for writing and removed, and its
**    inode is free afterwards.
**
** Runs on the host only, over the RAM volume of ufsvol.h.
*/

#include "ufsvol.h"

#define NREC      256U
#define NIND      (BSZ / 4U)
#define DBL       (12U + NIND)          /* first block of the double tree    */
#define MARK      0xD7                  /* what a free fragment holds        */
#define NEWLEN    100U                  /* a long symbolic link target       */

enum { OP_WRITE, OP_TRUNC, OP_MKDIR, OP_NAME, OP_LINK };

/* Another file of one fragment: made before /w/a, it takes the loose fragment
** so that the run of /w/a starts a block and can grow in place; made after
** it, the run cannot. */
enum { NB_NONE, NB_BEFORE, NB_AFTER };

typedef struct scen {
    const char *name;
    int         op;
    unsigned    dense;          /* whole blocks of /w/a written first       */
    unsigned    tail;           /* bytes of a short block behind them       */
    unsigned    sized;          /* then FTRUNCATE to this, 0: not           */
    int         neighbor;       /* NB_...                                    */
    unsigned    pos;            /* where the write starts                   */
    unsigned    len;            /* bytes to write, or the new length        */
} SCEN;

static const SCEN g_scen[] = {
    { "append, a whole direct block",
      OP_WRITE,  2U,   0U, 0U,         0, 2U * BSZ,           BSZ },
    { "write into a hole, a direct block",
      OP_WRITE,  1U,   0U, 4U * BSZ,   0, BSZ,                BSZ },
    { "append, a short block",
      OP_WRITE,  2U,   0U, 0U,         0, 2U * BSZ,           100U },
    { "the last run grows in place",
      OP_WRITE,  0U, 100U, 0U,         NB_BEFORE, 100U,       3000U },
    { "the last run grows and moves",
      OP_WRITE,  0U, 100U, 0U,         NB_AFTER, 100U,        3000U },
    { "the last run grows before a new block",
      OP_WRITE,  0U, 100U, 0U,         NB_AFTER, BSZ,         BSZ },
    { "block 12, the indirect block is new",
      OP_WRITE, 12U,   0U, 0U,         0, 12U * BSZ,          BSZ },
    { "block 13, the indirect block is there",
      OP_WRITE, 13U,   0U, 0U,         0, 13U * BSZ,          BSZ },
    { "write into a hole behind block 12",
      OP_WRITE, 13U,   0U, 16U * BSZ,  0, 14U * BSZ,          BSZ },
    { "block 13, a few bytes",
      OP_WRITE, 13U,   0U, 0U,         0, 13U * BSZ,          100U },
    { "double indirect, the whole tree is new",
      OP_WRITE,  1U,   0U, 0U,         0, DBL * BSZ,          BSZ },
    { "two new blocks in one write",
      OP_WRITE, 13U,   0U, 0U,         0, 13U * BSZ + 2000U,  BSZ },
    { "FTRUNCATE larger, a short block",
      OP_TRUNC,  1U,   0U, 0U,         0, 0U,                 2U * BSZ + 100U },
    { "FTRUNCATE larger, the last run grows",
      OP_TRUNC,  0U, 100U, 0U,         NB_BEFORE, 0U,         3000U },
    { "FTRUNCATE larger, behind block 12",
      OP_TRUNC, 13U,   0U, 0U,         0, 0U,                 15U * BSZ },
    { "a new directory",
      OP_MKDIR,  0U,   0U, 0U,         0, 0U,                 0U },
    { "a directory grows",
      OP_NAME,   0U,   0U, 0U,         NB_BEFORE, 0U,         0U },
    { "a long symbolic link",
      OP_LINK,   0U,   0U, 0U,         0, 0U,                 0U },
};

#define NSCEN (sizeof g_scen / sizeof g_scen[0])

enum { AF_READ, AF_AGAIN, AF_INTO, AF_PAST, AF_BEHIND, AF_OPEN, AF_REMOVE,
       AF_KINDS };

static const char *const g_after_name[AF_KINDS] = {
    "read", "write into the block again", "FTRUNCATE into the block",
    "FTRUNCATE past the block", "write behind the end", "open for writing",
    "remove"
};

/* ---- the failure of one run -------------------------------------------- */

static unsigned g_nth;                  /* the write that fails, 0: none     */
static int      g_stays;                /* its record fails until the end    */
static unsigned g_seen;
static unsigned g_stuck;
static int      g_armed;
static unsigned g_bad;                  /* bad states of the disk            */
/* set while a file is removed: between the groups and the zeroed inode the
** disk has the blocks of the file free (ufsd#481, not the matter of this
** test) */
static int      g_removing;

/* ---- the image ---------------------------------------------------------- */

static int
has_mark(const unsigned char *p, unsigned len)
{
    unsigned run = 0;

    for (unsigned k = 0; k < len; k++) {
        run = p[k] == MARK ? run + 1U : 0U;
        if (run == 16U) return 1;
    }
    return 0;
}

static int
run_has_mark(const SBI *s, unsigned frag, unsigned n)
{
    if (frag >= s->size || n > s->size - frag) return 0;    /* check_image */
    return has_mark(g_img + (size_t)frag * s->fsize, n * s->fsize);
}

static int
tree_has_mark(const SBI *s, unsigned blk, unsigned level)
{
    if (blk >= s->size || s->frag > s->size - blk) return 0;
    if (level == 0U) return run_has_mark(s, blk, s->frag);
    for (unsigned i = 0; i < NIND; i++) {
        unsigned p = f2_get32(g_img + (size_t)blk * s->fsize + 4U * i);

        if (p != 0U && tree_has_mark(s, p, level - 1U)) return 1;
    }
    return 0;
}

static const unsigned char *
image_inode(unsigned ino)
{
    unsigned rec;
    unsigned off;

    f2_ino_at(g_disk.f2, BSZ, ino, &rec, &off);
    return g_img + (size_t)rec * BSZ + off;
}

/* Does a file on the disk hold a block with the mark in it? */
static int
disk_has_mark(void)
{
    SBI s;

    read_sb(&s);
    for (unsigned ino = 2; ino < s.ncg * s.ipg; ino++) {
        const unsigned char *di = image_inode(ino);
        unsigned             mode = f2_get16(di + DI_MODE);
        unsigned             size = f2_get32(di + DI_SIZE_LO);

        if (mode == 0U) continue;
        if ((mode & 0170000U) == 0120000U && size < 60U) continue;
        for (unsigned lbn = 0; lbn < 12U; lbn++) {
            unsigned p = f2_get32(di + DI_DB + 4U * lbn);

            if (p != 0U
                && run_has_mark(&s, p, lbn * BSZ < size
                                ? file_frags_expected(&s, size, lbn) : 1U))
                return 1;
        }
        for (unsigned i = 0; i < 3U; i++) {
            unsigned p = f2_get32(di + DI_DB + 4U * (12U + i));

            if (p != 0U && tree_has_mark(&s, p, i + 1U)) return 1;
        }
    }
    return 0;
}

/* Every free fragment gets the mark. */
static void
mark_free(void)
{
    SBI s;

    read_sb(&s);
    for (unsigned c = 0; c < s.ncg; c++) {
        unsigned rec = (cgstart_of(&s, c) + s.cblkno) / s.frag;
        const unsigned char *cg = g_img + (size_t)rec * BSZ;
        const unsigned char *fm = cg + f2_get32(cg + CG_FREEOFF);

        for (unsigned k = 0; k < s.fpg && s.fpg * c + k < s.size; k++)
            if ((fm[k >> 3] >> (k & 7U)) & 1U)
                memset(g_img + (size_t)(s.fpg * c + k) * s.fsize, MARK,
                       s.fsize);
    }
}

static void
look_at_disk(void)
{
    g_chk_quiet = 1;
    (void)check_image("on the way");
    g_chk_quiet = 0;
    if (g_chk_shared != 0U || disk_has_mark()) g_bad++;
}

/* Asked before the write: the image is what the disk holds if the server ends
** here. */
static int
on_write(unsigned sector, const void *buf)
{
    (void)buf;
    if (!g_removing) look_at_disk();
    if (!g_armed) return 0;
    if (g_stuck != 0U && sector == g_stuck) return 1;
    if (++g_seen != g_nth) return 0;
    if (g_stays) g_stuck = sector;
    return 1;
}

/* ---- the requests ------------------------------------------------------- */

static int
set_pos(int fd, unsigned pos)
{
    g_gfiles[g_sess.fd_table[fd].gfile_idx].position = pos;
    return 1;
}

static int
write_at(int fd, unsigned pos, unsigned len, int id)
{
    unsigned char buf[CHUNK];
    unsigned      w = 0;

    fill(buf, len, id, (int)pos);
    set_pos(fd, pos);
    return srv_write(fd, buf, len, &w) == UFSD_RC_OK && w == len;
}

static int
set_size(int fd, unsigned length)
{
    UFSCALL u;

    memset(&u, 0, sizeof u);
    u.func = UFSREQ_FTRUNCATE;
    u.token = TOKEN;
    *(unsigned *)u.data       = (unsigned)fd;
    *(unsigned *)(u.data + 4) = length;
    u.data_len = 8U;
    serve(&u);
    return u.rc == UFSD_RC_OK;
}

static int
make_name(UFS *ufs, const char *path)
{
    UFSFILE *fp = ufs_fopen(ufs, path, "w");

    (void)ufs;
    if (!fp) return 0;
    ufs_fclose(&fp);
    return 1;
}

/* A name of the directory that grows: 120 bytes, so a few fill a chunk. */
static void
long_name(char *p, unsigned i)
{
    memset(p, 'n', 128);
    memcpy(p, "/w/d/", 5);
    p[5] = (char)('a' + i);
    p[125] = '\0';
}

static int
neighbor(void)
{
    int n = srv_open("/w/n");

    if (n < 0 || !write_at(n, 0U, 100U, 3)) return 0;
    srv_close(n);
    return 1;
}

/* Everything before the request.  Returns the open file of the request. */
static int
prepare(const SCEN *s, UFS *ufs, unsigned *ino)
{
    UFSDLIST st;
    char     path[128];
    int      fd;
    int      ok = 1;

    if (s->neighbor == NB_BEFORE && !neighbor()) return -1;
    if (s->op == OP_NAME) {
        /* six such names fill two chunks of 512 bytes, one fragment */
        ok = ufs_mkdir(ufs, "/w/d") == UFSD_RC_OK;
        for (unsigned i = 0; i < 6U; i++) {
            long_name(path, i);
            if (!make_name(ufs, path)) ok = 0;
        }
        return ok ? 0 : -1;
    }
    if (s->op == OP_MKDIR || s->op == OP_LINK) return 0;

    fd = srv_open("/w/a");
    if (fd < 0) return -1;
    for (unsigned i = 0; i < s->dense && ok; i++)
        ok = write_at(fd, i * BSZ, BSZ, 1);
    if (ok && s->tail != 0U) ok = write_at(fd, s->dense * BSZ, s->tail, 1);
    if (ok && s->sized != 0U) ok = set_size(fd, s->sized);
    if (ok && s->neighbor == NB_AFTER) ok = neighbor();
    if (ok) ok = ufs_stat(ufs, "/w/a", &st) == UFSD_RC_OK;
    if (ok) *ino = st.inode_number;
    return ok ? fd : -1;
}

static int
request(const SCEN *s, UFS *ufs, int fd)
{
    char path[128];
    char target[NEWLEN + 1U];

    switch (s->op) {
    case OP_WRITE:  return write_at(fd, s->pos, s->len, 2);
    case OP_TRUNC:  return set_size(fd, s->len);
    case OP_MKDIR:  return ufs_mkdir(ufs, "/w/d") == UFSD_RC_OK;
    case OP_NAME:   long_name(path, 6U); return make_name(ufs, path);
    default:
        memset(target, 't', NEWLEN);
        target[NEWLEN] = '\0';
        return ufs_symlink(ufs, target, "/w/l") == UFSD_RC_OK;
    }
}

/* The block the request adds to /w/a. */
static unsigned
new_block(const SCEN *s)
{
    return s->op == OP_TRUNC ? (s->len - 1U) / BSZ : s->pos / BSZ;
}

/* ---- what follows the request ------------------------------------------- */

/* Steps the server over the long hole of the double indirect run: libufs has
** no ufs_fseek(), and after whole blocks it holds nothing of its own. */
static void
skip_hole(void)
{
    for (unsigned i = 0; i < UFSD_MAX_GFILES; i++)
        if ((g_gfiles[i].flags & UFSD_GF_USED)
            && g_gfiles[i].open_mode == UFSD_OPEN_READ
            && g_gfiles[i].position == 16U * BSZ)
            g_gfiles[i].position = (DBL - 2U) * BSZ;
}

/* The file holds no mark.  Returns 0 when it does or cannot be read. */
static int
reads_clean(const char *path)
{
    unsigned char buf[CHUNK];
    UFS          *ufs = ufsnew();
    UFSFILE      *fp = ufs_fopen(ufs, path, "r");
    UFSDLIST      st;
    unsigned      got = 0;
    unsigned      n;
    int           ok = fp != NULL && ufs_stat(ufs, path, &st) == UFSD_RC_OK;

    while (ok) {
        n = ufs_fread(buf, 1, sizeof buf, fp);
        if (n == 0U) break;
        if (has_mark(buf, n)) ok = 0;
        got += n;
        if (got == 16U * BSZ && st.filesize > (DBL - 2U) * BSZ) {
            skip_hole();
            got = (DBL - 2U) * BSZ;
        }
    }
    if (ok && got != st.filesize) ok = 0;
    if (fp) ufs_fclose(&fp);
    ufsfree(&ufs);
    return ok;
}

/* Returns 0 when what follows fails or shows the mark.  A server that ended
** has no open file: fd is -1. */
static int
follow(const SCEN *s, int what, int fd, unsigned ino)
{
    unsigned lbn = new_block(s);
    UFS     *ufs;
    int      n;
    int      ok = 1;

    switch (what) {
    case AF_READ:
        break;
    case AF_AGAIN:
        ok = write_at(fd, lbn * BSZ + 200U, 100U, 4);
        break;
    case AF_INTO:
        ok = set_size(fd, (lbn + 1U) * BSZ);
        break;
    case AF_PAST:
        ok = set_size(fd, (lbn + 3U) * BSZ);
        break;
    case AF_BEHIND:
        ok = write_at(fd, (lbn + 2U) * BSZ, 100U, 4);
        break;
    case AF_OPEN:
        n = srv_open("/w/a");
        ok = n >= 0 && write_at(n, 0U, 100U, 4);
        break;
    default:
        /* an open file is kept until its last close */
        if (fd >= 0) srv_close(fd);
        ufs = ufsnew();
        g_removing = 1;
        ok = ufs_remove(ufs, "/w/a") == UFSD_RC_OK;
        ufsfree(&ufs);
        if (ok) ok = ufsd_fs_sync(&g_disk) == UFSD_RC_OK
                     && f2_get16(image_inode(ino) + DI_MODE) == 0U;
        g_removing = 0;
        return ok;
    }
    return ok && reads_clean("/w/a");
}

/* ---- one run ------------------------------------------------------------ */

static unsigned char *g_snap;           /* the volume with /w and /w/big     */

static void
make_volume(void)
{
    UFS *ufs = start_work(NREC);

    CHECK(ufs != NULL, "the directory is made");
    CHECK_EQ(put_file(ufs, "/w/big", 10U * BSZ, 9), 10U * BSZ,
             "the file that pushes the buffer out is there");
    ufsfree(&ufs);
    unmount_vol();
    g_snap = (unsigned char *)malloc((size_t)NREC * BSZ);
    memcpy(g_snap, g_img, (size_t)NREC * BSZ);
}

typedef struct tally {
    unsigned runs;
    unsigned bad_disk;
    unsigned bad_after;
    unsigned writes;                    /* of the request without a failure  */
} TALLY;

/* One run.  Returns 0 when the request has no n-th write. */
static int
one_run(const SCEN *s, unsigned nbuf, int ends, int what, TALLY *t)
{
    UFS     *ufs;
    unsigned ino = 0;
    int      fd;
    int      ok;

    memcpy(g_img, g_snap, (size_t)NREC * BSZ);
    g_bc_max = nbuf;
    if (!mount_vol()) {
        CHECK(0, "the volume is mounted");
        return 0;
    }
    ufs = ufsnew();
    fd = prepare(s, ufs, &ino);
    if (fd < 0 || ufsd_fs_sync(&g_disk) != UFSD_RC_OK) {
        CHECK(0, "the file of the run is set up");
        return 0;
    }
    ufsd_cg_discard(&g_disk);
    ufsd_bc_discard(&g_disk);
    mark_free();

    g_seen  = 0U;
    g_stuck = 0U;
    g_bad   = 0U;
    g_wfail = on_write;
    g_armed = 1;
    ok = request(s, ufs, fd);
    g_armed = 0;
    ufsfree(&ufs);
    if (g_nth == 0U) {
        t->writes = g_seen;
        if (!ok) t->bad_after++;
    } else if (g_seen < g_nth) {
        server_stops();
        g_wfail = NULL;
        return 0;
    }
    t->runs++;
    look_at_disk();

    if (ends) {
        server_ends();
        if (!mount_vol()) {
            CHECK(0, "the volume is mounted again");
            return 0;
        }
    } else {
        /* reads push what is waiting out of the block buffer */
        (void)reads_clean("/w/big");
    }
    look_at_disk();

    if (s->op == OP_WRITE || s->op == OP_TRUNC) {
        if (!follow(s, what, ends ? -1 : fd, ino)) t->bad_after++;
    }
    if (ufsd_fs_sync(&g_disk) != UFSD_RC_OK) t->bad_after++;
    look_at_disk();
    /* a further file takes free blocks: none that another one holds */
    ufs = ufsnew();
    g_disk.f2->minfree = 0U;
    if (put_file(ufs, "/w/z", 8U * BSZ, 7) != 8U * BSZ) t->bad_after++;
    ufsfree(&ufs);
    if (ufsd_fs_sync(&g_disk) != UFSD_RC_OK) t->bad_after++;
    look_at_disk();
    g_wfail = NULL;

    if (g_bad != 0U) t->bad_disk++;
    server_stops();
    return 1;
}

/* Every write of the request fails once, and for as long as it runs; the
** server goes on or ends. */
static void
runs_of(const SCEN *s, unsigned nbuf)
{
    int  data = s->op == OP_WRITE || s->op == OP_TRUNC;
    char msg[240];

    for (int ends = 0; ends < 2; ends++)
        for (int what = 0; what < (data ? AF_KINDS : 1); what++) {
            TALLY t;

            /* a server that ended has no open file to go on with */
            if (ends && what != AF_READ && what != AF_OPEN
                && what != AF_REMOVE)
                continue;
            memset(&t, 0, sizeof t);
            g_nth = 0U;
            (void)one_run(s, nbuf, ends, what, &t);
            for (g_stays = 0; g_stays < 2; g_stays++)
                for (g_nth = 1U; g_nth < 100U; g_nth++)
                    if (!one_run(s, nbuf, ends, what, &t)) break;

            snprintf(msg, sizeof msg, "%s, %u buffers, the server %s, %s: "
                     "no file holds old content or a free block "
                     "(%u of %u runs did)", s->name, nbuf,
                     ends ? "ends" : "goes on",
                     data ? g_after_name[what] : "read", t.bad_disk, t.runs);
            CHECK(t.writes != 0U && t.bad_disk == 0U, msg);
            snprintf(msg, sizeof msg, "%s, %u buffers, the server %s, %s: "
                     "what follows works and shows no old content (%u of %u "
                     "runs failed)", s->name, nbuf, ends ? "ends" : "goes on",
                     data ? g_after_name[what] : "read", t.bad_after, t.runs);
            CHECK(t.bad_after == 0U, msg);
            if (what == AF_READ && !ends && nbuf > 1U)
                printf("  block writes, %s: %u\n", s->name, t.writes);
        }
}

int
main(void)
{
    make_volume();
    for (unsigned i = 0; i < NSCEN; i++) {
        runs_of(&g_scen[i], 8U);
        runs_of(&g_scen[i], 1U);
    }
    free(g_snap);
    free(g_img);
    return mbt_test_summary("TSTUFSOD");
}
