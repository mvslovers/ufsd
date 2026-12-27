/* TSTUFSIN.C - a removed inode goes back to the pool for good (#130)
**
** Host-only.  do_remove, do_rmdir, do_mkdir and do_fopen are static in
** src/ufsd#fil.c, so this test includes the file whole and drives them
** through ufsd_fil_dispatch().  Below the file layer it keeps the real
** format 2 modules (src/ufsd#u1*.c, the block buffer and the group cache)
** over a RAM volume that ufsfmt_f2_write() formatted, so the inode bitmap, the
** counters of the groups and the inode table are the production code.  Only
** the block device is a stand-in.
**
** The property under test: an inode is free when its bit in the group is
** clear, and then its inode on the disk is zero (mode 0).  Format 1 kept a
** cache of free inode numbers that a removed inode had to be cleared before
** entering, and a scan that refilled it; format 2 has neither: the inode is
** zeroed before its bit is cleared (ufsd_f2_ino_drop), and the
** checker of ufsf2chk.h reads the image back for both.  What is left to show:
**
**   - 100 files, or 100 directories, are made and removed: the free inode
**     count is back at its starting value, every freed inode is zero on the
**     disk, the groups agree with the bitmaps, and the whole pool can be
**     allocated again, one more being refused;
**   - the inode of a removed file or directory is all zero on the disk but for
**     its generation number, which is one higher;
**   - the write of the cleared inode fails: the request says so, the inode on
**     the disk is as it was, and once the device is well the next sync writes
**     it, nothing is lost;
**   - a create (file or directory) that fails for want of space after its inode
**     was taken, on a volume that has no block left, gives the inode back.
**
** The image and the scripts are file statics: this is a test, not an AC(1)
** module.
*/

#include <mbtcheck.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../src/ufsd#fil.c"

#define TOKEN 1U
#include "ufsdf2.h"
#include "ufsrig.h"

#define BSZ   4096U
#define NREC  512U              /* 2 MB: two groups of 1 MB */

static unsigned char *g_img;
static unsigned       g_fail_wrec;      /* ufsd_blk_write fails here (0 = never) */

static UFSD_DISK g_disk;

#include "ufsf2chk.h"

int
ufsd_blk_read(UFSD_DISK *disk, unsigned sector, void *buf)
{
    (void)disk;
    if (sector >= NREC) return UFSD_RC_IO;
    memcpy(buf, g_img + (size_t)sector * BSZ, BSZ);
    return UFSD_RC_OK;
}

int
ufsd_blk_write(UFSD_DISK *disk, unsigned sector, void *buf)
{
    (void)disk;
    if (sector >= NREC || sector == g_fail_wrec) return UFSD_RC_IO;
    memcpy(g_img + (size_t)sector * BSZ, buf, BSZ);
    return UFSD_RC_OK;
}

int  ufsd_mount_child(const UFSD_MOUNTPT *t, unsigned n, int p, unsigned i)
{ (void)t; (void)n; (void)p; (void)i; return -1; }
void wtof(const char *text, ...) { (void)text; }

/* ============================================================
** Fixture
** ============================================================ */

/* A freshly formatted volume, mounted read/write, a session at its root. */
static void
setup(void)
{
    int rc;

    free(g_img);
    g_img = (unsigned char *)calloc(NREC, BSZ);
    g_fail_wrec = 0;
    rc = rig_format2(g_img, NREC, BSZ, 8192U);
    CHECK_EQ(rc, 0, "the volume is formatted");

    memset(&g_disk, 0, sizeof g_disk);
    g_disk.blksize    = BSZ;
    g_disk.flags      = UFSD_DISK_OPEN | UFSD_DISK_ROOT;
    g_disk.format     = (unsigned char)UFSD_FMT_2;
    g_disk.mount_mode = UFSD_MOUNT_RW;
    strcpy(g_disk.mountpath, "/");
    CHECK_EQ(ufsd_fs_mount(&g_disk), UFSD_RC_OK, "the volume is mounted");

    memset(&g_stc, 0, sizeof g_stc);
    g_stc.ndisks   = 1;
    g_stc.disks[0] = &g_disk;
    g_stc.bc_max   = 8U;
    g_stc.cg_max   = 4U;
    g_stc.mountpt[0].pdisk = UFSD_MNT_NOPARENT;
    CHECK_EQ(ufsd_fs_attach(&g_stc, &g_disk), UFSD_RC_OK, "allocator storage");

    rig_session();
    strcpy(g_sess.owner, "1000");
    strcpy(g_sess.group, "100");
}

/* The mount is written and checked, then given back.  want is the answer of
** the close: UFSD_FS_NOTCLEAN when a write or a read has failed since the mount. */
static void
teardown_rc(const char *label, int want)
{
    CHECK_EQ(ufsd_fs_close(&g_disk), want, "the mount is written at close");
    CHECK_EQ(check_image(label), 0U,
             "the groups, summaries and totals agree with the bitmaps and the inodes");
    (void)ufsd_bc_detach(&g_stc, &g_disk);
    (void)ufsd_cg_detach(&g_stc, &g_disk);
    ufsd_f2_umount(&g_disk);
}

static void
teardown(const char *label)
{
    teardown_rc(label, UFSD_RC_OK);
}

/* What is in memory goes to the image. */
static void
settle(void)
{
    CHECK(ufsd_fs_sync(&g_disk) == UFSD_RC_OK, "sync");
}

static int
request(int func, const char *path, unsigned mode, int with_mode)
{
    UFSREQ   req;
    char     resp[UFSREQ_MAX_INLINE + 16];
    unsigned len;
    int      rc;

    memset(&req, 0, sizeof req);
    req.func = (unsigned short)func;
    req.session_token = TOKEN;
    if (with_mode) {
        memcpy(req.data, &mode, 4);
        strcpy(req.data + 4, path);
        req.data_len = 4U + (unsigned)strlen(path) + 1U;
    } else {
        strcpy(req.data, path);
        req.data_len = (unsigned)strlen(path) + 1U;
    }
    rc = ufsd_fil_dispatch(&g_anchor, &g_sess, &req, resp, &len);

    if (func == UFSREQ_FOPEN && rc == UFSD_RC_OK) {
        int fd = *(int *)resp;

        /* close it again, as the client does */
        (void)request(UFSREQ_FCLOSE, "", (unsigned)fd, 1);
    }
    return rc;
}

static int
make_file(const char *name)
{
    return request(UFSREQ_FOPEN, name, UFSD_OPEN_WRITE, 1);
}

static int
make_dir(const char *name)
{
    return request(UFSREQ_MKDIR, name, 0, 0);
}

static unsigned
free_inodes(void)
{
    UFSD_FSSTAT st;

    ufsd_fs_stat(&g_disk, &st);
    return st.ifree;
}

/* The inodes (not 0, 1 and the root) that are free on the disk: mode 0. */
static unsigned
count_free_on_disk(void)
{
    UFSD_DINODE d;
    unsigned    n = 0;
    unsigned    ino;

    for (ino = 3U; ino < g_disk.f2->ncg * g_disk.f2->ipg; ino++)
        if (ufsd_fs_ino_read(&g_disk, ino, &d) == UFSD_RC_OK && d.mode == 0)
            n++;
    return n;
}

/* The 128 bytes of an inode as the image holds them: all zero but the
** generation number, which a cleared inode keeps and raises by one (as in
** BSD, ufsd_f2_ino_write)? */
static int
image_inode_is_zero(unsigned ino)
{
    unsigned rec, off, i;

    f2_ino_at(g_disk.f2, BSZ, ino, &rec, &off);
    for (i = 0; i < DI_INODE_SIZE; i++) {
        if (i >= DI_GEN && i < DI_GEN + 4U) continue;
        if (g_img[(size_t)rec * BSZ + off + i] != 0U) return 0;
    }
    return 1;
}

static unsigned
image_inode_gen(unsigned ino)
{
    unsigned rec, off;

    f2_ino_at(g_disk.f2, BSZ, ino, &rec, &off);
    return f2_get32(g_img + (size_t)rec * BSZ + off + DI_GEN);
}

static void
fill_name(char *out, size_t size, unsigned i)
{
    snprintf(out, size, "/n%u", i);
}

/* ============================================================
** Cases
** ============================================================ */

#define BATCH 100U

static void
cycle(int dirs)
{
    char     path[16];
    unsigned i;

    for (i = 0; i < BATCH; i++) {
        fill_name(path, sizeof path, i);
        (void)(dirs ? make_dir(path) : make_file(path));
    }
    for (i = 0; i < BATCH; i++) {
        fill_name(path, sizeof path, i);
        (void)request(dirs ? UFSREQ_RMDIR : UFSREQ_REMOVE, path, 0, 0);
    }
}

static void
churn(int dirs)
{
    char         path[16];
    unsigned     i, made, gone, again, total;
    UFSD_FSSTAT  st0, st1;
    int          rc;

    setup();
    /* The root directory grows with the names; one round makes it as large as
    ** the next ones need, so what is compared afterwards is the inodes and the
    ** blocks of the objects themselves. */
    cycle(dirs);
    settle();
    total = free_inodes();
    ufsd_fs_stat(&g_disk, &st0);
    CHECK(total > BATCH, "the pool holds more inodes than a batch");

    made = 0;
    for (i = 0; i < BATCH; i++) {
        fill_name(path, sizeof path, i);
        if ((dirs ? make_dir(path) : make_file(path)) == UFSD_RC_OK) made++;
    }
    CHECK_EQ(made, BATCH, "all creates succeed");
    CHECK_EQ(free_inodes(), total - BATCH, "each create took one inode");

    gone = 0;
    for (i = 0; i < BATCH; i++) {
        fill_name(path, sizeof path, i);
        if (request(dirs ? UFSREQ_RMDIR : UFSREQ_REMOVE, path, 0, 0)
            == UFSD_RC_OK) gone++;
    }
    CHECK_EQ(gone, BATCH, "all removes succeed");
    settle();
    ufsd_fs_stat(&g_disk, &st1);
    CHECK_EQ(st1.ifree, total, "the free inode count is back at the starting value");
    CHECK_EQ(st1.bfree, st0.bfree, "so is the free block count");
    CHECK_EQ(count_free_on_disk(), total,
             "every freed inode is free on the disk, mode 0, not only in the counter");

    /* The whole pool can be used again: files, so that it is inodes and not
    ** blocks that run out. */
    again = 0;
    for (i = 0; i < total; i++) {
        fill_name(path, sizeof path, i);
        if (make_file(path) == UFSD_RC_OK) again++;
    }
    CHECK_EQ(again, total, "the whole pool can be allocated again");
    CHECK_EQ(free_inodes(), 0U, "and nothing is left");
    rc = make_file("/one-more");
    CHECK(rc != UFSD_RC_OK, "one more is refused");
    CHECK_EQ(count_free_on_disk(), 0U, "no inode is free on the disk either");
    settle();
    teardown(dirs ? "mkdir churn" : "file churn");
}

static void
check_files_churn(void)
{
    printf("-- create 100 files, remove them, use the whole pool\n");
    churn(0);
}

static void
check_dirs_churn(void)
{
    printf("-- mkdir 100 directories, rmdir them, use the whole pool\n");
    churn(1);
}

static unsigned
inode_number(const char *name)
{
    unsigned ino;

    CHECK_EQ(ufsd_f2_dir_lookup(&g_disk, UFSD_ROOT_INO, name, &ino),
             UFSD_RC_OK, "the root can be read");
    return ino;
}

static void
check_inode_cleared(int dirs)
{
    unsigned ino, before, gen;
    int      rc;

    printf("-- %s: the inode is zero on the disk\n", dirs ? "rmdir" : "remove");
    setup();
    rc = dirs ? make_dir("/x") : make_file("/x");
    CHECK_EQ(rc, UFSD_RC_OK, "create succeeds");
    ino = inode_number("x");
    CHECK(ino > UFSD_ROOT_INO, "it has an inode");
    settle();
    CHECK(!image_inode_is_zero(ino), "the live inode is not zero");
    before = free_inodes();
    gen    = image_inode_gen(ino);

    rc = request(dirs ? UFSREQ_RMDIR : UFSREQ_REMOVE, "/x", 0, 0);
    CHECK_EQ(rc, UFSD_RC_OK, "remove succeeds");
    settle();
    CHECK(image_inode_is_zero(ino), "the inode is all zero on the disk, its generation aside");
    CHECK_EQ(image_inode_gen(ino), gen + 1U, "its generation number is one higher");
    CHECK_EQ(free_inodes(), before + 1U, "and it is counted free");
    CHECK_EQ(inode_number("x"), 0U, "the name is gone");
    teardown(dirs ? "rmdir" : "remove");
}

/* One FWRITE of count bytes (at most 4096) to the open file fd, from the pool
** buffer.  Returns the rc; *written is what the server answers. */
static int
write_block(int fd, unsigned count, unsigned *written)
{
    UFSREQ  *req = (UFSREQ *)calloc(1, sizeof *req);
    UFSBUF  *buf = (UFSBUF *)calloc(1, sizeof *buf);
    char     resp[UFSREQ_MAX_INLINE];
    unsigned len = 0;
    int      rc;

    memcpy(req->eye, "UFSREQ__", 8);
    req->func          = UFSREQ_FWRITE;
    req->session_token = TOKEN;
    req->data_len      = 8U;
    *(unsigned *)req->data       = (unsigned)fd;
    *(unsigned *)(req->data + 4) = count;
    memset(buf->data, 'F', count);
    req->buf = buf;
    memset(resp, 0, sizeof resp);
    rc = ufsd_fil_dispatch(&g_anchor, &g_sess, req, resp, &len);
    *written = *(unsigned *)resp;
    free(buf);
    free(req);
    return rc;
}

/* Writes a file until the volume has no block left for it. */
static unsigned
fill_volume(void)
{
    unsigned mode = UFSD_OPEN_WRITE;
    char     req[16];
    char     resp[UFSREQ_MAX_INLINE + 16];
    UFSREQ   r;
    unsigned len, written, blocks = 0;
    int      fd;

    memset(&r, 0, sizeof r);
    r.func = UFSREQ_FOPEN;
    r.session_token = TOKEN;
    memcpy(r.data, &mode, 4);
    strcpy(req, "/fill");
    strcpy(r.data + 4, req);
    r.data_len = 4U + (unsigned)strlen(req) + 1U;
    if (ufsd_fil_dispatch(&g_anchor, &g_sess, &r, resp, &len) != UFSD_RC_OK)
        return 0;
    fd = *(int *)resp;
    while (write_block(fd, 4096U, &written) == UFSD_RC_OK && written == 4096U)
        blocks++;
    return blocks;
}

static void
check_create_rolled_back(int dirs)
{
    char     name[220];
    unsigned i, before, blocks, made = 0;
    int      rc = UFSD_RC_OK;

    printf("-- %s: no space left, the new inode is given back\n",
           dirs ? "mkdir" : "create");
    setup();
    blocks = fill_volume();
    CHECK(blocks > 100U, "the volume is filled with a file");

    /* Names of 200 characters fill the root directory's last fragments; the
    ** create that no longer fits fails in the directory (a mkdir fails
    ** earlier, when its first block is wanted), after its inode was taken. */
    memset(name, 'a', sizeof name);
    name[0] = '/';
    for (i = 0; i < 40U && rc == UFSD_RC_OK; i++) {
        name[1] = (char)('a' + (i % 26U));
        name[2] = (char)('a' + (i / 26U));
        name[201] = '\0';
        before = free_inodes();
        rc = dirs ? make_dir(name) : make_file(name);
        if (rc == UFSD_RC_OK) made++;
    }
    CHECK_EQ(rc, UFSD_RC_NOSPACE, "the create is refused for want of space");
    CHECK(dirs ? made == 0U : made > 0U,
          "a file is refused in the directory, a directory already for its own block");
    CHECK_EQ(free_inodes(), before, "the inode taken for it is free again");
    settle();
    CHECK_EQ(count_free_on_disk(), before, "and free on the disk");
    teardown("rollback");
}

static void
check_clear_write_fails(int dirs)
{
    unsigned ino, rec, off, before;
    int      rc;

    printf("-- %s: the write of the cleared inode fails\n", dirs ? "rmdir" : "remove");
    setup();
    rc = dirs ? make_dir("/x") : make_file("/x");
    CHECK_EQ(rc, UFSD_RC_OK, "create succeeds");
    ino = inode_number("x");
    settle();
    f2_ino_at(g_disk.f2, BSZ, ino, &rec, &off);
    before = free_inodes();

    g_fail_wrec = rec;
    rc = request(dirs ? UFSREQ_RMDIR : UFSREQ_REMOVE, "/x", 0, 0);
    CHECK_EQ(rc, UFSD_RC_IO, "the write error is the answer");
    CHECK_EQ(ufsd_fs_sync(&g_disk), UFSD_RC_IO, "and a sync meets it again");
    CHECK(!image_inode_is_zero(ino), "the inode on the disk is untouched by the failed write");

    /* The device is well again.  The name and the link count of 0 did not
    ** reach the disk in the request, so nothing was freed (#481): the next
    ** sync writes them, and the inode stays taken until UFSFSCK. */
    g_fail_wrec = 0;
    settle();
    CHECK(!image_inode_is_zero(ino), "the inode is not cleared");
    CHECK_EQ(free_inodes(), before, "and stays taken");
    teardown_rc(dirs ? "rmdir, write failed" : "remove, write failed",
                UFSD_FS_NOTCLEAN);
}

int
main(void)
{
    printf("=== UFSD freed inode tests ===\n");

    check_files_churn();
    check_dirs_churn();
    check_inode_cleared(0);
    check_inode_cleared(1);
    check_clear_write_fails(0);
    check_clear_write_fails(1);
    check_create_rolled_back(0);
    check_create_rolled_back(1);

    return mbt_test_summary("TSTUFSIN");
}
