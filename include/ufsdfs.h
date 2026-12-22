/*
** UFSDFS.H - the storage layer interface
**
** Everything the requests (ufsd#fil, #nam, #sym), the mount code (#ini) and
** the operator commands (#cmd) ask of the disk goes through the functions
** below: no request reads an inode list block, parses a directory block,
** reads a free list counter or knows where a symbolic link keeps its target.
** The layout behind them is the format of the disk, UFSD_DISK.format:
**
**   UFSD_FMT_1   the V7 layout of internals/ufsdisk-spec.md (this file's
**                only implementation: ufsd#ino, #sbl, #bmp, #dir, #blk and
**                the format 1 half of ufsd#fs.c)
**   UFSD_FMT_2   4.4BSD UFS1 (plan-2.0, step B); detected, not mounted yet
**
** The inode a caller sees is UFSD_DINODE whatever the disk holds.  A block
** number is a sector number of the data set, UFSD_DISK.blksize bytes.
**
** Where the dispatch is.  The functions that only forward (the first group
** below) are static inline here, one line each, and call format 1 directly.
** The format 2 step adds `if (d->format == UFSD_FMT_2)` to each of them;
** that is the one place, and it costs nothing while there is one format.  The
** functions of the second group (ufsd#fs.c) switch on the format inside.
** Static inline, not external, so that a host test which stubs a layer
** below (ufsd_ino_read, ufsd_blk_read, ...) keeps stubbing it.
**
** Storage: one byte per mounted filesystem (UFSD_DISK.format, in padding that
** was there), none per session or open file.  The only buffers are the ones
** the callers always had, one block each, taken and freed inside one call.
*/

#ifndef UFSDFS_H
#define UFSDFS_H

#define UFSD_FMT_1      0U   /* zero: a zeroed UFSD_DISK is format 1        */
#define UFSD_FMT_2      1U
#define UFSD_FMT_NONE   0xFFU /* ufsd_fs_detect: neither                    */

/* "No further entry" of ufsd_fs_dir_next and ufsd_fs_orphans: not an error.
** Distinct from every UFSD_RC_* code. */
#define UFSD_FS_END     1

/* End of a scan cursor (ufsd_fs_orphans). */
#define UFSD_FS_SCAN_END  0xFFFFFFFFU

/* One directory entry as a request sees it. */
typedef struct ufsd_diritem UFSD_DIRITEM;
struct ufsd_diritem {
    unsigned  ino;                       /* inode number, never 0           */
    char      name[UFSD_NAME_MAX + 1];   /* NUL-terminated                  */
};

/* What STATFS and the operator display ask of a filesystem. */
typedef struct ufsd_fsstat UFSD_FSSTAT;
struct ufsd_fsstat {
    unsigned  bsize;        /* block size in bytes                          */
    unsigned  blocks;       /* data blocks                                  */
    unsigned  bfree;        /* free data blocks                             */
    unsigned  inodes;       /* inodes (without the reserved one)            */
    unsigned  ifree;        /* free inodes                                  */
    unsigned  bcached;      /* free blocks the allocator holds ready        */
    unsigned  icached;      /* free inodes the allocator holds ready        */
};

/* ============================================================
** Functions that are not a forward (ufsd#fs.c)
** ============================================================ */

/* Which format does the data set hold?  Reads the boot block, and the word
** where a UFS1 superblock keeps its magic number (byte 9564 of the data set,
** whatever the block size), never anything else.  Returns UFSD_FMT_1 when the
** boot block is format 1's, then UFSD_FMT_2 when the magic is there, else
** UFSD_FMT_NONE; *boot_type is the first halfword of sector 0 for the message
** of a refusal.  Needs disk->dcb and disk->blksize.  A read error is
** UFSD_FMT_NONE too. */
int  ufsd_fs_detect(UFSD_DISK *disk, unsigned *boot_type)            asm("UFSD@FDT");

/* A new, empty directory: the inode gets its first block holding "." (self)
** and ".." (parent), its size and its block address.  Mode, owner, times and
** link count are the caller's, which has zeroed *dino.  On failure no block is held.  UFSD_RC_NOSPACE
** or UFSD_RC_IO. */
int  ufsd_fs_dir_make(UFSD_DISK *disk, unsigned self, unsigned parent,
                      UFSD_DINODE *dino)                              asm("UFSD@FDM");

/* 1 when the directory holds nothing but "." and "..", 0 when it holds
** something or cannot be read. */
int  ufsd_fs_dir_isempty(UFSD_DISK *disk, unsigned dir_ino)         asm("UFSD@FDY");

/* The next entry of a directory at or after *pos, a position that counts
** every slot, free ones too, from 0.  On UFSD_RC_OK *out holds the entry and
** *pos is the position after it; UFSD_FS_END at the end (*pos unchanged);
** UFSD_RC_IO when no storage is left.  A block that cannot be read is
** skipped. */
int  ufsd_fs_dir_next(UFSD_DISK *disk, const UFSD_DINODE *dir,
                      unsigned *pos, UFSD_DIRITEM *out)              asm("UFSD@FDN");

/* Make the ".." entry of directory dir_ino name parent. */
int  ufsd_fs_dir_reparent(UFSD_DISK *disk, unsigned dir_ino,
                          unsigned parent)                           asm("UFSD@FDR");

/* The target of a symbolic link, NUL-terminated in buf, its length in *len.
** UFSD_RC_NOFILE for an empty target; UFSD_RC_IO for a damaged inode, a
** target of bufsz or more bytes, or a read error. */
int  ufsd_fs_link_read(UFSD_DISK *disk, const UFSD_DINODE *dino,
                       char *buf, unsigned bufsz, unsigned *len)     asm("UFSD@FLR");

/* Store a symbolic link target of tlen bytes (not NUL-terminated) in the
** inode: its storage and its size.  The caller has checked the length
** against ufsd_fs_link_max and zeroed *dino.  On failure nothing is held.
** UFSD_RC_NOSPACE or UFSD_RC_IO. */
int  ufsd_fs_link_make(UFSD_DISK *disk, const char *target, unsigned tlen,
                       UFSD_DINODE *dino)                            asm("UFSD@FLM");

/* Sizes and free counts, as STATFS and the operator display report them. */
void ufsd_fs_stat(const UFSD_DISK *disk, UFSD_FSSTAT *out)           asm("UFSD@FST");

/* The inodes that are in use and have no link, one unit of the inode list at
** a time.  *cursor is 0 at the start; each call fills cand with the orphans
** of one unit (at most cap of them: UFSD_RC_CORRUPT when a unit can hold
** more), counts them in *n, and moves *cursor on; UFSD_FS_SCAN_END after the
** last unit.  UFSD_RC_IO on a read error or when no storage is left.  The
** caller frees the candidates between the calls; the unit just read is not
** read again. */
int  ufsd_fs_orphans(UFSD_DISK *disk, unsigned *cursor, unsigned *cand,
                     unsigned cap, unsigned *n)                      asm("UFSD@FOR");

/* ============================================================
** Forwards.  Format 1 is the only target; see the top of this file.
** ============================================================ */

/* Mount: read and validate the allocator state; repair what an older UFSD
** left; rebuild the free lists on request (MODIFY REBUILD). */
static inline int
ufsd_fs_mount(UFSD_DISK *d)             { return ufsd_sb_read(d); }
static inline int
ufsd_fs_mount_check(UFSD_DISK *d)       { return ufsd_sb_mount_check(d); }
static inline int
ufsd_fs_rebuild(UFSD_DISK *d)           { return ufsd_sb_rebuild_free(d); }

/* Write the allocator state (the free lists and counts) to disk. */
static inline int
ufsd_fs_sync(UFSD_DISK *d)              { return ufsd_sb_write(d); }

/* Inodes: read, write, take a free one, give one back. */
static inline int
ufsd_fs_ino_read(UFSD_DISK *d, unsigned ino, UFSD_DINODE *out)
{ return ufsd_ino_read(d, ino, out); }
static inline int
ufsd_fs_ino_write(UFSD_DISK *d, unsigned ino, const UFSD_DINODE *in)
{ return ufsd_ino_write(d, ino, in); }
static inline int
ufsd_fs_ino_alloc(UFSD_DISK *d, unsigned *ino)
{ return ufsd_sb_alloc_inode(d, ino); }
static inline void
ufsd_fs_ino_free(UFSD_DISK *d, unsigned ino)
{ ufsd_sb_free_inode(d, ino); }

/* Blocks: take a free one, give one back, read and write one by number. */
static inline int
ufsd_fs_blk_alloc(UFSD_DISK *d, unsigned *blk)
{ return ufsd_sb_alloc_block(d, blk); }
static inline void
ufsd_fs_blk_free(UFSD_DISK *d, unsigned blk)
{ ufsd_sb_free_block(d, blk); }
static inline int
ufsd_fs_data_read(UFSD_DISK *d, unsigned blk, void *buf)
{ return ufsd_blk_read(d, blk, buf); }
static inline int
ufsd_fs_data_write(UFSD_DISK *d, unsigned blk, void *buf)
{ return ufsd_blk_write(d, blk, buf); }

/* The block map of an inode: logical block to disk block (a walk keeps what
** it has read), give logical block lbn a disk block, free the whole map. */
static inline void
ufsd_fs_bmap_init(UFSD_BMWALK *w, UFSD_DISK *d, const UFSD_DINODE *dino)
{ ufsd_bmap_init(w, d, dino); }
static inline int
ufsd_fs_bmap_get(UFSD_BMWALK *w, unsigned lbn, unsigned *phys)
{ return ufsd_bmap_get(w, lbn, phys); }
static inline void
ufsd_fs_bmap_reset(UFSD_BMWALK *w)      { ufsd_bmap_reset(w); }
static inline void
ufsd_fs_bmap_end(UFSD_BMWALK *w)        { ufsd_bmap_end(w); }
static inline int
ufsd_fs_bmap_alloc_at(UFSD_DISK *d, UFSD_DINODE *dino, unsigned lbn,
                      unsigned *blk, int *sync)
{ return ufsd_bmap_alloc_at(d, dino, lbn, blk, sync); }
static inline int
ufsd_fs_bmap_free_all(UFSD_DISK *d, UFSD_DINODE *dino)
{ return ufsd_bmap_free_all(d, dino); }

/* The longest symbolic link target ufsd_fs_link_make can store. */
static inline unsigned
ufsd_fs_link_max(const UFSD_DISK *d)    { return (unsigned)d->blksize - 1U; }

/* Directories: look a name up, add and remove an entry, walk a path. */
static inline unsigned
ufsd_fs_dir_lookup(UFSD_DISK *d, unsigned dir, const char *name)
{ return ufsd_dir_lookup(d, dir, name); }
static inline int
ufsd_fs_dir_add(UFSD_DISK *d, unsigned dir, const char *name, unsigned ino)
{ return ufsd_dir_add(d, dir, name, ino); }
static inline int
ufsd_fs_dir_remove(UFSD_DISK *d, unsigned dir, const char *name)
{ return ufsd_dir_remove(d, dir, name); }
static inline unsigned
ufsd_fs_path_lookup(UFSD_DISK *d, unsigned start, const char *path,
                    unsigned *parent, char *name)
{ return ufsd_path_lookup(d, start, path, parent, name); }

#endif /* UFSDFS_H */
