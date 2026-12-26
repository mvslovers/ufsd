/* UFSD#FS.C - the storage layer: format detection, and the two functions of
**             ufsdfs.h that are not a plain forward to format 2
**
** ufsd_fs_detect         which format a data set holds (UFSD@FDT)
** ufsd_fs_dir_isempty    only "." and ".." left? (UFSD@FDY)
** ufsd_fs_file_write     bytes into a file, block by block (UFSD@FFW)
**
** The disk format of UFSD 1.x (format 1) is recognized here and refused at
** mount (ufsd#ini.c); nothing else of it is left in the server.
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
** The boot block of format 1 is looked for first: a format 1 disk has no UFS1
** magic where a UFS1 disk has it, and it is told apart so that the mount can
** name it.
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
** ufsd_fs_dir_isempty
** ============================================================ */

/* Format 2: walk the entries until one that is not "." or "..". */
int
ufsd_fs_dir_isempty(UFSD_DISK *disk, unsigned dir_ino)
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


/* ============================================================
** ufsd_fs_file_write
** ============================================================ */
int
ufsd_fs_file_write(UFSD_DISK *disk, unsigned ino, UFSD_DINODE *dino,
                   unsigned *pos, const char *src, unsigned count,
                   unsigned *written, int *sb_dirty)
{
    int rc;

    *written = 0U;
    rc = ufsd_f2_file_write(disk, ino, dino, pos, src, count, written);
    if (*written != 0U) {
        *sb_dirty = 1;
    } else if (rc != UFSD_RC_OK) {
        /* The inode can name a block the request added.  The group that has
        ** it as used must be on the disk before a later read can push the
        ** inode out (#538), so sync here: the caller does not, with nothing
        ** written.  The request answers its own error either way. */
        (void)ufsd_f2_ino_write(disk, ino, dino);
        (void)ufsd_f2_sync(disk);
    }
    return rc;
}
