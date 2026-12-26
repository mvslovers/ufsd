/*
** UFSDF2.H - format 2 (4.4BSD UFS1): what the modules ufsd#u1*.c share
**
** Not for the requests: they go through ufsdfs.h.  This header holds the
** layout of the superblock, the inode and the cylinder group block as the
** modules read and write it (big-endian, always through the accessors below,
** never through a structure laid over a buffer), the geometry arithmetic,
** and the calls between the format 2 modules.
**
**   ufsd#u1.c   mount, read: inode, block map, directory scan, symlink
**   ufsd#u1a.c  the allocator: groups, blocks, fragments, inodes
**   ufsd#u1w.c  writing: inode, block map, truncate, file data, sync
**   ufsd#u1d.c  writing directories and symbolic links
**
** The allocation logic follows the 4.4BSD Fast File System (McKusick, Joy,
** Leffler, Fabry; the sys/ufs/ffs sources of 4.4BSD, FreeBSD and NetBSD, BSD
** licence): ffs_alloc.c, ffs_balloc.c, ffs_inode.c.  See the head of each
** file for which routine it follows.
*/

#ifndef UFSDF2_H
#define UFSDF2_H

#include "ufsdcg.h"
#include "ufsdbc.h"
#include <stdlib.h>

/* ---- work buffers ------------------------------------------------------ */
/* A buffer that a call of the format 2 modules takes and frees again.  A
** request that gets none ends where it is, and half of what it writes can be
** on the disk, as after a failed read or write: the disk is then not marked
** clean (ufsd#390).  The buffers of the mount are not taken here: a mount
** that fails has written nothing. */
static inline void *
f2_workbuf(UFSD_DISK *disk, size_t len)
{
    void *p = malloc(len);

    if (!p) disk->no_clean_mark = 1U;
    return p;
}

/* ---- big-endian access ------------------------------------------------ */
/* On MVS the machine is big-endian and every field of a superblock, inode,
** group block and directory entry sits on its natural boundary, so a field is
** one load or store: the byte-wise form costs 40 bytes of code a load, and
** there are hundreds.  Everywhere else (the host tests) the bytes are
** assembled, which is what lets the same code read the image makefs writes.
** The callers keep to the boundaries: buffers are doublewords, an inode is
** at a multiple of 128, an entry at a multiple of 4 (a directory chunk whose
** records are not is skipped before any field of it is read). */
#ifdef __MVS__
typedef unsigned __attribute__((may_alias))        f2_w32;
typedef unsigned short __attribute__((may_alias))  f2_w16;

static inline unsigned
f2_get32(const unsigned char *p)
{ return *(const f2_w32 *)p; }

static inline unsigned
f2_get16(const unsigned char *p)
{ return *(const f2_w16 *)p; }

static inline void
f2_put32(unsigned char *p, unsigned v)
{ *(f2_w32 *)p = v; }

static inline void
f2_put16(unsigned char *p, unsigned v)
{ *(f2_w16 *)p = (unsigned short)v; }
#else
static inline unsigned
f2_get32(const unsigned char *p)
{
    return ((unsigned)p[0] << 24) | ((unsigned)p[1] << 16)
         | ((unsigned)p[2] << 8) | (unsigned)p[3];
}

static inline unsigned
f2_get16(const unsigned char *p)
{
    return ((unsigned)p[0] << 8) | (unsigned)p[1];
}

static inline void
f2_put32(unsigned char *p, unsigned v)
{
    p[0] = (unsigned char)(v >> 24);
    p[1] = (unsigned char)(v >> 16);
    p[2] = (unsigned char)(v >> 8);
    p[3] = (unsigned char)v;
}

static inline void
f2_put16(unsigned char *p, unsigned v)
{
    p[0] = (unsigned char)(v >> 8);
    p[1] = (unsigned char)v;
}
#endif

/* The write modules work on 4096-byte blocks: that is what the group cache
** holds (UFSD_CG_SLOT), and a volume of another block size is mounted
** read-only (ufsd_f2_attach).  A constant, so that the arithmetic below is
** shifts and masks and not divisions. */
#define F2_BSZ          UFSD_CG_SLOT

/* ---- the superblock (struct fs of UFS1), offsets in bytes ------------- */
#define F2_SB_AT        8192U           /* byte offset of the superblock   */
#define F2_SB_SIZE      1380U           /* up to and with fs_magic         */
#define SB_SBLKNO       8U
#define SB_CBLKNO       12U
#define SB_IBLKNO       16U
#define SB_DBLKNO       20U
#define SB_CGOFFSET     24U             /* fs_old_cgoffset                 */
#define SB_CGMASK       28U             /* fs_old_cgmask                   */
#define SB_OLD_SIZE     36U
#define SB_OLD_DSIZE    40U
#define SB_NCG          44U
#define SB_BSIZE        48U
#define SB_FSIZE        52U
#define SB_FRAG         56U
#define SB_MINFREE      60U
#define SB_MAXBPG       92U
#define SB_FRAGSHIFT    96U
#define SB_FSBTODB      100U
#define SB_NINDIR       116U
#define SB_INOPB        120U
#define SB_NSPF         124U
#define SB_OLD_CSADDR   152U
#define SB_CSSIZE       156U
#define SB_CGSIZE       160U
#define SB_SPC          172U
#define SB_CPG          180U
#define SB_IPG          184U
#define SB_FPG          188U
#define SB_CSTOTAL      192U            /* ndir, nbfree, nifree, nffree    */
#define SB_FMOD         208U
#define SB_CLEAN        209U
#define SB_OLD_FLAGS    211U            /* fs_old_flags: bit 0x80 = the wide fields count */
#define SB_CSTOTAL64    1008U           /* the same, 64 bits each          */
#define SB_SIZE64       1080U
#define SB_DSIZE_LO     1092U           /* low word of the 64-bit fs_dsize */
#define SB_CSADDR64     1100U           /* low word of fs_csaddr           */
#define SB_CONTIGSUM    1316U
#define SB_MAXSYMLEN    1320U
#define SB_INODEFMT     1324U           /* 2 = 4.4BSD inodes               */
#define SB_MAGIC        1372U
#define F2_MAGIC        0x00011954U
#define F2_INODEFMT     2U
#define F2_FLAGS_UPDATED 0x80U          /* FS_FLAGS_UPDATED in fs_old_flags */

/* ---- the inode: 128 bytes ---------------------------------------------- */
#define DI_MODE         0U
#define DI_NLINK        2U
#define DI_SIZE_HI      8U
#define DI_SIZE_LO      12U
#define DI_ATIME        16U             /* then nsec; mtime 24, ctime 32   */
#define DI_MTIME        24U
#define DI_CTIME        32U
#define DI_DB           40U             /* 12 direct, then 3 indirect      */
#define DI_BLOCKS       104U            /* 512-byte units                  */
#define DI_GEN          108U
#define DI_UID          112U
#define DI_GID          116U
#define DI_CODEPAGE     120U            /* the spike's choice (RESULT.md 2) */
#define DI_INODE_SIZE   128U
#define F2_NADDR        15U             /* pointers kept in addr[]         */
#define F2_FASTLINK     60U             /* bytes of a link kept in the inode */
/* UFSD_DINODE.addr[F2_NADDR] carries di_blocks, the 512-byte units the
** inode owns: the allocator keeps it, ufsd_f2_ino_write stores it. */
#define F2_ADDR_BLOCKS  15U

/* ---- the cylinder group block (struct cg), offsets in bytes ------------- */
#define CG_MAGIC_AT     4U
#define CG_CGX          12U
#define CG_NBFREE       28U             /* cg_cs: ndir 24, nbfree, nifree, nffree */
#define CG_NDIR         24U
#define CG_NIFREE       32U
#define CG_NFFREE       36U
#define CG_ROTOR        40U
#define CG_FROTOR       44U
#define CG_IROTOR       48U
#define CG_FRSUM        52U             /* 8 words: runs of 1..7 fragments */
#define CG_BTOTOFF      84U
#define CG_BOFF         88U
#define CG_IUSEDOFF     92U
#define CG_FREEOFF      96U
#define CG_HDR_END      168U            /* the header: tables start behind   */
#define CG_MAGIC        0x090255U

/* ---- a directory entry (struct direct) --------------------------------- */
#define DE_FIXED        8U              /* inode 4, reclen 2, type 1, namlen 1 */
#define F2_DIRBLK       512U            /* no entry crosses a chunk        */
#define DT_DIR          4U
#define DT_REG          8U
#define DT_LNK          10U
/* Bytes an entry of a name of n characters needs. */
#define F2_DIRSIZ(n)    ((DE_FIXED + (n) + 1U + 3U) & ~3U)

/* ---- geometry ----------------------------------------------------------- */
#define F2_ROOT         2U

/* A fragment address and sizes in whole fragments, by shifts: fs_frag and
** fs_fsize are powers of two, and a division costs far more code than a
** shift on this machine. */
#define F2_FBLK(f, fa)    ((fa) >> (f)->fragshift)             /* its block (record) */
#define F2_FOFF(f, fa)    ((fa) & ((f)->frag - 1U))            /* fragment in block  */
#define F2_FBASE(f, fa)   ((fa) & ~((f)->frag - 1U))           /* first of its block */
#define F2_NFRAG(f, n)    ((n) >> (f)->fshift)                 /* bytes -> fragments */
#define F2_FRBYTES(f, n)  ((n) << (f)->fshift)                 /* fragments -> bytes */
#define F2_FSROUND(f, n)  (((n) + (f)->fsize - 1U) & ~((f)->fsize - 1U))

static inline unsigned
f2_cgstart(const UFSD_F2 *f, unsigned c)
{ return f->fpg * c + f->cgoffset * (c & ~f->cgmask); }

/* Record and offset of an inode. */
static inline void
f2_ino_at(const UFSD_F2 *f, unsigned bsz, unsigned ino,
          unsigned *rec, unsigned *off)
{
    unsigned inopb = bsz / DI_INODE_SIZE;
    unsigned frag  = f2_cgstart(f, ino / f->ipg) + f->iblkno
                     + (((ino % f->ipg) / inopb) << f->fragshift);

    *rec = F2_FBLK(f, frag);
    *off = (F2_FOFF(f, frag) << f->fshift) + (ino % inopb) * DI_INODE_SIZE;
}

/* Size in bytes of block lbn of a file of the given size: a short last
** direct block is a run of fragments, every other block is whole. */
static inline unsigned
f2_blksize(const UFSD_F2 *f, unsigned bsz, unsigned size, unsigned lbn)
{
    if (lbn >= UFSD_F2_NDADDR || size >= (lbn + 1U) * bsz) return bsz;
    return F2_FSROUND(f, size & (bsz - 1U));
}

/* ---- the allocator, ufsd#u1a.c ------------------------------------------ */
/* All of them return UFSD_RC_OK, UFSD_RC_NOSPACE (no room), UFSD_RC_NOINODES,
** UFSD_RC_IO (a group or a record could not be read or written) or
** UFSD_RC_CORRUPT (what the group says does not add up). */
int  ufsd_f2a_alloc(UFSD_DISK *d, unsigned pref, unsigned size,
                    unsigned *bno)                                   asm("UFSD@U1A");
int  ufsd_f2a_realloc(UFSD_DISK *d, unsigned bprev, unsigned pref,
                      unsigned osize, unsigned nsize, unsigned *bno,
                      int *moved)                                    asm("UFSD@U1E");
int  ufsd_f2a_free(UFSD_DISK *d, unsigned bno, unsigned size)        asm("UFSD@U1F");
int  ufsd_f2a_ialloc(UFSD_DISK *d, unsigned parent, int isdir,
                     unsigned *ino)                                  asm("UFSD@U1J");
int  ufsd_f2a_ifree(UFSD_DISK *d, unsigned ino, int isdir)           asm("UFSD@U1Q");
unsigned ufsd_f2a_pref(UFSD_DISK *d, unsigned ino, unsigned lbn,
                       unsigned indx, unsigned prev)                                asm("UFSD@U1P");

/* ---- the pointers a write follows, ufsd#u1.c ----------------------------- */
/* Non-zero: size bytes (whole fragments) at fragment address frag lie in the
** data area (ufsd#555). */
int  ufsd_f2_ptr_ok(const UFSD_F2 *f, unsigned frag, unsigned size)  asm("UFSD@U19");
/* ufsd_f2_bmap_get for a write: UFSD_RC_CORRUPT for a pointer on the way, or
** at its end, that names no data. */
int  ufsd_f2_bmap_write(UFSD_BMWALK *w, unsigned lbn, unsigned *phys) asm("UFSD@U1X");

/* ---- block map and inode, ufsd#u1w.c ------------------------------------ */
/* Give logical block lbn of the inode room for size bytes (a whole block, or
** for a direct block at the end of the file a run of fragments); *phys is the
** fragment address.  Everything the call added to the file reads as zeros,
** except a whole block it allocated new (*fresh = 1), which the caller writes
** all of.  See ufsd#u1w.c for the contract. */
int  ufsd_f2_balloc(UFSD_DISK *d, unsigned ino, UFSD_DINODE *dino,
                    unsigned lbn, unsigned size, unsigned *phys,
                    int *fresh)                                      asm("UFSD@U1O");
/* Write len bytes at byte off of the run that starts at fragment address
** frag (off + len inside the run). */
int  ufsd_f2_run_write(UFSD_DISK *d, unsigned frag, unsigned off,
                       const void *data, unsigned len)               asm("UFSD@U1H");
int  ufsd_f2_data_write(UFSD_DISK *d, unsigned frag, void *blk)      asm("UFSD@U1D");

#endif /* UFSDF2_H */
