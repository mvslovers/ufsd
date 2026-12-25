/* TSTUFSMK.C - mount ends a free list that has no end mark, once (#201)
**
** Host-only.  The superblock of a RAM volume is read with the real
** ufsd_sb_read(), then the mount-time check ufsd_sb_mount_check() runs, the
** same two calls ufsd_disk_mount_dyn() makes in this order.  Below them are
** the real superblock layer (src/ufsd#sbl.c) and inode layer (src/ufsd#ino.c);
** the block device is a RAM image and wtof() keeps what it is given.
**
** The volume is in the state UFSD 1.5.2 leaves: the free list in the
** superblock is the lowest free blocks in ascending order, and the lowest one
** (freeblock[0]) is a block that was a chain block at format time and lists
** blocks that files use by now.  Such a list has no end mark (freeblock[0] of
** 0), so it must not be left to be read as a chain (#171).
**
** The properties under test:
**
**   - a read/write mount of that volume rebuilds the list, writes the end
**     mark to the volume, and says so with one UFSD158I;
**   - the next mount of the volume does not scan, does not write, and is
**     silent;
**   - a read-only mount never scans and never writes;
**   - a list with the mark, and an empty list, are mounted without a scan;
**   - a scan that fails writes nothing and says so with one UFSD159W.
**
** And for every single read the scan makes (#453), once through REBUILD
** (ufsd_sb_rebuild_free()), an allocation with an empty cache and the mount:
** if that read fails, the scan gives up, and no block of a file is in the
** free list, in storage or on the volume, not even after the superblock is
** written at unmount.
**
** The image and the counters are file statics: this is a test, not an AC(1)
** module.
*/

#include <mbtcheck.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ufsd.h"
#include "ufsfmt.h"

#define BLKSIZE     512U
#define NBLOCKS     300U
#define ILIST_BLKS  4U
#define DATA_START  (UFSD_ILIST_SECTOR + ILIST_BLKS)
#define ROOT_BLK    DATA_START
#define FILE_BLK0   (DATA_START + 1U)       /* direct blocks of the file     */
#define FILE_BLKS   3U
#define IND_BLK     (FILE_BLK0 + FILE_BLKS) /* its indirect block            */
#define IND_DATA    (IND_BLK + 1U)          /* one block behind the indirect */
#define STALE_CHAIN (IND_DATA + 1U)         /* lowest free block             */
#define FILE_INO    3U

static unsigned char g_img[NBLOCKS][BLKSIZE];
static unsigned char g_keep[NBLOCKS][BLKSIZE];  /* image before the mount */

static unsigned g_writes;               /* ufsd_blk_write calls            */
static unsigned g_fail_rsector;         /* ufsd_blk_read fails here        */
static unsigned g_reads;                /* ufsd_blk_read calls             */
static unsigned g_fail_read;            /* this call fails (0 = none)      */

#define MAXMSG 32
static char     g_msg[MAXMSG][160];
static unsigned g_nmsg;

static UFSD_DISK g_disk;

int
ufsd_blk_read(UFSD_DISK *disk, unsigned sector, void *buf)
{
    (void)disk;
    if (++g_reads == g_fail_read) return UFSD_RC_IO;
    if (sector >= NBLOCKS || sector == g_fail_rsector) return UFSD_RC_IO;
    memcpy(buf, g_img[sector], BLKSIZE);
    return UFSD_RC_OK;
}

int
ufsd_blk_write(UFSD_DISK *disk, unsigned sector, void *buf)
{
    (void)disk;
    if (sector >= NBLOCKS) return UFSD_RC_IO;
    g_writes++;
    memcpy(g_img[sector], buf, BLKSIZE);
    return UFSD_RC_OK;
}

void
wtof(const char *text, ...)
{
    va_list ap;

    if (g_nmsg >= MAXMSG) return;
    va_start(ap, text);
    vsnprintf(g_msg[g_nmsg], sizeof g_msg[0], text, ap);
    va_end(ap);
    g_nmsg++;
}

/* How many of the messages kept so far start with this id. */
static unsigned
msgs(const char *id)
{
    unsigned i;
    unsigned n = 0;

    for (i = 0; i < g_nmsg; i++)
        if (strncmp(g_msg[i], id, strlen(id)) == 0) n++;
    return n;
}

static void
put_inode(unsigned ino, const UFSD_DINODE *d)
{
    unsigned ipb = BLKSIZE / UFSD_INODE_SIZE;

    memcpy(g_img[UFSD_ILIST_SECTOR + (ino - 1U) / ipb]
           + ((ino - 1U) % ipb) * UFSD_INODE_SIZE, d, UFSD_INODE_SIZE);
}

static void
put_sb(const UFSD_SB *sb)
{
    memcpy(g_img[1], sb, sizeof *sb);
}

/* Every block an inode of the volume uses, per the image. */
static int
block_in_use(unsigned blk)
{
    return blk == ROOT_BLK
        || (blk >= FILE_BLK0 && blk < FILE_BLK0 + FILE_BLKS)
        || blk == IND_BLK
        || blk == IND_DATA;
}

/* ============================================================
** Fixture: a volume UFSD 1.5.2 left behind
** ============================================================ */

static void
build(int marked, unsigned nfree)
{
    UFSD_SB      sb;
    UFSD_DINODE  d;
    unsigned    *chain;
    unsigned     i;
    unsigned     blk;

    memset(g_img, 0, sizeof g_img);
    memset(&g_disk, 0, sizeof g_disk);
    g_writes       = 0;
    g_fail_rsector = 0;
    g_reads        = 0;
    g_fail_read    = 0;
    g_nmsg         = 0;

    memset(&sb, 0, sizeof sb);
    sb.datablock_start  = DATA_START;
    sb.volume_size      = NBLOCKS;
    sb.inodes_per_block = BLKSIZE / UFSD_INODE_SIZE;
    sb.blksize_shift    = 9U;
    sb.ilist_sector     = UFSD_ILIST_SECTOR;

    memset(&d, 0, sizeof d);
    d.mode     = (unsigned short)(UFSD_IFDIR | 0755U);
    d.nlink    = 2;
    d.filesize = 2U * UFSD_DIRENT_SIZE;
    d.addr[0]  = ROOT_BLK;
    put_inode(UFSD_ROOT_INO, &d);

    memset(&d, 0, sizeof d);
    d.mode     = (unsigned short)(UFSD_IFREG | 0644U);
    d.nlink    = 1;
    d.filesize = (FILE_BLKS + 1U) * BLKSIZE;
    for (i = 0; i < FILE_BLKS; i++)
        d.addr[i] = FILE_BLK0 + i;
    d.addr[UFSD_NADDR_SINDIRECT] = IND_BLK;
    put_inode(FILE_INO, &d);

    chain = (unsigned *)g_img[IND_BLK];       /* the indirect block */
    chain[0] = IND_DATA;

    /* The lowest free block still holds the chain block UFSFMT wrote: its
    ** entries are blocks that files use by now. */
    chain = (unsigned *)g_img[STALE_CHAIN];
    chain[0] = 2U;
    chain[1] = FILE_BLK0;
    chain[2] = IND_DATA;

    /* The list a scan of 1.5.2 builds: the lowest free blocks, ascending,
    ** and no end mark. */
    sb.nfreeblock = 0;
    for (blk = STALE_CHAIN; sb.nfreeblock < nfree; blk++)
        sb.freeblock[sb.nfreeblock++] = blk;
    if (marked && nfree > 0)
        sb.freeblock[0] = 0U;
    sb.total_freeblock = NBLOCKS - DATA_START - 1U - FILE_BLKS - 2U;

    put_sb(&sb);
    memcpy(g_keep, g_img, sizeof g_img);
}

/* The mount of ufsd_disk_mount_dyn() as far as this change goes: the
** superblock is read, the mode is stored, the check runs. */
static int
mount(unsigned mode)
{
    memset(&g_disk, 0, sizeof g_disk);
    g_disk.blksize = BLKSIZE;
    strcpy(g_disk.dsn, "UFS.TEST.DISK");
    g_nmsg   = 0;
    g_writes = 0;

    if (ufsd_sb_read(&g_disk) != UFSD_RC_OK)
        return -1;
    g_disk.mount_mode = mode;
    if (mode == UFSD_MOUNT_RO)
        g_disk.flags |= UFSD_DISK_RDONLY;
    return ufsd_sb_mount_check(&g_disk);
}

/* What the volume itself says about its free list, read as the next mount
** would read it. */
static unsigned
on_disk_first(unsigned *nfree)
{
    UFSD_SB sb;

    memcpy(&sb, g_img[1], sizeof sb);
    *nfree = sb.nfreeblock;
    return sb.freeblock[0];
}

static int
list_names_only_free_blocks(const UFSD_SB *sb)
{
    unsigned i;

    for (i = 1; i < sb->nfreeblock; i++)
        if (sb->freeblock[i] < DATA_START || sb->freeblock[i] >= NBLOCKS
            || block_in_use(sb->freeblock[i]))
            return 0;
    return 1;
}

/* ============================================================
** Checks
** ============================================================ */

/* The read itself: a damaged superblock whose inodes_per_block does not fit
** the block size is refused, and the value UFSFMT writes is accepted (#486). */
static void
check_inodes_per_block(void)
{
    static const unsigned bad[] = { 1U, 3U, 5U, 8U, 0x10000U };
    UFSD_SB     sb;
    UFSFMT_GEOM g;
    unsigned    blksize;
    unsigned    shift;
    unsigned    i;

    printf("-- damaged superblock: inodes_per_block does not fit the block\n");
    for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        build(1, 2U);
        memcpy(&sb, g_img[1], sizeof sb);
        sb.inodes_per_block = bad[i];
        put_sb(&sb);
        g_disk.blksize = BLKSIZE;
        CHECK_EQ(ufsd_sb_read(&g_disk), UFSD_RC_CORRUPT, "refused");
        CHECK_EQ(msgs("UFSD062E"), 1U, "with one UFSD062E");
    }

    printf("-- the value UFSFMT writes is accepted, for every block size\n");
    for (blksize = 512U, shift = 9U; blksize <= 8192U; blksize *= 2U, shift++) {
        CHECK_EQ(ufsfmt_geometry(&g, NBLOCKS, blksize, 10.0),
                 UFSFMT_GEOM_OK, "UFSFMT geometry");
        build(1, 2U);
        memcpy(&sb, g_img[1], sizeof sb);
        sb.inodes_per_block = g.inodes_per_block;
        sb.blksize_shift    = (unsigned short)shift;
        put_sb(&sb);
        g_disk.blksize = (unsigned short)blksize;
        CHECK_EQ(ufsd_sb_read(&g_disk), UFSD_RC_OK, "accepted");
    }
}

static void
check_rw_rebuilds_once(void)
{
    unsigned first;
    unsigned nfree;
    int      rc;

    printf("-- read/write mount of a 1.5.2 disk: rebuild, mark, message\n");
    build(0, UFSD_SB_MAX_FREEBLOCK);
    rc = mount(UFSD_MOUNT_RW);
    CHECK_EQ(rc, UFSD_RC_OK, "the check succeeds");
    CHECK_EQ(msgs("UFSD158I"), 1U, "exactly one UFSD158I");
    CHECK_EQ(msgs("UFSD159W"), 0U, "no UFSD159W");
    CHECK_EQ(msgs("UFSD070I"), 1U, "the block scan ran once");
    CHECK_EQ(g_disk.sb.freeblock[0], 0U, "the cache in memory ends in the mark");
    CHECK(list_names_only_free_blocks(&g_disk.sb),
          "the rebuilt list names only blocks no file uses");
    CHECK(g_writes > 0U, "the superblock was written");

    first = on_disk_first(&nfree);
    CHECK_EQ(first, 0U, "the mark is on the volume");
    CHECK(nfree > 1U, "blocks stand above the mark on the volume");

    printf("-- second mount of the same disk: silent, no scan, no write\n");
    memcpy(g_keep, g_img, sizeof g_img);
    rc = mount(UFSD_MOUNT_RW);
    CHECK_EQ(rc, UFSD_RC_OK, "the check succeeds");
    CHECK_EQ(g_nmsg, 0U, "no message at all");
    CHECK_EQ(g_writes, 0U, "nothing written");
    CHECK(memcmp(g_img, g_keep, sizeof g_img) == 0, "the volume is unchanged");
}

static void
check_ro_never_scans(void)
{
    int rc;

    printf("-- read-only mount of a 1.5.2 disk: no scan, no write\n");
    build(0, UFSD_SB_MAX_FREEBLOCK);
    rc = mount(UFSD_MOUNT_RO);
    CHECK_EQ(rc, UFSD_RC_OK, "the check succeeds");
    CHECK_EQ(g_nmsg, 0U, "no message at all");
    CHECK_EQ(g_writes, 0U, "nothing written");
    CHECK(memcmp(g_img, g_keep, sizeof g_img) == 0, "the volume is unchanged");
    CHECK_EQ(g_disk.sb.nfreeblock, UFSD_SB_MAX_FREEBLOCK,
             "the list in memory is as the volume has it");
    CHECK_EQ(g_disk.sb.freeblock[0], STALE_CHAIN, "and has no mark");

    printf("-- the same disk read/write after the read-only mount\n");
    rc = mount(UFSD_MOUNT_RW);
    CHECK_EQ(rc, UFSD_RC_OK, "the check succeeds");
    CHECK_EQ(msgs("UFSD158I"), 1U, "one UFSD158I");
}

static void
check_marked_list_left_alone(void)
{
    int rc;

    printf("-- list with the end mark: no scan, no message\n");
    build(1, UFSD_SB_MAX_FREEBLOCK);
    rc = mount(UFSD_MOUNT_RW);
    CHECK_EQ(rc, UFSD_RC_OK, "the check succeeds");
    CHECK_EQ(g_nmsg, 0U, "no message at all");
    CHECK_EQ(g_writes, 0U, "nothing written");
    CHECK(memcmp(g_img, g_keep, sizeof g_img) == 0, "the volume is unchanged");

    printf("-- short list with the end mark\n");
    build(1, 2U);
    rc = mount(UFSD_MOUNT_RW);
    CHECK_EQ(rc, UFSD_RC_OK, "the check succeeds");
    CHECK_EQ(g_nmsg, 0U, "no message at all");
    CHECK_EQ(g_writes, 0U, "nothing written");
}

static void
check_empty_list_left_alone(void)
{
    int rc;

    printf("-- empty list: nothing to end, no scan\n");
    build(0, 0U);
    rc = mount(UFSD_MOUNT_RW);
    CHECK_EQ(rc, UFSD_RC_OK, "the check succeeds");
    CHECK_EQ(g_nmsg, 0U, "no message at all");
    CHECK_EQ(g_writes, 0U, "nothing written");
}

static void
check_failed_scan_writes_nothing(void)
{
    int rc;

    printf("-- scan that cannot read an indirect block: one warning, no write\n");
    build(0, UFSD_SB_MAX_FREEBLOCK);
    g_nmsg = 0;
    memset(&g_disk, 0, sizeof g_disk);
    g_disk.blksize = BLKSIZE;
    strcpy(g_disk.dsn, "UFS.TEST.DISK");
    CHECK_EQ(ufsd_sb_read(&g_disk), UFSD_RC_OK, "the superblock reads");
    g_fail_rsector = IND_BLK;
    g_disk.mount_mode = UFSD_MOUNT_RW;
    rc = ufsd_sb_mount_check(&g_disk);
    CHECK(rc != UFSD_RC_OK, "the check reports the failure");
    CHECK_EQ(msgs("UFSD159W"), 1U, "exactly one UFSD159W");
    CHECK_EQ(msgs("UFSD158I"), 0U, "no UFSD158I");
    CHECK_EQ(g_writes, 0U, "nothing written");
    CHECK(memcmp(g_img, g_keep, sizeof g_img) == 0, "the volume is unchanged");
}

/* ============================================================
** One failed read per run (#453)
** ============================================================ */

/* The reads of one free block scan of this volume: every inode, and the
** indirect block of the file.  After them REBUILD and the mount read each
** ilist block for the free inode scan, and then sector 1, which
** ufsd_sb_write() reads before it writes. */
#define SCAN_READS  (ILIST_BLKS * (BLKSIZE / UFSD_INODE_SIZE) + 1U)
#define SB_READ     (SCAN_READS + ILIST_BLKS + 1U)

enum path { BY_REBUILD, BY_ALLOC_EMPTY, BY_ALLOC_MARK, BY_MOUNT };

/* Does the list name a block it must not: metadata, or a block of a file? */
static int
names_used_block(const UFSD_SB *sb)
{
    unsigned i;

    for (i = 0; i < sb->nfreeblock; i++) {
        unsigned blk = sb->freeblock[i];

        if (blk != 0 && (blk < DATA_START || blk >= NBLOCKS
                         || block_in_use(blk)))
            return 1;
    }
    return 0;
}

static int
volume_names_used_block(void)
{
    UFSD_SB sb;

    memcpy(&sb, g_img[1], sizeof sb);
    return names_used_block(&sb);
}

static void
check_one_failed_read(enum path path)
{
    unsigned n;
    unsigned failed       = 0;  /* runs whose free block scan failed     */
    unsigned bad_rc       = 0;
    unsigned bad_write    = 0;  /* a failed scan that wrote              */
    unsigned bad_msg      = 0;
    unsigned bad_block    = 0;  /* a block of a file was handed out      */
    unsigned bad_memory   = 0;
    unsigned bad_volume   = 0;
    unsigned bad_unmount  = 0;
    unsigned bad_recovery = 0;
    int      alloc = path == BY_ALLOC_EMPTY || path == BY_ALLOC_MARK;

    for (n = 1; ; n++) {
        unsigned blk = 0;
        int      scan_fails = n <= SCAN_READS;
        int      no_write   = scan_fails || n == SB_READ;
        int      rc;

        switch (path) {
        case BY_REBUILD:     build(1, UFSD_SB_MAX_FREEBLOCK); break;
        case BY_ALLOC_EMPTY: build(0, 0U);                    break;
        case BY_ALLOC_MARK:  build(1, 1U);      /* the mark alone */ break;
        case BY_MOUNT:       build(0, UFSD_SB_MAX_FREEBLOCK); break;
        }
        g_disk.blksize = BLKSIZE;
        strcpy(g_disk.dsn, "UFS.TEST.DISK");
        if (ufsd_sb_read(&g_disk) != UFSD_RC_OK) {
            CHECK(0, "the superblock reads");
            return;
        }
        g_disk.mount_mode = UFSD_MOUNT_RW;
        g_reads     = 0;
        g_fail_read = n;

        if (alloc)
            rc = ufsd_sb_alloc_block(&g_disk, &blk);
        else if (path == BY_REBUILD)
            rc = ufsd_sb_rebuild_free(&g_disk);
        else
            rc = ufsd_sb_mount_check(&g_disk);

        g_fail_read = 0;
        if (g_reads < n)
            break;                      /* no read failed: all of them had */

        if (scan_fails)
            failed++;
        if (no_write) {
            if (rc != (alloc ? UFSD_RC_NOSPACE : UFSD_RC_IO)) bad_rc++;
            if (g_writes != 0
                || memcmp(g_img, g_keep, sizeof g_img) != 0) bad_write++;
        } else if (rc != UFSD_RC_OK) {
            bad_rc++;
        }
        if (path == BY_MOUNT
            && (msgs("UFSD159W") != (no_write ? 1U : 0U)
                || msgs("UFSD158I") != (no_write ? 0U : 1U)))
            bad_msg++;
        if (alloc && rc == UFSD_RC_OK && block_in_use(blk)) bad_block++;
        if (names_used_block(&g_disk.sb)) bad_memory++;
        if (volume_names_used_block()) bad_volume++;

        /* what the unmount does */
        if (ufsd_sb_write(&g_disk) != UFSD_RC_OK
            || volume_names_used_block())
            bad_unmount++;

        /* the block reads again */
        if (ufsd_sb_rebuild_free(&g_disk) != UFSD_RC_OK
            || ufsd_sb_alloc_block(&g_disk, &blk) != UFSD_RC_OK
            || block_in_use(blk)
            || names_used_block(&g_disk.sb)
            || volume_names_used_block())
            bad_recovery++;
    }

    CHECK_EQ(failed, SCAN_READS, "every read of the scan has failed once");
    CHECK_EQ(bad_rc, 0U, "runs with the wrong return code");
    CHECK_EQ(bad_write, 0U, "runs that wrote after a failed scan or read");
    CHECK_EQ(bad_msg, 0U, "runs without the one right mount message");
    CHECK_EQ(bad_block, 0U, "runs that handed out a block of a file");
    CHECK_EQ(bad_memory, 0U, "runs with a used block in the list in storage");
    CHECK_EQ(bad_volume, 0U, "runs with a used block in the list on the volume");
    CHECK_EQ(bad_unmount, 0U, "runs with a used block on the volume at unmount");
    CHECK_EQ(bad_recovery, 0U,
             "runs where REBUILD and allocation fail with the block readable");
}

int
main(void)
{
    printf("=== UFSD mount free list check tests ===\n");

    check_inodes_per_block();
    check_rw_rebuilds_once();
    check_ro_never_scans();
    check_marked_list_left_alone();
    check_empty_list_left_alone();
    check_failed_scan_writes_nothing();

    printf("-- REBUILD, one failed read per run\n");
    check_one_failed_read(BY_REBUILD);
    printf("-- allocation with an empty cache, one failed read per run\n");
    check_one_failed_read(BY_ALLOC_EMPTY);
    printf("-- allocation that meets the end mark, one failed read per run\n");
    check_one_failed_read(BY_ALLOC_MARK);
    printf("-- read/write mount, one failed read per run\n");
    check_one_failed_read(BY_MOUNT);

    return mbt_test_summary("TSTUFSMK");
}
