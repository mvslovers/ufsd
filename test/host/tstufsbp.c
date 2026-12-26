/* TSTUFSBP - a write follows only a block pointer that names data (#555)
**
** A write into a block that a file already has goes to the place the pointer
** of the inode, or of an indirect block, names.  On a damaged disk that can be
** the superblock, a group block, an inode table, the summary area or a place
** past the end.  Each case of this test damages one pointer of an open file
** and sends one request that writes through it:
**
**   - direct, single and double indirect: the pointer to each indirect block
**     and the data pointer (the triple indirect blocks start behind what a
**     32-bit size reaches);
**   - a short last block: written in place, grown, and grown by a write
**     behind the end;
**   - from the last block to a block behind it, by a write or a longer
**     FTRUNCATE: a direct pointer, and a pointer below a good root;
**   - FTRUNCATE to a shorter size, which zeroes the rest of the block that
**     holds the new end and writes the indirect blocks that stay;
**   - a directory that takes one more name.
**
** The request must end with UFSD_RC_CORRUPT, the named place must neither be
** read nor written, and the disk must be as it was: nothing is allocated for
** the block.  Undamaged disks are written as before, also into the blocks a
** group has before its copy of the superblock.
**
** Runs on the host only, over the RAM volume of ufsvol.h.
*/

#include "ufsvol.h"

#define NREC      2048U                 /* 8 MB, groups of 1 MB            */
#define NDIR      UFSD_F2_NDADDR
#define NPTR      (BSZ / 4U)
#define LBN_SGL   NDIR                  /* first block of the single tree  */
#define LBN_DBL   (NDIR + NPTR)         /* first block of the double tree  */

/* ---- the named place ----------------------------------------------------- */

enum { T_SB, T_CG, T_ITAB, T_CSUM, T_END, T_FAR, T_KINDS };

static const char *const g_target_name[T_KINDS] = {
    "superblock", "group block", "inode table", "summary area",
    "first fragment past the end", "far past the end"
};

/* A fragment address that is not in the data area.  Group block and inode
** table are those of the last group, which no request has a reason to read. */
static unsigned
target_frag(int kind)
{
    const UFSD_F2 *f = g_disk.f2;
    SBI            s;
    unsigned       last;

    read_sb(&s);
    last = cgstart_of(&s, s.ncg - 1U);
    switch (kind) {
    case T_SB:   return F2_SB_AT / 1024U;
    case T_CG:   return last + s.cblkno;
    case T_ITAB: return last + s.iblkno;
    case T_CSUM: return f->csaddr;
    case T_END:  return f->size;
    default:     return 0x04000008U;
    }
}

static unsigned g_t_rec;                /* its record, ~0: none            */
static unsigned g_t_reads;
static unsigned g_t_writes;

static int
spy_read(unsigned sector)
{
    if (sector == g_t_rec) g_t_reads++;
    return 0;
}

static int
spy_write(unsigned sector, const void *buf)
{
    (void)buf;
    if (sector == g_t_rec) g_t_writes++;
    return 0;
}

/* ---- requests ------------------------------------------------------------ */

static void
seek_fd(int fd, unsigned pos)
{
    g_gfiles[g_sess.fd_table[fd].gfile_idx].position = pos;
}

/* One FWRITE of len bytes at pos; the rc, the count in *written. */
static int
write_at(int fd, unsigned pos, unsigned len, unsigned *written)
{
    unsigned char data[BSZ];

    fill(data, len, 7, (int)(pos / BSZ) + 1);
    seek_fd(fd, pos);
    return srv_write(fd, data, len, written);
}

static int
put_at(int fd, unsigned pos, unsigned len)
{
    unsigned w = 0;

    return write_at(fd, pos, len, &w) == UFSD_RC_OK && w == len;
}

static int
trunc_to(int fd, unsigned length)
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

/* FOPEN for write of a name that is new: the rc. */
static int
create_rc(const char *path)
{
    UFSCALL u;

    memset(&u, 0, sizeof u);
    u.func = UFSREQ_FOPEN;
    u.token = TOKEN;
    *(unsigned *)u.data = UFSD_OPEN_WRITE;
    strcpy(u.data + 4, path);
    u.data_len = 4U + (unsigned)strlen(path) + 1U;
    serve(&u);
    return u.rc;
}

/* ---- where a pointer lies on the disk ------------------------------------ */

static unsigned
ino_no(UFS *ufs, const char *path)
{
    UFSDLIST st;

    memset(&st, 0, sizeof st);
    CHECK(ufs_stat(ufs, path, &st) == UFSD_RC_OK, "stat of the victim");
    return st.inode_number;
}

/* Pointer i of the inode (0..11 direct, 12..14 the roots). */
static unsigned char *
di_ptr(unsigned ino, unsigned i)
{
    unsigned rec;
    unsigned off;

    f2_ino_at(g_disk.f2, BSZ, ino, &rec, &off);
    return g_img + (size_t)rec * BSZ + off + DI_DB + 4U * i;
}

/* Pointer i of the indirect block the pointer at p names. */
static unsigned char *
ind_ptr(const unsigned char *p, unsigned i)
{
    return rec_at(f2_get32(p)) + 4U * i;
}

/* The pointers on the way to block lbn: the inode's, then one per level.
** Returns how many there are. */
static unsigned
path_of(unsigned ino, unsigned lbn, unsigned char **p)
{
    if (lbn < NDIR) {
        p[0] = di_ptr(ino, lbn);
        return 1U;
    }
    if (lbn < LBN_DBL) {
        p[0] = di_ptr(ino, NDIR);
        p[1] = ind_ptr(p[0], lbn - LBN_SGL);
        return 2U;
    }
    p[0] = di_ptr(ino, NDIR + 1U);
    p[1] = ind_ptr(p[0], (lbn - LBN_DBL) / NPTR);
    p[2] = ind_ptr(p[1], (lbn - LBN_DBL) % NPTR);
    return 3U;
}

/* ---- damage and judge ---------------------------------------------------- */

static unsigned char *g_snap;
static unsigned       g_free;

/* Everything is written, then the pointer at p is set to `frag`, the block
** buffer forgets what it holds and the disk as it is now is kept. */
static void
damage(unsigned char *p, unsigned frag)
{
    CHECK(ufsd_fs_sync(&g_disk) == UFSD_RC_OK, "sync before the damage");
    f2_put32(p, frag);
    ufsd_bc_discard(&g_disk);

    memcpy(g_snap, g_img, (size_t)NREC * BSZ);
    g_free     = free_frags();
    g_t_rec    = frag / 4U < NREC ? frag / 4U : ~0U;
    g_t_reads  = 0U;
    g_t_writes = 0U;
    g_rfail    = spy_read;
    g_wfail    = spy_write;
}

static void
check_msg(int ok, const char *what, const char *label)
{
    char msg[200];

    snprintf(msg, sizeof msg, "%s: %s", label, what);
    CHECK(ok, msg);
}

static void
check_rc(int rc, const char *label)
{
    char msg[200];

    snprintf(msg, sizeof msg, "%s: the request ends with CORRUPT", label);
    CHECK_EQ(rc, UFSD_RC_CORRUPT, msg);
}

/* After the request. */
static void
check_untouched(const char *label)
{
    CHECK(ufsd_fs_sync(&g_disk) == UFSD_RC_OK, "sync after the request");
    check_msg(g_t_writes == 0U, "nothing is written to the named place", label);
    check_msg(g_t_reads == 0U, "the named place is not read", label);
    check_msg(memcmp(g_img, g_snap, (size_t)NREC * BSZ) == 0,
              "the disk is as it was", label);
    check_msg(free_frags() == g_free, "nothing is allocated", label);
}

/* ---- the cases ----------------------------------------------------------- */

/* A file /w/a with block 0, 1, the first of the single tree and the first of
** the double tree; the rest is holes. */
static int
make_sparse(UFS **ufs, int *fd, unsigned *ino)
{
    *ufs = start_work(NREC);
    if (!*ufs) return 0;
    *fd = srv_open("/w/a");
    if (*fd < 0) return 0;
    if (!put_at(*fd, 0U, BSZ) || !put_at(*fd, BSZ, BSZ)
        || !put_at(*fd, LBN_SGL * BSZ, BSZ)
        || !put_at(*fd, LBN_DBL * BSZ, BSZ))
        return 0;
    *ino = ino_no(*ufs, "/w/a");
    return 1;
}

typedef struct wcase {
    const char *name;
    unsigned    lbn;            /* the block the request writes            */
    unsigned    way;            /* a block that has the same pointers      */
    unsigned    level;          /* which pointer of the way is damaged     */
} WCASE;

static const WCASE g_case[] = {
    { "direct pointer",                  0U,           0U,      0U },
    { "single indirect root",            LBN_SGL,      LBN_SGL, 0U },
    { "data pointer, single indirect",   LBN_SGL,      LBN_SGL, 1U },
    { "hole below the single root",      LBN_SGL + 9U, LBN_SGL, 0U },
    { "double indirect root",            LBN_DBL,      LBN_DBL, 0U },
    { "second level, double indirect",   LBN_DBL,      LBN_DBL, 1U },
    { "data pointer, double indirect",   LBN_DBL,      LBN_DBL, 2U },
    { "hole below the second level",     LBN_DBL + 9U, LBN_DBL, 1U },
};

static void
run_write_case(const WCASE *c, int target)
{
    UFS           *ufs;
    int            fd;
    unsigned       ino;
    unsigned       w = 0;
    unsigned char *p[3];
    char           label[120];
    int            rc;

    snprintf(label, sizeof label, "%s names the %s", c->name,
             g_target_name[target]);
    if (!make_sparse(&ufs, &fd, &ino)) {
        check_msg(0, "the file is made", label);
        return;
    }
    (void)path_of(ino, c->way, p);
    damage(p[c->level], target_frag(target));

    rc = write_at(fd, c->lbn * BSZ, 64U, &w);
    check_rc(rc, label);
    check_msg(w == 0U, "no byte is reported as written", label);
    check_untouched(label);

    srv_close(fd);
    ufsfree(&ufs);
    server_stops();
}

/* The first block of the request is good, the second is not. */
static void
run_second_block(void)
{
    UFS           *ufs;
    int            fd;
    unsigned       ino;
    unsigned       w = 0;
    unsigned char  data[200];
    unsigned char *p[3];
    unsigned       frag;
    const char    *label = "the second block of a request is damaged";
    int            rc;

    if (!make_sparse(&ufs, &fd, &ino)) {
        check_msg(0, "the file is made", label);
        return;
    }
    (void)path_of(ino, 1U, p);
    frag = target_frag(T_ITAB);
    damage(p[0], frag);

    /* 200 bytes across the boundary of block 0 and block 1 */
    fill(data, sizeof data, 7, 99);
    seek_fd(fd, BSZ - 100U);
    rc = srv_write(fd, data, sizeof data, &w);
    check_rc(rc, label);
    CHECK_EQ(w, 100U, "the bytes of the first block are written");
    check_msg(g_t_writes == 0U && g_t_reads == 0U,
              "the named place is not touched", label);
    check_msg(free_frags() == g_free, "nothing is allocated", label);

    srv_close(fd);
    ufsfree(&ufs);
    server_stops();
}

/* ---- the short last block ------------------------------------------------ */

enum { S_INSIDE, S_GROW, S_BEHIND, S_KINDS };

static const char *const g_short_name[S_KINDS] = {
    "append inside the short last block",
    "append that grows the short last block",
    "write behind the end of a short last block"
};

/* 1000 bytes: one fragment. */
static int
make_short(UFS **ufs, int *fd, unsigned *ino)
{
    *ufs = start_work(NREC);
    if (!*ufs) return 0;
    *fd = srv_open("/w/a");
    if (*fd < 0 || !put_at(*fd, 0U, 1000U)) return 0;
    *ino = ino_no(*ufs, "/w/a");
    return 1;
}

static void
run_short_case(int kind, int target)
{
    UFS     *ufs;
    int      fd;
    unsigned ino;
    unsigned w = 0;
    char     label[120];
    int      rc;

    snprintf(label, sizeof label, "%s, pointer names the %s",
             g_short_name[kind], g_target_name[target]);
    if (!make_short(&ufs, &fd, &ino)) {
        check_msg(0, "the file is made", label);
        return;
    }
    damage(di_ptr(ino, 0U), target_frag(target));

    if (kind == S_INSIDE)      rc = write_at(fd, 1000U, 20U, &w);
    else if (kind == S_GROW)   rc = write_at(fd, 1000U, 2000U, &w);
    else                       rc = write_at(fd, 3U * BSZ, 500U, &w);
    check_rc(rc, label);
    check_msg(w == 0U, "no byte is reported as written", label);
    check_untouched(label);

    srv_close(fd);
    ufsfree(&ufs);
    server_stops();
}

/* A run of two fragments (2000 bytes) that starts on the last fragment of a
** block of data ends in the next one. */
static void
run_crossing(void)
{
    UFS        *ufs;
    int         fd;
    unsigned    ino;
    unsigned    w = 0;
    SBI         s;
    const char *label = "a short last block that crosses a block boundary";
    int         rc;

    ufs = start_work(NREC);
    fd  = ufs ? srv_open("/w/a") : -1;
    if (fd < 0 || !put_at(fd, 0U, 2000U)) {
        check_msg(0, "the file is made", label);
        return;
    }
    ino = ino_no(ufs, "/w/a");
    read_sb(&s);
    damage(di_ptr(ino, 0U),
           cgstart_of(&s, s.ncg - 1U) + s.dblkno + 2U * s.frag - 1U);
    g_t_rec = ~0U;              /* the block itself is data */

    rc = write_at(fd, 100U, 20U, &w);
    check_rc(rc, label);
    check_msg(w == 0U, "no byte is reported as written", label);
    check_untouched(label);

    srv_close(fd);
    ufsfree(&ufs);
    server_stops();
}

/* A file with a short last direct block has no indirect tree, so a root that
** is set is damage.  The write behind the end must not grow the last block
** before it sees that. */
static void
run_behind_into_tree(void)
{
    UFS        *ufs;
    int         fd;
    unsigned    ino;
    unsigned    w = 0;
    const char *label = "write from a short last block into a damaged tree";
    int         rc;

    if (!make_short(&ufs, &fd, &ino)) {
        check_msg(0, "the file is made", label);
        return;
    }
    damage(di_ptr(ino, NDIR), target_frag(T_ITAB));

    rc = write_at(fd, LBN_SGL * BSZ, 64U, &w);
    check_rc(rc, label);
    check_msg(w == 0U, "no byte is reported as written", label);
    check_untouched(label);

    srv_close(fd);
    ufsfree(&ufs);
    server_stops();
}

/* ---- from the last block to one behind it -------------------------------- */

/* The last block of /w/a has 1000 bytes (a run of one fragment, which grows
** first) or 3500 (a whole block, where only the size moves). */
static const unsigned g_tail_size[] = { 1000U, 3500U };

enum { B_WRITE, B_TRUNC, B_KINDS };

static const char *const g_behind_name[B_KINDS] = { "write", "longer FTRUNCATE" };

/* One request for block lbn, which lies behind the last one. */
static void
behind_request(int kind, int fd, unsigned lbn, const char *label)
{
    unsigned w = 0;

    if (kind == B_WRITE) {
        check_rc(write_at(fd, lbn * BSZ, 500U, &w), label);
        check_msg(w == 0U, "no byte is reported as written", label);
    } else {
        check_rc(trunc_to(fd, lbn * BSZ + 500U), label);
    }
    check_untouched(label);
}

/* A direct pointer is set behind the last block. */
static void
run_behind_direct(int kind, unsigned size, int target)
{
    UFS     *ufs;
    int      fd;
    unsigned ino;
    char     label[120];

    snprintf(label, sizeof label, "%s from %u bytes, direct pointer 3 names "
             "the %s", g_behind_name[kind], size, g_target_name[target]);
    ufs = start_work(NREC);
    fd  = ufs ? srv_open("/w/a") : -1;
    if (fd < 0 || !put_at(fd, 0U, size)) {
        check_msg(0, "the file is made", label);
        return;
    }
    ino = ino_no(ufs, "/w/a");
    damage(di_ptr(ino, 3U), target_frag(target));
    behind_request(kind, fd, 3U, label);

    srv_close(fd);
    ufsfree(&ufs);
    server_stops();
}

/* The root is good and the pointer at `level` below it is not: /w/a gets the
** tree of a second file, in which that pointer is damaged. */
static void
run_behind_below(const WCASE *c, int kind, unsigned size, int target)
{
    UFS           *ufs;
    int            fd;
    int            other;
    unsigned       ino;
    unsigned       oino;
    unsigned       root;
    unsigned char *p[3];
    char           label[160];

    snprintf(label, sizeof label, "%s from %u bytes below a good root, %s "
             "names the %s", g_behind_name[kind], size, c->name,
             g_target_name[target]);
    ufs = start_work(NREC);
    fd    = ufs ? srv_open("/w/a") : -1;
    other = ufs ? srv_open("/w/b") : -1;
    if (fd < 0 || other < 0 || !put_at(fd, 0U, size)
        || !put_at(other, c->way * BSZ, BSZ)) {
        check_msg(0, "the files are made", label);
        return;
    }
    ino  = ino_no(ufs, "/w/a");
    oino = ino_no(ufs, "/w/b");
    root = c->way < LBN_DBL ? NDIR : NDIR + 1U;

    CHECK(ufsd_fs_sync(&g_disk) == UFSD_RC_OK, "sync before the tree");
    f2_put32(di_ptr(ino, root), f2_get32(di_ptr(oino, root)));
    ufsd_bc_discard(&g_disk);
    (void)path_of(ino, c->way, p);
    damage(p[c->level], target_frag(target));
    behind_request(kind, fd, c->lbn, label);

    srv_close(other);
    srv_close(fd);
    ufsfree(&ufs);
    server_stops();
}

/* One kind of request and one size: the direct pointer, then every pointer
** below a root (level 0 is the root itself, which stays good here). */
static void
run_behind(int kind, unsigned size, int target)
{
    run_behind_direct(kind, size, target);
    for (unsigned i = 0U; i < sizeof g_case / sizeof g_case[0]; i++)
        if (g_case[i].level != 0U)
            run_behind_below(&g_case[i], kind, size, target);
}

/* ---- FTRUNCATE ----------------------------------------------------------- */

/* The pointer at `level` on the way to block lbn is damaged, the file is cut
** to `length` bytes. */
static void
run_trunc(const char *name, unsigned lbn, unsigned level, unsigned length,
          int target)
{
    UFS           *ufs;
    int            fd;
    unsigned       ino;
    unsigned char *p[3];
    char           label[120];
    int            rc;

    snprintf(label, sizeof label, "FTRUNCATE, %s names the %s", name,
             g_target_name[target]);
    if (!make_sparse(&ufs, &fd, &ino)) {
        check_msg(0, "the file is made", label);
        return;
    }
    (void)path_of(ino, lbn, p);
    damage(p[level], target_frag(target));

    rc = trunc_to(fd, length);
    check_rc(rc, label);
    check_untouched(label);

    srv_close(fd);
    ufsfree(&ufs);
    server_stops();
}

/* ---- a directory --------------------------------------------------------- */

/* The one block of the directory /w/d is damaged; a name is added. */
static void
run_dir(int target)
{
    UFS     *ufs;
    unsigned ino;
    char     label[120];
    int      rc;

    snprintf(label, sizeof label, "new name, directory pointer names the %s",
             g_target_name[target]);
    ufs = start_work(NREC);
    if (!ufs || ufs_mkdir(ufs, "/w/d") != UFSD_RC_OK) {
        check_msg(0, "the directory is made", label);
        return;
    }
    ino = ino_no(ufs, "/w/d");
    damage(di_ptr(ino, 0U), target_frag(target));

    rc = create_rc("/w/d/new");
    check_rc(rc, label);
    CHECK(ufsd_fs_sync(&g_disk) == UFSD_RC_OK, "sync after the request");
    check_msg(g_t_writes == 0U, "nothing is written to the named place", label);
    /* the lookup before the create reads the directory, and the inode it
    ** took and gave back has a new generation: the named place and the free
    ** space are what must be as before */
    if (g_t_rec != ~0U)
        check_msg(memcmp(g_img + (size_t)g_t_rec * BSZ,
                         g_snap + (size_t)g_t_rec * BSZ, BSZ) == 0,
                  "the named block is as it was", label);
    check_msg(free_frags() == g_free, "nothing is allocated", label);

    ufsfree(&ufs);
    server_stops();
}

/* ---- undamaged disks ----------------------------------------------------- */

/* Every case of g_case on a good disk. */
static void
run_good(void)
{
    UFS     *ufs;
    int      fd;
    unsigned ino;
    unsigned ok = 1U;

    if (!make_sparse(&ufs, &fd, &ino)) {
        CHECK(0, "good disk: the file is made");
        return;
    }
    for (unsigned i = 0U; i < sizeof g_case / sizeof g_case[0]; i++)
        if (!put_at(fd, g_case[i].lbn * BSZ, 64U)) ok = 0U;
    CHECK(ok, "good disk: existing blocks and holes are written");
    CHECK_EQ(trunc_to(fd, LBN_DBL * BSZ + 100U), UFSD_RC_OK,
             "good disk: FTRUNCATE inside a block of the double tree");
    CHECK_EQ(trunc_to(fd, LBN_SGL * BSZ + 100U), UFSD_RC_OK,
             "good disk: FTRUNCATE inside a block of the single tree");
    CHECK_EQ(trunc_to(fd, 100U), UFSD_RC_OK,
             "good disk: FTRUNCATE inside block 0");
    CHECK(put_at(fd, 100U, 2000U), "good disk: the short last block grows");
    CHECK(put_at(fd, 3U * BSZ, 500U), "good disk: write behind the end");
    srv_close(fd);
    (void)audit_image("good disk");
    ufsfree(&ufs);
    unmount_vol();
}

/* A file that fills the volume, rewritten in place: among its blocks are
** those a group has before its copy of the superblock, and the ones at the
** end of the last group. */
static void
run_good_full(void)
{
    UFS        *ufs;
    int         fd;
    UFSD_DINODE d;
    UFSD_BMWALK wk;
    SBI         s;
    unsigned    blocks = 0U;
    unsigned    lbn;
    unsigned    phys;
    unsigned    before_copy = 0U;
    unsigned    ok = 1U;

    ufs = start_work(512U);
    fd  = ufs ? srv_open("/w/a") : -1;
    if (fd < 0) {
        CHECK(0, "full disk: the file is made");
        return;
    }
    while (put_at(fd, blocks * BSZ, BSZ)) blocks++;
    CHECK(blocks > 300U, "full disk: the volume is filled");

    for (lbn = 0U; lbn < blocks; lbn++)
        if (!put_at(fd, lbn * BSZ, BSZ)) ok = 0U;
    CHECK(ok, "full disk: every block is written again");

    read_sb(&s);
    CHECK(inode_of(ufs, "/w/a", &d) == 0, "full disk: the inode");
    ufsd_bmap_init(&wk, &g_disk, &d);
    for (lbn = 0U; lbn < blocks; lbn++) {
        if (ufsd_f2_bmap_get(&wk, lbn, &phys) != UFSD_RC_OK) continue;
        if (phys >= s.fpg
            && phys < cgstart_of(&s, phys / s.fpg) + img32(F2_SB_AT + SB_SBLKNO))
            before_copy++;
    }
    ufsd_bmap_end(&wk);
    CHECK(before_copy > 0U,
          "full disk: a block before a superblock copy was among them");
    srv_close(fd);
    (void)audit_image("full disk");
    ufsfree(&ufs);
    unmount_vol();
}

int
main(void)
{
    unsigned i;
    int      t;

    g_snap = (unsigned char *)malloc((size_t)NREC * BSZ);
    if (!g_snap) return 1;

    run_good();
    run_good_full();

    for (i = 0U; i < sizeof g_case / sizeof g_case[0]; i++)
        for (t = 0; t < T_KINDS; t++)
            run_write_case(&g_case[i], t);
    run_second_block();

    for (i = 0U; i < S_KINDS; i++)
        for (t = 0; t < T_KINDS; t++)
            run_short_case((int)i, t);
    run_crossing();
    run_behind_into_tree();

    for (i = 0U; i < 2U * B_KINDS * T_KINDS; i++)
        run_behind((int)(i / T_KINDS % B_KINDS),
                   g_tail_size[i / T_KINDS / B_KINDS], (int)(i % T_KINDS));

    for (t = 0; t < T_KINDS; t++) {
        run_trunc("direct pointer", 0U, 0U, 100U, t);
        run_trunc("data pointer, single indirect", LBN_SGL, 1U,
                  LBN_SGL * BSZ + 100U, t);
        run_trunc("data pointer, double indirect", LBN_DBL, 2U,
                  LBN_DBL * BSZ + 100U, t);
        /* the blocks that stay are read and written */
        run_trunc("single indirect root", LBN_SGL, 0U,
                  LBN_SGL * BSZ + 100U, t);
        run_trunc("double indirect root", LBN_DBL, 0U,
                  LBN_DBL * BSZ + 100U, t);
        run_trunc("second level, double indirect", LBN_DBL, 1U,
                  LBN_DBL * BSZ + 100U, t);
        /* the new end is in the last block the single tree reaches: the
        ** double tree goes as a whole, and only the walk to the block that
        ** is zeroed reads the single root */
        run_trunc("single root, end in its last block", LBN_SGL, 0U,
                  (LBN_DBL - 1U) * BSZ + 100U, t);
    }

    /* a pointer past the end makes the lookup before the create fail, which
    ** only reads: not a case here */
    run_dir(T_SB);
    run_dir(T_CG);
    run_dir(T_ITAB);
    run_dir(T_CSUM);

    free(g_snap);
    free(g_img);
    return mbt_test_summary("TSTUFSBP");
}
