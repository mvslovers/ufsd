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
**   UFSD_FMT_2   4.4BSD UFS1 (plan-2.0, step B), big-endian: ufsd#u1.c
**                (mount, read), ufsd#u1a.c (allocator), ufsd#u1w.c (inode,
**                block map, file data), ufsd#u1d.c (directories, links).
**                A disk whose group cache would not fit the volume is
**                mounted read-only.
**
** The inode a caller sees is UFSD_DINODE whatever the disk holds.  A block
** number is a sector number of the data set, UFSD_DISK.blksize bytes.
**
** Where the dispatch is.  The functions that only forward (the second group
** below) are static inline here, and each of them asks `d->format ==
** UFSD_FMT_2` first; that is the one place.  ufsd_inode_release (ufsd#fil.c)
** is the one exception: it asks once, at its head.  The functions of the first group
** (ufsd#fs.c) switch on the format inside.
** Static inline, not external, so that a host test which stubs a layer
** below (ufsd_ino_read, ufsd_blk_read, ...) keeps stubbing it.
**
** Storage: format 1 costs one byte per mounted filesystem (UFSD_DISK.format,
** in padding that was there).  Format 2 costs a pointer and one UFSD_F2 with
** the 16 bytes of summary of each group, taken at mount; the cylinder groups
** and the indirect buffer are the one cache of all mounts (ufsdcg.h) and the
** records the one block buffer (ufsdbc.h).  Nothing per session or open file.
** The only other buffers are the ones the callers always had, one block each,
** taken and freed inside one call, and the indirect blocks of a block map
** walk (at most three).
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
    unsigned  ino;                           /* inode number, never 0       */
    char      name[UFSD_NAME_MAX_ANY + 1];   /* NUL-terminated              */
};

/* Format 2 (UFS1): what a mount keeps of the superblock, in the units of the
** disk.  Addresses are fragments of fsize bytes, so a block is frag of them;
** a block (bsize = UFSD_DISK.blksize bytes) is one BDAM record. */
/* The summary of one cylinder group, kept for every group while mounted
** (fs_cs: 16 bytes a group, written back at sync). */
typedef struct ufsd_f2cs UFSD_F2CS;
struct ufsd_f2cs {
    int       ndir;
    int       nbfree;
    int       nifree;
    int       nffree;
};

struct ufsd_f2 {
    unsigned  fsize;        /* fragment size in bytes                       */
    unsigned  frag;         /* fragments per block                          */
    unsigned  ncg;          /* cylinder groups                              */
    unsigned  ipg;          /* inodes per group                             */
    unsigned  fpg;          /* fragments per group                          */
    unsigned  iblkno;       /* first inode block of a group, in fragments   */
    unsigned  cgoffset;     /* the group's stagger (fs_old_cgoffset)        */
    unsigned  cgmask;       /* fs_old_cgmask                                */
    unsigned  symlen;       /* a link shorter than this lives in the inode  */
    unsigned  dsize;        /* data fragments of the file system            */
    unsigned  nbfree;       /* free blocks, as the superblock counts them   */
    unsigned  nifree;       /* free inodes                                  */
    unsigned  nffree;       /* free fragments outside whole free blocks     */
    unsigned  clean;        /* fs_clean, 1 = unmounted cleanly              */
    /* What only the allocator needs (a read-only mount has it too, so that
    ** one mount code serves both). */
    unsigned  ndir;         /* directories (fs_cstotal.cs_ndir)             */
    unsigned  size;         /* fragments of the file system (fs_size)       */
    unsigned  cblkno;       /* the group block, in fragments from the group */
    unsigned  csaddr;       /* the group summary area, a fragment address   */
    unsigned  cssize;       /* its bytes (whole fragments)                  */
    unsigned  cgsize;       /* bytes of a group block (fs_cgsize)           */
    unsigned  cpg;          /* cylinders per group                          */
    unsigned  spc;          /* sectors per cylinder (512 bytes each)        */
    unsigned  maxbpg;       /* blocks of one file in a group (fs_maxbpg)    */
    unsigned  minfree;      /* percent of the data space kept back          */
    unsigned  fsbtodb;      /* log2 of the sectors per fragment             */
    unsigned  fragshift;    /* log2 of the fragments per block              */
    unsigned  fshift;       /* log2 of the fragment size in bytes           */
    unsigned  contig;       /* fs_contigsumsize: cluster maps in the groups  */
    unsigned  wide;         /* 1: the superblock carries 64-bit counters    */
    unsigned  dirty;        /* 1: counters changed since the last write     */
    unsigned  wasclean;     /* 1: fs_clean was set when the mount began      */
    int       ioerr;        /* the last group or disk error of the allocator */
    UFSD_F2CS *cs;          /* ncg group summaries, right behind this struct */
};

/* The block pointers of a UFS1 inode in UFSD_DINODE.addr: 12 direct, then
** the single, double and triple indirect block. */
#define UFSD_F2_NDADDR      12U
#define UFSD_F2_MAXCG       240U  /* groups a mount holds (3,840 bytes of summaries) */
#define UFSD_F2_IND         12U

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

/* What ufsd_fs_detect found, for the message of a refusal.  boot_read and
** magic_read say whether the read worked; the words are 0 when it did not. */
typedef struct ufsd_fmt_found {
    unsigned boot_type;     /* first halfword of record 0                   */
    unsigned boot_check;    /* second halfword (the complement of a type 2) */
    unsigned magic_word;    /* the 4 bytes at byte 9564                     */
    unsigned char boot_read;
    unsigned char magic_read;
} UFSD_FMT_FOUND;

/* Which format does the data set hold?  Reads the boot block, and the word
** where a UFS1 superblock keeps its magic number (byte 9564 of the data set,
** whatever the block size), never anything else.  Returns UFSD_FMT_1 when the
** boot block is format 1's, then UFSD_FMT_2 when the magic is there, else
** UFSD_FMT_NONE; *found says what was read, for the message of a refusal (the
** word at 9564 is read only when the boot block is not format 1's).  Needs
** disk->dcb and disk->blksize.  A read error is UFSD_FMT_NONE too. */
int  ufsd_fs_detect(UFSD_DISK *disk, UFSD_FMT_FOUND *found)          asm("UFSD@FDT");

/* ---- Format 2, ufsd#u1.c: read-only, big-endian UFS1 ------------------ */

/* Read and check the superblock, keep its geometry in disk->f2.  The data
** set must have records of the file system's block size (4096 or more).
** UFSD_RC_OK, UFSD_RC_INVALID (not a UFS1 superblock UFSD can read) or
** UFSD_RC_IO. */
int  ufsd_f2_mount(UFSD_DISK *disk)                                  asm("UFSD@U1M");
/* Give back what the mount took. */
void ufsd_f2_umount(UFSD_DISK *disk)                                 asm("UFSD@U1U");
int  ufsd_f2_ino_read(UFSD_DISK *disk, unsigned ino, UFSD_DINODE *out) asm("UFSD@U1I");
/* The block map: *phys is the fragment address of the logical block, 0 for a
** hole.  A tail of fragments is a fragment address that is not a multiple of
** disk->f2->frag. */
int  ufsd_f2_bmap_get(UFSD_BMWALK *w, unsigned lbn, unsigned *phys)  asm("UFSD@U1B");
/* The data at fragment address frag, from its first byte on, in a buffer of
** disk->blksize bytes (what follows a tail of fragments is zero). */
int  ufsd_f2_data_read(UFSD_DISK *disk, unsigned frag, void *buf)    asm("UFSD@U1R");
unsigned ufsd_f2_dir_lookup(UFSD_DISK *disk, unsigned dir_ino,
                            const char *name)                        asm("UFSD@U1L");
int  ufsd_f2_dir_next(UFSD_DISK *disk, const UFSD_DINODE *dir,
                      unsigned *pos, UFSD_DIRITEM *out)              asm("UFSD@U1N");
int  ufsd_f2_link_read(UFSD_DISK *disk, const UFSD_DINODE *dino,
                       char *buf, unsigned bufsz, unsigned *len)     asm("UFSD@U1K");
void ufsd_f2_stat(const UFSD_DISK *disk, UFSD_FSSTAT *out)           asm("UFSD@U1S");

/* ---- Format 2, writing: ufsd#u1w.c, ufsd#u1d.c, ufsd#u1a.c ------------ */

/* The inode from a UFSD_DINODE (what it cannot hold stays as it is on the
** disk); a mode of 0 clears it for good. */
int  ufsd_f2_ino_write(UFSD_DISK *disk, unsigned ino,
                       const UFSD_DINODE *in)                        asm("UFSD@U1W");
/* Take an inode near parent (a directory goes to a group of its own). */
int  ufsd_f2_ino_alloc(UFSD_DISK *disk, unsigned parent, int isdir,
                       unsigned *ino)                                asm("UFSD@U1C");
/* Zero the inode on disk and give it back; isdir says which count. */
int  ufsd_f2_ino_free(UFSD_DISK *disk, unsigned ino, int isdir)      asm("UFSD@U1Z");
/* The same for an inode in use: it finds out itself whether it is a directory. */
int  ufsd_f2_ino_release(UFSD_DISK *disk, unsigned ino)              asm("UFSD@U12");
/* Free every block from logical block first on, or all of them; *dino is
** changed, the caller writes it.  Its filesize is the size before the cut. */
int  ufsd_f2_bmap_free_from(UFSD_DISK *disk, UFSD_DINODE *dino,
                            unsigned first)                          asm("UFSD@U1X");
int  ufsd_f2_bmap_free_all(UFSD_DISK *disk, UFSD_DINODE *dino)       asm("UFSD@U1Y");
/* Set the size of a file or directory; the caller writes the inode. */
int  ufsd_f2_trunc(UFSD_DISK *disk, unsigned ino, UFSD_DINODE *dino,
                   unsigned length)                                  asm("UFSD@U1T");
/* Write count bytes at *pos; *written, *pos and dino->filesize say how far it
** got, also when it returns an error (UFSD_RC_NOSPACE, UFSD_RC_IO). */
int  ufsd_f2_file_write(UFSD_DISK *disk, unsigned ino, UFSD_DINODE *dino,
                        unsigned *pos, const char *src, unsigned count,
                        unsigned *written)                           asm("UFSD@U1V");
int  ufsd_f2_dir_make(UFSD_DISK *disk, unsigned self, unsigned parent,
                      UFSD_DINODE *dino)                             asm("UFSD@U13");
int  ufsd_f2_dir_add(UFSD_DISK *disk, unsigned dir_ino, const char *name,
                     unsigned ino)                                   asm("UFSD@U14");
int  ufsd_f2_dir_remove(UFSD_DISK *disk, unsigned dir_ino,
                        const char *name)                            asm("UFSD@U15");
int  ufsd_f2_dir_reparent(UFSD_DISK *disk, unsigned dir_ino,
                          unsigned parent)                           asm("UFSD@U16");
int  ufsd_f2_link_make(UFSD_DISK *disk, const char *target, unsigned tlen,
                       UFSD_DINODE *dino)                            asm("UFSD@U17");
/* Write the groups, the summaries, the superblock and the records that
** changed; close does it for the last time and marks the mount clean. */
int  ufsd_f2_sync(UFSD_DISK *disk)                                   asm("UFSD@U1G");
int  ufsd_f2_close(UFSD_DISK *disk)                                  asm("UFSD@U10");
/* The abend path: no clean mark; what a request that did not finish
** (inflight) left in the caches is dropped, not written (#272). */
int  ufsd_f2_abort(UFSD_DISK *disk, int inflight)                    asm("UFSD@U18");
/* The block buffer and the group cache of a read/write mount.
** UFSD_RC_NOSPACE: the volume does not fit the cache, mount it read-only. */
int  ufsd_f2_attach(UFSD_STC *stc, UFSD_DISK *disk)                  asm("UFSD@U11");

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

/* Write count bytes at *pos of the file in *dino, block by block.  *written
** and *pos say how far it got, also on an error (UFSD_RC_NOSPACE, UFSD_RC_IO),
** and *dino holds the size and the pointers so far: the caller writes it.
** *sb_dirty is set when the allocator state changed (format 1 only). */
int  ufsd_fs_file_write(UFSD_DISK *disk, unsigned ino, UFSD_DINODE *dino,
                        unsigned *pos, const char *src, unsigned count,
                        unsigned *written, int *sb_dirty)            asm("UFSD@FFW");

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
** Forwards.  Format 1 calls the V7 code, format 2 the ufsd#u1*.c modules.
** A format 2 disk has no free list to rebuild (fsck_ffs checks it): that
** request is refused with UFSD_RC_ROFS.
** ============================================================ */

#define UFSD_IS_F2(d)   ((d)->format == UFSD_FMT_2)

/* The longest name a directory of this disk can hold. */
static inline unsigned
ufsd_fs_name_max(const UFSD_DISK *d)
{ return UFSD_IS_F2(d) ? UFSD_NAME_MAX_ANY : UFSD_NAME_MAX; }

/* A read/write mount of a format 2 disk takes the storage its allocator
** needs; UFSD_RC_NOSPACE says it cannot (mount it read-only).  Format 1 needs
** nothing. */
static inline int
ufsd_fs_attach(UFSD_STC *stc, UFSD_DISK *d)
{ return UFSD_IS_F2(d) ? ufsd_f2_attach(stc, d) : UFSD_RC_OK; }

/* Mount: read and validate the allocator state; repair what an older UFSD
** left; rebuild the free lists on request (MODIFY REBUILD).  A format 2 disk
** has nothing to repair and nothing to rebuild (fsck_ffs does that). */
static inline int
ufsd_fs_mount(UFSD_DISK *d)
{ return UFSD_IS_F2(d) ? ufsd_f2_mount(d) : ufsd_sb_read(d); }
static inline int
ufsd_fs_mount_check(UFSD_DISK *d)
{ return UFSD_IS_F2(d) ? UFSD_RC_OK : ufsd_sb_mount_check(d); }
static inline int
ufsd_fs_rebuild(UFSD_DISK *d)
{ return UFSD_IS_F2(d) ? UFSD_RC_ROFS : ufsd_sb_rebuild_free(d); }

/* Write the allocator state (the free lists and counts, or the cylinder
** groups, summaries and superblock of a format 2 disk) and what the block
** buffer holds to disk.  The close is the last one before the unmount. */
static inline int
ufsd_fs_sync(UFSD_DISK *d)
{ return UFSD_IS_F2(d) ? ufsd_f2_sync(d) : ufsd_sb_write(d); }
static inline int
ufsd_fs_close(UFSD_DISK *d)
{ return UFSD_IS_F2(d) ? ufsd_f2_close(d) : ufsd_sb_write(d); }
/* The same on the abend path (ufsd_ufs_term, abend = 1).  A format 1 disk
** writes its superblock as it does at a close; it has no clean mark. */
static inline int
ufsd_fs_abort(UFSD_DISK *d, int inflight)
{ return UFSD_IS_F2(d) ? ufsd_f2_abort(d, inflight) : ufsd_sb_write(d); }

/* Inodes: read, write, take a free one, give one back. */
static inline int
ufsd_fs_ino_read(UFSD_DISK *d, unsigned ino, UFSD_DINODE *out)
{ return UFSD_IS_F2(d) ? ufsd_f2_ino_read(d, ino, out)
                       : ufsd_ino_read(d, ino, out); }
static inline int
ufsd_fs_ino_write(UFSD_DISK *d, unsigned ino, const UFSD_DINODE *in)
{ return UFSD_IS_F2(d) ? ufsd_f2_ino_write(d, ino, in)
                       : ufsd_ino_write(d, ino, in); }
/* A new inode: parent is a directory it will be entered in (where a format 2
** disk places it), isdir 1 for a directory. */
static inline int
ufsd_fs_ino_alloc(UFSD_DISK *d, unsigned parent, int isdir, unsigned *ino)
{ return UFSD_IS_F2(d) ? ufsd_f2_ino_alloc(d, parent, isdir, ino)
                       : ufsd_sb_alloc_inode(d, ino); }
/* Give an inode that was never entered anywhere back (an inode that was in
** use goes through ufsd_inode_release). */
static inline void
ufsd_fs_ino_free(UFSD_DISK *d, unsigned ino, int isdir)
{ if (UFSD_IS_F2(d)) (void)ufsd_f2_ino_free(d, ino, isdir);
  else ufsd_sb_free_inode(d, ino); }

/* Blocks: take a free one, give one back, read and write one by number.  The
** number of a format 2 block is a fragment address (ufsd_f2_data_read). */
static inline int
ufsd_fs_blk_alloc(UFSD_DISK *d, unsigned *blk)
{ return UFSD_IS_F2(d) ? UFSD_RC_NOTIMPL : ufsd_sb_alloc_block(d, blk); }
static inline void
ufsd_fs_blk_free(UFSD_DISK *d, unsigned blk)
{ if (!UFSD_IS_F2(d)) ufsd_sb_free_block(d, blk); }
static inline int
ufsd_fs_data_read(UFSD_DISK *d, unsigned blk, void *buf)
{ return UFSD_IS_F2(d) ? ufsd_f2_data_read(d, blk, buf)
                       : ufsd_blk_read(d, blk, buf); }
static inline int
ufsd_fs_data_write(UFSD_DISK *d, unsigned blk, void *buf)
{ return UFSD_IS_F2(d) ? UFSD_RC_NOTIMPL : ufsd_blk_write(d, blk, buf); }

/* The block map of an inode: logical block to disk block (a walk keeps what
** it has read), give logical block lbn a disk block, free the whole map. */
static inline void
ufsd_fs_bmap_init(UFSD_BMWALK *w, UFSD_DISK *d, const UFSD_DINODE *dino)
{ ufsd_bmap_init(w, d, dino); }
static inline int
ufsd_fs_bmap_get(UFSD_BMWALK *w, unsigned lbn, unsigned *phys)
{ return UFSD_IS_F2(w->disk) ? ufsd_f2_bmap_get(w, lbn, phys)
                             : ufsd_bmap_get(w, lbn, phys); }
static inline void
ufsd_fs_bmap_reset(UFSD_BMWALK *w)      { ufsd_bmap_reset(w); }
static inline void
ufsd_fs_bmap_end(UFSD_BMWALK *w)        { ufsd_bmap_end(w); }
static inline int
ufsd_fs_bmap_alloc_at(UFSD_DISK *d, UFSD_DINODE *dino, unsigned lbn,
                      unsigned *blk, int *sync)
{ return UFSD_IS_F2(d) ? UFSD_RC_NOTIMPL
                       : ufsd_bmap_alloc_at(d, dino, lbn, blk, sync); }
static inline int
ufsd_fs_bmap_free_all(UFSD_DISK *d, UFSD_DINODE *dino)
{ return UFSD_IS_F2(d) ? ufsd_f2_bmap_free_all(d, dino)
                       : ufsd_bmap_free_all(d, dino); }
/* Free every block from logical block first_lbn on (holes are skipped, an
** indirect block that is left empty goes too); the inode keeps the rest. */
static inline int
ufsd_fs_bmap_free_from(UFSD_DISK *d, UFSD_DINODE *dino, unsigned first_lbn)
{ return UFSD_IS_F2(d) ? ufsd_f2_bmap_free_from(d, dino, first_lbn)
                       : ufsd_bmap_free_from(d, dino, first_lbn); }
/* The disk block of logical block lbn without a walk; *phys is 0 for a hole.
** The walk of the disk's own format, and it ends the walk it began. */
static inline int
ufsd_fs_bmap_resolve(UFSD_DISK *d, const UFSD_DINODE *dino, unsigned lbn,
                     unsigned *phys)
{
    UFSD_BMWALK w;
    int         rc;

    if (!UFSD_IS_F2(d)) return ufsd_bmap_resolve(d, dino, lbn, phys);
    ufsd_bmap_init(&w, d, dino);
    rc = ufsd_f2_bmap_get(&w, lbn, phys);
    ufsd_bmap_end(&w);
    return rc;
}
/* How many logical blocks a file can have on this disk: 12 direct blocks and
** what one, two and three levels of indirect blocks reach (0xFFFFFFFF when
** that does not fit an unsigned). */
static inline unsigned
ufsd_fs_bmap_max_blocks(const UFSD_DISK *d)
{
    unsigned n;

    if (!UFSD_IS_F2(d)) return ufsd_bmap_max_blocks(d);
    n = (unsigned)d->blksize / 4U;
    if (n > 1024U) return 0xFFFFFFFFU;
    return UFSD_F2_NDADDR + n + n * n + n * n * n;
}

/* The longest symbolic link target ufsd_fs_link_make can store. */
static inline unsigned
ufsd_fs_link_max(const UFSD_DISK *d)    { return (unsigned)d->blksize - 1U; }

/* Directories: look a name up, add and remove an entry, walk a path. */
static inline unsigned
ufsd_fs_dir_lookup(UFSD_DISK *d, unsigned dir, const char *name)
{ return UFSD_IS_F2(d) ? ufsd_f2_dir_lookup(d, dir, name)
                       : ufsd_dir_lookup(d, dir, name); }
static inline int
ufsd_fs_dir_add(UFSD_DISK *d, unsigned dir, const char *name, unsigned ino)
{ return UFSD_IS_F2(d) ? ufsd_f2_dir_add(d, dir, name, ino)
                       : ufsd_dir_add(d, dir, name, ino); }
static inline int
ufsd_fs_dir_remove(UFSD_DISK *d, unsigned dir, const char *name)
{ return UFSD_IS_F2(d) ? ufsd_f2_dir_remove(d, dir, name)
                       : ufsd_dir_remove(d, dir, name); }
static inline unsigned
ufsd_fs_path_lookup(UFSD_DISK *d, unsigned start, const char *path,
                    unsigned *parent, char *name)
{ return ufsd_path_lookup(d, start, path, parent, name); }

#endif /* UFSDFS_H */
