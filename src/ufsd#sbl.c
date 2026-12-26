/* UFSD#SBL.C - UFS Superblock Management
**
** AP-1e: Read, write, and manage the UFS superblock.
** The superblock is cached in disk->sb (read at mount time).
** Alloc/free functions modify disk->sb in memory only;
** caller must call ufsd_sb_write() to persist changes to disk.
**
** ufsd_sb_read         read sector 1 into disk->sb
** ufsd_sb_size_check   at mount: read the last block the superblock names
** ufsd_sb_write        write disk->sb back to sector 1
** ufsd_sb_alloc_block  pop one block from the free block cache
** ufsd_sb_free_block   push one block onto the free block cache
** ufsd_sb_alloc_inode  pop one inode number from the free inode cache
** ufsd_sb_free_inode   push one inode number onto the free inode cache
** ufsd_sb_rebuild_free scan disk and rebuild free block cache
** ufsd_sb_mount_check  at mount: rebuild a free list that lacks the end mark
**
** AP-2a: Free block cache refill via V7 chain blocks.
**   When nfreeblock drops to 0, the last popped block is a chain
**   block whose contents are: [0]=count, [1..count]=block numbers.
**   alloc_block reads this chain to refill the superblock cache.
**   mkufs (ufs370) creates these chain blocks at format time.
**
**   If the V7 chain is broken (e.g. from a previous UFSD version
**   that did not implement chain refill), alloc_block falls back
**   to ufsd_sb_rebuild_free which scans the inode table to find
**   unreferenced data blocks.
**
**   Only a chain block written at format time may be read as a chain
**   (#171).  The scan puts the lowest free blocks into the cache, and the
**   lowest one -- the entry popped last -- may still be an intact chain
**   block listing blocks that are in use by now; a block freed into an
**   empty cache holds file data.  Both paths therefore end the list the
**   way V7 does: freeblock[0] = 0.  alloc_block reads a popped 0 as "no
**   chain follows" and scans instead of handing block 0 out.
*/

#include "ufsd.h"
#include <string.h>
#include <stdlib.h>
#include <mvs/wto.h>

/* Forward declaration */
static int sb_scan_refill(UFSD_DISK *disk, const UFSD_DINODE *inflight,
                          unsigned keep);

/* BDAM relative block numbers have three bytes: osdread and osdwrite pass
** only the low 24 bits of a block number on. */
#define UFSD_MAX_BLOCK  0x00FFFFFFU

/* ============================================================
** ufsd_sb_read
**
** Read disk sector 1 into a temporary buffer and copy the
** first sizeof(UFSD_SB) bytes into disk->sb.  A block shorter than that
** cannot hold a superblock and is refused before anything is read.
** Returns UFSD_RC_OK, UFSD_RC_IO or UFSD_RC_CORRUPT.
** ============================================================ */
int
ufsd_sb_read(UFSD_DISK *disk)
{
    char *buf;
    int   rc;

    if (!disk) return UFSD_RC_IO;

    if (disk->blksize < sizeof(UFSD_SB)) {
        wtof("UFSD062E SUPERBLOCK VALIDATION FAILED FOR %s", disk->dsn);
        return UFSD_RC_CORRUPT;
    }

    buf = (char *)malloc(disk->blksize);
    if (!buf) return UFSD_RC_IO;

    rc = ufsd_blk_read(disk, 1U, buf);
    if (rc == UFSD_RC_OK)
        memcpy(&disk->sb, buf, sizeof(UFSD_SB));

    free(buf);

    if (rc != UFSD_RC_OK)
        return rc;

    /* Validate superblock fields against corruption.  inodes_per_block
    ** follows from the block size: blksize / UFSD_INODE_SIZE (#486). */
    if (disk->sb.volume_size == 0
        || disk->sb.datablock_start < 2
        || disk->sb.datablock_start >= disk->sb.volume_size
        || disk->sb.inodes_per_block
           != (unsigned)disk->blksize / UFSD_INODE_SIZE
        || disk->sb.blksize_shift == 0
        || (1U << disk->sb.blksize_shift) != (unsigned)disk->blksize
        || disk->sb.nfreeblock > UFSD_SB_MAX_FREEBLOCK
        || disk->sb.nfreeinode > UFSD_SB_MAX_FREEINODE
        || disk->sb.ilist_sector != 2) {
        wtof("UFSD062E SUPERBLOCK VALIDATION FAILED FOR %s", disk->dsn);
        return UFSD_RC_CORRUPT;
    }

    return UFSD_RC_OK;
}

/* ============================================================
** ufsd_sb_size_check
**
** Called by ufsd_disk_mount_dyn after ufsd_sb_read and after the mount
** mode is stored, before anything may write: read block volume_size - 1,
** the last one the superblock names, so that a data set with fewer blocks
** shows at the mount.  A block number above UFSD_MAX_BLOCK cannot be
** passed to BDAM: it would read another block, so it counts as unreadable
** and nothing is read.
**
** A read/write disk whose last block cannot be read is refused
** (UFSD186E).  A read-only disk and the root disk are accepted with
** UFSD187W; the io_error flag the failed read set is cleared, so that the
** next read error is still reported.  Read-only means UFSD_DISK_RDONLY,
** not mount_mode.  The root disk is the one on mount path "/": it is
** mounted read/write and the server does not start without it.
** UFSD_DISK_ROOT is not set yet, the caller does that after the mount.
**
** Returns UFSD_RC_OK when the disk may be mounted, else UFSD_RC_IO.
** ============================================================ */
int
ufsd_sb_size_check(UFSD_DISK *disk)
{
    char     *buf;
    unsigned  last;
    int       rc;

    if (!disk) return UFSD_RC_IO;

    last = disk->sb.volume_size - 1U;
    rc   = UFSD_RC_IO;

    if (last <= UFSD_MAX_BLOCK) {
        buf = (char *)malloc(disk->blksize);
        if (!buf) {
            wtof("UFSD188E MOUNT: %s NOT MOUNTED, "
                 "NO STORAGE FOR A BLOCK BUFFER", disk->dsn);
            return UFSD_RC_IO;
        }
        rc = ufsd_blk_read(disk, last, buf);
        free(buf);
    }

    if (rc == UFSD_RC_OK)
        return UFSD_RC_OK;

    if ((disk->flags & UFSD_DISK_RDONLY)
        || strcmp(disk->mountpath, "/") == 0) {
        wtof("UFSD187W MOUNT: %s LAST BLOCK %u CANNOT BE READ",
             disk->dsn, last);
        disk->io_error = 0;
        return UFSD_RC_OK;
    }

    wtof("UFSD186E MOUNT: %s NOT MOUNTED, LAST BLOCK %u CANNOT BE READ",
         disk->dsn, last);
    return rc;
}

/* ============================================================
** ufsd_sb_write
**
** Read sector 1, overlay the first sizeof(UFSD_SB) bytes with
** disk->sb, and write the full block back.  The read-modify-
** write preserves any data beyond the 512-byte superblock area.
** Returns UFSD_RC_OK or UFSD_RC_IO.
** ============================================================ */
int
ufsd_sb_write(UFSD_DISK *disk)
{
    char *buf;
    int   rc;

    if (!disk) return UFSD_RC_IO;

    buf = (char *)malloc(disk->blksize);
    if (!buf) return UFSD_RC_IO;

    rc = ufsd_blk_read(disk, 1U, buf);
    if (rc == UFSD_RC_OK) {
        memcpy(buf, &disk->sb, sizeof(UFSD_SB));
        rc = ufsd_blk_write(disk, 1U, buf);
    }

    free(buf);
    return rc;
}

/* ============================================================
** chain_refill
**
** Attempt V7 chain block refill: read block 'chain_blk' and
** interpret it as a free list chain entry.
** Returns 1 if refill succeeded, 0 if the chain is broken.
** ============================================================ */
static int
chain_refill(UFSD_DISK *disk, unsigned chain_blk)
{
    char     *buf;
    unsigned *chain;
    unsigned  new_count;
    unsigned  i;
    unsigned  vol;

    buf = (char *)malloc(disk->blksize);
    if (!buf) return 0;

    if (ufsd_blk_read(disk, chain_blk, buf) != UFSD_RC_OK) {
        free(buf);
        return 0;
    }

    chain     = (unsigned *)buf;
    new_count = chain[0];
    vol       = disk->sb.volume_size;

    /* Validate: count must be in range, and all block numbers
    ** must be within the volume.  If any entry is out of range,
    ** the chain is broken (block was overwritten with file data). */
    if (new_count == 0 || new_count > UFSD_SB_MAX_FREEBLOCK) {
        free(buf);
        return 0;
    }
    for (i = 0; i < new_count; i++) {
        if (chain[i + 1] >= vol) {
            free(buf);
            return 0;
        }
    }

    /* Chain looks valid: refill the cache */
    for (i = 0; i < new_count; i++)
        disk->sb.freeblock[i] = chain[i + 1];
    disk->sb.nfreeblock = new_count;

    free(buf);
    return 1;
}

/* ============================================================
** ufsd_sb_alloc_block_for
**
** Pop the last entry from the free block cache (disk->sb.freeblock[]).
** Decrements nfreeblock and total_freeblock in the in-memory sb.
** The caller must call ufsd_sb_write() to persist.
**
** When the cache is empty, attempts refill in two ways:
**   1. V7 chain block (from the just-popped block)
**   2. Inode-table scan (sb_scan_refill) as fallback
**
** The scan believes only what the inode list on disk says, and a block
** that is handed out is on disk in no inode until the caller has written
** one.  So the scan must be told about every block that is allocated but
** not yet on disk:
**   - the block popped by this very call, when the pop empties the cache
**     (the scan then runs with it as 'keep'), and
**   - the blocks the caller assigned earlier in the same operation, which
**     sit in its in-memory copy of the inode: 'inflight'.  A write of
**     several blocks, or a write that starts with an empty cache, has
**     such blocks.  The data blocks behind inflight->addr[16] are read
**     from the indirect block on disk, so the caller writes a new indirect
**     block before it allocates the first block it points to.
** inflight may be NULL when the caller has nothing pending.
**
** Returns UFSD_RC_OK and stores the sector number in *out_sector,
** or UFSD_RC_NOSPACE if the cache is empty and cannot be refilled.
** ============================================================ */
int
ufsd_sb_alloc_block_for(UFSD_DISK *disk, const UFSD_DINODE *inflight,
                        unsigned *out_sector)
{
    if (!disk || !out_sector) return UFSD_RC_IO;

    /* Cache empty on entry: try inode-table scan to recover */
    if (disk->sb.nfreeblock == 0 &&
        sb_scan_refill(disk, inflight, 0U) != UFSD_RC_OK)
        return UFSD_RC_NOSPACE;

    disk->sb.nfreeblock--;
    *out_sector = disk->sb.freeblock[disk->sb.nfreeblock];
    disk->sb.freeblock[disk->sb.nfreeblock] = 0;

    /* A 0 entry is the end of the list (V7): no chain block follows.  The
    ** scan and free_block leave it at freeblock[0], so the cache is empty
    ** now.  Scan, and pop from what the scan found: it leaves a 0 at [0]
    ** and at least one block above it, so this pop yields a block. */
    if (*out_sector == 0) {
        if (sb_scan_refill(disk, inflight, 0U) != UFSD_RC_OK)
            return UFSD_RC_NOSPACE;
        disk->sb.nfreeblock--;
        *out_sector = disk->sb.freeblock[disk->sb.nfreeblock];
        disk->sb.freeblock[disk->sb.nfreeblock] = 0;
    }

    if (disk->sb.total_freeblock > 0)
        disk->sb.total_freeblock--;

    /* V7 chain refill: when the cache empties after a pop, the
    ** block we just popped may be a chain block.  Try chain first,
    ** fall back to scan if the chain is broken.  After a scan the
    ** cache never empties this way: its last entry is the 0 above. */
    if (disk->sb.nfreeblock == 0 && *out_sector != 0) {
        if (!chain_refill(disk, *out_sector)) {
            sb_scan_refill(disk, inflight, *out_sector);  /* best effort */
        }
    }

    return UFSD_RC_OK;
}

/* The same for a caller with nothing pending: the one block it gets is in
** an inode on disk before it allocates the next. */
int
ufsd_sb_alloc_block(UFSD_DISK *disk, unsigned *out_sector)
{
    return ufsd_sb_alloc_block_for(disk, NULL, out_sector);
}

/* ============================================================
** ufsd_sb_free_block
**
** Push a block sector number back into the free block cache.
** If the cache is full, the block is effectively leaked until
** the next remount (acceptable for Phase 1 PoC).
** Into an empty cache the end-of-list mark goes first (V7): the entry
** popped last is read as a chain block, and a freed block holds file
** data, not a chain (#171).
** The caller must call ufsd_sb_write() to persist.
** ============================================================ */
void
ufsd_sb_free_block(UFSD_DISK *disk, unsigned sector)
{
    if (!disk || sector == 0) return;
    disk->sb.total_freeblock++;
    if (disk->sb.nfreeblock == 0) {
        disk->sb.freeblock[0] = 0;
        disk->sb.nfreeblock   = 1;
    }
    if (disk->sb.nfreeblock < UFSD_SB_MAX_FREEBLOCK) {
        disk->sb.freeblock[disk->sb.nfreeblock++] = sector;
    }
    /* Cache overflow: sector leaked for this session. */
}

/* ============================================================
** inode_scan_refill  (static)
**
** Refill the free inode cache by scanning the inode list on disk.
** Reads each inode block and checks the mode field: mode == 0
** means the inode is free.  Fills the cache with up to
** UFSD_SB_MAX_FREEINODE entries.
**
** The scan ends at the first inode block it cannot read and keeps what it
** found up to there.  total_freeinode is then the count of that part only,
** not of the whole inode list.
**
** Analogous to ufs_freeinode_update() in ufs370.
** Returns UFSD_RC_OK if at least one free inode was found.
** ============================================================ */
static int
inode_scan_refill(UFSD_DISK *disk)
{
    char        *buf;
    UFSD_DINODE *dip;
    unsigned     ipb;
    unsigned     sector;
    unsigned     i;
    unsigned     ino;
    unsigned     found;

    ipb = disk->sb.inodes_per_block;
    if (ipb == 0) ipb = (unsigned)disk->blksize / UFSD_INODE_SIZE;

    buf = (char *)malloc(disk->blksize);
    if (!buf) return UFSD_RC_IO;

    found = 0;

    for (sector = disk->sb.ilist_sector;
         sector < disk->sb.datablock_start;
         sector++) {

        if (ufsd_blk_read(disk, sector, buf) != UFSD_RC_OK)
            break;

        for (i = 0; i < ipb; i++) {
            ino = (sector - disk->sb.ilist_sector) * ipb + i + 1U;
            if (ino <= 1U) continue;  /* skip reserved inode 1 */

            dip = (UFSD_DINODE *)(buf + i * UFSD_INODE_SIZE);
            if (dip->mode == 0) {
                found++;
                /* Fill cache up to capacity */
                if (disk->sb.nfreeinode < UFSD_SB_MAX_FREEINODE)
                    disk->sb.freeinode[disk->sb.nfreeinode++] = ino;
            }
        }
    }

    free(buf);

    if (found > 0) {
        disk->sb.total_freeinode = found;
        wtof("UFSD076I FREE INODE SCAN: FOUND %u INODES "
             "(CACHE REFILLED TO %u)", found, disk->sb.nfreeinode);
        return UFSD_RC_OK;
    }

    return UFSD_RC_NOINODES;
}

/* ============================================================
** ufsd_sb_alloc_inode
**
** Pop the last entry from the free inode cache.
** When the cache is empty, scans the inode list on disk to
** find free inodes (mode == 0) and refills the cache.
** Returns UFSD_RC_OK and stores the inode number in *out_ino,
** or UFSD_RC_NOINODES if no free inodes exist.
** The caller must call ufsd_sb_write() to persist.
** ============================================================ */
int
ufsd_sb_alloc_inode(UFSD_DISK *disk, unsigned *out_ino)
{
    if (!disk || !out_ino) return UFSD_RC_IO;

    if (disk->sb.nfreeinode == 0) {
        if (inode_scan_refill(disk) != UFSD_RC_OK)
            return UFSD_RC_NOINODES;
    }

    disk->sb.nfreeinode--;
    *out_ino = disk->sb.freeinode[disk->sb.nfreeinode];
    disk->sb.freeinode[disk->sb.nfreeinode] = 0;
    if (disk->sb.total_freeinode > 0)
        disk->sb.total_freeinode--;

    return UFSD_RC_OK;
}

/* ============================================================
** ufsd_sb_free_inode
**
** Push an inode number back into the free inode cache.
** If the cache is full the number is dropped.  That is only safe when
** the inode was cleared on disk first (mode == 0), because the refill
** and the REBUILD scan find free inodes by that mark alone; the callers
** in ufsd#fil.c go through inode_release().
** The caller must call ufsd_sb_write() to persist.
**
** total_freeinode is always incremented (even on cache overflow)
** to keep it in sync with alloc_inode's decrement.  The scan
** sets the authoritative value.
** ============================================================ */
void
ufsd_sb_free_inode(UFSD_DISK *disk, unsigned ino)
{
    if (!disk || ino == 0) return;
    disk->sb.total_freeinode++;
    if (disk->sb.nfreeinode < UFSD_SB_MAX_FREEINODE) {
        disk->sb.freeinode[disk->sb.nfreeinode++] = ino;
    }
    /* Cache overflow: the next inode scan picks the number up again. */
}

/* ============================================================
** mark_inode_blocks  (static)
**
** Mark the blocks of one inode in the scan's bitmap: the direct blocks,
** the single-indirect block and the blocks listed in it.  The indirect
** block is read from disk into ibuf.
**
** No WTO on a read failure: alloc_block runs the scan on every write once
** the cache is empty, and the cache stays empty after a failure -- a
** message would repeat per request.  The operator path reports it once
** (UFSD075E from MODIFY REBUILD).  A scan that cannot read an inode or an
** indirect block must give up: the blocks behind it stay unmarked and
** would be handed out as free.
**
** Returns UFSD_RC_OK or UFSD_RC_IO.
** ============================================================ */
static int
mark_inode_blocks(UFSD_DISK *disk, const UFSD_DINODE *dino,
                  unsigned char *used, char *ibuf)
{
    unsigned  vol = disk->sb.volume_size;
    unsigned *ind;
    unsigned  blk;
    unsigned  i;

    for (i = 0; i < UFSD_NADDR_DIRECT; i++) {
        blk = dino->addr[i];
        if (blk != 0 && blk < vol)
            used[blk / 8U] |= (unsigned char)(1U << (blk % 8U));
    }

    blk = dino->addr[UFSD_NADDR_SINDIRECT];
    if (blk != 0 && blk < vol) {
        used[blk / 8U] |= (unsigned char)(1U << (blk % 8U));

        if (ufsd_blk_read(disk, blk, ibuf) != UFSD_RC_OK)
            return UFSD_RC_IO;

        ind = (unsigned *)ibuf;
        for (i = 0; i < (unsigned)disk->blksize / 4U; i++) {
            if (ind[i] != 0 && ind[i] < vol)
                used[ind[i] / 8U] |=
                    (unsigned char)(1U << (ind[i] % 8U));
        }
    }
    return UFSD_RC_OK;
}

/* ============================================================
** sb_scan_refill  (static)
**
** Emergency free block cache refill by scanning the inode table.
** Builds a bitmap of all blocks referenced by allocated inodes,
** then fills the superblock cache with unreferenced data blocks.
**
** This is the fallback when the V7 chain is broken (e.g. after
** running a UFSD version that did not implement chain refill).
**
** The scan covers all inodes (ilist_sector to datablock_start)
** and marks direct + single-indirect blocks as used.  Blocks that are
** handed out but not in an inode on disk yet are marked as well: 'keep'
** (one block) and the blocks of 'inflight' (an in-memory inode); see
** ufsd_sb_alloc_block_for.  Both may be 0/NULL.
**
** The cache it builds ends with a 0 at freeblock[0] (V7's end of list):
** the lowest free block, which the scan would otherwise leave there, may
** still be an intact chain block from format time whose entries are in
** use by now, and alloc_block would read it as a chain (#171).  So the
** cache holds up to UFSD_SB_MAX_FREEBLOCK - 1 blocks after a scan, and
** alloc_block scans again when it pops the 0.
**
** Returns UFSD_RC_OK if at least one free block was found,
** UFSD_RC_NOSPACE if the disk is genuinely full, and UFSD_RC_IO if the scan
** gave up (an inode or an indirect block it cannot read, or no storage).
** A scan that gives up leaves the cache as it was.
** ============================================================ */
static int
sb_scan_refill(UFSD_DISK *disk, const UFSD_DINODE *inflight, unsigned keep)
{
    unsigned char *used;
    char          *ibuf;
    unsigned       bitmap_bytes;
    unsigned       vol;
    unsigned       ipb;
    unsigned       ilist_blocks;
    unsigned       max_ino;
    unsigned       ino;
    unsigned       blk;
    unsigned       i;
    unsigned       found;
    UFSD_DINODE    dino;

    vol = disk->sb.volume_size;
    if (vol == 0) return UFSD_RC_NOSPACE;

    bitmap_bytes = vol / 8U + (vol % 8U != 0U);
    used = (unsigned char *)calloc(1U, bitmap_bytes);
    if (!used) return UFSD_RC_IO;

    /* One indirect block buffer for the whole scan instead of one per
    ** inode: fewer allocations.  Both buffers are hard requirements — a
    ** scan that cannot read an indirect block leaves the blocks it points
    ** to unmarked, and those blocks then get handed out as free. */
    ibuf = (char *)malloc(disk->blksize);
    if (!ibuf) {
        free(used);
        return UFSD_RC_IO;
    }

    /* Mark metadata blocks as used */
    /* Block 0 (boot) and block 1 (superblock) */
    used[0] |= 0x03U;

    /* Ilist blocks: from ilist_sector to datablock_start - 1 */
    ipb = disk->sb.inodes_per_block;
    if (ipb == 0) ipb = (unsigned)disk->blksize / UFSD_INODE_SIZE;
    ilist_blocks = disk->sb.datablock_start - disk->sb.ilist_sector;
    max_ino      = ilist_blocks * ipb;

    for (i = 0; i < ilist_blocks; i++) {
        blk = disk->sb.ilist_sector + i;
        if (blk < vol)
            used[blk / 8U] |= (unsigned char)(1U << (blk % 8U));
    }

    /* Blocks handed out but not in an inode on disk yet */
    if (keep != 0 && keep < vol)
        used[keep / 8U] |= (unsigned char)(1U << (keep % 8U));
    if (inflight != NULL
        && mark_inode_blocks(disk, inflight, used, ibuf) != UFSD_RC_OK) {
        free(ibuf);
        free(used);
        return UFSD_RC_IO;
    }

    /* Scan all inodes: mark their data blocks as used */
    for (ino = 1; ino <= max_ino; ino++) {
        /* Not skipped: the blocks of a skipped inode stay unmarked. */
        if (ufsd_ino_read(disk, ino, &dino) != UFSD_RC_OK) {
            free(ibuf);
            free(used);
            return UFSD_RC_IO;
        }
        if (dino.nlink == 0 && dino.mode == 0)
            continue;  /* free inode */

        if (mark_inode_blocks(disk, &dino, used, ibuf) != UFSD_RC_OK) {
            free(ibuf);
            free(used);
            return UFSD_RC_IO;
        }
    }

    /* Collect free blocks into the cache, above the end-of-list mark */
    disk->sb.freeblock[0] = 0;
    disk->sb.nfreeblock   = 1;
    found = 0;
    for (i = disk->sb.datablock_start;
         i < vol && disk->sb.nfreeblock < UFSD_SB_MAX_FREEBLOCK;
         i++) {
        if (!(used[i / 8U] & (1U << (i % 8U)))) {
            disk->sb.freeblock[disk->sb.nfreeblock++] = i;
            found++;
        }
    }
    if (found == 0)
        disk->sb.nfreeblock = 0;

    /* Remember where we stopped scanning, so subsequent refills
    ** continue from there instead of rescanning the same range.
    ** We reuse the unused3 field in the superblock for this.
    ** (Not persisted to disk — only valid for this session.) */
    disk->sb.unused3 = i;

    free(ibuf);
    free(used);

    if (found > 0) {
        wtof("UFSD070I FREE BLOCK SCAN: FOUND %u BLOCKS "
             "(CACHE REFILLED TO %u)", found, disk->sb.nfreeblock);
        return UFSD_RC_OK;
    }

    return UFSD_RC_NOSPACE;
}

/* ============================================================
** ufsd_sb_rebuild_free
**
** Public entry point for the free block + inode cache rebuild.
** Called from MODIFY REBUILD command (ufsd#cmd.c).
** Forces a full disk scan regardless of current cache state.
** Persists the result via ufsd_sb_write.
**
** Returns UFSD_RC_OK, UFSD_RC_NOSPACE if no block is free, or UFSD_RC_IO
** if the scan gave up or the superblock could not be written.
** ============================================================ */
int
ufsd_sb_rebuild_free(UFSD_DISK *disk)
{
    int rc;

    if (!disk) return UFSD_RC_IO;

    /* Rebuild free block cache.  When the scan gives up it does so before
    ** touching the cache, which leaves nfreeblock at the 0 set here: the
    ** in-memory cache is empty and nothing is written to disk, so the
    ** superblock on the volume keeps the map it had.  Allocations fail
    ** with NOSPACE until the next successful scan — safe, and far better
    ** than persisting a map built from a partial scan. */
    disk->sb.nfreeblock = 0;
    disk->sb.unused3    = 0;  /* reset scan position */
    rc = sb_scan_refill(disk, NULL, 0U);

    /* Rebuild free inode cache */
    disk->sb.nfreeinode = 0;
    inode_scan_refill(disk);

    if (rc == UFSD_RC_OK)
        rc = ufsd_sb_write(disk);
    return rc;
}

/* ============================================================
** ufsd_sb_mount_check
**
** Called by ufsd_disk_mount_dyn right after the superblock is read and the
** mount mode is stored.  A list of free blocks that does not end with the
** mark (freeblock[0] = 0) is rebuilt once, by the same work as MODIFY
** REBUILD, so that the mark is on the volume and the next mount finds it.
** A scan of UFSD 1.5.2 and earlier leaves the lowest free block there, which
** may still be an intact chain block listing blocks that files use by now
** (#171); only a list with the mark is safe to use up.
**
** Nothing happens
**   - on a read-only mount: it scans and writes never;
**   - on an empty list (nfreeblock == 0): there is no entry to end, and the
**     first allocation scans anyway;
**   - on a list that carries the mark.
** UFSFMT does not write the mark either (its list is the chain), so the
** first read/write mount of a new disk scans once, too.
**
** One message tells the operator what happened: UFSD158I when the list was
** rebuilt, UFSD159W when the scan failed.  The scan's own UFSD070I and
** UFSD076I come with it, as with REBUILD.  A failed scan leaves the volume
** as it was: rebuild_free writes only after a good scan.  The mount goes on
** with an empty cache, and the next allocation scans again.
**
** Returns UFSD_RC_OK, also when nothing was to be done, or the code of the
** failed rebuild.  The caller does not fail the mount on it.
** ============================================================ */
int
ufsd_sb_mount_check(UFSD_DISK *disk)
{
    int rc;

    if (!disk) return UFSD_RC_IO;

    if (disk->flags & UFSD_DISK_RDONLY)
        return UFSD_RC_OK;
    if (disk->sb.nfreeblock == 0 || disk->sb.freeblock[0] == 0)
        return UFSD_RC_OK;

    rc = ufsd_sb_rebuild_free(disk);
    if (rc == UFSD_RC_OK)
        wtof("UFSD158I FREE BLOCK LIST OF DSN=%s HAD NO END MARK, "
             "REBUILT (FREEBLK=%u)", disk->dsn, disk->sb.nfreeblock);
    else
        wtof("UFSD159W FREE BLOCK LIST OF DSN=%s HAS NO END MARK, "
             "REBUILD FAILED RC=%d", disk->dsn, rc);
    return rc;
}
