/* UFSD#BMP.C - Block map of an inode
**
** #211: the one place that knows how an inode's logical block index maps to
** a disk block.  Files and directories both go through it.
**
**   addr[0..15]   16 direct blocks                      lbn 0 .. 15
**   addr[16]      single indirect block                 N blocks
**   addr[17]      double indirect block                 N * N blocks
**   addr[18]      triple indirect, not implemented
**
** N = blksize / 4 entries per indirect block.  An entry of 0 is a hole.
**
** ufsd_bmap_init/get/end/reset  read side; keeps the indirect blocks it
**                               read, so a walk over the blocks of a
**                               directory reads each indirect block once
** ufsd_bmap_resolve             one lookup (init, get, end)
** ufsd_bmap_alloc_at            give logical block lbn a disk block, with
**                               the indirect blocks it needs
** ufsd_bmap_free_from           free every block from lbn on, with the
**                               indirect blocks that become empty
** ufsd_bmap_free_all            free_from (0)
** ufsd_bmap_max_blocks          how many logical blocks a file can have
**
** The functions change *dino and the indirect blocks on disk; they never
** write the inode or the superblock.  The caller does, after it is done.
**
** No writable static: this is part of the AC(1) module UFSD.
*/

#include "ufsd.h"
#include <string.h>
#include <stdlib.h>

#define BMP_SINDIRECT   UFSD_NADDR_SINDIRECT
#define BMP_DINDIRECT   UFSD_NADDR_DINDIRECT

/* Entries per indirect block. */
static unsigned
bmp_n(const UFSD_DISK *disk)
{
    return (unsigned)disk->blksize / 4U;
}

unsigned
ufsd_bmap_max_blocks(const UFSD_DISK *disk)
{
    unsigned n = bmp_n(disk);

    return UFSD_NADDR_DIRECT + n + n * n;
}

/* ============================================================
** ufsd_bmap_init / ufsd_bmap_end / ufsd_bmap_reset
** ============================================================ */
void
ufsd_bmap_init(UFSD_BMWALK *w, UFSD_DISK *disk, const UFSD_DINODE *dino)
{
    w->disk = disk;
    w->dino = dino;
    w->sbuf = NULL;
    w->dbuf = NULL;
    w->tbuf = NULL;
    w->sblk = 0;
    w->dblk = 0;
    w->tblk = 0;
}

void
ufsd_bmap_end(UFSD_BMWALK *w)
{
    free(w->sbuf);
    free(w->dbuf);
    free(w->tbuf);
    w->sbuf = NULL;
    w->dbuf = NULL;
    w->tbuf = NULL;
    w->sblk = 0;
    w->dblk = 0;
    w->tblk = 0;
}

/* Forget what was read: the caller changed an indirect block. */
void
ufsd_bmap_reset(UFSD_BMWALK *w)
{
    w->sblk = 0;
    w->dblk = 0;
    w->tblk = 0;
}

/* Makes *cache hold block blk (read from disk unless it already does). */
static int
bmp_load(UFSD_DISK *disk, char **buf, unsigned *cached, unsigned blk)
{
    if (*cached == blk && *buf != NULL) return UFSD_RC_OK;

    *cached = 0;
    if (*buf == NULL) {
        *buf = (char *)malloc(disk->blksize);
        if (*buf == NULL) return UFSD_RC_IO;
    }
    if (ufsd_blk_read(disk, blk, *buf) != UFSD_RC_OK) return UFSD_RC_IO;
    *cached = blk;
    return UFSD_RC_OK;
}

/* ============================================================
** ufsd_bmap_get
**
** Disk block of logical block lbn.  *phys is 0 for a hole (and for an index
** past the double indirect range).  Returns UFSD_RC_IO when an indirect
** block cannot be read; *phys is 0 then as well.
** ============================================================ */
int
ufsd_bmap_get(UFSD_BMWALK *w, unsigned lbn, unsigned *phys)
{
    UFSD_DISK *disk = w->disk;
    unsigned   n    = bmp_n(disk);
    unsigned   k, blk;
    int        rc;

    *phys = 0;

    if (lbn < UFSD_NADDR_DIRECT) {
        *phys = w->dino->addr[lbn];
        return UFSD_RC_OK;
    }

    if (lbn - UFSD_NADDR_DIRECT < n) {
        blk = w->dino->addr[BMP_SINDIRECT];
        if (blk == 0) return UFSD_RC_OK;
        rc = bmp_load(disk, &w->sbuf, &w->sblk, blk);
        if (rc != UFSD_RC_OK) return rc;
        *phys = ((unsigned *)w->sbuf)[lbn - UFSD_NADDR_DIRECT];
        return UFSD_RC_OK;
    }

    k = lbn - UFSD_NADDR_DIRECT - n;
    if (k / n >= n) return UFSD_RC_OK;          /* past the double range */

    blk = w->dino->addr[BMP_DINDIRECT];
    if (blk == 0) return UFSD_RC_OK;
    rc = bmp_load(disk, &w->dbuf, &w->dblk, blk);
    if (rc != UFSD_RC_OK) return rc;
    blk = ((unsigned *)w->dbuf)[k / n];
    if (blk == 0) return UFSD_RC_OK;
    rc = bmp_load(disk, &w->sbuf, &w->sblk, blk);
    if (rc != UFSD_RC_OK) return rc;
    *phys = ((unsigned *)w->sbuf)[k % n];
    return UFSD_RC_OK;
}

int
ufsd_bmap_resolve(UFSD_DISK *disk, const UFSD_DINODE *dino, unsigned lbn,
                  unsigned *phys)
{
    UFSD_BMWALK w;
    int         rc;

    ufsd_bmap_init(&w, disk, dino);
    rc = ufsd_bmap_get(&w, lbn, phys);
    ufsd_bmap_end(&w);
    return rc;
}

/* ============================================================
** Allocation
** ============================================================ */

/* Takes a block, writes zeros to it, so that an indirect block is on disk
** as an empty one before anything points to it: the free block scan reads
** the entries of an indirect block from disk. */
static int
bmp_new_indirect(UFSD_DISK *disk, UFSD_DINODE *dino, char *buf,
                 unsigned *out_blk)
{
    if (ufsd_sb_alloc_block_for(disk, dino, out_blk) != UFSD_RC_OK)
        return UFSD_RC_NOSPACE;
    memset(buf, 0, disk->blksize);
    if (ufsd_blk_write(disk, *out_blk, buf) != UFSD_RC_OK) {
        ufsd_sb_free_block(disk, *out_blk);
        return UFSD_RC_IO;
    }
    return UFSD_RC_OK;
}

/* ============================================================
** ufsd_bmap_alloc_at
**
** Give logical block lbn a disk block, allocating the indirect blocks it
** needs.  On success stores the block in *out_sector and sets *sb_dirty.
** The caller zeroes the data block if it is new.
**
** All or nothing: when the volume is full or an I/O fails, every block
** this call took is given back and *dino is as it was, so a failing call
** leaves nothing behind.  (A block whose pointer is already on disk is
** left where it is when the pointer cannot be cleared: it stays owned by
** the inode as an empty indirect block, and is freed with the inode.)
**
** The blocks assigned here live in *dino, which the caller writes only when
** its loop ends, so *dino is handed to the allocator: its free block scan
** must not give them out again.  A new indirect block is on disk, empty,
** and referenced from the block above it before the next block is taken.
**
** Returns UFSD_RC_OK, UFSD_RC_NOSPACE (also for an index past the double
** indirect range) or UFSD_RC_IO.
** ============================================================ */
int
ufsd_bmap_alloc_at(UFSD_DISK *disk, UFSD_DINODE *dino, unsigned lbn,
                   unsigned *out_sector, int *sb_dirty)
{
    unsigned  n = bmp_n(disk);
    unsigned  new_blk;
    unsigned  k, di, si;
    unsigned  d_blk, s_blk;
    int       new_d, new_s;
    unsigned *dind;
    unsigned *sind;
    char     *dbuf;
    char     *sbuf;
    int       rc;

    if (lbn < UFSD_NADDR_DIRECT) {
        if (ufsd_sb_alloc_block_for(disk, dino, &new_blk) != UFSD_RC_OK)
            return UFSD_RC_NOSPACE;
        dino->addr[lbn] = new_blk;
        *out_sector     = new_blk;
        *sb_dirty       = 1;
        return UFSD_RC_OK;
    }

    /* Single indirect */
    if (lbn - UFSD_NADDR_DIRECT < n) {
        si = lbn - UFSD_NADDR_DIRECT;

        sbuf = (char *)malloc(disk->blksize);
        if (!sbuf) return UFSD_RC_IO;

        new_s = 0;
        s_blk = dino->addr[BMP_SINDIRECT];
        if (s_blk == 0) {
            rc = bmp_new_indirect(disk, dino, sbuf, &s_blk);
            if (rc != UFSD_RC_OK) {
                free(sbuf);
                return rc;
            }
            dino->addr[BMP_SINDIRECT] = s_blk;
            new_s = 1;
        } else if (ufsd_blk_read(disk, s_blk, sbuf) != UFSD_RC_OK) {
            free(sbuf);
            return UFSD_RC_IO;
        }

        rc = UFSD_RC_OK;
        if (ufsd_sb_alloc_block_for(disk, dino, &new_blk) != UFSD_RC_OK) {
            rc = UFSD_RC_NOSPACE;
        } else {
            ((unsigned *)sbuf)[si] = new_blk;
            if (ufsd_blk_write(disk, s_blk, sbuf) != UFSD_RC_OK) {
                ufsd_sb_free_block(disk, new_blk);
                rc = UFSD_RC_IO;
            }
        }
        if (rc != UFSD_RC_OK && new_s) {
            /* Only *dino points to it: nothing on disk does. */
            dino->addr[BMP_SINDIRECT] = 0;
            ufsd_sb_free_block(disk, s_blk);
        }
        free(sbuf);
        if (rc != UFSD_RC_OK) return rc;

        *out_sector = new_blk;
        *sb_dirty   = 1;
        return UFSD_RC_OK;
    }

    /* Double indirect */
    k = lbn - UFSD_NADDR_DIRECT - n;
    if (k / n >= n) return UFSD_RC_NOSPACE;     /* beyond the double range */
    di = k / n;
    si = k % n;

    dbuf = (char *)malloc(disk->blksize);
    sbuf = (char *)malloc(disk->blksize);
    if (!dbuf || !sbuf) {
        free(dbuf);
        free(sbuf);
        return UFSD_RC_IO;
    }
    dind = (unsigned *)dbuf;
    sind = (unsigned *)sbuf;

    new_d = 0;
    new_s = 0;
    s_blk = 0;
    d_blk = dino->addr[BMP_DINDIRECT];
    if (d_blk == 0) {
        rc = bmp_new_indirect(disk, dino, dbuf, &d_blk);
        if (rc != UFSD_RC_OK) goto out;
        dino->addr[BMP_DINDIRECT] = d_blk;
        new_d = 1;
    } else if (ufsd_blk_read(disk, d_blk, dbuf) != UFSD_RC_OK) {
        rc = UFSD_RC_IO;
        goto out;
    }

    s_blk = dind[di];
    if (s_blk == 0) {
        rc = bmp_new_indirect(disk, dino, sbuf, &s_blk);
        if (rc != UFSD_RC_OK) goto undo;
        new_s = 1;
        dind[di] = s_blk;
        if (ufsd_blk_write(disk, d_blk, dbuf) != UFSD_RC_OK) {
            dind[di] = 0;
            rc = UFSD_RC_IO;
            goto undo;
        }
    } else if (ufsd_blk_read(disk, s_blk, sbuf) != UFSD_RC_OK) {
        rc = UFSD_RC_IO;
        goto undo;
    }

    if (ufsd_sb_alloc_block_for(disk, dino, &new_blk) != UFSD_RC_OK) {
        rc = UFSD_RC_NOSPACE;
        goto undo;
    }
    sind[si] = new_blk;
    if (ufsd_blk_write(disk, s_blk, sbuf) != UFSD_RC_OK) {
        ufsd_sb_free_block(disk, new_blk);
        rc = UFSD_RC_IO;
        goto undo;
    }

    free(dbuf);
    free(sbuf);
    *out_sector = new_blk;
    *sb_dirty   = 1;
    return UFSD_RC_OK;

undo:
    if (new_s) {
        if (new_d) {
            /* The double indirect block is new: only *dino points to it. */
            ufsd_sb_free_block(disk, s_blk);
        } else {
            dind[di] = 0;
            if (ufsd_blk_write(disk, d_blk, dbuf) == UFSD_RC_OK)
                ufsd_sb_free_block(disk, s_blk);
            /* else: the block above still points to it, keep it owned */
        }
    }
    if (new_d) {
        dino->addr[BMP_DINDIRECT] = 0;
        ufsd_sb_free_block(disk, d_blk);
    }
out:
    free(dbuf);
    free(sbuf);
    return rc;
}

/* ============================================================
** Truncation
** ============================================================ */

static int
bmp_any(const unsigned *ind, unsigned from, unsigned to)
{
    unsigned i;

    for (i = from; i < to; i++)
        if (ind[i] != 0) return 1;
    return 0;
}

/* Gives back the entries lo .. N-1 of the indirect block blk, which holds
** data blocks.  *emptied is set when no entry is left; the block itself is
** then the caller's to free.  Otherwise the block is written back first,
** with the entries gone, and only then are the data blocks given back, so
** that no block is in the free cache while the disk still names it.
** buf and wbuf are block-sized buffers of the caller's. */
static int
bmp_trim_single(UFSD_DISK *disk, unsigned blk, unsigned lo, char *buf,
                char *wbuf, int *emptied)
{
    unsigned  n = bmp_n(disk);
    unsigned *ind = (unsigned *)buf;
    unsigned  i;

    *emptied = 0;
    if (ufsd_blk_read(disk, blk, buf) != UFSD_RC_OK) return UFSD_RC_IO;

    if (lo == 0 || !bmp_any(ind, 0, lo)) {
        for (i = lo; i < n; i++)
            if (ind[i] != 0) ufsd_sb_free_block(disk, ind[i]);
        *emptied = 1;
        return UFSD_RC_OK;
    }

    if (!bmp_any(ind, lo, n)) return UFSD_RC_OK;        /* nothing to do */

    memcpy(wbuf, buf, disk->blksize);
    memset(((unsigned *)wbuf) + lo, 0, (n - lo) * sizeof(unsigned));
    if (ufsd_blk_write(disk, blk, wbuf) != UFSD_RC_OK) return UFSD_RC_IO;
    for (i = lo; i < n; i++)
        if (ind[i] != 0) ufsd_sb_free_block(disk, ind[i]);
    return UFSD_RC_OK;
}

/* ============================================================
** ufsd_bmap_free_from
**
** Free every block of the inode from logical block first_lbn on: data
** blocks, and the single and double indirect blocks that have no entry
** left.  first_lbn 0 frees the inode's whole map.  A hole is skipped.
** Blocks below first_lbn, and the indirect blocks that still point to
** them, stay.  The pointers in *dino are cleared as their blocks go; the
** caller writes the inode (and the superblock) afterwards, and sets
** filesize.
**
** The blocks go into the superblock's free cache one by one; what the cache
** has no room for is found again by the next scan (as with any free).
**
** Everything that can fail without changing anything comes first: the
** buffers are taken and every indirect block that is to be given back is
** read once before the first block is freed.  Returns UFSD_RC_OK or
** UFSD_RC_IO; an error from that part leaves *dino, the disk and the free
** cache as they were, and every block stays reachable from *dino.
**
** An error after the first block was freed (a second read of an indirect
** block, a write) stops the work where it was: *dino no longer points to
** what was given back, and the caller must still write it.  An indirect
** block that could not be written back is the one case where the disk still
** names blocks that were given back; MODIFY REBUILD reconciles it.
**
** Recursion: none.  The heap holds up to three block-sized buffers.
** ============================================================ */
int
ufsd_bmap_free_from(UFSD_DISK *disk, UFSD_DINODE *dino, unsigned first_lbn)
{
    unsigned  n = bmp_n(disk);
    unsigned  i, di, di0, k0, lo, dblk, sblk;
    unsigned *dind = NULL;
    char     *dbuf = NULL;
    char     *sbuf = NULL;
    char     *wbuf = NULL;
    int       do_dbl, do_sgl, emptied, changed, rc;

    dblk   = dino->addr[BMP_DINDIRECT];
    sblk   = dino->addr[BMP_SINDIRECT];
    do_dbl = dblk != 0 && first_lbn < UFSD_NADDR_DIRECT + n + n * n;
    do_sgl = sblk != 0 && first_lbn < UFSD_NADDR_DIRECT + n;
    k0     = first_lbn > UFSD_NADDR_DIRECT + n
           ? first_lbn - UFSD_NADDR_DIRECT - n : 0U;
    di0    = k0 / n;
    rc     = UFSD_RC_OK;

    /* Nothing is freed before this part is over. */
    if (do_dbl || do_sgl) {
        sbuf = (char *)malloc(disk->blksize);
        wbuf = (char *)malloc(disk->blksize);
        if (do_dbl) dbuf = (char *)malloc(disk->blksize);
        if (!sbuf || !wbuf || (do_dbl && !dbuf)) {
            rc = UFSD_RC_IO;
            goto out;
        }
    }
    if (do_dbl) {
        dind = (unsigned *)dbuf;
        if (ufsd_blk_read(disk, dblk, dbuf) != UFSD_RC_OK) {
            rc = UFSD_RC_IO;
            goto out;
        }
        for (di = di0; di < n; di++) {
            if (dind[di] != 0
                && ufsd_blk_read(disk, dind[di], sbuf) != UFSD_RC_OK) {
                rc = UFSD_RC_IO;
                goto out;
            }
        }
    }
    if (do_sgl && ufsd_blk_read(disk, sblk, sbuf) != UFSD_RC_OK) {
        rc = UFSD_RC_IO;
        goto out;
    }

    /* Double indirect: lbn 16 + n .. 16 + n + n*n - 1.  Highest first. */
    if (do_dbl) {
        changed = 0;
        for (di = n; di-- > di0; ) {
            if (dind[di] == 0) continue;
            lo = (di == di0) ? k0 % n : 0U;
            rc = bmp_trim_single(disk, dind[di], lo, sbuf, wbuf, &emptied);
            if (rc != UFSD_RC_OK) break;
            if (emptied) {
                ufsd_sb_free_block(disk, dind[di]);
                dind[di] = 0;
                changed  = 1;
            }
        }

        if (rc == UFSD_RC_OK && !bmp_any(dind, 0, n)) {
            ufsd_sb_free_block(disk, dblk);
            dino->addr[BMP_DINDIRECT] = 0;
        } else if (changed
                   && ufsd_blk_write(disk, dblk, dbuf) != UFSD_RC_OK
                   && rc == UFSD_RC_OK) {
            rc = UFSD_RC_IO;
        }
        if (rc != UFSD_RC_OK) goto out;
    }

    /* Single indirect: lbn 16 .. 16 + n - 1 */
    if (do_sgl) {
        lo = first_lbn > UFSD_NADDR_DIRECT ? first_lbn - UFSD_NADDR_DIRECT : 0U;
        rc = bmp_trim_single(disk, sblk, lo, sbuf, wbuf, &emptied);
        if (rc != UFSD_RC_OK) goto out;
        if (emptied) {
            ufsd_sb_free_block(disk, sblk);
            dino->addr[BMP_SINDIRECT] = 0;
        }
    }

    /* Direct */
    for (i = first_lbn; i < UFSD_NADDR_DIRECT; i++) {
        if (dino->addr[i] != 0) {
            ufsd_sb_free_block(disk, dino->addr[i]);
            dino->addr[i] = 0;
        }
    }

out:
    free(dbuf);
    free(sbuf);
    free(wbuf);
    return rc;
}

int
ufsd_bmap_free_all(UFSD_DISK *disk, UFSD_DINODE *dino)
{
    return ufsd_bmap_free_from(disk, dino, 0U);
}
