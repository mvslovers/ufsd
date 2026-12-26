/* TSTUFSFE - a write whose data cannot be written must not leave an inode on
** the disk that names a block the disk has as free (#538)
**
** The request adds a direct block: the block is allocated, its data write
** fails, and nothing of the request is written.  The inode names the block
** all the same.  The server then goes on and serves reads, which push the
** inode out of the block buffer.  If the cylinder group that has the block as
** used is still only in storage at that time, the disk has a file that names
** a free block, and the next file written after the server ended can get it.
**
** Each request (an append, a write into a hole) is run with 8 block buffers
** and with 1.  The files read afterwards are in another directory: it, their
** inodes and their data are in other records than the file under test and its
** directory; otherwise 8 buffers would keep the inode.
**
** What is checked is the image, not the mount: before every block write and
** after the reads, no block the inode of the file names is free; and after the
** server ended, the disk was mounted again and a further file took free
** blocks, the two files name no block in common.  The pointers are looked at
** directly: check_image() counts no fragment for a block behind the end of a
** file, which is what the failed append leaves.
**
** Runs on the host only, over the RAM volume of ufsvol.h.
*/

#include "ufsvol.h"

#define NREC       1024U
#define OTHERS     10U                  /* one block each, more than 8      */
#define FILE_ID    1
#define OTHER_ID   2
#define FAILED_ID  3

static unsigned char g_failed[BSZ];     /* the data whose write fails       */
static unsigned      g_fails;           /* how often it failed              */
static unsigned      g_bad_states;      /* times the disk had a named block
                                        ** free                             */
static size_t        g_di_at;           /* byte of the inode of the file    */

/* Record of the image that holds the inode of `path`, 0 if there is none. */
static unsigned
inode_rec(UFS *ufs, const char *path, unsigned *off)
{
    UFSDLIST st;
    unsigned rec;

    if (ufs_stat(ufs, path, &st) != UFSD_RC_OK) return 0U;
    f2_ino_at(g_disk.f2, BSZ, st.inode_number, &rec, off);
    return rec;
}

/* Direct pointer i of the inode at byte `at` of the image. */
static unsigned
disk_ptr(size_t at, unsigned i)
{
    return f2_get32(g_img + at + DI_DB + 4U * i);
}

/* Does the bitmap on the disk have a fragment of the block at `frag` free?
** Every block of these files is a whole one. */
static int
block_is_free(unsigned frag)
{
    SBI                  s;
    unsigned             c;
    unsigned             k;
    const unsigned char *cg;
    const unsigned char *fm;

    read_sb(&s);
    c  = frag / s.fpg;
    cg = g_img + (size_t)((cgstart_of(&s, c) + s.cblkno) / s.frag) * BSZ;
    fm = cg + f2_get32(cg + CG_FREEOFF);
    for (k = frag % s.fpg; k < frag % s.fpg + s.frag; k++)
        if (fm[k >> 3] & (1U << (k & 7U))) return 1;
    return 0;
}

static void
look_at_disk(void)
{
    unsigned p;

    for (unsigned i = 0; i < UFSD_F2_NDADDR; i++) {
        p = disk_ptr(g_di_at, i);
        if (p != 0U && block_is_free(p)) {
            g_bad_states++;
            return;
        }
    }
}

/* Asked before the write: the image is what the disk holds if the server ends
** here. */
static int
on_write(unsigned sector, const void *buf)
{
    (void)sector;
    look_at_disk();
    if (memcmp(buf, g_failed, BSZ) != 0) return 0;
    g_fails++;
    return 1;
}

/* The server ends: what was not written is lost. */
static void
drop_server(void)
{
    ufsd_cg_discard(&g_disk);
    ufsd_bc_discard(&g_disk);
    (void)ufsd_bc_detach(&g_stc, &g_disk);
    (void)ufsd_cg_detach(&g_stc, &g_disk);
    ufsd_f2_umount(&g_disk);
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
    return u.rc;
}

static void
other_name(char *p, size_t len, unsigned i)
{
    snprintf(p, len, "/r/o%02u", i);
}

/* Reads that have nothing to do with the file under test. */
static unsigned
read_others(UFS *ufs)
{
    char     path[32];
    unsigned bad = 0U;

    for (unsigned i = 0; i < OTHERS; i++) {
        other_name(path, sizeof path, i);
        bad += check_file_keep(ufs, path, BSZ, BSZ, OTHER_ID + (int)i);
    }
    return bad;
}

/* hole: the request fills block 1 of a file of 4 blocks that has only block
** 0; otherwise it appends the third block to a file of two. */
static void
run(int hole, unsigned nbuf)
{
    const char   *name = hole ? "write into a hole" : "append";
    unsigned      lbn  = hole ? 1U : 2U;
    unsigned      size = hole ? 4U * BSZ : 2U * BSZ;
    unsigned      keep = hole ? BSZ : 2U * BSZ;
    unsigned char buf[CHUNK];
    char          path[32];
    char          msg[160];
    UFSD_DINODE   d;
    UFS          *ufs;
    int           fd;
    int           rc;
    unsigned      w = 0U;
    unsigned      ok = 1U;
    unsigned      a_rec;
    unsigned      r_rec;
    unsigned      z_rec;
    unsigned      off = 0U;
    unsigned      shared = 0U;

    printf("--- %s, %u buffer%s ---\n", name, nbuf, nbuf == 1U ? "" : "s");
    g_bc_max     = nbuf;
    g_fails      = 0U;
    g_bad_states = 0U;

    ufs = start_work(NREC);
    CHECK(ufs != NULL, "the volume is there");
    if (!ufs) return;
    fd = srv_open("/w/a");
    for (unsigned i = 0; i < keep / BSZ; i++) {
        fill(buf, CHUNK, FILE_ID, (int)i);
        if (srv_write(fd, buf, CHUNK, &w) != UFSD_RC_OK || w != CHUNK) ok = 0U;
    }
    if (hole && set_size(fd, size) != UFSD_RC_OK) ok = 0U;
    if (ufs_mkdir(ufs, "/r") != UFSD_RC_OK) ok = 0U;
    for (unsigned i = 0; i < OTHERS; i++) {
        other_name(path, sizeof path, i);
        if (put_file(ufs, path, BSZ, OTHER_ID + (int)i) != BSZ) ok = 0U;
    }
    CHECK(fd >= 0 && ok && inode_of(ufs, "/w/a", &d) == 0
          && d.filesize == size && d.addr[lbn] == 0U,
          "the file and the files read later are there");
    a_rec = inode_rec(ufs, "/w/a", &off);
    CHECK(a_rec != 0U, "the inode of the file is found");
    g_di_at = (size_t)a_rec * BSZ + off;
    r_rec = inode_rec(ufs, "/r", &off);
    for (unsigned i = 0; i < OTHERS; i++) {
        other_name(path, sizeof path, i);
        if (inode_rec(ufs, path, &off) == a_rec) r_rec = a_rec;
    }
    CHECK(r_rec != 0U && r_rec != a_rec,
          "the files read later have their inodes in other records");

    fill(g_failed, BSZ, FAILED_ID, 0);
    g_wfail = on_write;
    rc = srv_write(fd, g_failed, BSZ, &w);
    CHECK_EQ(g_fails, 1U, "the data write of the request failed");
    CHECK(rc == UFSD_RC_IO && w == 0U,
          "the request answers the I/O error and nothing written");

    CHECK_EQ(read_others(ufs), 0U, "the other files are read");
    CHECK(inode_of(ufs, "/w/a", &d) == 0 && d.addr[lbn] != 0U
          && d.filesize == size,
          "the inode names the new block, the size is as before");
    CHECK_EQ(disk_ptr(g_di_at, lbn), d.addr[lbn],
             "the reads pushed the inode out to the disk");
    look_at_disk();
    snprintf(msg, sizeof msg, "%s, %u: no inode on the disk ever names a "
             "free block", name, nbuf);
    CHECK_EQ(g_bad_states, 0U, msg);
    g_wfail = NULL;

    /* the server ends here; a further file takes free blocks */
    ufsfree(&ufs);
    drop_server();
    CHECK(mount_vol(), "the disk is mounted again");
    ufs = ufsnew();
    CHECK_EQ(put_file(ufs, "/w/z", 8U * BSZ, 99), 8U * BSZ,
             "a further file is written");
    z_rec = inode_rec(ufs, "/w/z", &off);
    CHECK(z_rec != 0U, "the inode of the further file is found");
    for (unsigned i = 0; i < UFSD_F2_NDADDR; i++)
        for (unsigned k = 0; k < UFSD_F2_NDADDR; k++)
            if (disk_ptr(g_di_at, i) != 0U
                && disk_ptr(g_di_at, i)
                   == disk_ptr((size_t)z_rec * BSZ + off, k))
                shared++;
    snprintf(msg, sizeof msg, "%s, %u: the two files name no block in "
             "common", name, nbuf);
    CHECK_EQ(shared, 0U, msg);
    CHECK_EQ(check_file_keep(ufs, "/w/z", 8U * BSZ, 8U * BSZ, 99), 0U,
             "the further file reads back");
    ufsfree(&ufs);
    drop_server();
}

int
main(void)
{
    run(0, 8U);
    run(0, 1U);
    run(1, 8U);
    run(1, 1U);
    free(g_img);
    return mbt_test_summary("TSTUFSFE");
}
