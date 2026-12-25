/* TSTUFSDD.C - mount and free inode scan on a damaged disk
**
** Host-only.  The real superblock layer (src/ufsd#sbl.c) and inode layer
** (src/ufsd#ino.c) run over a RAM volume; the block device and wtof() are
** stand-ins.  The device keeps the io_error flag the way src/ufsd#blk.c
** does: it is set by the first failed read, and only that one is reported.
**
** The properties under test:
**
**   - a block size too small to hold the superblock is refused before
**     anything is read; 512 is accepted;
**   - the last block the superblock names must be readable: a read/write
**     disk is refused, a read-only disk is accepted with a warning and
**     still reports its next read error;
**   - the free inode scan ends at the first block it cannot read and keeps
**     the inodes it found up to there.
**
** ufsd_disk_mount_dyn() itself is not linked here: it needs SVC 99 and
** BDAM.
**
** The image and the counters are file statics: this is a test, not an AC(1)
** module.
*/

#include <mbtcheck.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "ufsd.h"
#include <mvs/wto.h>

#define BLKSIZE     512U
#define NBLOCKS     64U
#define ILIST_BLKS  4U
#define DATA_START  (UFSD_ILIST_SECTOR + ILIST_BLKS)
#define IPB         (BLKSIZE / UFSD_INODE_SIZE)
#define LAST_BLOCK  (NBLOCKS - 1U)

static unsigned char g_img[NBLOCKS][BLKSIZE];

static unsigned g_reads;                /* ufsd_blk_read calls          */
static unsigned g_writes;               /* ufsd_blk_write calls         */
static unsigned g_last_read;            /* sector of the last read      */
static unsigned g_fail_rsector;         /* ufsd_blk_read fails here     */

#define MAXMSG 16
static char     g_msg[MAXMSG][160];
static unsigned g_nmsg;

static UFSD_DISK g_disk;

int
ufsd_blk_read(UFSD_DISK *disk, unsigned sector, void *buf)
{
    g_reads++;
    g_last_read = sector;
    if (sector >= NBLOCKS || (g_fail_rsector && sector == g_fail_rsector)) {
        if (!disk->io_error) {
            disk->io_error = 1;
            wtof("UFSD063E I/O ERROR ON DSN=%s BLOCK=%u (READ)",
                 disk->dsn, sector);
        }
        return UFSD_RC_IO;
    }
    memcpy(buf, g_img[sector], disk->blksize < BLKSIZE ? disk->blksize
                                                       : BLKSIZE);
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
put_inode(unsigned ino, unsigned short mode)
{
    UFSD_DINODE d;

    memset(&d, 0, sizeof d);
    d.mode  = mode;
    d.nlink = 1;
    memcpy(g_img[UFSD_ILIST_SECTOR + (ino - 1U) / IPB]
           + ((ino - 1U) % IPB) * UFSD_INODE_SIZE, &d, UFSD_INODE_SIZE);
}

/* An empty volume with a root inode and a disk handle for it. */
static void
build(unsigned volume_size, unsigned shift)
{
    UFSD_SB sb;

    memset(g_img, 0, sizeof g_img);
    memset(&sb, 0, sizeof sb);
    sb.datablock_start  = DATA_START;
    sb.volume_size      = volume_size;
    sb.inodes_per_block = (1U << shift) / UFSD_INODE_SIZE;
    sb.blksize_shift    = shift;
    sb.ilist_sector     = UFSD_ILIST_SECTOR;
    memcpy(g_img[1], &sb, sizeof sb);
    put_inode(UFSD_ROOT_INO, (unsigned short)(UFSD_IFDIR | 0755U));

    memset(&g_disk, 0, sizeof g_disk);
    g_disk.blksize = (unsigned short)(1U << shift);
    strcpy(g_disk.dsn, "UFS.TEST.DISK");

    g_reads        = 0;
    g_writes       = 0;
    g_last_read    = 0;
    g_fail_rsector = 0;
    g_nmsg         = 0;
}

/* ============================================================
** Block size
** ============================================================ */

static void
check_block_size(void)
{
    printf("-- block size 256: refused, nothing read\n");
    build(NBLOCKS, 8U);
    CHECK_EQ(ufsd_sb_read(&g_disk), UFSD_RC_CORRUPT, "refused");
    CHECK_EQ(g_reads, 0U, "no block was read");
    CHECK_EQ(msgs("UFSD062E"), 1U, "one UFSD062E");

    printf("-- block size 512: accepted\n");
    build(NBLOCKS, 9U);
    CHECK_EQ(ufsd_sb_read(&g_disk), UFSD_RC_OK, "accepted");
    CHECK_EQ(g_disk.sb.volume_size, NBLOCKS, "the superblock is read");
    CHECK_EQ(g_nmsg, 0U, "no message");
}

/* ============================================================
** Last block
** ============================================================ */

/* The disk as ufsd_disk_mount_dyn() hands it to the check: superblock read,
** mount mode and read-only flag stored. */
static int
size_check(unsigned volume_size, unsigned mode, unsigned flags)
{
    build(volume_size, 9U);
    if (ufsd_sb_read(&g_disk) != UFSD_RC_OK)
        return -1;
    g_disk.mount_mode = mode;
    g_disk.flags      = flags;
    g_reads = 0;
    g_nmsg  = 0;
    return ufsd_sb_size_check(&g_disk);
}

static void
check_last_block_readable(void)
{
    int rc;

    printf("-- last block readable, read/write and read-only\n");
    rc = size_check(NBLOCKS, UFSD_MOUNT_RW, 0U);
    CHECK_EQ(rc, UFSD_RC_OK, "read/write accepted");
    CHECK_EQ(g_reads, 1U, "one block read");
    CHECK_EQ(g_last_read, LAST_BLOCK, "it is block volume_size - 1");
    CHECK_EQ(g_nmsg, 0U, "no message");
    CHECK_EQ(g_writes, 0U, "nothing written");

    rc = size_check(NBLOCKS, UFSD_MOUNT_RO, UFSD_DISK_RDONLY);
    CHECK_EQ(rc, UFSD_RC_OK, "read-only accepted");
    CHECK_EQ(g_nmsg, 0U, "no message");
}

static void
check_last_block_unreadable(void)
{
    int rc;

    printf("-- more blocks than the data set has, read/write: refused\n");
    rc = size_check(NBLOCKS + 10U, UFSD_MOUNT_RW, 0U);
    CHECK_EQ(rc, UFSD_RC_IO, "refused");
    CHECK_EQ(g_last_read, NBLOCKS + 9U, "block volume_size - 1 was tried");
    CHECK_EQ(msgs("UFSD186E"), 1U, "one UFSD186E");
    CHECK_EQ(msgs("UFSD187W"), 0U, "no UFSD187W");
    CHECK_EQ(g_disk.flags & UFSD_DISK_RDONLY, 0U,
             "not turned into a read-only disk");
    CHECK_EQ(g_writes, 0U, "nothing written");

    printf("-- the same, read-only: accepted with a warning\n");
    rc = size_check(NBLOCKS + 10U, UFSD_MOUNT_RO, UFSD_DISK_RDONLY);
    CHECK_EQ(rc, UFSD_RC_OK, "accepted");
    CHECK_EQ(msgs("UFSD187W"), 1U, "one UFSD187W");
    CHECK_EQ(msgs("UFSD186E"), 0U, "no UFSD186E");
    CHECK_EQ(g_disk.io_error, 0U, "the I/O error flag is clear again");
    CHECK_EQ(g_writes, 0U, "nothing written");

    printf("-- a later read error on that disk is still reported\n");
    g_nmsg = 0;
    g_fail_rsector = UFSD_ILIST_SECTOR;
    {
        UFSD_DINODE d;

        CHECK_EQ(ufsd_ino_read(&g_disk, UFSD_ROOT_INO, &d), UFSD_RC_IO,
                 "the read fails");
    }
    CHECK_EQ(msgs("UFSD063E"), 1U, "one UFSD063E");

    /* The root disk has mount_mode RO at times but is written to: the
    ** flag decides, not the mode. */
    printf("-- no read-only flag, mount mode read-only: refused\n");
    rc = size_check(NBLOCKS + 10U, UFSD_MOUNT_RO, 0U);
    CHECK_EQ(rc, UFSD_RC_IO, "refused");
    CHECK_EQ(msgs("UFSD186E"), 1U, "one UFSD186E");
}

/* ============================================================
** Free inode scan
** ============================================================ */

/* Allocate with an empty cache while one ilist block cannot be read. */
static int
scan(unsigned bad_block, unsigned *ino)
{
    build(NBLOCKS, 9U);
    if (ufsd_sb_read(&g_disk) != UFSD_RC_OK)
        return -1;
    g_reads        = 0;
    g_nmsg         = 0;
    g_fail_rsector = UFSD_ILIST_SECTOR + bad_block;
    return ufsd_sb_alloc_inode(&g_disk, ino);
}

static void
check_inode_scan(void)
{
    unsigned ino;
    unsigned i;
    unsigned beyond = 0;
    int      rc;

    printf("-- free inode scan, second ilist block unreadable\n");
    ino = 0;
    rc = scan(1U, &ino);
    CHECK_EQ(rc, UFSD_RC_OK, "an inode is handed out");
    CHECK_EQ(g_reads, 2U, "the scan ends at the block it cannot read");
    /* Block 0 holds inodes 1..IPB; 1 is reserved and 2 is the root. */
    CHECK_EQ(g_disk.sb.nfreeinode + 1U, IPB - 2U,
             "the inodes found before it are kept");
    CHECK_EQ(g_disk.sb.total_freeinode + 1U, IPB - 2U,
             "and are the free count");
    if (ino > IPB) beyond++;
    for (i = 0; i < g_disk.sb.nfreeinode; i++)
        if (g_disk.sb.freeinode[i] > IPB) beyond++;
    CHECK_EQ(beyond, 0U, "no inode from behind that block");

    printf("-- free inode scan, first ilist block unreadable\n");
    ino = 0;
    rc = scan(0U, &ino);
    CHECK_EQ(rc, UFSD_RC_NOINODES, "no inode");
    CHECK_EQ(g_reads, 1U, "one read");
    CHECK_EQ(g_disk.sb.nfreeinode, 0U, "nothing in the cache");
}

int
main(void)
{
    printf("=== UFSD damaged disk tests ===\n");

    check_block_size();
    check_last_block_readable();
    check_last_block_unreadable();
    check_inode_scan();

    return mbt_test_summary("TSTUFSDD");
}
