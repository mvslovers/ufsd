/* TSTUFSFT - FTRUNCATE, ufs_ftruncate (#214)
**
** Host-only.  The fixture is ufsvol.h, the one of TSTUFSBA and TSTUFSDI:
** libufs writes through the real file, block map and format 2 allocator
** layers over a RAM volume; only libufs_transport() and the block device are
** stand-ins.  After the mutating steps the checker of ufsf2chk.h compares the
** inodes with the bitmaps, the counters and the summaries.
**
** What is under test, with 4096-byte blocks and 1,024-byte fragments (12
** direct blocks, then 1,024 through the single indirect block, then
** 1,024 x 1,024 through the double indirect block; the last block of a file
** of up to 12 blocks is a run of fragments):
**
**   - a file cut to a length inside a fragment, inside a block, on a block
**     boundary, across the direct/single and single/double boundaries and to
**     zero holds exactly the space that length needs, the indirect blocks
**     that became empty are gone, the free count is back, what is left reads
**     as written;
**   - growing allocates the block the new end is in, as BSD does, and leaves
**     a hole before it: the hole reads as zeros, also across a block boundary;
**     so does the end of a block that was cut in the middle;
**   - a write past a hole, and a read through one;
**   - a request for the same size changes nothing;
**   - a bad fd, a directory, a read-only open, a read-only mount, a short
**     request: each is refused and the file stays as it was; the largest
**     size a 32-bit length holds is reached and left again;
**   - an indirect block that cannot be read is an error: before any block is
**     freed the file is as it was, after some were freed the inode names
**     only what is still allocated (the checker agrees);
**   - pending write-behind bytes of libufs go first;
**   - an unlinked file that is still open can be cut, and gives everything
**     back at its last close;
**   - a 100 MB file is written, read back, compared, cut, grown, cut to zero
**     and removed, and the space is all back.
**
** What was format 1 only is gone: a length "the file cannot reach" (a size
** that needs more blocks than the 16 + n + n x n of 512-byte blocks: a format 2
** inode reaches every length of a 32-bit size), growth that takes no block,
** the free scan, REBUILD, and the 512-byte and 1,024-byte block sizes.
*/

#include "ufsvol.h"

#define NPTR   (BSZ / 4U)               /* pointers in an indirect block   */
#define NDIR   UFSD_F2_NDADDR           /* direct blocks                   */
#define SINGLE (NDIR + NPTR)            /* blocks up to the single range   */
#define BLK(n) ((unsigned long long)(n) * BSZ)

/* ============================================================
** Helpers
** ============================================================ */

/* Writes nbytes of the pattern of file `id` through an open handle. */
static unsigned
put_handle(UFSFILE *fp, unsigned nbytes, int id)
{
    unsigned char buf[CHUNK];
    unsigned      off = 0, n;

    while (off < nbytes) {
        n = nbytes - off < CHUNK ? nbytes - off : CHUNK;
        fill(buf, n, id, (int)(off / CHUNK));
        if (ufs_fwrite(buf, 1, n, fp) != n) break;
        off += n;
    }
    return off;
}

/* ============================================================
** Calls on the wire, below libufs
** ============================================================ */

static int
srv_open_mode(const char *path, unsigned mode)
{
    UFSCALL u;

    memset(&u, 0, sizeof u);
    u.func = UFSREQ_FOPEN;
    u.token = TOKEN;
    *(unsigned *)u.data = mode;
    strcpy(u.data + 4, path);
    u.data_len = 4U + (unsigned)strlen(path) + 1U;
    serve(&u);
    return u.rc == UFSD_RC_OK ? *(int *)u.data : -1;
}

/* One FTRUNCATE request; `dlen` is the data length the request carries. */
static int
srv_trunc_raw(int fd, unsigned length, unsigned dlen)
{
    UFSCALL u;

    memset(&u, 0, sizeof u);
    u.func = UFSREQ_FTRUNCATE;
    u.token = TOKEN;
    *(int *)u.data = fd;
    *(unsigned *)(u.data + 4) = length;
    u.data_len = dlen;
    serve(&u);
    return u.rc;
}

static int
srv_trunc(int fd, unsigned length)
{
    return srv_trunc_raw(fd, length, 8U);
}

/* A state of the volume to compare with: the inode, and the free count. */
typedef struct snap {
    UFSD_DINODE d;
    unsigned    free;
} SNAP;

static void
snap_take(UFS *ufs, const char *path, SNAP *s)
{
    inode_of(ufs, path, &s->d);
    s->free = free_frags();
}

static int
snap_same(UFS *ufs, const char *path, const SNAP *s)
{
    SNAP now;

    snap_take(ufs, path, &now);
    return memcmp(&now.d.addr, &s->d.addr, sizeof s->d.addr) == 0
        && now.d.filesize == s->d.filesize
        && now.free == s->free;
}

/* ============================================================
** Shrink
** ============================================================ */

/* One cut: a file of `from` bytes is cut to `to` bytes. */
static void
cut(unsigned from, unsigned to)
{
    UFS         *ufs = start_work(6000U);
    UFSFILE     *fp;
    UFSD_DINODE  d;
    unsigned     before, written, expect;
    char         msg[160], label[64];

    snprintf(label, sizeof label, "cut %u -> %u", from, to);
    snprintf(msg, sizeof msg, "%s: session", label);
    CHECK(ufs != NULL, msg);
    if (!ufs) return;

    before = free_frags();
    fp = ufs_fopen(ufs, "/w/t", "w");
    snprintf(msg, sizeof msg, "%s: opened", label);
    CHECK(fp != NULL, msg);
    if (!fp) {
        ufsfree(&ufs);
        return;
    }
    written = put_handle(fp, from, 9);
    snprintf(msg, sizeof msg, "%s: written through the handle", label);
    CHECK_EQ(written, from, msg);

    snprintf(msg, sizeof msg, "%s: ftruncate", label);
    CHECK_EQ(ufs_ftruncate(fp, to), UFSD_RC_OK, msg);
    ufs_fclose(&fp);

    snprintf(msg, sizeof msg, "%s: inode readable", label);
    CHECK_EQ(inode_of(ufs, "/w/t", &d), 0, msg);
    snprintf(msg, sizeof msg, "%s: size", label);
    CHECK_EQ(d.filesize, to, msg);

    expect = units_for(to);
    snprintf(msg, sizeof msg, "%s: holds exactly the space it needs", label);
    CHECK_EQ(inode_units(&d), expect, msg);
    snprintf(msg, sizeof msg, "%s: the others went to the free count", label);
    CHECK_EQ(before - free_frags(), expect / 2U, msg);
    snprintf(msg, sizeof msg, "%s: single indirect block iff past 12 blocks", label);
    CHECK_EQ(d.addr[NDIR] != 0, to > BLK(NDIR), msg);
    snprintf(msg, sizeof msg, "%s: double indirect block iff past the single range", label);
    CHECK_EQ(d.addr[NDIR + 1U] != 0, to > BLK(SINGLE), msg);
    snprintf(msg, sizeof msg, "%s: what is left reads as written", label);
    CHECK_EQ(check_file_keep(ufs, "/w/t", to, to, 9), 0, msg);
    audit_image(label);

    CHECK_EQ(ufs_remove(ufs, "/w/t"), UFSD_RC_OK, "cut: removed");
    snprintf(msg, sizeof msg, "%s: the rest goes with the file", label);
    CHECK_EQ(free_frags(), before, msg);
    ufsfree(&ufs);
}

static void
test_shrink(void)
{
    /* 12 blocks are direct, 1,036 are direct and single, then the double. */
    static const unsigned to[] = {
        0, 1, 1023, 1024, 1025, 4095, 4096, 4097, 3U * 4096U + 7U,
        12U * 4096U - 1U, 12U * 4096U, 12U * 4096U + 1U,
        100U * 4096U + 100U, 1036U * 4096U - 1U, 1036U * 4096U,
        1036U * 4096U + 1U, 1500U * 4096U, 2060U * 4096U,
        2060U * 4096U + 1U, 2099U * 4096U
    };
    unsigned i;

    for (i = 0; i < sizeof to / sizeof to[0]; i++)
        cut(2100U * 4096U, to[i]);
    /* A file that does not end on a block boundary, cut inside its last
    ** block and across a boundary. */
    cut(2100U * 4096U + 100U, 2100U * 4096U + 50U);
    cut(2100U * 4096U + 100U, 2100U * 4096U);
    cut(20U * 4096U + 100U, 20U * 4096U + 1U);
    cut(5U * 4096U + 100U, 3U * 4096U + 1U);
    /* Files that end in fragments, cut inside the run and out of it. */
    cut(5000U, 4200U);
    cut(5000U, 4096U);
    cut(11U * 4096U + 3000U, 11U * 4096U + 900U);
    cut(11U * 4096U + 3000U, 5U * 4096U + 1U);
}

/* ============================================================
** Grow, and holes
** ============================================================ */

static void
test_grow(void)
{
    UFS         *ufs = start_work(6000U);
    UFSFILE     *fp;
    UFSD_DINODE  d;
    unsigned     free0;

    CHECK(ufs != NULL, "grow: session");
    if (!ufs) return;

    /* 1000 bytes, then 5000: the hole starts inside block 0, which becomes
    ** a whole block, and block 1 is allocated for the new end. */
    fp = ufs_fopen(ufs, "/w/g", "w");
    CHECK(fp != NULL, "grow: opened");
    if (!fp) {
        ufsfree(&ufs);
        return;
    }
    CHECK_EQ(put_handle(fp, 1000U, 4), 1000U, "grow: written");
    free0 = free_frags();
    CHECK_EQ(ufs_ftruncate(fp, 5000U), UFSD_RC_OK, "grow: to 5000");
    ufs_fclose(&fp);
    CHECK_EQ(inode_of(ufs, "/w/g", &d), 0, "grow: inode readable");
    CHECK_EQ(d.filesize, 5000U, "grow: size");
    CHECK_EQ(inode_units(&d), units_for(5000U), "grow: holds a block and a fragment");
    CHECK_EQ(free0 - free_frags(), 4U, "grow: free count (3 fragments for block 0, 1 for the end)");
    CHECK_EQ(check_file_keep(ufs, "/w/g", 5000U, 1000U, 4), 0,
             "grow: reads as written, then zeros up to 5000");

    /* An empty file to 100000 bytes: the block of the new end, behind a
    ** hole of 24 blocks; its single indirect block comes with it. */
    fp = ufs_fopen(ufs, "/w/e", "w");
    CHECK(fp != NULL, "grow: empty file");
    if (fp) {
        free0 = free_frags();
        CHECK_EQ(ufs_ftruncate(fp, 100000U), UFSD_RC_OK, "grow: empty to 100000");
        ufs_fclose(&fp);
        CHECK_EQ(free0 - free_frags(), 8U,
                 "grow: empty, the last block and the single indirect block");
        CHECK_EQ(inode_of(ufs, "/w/e", &d), 0, "grow: empty, inode readable");
        CHECK_EQ(d.filesize, 100000U, "grow: empty, size");
        CHECK_EQ(inode_units(&d), 16U, "grow: empty, holds two blocks");
        CHECK_EQ(check_file_keep(ufs, "/w/e", 100000U, 0, 4), 0,
                 "grow: empty, reads as zeros");
    }

    /* A hole across the double indirect boundary. */
    fp = ufs_fopen(ufs, "/w/h", "w");
    CHECK(fp != NULL, "grow: hole file");
    if (fp) {
        free0 = free_frags();
        CHECK_EQ(ufs_ftruncate(fp, (unsigned)BLK(2060)), UFSD_RC_OK,
                 "grow: to 2060 blocks");
        ufs_fclose(&fp);
        CHECK_EQ(free0 - free_frags(), 12U,
                 "grow: the last block, the single under the double and the double");
        CHECK_EQ(check_file_keep(ufs, "/w/h", (unsigned)BLK(2060), 0, 4), 0,
                 "grow: 2060 blocks of zeros");
    }

    audit_image("grow");
    ufsfree(&ufs);
}

/* Shrink inside a block, grow again: what was cut away does not come back. */
static void
test_cut_then_grow(void)
{
    UFS     *ufs = start_work(6000U);
    UFSFILE *fp;
    unsigned i;
    unsigned lens[] = { 700U, 1024U, 513U, 1U, 1500U };

    CHECK(ufs != NULL, "regrow: session");
    if (!ufs) return;

    for (i = 0; i < sizeof lens / sizeof lens[0]; i++) {
        char          msg[96];
        unsigned char buf[1500];

        fp = ufs_fopen(ufs, "/w/r", "w");
        if (!fp) {
            CHECK(0, "regrow: opened");
            continue;
        }
        fill(buf, 1500U, 6, 0);
        CHECK_EQ(ufs_fwrite(buf, 1, 1500U, fp), 1500U, "regrow: written again");
        snprintf(msg, sizeof msg, "regrow: cut to %u", lens[i]);
        CHECK_EQ(ufs_ftruncate(fp, lens[i]), UFSD_RC_OK, msg);
        snprintf(msg, sizeof msg, "regrow: back to 1500 from %u", lens[i]);
        CHECK_EQ(ufs_ftruncate(fp, 1500U), UFSD_RC_OK, msg);
        ufs_fclose(&fp);
        snprintf(msg, sizeof msg, "regrow: %u bytes of data, then zeros", lens[i]);
        CHECK_EQ(check_file_keep(ufs, "/w/r", 1500U, lens[i], 6), 0, msg);
    }
    audit_image("regrow");
    ufsfree(&ufs);
}

/* A write past a hole: the file position did not move with the size. */
static void
test_write_past_hole(void)
{
    UFS          *ufs = start_work(6000U);
    UFSFILE      *fp;
    UFSD_DINODE   d;
    unsigned char buf[5000], tail[10], got[5010];
    unsigned      before;

    CHECK(ufs != NULL, "hole: session");
    if (!ufs) return;

    fp = ufs_fopen(ufs, "/w/p", "w");
    CHECK(fp != NULL, "hole: opened");
    if (!fp) {
        ufsfree(&ufs);
        return;
    }
    fill(buf, 5000U, 8, 0);
    CHECK_EQ(ufs_fwrite(buf, 1, 5000U, fp), 5000U, "hole: 5000 bytes written");
    before = free_frags();
    CHECK_EQ(ufs_ftruncate(fp, 0), UFSD_RC_OK, "hole: cut to zero");
    CHECK_EQ(free_frags(), before + 5U,
             "hole: the five fragments (a block and one) are free");
    /* The position is still 5000: the next write leaves 5000 bytes of hole. */
    memset(tail, 0xA5, sizeof tail);
    CHECK_EQ(ufs_fwrite(tail, 1, 10U, fp), 10U, "hole: ten bytes at 5000");
    ufs_fclose(&fp);

    CHECK_EQ(inode_of(ufs, "/w/p", &d), 0, "hole: inode readable");
    CHECK_EQ(d.filesize, 5010U, "hole: size");
    CHECK_EQ(inode_units(&d), 2U, "hole: one fragment, block 0 is a hole");

    fp = ufs_fopen(ufs, "/w/p", "r");
    CHECK(fp != NULL, "hole: opened for reading");
    if (fp) {
        memset(got, 0xFF, sizeof got);
        CHECK_EQ(ufs_fread(got, 1, 5010U, fp), 5010U,
                 "hole: read through the holes");
        memset(buf, 0, 5000U);
        CHECK(memcmp(got, buf, 5000U) == 0, "hole: zeros before the data");
        CHECK(memcmp(got + 5000U, tail, 10U) == 0, "hole: the data after them");
        ufs_fclose(&fp);
    }
    CHECK_EQ(ufs_remove(ufs, "/w/p"), UFSD_RC_OK, "hole: removed");
    audit_image("hole");
    ufsfree(&ufs);
}

/* The same size changes nothing. */
static void
test_same_size(void)
{
    UFS     *ufs = start_work(6000U);
    UFSFILE *fp;
    SNAP     s;

    CHECK(ufs != NULL, "same: session");
    if (!ufs) return;
    fp = ufs_fopen(ufs, "/w/s", "w");
    CHECK(fp != NULL, "same: opened");
    if (fp) {
        CHECK_EQ(put_handle(fp, 300U * 4096U + 5U, 3), 300U * 4096U + 5U,
                 "same: written");
        snap_take(ufs, "/w/s", &s);
        CHECK_EQ(ufs_ftruncate(fp, 300U * 4096U + 5U), UFSD_RC_OK,
                 "same: to the size it has");
        CHECK(snap_same(ufs, "/w/s", &s), "same: nothing changed");
        ufs_fclose(&fp);
    }
    CHECK_EQ(check_file_keep(ufs, "/w/s", 300U * 4096U + 5U, 300U * 4096U + 5U, 3), 0,
             "same: reads as written");
    ufsfree(&ufs);
}

/* ============================================================
** Refusals
** ============================================================ */

static void
test_errors(void)
{
    UFS         *ufs = start_work(6000U);
    UFSFILE     *fp;
    UFSDDESC    *dd;
    SNAP         s;
    int          fd, rfd;
    unsigned     before;

    CHECK(ufs != NULL, "errors: session");
    if (!ufs) return;

    fd = srv_open("/w/f");
    CHECK(fd >= 0, "errors: opened");
    if (fd < 0) {
        ufsfree(&ufs);
        return;
    }
    {
        unsigned char buf[2000];
        unsigned      w;

        fill(buf, sizeof buf, 2, 0);
        CHECK_EQ(srv_write(fd, buf, sizeof buf, &w), UFSD_RC_OK,
                 "errors: written");
    }
    snap_take(ufs, "/w/f", &s);

    /* A descriptor that is not open. */
    CHECK_EQ(srv_trunc(fd + 5, 10U), UFSD_RC_BADFD, "errors: an fd that is not open");
    CHECK_EQ(srv_trunc(-1, 10U), UFSD_RC_BADFD, "errors: fd -1");
    CHECK_EQ(srv_trunc(UFSD_MAX_FD, 10U), UFSD_RC_BADFD, "errors: fd past the table");
    CHECK_EQ(srv_trunc(0x7FFFFFFF, 10U), UFSD_RC_BADFD, "errors: a huge fd");
    CHECK(snap_same(ufs, "/w/f", &s), "errors: BADFD changed nothing");

    /* A request that is too short to hold fd and length. */
    CHECK_EQ(srv_trunc_raw(fd, 10U, 7U), UFSD_RC_INVALID, "errors: 7 bytes");
    CHECK_EQ(srv_trunc_raw(fd, 10U, 0U), UFSD_RC_INVALID, "errors: no data");
    CHECK(snap_same(ufs, "/w/f", &s), "errors: INVALID changed nothing");

    /* A directory. */
    dd = ufs_diropen(ufs, "/w", NULL);
    CHECK(dd != NULL, "errors: directory opened");
    if (dd) {
        CHECK_EQ(srv_trunc((int)dd->rec, 0), UFSD_RC_ISDIR,
                 "errors: a directory handle");
        ufs_dirclose(&dd);
    }

    /* A file opened for reading. */
    rfd = srv_open_mode("/w/f", UFSD_OPEN_READ);
    CHECK(rfd >= 0, "errors: opened for reading");
    if (rfd >= 0) {
        CHECK_EQ(srv_trunc(rfd, 0), UFSD_RC_INVALID, "errors: a read-only open");
        CHECK_EQ(srv_trunc(rfd, 99999U), UFSD_RC_INVALID,
                 "errors: a read-only open, growing");
        srv_close(rfd);
    }
    fp = ufs_fopen(ufs, "/w/f", "r");
    CHECK(fp != NULL, "errors: opened for reading through libufs");
    if (fp) {
        unsigned char b[10];

        CHECK_EQ(ufs_ftruncate(fp, 0), UFSD_RC_INVALID, "errors: libufs, read-only");
        CHECK_EQ(ufs_fread(b, 1, 10U, fp), 10U, "errors: the handle still reads");
        ufs_fclose(&fp);
    }
    CHECK(snap_same(ufs, "/w/f", &s), "errors: a read-only open changed nothing");

    /* The largest size a 32-bit length holds: the block of its end sits at
    ** the end of the double indirect range and takes its single and double
    ** blocks with it.  Back to 2000 gives them all back. */
    before = free_frags();
    CHECK_EQ(srv_trunc(fd, 0xFFFFFFFFU), UFSD_RC_OK, "errors: 4 GB - 1");
    CHECK_EQ(before - free_frags(), 14U,
             "errors: the end, its single and the double indirect block, and 2 more "
             "fragments for the block the 2000 bytes were in");
    audit_image("errors, 4 GB - 1");
    CHECK_EQ(srv_trunc(fd, 2000U), UFSD_RC_OK, "errors: back to 2000");
    /* The fragments of the first block may have moved: the size, the space
    ** held, the free count and the content are what was. */
    {
        UFSD_DINODE now;

        CHECK_EQ(inode_of(ufs, "/w/f", &now), 0, "errors: inode readable");
        CHECK_EQ(now.filesize, s.d.filesize, "errors: the size is as it was");
        CHECK_EQ(inode_units(&now), inode_units(&s.d), "errors: the space held is as it was");
        CHECK_EQ(free_frags(), s.free, "errors: and the free count");
        CHECK_EQ(check_file_keep(ufs, "/w/f", 2000U, 2000U, 2), 0,
                 "errors: and the file reads as written");
    }

    /* A closed fd, a second time. */
    srv_close(fd);
    CHECK_EQ(srv_trunc(fd, 10U), UFSD_RC_BADFD, "errors: after the close");

    /* A read-only mount. */
    fd = srv_open("/w/f");
    CHECK(fd >= 0, "errors: reopened");
    if (fd >= 0) {
        g_disk.mount_mode = UFSD_MOUNT_RO;
        CHECK_EQ(srv_trunc(fd, 0), UFSD_RC_ROFS, "errors: a read-only mount");
        g_disk.mount_mode = UFSD_MOUNT_RW;
        srv_close(fd);
    }
    audit_image("errors");
    ufsfree(&ufs);
}

/* An indirect block that cannot be read: FTRUNCATE answers I/O error.  When
** it is the first block the cut reads, nothing was freed and the file is as
** it was, with its size and every pointer; when blocks were freed before it,
** the inode names only what is left (the checker agrees) and keeps its size,
** so that what is gone reads as holes. */
static void
test_unreadable(void)
{
    enum { NB = 2100 };
    UFS         *ufs = start_work(6000U);
    UFSDLIST     st;
    UFSD_DINODE  d;
    SNAP         s;
    unsigned     dblk, second;
    int          fd;

    CHECK(ufs != NULL, "unreadable: session");
    if (!ufs) return;
    CHECK_EQ(put_file(ufs, "/w/u", (unsigned)BLK(NB), 5), (unsigned)BLK(NB),
             "unreadable: written");
    CHECK_EQ(ufs_stat(ufs, "/w/u", &st), UFSD_RC_OK, "unreadable: stat");
    CHECK_EQ(inode_of(ufs, "/w/u", &d), 0, "unreadable: inode readable");
    dblk = d.addr[NDIR + 1U];
    CHECK_EQ(ufsd_fs_sync(&g_disk), UFSD_RC_OK, "unreadable: sync");
    second = f2_get32(rec_at(dblk) + 4U);
    CHECK(dblk != 0 && second != 0, "unreadable: double indirect block with two singles");

    /* The mount holds the blocks it has used; a mount of the image reads
    ** them from the device. */
    ufsfree(&ufs);
    unmount_vol();
    CHECK(mount_vol(), "unreadable: mounted again");
    ufs = ufsnew();
    CHECK(ufs != NULL, "unreadable: session again");
    if (!ufs) return;

    /* The double indirect block is the first the cut reads. */
    g_fail_rrec = dblk / (BSZ / 1024U);
    snap_take(ufs, "/w/u", &s);
    fd = srv_open_mode("/w/u", UFSD_OPEN_READ);
    CHECK(fd >= 0, "unreadable: opened");
    if (fd >= 0) {
        /* FOPEN for writing would truncate the file: open it for reading and
        ** make the handle a writing one in the table. */
        g_gfiles[g_sess.fd_table[fd].gfile_idx].open_mode = UFSD_OPEN_WRITE;
        CHECK_EQ(srv_trunc(fd, 20U * 4096U), UFSD_RC_IO,
                 "unreadable: the cut is refused with I/O");
        CHECK(snap_same(ufs, "/w/u", &s),
              "unreadable: no block taken or given, size and pointers kept");
        srv_close(fd);
    }

    /* The second single indirect block under the double one: the first was
    ** freed before the read of the second failed. */
    g_fail_rrec = second / (BSZ / 1024U);
    fd = srv_open_mode("/w/u", UFSD_OPEN_READ);
    CHECK(fd >= 0, "unreadable: opened again");
    if (fd >= 0) {
        unsigned before = free_frags();

        g_gfiles[g_sess.fd_table[fd].gfile_idx].open_mode = UFSD_OPEN_WRITE;
        CHECK_EQ(srv_trunc(fd, 20U * 4096U), UFSD_RC_IO,
                 "unreadable: the cut is refused with I/O (second single)");
        CHECK(free_frags() > before, "unreadable: what was read before the error is freed");
        inode_of(ufs, "/w/u", &d);
        CHECK_EQ(d.filesize, (unsigned)BLK(NB), "unreadable: the size stays");
        audit_image("unreadable, partial cut");

        /* The device reads again: the cut can be done, and gives it all back. */
        g_fail_rrec = 0U;
        CHECK_EQ(srv_trunc(fd, 20U * 4096U), UFSD_RC_OK,
                 "unreadable: the cut works when the block reads");
        srv_close(fd);
        inode_of(ufs, "/w/u", &d);
        CHECK_EQ(inode_units(&d), units_for(BLK(20)),
                 "unreadable: the file holds the 20 blocks");
        audit_image("unreadable, finished");
    }
    g_fail_rrec = 0U;
    ufsfree(&ufs);
}

/* ============================================================
** libufs: write-behind
** ============================================================ */

static void
test_writebehind(void)
{
    UFS         *ufs = start_work(1100U);
    UFSFILE     *fp;
    UFSD_DINODE  d;
    unsigned     i;

    CHECK(ufs != NULL, "writebehind: session");
    if (!ufs) return;

    /* 100 bytes sit in the write-behind buffer when the cut comes. */
    fp = ufs_fopen(ufs, "/w/b", "w");
    CHECK(fp != NULL, "writebehind: opened");
    if (!fp) {
        ufsfree(&ufs);
        return;
    }
    for (i = 0; i < 100U; i++) ufs_fputc((INT32)('a' + i % 26U), fp);
    CHECK_EQ(ufs_ftruncate(fp, 50U), UFSD_RC_OK, "writebehind: cut to 50");
    ufs_fclose(&fp);
    CHECK_EQ(inode_of(ufs, "/w/b", &d), 0, "writebehind: inode readable");
    CHECK_EQ(d.filesize, 50U, "writebehind: 100 bytes written, cut to 50");

    fp = ufs_fopen(ufs, "/w/b", "w");
    CHECK(fp != NULL, "writebehind: opened again");
    if (fp) {
        for (i = 0; i < 100U; i++) ufs_fputc('x', fp);
        CHECK_EQ(ufs_ftruncate(fp, 200U), UFSD_RC_OK, "writebehind: grow to 200");
        ufs_fclose(&fp);
        CHECK_EQ(inode_of(ufs, "/w/b", &d), 0, "writebehind: inode readable");
        CHECK_EQ(d.filesize, 200U, "writebehind: 100 bytes written, grown to 200");
        fp = ufs_fopen(ufs, "/w/b", "r");
        CHECK(fp != NULL, "writebehind: opened for reading");
        if (fp) {
            unsigned char got[200], want[200];

            memset(want, 0, sizeof want);
            memset(want, 'x', 100U);
            CHECK_EQ(ufs_fread(got, 1, 200U, fp), 200U, "writebehind: read back");
            CHECK(memcmp(got, want, 200U) == 0,
                  "writebehind: 100 bytes of data, then zeros");
            ufs_fclose(&fp);
        }
    }
    audit_image("writebehind");
    ufsfree(&ufs);
}

/* ============================================================
** An unlinked file that is still open
** ============================================================ */

static void
test_unlinked_open(void)
{
    UFS     *ufs = start_work(1100U);
    unsigned before, w, i;
    int      fd;
    unsigned char data[BSZ];

    CHECK(ufs != NULL, "unlinked: session");
    if (!ufs) return;
    before = free_frags();

    fd = srv_open("/w/o");
    CHECK(fd >= 0, "unlinked: opened");
    if (fd < 0) {
        ufsfree(&ufs);
        return;
    }
    memset(data, 7, sizeof data);
    for (i = 0; i < 200U; i++) srv_write(fd, data, sizeof data, &w);
    CHECK_EQ(ufs_remove(ufs, "/w/o"), UFSD_RC_OK, "unlinked: removed while open");
    CHECK(free_frags() < before - 200U * 4U, "unlinked: its blocks are still held");
    CHECK_EQ(srv_trunc(fd, 20U * 4096U), UFSD_RC_OK, "unlinked: cut while open");
    CHECK_EQ(before - free_frags(), units_for(BLK(20)) / 2U,
             "unlinked: the 20 blocks and the single indirect block are still held");
    srv_close(fd);
    CHECK_EQ(free_frags(), before,
             "unlinked: the last close gives everything back");
    audit_image("unlinked");
    ufsfree(&ufs);
}

/* ============================================================
** 100 MB, 4 KB blocks
** ============================================================ */

static void
test_100mb(void)
{
    enum { MB100 = 100 * 1024 * 1024, MB40 = 40 * 1024 * 1024 };
    UFS         *ufs = start_work(28000U);
    UFSFILE     *fp;
    UFSD_DINODE  d;
    unsigned     before, cut40, free0, taken;

    CHECK(ufs != NULL, "100 MB: session and /w");
    if (!ufs) return;
    before = free_frags();

    fp = ufs_fopen(ufs, "/w/big", "w");
    CHECK(fp != NULL, "100 MB: opened");
    if (!fp) {
        ufsfree(&ufs);
        return;
    }
    CHECK_EQ(put_handle(fp, MB100, 11), (unsigned)MB100, "100 MB: written");
    CHECK_EQ(check_file_keep(ufs, "/w/big", MB100, MB100, 11), 0,
             "100 MB: read back as written");
    audit_image("100 MB");

    /* Cut to 40 MB: through the double indirect block. */
    CHECK_EQ(ufs_ftruncate(fp, MB40), UFSD_RC_OK, "100 MB: cut to 40 MB");
    CHECK_EQ(inode_of(ufs, "/w/big", &d), 0, "100 MB: inode readable");
    CHECK_EQ(d.filesize, (unsigned)MB40, "100 MB: size 40 MB");
    CHECK_EQ(inode_units(&d), units_for(MB40), "100 MB: holds the blocks of 40 MB");
    CHECK_EQ(before - free_frags(), units_for(MB40) / 2U, "100 MB: the rest is free");
    CHECK_EQ(check_file_keep(ufs, "/w/big", MB40, MB40, 11), 0,
             "100 MB: 40 MB read back as written");
    audit_image("100 MB, cut to 40 MB");
    cut40 = free_frags();

    /* And back to 100 MB: a hole of 60 MB; the block of the new end and the
    ** single indirect block it needs are the only ones taken. */
    CHECK_EQ(ufs_ftruncate(fp, MB100), UFSD_RC_OK, "100 MB: grown to 100 MB");
    CHECK_EQ(cut40 - free_frags(), 8U, "100 MB: the hole takes the block of its end and one single");
    CHECK_EQ(check_file_keep(ufs, "/w/big", MB100, MB40, 11), 0,
             "100 MB: 40 MB as written, then zeros");
    audit_image("100 MB, grown");

    CHECK_EQ(ufs_ftruncate(fp, 0), UFSD_RC_OK, "100 MB: cut to zero");
    ufs_fclose(&fp);
    CHECK_EQ(free_frags(), before, "100 MB: every block given back");
    CHECK_EQ(ufs_remove(ufs, "/w/big"), UFSD_RC_OK, "100 MB: removed");
    CHECK_EQ(free_frags(), before, "100 MB: and still");

    /* A file that takes the whole volume gets the space that was free, and
    ** none of it twice. */
    free0 = free_frags();
    taken = put_file(ufs, "/w/fill", 120U * 1024U * 1024U, 12);
    CHECK_EQ(inode_of(ufs, "/w/fill", &d), 0, "100 MB: fill inode readable");
    printf("  100 MB: %u fragments free, the filler file got %u bytes\n", free0, taken);
    CHECK(usable_frags() <= 0, "100 MB: the volume is full");
    CHECK_EQ(free0 - free_frags(), inode_units(&d) / 2U,
             "100 MB: the filler file holds what the free count lost");
    audit_image("100 MB, after the fill");
    ufsfree(&ufs);
}

int
main(void)
{
    printf("TSTUFSFT: FTRUNCATE (#214)\n");
    test_shrink();
    test_grow();
    test_cut_then_grow();
    test_write_past_hole();
    test_same_size();
    test_errors();
    test_unreadable();
    test_writebehind();
    test_unlinked_open();
    test_100mb();
    return mbt_test_summary("TSTUFSFT");
}
