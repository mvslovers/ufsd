/* UFSD#FS.C - the storage layer: format detection and the format 1 side of
**             what is not a plain forward (include/ufsdfs.h)
**
** Plan 2.0 B.2.  The requests no longer read directory blocks, the inode list
** or the superblock counters themselves; the code that did is here, behind
** the functions of ufsdfs.h, unchanged in what it reads, writes and allocates.
**
** ufsd_fs_detect         which format a data set holds (UFSD@FDT)
** ufsd_fs_dir_make       a new directory's first block (UFSD@FDM)
** ufsd_fs_dir_isempty    only "." and ".." left? (UFSD@FDY)
** ufsd_fs_dir_next       the next entry of a directory (UFSD@FDN)
** ufsd_fs_dir_reparent   point ".." somewhere else (UFSD@FDR)
** ufsd_fs_link_read      the target of a symbolic link (UFSD@FLR)
** ufsd_fs_link_make      store a symbolic link target (UFSD@FLM)
** ufsd_fs_stat           sizes and free counts (UFSD@FST)
** ufsd_fs_orphans        inodes in use that have no link (UFSD@FOR)
** ufsd_fs_file_write     bytes into a file, block by block (UFSD@FFW)
**
** Format 2 (ufsd#u1*.c): what these functions do not forward to it, they
** answer for a disk that has nothing of the kind (no orphans: fsck_ffs finds
** an inode that lost its name).
**
** Every buffer is one block, taken and freed inside the call.  No writable
** static: this is part of the AC(1) module UFSD.
*/

#include "ufsd.h"
#include <string.h>
#include <stdlib.h>

/* Where a UFS1 superblock keeps its magic number: fs_magic at offset 1372 of
** the superblock, which starts at byte 8192 (plan-2.0 B.3).  The number is
** 0x00011954, big-endian. */
#define FS_UFS1_MAGIC_AT    9564U
#define FS_UFS1_MAGIC       0x00011954U

/* Boot block of format 1: type 2, then its complement (ufsdisk-spec.md). */
#define FS_BOOT_TYPE_UFS    2U

/* ============================================================
** ufsd_fs_detect
**
** The boot block of format 1 is looked for first: UFSD before 2.0.0 knew no
** other, and a format 1 disk has no UFS1 magic where a UFS1 disk has it.
** The magic is read by byte offset, 4 bytes at 9564: with a block size that
** is a power of two (>= 512) the word never straddles two blocks.  The
** reads say nothing when they fail (io_error is set while they run); *found
** records what could be read, and the refusal names it.
** ============================================================ */
int
ufsd_fs_detect(UFSD_DISK *disk, UFSD_FMT_FOUND *found)
{
    unsigned char *buf;
    unsigned       bsz;
    unsigned       rec;
    unsigned       off;
    unsigned       type;
    unsigned       check;
    unsigned short saved;
    int            fmt;

    memset(found, 0, sizeof *found);
    bsz = (unsigned)disk->blksize;
    if (bsz < 4U) return (int)UFSD_FMT_NONE;

    buf = (unsigned char *)calloc(1U, bsz);
    if (!buf) return -1;

    saved           = disk->io_error;
    disk->io_error  = 1;                 /* no UFSD063E for a probe */
    fmt             = (int)UFSD_FMT_NONE;

    if (ufsd_blk_read(disk, 0U, buf) == UFSD_RC_OK) {
        type  = ((unsigned)buf[0] << 8) | buf[1];
        check = ((unsigned)buf[2] << 8) | buf[3];
        found->boot_read  = 1;
        found->boot_type  = type;
        found->boot_check = check;
        if (type == FS_BOOT_TYPE_UFS && type + check == 0xFFFFU) {
            fmt = (int)UFSD_FMT_1;
        } else {
            rec = FS_UFS1_MAGIC_AT / bsz;
            off = FS_UFS1_MAGIC_AT % bsz;
            if (off + 4U <= bsz
                && (rec == 0U
                    || ufsd_blk_read(disk, rec, buf) == UFSD_RC_OK)) {
                found->magic_read = 1;
                found->magic_word = ((unsigned)buf[off] << 24)
                                  | ((unsigned)buf[off + 1U] << 16)
                                  | ((unsigned)buf[off + 2U] << 8)
                                  | buf[off + 3U];
                if (found->magic_word == FS_UFS1_MAGIC)
                    fmt = (int)UFSD_FMT_2;
            }
        }
    }

    disk->io_error = saved;
    free(buf);
    return fmt;
}

/* ============================================================
** ufsd_fs_dir_make
** ============================================================ */
int
ufsd_fs_dir_make(UFSD_DISK *disk, unsigned self, unsigned parent,
                 UFSD_DINODE *dino)
{
    UFSD_DIRENT *de;
    char        *blk;
    unsigned     new_blk;
    int          rc;

    if (UFSD_IS_F2(disk)) return ufsd_f2_dir_make(disk, self, parent, dino);
    if (ufsd_sb_alloc_block(disk, &new_blk) != UFSD_RC_OK)
        return UFSD_RC_NOSPACE;

    blk = (char *)calloc(1U, disk->blksize);
    if (!blk) {
        ufsd_sb_free_block(disk, new_blk);
        return UFSD_RC_IO;
    }

    de       = (UFSD_DIRENT *)blk;
    de->ino  = self;
    memset(de->name, 0, sizeof(de->name));
    memcpy(de->name, ".", 2);

    de++;
    de->ino  = parent;
    memset(de->name, 0, sizeof(de->name));
    memcpy(de->name, "..", 3);

    rc = ufsd_blk_write(disk, new_blk, blk);
    free(blk);
    if (rc != UFSD_RC_OK) {
        ufsd_sb_free_block(disk, new_blk);
        return UFSD_RC_IO;
    }

    dino->filesize = 2U * UFSD_DIRENT_SIZE;
    dino->addr[0]  = new_blk;
    return UFSD_RC_OK;
}

/* ============================================================
** ufsd_fs_dir_isempty
** ============================================================ */

/* Format 2: walk the entries until one that is not "." or "..". */
static int
f2_dir_isempty(UFSD_DISK *disk, unsigned dir_ino)
{
    UFSD_DINODE  dino;
    UFSD_DIRITEM item;
    unsigned     pos;
    int          rc;

    if (ufsd_f2_ino_read(disk, dir_ino, &dino) != UFSD_RC_OK) return 0;
    pos = 0;
    while ((rc = ufsd_f2_dir_next(disk, &dino, &pos, &item)) == UFSD_RC_OK) {
        if (strcmp(item.name, ".") != 0 && strcmp(item.name, "..") != 0)
            return 0;
    }
    return rc == UFSD_FS_END;
}

int
ufsd_fs_dir_isempty(UFSD_DISK *disk, unsigned dir_ino)
{
    UFSD_DINODE  dino;
    UFSD_BMWALK  w;
    UFSD_DIRENT *de;
    char        *buf;
    unsigned     i;
    unsigned     j;
    unsigned     nde;
    unsigned     n_blocks;
    unsigned     phys;
    int          empty;

    if (UFSD_IS_F2(disk)) return f2_dir_isempty(disk, dir_ino);
    if (ufsd_ino_read(disk, dir_ino, &dino) != UFSD_RC_OK) return 0;

    nde      = (unsigned)disk->blksize / UFSD_DIRENT_SIZE;
    n_blocks = (dino.filesize + (unsigned)disk->blksize - 1U)
               / (unsigned)disk->blksize;

    buf = (char *)malloc(disk->blksize);
    if (!buf) return 0;

    ufsd_bmap_init(&w, disk, &dino);
    empty = 1;

    for (i = 0; i < n_blocks && empty; i++) {
        if (ufsd_bmap_get(&w, i, &phys) != UFSD_RC_OK) {
            empty = 0;
            break;
        }
        if (phys == 0) continue;
        if (ufsd_blk_read(disk, phys, buf) != UFSD_RC_OK) {
            empty = 0;
            break;
        }
        de = (UFSD_DIRENT *)buf;
        for (j = 0; j < nde; j++, de++) {
            if (de->ino == 0) continue;
            if (strcmp(de->name, ".") == 0) continue;
            if (strcmp(de->name, "..") == 0) continue;
            empty = 0;
            break;
        }
    }

    ufsd_bmap_end(&w);
    free(buf);
    return empty;
}

/* ============================================================
** ufsd_fs_dir_next
**
** The position counts entries, nde to a block, free slots too: the search
** starts at the block that holds *pos, so a large directory is not read from
** its first block on every call.
** ============================================================ */
int
ufsd_fs_dir_next(UFSD_DISK *disk, const UFSD_DINODE *dir, unsigned *pos,
                 UFSD_DIRITEM *out)
{
    UFSD_BMWALK  w;
    UFSD_DIRENT *de;
    char        *blk;
    unsigned     phys;
    unsigned     blk_size;
    unsigned     nde;
    unsigned     n_blocks;
    unsigned     entry_pos;
    unsigned     i;
    unsigned     j;
    int          found;

    if (UFSD_IS_F2(disk)) return ufsd_f2_dir_next(disk, dir, pos, out);

    blk_size = (unsigned)disk->blksize;
    nde      = blk_size / UFSD_DIRENT_SIZE;
    n_blocks = (dir->filesize + blk_size - 1U) / blk_size;

    blk = (char *)malloc(blk_size);
    if (!blk) return UFSD_RC_IO;

    found = 0;
    ufsd_bmap_init(&w, disk, dir);

    i         = *pos / nde;
    entry_pos = i * nde;

    for ( ; i < n_blocks && !found; i++) {
        if (ufsd_bmap_get(&w, i, &phys) != UFSD_RC_OK || phys == 0) {
            entry_pos += nde;
            continue;
        }
        if (ufsd_blk_read(disk, phys, blk) != UFSD_RC_OK) {
            entry_pos += nde;
            continue;
        }
        de = (UFSD_DIRENT *)blk;
        for (j = 0; j < nde && !found; j++, de++, entry_pos++) {
            if (entry_pos < *pos) continue;
            if (de->ino == 0) continue;

            out->ino = de->ino;
            memcpy(out->name, de->name, UFSD_NAME_MAX);
            out->name[UFSD_NAME_MAX] = '\0';
            *pos  = entry_pos + 1U;
            found = 1;
        }
    }

    ufsd_bmap_end(&w);
    free(blk);
    return found ? UFSD_RC_OK : UFSD_FS_END;
}

/* ============================================================
** ufsd_fs_dir_reparent
**
** The "." and ".." entries are the first two of a directory's first block
** and nothing ever removes them.
** ============================================================ */
int
ufsd_fs_dir_reparent(UFSD_DISK *disk, unsigned dir_ino, unsigned parent)
{
    UFSD_DINODE  d;
    UFSD_DIRENT *de;
    char        *buf;
    unsigned     nde;
    unsigned     j;
    int          rc;

    if (UFSD_IS_F2(disk)) return ufsd_f2_dir_reparent(disk, dir_ino, parent);
    if (ufsd_ino_read(disk, dir_ino, &d) != UFSD_RC_OK) return UFSD_RC_IO;
    if (d.addr[0] == 0) return UFSD_RC_IO;

    buf = (char *)malloc(disk->blksize);
    if (!buf) return UFSD_RC_IO;

    rc  = UFSD_RC_IO;
    nde = (unsigned)disk->blksize / UFSD_DIRENT_SIZE;
    if (ufsd_blk_read(disk, d.addr[0], buf) == UFSD_RC_OK) {
        de = (UFSD_DIRENT *)buf;
        for (j = 0; j < nde; j++, de++) {
            if (de->ino != 0 && strcmp(de->name, "..") == 0) {
                de->ino = parent;
                if (ufsd_blk_write(disk, d.addr[0], buf) == UFSD_RC_OK)
                    rc = UFSD_RC_OK;
                break;
            }
        }
    }
    free(buf);
    return rc;
}

/* ============================================================
** ufsd_fs_link_read
**
** One block read.  An empty target is UFSD_RC_NOFILE, as in Unix.  A size no
** UFSD wrote (over bufsz-1 or over a block), a missing block or an embedded
** NUL is UFSD_RC_IO: the inode is damaged, and a guess would act on another
** path.
** ============================================================ */
int
ufsd_fs_link_read(UFSD_DISK *disk, const UFSD_DINODE *dino,
                  char *buf, unsigned bufsz, unsigned *len)
{
    char     *blk;
    unsigned  size;
    int       rc;

    if (UFSD_IS_F2(disk)) return ufsd_f2_link_read(disk, dino, buf, bufsz, len);

    size = dino->filesize;
    if (size == 0U) return UFSD_RC_NOFILE;
    if (size >= bufsz || size > (unsigned)disk->blksize
        || dino->addr[0] == 0U)
        return UFSD_RC_IO;

    blk = (char *)malloc(disk->blksize);
    if (!blk) return UFSD_RC_IO;

    rc = ufsd_blk_read(disk, dino->addr[0], blk);
    if (rc == UFSD_RC_OK) {
        if (memchr(blk, '\0', size) != NULL) {
            rc = UFSD_RC_IO;
        } else {
            memcpy(buf, blk, size);
            buf[size] = '\0';
            *len      = size;
        }
    } else {
        rc = UFSD_RC_IO;
    }

    free(blk);
    return rc;
}

/* ============================================================
** ufsd_fs_link_make
**
** The target is one block of its own, and the size is its length.
** ============================================================ */
int
ufsd_fs_link_make(UFSD_DISK *disk, const char *target, unsigned tlen,
                  UFSD_DINODE *dino)
{
    char     *blk;
    unsigned  new_blk;
    int       rc;

    if (UFSD_IS_F2(disk)) return ufsd_f2_link_make(disk, target, tlen, dino);
    if (ufsd_sb_alloc_block(disk, &new_blk) != UFSD_RC_OK)
        return UFSD_RC_NOSPACE;

    blk = (char *)calloc(1U, disk->blksize);
    if (!blk) {
        ufsd_sb_free_block(disk, new_blk);
        return UFSD_RC_IO;
    }
    memcpy(blk, target, tlen);
    rc = ufsd_blk_write(disk, new_blk, blk);
    free(blk);
    if (rc != UFSD_RC_OK) {
        ufsd_sb_free_block(disk, new_blk);
        return UFSD_RC_IO;
    }

    dino->filesize = tlen;
    dino->addr[0]  = new_blk;
    return UFSD_RC_OK;
}

/* ============================================================
** ufsd_fs_stat
**
** The inodes are those of the inode list without inode 1, which is reserved.
** ============================================================ */
void
ufsd_fs_stat(const UFSD_DISK *disk, UFSD_FSSTAT *out)
{
    unsigned ipb;

    if (UFSD_IS_F2(disk)) {
        ufsd_f2_stat(disk, out);
        return;
    }

    ipb = disk->sb.inodes_per_block;
    if (ipb == 0) ipb = (unsigned)disk->blksize / UFSD_INODE_SIZE;

    out->bsize   = (unsigned)disk->blksize;
    out->blocks  = disk->sb.volume_size - disk->sb.datablock_start;
    out->bfree   = disk->sb.total_freeblock;
    out->inodes  = (disk->sb.datablock_start - disk->sb.ilist_sector) * ipb
                   - 1U;
    out->ifree   = disk->sb.total_freeinode;
    out->bcached = disk->sb.nfreeblock;
    out->icached = disk->sb.nfreeinode;
}

/* ============================================================
** ufsd_fs_orphans
**
** One block of the inode list per call; the cursor is its index.  The
** inodes of the block are collected and handed back before anything is
** freed, because freeing writes this very block.
** ============================================================ */
static unsigned
orphans_in_block(const char *buf, unsigned base, unsigned ipb, unsigned *cand)
{
    const UFSD_DINODE *dip;
    unsigned           i;
    unsigned           n;

    n = 0;
    for (i = 0; i < ipb; i++) {
        if (base + i <= 1U) continue;           /* reserved */
        dip = (const UFSD_DINODE *)(buf + i * UFSD_INODE_SIZE);
        if (dip->mode != 0 && dip->nlink == 0) cand[n++] = base + i;
    }
    return n;
}

int
ufsd_fs_orphans(UFSD_DISK *disk, unsigned *cursor, unsigned *cand,
                unsigned cap, unsigned *n)
{
    char     *buf;
    unsigned  ipb;
    unsigned  sector;
    int       rc;

    *n = 0;
    if (UFSD_IS_F2(disk)) {
        /* A disk that is never changed has no inode that lost its name. */
        *cursor = UFSD_FS_SCAN_END;
        return UFSD_RC_OK;
    }
    ipb = disk->sb.inodes_per_block;
    if (ipb == 0) ipb = (unsigned)disk->blksize / UFSD_INODE_SIZE;
    if (ipb > cap) return UFSD_RC_CORRUPT;

    sector = disk->sb.ilist_sector + *cursor;
    if (sector >= disk->sb.datablock_start) {
        *cursor = UFSD_FS_SCAN_END;
        return UFSD_RC_OK;
    }

    buf = (char *)malloc(disk->blksize);
    if (!buf) return UFSD_RC_IO;

    rc = ufsd_blk_read(disk, sector, buf);
    if (rc != UFSD_RC_OK) {
        rc = UFSD_RC_IO;
    } else {
        *n = orphans_in_block(buf, *cursor * ipb + 1U, ipb, cand);
        (*cursor)++;
        if (disk->sb.ilist_sector + *cursor >= disk->sb.datablock_start)
            *cursor = UFSD_FS_SCAN_END;
    }
    free(buf);
    return rc;
}

/* ============================================================
** ufsd_fs_file_write
**
** Format 1: each block of the range is read (a new one is zeros), changed
** and written whole, with a block of the file's map given where there is
** none.  The size is the caller's.  Format 2 fits the bytes into the
** fragments of the file (ufsd#u1w.c).
** ============================================================ */
int
ufsd_fs_file_write(UFSD_DISK *disk, unsigned ino, UFSD_DINODE *dino,
                   unsigned *pos, const char *src, unsigned count,
                   unsigned *written, int *sb_dirty)
{
    UFSD_BMWALK w;
    char       *blk;
    unsigned    bsz;
    unsigned    blk_idx;
    unsigned    blk_off;
    unsigned    chunk;
    unsigned    sector;
    int         rc;

    *written = 0U;
    if (UFSD_IS_F2(disk)) {
        rc = ufsd_f2_file_write(disk, ino, dino, pos, src, count, written);
        /* Everything the call changed is in storage: the block buffer, the
        ** groups, the counters.  Write it out, and the inode when the call
        ** changed it and no byte came of it (a grown tail, "no space"). */
        if (*written != 0U) *sb_dirty = 1;
        else if (rc != UFSD_RC_OK) (void)ufsd_f2_ino_write(disk, ino, dino);
        return rc;
    }

    bsz = (unsigned)disk->blksize;
    blk = (char *)malloc(bsz);
    if (!blk) return UFSD_RC_IO;

    rc = UFSD_RC_OK;
    ufsd_bmap_init(&w, disk, dino);
    while (*written < count) {
        blk_idx = *pos / bsz;
        blk_off = *pos % bsz;

        rc = ufsd_bmap_get(&w, blk_idx, &sector);
        if (rc != UFSD_RC_OK) break;
        if (sector == 0) {
            /* Allocate new data block (direct, single or double indirect) */
            rc = ufsd_bmap_alloc_at(disk, dino, blk_idx, &sector, sb_dirty);
            if (rc != UFSD_RC_OK) break;
            ufsd_bmap_reset(&w);            /* an indirect block changed */
            memset(blk, 0, bsz);
        } else {
            if (ufsd_blk_read(disk, sector, blk) != UFSD_RC_OK) {
                rc = UFSD_RC_IO;
                break;
            }
        }

        chunk = bsz - blk_off;
        if (chunk > count - *written)
            chunk = count - *written;

        memcpy(blk + blk_off, src + *written, chunk);

        if (ufsd_blk_write(disk, sector, blk) != UFSD_RC_OK) {
            rc = UFSD_RC_IO;
            break;
        }

        *written += chunk;
        *pos     += chunk;
    }

    ufsd_bmap_end(&w);
    free(blk);
    return rc;
}
