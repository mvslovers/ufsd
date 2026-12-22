/* FFS.H - UFS1 allocation spike: structures and interface
**
** SPIKE CODE for ufsd#209 question 3 (code size and storage of the UFS1
** allocation part). Not production code; nothing here is linked into UFSD.
**
** Origin of the ideas: the 4.4BSD Fast File System (McKusick, Joy, Leffler,
** Fabry, "A Fast File System for UNIX", 1984; the 4.4BSD/FreeBSD/NetBSD
** sys/ufs/ffs sources, BSD licence: fs.h, ffs_alloc.c, ffs_balloc.c,
** ffs_inode.c, newfs/mkfs.c). The structure layouts below follow the
** published 4.4BSD fs.h (UFS1, 128-byte dinode, no rotational-delay tables
** used). Everything else is a small re-write for measurement: no code is
** copied; every function names the BSD routine it mirrors.
**
** Portable C99. On-disk fields are kept in the host's native byte order in
** this spike; the allocator logic does not depend on it (byte order is
** question 2 of the spike). Only 32-bit int, no long, no 64-bit arithmetic,
** no libc beyond malloc/calloc/free/memset/memcpy.
*/
#ifndef FFS_H
#define FFS_H

typedef unsigned int   u32;
typedef int            i32;
typedef unsigned short u16;
typedef short          i16;
typedef unsigned char  u8;
typedef signed char    i8;

#define NBBY        8
#define DEV_BSIZE   512U
#define BBSIZE      8192U           /* boot area */
#define SBSIZE      8192U           /* superblock area */
#define SBOFF       8192U           /* byte offset of the superblock */
#define FS_MAGIC    0x011954U
#define MAXFRAG     8
#define MAXCSBUFS   32
#define MAXMNTLEN   512
#define NDADDR      12
#define NIADDR      3
#define ROOTINO     2U
#define MAXBSIZE    8192U
#define MINBSIZE    4096U           /* 4.4BSD minimum; the spike allows 512 up */

#define FS_UNCLEAN  0
#define FS_CLEAN    1

#define IFMT        0170000
#define IFDIR       0040000
#define IFREG       0100000
#define IFLNK       0120000

/* cylinder group summary: kept in core for every group, written at sync */
struct csum {
    i32 cs_ndir;                /* number of directories */
    i32 cs_nbfree;              /* number of free blocks */
    i32 cs_nifree;              /* number of free inodes */
    i32 cs_nffree;              /* number of free frags */
};

/* superblock (4.4BSD struct fs, UFS1) */
struct fs {
    i32 fs_firstfield;
    i32 fs_unused_1;
    i32 fs_sblkno;              /* frag address of the cg's superblock copy */
    i32 fs_cblkno;              /* frag offset of the cg block */
    i32 fs_iblkno;              /* frag offset of the inode blocks */
    i32 fs_dblkno;              /* frag offset of first data after the cg */
    i32 fs_cgoffset;
    i32 fs_cgmask;
    i32 fs_time;
    i32 fs_size;                /* number of frags in the fs */
    i32 fs_dsize;               /* number of data frags in the fs */
    i32 fs_ncg;
    i32 fs_bsize;
    i32 fs_fsize;
    i32 fs_frag;
    i32 fs_minfree;             /* percentage of free blocks kept back */
    i32 fs_rotdelay;
    i32 fs_rps;
    i32 fs_bmask;
    i32 fs_fmask;
    i32 fs_bshift;
    i32 fs_fshift;
    i32 fs_maxcontig;
    i32 fs_maxbpg;              /* max blocks of one file per cg */
    i32 fs_fragshift;
    i32 fs_fsbtodb;
    i32 fs_sbsize;
    i32 fs_csmask;
    i32 fs_csshift;
    i32 fs_nindir;
    i32 fs_inopb;
    i32 fs_nspf;
    i32 fs_optim;
    i32 fs_npsect;
    i32 fs_interleave;
    i32 fs_trackskew;
    i32 fs_headswitch;
    i32 fs_trkseek;
    i32 fs_csaddr;              /* frag address of the cg summary area */
    i32 fs_cssize;
    i32 fs_cgsize;              /* bytes of one cg block (<= fs_bsize) */
    i32 fs_ntrak;
    i32 fs_nsect;
    i32 fs_spc;
    i32 fs_ncyl;
    i32 fs_cpg;
    i32 fs_ipg;
    i32 fs_fpg;
    struct csum fs_cstotal;
    i8  fs_fmod;
    i8  fs_clean;
    i8  fs_ronly;
    i8  fs_flags;
    u8  fs_fsmnt[MAXMNTLEN];
    i32 fs_cgrotor;
    u32 fs_csp[MAXCSBUFS];      /* in 4.4BSD: pointers; unused here */
    i32 fs_cpc;
    i16 fs_opostbl[16][8];
    i32 fs_sparecon[50];
    i32 fs_contigsumsize;       /* 0: no cluster maps */
    i32 fs_maxsymlinklen;
    i32 fs_inodefmt;
    u32 fs_maxfilesize_hi;      /* u_int64 in 4.4BSD */
    u32 fs_maxfilesize_lo;
    u32 fs_qbmask_hi;
    u32 fs_qbmask_lo;
    u32 fs_qfmask_hi;
    u32 fs_qfmask_lo;
    i32 fs_state;
    i32 fs_postblformat;
    i32 fs_nrpos;               /* 1: no rotational positions */
    i32 fs_postbloff;
    i32 fs_rotbloff;
    i32 fs_magic;
    u8  fs_space[1];
};

/* cylinder group block (4.4BSD struct cg) */
struct cg {
    i32 cg_firstfield;
    i32 cg_magic;
    i32 cg_time;
    i32 cg_cgx;
    i16 cg_ncyl;
    i16 cg_niblk;
    i32 cg_ndblk;               /* frags of this cg, incl. its metadata */
    struct csum cg_cs;
    i32 cg_rotor;               /* position of last used block */
    i32 cg_frotor;              /* position of last used frag */
    i32 cg_irotor;              /* position of last used inode */
    i32 cg_frsum[MAXFRAG];      /* counts of free runs of 1..7 frags */
    i32 cg_btotoff;             /* i32 free blocks per cylinder */
    i32 cg_boff;                /* u16 free blocks per rotational pos */
    i32 cg_iusedoff;            /* u8 used inode map */
    i32 cg_freeoff;             /* u8 free frag map (1 = free) */
    i32 cg_nextfreeoff;
    i32 cg_clustersumoff;
    i32 cg_clusteroff;
    i32 cg_nclusterblks;
    i32 cg_sparecon[13];
    u8  cg_space[1];
};
#define CG_HDRSIZE  168U        /* offsetof(struct cg, cg_space) */
#define CG_MAGIC    0x090255

/* UFS1 on-disk inode, 128 bytes */
struct dinode {
    u16 di_mode;
    i16 di_nlink;
    u16 di_oldids[2];
    u32 di_size_hi;
    u32 di_size_lo;
    i32 di_atime;
    i32 di_atimensec;
    i32 di_mtime;
    i32 di_mtimensec;
    i32 di_ctime;
    i32 di_ctimensec;
    i32 di_db[NDADDR];
    i32 di_ib[NIADDR];
    u32 di_flags;
    i32 di_blocks;              /* 512-byte units */
    i32 di_gen;
    u32 di_uid;
    u32 di_gid;
    i32 di_spare[2];
};

/* ------------------------------------------------------------------ */
/* I/O supplied by the caller (in UFSD: the block layer over BDAM).    */
/* dbn is a 512-byte sector address (as fsbtodb gives it), size is in  */
/* bytes, a whole number of fragments (the superblock read is 8192).   */
struct ffs_io {
    int (*read)(void *arg, u32 dbn, void *buf, u32 size);
    int (*write)(void *arg, u32 dbn, const void *buf, u32 size);
    void *arg;
};

struct ffs_slot {
    i32 cgx;                    /* -1: empty */
    i32 dirty;
    u32 stamp;
};

/* One mounted filesystem. This is the unit the spike measures. */
struct ffs {
    struct fs        fs;        /* in-core superblock */
    struct csum     *cs;        /* fs_ncg summaries, always resident */
    struct ffs_io    io;
    struct ffs_slot *slot;      /* nslots */
    u8              *cgbuf;     /* nslots * fs_cgsize */
    u8              *ibuf;      /* one indirect block */
    i32              nslots;
    u32              clock;
};

/* ---- geometry macros (4.4BSD fs.h) -------------------------------- */
#define cgbase(fs, c)    ((u32)(fs)->fs_fpg * (u32)(c))
#define cgstart(fs, c) \
    (cgbase(fs, c) + (u32)(fs)->fs_cgoffset * ((u32)(c) & ~(u32)(fs)->fs_cgmask))
#define cgsblock(fs, c)  (cgstart(fs, c) + (u32)(fs)->fs_sblkno)
#define cgtod(fs, c)     (cgstart(fs, c) + (u32)(fs)->fs_cblkno)
#define cgimin(fs, c)    (cgstart(fs, c) + (u32)(fs)->fs_iblkno)
#define cgdmin(fs, c)    (cgstart(fs, c) + (u32)(fs)->fs_dblkno)
#define ino_to_cg(fs, x) ((u32)(x) / (u32)(fs)->fs_ipg)
#define ino_to_fsba(fs, x) \
    (cgimin(fs, ino_to_cg(fs, x)) + \
     (((u32)(x) % (u32)(fs)->fs_ipg) / (u32)(fs)->fs_inopb) * (u32)(fs)->fs_frag)
#define dtog(fs, d)      ((u32)(d) / (u32)(fs)->fs_fpg)
#define dtogd(fs, d)     ((u32)(d) % (u32)(fs)->fs_fpg)
#define blkoff(fs, loc)  ((u32)(loc) & ~(u32)(fs)->fs_bmask)
#define fragoff(fs, loc) ((u32)(loc) & ~(u32)(fs)->fs_fmask)
#define blkstofrags(fs, b) ((u32)(b) << (fs)->fs_fragshift)
#define fragstoblks(fs, f) ((u32)(f) >> (fs)->fs_fragshift)
#define fragnum(fs, f)   ((u32)(f) & (u32)((fs)->fs_frag - 1))
#define blknum(fs, f)    ((u32)(f) & ~(u32)((fs)->fs_frag - 1))
#define numfrags(fs, loc) ((u32)(loc) >> (fs)->fs_fshift)
#define fragroundup(fs, size) \
    (((u32)(size) + (u32)(fs)->fs_fsize - 1) & ~((u32)(fs)->fs_fsize - 1))
#define blkroundup(fs, size) \
    (((u32)(size) + (u32)(fs)->fs_bsize - 1) & ~((u32)(fs)->fs_bsize - 1))
#define fsbtodb(fs, b)   ((u32)(b) << (fs)->fs_fsbtodb)
#define howmany(x, y)    (((x) + ((y) - 1)) / (y))
#define roundup(x, y)    ((((x) + ((y) - 1)) / (y)) * (y))
#define cbtocylno(fs, bno) (fsbtodb(fs, bno) / (u32)(fs)->fs_spc)
#define cbtorpos(fs, bno)  0       /* fs_nrpos == 1 */
#define fs_cs(f, c)      ((f)->cs[c])
#define freespace(f, pct) \
    ((i32)blkstofrags(&(f)->fs, (f)->fs.fs_cstotal.cs_nbfree) + \
     (f)->fs.fs_cstotal.cs_nffree - \
     (i32)(((u32)(f)->fs.fs_dsize * (u32)(pct)) / 100U))

/* cg map access */
#define cg_blktot(cgp)   ((i32 *)((u8 *)(cgp) + (cgp)->cg_btotoff))
#define cg_blks(cgp, c)  ((i16 *)((u8 *)(cgp) + (cgp)->cg_boff) + (c))
#define cg_inosused(cgp) ((u8 *)(cgp) + (cgp)->cg_iusedoff)
#define cg_blksfree(cgp) ((u8 *)(cgp) + (cgp)->cg_freeoff)
#define isset(a, i)      ((a)[(i) >> 3] & (1 << ((i) & 7)))
#define isclr(a, i)      (((a)[(i) >> 3] & (1 << ((i) & 7))) == 0)
#define setbit(a, i)     ((a)[(i) >> 3] |= (u8)(1 << ((i) & 7)))
#define clrbit(a, i)     ((a)[(i) >> 3] &= (u8)~(1 << ((i) & 7)))

/* error codes returned by the spike (not errno) */
#define FFS_OK      0
#define FFS_ENOSPC  28
#define FFS_EIO     5
#define FFS_EINVAL  22
#define FFS_ENOMEM  12
#define FFS_ECORRUPT 117

/* ---- ffsalloc.c ---------------------------------------------------- */
int  ffs_alloc(struct ffs *f, u32 bpref, u32 size, u32 *bno);
int  ffs_realloccg(struct ffs *f, u32 bprev, u32 bpref, u32 osize, u32 nsize,
                   u32 *bno, int *moved);
void ffs_blkfree(struct ffs *f, u32 bno, u32 size, int *err);
int  ffs_valloc(struct ffs *f, u32 parent_ino, int isdir, u32 *ino);
int  ffs_vfree(struct ffs *f, u32 ino, int isdir);
u32  ffs_blkpref(struct ffs *f, u32 ino, u32 lbn, u32 indx, const i32 *bap);
u32  ffs_dirpref(struct ffs *f);
void ffs_fragacct(struct ffs *f, int fragmap, i32 *fraglist, int cnt);

/* ---- ffscg.c: cylinder group cache, mount, sync -------------------- */
int  ffs_mount(struct ffs *f, const struct ffs_io *io, int nslots);
int  ffs_sync(struct ffs *f);
void ffs_unmount(struct ffs *f);
u32  ffs_memsize(const struct ffs *f);   /* bytes the mount holds */
struct cg *ffs_cgget(struct ffs *f, u32 cgx, int modify, int *err);
void ffs_cgmod(struct ffs *f, struct cg *cgp);

/* ---- ffsbal.c: logical block mapping, truncate to zero ------------- */
int  ffs_balloc(struct ffs *f, u32 ino, struct dinode *ip, u32 lbn, u32 size,
                u32 *bnp);
int  ffs_free_all(struct ffs *f, u32 ino, struct dinode *ip);

/* ---- ffsmkfs.c: geometry and initial cylinder groups --------------- */
struct ffs_mkparm {
    u32 nfrags;                 /* device size in fragments */
    u32 bsize, fsize;
    u32 nbpi;                   /* bytes of data space per inode */
    u32 fpg_target;             /* wanted fragments per group, 0: auto */
    u32 ntrak, nsect;           /* pseudo geometry, 512-byte sectors */
    u32 minfree;                /* percent */
    u32 maxbpg;                 /* 0: bsize*8 default of newfs */
};
int  ffs_mkfs(const struct ffs_mkparm *p, const struct ffs_io *io,
              struct fs *out);
#endif
