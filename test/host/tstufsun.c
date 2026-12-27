/* TSTUFSUN - a file or directory that goes must lose its name and then its
** inode on the disk before a block of it is free (#481)
**
** REMOVE, the last close of a removed file, RENAME over a file and over a
** directory and RMDIR free an inode and its blocks, and so do the stop and
** UNMOUNT for files that were removed while open (#589).  A cylinder group goes to
** the disk ahead of the inode records of the same sync, so both have to be in
** separate syncs.  MKDIR and SYMLINK do the same when the name cannot be
** entered: the new inode and its block go again.
**
** Each run fails one thing inside one request, the n-th read, the n-th write
** (also "torn" and "stuck", see ufsfail.h), the n-th allocation of storage or
** of a block, for every n the request has.  It is made twice: the server ends
** after the request, or it goes on and serves a request that writes.
**
** What is checked is the image, before every block write and at the end:
**  - no block an inode names is free or named twice;
**  - every name leads to an inode that is in use (but not the two new files
**    made behind the request, /w/n and /w/b, whose name can go to the disk
**    ahead of their inode);
**  - a name /w/a that still leads to what the request removes finds it as it
**    was;
**  - after a stop or UNMOUNT, a disk that says it is clean has nothing
**    UFSFSCK finds: a file that could not be freed keeps it not clean.
**
** The last part damages images the way the server before #481 did and runs
** UFSFSCK REPAIR over them.
**
** Runs on the host only, over the RAM volume of ufsvol.h.
*/

#include "ufsvol.h"
#include "ufsfail.h"
#include "ufsdense.h"
#include "ufsfsck.h"

#define NAMELEN   100U          /* four such entries fill a chunk of 512     */
#define NFILL     8U            /* two chunks: the next entry needs a third  */

/* ---- the requests -------------------------------------------------------- */

enum { OP_REMOVE, OP_CLOSE, OP_STOP, OP_OVER, OP_DIROVER, OP_RMDIR,
       OP_MKDIR, OP_MKDIRP, OP_SYMLINK };

typedef struct scen {
    const char *name;
    int         op;
    unsigned    dense;          /* blocks of /w/a written from the start    */
    unsigned    far_lbn;        /* one more block far behind them, 0: none  */
    unsigned    max_writes;     /* block writes allowed                     */
} SCEN;

static const SCEN g_scen[] = {
    { "REMOVE, direct blocks",              OP_REMOVE,   3U, 0U,   6U },
    { "REMOVE, single indirect",            OP_REMOVE,  14U, 0U,   6U },
    { "REMOVE, double indirect",            OP_REMOVE,   1U, DBL,  7U },
    { "last close of a removed file",       OP_CLOSE,   14U, 0U,   4U },
    { "stop and UNMOUNT, two removed files", OP_STOP,    14U, 0U,   9U },
    { "RENAME over a file",                 OP_OVER,    14U, 0U,   6U },
    { "RENAME over a directory",            OP_DIROVER,  0U, 0U,   6U },
    { "RMDIR",                              OP_RMDIR,    0U, 0U,   6U },
    { "MKDIR, the directory has to move",   OP_MKDIR,    0U, 0U,  10U },
    { "mkdir_p, the directory has to move", OP_MKDIRP,   0U, 0U,  10U },
    { "SYMLINK, the directory has to move", OP_SYMLINK,  0U, 0U,  10U },
};

#define NSCEN (sizeof g_scen / sizeof g_scen[0])

static int
makes_a_name(const SCEN *s)
{
    return s->op >= OP_MKDIR;
}

/* The file is removed before the request and still open. */
static int
removed_open(const SCEN *s)
{
    return s->op == OP_CLOSE || s->op == OP_STOP;
}

/* "/w/p/" and a name of NAMELEN characters, the n-th one. */
static const char *
long_name(unsigned n)
{
    static char path[NAMELEN + 8U];

    memset(path, 'x', sizeof path);
    memcpy(path, "/w/p/", 5);
    path[5] = (char)('a' + n);
    path[5U + NAMELEN] = '\0';
    return path;
}

/* ---- the names on the image ---------------------------------------------- */

static unsigned g_watch_ino;            /* what the request removes, or 0   */
static unsigned g_watch_gen;
static unsigned g_watch_size;
static unsigned g_bad_names;            /* bad names seen in the run        */
static unsigned g_bad_runs;             /* runs of a set with a bad name    */
static unsigned g_false_clean;          /* runs: clean, but findings        */
static unsigned g_kept_unclean;         /* failed closes that left not clean */

/* As image_inode(), from the superblock of the image: the check also runs
** when nothing is mounted. */
static const unsigned char *
disk_inode(unsigned ino)
{
    SBI      s;
    UFSD_F2  f;
    unsigned rec;
    unsigned off;

    read_sb(&s);
    memset(&f, 0, sizeof f);
    f.ipg = s.ipg; f.fpg = s.fpg; f.iblkno = s.iblkno; f.frag = s.frag;
    f.fsize = s.fsize; f.cgoffset = s.cgoffset; f.cgmask = s.cgmask;
    for (f.fragshift = 0; (1U << f.fragshift) < s.frag; f.fragshift++) ;
    for (f.fshift = 0; (1U << f.fshift) < s.fsize; f.fshift++) ;
    f2_ino_at(&f, BSZ, ino, &rec, &off);
    return g_img + (size_t)rec * BSZ + off;
}

static int
inode_is_used(unsigned ino)
{
    SBI s;
    const unsigned char *cg;

    read_sb(&s);
    if (ino >= s.ncg * s.ipg) return 0;
    cg = g_img + (size_t)((cgstart_of(&s, ino / s.ipg) + s.cblkno) / s.frag)
                 * BSZ;
    cg += f2_get32(cg + CG_IUSEDOFF);
    ino %= s.ipg;
    return (cg[ino >> 3] >> (ino & 7U)) & 1U;
}

/* The entry at e of an image directory.  Returns the directory it names,
** for the walk to go into, else 0.  The two files made behind the request
** (/w/n, /w/b) are left out. */
static unsigned
check_entry(const unsigned char *e)
{
    unsigned             child = f2_get32(e);
    const unsigned char *ci;
    unsigned             mode;
    int                  one = e[7] == 1U;      /* a name of one character */

    if (child == 0U || e[8] == '.') return 0U;
    if (one && (e[8] == 'n' || e[8] == 'b')) return 0U;
    ci   = disk_inode(child);
    mode = f2_get16(ci + DI_MODE);
    if (mode == 0U || !inode_is_used(child)) {
        g_bad_names++;
        return 0U;
    }
    if (one && e[8] == 'a' && child == g_watch_ino
        && (f2_get32(ci + DI_GEN) != g_watch_gen
            || f2_get32(ci + DI_SIZE_LO) != g_watch_size))
        g_bad_names++;
    return (mode & UFSD_IFMT) == UFSD_IFDIR ? child : 0U;
}

/* Every entry below directory `ino` of the image.  The directories of this
** test are small: direct blocks only, three levels. */
static void
check_names(unsigned ino, unsigned depth)
{
    const unsigned char *di = disk_inode(ino);
    unsigned size = f2_get32(di + DI_SIZE_LO);

    for (unsigned lbn = 0U; lbn < 12U && lbn * BSZ < size; lbn++) {
        unsigned frag = f2_get32(di + DI_DB + 4U * lbn);
        unsigned n = size - lbn * BSZ < BSZ ? size - lbn * BSZ : BSZ;
        const unsigned char *p;
        unsigned off = 0U;

        if (frag == 0U || frag / 4U >= NREC) continue;
        p = rec_at(frag) + (frag % 4U) * 1024U;
        while (off + 8U <= n) {
            unsigned reclen = f2_get16(p + off + 4U);
            unsigned dir;

            if (reclen < 8U) break;
            dir = check_entry(p + off);
            if (dir != 0U && depth < 3U) check_names(dir, depth + 1U);
            off += reclen;
        }
    }
}

static int
on_write_names(unsigned sector, const void *buf)
{
    check_names(UFSD_ROOT_INO, 0U);
    return on_write(sector, buf);
}

/* ---- UFSFSCK over an image ----------------------------------------------- */

static int
img_read(void *arg, unsigned rec, void *buf)
{
    (void)arg;
    if (rec >= g_nrec) return 1;
    memcpy(buf, g_img + (size_t)rec * BSZ, BSZ);
    return 0;
}

static int
img_write(void *arg, unsigned rec, void *buf)
{
    (void)arg;
    if (rec >= g_nrec) return 1;
    memcpy(g_img + (size_t)rec * BSZ, buf, BSZ);
    return 0;
}

static void
img_msg(void *arg, const char *line)
{
    if (arg) printf("    %s\n", line);
}

static const UFSFSCK_IO g_io = { img_read, img_write, NULL };

/* UFSFSCK REPAIR over a copy of the image: 1 when findings are left. */
static unsigned
fsck_leaves(void)
{
    unsigned char *img  = g_img;
    unsigned char *copy = (unsigned char *)malloc((size_t)NREC * BSZ);
    UFSFSCK_RES    res;
    int            rc;

    memcpy(copy, img, (size_t)NREC * BSZ);
    g_img = copy;
    rc = ufsfsck_run(&g_io, NREC, BSZ, UFSFSCK_REPAIR, 0U, img_msg, NULL,
                     &res);
    g_img = img;
    free(copy);
    return rc != UFSFSCK_RC_CLEAN && rc != UFSFSCK_RC_FIXED;
}

/* ---- one request --------------------------------------------------------- */

typedef struct run {
    UFS     *ufs;
    int      fd;                /* the open file of OP_CLOSE                */
    unsigned victim;            /* the block of /w/v                        */
    unsigned parent_blk;        /* the block of /w/p                        */
} RUN;

/* /w/a, with its blocks.  Returns the open file. */
static int
make_subject(const SCEN *s)
{
    int fd = make_dense("/w/a", s->dense, ID_A);

    if (fd >= 0 && s->far_lbn != 0U
        && !write_at(fd, s->far_lbn * BSZ, BSZ, ID_A))
        return -1;
    return fd;
}

/* /w/p, full to the last entry of its first block, with a file behind it: the
** next name moves the directory's block. */
static int
make_full_parent(RUN *r)
{
    UFSD_DINODE d;
    int         fd;

    if (ufs_mkdir(r->ufs, "/w/p") != UFSD_RC_OK) return 0;
    fd = make_dense("/w/q", 1U, ID_N);
    if (fd < 0) return 0;
    srv_close(fd);
    for (unsigned i = 0U; i < NFILL; i++) {
        fd = srv_open(long_name(i));
        if (fd < 0) return 0;
        srv_close(fd);
    }
    if (inode_of(r->ufs, "/w/p", &d) != 0) return 0;
    r->parent_blk = d.addr[0];
    return 1;
}

static int
prepare_subject(const SCEN *s, RUN *r)
{
    int fd;

    switch (s->op) {
    case OP_RMDIR:
        return ufs_mkdir(r->ufs, "/w/a") == UFSD_RC_OK;
    case OP_DIROVER:
        return ufs_mkdir(r->ufs, "/w/a") == UFSD_RC_OK
               && ufs_mkdir(r->ufs, "/w/d") == UFSD_RC_OK;
    default:
        break;
    }
    fd = make_subject(s);
    if (fd < 0) return 0;
    if (s->op == OP_STOP) {             /* a second one, a short file */
        int fd2 = make_dense("/w/s", 1U, ID_N);

        if (fd2 < 0 || ufs_remove(r->ufs, "/w/s") != UFSD_RC_OK) return 0;
    }
    if (removed_open(s)) {
        r->fd = fd;
        return ufs_remove(r->ufs, "/w/a") == UFSD_RC_OK;
    }
    srv_close(fd);
    if (s->op != OP_OVER) return 1;
    fd = make_dense("/w/s", 1U, ID_N);
    srv_close(fd);
    return fd >= 0;
}

/* Everything before the request. */
static int
prepare(const SCEN *s, RUN *r)
{
    UFSDLIST    st;
    UFSD_DINODE d;

    g_watch_ino = 0U;
    r->fd = -1;
    r->ufs = ufsnew();
    if (r->ufs == NULL || inode_of(r->ufs, "/w/v", &d) != 0) return 0;
    r->victim = d.addr[0];
    if (makes_a_name(s)) {
        if (!make_full_parent(r)) return 0;
    } else if (!prepare_subject(s, r)) {
        return 0;
    }
    if (ufsd_fs_sync(&g_disk) != UFSD_RC_OK) return 0;
    if (!makes_a_name(s) && !removed_open(s)) {
        if (ufs_stat(r->ufs, "/w/a", &st) != UFSD_RC_OK) return 0;
        g_watch_ino  = st.inode_number;
        g_watch_gen  = f2_get32(image_inode(g_watch_ino) + DI_GEN);
        g_watch_size = f2_get32(image_inode(g_watch_ino) + DI_SIZE_LO);
    }
    return 1;
}

static int
close_rc(int fd)
{
    UFSCALL u;

    memset(&u, 0, sizeof u);
    u.func = UFSREQ_FCLOSE;
    u.token = TOKEN;
    *(unsigned *)u.data = (unsigned)fd;
    u.data_len = 4U;
    serve(&u);
    return u.rc;
}

/* The request under test.  Returns 1 when it succeeded. */
static int
request(const SCEN *s, RUN *r)
{
    char target[NAMELEN + 1U];

    switch (s->op) {
    case OP_REMOVE:  return ufs_remove(r->ufs, "/w/a") == UFSD_RC_OK;
    case OP_CLOSE:   return close_rc(r->fd) == UFSD_RC_OK;
    case OP_STOP:
        return ufsd_nam_disk_close(&g_anchor, 0, &g_disk) == UFSD_RC_OK;
    case OP_OVER:    return ufs_rename(r->ufs, "/w/s", "/w/a") == UFSD_RC_OK;
    case OP_DIROVER: return ufs_rename(r->ufs, "/w/d", "/w/a") == UFSD_RC_OK;
    case OP_RMDIR:   return ufs_rmdir(r->ufs, "/w/a") == UFSD_RC_OK;
    case OP_MKDIR:
        return ufs_mkdir(r->ufs, long_name(NFILL)) == UFSD_RC_OK;
    case OP_MKDIRP:
        /* mkdir_p takes names of UFSD_NAME_MAX at most: still too long for
        ** the 64 bytes the first block has left */
        memcpy(target, long_name(NFILL), 5U + UFSD_NAME_MAX);
        target[5U + UFSD_NAME_MAX] = '\0';
        return ufsd_fs_mkdir_p(&g_disk, target) == UFSD_RC_OK;
    default:
        memset(target, 't', NAMELEN);
        target[NAMELEN] = '\0';
        return ufs_symlink(r->ufs, target, long_name(NFILL)) == UFSD_RC_OK;
    }
}

/* What a server that goes on does next: it writes, and takes blocks and an
** inode. */
static void
next_request(void)
{
    int fd = srv_open("/w/n");

    if (fd < 0) return;
    (void)write_at(fd, 0U, BSZ, ID_N);
    srv_close(fd);
}

/* What drop_disk() does with the disk behind ufsd_nam_disk_close(). */
static void
drop_disk(void)
{
    (void)ufsd_bc_detach(&g_stc, &g_disk);
    (void)ufsd_cg_detach(&g_stc, &g_disk);
    ufsd_f2_umount(&g_disk);
}

/* UFSFSCK CHECK on the disk the stop or UNMOUNT left. */
static void
look_at_clean_mark(int done)
{
    UFSFSCK_RES res;
    int         rc;

    rc = ufsfsck_run(&g_io, NREC, BSZ, 0U, 0U, img_msg, NULL, &res);
    if (res.clean && rc != UFSFSCK_RC_CLEAN) g_false_clean++;
    if (!done && !res.clean) g_kept_unclean++;
}

/* ---- the runs ------------------------------------------------------------ */

static int
armed_request(const SCEN *s, RUN *r, int ends, unsigned *writes)
{
    unsigned before = g_writes;
    int      done;

    arm();
    g_wfail = on_write_names;
    done = request(s, r);
    /* UNMOUNT goes on to give the buffers back; "the server ends" is a stop
    ** cut short before that */
    if (s->op == OP_STOP && !ends) drop_disk();
    g_armed = 0;
    *writes = g_writes - before;
    check_names(UFSD_ROOT_INO, 0U);
    if (!ends && s->op != OP_STOP) next_request();
    disarm(ends || s->op == OP_STOP);   /* no reads from a closed disk */
    check_names(UFSD_ROOT_INO, 0U);
    return done;
}

/* What the request removes is all there while a name leads to it. */
static int
subject_is_bad(const SCEN *s, UFS *ufs)
{
    unsigned char want[BSZ];
    UFSDLIST      st;
    unsigned      blocks;

    if (g_watch_ino == 0U || s->dense == 0U) return 0;
    if (ufs_stat(ufs, "/w/a", &st) != UFSD_RC_OK
        || st.inode_number != g_watch_ino)
        return 0;
    blocks = s->dense + (s->far_lbn != 0U ? 1U : 0U);
    for (unsigned i = 0U; i < blocks; i++) {
        unsigned lbn  = i < s->dense ? i : s->far_lbn;
        unsigned frag = image_block(g_watch_ino, lbn);

        if (frag == 0U || frag / 4U >= NREC) return 1;
        pattern(want, lbn * BSZ, BSZ, ID_A);
        if (memcmp(rec_at(frag), want, BSZ) != 0) return 1;
    }
    return 0;
}

/* One run.  Returns 0 when the request has no n-th read, write, allocation or
** block: then nothing failed. */
static int
one_run(const SCEN *s, const MODE *m, int ends, TALLY *t)
{
    RUN      r;
    UFS     *ufs;
    unsigned writes;
    unsigned len;
    unsigned errors;
    int      done;

    memcpy(g_img, g_snap, (size_t)NREC * BSZ);
    g_bc_max    = m->bc_max;
    g_bad_names = 0U;
    if (!mount_vol() || !prepare(s, &r)
        || (g_kind == F_SPACE && !fill_up(g_nth - 1U))) {
        CHECK(0, "the file of the run is set up");
        return 0;
    }
    if (m->cold) {
        CHECK(ufsd_fs_sync(&g_disk) == UFSD_RC_OK, "sync");
        ufsd_cg_discard(&g_disk);
        ufsd_bc_discard(&g_disk);
    }

    done = armed_request(s, &r, ends, &writes);
    if (s->op == OP_STOP) {
        if (ends) {                     /* what is buffered is lost */
            ufsd_cg_discard(&g_disk);
            ufsd_bc_discard(&g_disk);
            drop_disk();
        }
        look_at_clean_mark(done);
        if (!mount_vol()) {
            CHECK(0, "the volume is mounted again");
            return 0;
        }
    }
    if (!after_request(ends && s->op != OP_STOP, done)) return 0;
    if (!g_hit) t->writes = writes;
    if (!g_hit && makes_a_name(s)) {
        UFSD_DINODE d;

        CHECK(inode_of(r.ufs, "/w/p", &d) == 0 && d.addr[0] != r.parent_blk,
              "the directory moved to take the name");
    }
    ufsfree(&r.ufs);

    len = take_and_check(t, done, &errors);
    check_names(UFSD_ROOT_INO, 0U);

    ufs = look_at_files(t, len, r.victim);
    if (!ufs) return 0;
    if (subject_is_bad(s, ufs)) t->first_bad++;
    ufsfree(&ufs);
    server_stops();
    if (g_bad_names != 0U) g_bad_runs++;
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
    g_bad_runs = 0U;
    g_false_clean  = 0U;
    g_kept_unclean = 0U;
    for (g_kind = 0; g_kind < F_KINDS; g_kind++) {
        for (g_nth = 1U; g_nth < 100U; g_nth++)
            if (!one_run(s, m, ends, &t)) break;
        n[g_kind] = g_nth - 1U;
    }

    snprintf(how, sizeof how, "%s, %s, the server %s", s->name, m->name,
             ends ? "ends" : "goes on");
    report_runs(how, n, &t);
    snprintf(msg, sizeof msg, "%s: every name leads to an inode in use, the "
             "removed one unchanged (%u runs)", how, g_bad_runs);
    CHECK_EQ(g_bad_runs, 0U, msg);
    snprintf(msg, sizeof msg, "%s: writes and allocations were failed", how);
    CHECK(n[F_WRITE] > 0U && n[F_TORN] > 0U && n[F_STUCK] > 0U
          && t.failed > 0U && (!m->cold || n[F_READ] > 0U), msg);
    if (s->op != OP_STOP) return;
    snprintf(msg, sizeof msg, "%s: a disk that says clean has no finding", how);
    CHECK_EQ(g_false_clean, 0U, msg);
    snprintf(msg, sizeof msg, "%s: a failed close left it not clean", how);
    CHECK(g_kept_unclean > 0U, msg);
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
    (void)one_run(s, &g_mode[0], 1, &t);
    printf("  block writes, %s: %u\n", s->name, t.writes);
    snprintf(msg, sizeof msg, "%s: at most %u block writes", s->name,
             s->max_writes);
    CHECK(t.writes != 0U && t.writes <= s->max_writes, msg);
}

/* ---- images the server before #481 left ---------------------------------- */

/* The order of the server before #481: the name goes, the blocks and the inode
** are freed, all in storage, and the sync writes the groups first.  It ends
** after the groups (lose_name 0), or writes the inode record too and not the
** directory (lose_name 1).  Then UFSFSCK REPAIR.
**
** After the groups the name, the inode and its direct and single indirect
** blocks are there again.  The blocks of a double indirect tree are not: the
** old walk wrote its node without them at once.  A name whose inode is zeroed
** UFSFSCK reports and leaves; REMOVE takes it away. */
static void
old_damage(const SCEN *s, int lose_name)
{
    UFSFSCK_RES res;
    UFSD_DINODE d;
    UFSD_DINODE w;
    UFSDLIST    st;
    RUN         r;
    char        msg[220];
    unsigned    ino;
    int         rc;

    memcpy(g_img, g_snap, (size_t)NREC * BSZ);
    g_bc_max = 0U;
    if (!mount_vol() || !prepare(s, &r)
        || inode_of(r.ufs, "/w", &w) != 0
        || ufs_stat(r.ufs, "/w", &st) != UFSD_RC_OK
        || ufsd_fs_ino_read(&g_disk, g_watch_ino, &d) != UFSD_RC_OK) {
        CHECK(0, "the file to damage is set up");
        return;
    }
    ino = g_watch_ino;
    CHECK(ufsd_fs_dir_remove(&g_disk, st.inode_number, "a") == UFSD_RC_OK
          && ufsd_fs_bmap_free_all(&g_disk, &d) == UFSD_RC_OK
          && ufsd_f2_ino_free(&g_disk, ino, s->op == OP_RMDIR) == UFSD_RC_OK,
          "removed as before #481");
    if (lose_name) {
        g_fail_wrec = w.addr[0] / (BSZ / 1024U);
        CHECK(ufsd_fs_sync(&g_disk) != UFSD_RC_OK, "the directory is not "
              "written");
        g_fail_wrec = 0U;
    } else {
        CHECK(ufsd_cg_flush(&g_disk) == UFSD_RC_OK, "the groups are written");
    }
    ufsfree(&r.ufs);
    server_ends();

    g_bad_names = 0U;
    check_names(UFSD_ROOT_INO, 0U);
    CHECK(g_bad_names != 0U, "a name leads to a free inode");

    printf("  %s, the server ends %s:\n", s->name,
           lose_name ? "before the directory is written"
                     : "after the groups");
    rc = ufsfsck_run(&g_io, NREC, BSZ, UFSFSCK_REPAIR, 0U, img_msg, msg, &res);
    snprintf(msg, sizeof msg, "%s: UFSFSCK REPAIR %s", s->name,
             lose_name ? "leaves the name of a free inode"
                       : "repairs everything");
    CHECK_EQ(rc, lose_name ? UFSFSCK_RC_LEFT : UFSFSCK_RC_FIXED, msg);
    CHECK_EQ(res.kind[UFSFSCK_K_ENTRY], lose_name ? 1U : 0U, msg);

    if (!mount_vol()) {
        CHECK(0, "the repaired volume is mounted");
        return;
    }
    r.ufs = ufsnew();
    CHECK(ufs_stat(r.ufs, "/w/a", &st) == UFSD_RC_OK, msg);
    if (!lose_name) {
        g_bad_names = 0U;
        check_names(UFSD_ROOT_INO, 0U);
        CHECK_EQ(g_bad_names, 0U, "what has a name is as it was");
        if (s->far_lbn == 0U) {
            CHECK_EQ(subject_is_bad(s, r.ufs), 0, "and holds its data");
        } else {
            CHECK_EQ(image_block(ino, s->far_lbn), 0U, "the block of the "
                     "double indirect tree is a hole");
            CHECK(image_block(ino, 0U) != 0U, "the direct block is there");
        }
    } else {
        CHECK_EQ(ufs_remove(r.ufs, "/w/a"), UFSD_RC_CORRUPT, msg);
        CHECK(ufs_stat(r.ufs, "/w/a", &st) != UFSD_RC_OK,
              "REMOVE takes the name away");
    }
    ufsfree(&r.ufs);
    server_stops();
    g_chk_quiet = 0;
    CHECK_EQ(check_image("after REPAIR"), 0U, "nothing is left");
    CHECK_EQ(fsck_leaves(), 0U, "nor for UFSFSCK");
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
    for (unsigned i = 0; i < NSCEN; i++)
        if (g_scen[i].op == OP_REMOVE || g_scen[i].op == OP_RMDIR) {
            old_damage(&g_scen[i], 0);
            old_damage(&g_scen[i], 1);
        }
    free(g_snap);
    free(g_img);
    return mbt_test_summary("TSTUFSUN");
}
