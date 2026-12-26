/* TSTUFSGR - a write that moves the short last block of a file must not leave
** a fragment free while an inode on the disk still names it (#480)
**
** A short last block that grows and cannot be extended in place is copied to
** a new run of fragments and the old run is freed.  Each run of this test
** fails one thing inside one such request, the n-th read, the n-th write or
** the n-th allocation, for every n the request has: an append inside the
** block, one that goes on into the next block or into the indirect blocks, a
** write behind the end of the file, FTRUNCATE to a larger size and a
** directory that takes one more name.  Then a second file takes every free
** fragment.
**
** A neighbor file holds the fragment behind the run, so the run has to move;
** the run without a failure shows that it did.
**
** What is checked is the image, not the mount:
**  - before every write of the request and after it: no fragment an inode
**    names is free or named twice (the server may end at any of these
**    points), and a run the inode names in place of the old one holds what
**    the old one held;
**  - after the second file: the same, the second file reads back, and the
**    first one still holds what it held before the request.
** Blocks that nobody names and that are not free are allowed (fsck_ffs gets
** them back), but not on a disk marked clean.
**
** Each run is made twice: the server goes on after the failed request, or it
** ends there (what was only in storage is lost) and the disk is mounted
** again.  The block writes of each request without a failure are counted, and
** those of an append that does not move the run must not grow.
**
** Runs on the host only, over the RAM volume of ufsvol.h.
*/

#include "ufsvol.h"

#define NREC      512U
#define FILLERS   64U                   /* empty files for the loose frags  */
#define DNAMES    16U                   /* names that fill /d to 1024 bytes */
#define APPEND_ID 5

/* ---- the failure of one run -------------------------------------------- */

enum { F_READ, F_WRITE, F_ALLOC, F_KINDS };

static const char *const g_kind_name[F_KINDS] = { "read", "write", "alloc" };

static int      g_kind;                 /* what fails                        */
static unsigned g_nth;                  /* which one, 1-based                */
static unsigned g_seen;                 /* how many there were               */
static unsigned g_hit;                  /* the failure happened              */
static int      g_armed;                /* inside the request                */
static unsigned g_shared_on_way;        /* bad states of the disk on the way */
static unsigned g_stale_on_way;         /* the new run named before its data */

/* The inode whose run grows, where it lies on the disk, and what the run
** held before the request. */
static size_t        g_di_at;           /* byte of the inode in the image    */
static unsigned      g_di_lbn;
static unsigned      g_old_frag;
static unsigned      g_old_len;
static unsigned char g_old[BSZ];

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
    if (g_chk_shared != 0U) g_shared_on_way++;
}

/* The inode on the disk names another run for the block than before: the old
** bytes must be there already. */
static void
look_at_run(void)
{
    unsigned frag = f2_get32(g_img + g_di_at + DI_DB + 4U * g_di_lbn);

    if (frag == 0U || frag == g_old_frag) return;
    if (memcmp(g_img + (size_t)frag * 1024U, g_old, g_old_len) != 0)
        g_stale_on_way++;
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
    (void)sector;
    (void)buf;
    if (g_armed) {
        look_at_disk();
        look_at_run();
    }
    return nth_is_it(F_WRITE);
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

enum { OP_WRITE, OP_BEHIND, OP_TRUNC, OP_CREATE };

typedef struct scen {
    const char *name;
    int         op;
    unsigned    size;           /* bytes of /w/a before the request         */
    unsigned    lbn;            /* the block whose run the request grows    */
    unsigned    arg;            /* bytes to write, or the new length        */
    int         moves;          /* the run cannot grow in place             */
    unsigned    max_writes;     /* block writes allowed, 0: only printed    */
} SCEN;

static const SCEN g_scen[] = {
    { "append that moves inside the block",
      OP_WRITE,  1000U,            0U,  2000U,      1, 0U },
    { "append that moves and goes into the next block",
      OP_WRITE,  1000U,            0U,  4096U,      1, 0U },
    { "append that moves and goes into the indirect blocks",
      OP_WRITE,  11U * BSZ + 1000U, 11U, 4096U,     1, 0U },
    { "write behind the end",
      OP_BEHIND, 1000U,            0U,   500U,      1, 0U },
    { "FTRUNCATE larger inside the block",
      OP_TRUNC,  1000U,            0U,  3000U,      1, 0U },
    { "FTRUNCATE larger into a further block",
      OP_TRUNC,  1000U,            0U,  3U * BSZ,   1, 0U },
    { "directory that takes one more name",
      OP_CREATE,    0U,            0U,     0U,      1, 0U },
};

/* appends that do not move the run: as many block writes as before #480 */
static const SCEN g_stay[] = {
    { "append inside the fragment",
      OP_WRITE,  1000U,            0U,    20U,      0, 2U },
    { "append that grows in place",
      OP_WRITE,  1000U,            0U,  2000U,      0, 5U },
    { "append of a new block",
      OP_WRITE,   BSZ,             1U,  1000U,      0, 5U },
};

#define BEHIND_POS  (3U * BSZ)

/* ---- the volume ---------------------------------------------------------- */

static unsigned char *g_snap;           /* /w, /t with fillers, /d full      */

static void
dname(char *p, size_t len, unsigned i)
{
    /* 50 characters: an entry of 60 bytes, eight to a chunk of 512 */
    snprintf(p, len, "/d/name-%02u-%s", i,
             "abcdefghijklmnopqrstuvwxyzabcdefghijklmnop");
}

static void
filler(char *p, size_t len, unsigned i)
{
    snprintf(p, len, "/t/f%02u", i);
}

static int
empty_file(UFS *ufs, const char *path)
{
    UFSFILE *fp = ufs_fopen(ufs, path, "w");

    if (!fp) return 0;
    ufs_fclose(&fp);
    return 1;
}

static void
make_volume(void)
{
    UFS     *ufs = start_work(NREC);
    char     path[80];
    unsigned i;
    unsigned ok = 1U;

    CHECK(ufs != NULL && ufs_mkdir(ufs, "/t") == UFSD_RC_OK
          && ufs_mkdir(ufs, "/d") == UFSD_RC_OK, "the directories are made");
    for (i = 0; i < FILLERS; i++) {
        filler(path, sizeof path, i);
        if (!empty_file(ufs, path)) ok = 0U;
    }
    for (i = 0; i < DNAMES; i++) {
        dname(path, sizeof path, i);
        if (!empty_file(ufs, path)) ok = 0U;
    }
    CHECK(ok, "the empty files are made");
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

/* The fragments the bitmaps of the image have as free.  The counters are no
** measure here: a server that ended between the groups and the summaries
** left them behind, on a disk that is not marked clean. */
static unsigned
image_free_frags(void)
{
    SBI      s;
    unsigned n = 0;

    read_sb(&s);
    for (unsigned c = 0; c < s.ncg; c++) {
        unsigned rec = (cgstart_of(&s, c) + s.cblkno) / s.frag;
        const unsigned char *cg = g_img + (size_t)rec * BSZ;
        const unsigned char *fm = cg + f2_get32(cg + CG_FREEOFF);

        for (unsigned k = 0; k < s.fpg && s.fpg * c + k < s.size; k++)
            if (fm[k >> 3] & (1U << (k & 7U))) n++;
    }
    return n;
}

/* ---- one request --------------------------------------------------------- */

/* `len` bytes of the pattern `id` from position `pos` of a file. */
static void
pattern(unsigned char *p, unsigned pos, unsigned len, int id)
{
    unsigned char chunk[CHUNK];

    for (unsigned k = 0; k < len; k++) {
        if (k == 0U || (pos + k) % CHUNK == 0U)
            fill(chunk, CHUNK, id, (int)((pos + k) / CHUNK));
        p[k] = chunk[(pos + k) % CHUNK];
    }
}

static int
srv_ftruncate(int fd, unsigned length)
{
    UFSCALL u;

    memset(&u, 0, sizeof u);
    u.func = UFSREQ_FTRUNCATE;
    u.token = TOKEN;
    *(unsigned *)u.data       = (unsigned)fd;
    *(unsigned *)(u.data + 4) = length;
    u.data_len = 8U;
    serve(&u);
    return u.rc;
}

/* Fills the fragment `want` with a file of one fragment, so that the run in
** front of it cannot grow where it is.  A run that ends at the end of a block
** cannot grow there anyway. */
static int
take_fragment(UFS *ufs, unsigned want)
{
    UFSD_DINODE d;
    char        path[32];

    if (want % g_disk.f2->frag == 0U) return 1;
    for (unsigned i = 0; i < 16U; i++) {
        snprintf(path, sizeof path, "/w/n%02u", i);
        if (put_file(ufs, path, 1000U, 3) != 1000U) return 0;
        if (inode_of(ufs, path, &d) != 0) return 0;
        if (d.addr[0] == want) return 1;
    }
    return 0;
}

/* Uses up the loose fragments of the group of /w, so that the next file
** starts a block of its own and has free fragments behind it. */
static int
use_up_fragments(UFS *ufs)
{
    UFSDLIST st;
    char     path[32];
    unsigned cg;

    if (ufs_stat(ufs, "/w", &st) != UFSD_RC_OK) return 0;
    cg = st.inode_number / g_disk.f2->ipg;
    for (unsigned i = 0; i < 16U && g_disk.f2->cs[cg].nffree != 0; i++) {
        snprintf(path, sizeof path, "/w/p%02u", i);
        if (put_file(ufs, path, 1000U, 3) != 1000U) return 0;
    }
    return g_disk.f2->cs[cg].nffree == 0;
}

/* Everything before the request.  *fd is the open file of the request. */
static int
prepare(const SCEN *s, int *fd, UFSD_DINODE *before)
{
    UFS          *ufs = ufsnew();
    unsigned char buf[CHUNK];
    unsigned      total = s->op == OP_BEHIND ? BEHIND_POS : s->size;
    unsigned      off = 0;
    unsigned      n;
    unsigned      w;
    int           ok = 1;

    *fd = -1;
    if (s->op == OP_CREATE) {
        ok = inode_of(ufs, "/d", before) == 0 && before->filesize == 1024U
             && take_fragment(ufs, before->addr[0] + 1U);
    } else {
        if (!s->moves) ok = use_up_fragments(ufs);
        *fd = srv_open("/w/a");
        while (*fd >= 0 && off < total) {
            n = total - off < CHUNK ? total - off : CHUNK;
            pattern(buf, off, n, 1);
            if (srv_write(*fd, buf, n, &w) != UFSD_RC_OK || w != n) break;
            off += n;
        }
        ok = ok && *fd >= 0 && off == total;
        if (ok && s->op == OP_BEHIND)
            ok = srv_ftruncate(*fd, s->size) == UFSD_RC_OK;
        ok = ok && inode_of(ufs, "/w/a", before) == 0
             && before->filesize == s->size;
        if (ok && s->moves)
            ok = take_fragment(ufs, before->addr[s->lbn]
                               + (s->size - s->lbn * BSZ + 1023U) / 1024U);
    }
    ufsfree(&ufs);
    return ok;
}

/* What look_at_run() compares with.  Every request of prepare() has synced,
** so the image holds the inode and the run as they are. */
static int
remember_run(const SCEN *s, const UFSD_DINODE *before)
{
    UFS        *ufs = ufsnew();
    UFSDLIST    st;
    unsigned    rec;
    unsigned    off;
    unsigned    size = before->filesize;
    int         ok;

    ok = ufs_stat(ufs, s->op == OP_CREATE ? "/d" : "/w/a", &st)
         == UFSD_RC_OK;
    ufsfree(&ufs);
    if (!ok) return 0;
    f2_ino_at(g_disk.f2, BSZ, st.inode_number, &rec, &off);
    g_di_at    = (size_t)rec * BSZ + off;
    g_di_lbn   = s->lbn;
    g_old_frag = before->addr[s->lbn];
    g_old_len  = 0U;
    if (g_old_frag != 0U) {
        g_old_len = size - s->lbn * BSZ;
        if (g_old_len > BSZ) g_old_len = BSZ;
        memcpy(g_old, g_img + (size_t)g_old_frag * 1024U, g_old_len);
    }
    return 1;
}

/* The request under test.  Returns 1 when it succeeded. */
static int
request(const SCEN *s, int fd)
{
    unsigned char buf[CHUNK];
    char          path[80];
    unsigned      w = 0;
    unsigned      pos;

    if (s->op == OP_CREATE) {
        dname(path, sizeof path, DNAMES);
        return srv_open(path) >= 0;
    }
    if (s->op == OP_TRUNC) return srv_ftruncate(fd, s->arg) == UFSD_RC_OK;
    pos = s->op == OP_BEHIND ? BEHIND_POS : s->size;
    pattern(buf, pos, s->arg, APPEND_ID);
    return srv_write(fd, buf, s->arg, &w) == UFSD_RC_OK && w == s->arg;
}

/* The size /w/a has when the request went through. */
static unsigned
size_after(const SCEN *s)
{
    if (s->op == OP_TRUNC) return s->arg;
    if (s->op == OP_BEHIND) return BEHIND_POS + s->arg;
    return s->size + s->arg;
}

/* /w/a after the run: what it held before the request is there, the size lies
** between the old and the new one, and without a failure it is all there. */
static int
file_is_bad(UFS *ufs, const SCEN *s, int whole)
{
    static unsigned char got[13U * BSZ + BSZ];
    static unsigned char want[13U * BSZ + BSZ];
    UFSD_DINODE d;
    UFSFILE    *fp;
    unsigned    end = size_after(s);
    unsigned    off = 0;
    unsigned    n;
    unsigned    k;

    if (inode_of(ufs, "/w/a", &d) != 0 || d.filesize < s->size
        || d.filesize > end || (whole && d.filesize != end))
        return 1;
    fp = ufs_fopen(ufs, "/w/a", "r");
    if (!fp) return 1;
    while (off < d.filesize) {
        n = d.filesize - off < CHUNK ? d.filesize - off : CHUNK;
        k = ufs_fread(got + off, 1, n, fp);
        off += k;
        if (k != n) break;
    }
    ufs_fclose(&fp);
    if (off != d.filesize) return 1;

    memset(want, 0, sizeof want);
    pattern(want, 0, s->size, 1);
    if (memcmp(got, want, s->size) != 0) return 1;
    if (!whole) return 0;
    if (s->op == OP_WRITE) pattern(want + s->size, s->size, s->arg, APPEND_ID);
    if (s->op == OP_BEHIND) pattern(want + BEHIND_POS, BEHIND_POS, s->arg,
                                    APPEND_ID);
    return memcmp(got, want, end) != 0;
}

/* The names /d had are still found. */
static int
dir_is_bad(UFS *ufs)
{
    UFSDLIST st;
    char     path[80];

    for (unsigned i = 0; i < DNAMES; i++) {
        dname(path, sizeof path, i);
        if (ufs_stat(ufs, path, &st) != UFSD_RC_OK) return 1;
    }
    return 0;
}

/* Every free fragment goes to other files: whole blocks to one, the loose
** ones of partly used blocks to the empty files.  The reserve is given up, so
** that nothing is left out.  Returns the length of the big file. */
static unsigned
take_all(UFS *ufs)
{
    char     path[32];
    unsigned len;

    g_disk.f2->minfree = 0U;
    len = put_file(ufs, "/w/b", NREC * BSZ, 2);
    for (unsigned i = 0; i < FILLERS; i++) {
        filler(path, sizeof path, i);
        (void)put_file(ufs, path, 1024U, 4);
    }
    return len;
}

/* ---- the runs ------------------------------------------------------------ */

typedef struct tally {
    unsigned runs;
    unsigned failed;        /* runs whose request reported an error          */
    unsigned on_way;        /* runs with a bad disk during or after it       */
    unsigned stale;         /* runs that named a new run before its data     */
    unsigned at_end;        /* runs with a bad disk after the second file    */
    unsigned second_bad;    /* the second file does not read back            */
    unsigned first_bad;     /* /w/a or /d lost what it held                  */
    unsigned not_taken;     /* free fragments that no file took              */
    unsigned lost_clean;    /* blocks lost and the disk says clean           */
    unsigned moved;         /* runs without a failure that moved the run     */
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

/* The request with the failure of the run armed, and a look at the disk it
** leaves.  Returns 1 when it succeeded; *writes is its block writes. */
static int
armed_request(const SCEN *s, int fd, unsigned *writes)
{
    unsigned before = g_writes;
    int      done;

    g_seen          = 0U;
    g_hit           = 0U;
    g_shared_on_way = 0U;
    g_stale_on_way  = 0U;
    g_rfail = on_read;
    g_wfail = on_write;
    g_armed = 1;
    done = request(s, fd);
    g_armed = 0;
    g_rfail = NULL;
    g_wfail = NULL;
    *writes = g_writes - before;

    look_at_disk();
    look_at_run();
    return done;
}

/* What the image says after the second file. */
static void
tally_image(TALLY *t, int done)
{
    unsigned errors;

    g_chk_quiet = 1;
    errors = check_image("at the end");
    g_chk_quiet = 0;
    t->runs++;
    if (!done) t->failed++;
    if (image_free_frags() != 0U) t->not_taken++;
    if (g_shared_on_way != 0U) t->on_way++;
    if (g_stale_on_way != 0U) t->stale++;
    if (g_chk_shared != 0U) t->at_end++;
    if (errors != 0U && g_img[F2_SB_AT + SB_CLEAN] != 0U) t->lost_clean++;
    if (!g_hit)
        CHECK_EQ(errors, 0U, "without a failure every block is accounted for");
}

/* One run.  Returns 0 when the request has no n-th read, write or
** allocation: then nothing failed. */
static int
one_run(const SCEN *s, const MODE *m, int ends, TALLY *t)
{
    UFSD_DINODE before;
    UFSD_DINODE d;
    UFS        *ufs;
    unsigned    writes;
    unsigned    len;
    int         fd;
    int         done;

    memcpy(g_img, g_snap, (size_t)NREC * BSZ);
    g_bc_max = m->bc_max;
    if (!mount_vol() || !prepare(s, &fd, &before)
        || !remember_run(s, &before)) {
        CHECK(0, "the file of the run is set up");
        return 0;
    }
    if (m->cold) {
        CHECK(ufsd_fs_sync(&g_disk) == UFSD_RC_OK, "sync");
        ufsd_cg_discard(&g_disk);
        ufsd_bc_discard(&g_disk);
    }

    done = armed_request(s, fd, &writes);
    if (ends) {
        server_ends();
        if (!mount_vol()) {
            CHECK(0, "the volume is mounted again");
            return 0;
        }
    }

    ufs = ufsnew();
    if (!g_hit) {
        CHECK(done, "without a failure the request works");
        t->writes = writes;
        if (inode_of(ufs, s->op == OP_CREATE ? "/d" : "/w/a", &d) == 0
            && before.addr[s->lbn] != 0U
            && d.addr[s->lbn] != before.addr[s->lbn])
            t->moved++;
    }
    len = take_all(ufs);
    ufsfree(&ufs);
    server_stops();
    tally_image(t, done);

    if (!mount_vol()) {
        CHECK(0, "the volume is mounted for the look at the files");
        return 0;
    }
    ufs = ufsnew();
    if (len == 0U || check_file_keep(ufs, "/w/b", len, len, 2) != 0U)
        t->second_bad++;
    if (s->op == OP_CREATE ? dir_is_bad(ufs) : file_is_bad(ufs, s, !g_hit))
        t->first_bad++;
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
        for (g_nth = 1U; g_nth < 500U; g_nth++)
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

    snprintf(msg, sizeof msg, "%s: writes and allocations were failed", how);
    CHECK(n[F_WRITE] > 0U && n[F_ALLOC] > 0U && t.failed > 0U
          && (!m->cold || n[F_READ] > 0U), msg);
    snprintf(msg, sizeof msg, "%s: the run moved", how);
    CHECK_EQ(t.moved, (unsigned)F_KINDS, msg);
    snprintf(msg, sizeof msg, "%s: the disk never names a free block in the "
             "request", how);
    CHECK_EQ(t.on_way, 0U, msg);
    snprintf(msg, sizeof msg, "%s: the inode never names a run without the "
             "data", how);
    CHECK_EQ(t.stale, 0U, msg);
    snprintf(msg, sizeof msg, "%s: no block is in two files or named and free "
             "at the end", how);
    CHECK_EQ(t.at_end, 0U, msg);
    snprintf(msg, sizeof msg, "%s: every free fragment is taken", how);
    CHECK_EQ(t.not_taken, 0U, msg);
    snprintf(msg, sizeof msg, "%s: the second file reads back", how);
    CHECK_EQ(t.second_bad, 0U, msg);
    snprintf(msg, sizeof msg, "%s: the first file or directory keeps what it "
             "had", how);
    CHECK_EQ(t.first_bad, 0U, msg);
    snprintf(msg, sizeof msg, "%s: no disk with lost blocks says clean", how);
    CHECK_EQ(t.lost_clean, 0U, msg);
}

/* The block writes of a request without a failure. */
static unsigned
writes_of(const SCEN *s, const MODE *m)
{
    TALLY t;

    memset(&t, 0, sizeof t);
    g_kind = F_WRITE;
    g_nth  = 0U;                        /* no write is the 0th */
    (void)one_run(s, m, 0, &t);
    if (s->moves)
        CHECK_EQ(t.moved, 1U, "the counted request moved the run");
    else
        CHECK_EQ(t.moved, 0U, "the counted request did not move the run");
    return t.writes;
}

static void
count_writes(const SCEN *s)
{
    char     msg[200];
    unsigned w = writes_of(s, &g_mode[0]);

    printf("  block writes, %s: %u\n", s->name, w);
    if (s->max_writes != 0U) {
        snprintf(msg, sizeof msg, "%s: at most %u block writes", s->name,
                 s->max_writes);
        CHECK(w <= s->max_writes, msg);
    }
}

int
main(void)
{
    make_volume();
    for (unsigned i = 0; i < sizeof g_scen / sizeof g_scen[0]; i++)
        count_writes(&g_scen[i]);
    for (unsigned i = 0; i < sizeof g_stay / sizeof g_stay[0]; i++)
        count_writes(&g_stay[i]);
    for (unsigned i = 0; i < sizeof g_scen / sizeof g_scen[0]; i++)
        for (unsigned m = 0; m < sizeof g_mode / sizeof g_mode[0]; m++) {
            runs_of(&g_scen[i], &g_mode[m], 0);
            runs_of(&g_scen[i], &g_mode[m], 1);
        }
    free(g_snap);
    free(g_img);
    return mbt_test_summary("TSTUFSGR");
}
