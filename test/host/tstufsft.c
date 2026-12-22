/* TSTUFSFT - FTRUNCATE, ufs_ftruncate (#214)
**
** Host-only.  The fixture is ufsvol.h, the one of TSTUFSBA and TSTUFSDI:
** libufs writes through the real file, block map, inode and allocator layers
** over a RAM volume; only iefssreq() and the block device are stand-ins.
**
** What is under test, with 512-byte blocks unless it says otherwise (128
** entries per indirect block: 16 direct blocks, then 128 through the single
** indirect block, then 128 x 128 through the double indirect block):
**
**   - a file cut to a length inside the direct range, on a block boundary,
**     across the single/double indirect boundary and to zero holds exactly
**     the blocks that length needs, the indirect blocks that became empty
**     are gone, the free count is back, what is left reads as written;
**   - growing leaves a hole: no block is taken, it reads as zeros, also across
**     a block boundary; so does the end of a block that was cut in the middle;
**   - a write past a hole, and a read through one;
**   - a request for the same size changes nothing;
**   - a bad fd, a directory, a read-only open, a read-only mount, a short
**     request, a length the file cannot reach, an indirect block that cannot
**     be read: each is refused and the file stays as it was;
**   - pending write-behind bytes of libufs go first;
**   - an unlinked file that is still open can be cut, and gives everything
**     back at its last close;
**   - a 100 MB file (4 KB blocks) is written, read back, compared, cut, grown,
**     cut to zero and removed; a scan afterwards finds every free block free,
**     none twice.
*/

#include "ufsvol.h"

#define CHUNK 4096U

/* ============================================================
** Helpers
** ============================================================ */

/* Blocks the inode holds: data and indirect. */
static unsigned
held_blocks(const UFSD_DINODE *d)
{
    unsigned char *refs = (unsigned char *)calloc(g_nblk, 1);
    unsigned       b, n = 0;

    count_refs(refs, d);
    for (b = 0; b < g_nblk; b++)
        if (refs[b]) n++;
    free(refs);
    return n;
}

/* What a file of `size` bytes holds when every block is there: its data
** blocks and the indirect blocks that lead to them. */
static unsigned
blocks_for(unsigned size)
{
    unsigned n    = g_blk / 4U;
    unsigned data = (unsigned)(((unsigned long long)size + g_blk - 1U) / g_blk);
    unsigned held = data;

    if (data > 16U) held++;                         /* single indirect */
    if (data > 16U + n) {
        held++;                                     /* double indirect */
        held += (data - 16U - n + n - 1U) / n;      /* singles below it */
    }
    return held;
}

static int
inode_of(UFS *ufs, const char *path, UFSD_DINODE *d)
{
    UFSDLIST st;

    memset(d, 0, sizeof *d);
    if (ufs_stat(ufs, path, &st) != UFSD_RC_OK) return -1;
    return ufsd_ino_read(&g_disk, st.inode_number, d) == UFSD_RC_OK ? 0 : -1;
}

static void
audit_clean(const char *label)
{
    char  msg[160];
    AUDIT a;

    audit(&a);
    snprintf(msg, sizeof msg, "%s: no block referenced twice", label);
    CHECK_EQ(a.shared, 0, msg);
    snprintf(msg, sizeof msg, "%s: no free-cache block is in use", label);
    CHECK_EQ(a.cache_used, 0, msg);
    snprintf(msg, sizeof msg, "%s: no block in the free cache twice", label);
    CHECK_EQ(a.cache_twice, 0, msg);
}

static UFS *
start(unsigned blksize, unsigned nblk, int chain, double inode_pct)
{
    UFS *ufs;

    format(blksize, nblk, chain, inode_pct);
    ufs = ufsnew();
    if (ufs == NULL) return NULL;
    if (ufs_mkdir(ufs, "/w") != UFSD_RC_OK) {
        ufsfree(&ufs);
        return NULL;
    }
    return ufs;
}

/* Writes nbytes of the pattern of file `id`, in calls of 4096. */
static unsigned
put_file(UFS *ufs, const char *path, unsigned nbytes, int id)
{
    unsigned char buf[CHUNK];
    UFSFILE      *fp = ufs_fopen(ufs, path, "w");
    unsigned      off = 0, n, w;

    if (!fp) return 0;
    while (off < nbytes) {
        n = nbytes - off < CHUNK ? nbytes - off : CHUNK;
        fill(buf, n, id, (int)(off / CHUNK));
        w = ufs_fwrite(buf, 1, n, fp);
        off += w;
        if (w < n) break;
    }
    ufs_fclose(&fp);
    return off;
}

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

/* Reads the file and counts the calls that differ from what is expected:
** the pattern of file `id` for the first `keep` bytes, zeros up to `size`,
** and nothing after `size`.  A short read counts and stops. */
static unsigned
check_file(UFS *ufs, const char *path, unsigned size, unsigned keep, int id)
{
    unsigned char buf[CHUNK], want[CHUNK];
    UFSFILE      *fp = ufs_fopen(ufs, path, "r");
    unsigned      off = 0, n, got, bad = 0, k;

    if (!fp) return 1;
    while (off < size) {
        n = size - off < CHUNK ? size - off : CHUNK;
        got = ufs_fread(buf, 1, n, fp);
        fill(want, n, id, (int)(off / CHUNK));
        for (k = 0; k < n; k++)
            if (off + k >= keep) want[k] = 0;
        if (got != n || memcmp(buf, want, n) != 0) {
            bad++;
            if (got != n) break;
        }
        off += n;
    }
    if (bad == 0 && ufs_fread(buf, 1, 1, fp) != 0) bad++;   /* nothing past */
    ufs_fclose(&fp);
    return bad;
}

/* ============================================================
** Calls on the wire, below libufs
** ============================================================ */

static int
srv_open_mode(const char *path, unsigned mode)
{
    UFSSSOB u;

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
    UFSSSOB u;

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
    unsigned    total_free;
} SNAP;

static void
snap_take(UFS *ufs, const char *path, SNAP *s)
{
    inode_of(ufs, path, &s->d);
    s->total_free = g_disk.sb.total_freeblock;
}

static int
snap_same(UFS *ufs, const char *path, const SNAP *s)
{
    SNAP now;

    snap_take(ufs, path, &now);
    return memcmp(&now.d.addr, &s->d.addr, sizeof s->d.addr) == 0
        && now.d.filesize == s->d.filesize
        && now.total_free == s->total_free;
}

/* ============================================================
** Shrink
** ============================================================ */

/* One cut: a file of `from` bytes is cut to `to` bytes. */
static void
cut(unsigned blksize, unsigned from, unsigned to)
{
    UFS         *ufs = start(blksize, 3000U, 1, 50.0);
    UFSFILE     *fp;
    UFSD_DINODE  d;
    unsigned     before, written, expect;
    char         msg[160], label[64];

    snprintf(label, sizeof label, "cut %u -> %u (%u-byte blocks)", from, to,
             blksize);
    snprintf(msg, sizeof msg, "%s: session", label);
    CHECK(ufs != NULL, msg);
    if (!ufs) return;

    before = g_disk.sb.total_freeblock;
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

    expect = blocks_for(to);
    snprintf(msg, sizeof msg, "%s: holds exactly the blocks it needs", label);
    CHECK_EQ(held_blocks(&d), expect, msg);
    snprintf(msg, sizeof msg, "%s: the others went to the free count", label);
    CHECK_EQ(g_disk.sb.total_freeblock, before - expect, msg);
    snprintf(msg, sizeof msg, "%s: single indirect block iff past 16", label);
    CHECK_EQ(d.addr[16] != 0, to > 16U * blksize, msg);
    snprintf(msg, sizeof msg, "%s: double indirect block iff past 16 + n", label);
    CHECK_EQ(d.addr[17] != 0, to > (16U + blksize / 4U) * blksize, msg);
    snprintf(msg, sizeof msg, "%s: what is left reads as written", label);
    CHECK_EQ(check_file(ufs, "/w/t", to, to, 9), 0, msg);
    audit_clean(label);

    CHECK_EQ(ufs_remove(ufs, "/w/t"), UFSD_RC_OK, "cut: removed");
    snprintf(msg, sizeof msg, "%s: the rest goes with the file", label);
    CHECK_EQ(g_disk.sb.total_freeblock, before, msg);
    ufsfree(&ufs);
}

static void
test_shrink(void)
{
    /* 512-byte blocks: 144 blocks are direct + single, then the double. */
    static const unsigned to[] = {
        0, 1, 511, 512, 513, 3U * 512U + 7U, 16U * 512U - 1U, 16U * 512U,
        16U * 512U + 1U, 100U * 512U + 100U, 144U * 512U - 1U, 144U * 512U,
        144U * 512U + 1U, 200U * 512U, 272U * 512U, 272U * 512U + 1U,
        300U * 512U + 5U, 399U * 512U
    };
    unsigned i;

    for (i = 0; i < sizeof to / sizeof to[0]; i++)
        cut(512U, 400U * 512U, to[i]);
    /* A file that does not end on a block boundary, cut inside its last
    ** block and across a boundary. */
    cut(512U, 400U * 512U + 100U, 400U * 512U + 50U);
    cut(512U, 400U * 512U + 100U, 400U * 512U);
    cut(512U, 20U * 512U + 100U, 20U * 512U + 1U);
    cut(512U, 5U * 512U + 100U, 3U * 512U + 1U);
    /* The same file in 1 KB blocks. */
    cut(1024U, 400U * 1024U, 200U * 1024U);
    cut(1024U, 400U * 1024U, 150U * 1024U + 3U);
}

/* ============================================================
** Grow, and holes
** ============================================================ */

static void
test_grow(void)
{
    UFS         *ufs = start(512U, 3000U, 1, 50.0);
    UFSFILE     *fp;
    UFSD_DINODE  d;
    unsigned     free0;

    CHECK(ufs != NULL, "grow: session");
    if (!ufs) return;

    /* 1000 bytes, then 5000: the hole starts inside block 1. */
    fp = ufs_fopen(ufs, "/w/g", "w");
    CHECK(fp != NULL, "grow: opened");
    if (!fp) {
        ufsfree(&ufs);
        return;
    }
    CHECK_EQ(put_handle(fp, 1000U, 4), 1000U, "grow: written");
    free0 = g_disk.sb.total_freeblock;
    CHECK_EQ(ufs_ftruncate(fp, 5000U), UFSD_RC_OK, "grow: to 5000");
    ufs_fclose(&fp);
    CHECK_EQ(inode_of(ufs, "/w/g", &d), 0, "grow: inode readable");
    CHECK_EQ(d.filesize, 5000U, "grow: size");
    CHECK_EQ(held_blocks(&d), 2U, "grow: no block taken");
    CHECK_EQ(g_disk.sb.total_freeblock, free0, "grow: free count");
    CHECK_EQ(check_file(ufs, "/w/g", 5000U, 1000U, 4), 0,
             "grow: reads as written, then zeros up to 5000");

    /* An empty file to 100000 bytes: nothing allocated. */
    fp = ufs_fopen(ufs, "/w/e", "w");
    CHECK(fp != NULL, "grow: empty file");
    if (fp) {
        free0 = g_disk.sb.total_freeblock;
        CHECK_EQ(ufs_ftruncate(fp, 100000U), UFSD_RC_OK, "grow: empty to 100000");
        ufs_fclose(&fp);
        CHECK_EQ(g_disk.sb.total_freeblock, free0, "grow: empty, no block taken");
        CHECK_EQ(inode_of(ufs, "/w/e", &d), 0, "grow: empty, inode readable");
        CHECK_EQ(d.filesize, 100000U, "grow: empty, size");
        CHECK_EQ(held_blocks(&d), 0, "grow: empty, holds nothing");
        CHECK_EQ(check_file(ufs, "/w/e", 100000U, 0, 4), 0,
                 "grow: empty, reads as zeros");
    }

    /* A hole across the double indirect boundary. */
    fp = ufs_fopen(ufs, "/w/h", "w");
    CHECK(fp != NULL, "grow: hole file");
    if (fp) {
        CHECK_EQ(ufs_ftruncate(fp, 300U * 512U), UFSD_RC_OK, "grow: to 300 blocks");
        ufs_fclose(&fp);
        CHECK_EQ(check_file(ufs, "/w/h", 300U * 512U, 0, 4), 0,
                 "grow: 300 blocks of zeros");
    }

    audit_clean("grow");
    ufsfree(&ufs);
}

/* Shrink inside a block, grow again: what was cut away does not come back. */
static void
test_cut_then_grow(void)
{
    UFS     *ufs = start(512U, 3000U, 1, 50.0);
    UFSFILE *fp;
    unsigned i;
    unsigned lens[] = { 700U, 1024U, 513U, 1U };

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
        CHECK_EQ(check_file(ufs, "/w/r", 1500U, lens[i], 6), 0, msg);
    }
    audit_clean("regrow");
    ufsfree(&ufs);
}

/* A write past a hole: the file position did not move with the size. */
static void
test_write_past_hole(void)
{
    UFS          *ufs = start(512U, 3000U, 1, 50.0);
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
    before = g_disk.sb.total_freeblock;
    CHECK_EQ(ufs_ftruncate(fp, 0), UFSD_RC_OK, "hole: cut to zero");
    CHECK_EQ(g_disk.sb.total_freeblock, before + 10U,
             "hole: the ten blocks are free");
    /* The position is still 5000: the next write leaves 5000 bytes of hole. */
    memset(tail, 0xA5, sizeof tail);
    CHECK_EQ(ufs_fwrite(tail, 1, 10U, fp), 10U, "hole: ten bytes at 5000");
    ufs_fclose(&fp);

    CHECK_EQ(inode_of(ufs, "/w/p", &d), 0, "hole: inode readable");
    CHECK_EQ(d.filesize, 5010U, "hole: size");
    CHECK_EQ(held_blocks(&d), 1U, "hole: one block, the others are holes");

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
    audit_clean("hole");
    ufsfree(&ufs);
}

/* The same size changes nothing. */
static void
test_same_size(void)
{
    UFS     *ufs = start(512U, 3000U, 1, 50.0);
    UFSFILE *fp;
    SNAP     s;

    CHECK(ufs != NULL, "same: session");
    if (!ufs) return;
    fp = ufs_fopen(ufs, "/w/s", "w");
    CHECK(fp != NULL, "same: opened");
    if (fp) {
        CHECK_EQ(put_handle(fp, 300U * 512U + 5U, 3), 300U * 512U + 5U,
                 "same: written");
        snap_take(ufs, "/w/s", &s);
        CHECK_EQ(ufs_ftruncate(fp, 300U * 512U + 5U), UFSD_RC_OK,
                 "same: to the size it has");
        CHECK(snap_same(ufs, "/w/s", &s), "same: nothing changed");
        ufs_fclose(&fp);
    }
    CHECK_EQ(check_file(ufs, "/w/s", 300U * 512U + 5U, 300U * 512U + 5U, 3), 0,
             "same: reads as written");
    ufsfree(&ufs);
}

/* ============================================================
** Refusals
** ============================================================ */

static void
test_errors(void)
{
    UFS         *ufs = start(512U, 3000U, 1, 50.0);
    UFSFILE     *fp;
    UFSDDESC    *dd;
    SNAP         s;
    int          fd, rfd;
    unsigned     max_bytes;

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

    /* A length the file cannot reach: 16 + 128 + 128 x 128 blocks of 512. */
    max_bytes = (16U + 128U + 128U * 128U) * 512U;
    CHECK_EQ(srv_trunc(fd, max_bytes), UFSD_RC_OK, "errors: the largest size");
    CHECK_EQ(srv_trunc(fd, max_bytes + 1U), UFSD_RC_NOSPACE,
             "errors: one byte past the largest size");
    CHECK_EQ(srv_trunc(fd, 0xFFFFFFFFU), UFSD_RC_NOSPACE, "errors: 4 GB - 1");
    CHECK_EQ(srv_trunc(fd, 2000U), UFSD_RC_OK, "errors: back to 2000");
    CHECK(snap_same(ufs, "/w/f", &s), "errors: and the file is as it was");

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
    audit_clean("errors");
    ufsfree(&ufs);
}

/* An indirect block that cannot be read: the file is as it was, with its
** size and every pointer. */
static void
test_unreadable(void)
{
    UFS         *ufs = start(512U, 3000U, 1, 50.0);
    UFSD_DINODE  d;
    SNAP         s;
    unsigned    *dbl;
    int          fd;

    CHECK(ufs != NULL, "unreadable: session");
    if (!ufs) return;
    CHECK_EQ(put_file(ufs, "/w/u", 400U * 512U, 5), 400U * 512U, "unreadable: written");
    CHECK_EQ(inode_of(ufs, "/w/u", &d), 0, "unreadable: inode readable");

    /* The second single indirect block under the double one points outside
    ** the volume. */
    dbl = (unsigned *)sector(d.addr[17]);
    dbl[1] = g_nblk + 7U;
    snap_take(ufs, "/w/u", &s);

    /* FOPEN for writing would truncate the file: open it for reading and
    ** make the handle a writing one in the table. */
    fd = srv_open_mode("/w/u", UFSD_OPEN_READ);
    CHECK(fd >= 0, "unreadable: opened");
    if (fd >= 0) {
        g_gfiles[g_sess.fd_table[fd].gfile_idx].open_mode = UFSD_OPEN_WRITE;
        CHECK_EQ(srv_trunc(fd, 20U * 512U), UFSD_RC_IO,
                 "unreadable: the cut is refused with I/O");
        CHECK(snap_same(ufs, "/w/u", &s),
              "unreadable: no block taken or given, size and pointers kept");
        srv_close(fd);
    }
    ufsfree(&ufs);
}

/* ============================================================
** libufs: write-behind
** ============================================================ */

static void
test_writebehind(void)
{
    UFS         *ufs = start(512U, 3000U, 1, 50.0);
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
    ufsfree(&ufs);
}

/* ============================================================
** An unlinked file that is still open
** ============================================================ */

static void
test_unlinked_open(void)
{
    UFS     *ufs = start(512U, 3000U, 1, 50.0);
    unsigned before, w, i;
    int      fd;
    unsigned char data[512];

    CHECK(ufs != NULL, "unlinked: session");
    if (!ufs) return;
    before = g_disk.sb.total_freeblock;

    fd = srv_open("/w/o");
    CHECK(fd >= 0, "unlinked: opened");
    if (fd < 0) {
        ufsfree(&ufs);
        return;
    }
    memset(data, 7, sizeof data);
    for (i = 0; i < 200U; i++) srv_write(fd, data, sizeof data, &w);
    CHECK_EQ(ufs_remove(ufs, "/w/o"), UFSD_RC_OK, "unlinked: removed while open");
    CHECK(g_disk.sb.total_freeblock < before, "unlinked: its blocks are still held");
    CHECK_EQ(srv_trunc(fd, 20U * 512U), UFSD_RC_OK, "unlinked: cut while open");
    CHECK(g_disk.sb.total_freeblock < before - 19U, "unlinked: 20 blocks still held");
    srv_close(fd);
    CHECK_EQ(g_disk.sb.total_freeblock, before,
             "unlinked: the last close gives everything back");
    audit_clean("unlinked");
    ufsfree(&ufs);
}

/* ============================================================
** 100 MB, 4 KB blocks
** ============================================================ */

static void
test_100mb(void)
{
    enum { MB100 = 100 * 1024 * 1024, MB40 = 40 * 1024 * 1024 };
    UFS         *ufs = start(4096U, 26000U, 1, 1.0);
    UFSFILE     *fp;
    UFSD_DINODE  d;
    unsigned     before, free0, taken;

    CHECK(ufs != NULL, "100 MB: session and /w");
    if (!ufs) return;
    before = g_disk.sb.total_freeblock;

    fp = ufs_fopen(ufs, "/w/big", "w");
    CHECK(fp != NULL, "100 MB: opened");
    if (!fp) {
        ufsfree(&ufs);
        return;
    }
    CHECK_EQ(put_handle(fp, MB100, 11), (unsigned)MB100, "100 MB: written");
    CHECK_EQ(check_file(ufs, "/w/big", MB100, MB100, 11), 0,
             "100 MB: read back as written");
    audit_clean("100 MB");

    /* Cut to 40 MB: through the double indirect block. */
    CHECK_EQ(ufs_ftruncate(fp, MB40), UFSD_RC_OK, "100 MB: cut to 40 MB");
    CHECK_EQ(inode_of(ufs, "/w/big", &d), 0, "100 MB: inode readable");
    CHECK_EQ(d.filesize, (unsigned)MB40, "100 MB: size 40 MB");
    CHECK_EQ(held_blocks(&d), blocks_for(MB40), "100 MB: holds the blocks of 40 MB");
    CHECK_EQ(g_disk.sb.total_freeblock, before - blocks_for(MB40),
             "100 MB: the rest is free");
    CHECK_EQ(check_file(ufs, "/w/big", MB40, MB40, 11), 0,
             "100 MB: 40 MB read back as written");
    audit_clean("100 MB, cut to 40 MB");

    /* And back to 100 MB: a hole of 60 MB, no block taken. */
    CHECK_EQ(ufs_ftruncate(fp, MB100), UFSD_RC_OK, "100 MB: grown to 100 MB");
    CHECK_EQ(g_disk.sb.total_freeblock, before - blocks_for(MB40),
             "100 MB: the hole takes no block");
    CHECK_EQ(check_file(ufs, "/w/big", MB100, MB40, 11), 0,
             "100 MB: 40 MB as written, then zeros");

    CHECK_EQ(ufs_ftruncate(fp, 0), UFSD_RC_OK, "100 MB: cut to zero");
    ufs_fclose(&fp);
    CHECK_EQ(g_disk.sb.total_freeblock, before, "100 MB: every block given back");
    CHECK_EQ(ufs_remove(ufs, "/w/big"), UFSD_RC_OK, "100 MB: removed");
    CHECK_EQ(g_disk.sb.total_freeblock, before, "100 MB: and still");

    /* A scan finds every free block free, and none twice. */
    CHECK_EQ(ufsd_sb_rebuild_free(&g_disk), UFSD_RC_OK, "100 MB: REBUILD");
    free0 = unreferenced_blocks();
    taken = put_file(ufs, "/w/fill", 120U * 1024U * 1024U, 12);
    CHECK_EQ(inode_of(ufs, "/w/fill", &d), 0, "100 MB: fill inode readable");
    printf("  100 MB: %u blocks free, the filler file got %u bytes\n", free0, taken);
    CHECK_EQ(held_blocks(&d), free0, "100 MB: the filler file got every free block");
    CHECK_EQ(unreferenced_blocks(), 0, "100 MB: none left");
    audit_clean("100 MB, after the fill");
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
