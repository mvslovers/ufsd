/* TSTUFSDI - double indirect blocks, block-range truncation, directories on
** the single indirect block (#211)
**
** Host-only.  The fixture is ufsvol.h, the one of TSTUFSBA: libufs writes
** through the real file, directory, block map, inode and allocator layers
** over a RAM volume; only iefssreq() and the block device are stand-ins.
**
** What is under test, with 512-byte blocks unless it says otherwise (128
** entries per indirect block: 16 direct blocks, then 128 through the single
** indirect block, then 128 x 128 through the double indirect block):
**
**   - a file across the single/double boundary reads back as written, no
**     block is referenced twice, the free block scan and REBUILD count the
**     double indirect block, its single indirect blocks and their entries;
**   - remove gives every block back, indirect ones included;
**   - a directory grows past its 16 direct blocks, into the single and the
**     double indirect block; lookup, remove, reuse of freed slots, rmdir;
**   - a volume that fills up while the double indirect chain is built leaves
**     no block taken: the chain of the failing call is given back;
**   - the block-range truncation helper frees exactly the blocks from an
**     index on, and the indirect blocks that become empty;
**   - a 100 MB file (4 KB blocks) is written, read back, compared and
**     removed; a scan afterwards finds every free block free, none twice.
*/

#include "ufsvol.h"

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

/* The inode behind a path. */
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

/* ============================================================
** Files by content: block i of file `id` is fill(.., id, i)
** ============================================================ */

#define CHUNK 4096U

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

/* Writes nbytes in calls of 4096.  Returns the bytes written. */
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

/* Reads the file back; returns the number of calls whose data differ from
** what put_file() wrote or came back short, and a file that is longer or
** shorter than nbytes counts one more. */
static unsigned
check_file(UFS *ufs, const char *path, unsigned nbytes, int id)
{
    unsigned char buf[CHUNK], want[CHUNK];
    UFSFILE      *fp = ufs_fopen(ufs, path, "r");
    unsigned      off = 0, n, got, bad = 0;

    if (!fp) return 1;
    while (off < nbytes) {
        n = nbytes - off < CHUNK ? nbytes - off : CHUNK;
        got = ufs_fread(buf, 1, n, fp);
        fill(want, n, id, (int)(off / CHUNK));
        if (got != n || memcmp(buf, want, n) != 0) {
            bad++;
            if (got != n) break;
        }
        off += n;
    }
    if (ufs_fread(buf, 1, 1, fp) != 0) bad++;      /* nothing past the end */
    ufs_fclose(&fp);
    return bad;
}

/* Fills the volume with files of at most 16 blocks (direct only), one block
** per call, until `left` blocks are unreferenced. */
static void
leave_free(unsigned left)
{
    unsigned char *data = (unsigned char *)calloc(1, g_blk);
    unsigned       w, n, nfile = 0;
    char           path[32];
    int            fd;

    while (unreferenced_blocks() > left && nfile < 4000U) {
        snprintf(path, sizeof path, "/w/f%u", nfile++);
        fd = srv_open(path);
        if (fd < 0) break;
        for (n = 0; n < 16U && unreferenced_blocks() > left; n++)
            if (srv_write(fd, data, g_blk, &w) != UFSD_RC_OK) break;
        srv_close(fd);
    }
    g_disk.sb.nfreeblock = 0;                   /* the next alloc scans */
    free(data);
}

/* Writes one block per call into /w/z0 (which exists already, so that no
** directory block is needed) until the volume is full or the file has its 16
** direct blocks; returns the blocks taken. */
static unsigned
take_all(void)
{
    unsigned char *data = (unsigned char *)calloc(1, g_blk);
    unsigned       w, taken = 0, n;
    int            fd;

    fd = srv_open("/w/z0");
    if (fd >= 0) {
        for (n = 0; n < 16U; n++) {
            if (srv_write(fd, data, g_blk, &w) != UFSD_RC_OK) break;
            taken++;
        }
        srv_close(fd);
    }
    free(data);
    return taken;
}

/* ============================================================
** A file across the single/double boundary
** ============================================================ */

static void
test_boundary(void)
{
    static const unsigned nb[] = { 144, 145, 150, 272, 273, 400 };
    UFS         *ufs = start(512U, 3000U, 0, 50.0);
    UFSD_DINODE  d;
    unsigned     i;
    char         path[32], msg[160];

    CHECK(ufs != NULL, "boundary: session and /w");
    if (!ufs) return;

    for (i = 0; i < sizeof nb / sizeof nb[0]; i++) {
        snprintf(path, sizeof path, "/w/b%u", nb[i]);
        snprintf(msg, sizeof msg, "boundary: %u blocks written", nb[i]);
        CHECK_EQ(put_file(ufs, path, nb[i] * 512U, (int)i), nb[i] * 512U, msg);
    }
    printf("  boundary: %u scans\n", g_scans);
    CHECK(g_scans > 0, "boundary: the scan path ran");
    audit_clean("boundary");

    for (i = 0; i < sizeof nb / sizeof nb[0]; i++) {
        snprintf(path, sizeof path, "/w/b%u", nb[i]);
        snprintf(msg, sizeof msg, "boundary: %u blocks read back as written",
                 nb[i]);
        CHECK_EQ(check_file(ufs, path, nb[i] * 512U, (int)i), 0, msg);
        snprintf(msg, sizeof msg, "boundary: %u blocks, inode readable", nb[i]);
        CHECK_EQ(inode_of(ufs, path, &d), 0, msg);
        snprintf(msg, sizeof msg, "boundary: %u blocks, addr[17] set iff "
                 "past the single indirect range", nb[i]);
        CHECK_EQ(d.addr[17] != 0, nb[i] > 144U, msg);
    }

    /* REBUILD must count the double indirect chain: files written after it
    ** may not take a block of the old ones. */
    CHECK_EQ(ufsd_sb_rebuild_free(&g_disk), UFSD_RC_OK, "boundary: REBUILD ran");
    audit_clean("boundary after REBUILD");
    CHECK_EQ(put_file(ufs, "/w/after", 300U * 512U, 77), 300U * 512U,
             "boundary: a file after REBUILD");
    audit_clean("boundary, file after REBUILD");
    for (i = 0; i < sizeof nb / sizeof nb[0]; i++) {
        snprintf(path, sizeof path, "/w/b%u", nb[i]);
        snprintf(msg, sizeof msg, "boundary: %u blocks still intact", nb[i]);
        CHECK_EQ(check_file(ufs, path, nb[i] * 512U, (int)i), 0, msg);
    }
    CHECK_EQ(check_file(ufs, "/w/after", 300U * 512U, 77), 0,
             "boundary: the file after REBUILD reads back");
    ufsfree(&ufs);
}

/* Remove gives back every block: data, single and double indirect. */
static void
test_remove_gives_back(void)
{
    UFS         *ufs = start(512U, 3000U, 1, 50.0);
    UFSD_DINODE  d;
    unsigned     before, after, held;

    CHECK(ufs != NULL, "remove: session and /w");
    if (!ufs) return;

    before = g_disk.sb.total_freeblock;
    CHECK_EQ(put_file(ufs, "/w/big", 400U * 512U, 5), 400U * 512U,
             "remove: 400 blocks written");
    CHECK_EQ(inode_of(ufs, "/w/big", &d), 0, "remove: inode readable");
    held = held_blocks(&d);
    /* 400 data blocks; 16 direct + 128 single + 256 double = 2 single
    ** blocks under the double; plus the single and the double block. */
    CHECK_EQ(held, 400U + 1U + 1U + 2U, "remove: data + indirect blocks held");
    CHECK_EQ(before - g_disk.sb.total_freeblock, held,
             "remove: the free count dropped by what the inode holds");

    CHECK_EQ(ufs_remove(ufs, "/w/big"), UFSD_RC_OK, "remove: removed");
    after = g_disk.sb.total_freeblock;
    CHECK_EQ(after, before, "remove: every block is given back");
    audit_clean("remove");
    ufsfree(&ufs);
}

/* ============================================================
** Directories past their 16 direct blocks
** ============================================================ */

static void
ename(char *out, size_t n, const char *pre, unsigned i)
{
    snprintf(out, n, "/d/%s%04u", pre, i);
}

static unsigned
create_entries(UFS *ufs, const char *pre, unsigned from, unsigned to)
{
    char     path[48];
    UFSFILE *fp;
    unsigned i, bad = 0;

    for (i = from; i < to; i++) {
        ename(path, sizeof path, pre, i);
        fp = ufs_fopen(ufs, path, "w");
        if (!fp) { bad++; continue; }
        ufs_fclose(&fp);
    }
    return bad;
}

static unsigned
missing_entries(UFS *ufs, const char *pre, unsigned from, unsigned to,
                unsigned step)
{
    char     path[48];
    UFSDLIST st;
    unsigned i, bad = 0;

    for (i = from; i < to; i += step) {
        ename(path, sizeof path, pre, i);
        if (ufs_stat(ufs, path, &st) != UFSD_RC_OK) bad++;
    }
    return bad;
}

static unsigned
list_entries(UFS *ufs, const char *path)
{
    UFSDDESC *dd = ufs_diropen(ufs, path, NULL);
    unsigned  n = 0;

    if (!dd) return 0xFFFFFFFFU;
    while (ufs_dirread(dd) != NULL) n++;
    ufs_dirclose(&dd);
    return n;
}

static void
test_directory_growth(void)
{
    UFS         *ufs = start(512U, 4000U, 1, 50.0);
    UFSD_DINODE  d;
    unsigned     before_mkdir, i, fsize;
    char         path[48];
    UFSDLIST     st;

    CHECK(ufs != NULL, "directory: session and /w");
    if (!ufs) return;
    before_mkdir = g_disk.sb.total_freeblock;
    CHECK_EQ(ufs_mkdir(ufs, "/d"), UFSD_RC_OK, "directory: mkdir /d");

    /* 8 entries per 512-byte block, 2 taken by "." and "..": 16 direct
    ** blocks hold 126 more entries. */
    CHECK_EQ(create_entries(ufs, "e", 0, 300), 0,
             "directory: 300 entries created (past the 16 direct blocks)");
    CHECK_EQ(inode_of(ufs, "/d", &d), 0, "directory: inode readable");
    CHECK(d.addr[16] != 0, "directory: the single indirect block is in use");
    CHECK_EQ(missing_entries(ufs, "e", 0, 300, 1), 0,
             "directory: all 300 entries found by lookup");
    CHECK_EQ(list_entries(ufs, "/d"), 302U,
             "directory: a listing shows all 300 entries and . and ..");

    /* Past 16 + 128 blocks: the double indirect block. */
    CHECK_EQ(create_entries(ufs, "e", 300, 1300), 0,
             "directory: 1300 entries created (past the single indirect block)");
    CHECK_EQ(inode_of(ufs, "/d", &d), 0, "directory: inode readable");
    CHECK(d.addr[17] != 0, "directory: the double indirect block is in use");
    CHECK_EQ(missing_entries(ufs, "e", 0, 1300, 1), 0,
             "directory: all 1300 entries found by lookup");
    CHECK_EQ(list_entries(ufs, "/d"), 1302U,
             "directory: a listing shows all 1300 entries and . and ..");
    CHECK_EQ(ufs_stat(ufs, "/d/e9999", &st) != UFSD_RC_OK, 1,
             "directory: a name that is not there is not found");
    audit_clean("directory");

    /* Remove every second entry; the freed slots are reused, the
    ** directory does not grow. */
    fsize = d.filesize;
    for (i = 0; i < 1300; i += 2) {
        ename(path, sizeof path, "e", i);
        if (ufs_remove(ufs, path) != UFSD_RC_OK) break;
    }
    CHECK_EQ(i, 1300U, "directory: every second entry removed");
    CHECK_EQ(missing_entries(ufs, "e", 1, 1300, 2), 0,
             "directory: the other half is still found");
    CHECK_EQ(ufs_stat(ufs, "/d/e0000", &st) != UFSD_RC_OK, 1,
             "directory: a removed entry is gone");
    CHECK_EQ(create_entries(ufs, "n", 0, 650), 0,
             "directory: 650 entries into the freed slots");
    CHECK_EQ(inode_of(ufs, "/d", &d), 0, "directory: inode readable");
    CHECK_EQ(d.filesize, fsize, "directory: the freed slots were reused");
    CHECK_EQ(list_entries(ufs, "/d"), 1302U,
             "directory: 650 + 650 entries and . and ..");

    /* rmdir refuses while there are entries, then works. */
    CHECK_EQ(ufs_rmdir(ufs, "/d") != UFSD_RC_OK, 1,
             "directory: rmdir of a directory with entries is refused");
    for (i = 1; i < 1300; i += 2) {
        ename(path, sizeof path, "e", i);
        if (ufs_remove(ufs, path) != UFSD_RC_OK) break;
    }
    CHECK_EQ(i, 1301U, "directory: the rest of the old entries removed");
    for (i = 0; i < 650; i++) {
        ename(path, sizeof path, "n", i);
        if (ufs_remove(ufs, path) != UFSD_RC_OK) break;
    }
    CHECK_EQ(i, 650U, "directory: the new entries removed");
    CHECK_EQ(list_entries(ufs, "/d"), 2U, "directory: only . and .. left");
    CHECK_EQ(ufs_rmdir(ufs, "/d"), UFSD_RC_OK, "directory: rmdir");
    CHECK_EQ(g_disk.sb.total_freeblock, before_mkdir,
             "directory: every block of the directory is given back");
    audit_clean("directory after rmdir");
    ufsfree(&ufs);
}

/* ============================================================
** The volume fills up while the chain is built
** ============================================================ */

/* A file of `boundary` blocks, then one more block, with `left` free blocks
** when the last block is asked for.  The block at the boundary needs `need`
** blocks (indirect blocks and the data block). */
static void
chain_full(unsigned boundary, unsigned need, unsigned left)
{
    UFS           *ufs = start(512U, 700U, 0, 50.0);
    unsigned char *data = (unsigned char *)calloc(1, 4096U);
    unsigned       w = 99, total0, total1, taken;
    unsigned       setup = boundary + 1U + (boundary > 144U ? 2U + (boundary - 272U) / 128U : 0U);
    int            fd, rc, i;
    char           label[80];
    AUDIT          a;

    snprintf(label, sizeof label, "chain full (boundary %u, %u of %u free)",
             boundary, left, need);
    CHECK(ufs != NULL, "chain full: session and /w");
    if (!ufs) {
        free(data);
        return;
    }

    /* The file up to the boundary holds its data blocks, the single indirect
    ** block, and for the second boundary the double and two single blocks
    ** (the single indirect block is counted in `setup` already). */
    /* Both names exist before the volume is filled: a name that has to be
    ** added later might need a directory block of its own. */
    srv_close(srv_open("/w/z0"));
    srv_close(srv_open("/w/t"));
    leave_free(setup + left);
    CHECK_EQ(unreferenced_blocks(), setup + left, "chain full: volume prepared");

    fd = srv_open("/w/t");
    rc = UFSD_RC_OK;
    for (i = 0; i < (int)boundary / 8 && rc == UFSD_RC_OK; i++)
        rc = srv_write(fd, data, 4096U, &w);
    CHECK_EQ(rc, UFSD_RC_OK, "chain full: the file is written up to the boundary");
    CHECK_EQ(unreferenced_blocks(), left, "chain full: free blocks as planned");

    total0 = g_disk.sb.total_freeblock;
    rc = srv_write(fd, data, 512U, &w);
    srv_close(fd);
    total1 = g_disk.sb.total_freeblock;

    if (left >= need) {
        snprintf(label, sizeof label, "chain full (boundary %u, %u of %u free): "
                 "the block is written", boundary, left, need);
        CHECK_EQ(rc, UFSD_RC_OK, label);
        CHECK_EQ(w, 512U, "chain full: all 512 bytes");
        CHECK_EQ(unreferenced_blocks(), left - need, "chain full: blocks taken");
    } else {
        snprintf(label, sizeof label, "chain full (boundary %u, %u of %u free): "
                 "the block is refused", boundary, left, need);
        CHECK_EQ(rc, UFSD_RC_NOSPACE, label);
        CHECK_EQ(w, 0, "chain full: nothing written");
        CHECK_EQ(total1, total0, "chain full: the failing call took no block");
        CHECK_EQ(unreferenced_blocks(), left, "chain full: no block referenced");
        /* Nothing leaked: the blocks that were free can all be had. */
        g_disk.sb.nfreeblock = 0;
        taken = take_all();
        CHECK_EQ(taken, left, "chain full: every free block can still be had");
    }
    audit(&a);
    CHECK_EQ(a.shared, 0, "chain full: no block referenced twice");
    CHECK_EQ(a.cache_used, 0, "chain full: no free-cache block is in use");
    free(data);
    ufsfree(&ufs);
}

static void
test_chain_full(void)
{
    unsigned left;

    for (left = 0; left <= 3U; left++)
        chain_full(144U, 3U, left);       /* double + single + data    */
    for (left = 0; left <= 2U; left++)
        chain_full(272U, 2U, left);       /* second single + data      */
}

/* ============================================================
** The block-range truncation helper
** ============================================================ */

/* Blocks a file of k data blocks holds, 512-byte blocks (n = 128). */
static unsigned
blocks_for(unsigned k)
{
    unsigned held = k;

    if (k > 16U) held += 1U;                           /* single indirect */
    if (k > 144U) held += 1U + (k - 144U + 127U) / 128U;  /* double + singles */
    return held;
}

static void
truncate_to(unsigned k)
{
    UFS         *ufs = start(512U, 3000U, 1, 50.0);
    UFSDLIST     st;
    UFSD_DINODE  d;
    unsigned     before, held, expect;
    char         msg[160];

    snprintf(msg, sizeof msg, "free from %u: session and /w", k);
    CHECK(ufs != NULL, msg);
    if (!ufs) return;

    before = g_disk.sb.total_freeblock;
    CHECK_EQ(put_file(ufs, "/w/t", 400U * 512U, 9), 400U * 512U, "free from: written");
    CHECK_EQ(ufs_stat(ufs, "/w/t", &st), UFSD_RC_OK, "free from: stat");
    CHECK_EQ(ufsd_ino_read(&g_disk, st.inode_number, &d), UFSD_RC_OK,
             "free from: inode read");

    CHECK_EQ(ufsd_bmap_free_from(&g_disk, &d, k), UFSD_RC_OK, "free from: ran");
    if (k < 400U) d.filesize = k * 512U;
    CHECK_EQ(ufsd_ino_write(&g_disk, st.inode_number, &d), UFSD_RC_OK,
             "free from: inode written");

    expect = blocks_for(k < 400U ? k : 400U);
    held   = held_blocks(&d);
    snprintf(msg, sizeof msg, "free from %u: the inode holds %u blocks", k, expect);
    CHECK_EQ(held, expect, msg);
    snprintf(msg, sizeof msg, "free from %u: the others went to the free count", k);
    CHECK_EQ(g_disk.sb.total_freeblock, before - expect, msg);
    snprintf(msg, sizeof msg, "free from %u: single indirect block iff past 16", k);
    CHECK_EQ(d.addr[16] != 0, k > 16U, msg);
    snprintf(msg, sizeof msg, "free from %u: double indirect block iff past 144", k);
    CHECK_EQ(d.addr[17] != 0, k > 144U, msg);
    snprintf(msg, sizeof msg, "free from %u: what is left reads back", k);
    CHECK_EQ(check_file(ufs, "/w/t", (k < 400U ? k : 400U) * 512U, 9), 0, msg);
    audit_clean("free from");

    /* Again from the same index: nothing more to do. */
    CHECK_EQ(ufsd_bmap_free_from(&g_disk, &d, k), UFSD_RC_OK, "free from: again");
    CHECK_EQ(held_blocks(&d), expect, "free from: again changes nothing");
    CHECK_EQ(g_disk.sb.total_freeblock, before - expect,
             "free from: again frees nothing");

    CHECK_EQ(ufs_remove(ufs, "/w/t"), UFSD_RC_OK, "free from: removed");
    CHECK_EQ(g_disk.sb.total_freeblock, before, "free from: the rest goes with it");
    ufsfree(&ufs);
}

static void
test_free_from(void)
{
    static const unsigned at[] = { 5000, 400, 399, 300, 273, 272, 271, 150,
                                   145, 144, 143, 100, 17, 16, 15, 1, 0 };
    unsigned i;

    for (i = 0; i < sizeof at / sizeof at[0]; i++)
        truncate_to(at[i]);
}

/* An indirect block that cannot be read keeps its pointer: what is behind it
** stays reachable, and the helper says so. */
static void
test_indirect_unreadable(void)
{
    UFSD_DINODE d;
    unsigned    phys = 7;
    UFS        *ufs = start(512U, 3000U, 1, 50.0);

    CHECK(ufs != NULL, "unreadable: session");
    if (!ufs) return;

    memset(&d, 0, sizeof d);
    d.addr[16] = g_nblk + 5U;
    CHECK_EQ(ufsd_bmap_resolve(&g_disk, &d, 20U, &phys), UFSD_RC_IO,
             "unreadable: resolve through a bad single indirect block");
    CHECK_EQ(phys, 0, "unreadable: and gives no block");
    CHECK_EQ(ufsd_bmap_free_all(&g_disk, &d), UFSD_RC_IO,
             "unreadable: free_all through a bad single indirect block");
    CHECK_EQ(d.addr[16], g_nblk + 5U, "unreadable: the pointer is kept");

    memset(&d, 0, sizeof d);
    d.addr[17] = g_nblk + 5U;
    CHECK_EQ(ufsd_bmap_resolve(&g_disk, &d, 200U, &phys), UFSD_RC_IO,
             "unreadable: resolve through a bad double indirect block");
    CHECK_EQ(ufsd_bmap_free_from(&g_disk, &d, 150U), UFSD_RC_IO,
             "unreadable: free_from through a bad double indirect block");
    CHECK_EQ(d.addr[17], g_nblk + 5U, "unreadable: the pointer is kept");

    /* A double indirect block that lists a good and a bad single indirect
    ** block: the read error comes before anything is given back. */
    {
        unsigned  base = g_disk.sb.datablock_start;
        unsigned *dbl  = (unsigned *)sector(base + 10U);
        unsigned *sgl  = (unsigned *)sector(base + 11U);
        unsigned  tf   = g_disk.sb.total_freeblock;

        memset(&d, 0, sizeof d);
        d.addr[0]  = base + 20U;
        d.addr[16] = base + 12U;
        d.addr[17] = base + 10U;
        memset(sector(base + 12U), 0, g_blk);
        ((unsigned *)sector(base + 12U))[0] = base + 21U;
        memset(dbl, 0, g_blk);
        memset(sgl, 0, g_blk);
        sgl[0] = base + 22U;
        sgl[1] = base + 23U;
        dbl[3] = base + 11U;
        dbl[5] = g_nblk + 9U;
        CHECK_EQ(ufsd_bmap_free_all(&g_disk, &d), UFSD_RC_IO,
                 "unreadable: free_all through a bad single under the double");
        CHECK_EQ(g_disk.sb.total_freeblock, tf,
                 "unreadable: no block was given back");
        CHECK_EQ(d.addr[0], base + 20U, "unreadable: the direct block stays");
        CHECK_EQ(d.addr[16], base + 12U, "unreadable: the single block stays");
        CHECK_EQ(d.addr[17], base + 10U, "unreadable: the double block stays");
        CHECK_EQ(dbl[3], base + 11U, "unreadable: the good single stays listed");
        CHECK_EQ(sgl[0], base + 22U, "unreadable: and its entries stay");
    }
    ufsfree(&ufs);
}

/* ============================================================
** 100 MB, 4 KB blocks
** ============================================================ */

static void
test_100mb(void)
{
    enum { MB100 = 100 * 1024 * 1024 };
    UFS         *ufs = start(4096U, 26000U, 1, 1.0);
    UFSD_DINODE  d;
    unsigned     before, free0, taken;
    unsigned     held;

    CHECK(ufs != NULL, "100 MB: session and /w");
    if (!ufs) return;
    before = g_disk.sb.total_freeblock;

    CHECK_EQ(put_file(ufs, "/w/big", MB100, 11), (unsigned)MB100,
             "100 MB: written");
    CHECK_EQ(inode_of(ufs, "/w/big", &d), 0, "100 MB: inode readable");
    CHECK_EQ(d.filesize, (unsigned)MB100, "100 MB: size");
    held = held_blocks(&d);
    /* 25600 data blocks; 16 direct, 1024 single, 24560 double = 24 single
    ** blocks under the double; plus the single and the double block. */
    CHECK_EQ(held, 25600U + 1U + 1U + 24U, "100 MB: data and indirect blocks");
    CHECK_EQ(check_file(ufs, "/w/big", MB100, 11), 0, "100 MB: read back as written");
    audit_clean("100 MB");

    CHECK_EQ(ufs_remove(ufs, "/w/big"), UFSD_RC_OK, "100 MB: removed");
    CHECK_EQ(g_disk.sb.total_freeblock, before, "100 MB: every block given back");

    /* A scan finds every free block free, and none twice: a file that takes
    ** the whole volume gets exactly the blocks no inode holds. */
    CHECK_EQ(ufsd_sb_rebuild_free(&g_disk), UFSD_RC_OK, "100 MB: REBUILD");
    free0 = unreferenced_blocks();
    taken = put_file(ufs, "/w/fill", 120U * 1024U * 1024U, 12);
    CHECK_EQ(inode_of(ufs, "/w/fill", &d), 0, "100 MB: fill inode readable");
    printf("  100 MB: %u blocks free, the filler file got %u bytes\n", free0, taken);
    CHECK_EQ(held_blocks(&d), free0, "100 MB: the filler file got every free block");
    CHECK_EQ(unreferenced_blocks(), 0, "100 MB: none left");
    CHECK_EQ(check_file(ufs, "/w/fill", taken, 12), 0, "100 MB: the filler file reads back");
    audit_clean("100 MB, after the fill");
    ufsfree(&ufs);
}

/* filesize is 32 bits: a write that would pass it is refused, not wrapped. */
static void
test_filesize_limit(void)
{
    UFS           *ufs = start(4096U, 400U, 1, 10.0);
    unsigned char *data = (unsigned char *)calloc(1, 4096U);
    unsigned       w = 99, before;
    int            fd, rc;
    UFSD_DINODE    d;

    CHECK(ufs != NULL, "filesize limit: session and /w");
    if (!ufs) {
        free(data);
        return;
    }
    fd = srv_open("/w/huge");
    CHECK(fd >= 0, "filesize limit: opened");
    if (fd < 0) {
        free(data);
        ufsfree(&ufs);
        return;
    }
    g_gfiles[g_sess.fd_table[fd].gfile_idx].position = 0xFFFFFF00U;
    before = g_disk.sb.total_freeblock;
    rc = srv_write(fd, data, 4096U, &w);
    srv_close(fd);
    CHECK(rc != UFSD_RC_OK, "filesize limit: a write past 4 GB is refused");
    CHECK_EQ(w, 0, "filesize limit: nothing written");
    CHECK_EQ(g_disk.sb.total_freeblock, before, "filesize limit: no block taken");
    CHECK_EQ(inode_of(ufs, "/w/huge", &d), 0, "filesize limit: inode readable");
    CHECK_EQ(d.filesize, 0, "filesize limit: the size did not change");
    free(data);
    ufsfree(&ufs);
}

int
main(void)
{
    printf("TSTUFSDI: double indirect blocks, directories (#211)\n");
    test_boundary();
    test_remove_gives_back();
    test_directory_growth();
    test_chain_full();
    test_filesize_limit();
    test_free_from();
    test_indirect_unreadable();
    test_100mb();
    return mbt_test_summary("TSTUFSDI");
}
