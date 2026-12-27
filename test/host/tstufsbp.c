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
** A damaged size is the other thing a new name follows: a full directory
** whose size on disk is no multiple of 512 must not take one more chunk.
** The request ends with UFSD_RC_CORRUPT and takes no inode and no block; with
** its real size the directory grows.
**
** The calls that release blocks (#575) follow: an open for write of a file
** that is there, a remove, a shorter FTRUNCATE (to 0 and to one block), a
** rename onto the file, the last close of a removed one, rmdir and a rename
** onto a directory.  They
** must release no block at all, so that no block is in two files afterwards.
** Where the request empties or removes the file or directory, UFSFSCK with
** REPAIR must leave a disk that CHECK finds clean; FTRUNCATE leaves the disk
** as it was, and UFSFSCK reports the pointer as before.  rmdir and a rename
** onto a directory first read it to see that it is empty: a damaged pointer
** there refuses the request, and nothing changes.
**
** A write request must end with UFSD_RC_CORRUPT, the named place must neither be
** read nor written, and the disk must be as it was: nothing is allocated for
** the block.  Undamaged disks are written as before, also into the blocks a
** group has before its copy of the superblock.
**
** Runs on the host only, over the RAM volume of ufsvol.h.
*/

#include "ufsvol.h"
#include "ufsfsck.h"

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

/* ---- a directory whose size is damaged ----------------------------------- */

#define DIRCHUNK    512U                /* a name lies in one of these       */
#define FULLNAMES   16U                 /* two of 200 bytes fill a chunk     */

static void
set_dir_size(unsigned ino, unsigned size)
{
    CHECK(ufsd_fs_sync(&g_disk) == UFSD_RC_OK, "sync before the size is set");
    f2_put32(di_ptr(ino, 0U) - DI_DB + DI_SIZE_LO, size);
    ufsd_bc_discard(&g_disk);
}

/* /w/d with 8 chunks that have no room for another name of 200 bytes. */
static int
make_full_dir(UFS **ufs, unsigned *ino)
{
    char     path[220];
    UFSDLIST st;
    int      fd;

    *ufs = start_work(NREC);
    if (!*ufs || ufs_mkdir(*ufs, "/w/d") != UFSD_RC_OK) return 0;
    fd = srv_open("/w/s");
    if (fd < 0) return 0;
    srv_close(fd);
    for (unsigned i = 0U; i < FULLNAMES; i++) {
        snprintf(path, sizeof path, "/w/d/%0200u", i);
        if (ufs_link(*ufs, "/w/s", path) != UFSD_RC_OK) return 0;
    }
    memset(&st, 0, sizeof st);
    if (ufs_stat(*ufs, "/w/d", &st) != UFSD_RC_OK || st.filesize != BSZ)
        return 0;
    *ino = st.inode_number;
    return 1;
}

/* A new file (dir == 0) or directory in it, with its size on disk set to
** `size`. */
static void
run_dir_size(unsigned size, int dir)
{
    UFS           *ufs;
    UFSD_DINODE    d;
    UFSDLIST       st;
    SBI            before;
    SBI            after;
    unsigned char  old[BSZ];
    unsigned char *block;
    unsigned       ino;
    unsigned       frags;
    char           path[220];
    char           label[120];
    int            rc;

    snprintf(label, sizeof label, "new %s, directory size %u",
             dir ? "directory" : "file", size);
    snprintf(path, sizeof path, "/w/d/%0200u", FULLNAMES);
    if (!make_full_dir(&ufs, &ino)) {
        check_msg(0, "the full directory is made", label);
        return;
    }
    set_dir_size(ino, size);
    block = rec_at(f2_get32(di_ptr(ino, 0U)));
    memcpy(old, block, BSZ);
    read_sb(&before);
    frags = free_frags();

    rc = dir ? ufs_mkdir(ufs, path) : create_rc(path);
    check_rc(rc, label);
    CHECK(ufsd_fs_sync(&g_disk) == UFSD_RC_OK, "sync after the request");
    check_msg(memcmp(block, old, BSZ) == 0, "the block is as it was", label);
    read_sb(&after);
    check_msg(after.nifree == before.nifree, "no inode stays taken", label);
    check_msg(free_frags() == frags, "no block stays taken", label);

    set_dir_size(ino, BSZ);
    check_msg(ufs_stat(ufs, path, &st) != UFSD_RC_OK, "there is no new name",
              label);
    (void)audit_image(label);

    rc = dir ? ufs_mkdir(ufs, path) : create_rc(path);
    check_msg(rc == UFSD_RC_OK, "with its real size the name is made", label);
    check_msg(inode_of(ufs, "/w/d", &d) == 0 && d.filesize == BSZ + DIRCHUNK,
              "and the directory has grown by one chunk", label);
    (void)audit_image(label);

    ufsfree(&ufs);
    server_stops();
}

/* ---- releasing blocks ---------------------------------------------------- */

static int
io_read(void *arg, unsigned rec, void *buf)
{
    (void)arg;
    if (rec >= g_nrec) return 1;
    memcpy(buf, g_img + (size_t)rec * BSZ, BSZ);
    return 0;
}

static int
io_write(void *arg, unsigned rec, void *buf)
{
    (void)arg;
    if (rec >= g_nrec) return 1;
    memcpy(g_img + (size_t)rec * BSZ, buf, BSZ);
    return 0;
}

static void
no_msg(void *arg, const char *line)
{
    (void)arg;
    if (getenv("BP_SHOW")) printf("      | %s\n", line);
}

/* UFSFSCK on the unmounted image: the return code. */
static int
fsck(unsigned flags)
{
    static const UFSFSCK_IO io = { io_read, io_write, NULL };
    UFSFSCK_RES res;

    return ufsfsck_run(&io, g_nrec, BSZ, flags, 0, no_msg, NULL, &res);
}

enum { R_OPEN, R_REMOVE, R_TRUNC, R_RENAME, R_CLOSE, R_RMDIR, R_RENDIR,
       R_CUT, R_KINDS };

static const char *const g_rel_name[R_KINDS] = {
    "open for write", "remove", "FTRUNCATE to 0", "rename onto the file",
    "last close of a removed file", "rmdir", "rename onto the directory",
    "FTRUNCATE to one block"
};

/* The pointer that is damaged: the way to block `way` of the file, and which
** pointer of it; the triple root (way 0) names a tree the file does not
** have, as does direct pointer 3. */
typedef struct rcase {
    const char *name;
    unsigned    way;
    unsigned    level;
    int         slot;           /* of the inode, or -1: the way            */
} RCASE;

static const RCASE g_rel[] = {
    { "direct pointer 0",               0U,      0U, -1 },
    { "direct pointer 1",               1U,      0U, -1 },
    { "direct pointer behind the end",  0U,      0U,  3 },
    { "single indirect root",           LBN_SGL, 0U, -1 },
    { "data pointer, single indirect",  LBN_SGL, 1U, -1 },
    { "double indirect root",           LBN_DBL, 0U, -1 },
    { "second level, double indirect",  LBN_DBL, 1U, -1 },
    { "data pointer, double indirect",  LBN_DBL, 2U, -1 },
    { "triple indirect root",           0U,      0U,  NDIR + 2 },
};

/* An empty directory has its one block, direct pointer 0; these name what it
** does not have. */
static const RCASE g_reldir[] = {
    { "direct pointer behind the end",  0U,      0U,  3 },
    { "single indirect root",           0U,      0U,  NDIR },
    { "double indirect root",           0U,      0U,  NDIR + 1 },
    { "triple indirect root",           0U,      0U,  NDIR + 2 },
};

/* The request on /w/a, which `fd` has open: the rc. */
static int
release_rc(UFS *ufs, int kind, int fd)
{
    UFSCALL u;

    switch (kind) {
    case R_OPEN:
        return create_rc("/w/a");
    case R_REMOVE:
        return ufs_remove(ufs, "/w/a");
    case R_TRUNC:
        return trunc_to(fd, 0U);
    case R_CUT:
        return trunc_to(fd, BSZ);
    case R_RENAME:
        return ufs_rename(ufs, "/w/c", "/w/a");
    case R_RMDIR:
        return ufs_rmdir(ufs, "/w/d");
    case R_RENDIR:
        return ufs_rename(ufs, "/w/e", "/w/d");
    default:
        memset(&u, 0, sizeof u);
        u.func = UFSREQ_FCLOSE;
        u.token = TOKEN;
        *(unsigned *)u.data = (unsigned)fd;
        u.data_len = 4U;
        serve(&u);
        return u.rc;
    }
}

/* The file stays, open: it is made shorter. */
static int
cuts(int kind)
{
    return kind == R_TRUNC || kind == R_CUT;
}

/* The request gives the inode back and not only its blocks. */
static int
gives_inode(int kind)
{
    return kind == R_REMOVE || kind == R_RENAME || kind == R_CLOSE
           || kind == R_RMDIR || kind == R_RENDIR;
}

static void
add32(unsigned char *p, int n)
{
    f2_put32(p, f2_get32(p) + (unsigned)n);
}

/* The named block after the request.  Where the inode was given back, a sync
** writes the totals of the superblock and the summary of its group: one more
** free inode, and one directory less, is all that may differ there. */
static int
named_as_it_was(int kind, int target, unsigned ino)
{
    unsigned char        want[BSZ];
    const unsigned char *is  = g_img + (size_t)g_t_rec * BSZ;
    const unsigned char *sb  = g_snap + F2_SB_AT;
    int                  dir = kind == R_RMDIR || kind == R_RENDIR;
    unsigned char       *cs;

    memcpy(want, g_snap + (size_t)g_t_rec * BSZ, BSZ);
    if (gives_inode(kind) && target == T_SB) {
        cs = want + F2_SB_AT % BSZ;
        add32(cs + SB_CSTOTAL + 8U, 1);
        if (dir) add32(cs + SB_CSTOTAL, -1);
        if (sb[SB_OLD_FLAGS] & 0x80) {          /* the low words */
            add32(cs + SB_CSTOTAL64 + 20U, 1);
            if (dir) add32(cs + SB_CSTOTAL64 + 4U, -1);
        }
    }
    if (gives_inode(kind) && target == T_CSUM) {
        cs = want + (g_disk.f2->csaddr % (BSZ / 1024U)) * 1024U
             + ino / f2_get32(sb + SB_IPG) * 16U;
        add32(cs + 8U, 1);
        if (dir) add32(cs, -1);
    }
    return memcmp(is, want, BSZ) == 0;
}

/* The files of a request: /w/a for one on a file, the empty directory /w/d
** for one on a directory, and what a rename moves onto them.  `ino` is the
** inode that is damaged, `fd` the open file or -1. */
static int
make_victim(UFS **ufs, int kind, int *fd, unsigned *ino)
{
    int other;

    if (!make_sparse(ufs, fd, ino)) return 0;
    if (kind == R_RENAME) {
        other = srv_open("/w/c");
        if (other < 0 || !put_at(other, 0U, 100U)) return 0;
        srv_close(other);
    }
    /* a file with a name is closed first, so that the request frees */
    if (!cuts(kind) && kind != R_CLOSE) {
        srv_close(*fd);
        *fd = -1;
    }
    if (kind == R_RMDIR || kind == R_RENDIR) {
        if (ufs_mkdir(*ufs, "/w/d") != UFSD_RC_OK) return 0;
        if (kind == R_RENDIR && ufs_mkdir(*ufs, "/w/e") != UFSD_RC_OK)
            return 0;
        *ino = ino_no(*ufs, "/w/d");
    }
    return 1;
}

static void
run_release(const RCASE *c, int kind, int target)
{
    UFS           *ufs;
    int            fd;
    int            other;
    unsigned       ino;
    unsigned       n;
    unsigned char *p[3];
    unsigned char *at;
    char           label[160];

    snprintf(label, sizeof label, "%s, %s names the %s", g_rel_name[kind],
             c->name, g_target_name[target]);
    if (!make_victim(&ufs, kind, &fd, &ino)) {
        check_msg(0, "the files are made", label);
        return;
    }
    if (c->slot >= 0) {
        at = di_ptr(ino, (unsigned)c->slot);
    } else {
        (void)path_of(ino, c->way, p);
        at = p[c->level];
    }
    if (kind == R_CLOSE)
        CHECK(ufs_remove(ufs, "/w/a") == UFSD_RC_OK, "the open file is removed");
    damage(at, target_frag(target));

    check_rc(release_rc(ufs, kind, fd), label);
    CHECK(ufsd_fs_sync(&g_disk) == UFSD_RC_OK, "sync after the request");
    if (cuts(kind))
        check_msg(memcmp(g_img, g_snap, (size_t)NREC * BSZ) == 0,
                  "the disk is as it was", label);
    /* the summary area: a sync reads it to keep the group summaries, and
    ** the totals go to it and to the superblock with the inode */
    if (target != T_CSUM && !(target == T_SB && gives_inode(kind))) {
        check_msg(g_t_writes == 0U, "nothing is written to the named place",
                  label);
        check_msg(g_t_reads == 0U, "the named place is not read", label);
    }
    if (g_t_rec != ~0U)
        check_msg(named_as_it_was(kind, target, ino),
                  "the named block is as it was", label);
    check_msg(free_frags() == g_free, "no block is released", label);

    /* what is written next must not land in a block of the damaged file */
    g_rfail = NULL;
    g_wfail = NULL;
    other = srv_open("/w/b");
    for (n = 0U; other >= 0 && n < 8U; n++)
        if (!put_at(other, n * BSZ, BSZ)) break;
    check_msg(n == 8U, "another file is written", label);
    if (other >= 0) srv_close(other);
    if (cuts(kind)) srv_close(fd);
    ufsfree(&ufs);
    unmount_vol();

    if (cuts(kind)) {           /* the file stays, and so does the pointer */
        CHECK_EQ(fsck(UFSFSCK_REPAIR), UFSFSCK_RC_LEFT, label);
        CHECK_EQ(fsck(0U), UFSFSCK_RC_LEFT, label);
    } else {
        CHECK_EQ(fsck(UFSFSCK_REPAIR), UFSFSCK_RC_FIXED, label);
        CHECK_EQ(fsck(0U), UFSFSCK_RC_CLEAN, label);
    }
}

/* What a shorter FTRUNCATE that ended with 8 leaves, and the way out (#575).
** The size of the file tells the two cases apart.
**
** The old size: the check refused the call, and the pointer is still there.
** Every name of the file is removed, the last with 8, or with 0 while the file
** is open; UFSFSCK with REPAIR then leaves a disk that CHECK finds clean. */
static void
run_way_out(const RCASE *c, int kind, int held, int target)
{
    UFS           *ufs;
    UFSDLIST       st;
    int            fd;
    unsigned       ino;
    unsigned       size;
    unsigned char *p[3];
    unsigned char *at;
    char           label[160];

    snprintf(label, sizeof label, "%s, %s names the %s, then removed%s",
             g_rel_name[kind], c->name, g_target_name[target],
             held ? " while open" : "");
    if (!make_victim(&ufs, kind, &fd, &ino)
        || ufs_link(ufs, "/w/a", "/w/a2") != UFSD_RC_OK) {
        check_msg(0, "the files are made", label);
        return;
    }
    size = (LBN_DBL + 1U) * BSZ;
    if (c->slot >= 0) {
        at = di_ptr(ino, (unsigned)c->slot);
    } else {
        (void)path_of(ino, c->way, p);
        at = p[c->level];
    }
    damage(at, target_frag(target));

    check_rc(release_rc(ufs, kind, fd), label);
    memset(&st, 0, sizeof st);
    CHECK(ufs_stat(ufs, "/w/a", &st) == UFSD_RC_OK, "stat after the refusal");
    check_msg(st.filesize == size, "the file has its old size", label);
    if (!held) srv_close(fd);

    CHECK_EQ(ufs_remove(ufs, "/w/a2"), UFSD_RC_OK, "one of two names goes");
    CHECK_EQ(ufs_remove(ufs, "/w/a"), held ? UFSD_RC_OK : UFSD_RC_CORRUPT,
             label);
    check_msg(ufs_stat(ufs, "/w/a", &st) == UFSD_RC_NOFILE,
              "the name is gone", label);
    if (held) srv_close(fd);
    check_msg(free_frags() == g_free, "no block is released", label);

    g_rfail = NULL;
    g_wfail = NULL;
    ufsfree(&ufs);
    unmount_vol();
    CHECK_EQ(fsck(UFSFSCK_REPAIR), UFSFSCK_RC_FIXED, label);
    CHECK_EQ(fsck(0U), UFSFSCK_RC_CLEAN, label);
}

/* The new size: direct pointer `slot` names a free block, which the check lets
** pass, and the release fails on it after the shorter inode was written.  The
** file stays, REPAIR alone puts the disk right. */
static void
run_cut_free(unsigned slot, unsigned length)
{
    UFS     *ufs;
    UFSDLIST st;
    int      fd;
    int      other;
    unsigned ino;
    unsigned frag;
    char     label[160];

    snprintf(label, sizeof label,
             "FTRUNCATE to %u, direct pointer %u names a free block", length,
             slot);
    if (!make_sparse(&ufs, &fd, &ino)) {
        check_msg(0, "the file is made", label);
        return;
    }
    /* a block that another file had */
    other = srv_open("/w/b");
    if (other < 0 || !put_at(other, 0U, BSZ)) {
        check_msg(0, "the other file is made", label);
        return;
    }
    srv_close(other);
    CHECK(ufsd_fs_sync(&g_disk) == UFSD_RC_OK, "sync before the block is read");
    frag = f2_get32(di_ptr(ino_no(ufs, "/w/b"), 0U));
    CHECK(ufs_remove(ufs, "/w/b") == UFSD_RC_OK, "the other file is removed");
    damage(di_ptr(ino, slot), frag);
    g_rfail = NULL;
    g_wfail = NULL;

    check_rc(trunc_to(fd, length), label);
    memset(&st, 0, sizeof st);
    CHECK(ufs_stat(ufs, "/w/a", &st) == UFSD_RC_OK, "stat after the cut");
    check_msg(st.filesize == length, "the file has the new size", label);
    srv_close(fd);
    ufsfree(&ufs);
    unmount_vol();
    CHECK_EQ(fsck(UFSFSCK_REPAIR), UFSFSCK_RC_FIXED, label);
    CHECK_EQ(fsck(0U), UFSFSCK_RC_CLEAN, label);
}

/* A triple indirect pointer is damage whatever it names: no size reaches it.
** It is refused without walking its tree (#575).  Here it names a block of the
** data area in which every pointer names that block again, so a walk would not
** end in any useful time. */
static void
run_triple(int kind)
{
    UFS           *ufs;
    int            fd;
    unsigned       ino;
    unsigned       frag;
    char           label[160];

    if (kind < 0 || kind >= R_KINDS) return;
    snprintf(label, sizeof label, "%s, triple indirect tree in a circle",
             g_rel_name[kind]);
    if (!make_victim(&ufs, kind, &fd, &ino)) {
        check_msg(0, "the files are made", label);
        return;
    }
    frag = f2_get32(di_ptr(ino_no(ufs, "/w/a"), 1U));
    if (kind == R_CLOSE)
        CHECK(ufs_remove(ufs, "/w/a") == UFSD_RC_OK, "the open file is removed");
    CHECK(ufsd_fs_sync(&g_disk) == UFSD_RC_OK, "sync before the damage");
    for (unsigned i = 0U; i < NPTR; i++) f2_put32(rec_at(frag) + 4U * i, frag);
    damage(di_ptr(ino, NDIR + 2U), frag);

    check_rc(release_rc(ufs, kind, fd), label);
    CHECK(ufsd_fs_sync(&g_disk) == UFSD_RC_OK, "sync after the request");
    check_msg(g_t_reads == 0U, "the tree is not read", label);
    check_msg(g_t_writes == 0U, "nothing is written to the tree", label);
    check_msg(free_frags() == g_free, "no block is released", label);
    if (cuts(kind)) {
        check_msg(memcmp(g_img, g_snap, (size_t)NREC * BSZ) == 0,
                  "the disk is as it was", label);
        srv_close(fd);
    }
    ufsfree(&ufs);
    unmount_vol();
    /* a file that stays keeps the pointer, and UFSFSCK follows it */
    if (!cuts(kind)) {
        CHECK_EQ(fsck(UFSFSCK_REPAIR), UFSFSCK_RC_FIXED, label);
        CHECK_EQ(fsck(0U), UFSFSCK_RC_CLEAN, label);
    }
}

/* The size of /w/a is damaged: direct pointers lie behind the end of the file,
** and so do its indirect trees.  A request that gives the whole file back is
** refused before it releases anything; FTRUNCATE to 0 goes through as it
** always did (#575). */
static void
run_small_size(int kind, unsigned size)
{
    UFS           *ufs;
    int            fd;
    unsigned       ino;
    char           label[160];

    if (kind < 0 || kind >= R_KINDS) return;
    snprintf(label, sizeof label, "%s, the file size is %u", g_rel_name[kind],
             size);
    if (!make_victim(&ufs, kind, &fd, &ino)) {
        check_msg(0, "the files are made", label);
        return;
    }
    if (kind == R_CLOSE)
        CHECK(ufs_remove(ufs, "/w/a") == UFSD_RC_OK, "the open file is removed");
    CHECK(ufsd_fs_sync(&g_disk) == UFSD_RC_OK, "sync before the damage");
    f2_put32(di_ptr(ino, 0U) - DI_DB + DI_SIZE_LO, size);
    ufsd_bc_discard(&g_disk);
    g_free = free_frags();

    if (cuts(kind))
        CHECK_EQ(release_rc(ufs, kind, fd), UFSD_RC_OK, label);
    else
        check_rc(release_rc(ufs, kind, fd), label);
    CHECK(ufsd_fs_sync(&g_disk) == UFSD_RC_OK, "sync after the request");
    if (!cuts(kind))
        check_msg(free_frags() == g_free, "no block is released", label);
    else
        srv_close(fd);
    ufsfree(&ufs);
    unmount_vol();
    CHECK_EQ(fsck(UFSFSCK_REPAIR), UFSFSCK_RC_FIXED, label);
    CHECK_EQ(fsck(0U), UFSFSCK_RC_CLEAN, label);
}

/* A directory whose only name, `links` names of 200 characters after the
** first, lies in its last block; with no name it is empty.  16 of them fill a
** block. */
typedef struct dcase {
    const char *name;
    unsigned    links;          /* names entered before all but the last go */
    unsigned    lbn;            /* the block the last one is in            */
    unsigned    level;          /* which pointer of the way is damaged     */
} DCASE;

static const DCASE g_dir[] = {
    { "direct pointer 0 of an empty directory",   0U,   0U,   0U },
    { "direct pointer 0",                         1U,   0U,   0U },
    { "direct pointer 1",                         17U,  1U,   0U },
    { "single indirect root",                     193U, NDIR, 0U },
    { "data pointer, single indirect",            193U, NDIR, 1U },
};

static int
fill_dir(UFS *ufs, unsigned links)
{
    char     path[220];
    unsigned i;
    int      fd;

    fd = srv_open("/w/s");
    if (fd < 0) return 0;
    srv_close(fd);
    for (i = 0U; i < links; i++) {
        snprintf(path, sizeof path, "/w/d/%0200u", i);
        if (ufs_link(ufs, "/w/s", path) != UFSD_RC_OK) return 0;
    }
    for (i = 0U; i + 1U < links; i++) {
        snprintf(path, sizeof path, "/w/d/%0200u", i);
        if (ufs_remove(ufs, path) != UFSD_RC_OK) return 0;
    }
    return 1;
}

/* A pointer the emptiness check of rmdir and of a rename onto a directory
** follows is damaged (#575): the request is refused and the disk is as it
** was. */
static void
run_refused_dir(const DCASE *c, int kind, int target)
{
    UFS           *ufs;
    int            fd;
    unsigned       ino;
    unsigned char *p[3];
    UFSDLIST       st;
    char           label[160];

    if (kind < 0 || kind >= R_KINDS) return;
    snprintf(label, sizeof label, "%s, %s names the %s", g_rel_name[kind],
             c->name, g_target_name[target]);
    if (!make_victim(&ufs, kind, &fd, &ino) || !fill_dir(ufs, c->links)) {
        check_msg(0, "the directories are made", label);
        return;
    }
    memset(&st, 0, sizeof st);
    CHECK(ufs_stat(ufs, "/w/d", &st) == UFSD_RC_OK
          && (c->links == 0U || (st.filesize - 1U) / BSZ == c->lbn),
          "the name lies in the block the case says");
    (void)path_of(ino, c->lbn, p);
    damage(p[c->level], target_frag(target));
    CHECK_EQ(release_rc(ufs, kind, fd), UFSD_RC_NOTEMPTY, label);
    /* the record of the summary area also holds the first directories, which
    ** the lookup reads */
    if (target == T_CSUM) g_t_reads = 0U;
    check_untouched(label);
    ufsfree(&ufs);
    unmount_vol();
    CHECK_EQ(fsck(UFSFSCK_REPAIR), UFSFSCK_RC_LEFT, label);
    CHECK_EQ(fsck(0U), UFSFSCK_RC_LEFT, label);
}

/* An undamaged directory that once had names in more blocks is still empty. */
static void
run_emptied_dir(int kind)
{
    UFS     *ufs;
    int      fd;
    unsigned ino;
    char     path[220];

    if (kind < 0 || kind >= R_KINDS) return;
    if (!make_victim(&ufs, kind, &fd, &ino) || !fill_dir(ufs, 193U)) {
        CHECK(0, "good disk: the directory is filled");
        return;
    }
    snprintf(path, sizeof path, "/w/d/%0200u", 192U);
    CHECK_EQ(release_rc(ufs, kind, fd), UFSD_RC_NOTEMPTY,
             "good disk: one name keeps the directory");
    CHECK(ufs_remove(ufs, path) == UFSD_RC_OK, "good disk: the last name");
    CHECK_EQ(release_rc(ufs, kind, fd), UFSD_RC_OK, g_rel_name[kind]);
    (void)audit_image("emptied directory");
    ufsfree(&ufs);
    unmount_vol();
}

/* An undamaged file of every shape goes through every request. */
static void
run_release_good(int kind)
{
    UFS     *ufs;
    int      fd;
    unsigned ino;
    unsigned before;
    unsigned held = 0U;         /* fragments still in use afterwards */

    if (kind < 0 || kind >= R_KINDS) return;
    if (kind == R_RENAME) held = 1U;    /* the 100 bytes of the source */
    if (kind == R_CUT) held = 4U;       /* block 0 */

    ufs = start_work(NREC);
    if (!ufs) {
        CHECK(0, "good disk: the volume");
        return;
    }
    before = free_frags();
    ufsfree(&ufs);
    server_stops();
    if (!make_victim(&ufs, kind, &fd, &ino)) {
        CHECK(0, "good disk: the files are made");
        return;
    }
    if (kind == R_CLOSE)
        CHECK(ufs_remove(ufs, "/w/a") == UFSD_RC_OK, "good disk: removed");
    CHECK_EQ(release_rc(ufs, kind, fd), UFSD_RC_OK, g_rel_name[kind]);
    if (cuts(kind)) srv_close(fd);
    if (kind != R_RMDIR && kind != R_RENDIR)    /* a directory stays there */
        CHECK_EQ(free_frags(), before - held,
                 "good disk: every block that was released is free again");
    (void)audit_image(g_rel_name[kind]);
    ufsfree(&ufs);
    unmount_vol();
}

/* The emptiness check of one request that removes a directory. */
static void
run_dir_checks(int kind)
{
    run_emptied_dir(kind);
    for (unsigned j = 0U; j < sizeof g_dir / sizeof g_dir[0]; j++)
        for (int t = 0; t < T_KINDS; t++)
            run_refused_dir(&g_dir[j], kind, t);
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

    for (i = 0U; i < 2U; i++) {
        run_dir_size(4000U, (int)i);
        run_dir_size(3700U, (int)i);
        run_dir_size(100U, (int)i);
    }

    for (i = 0U; i < R_KINDS; i++) {
        int          dir   = i == R_RMDIR || i == R_RENDIR;
        const RCASE *cases = dir ? g_reldir : g_rel;
        unsigned     ncase = dir ? sizeof g_reldir / sizeof g_reldir[0]
                                 : sizeof g_rel / sizeof g_rel[0];

        run_release_good((int)i);
        /* a cut to one block keeps block 0, so its pointer is not released */
        for (unsigned j = i == R_CUT ? 1U : 0U; j < ncase; j++)
            for (t = 0; t < T_KINDS; t++)
                run_release(&cases[j], (int)i, t);
        if (dir) run_dir_checks((int)i);
        /* a cut to one block has no triple tree to drop either */
        run_triple((int)i);
    }

    for (i = 0U; i < sizeof g_rel / sizeof g_rel[0]; i++)
        for (t = 0; t < T_KINDS; t++) {
            run_way_out(&g_rel[i], R_TRUNC, 0, t);
            run_way_out(&g_rel[i], R_TRUNC, 1, t);
        }
    run_cut_free(1U, BSZ);      /* the block goes as a whole */
    run_cut_free(0U, 0U);
    run_cut_free(0U, 100U);     /* only its tail goes: the pointer stays */

    run_small_size(R_OPEN, BSZ);
    run_small_size(R_REMOVE, BSZ);
    run_small_size(R_REMOVE, 0U);
    run_small_size(R_RENAME, BSZ);
    run_small_size(R_CLOSE, BSZ);
    run_small_size(R_TRUNC, BSZ);
    run_small_size(R_OPEN, 100U);
    run_small_size(R_REMOVE, 100U);

    free(g_snap);
    free(g_img);
    return mbt_test_summary("TSTUFSBP");
}
