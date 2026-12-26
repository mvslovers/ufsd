/* UFSFSCKF.C - UFSFSCK: consistency check and repair of a format 2 disk
**
** Plan 2.0, step B (#238).  Portable C, no MVS headers: a host test checks
** damaged images with this file and gives the same images to fsck_ffs
** (test/host/tstufsck.c, test/host/f2check.sh).
**
** What a check of a UFS1 disk has to establish is the 4.4BSD fsck's (fsck_ffs:
** pass1 to pass5), and the findings here are the classes it reports.  What
** differs is how much storage it takes: fsck_ffs keeps a map of the whole
** disk (one bit a fragment) and a count of every inode.  Here no group's data
** and no map of the disk is held.  What is needed from the whole disk is held
** a window at a time (the used map of some groups, the reference counts of
** some inodes), and a disk larger than the window is read in more passes.
**
**   pass "links"   per window of inodes: read every directory, count the
**                  references of the inodes of the window, compare with the
**                  link counts, deal with the inodes no directory names.
**   pass "inodes"  per group: each inode (type, block pointers, di_blocks,
**                  size) and the inode map of the group against them.
**   pass "blocks"  per window of groups: the fragments of every inode in a
**                  used map; then each group's fragment map and counts
**                  against the used map.
**   pass "summary" the summary area and the totals of the superblock.
**
** What is repaired is what the inodes decide: bitmaps and counts of the
** groups, the summary and the totals, the link counts, di_blocks, and the
** lost files (put into /lost+found, or freed when they have no link or no
** data).  What the inodes do not decide is only reported and leaves the
** disk "not clean": a fragment two files claim, a block pointer that points
** nowhere, a file type that does not exist, a directory entry that names a
** free inode.  Beyond reconnecting lost files, directories are not touched.
**
** Recursion: walk_ind() calls itself once for each level of indirect blocks
** of an inode, three deep at most.
*/

#include "ufsfsck.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ============================================================
** Big-endian access.  As ufsdf2.h: one load on MVS, where every field
** sits on its boundary (an inode at a multiple of 128, a directory entry
** at a multiple of 4, the group block's tables on 2 and 4), the bytes
** assembled everywhere else.
** ============================================================ */
#ifdef __MVS__
typedef unsigned __attribute__((may_alias))        ck_w32;
typedef unsigned short __attribute__((may_alias))  ck_w16;
static unsigned g32(const unsigned char *p) { return *(const ck_w32 *)p; }
static unsigned g16(const unsigned char *p) { return *(const ck_w16 *)p; }
static void p32(unsigned char *p, unsigned v) { *(ck_w32 *)p = v; }
static void p16(unsigned char *p, unsigned v) { *(ck_w16 *)p = (unsigned short)v; }
#else
static unsigned
g32(const unsigned char *p)
{
    return ((unsigned)p[0] << 24) | ((unsigned)p[1] << 16)
         | ((unsigned)p[2] << 8) | (unsigned)p[3];
}
static unsigned g16(const unsigned char *p) { return ((unsigned)p[0] << 8) | (unsigned)p[1]; }
static void
p32(unsigned char *p, unsigned v)
{
    p[0] = (unsigned char)(v >> 24);
    p[1] = (unsigned char)(v >> 16);
    p[2] = (unsigned char)(v >> 8);
    p[3] = (unsigned char)v;
}
static void
p16(unsigned char *p, unsigned v)
{
    p[0] = (unsigned char)(v >> 8);
    p[1] = (unsigned char)v;
}
#endif

/* ============================================================
** The layout of the structures, as byte offsets (4.4BSD fs.h, UFS1)
** ============================================================ */
/* superblock */
#define SB_SBLKNO        8U
#define SB_CBLKNO       12U
#define SB_IBLKNO       16U
#define SB_DBLKNO       20U
#define SB_CGOFFSET     24U
#define SB_CGMASK       28U
#define SB_SIZE         36U
#define SB_NCG          44U
#define SB_BSIZE        48U
#define SB_FSIZE        52U
#define SB_FRAG         56U
#define SB_FRAGSHIFT    96U
#define SB_NINDIR      116U
#define SB_INOPB       120U
#define SB_NSPF        124U
#define SB_CSADDR      152U
#define SB_CSSIZE      156U
#define SB_CGSIZE      160U
#define SB_SPC         172U
#define SB_NCYL        176U
#define SB_CPG         180U
#define SB_IPG         184U
#define SB_FPG         188U
#define SB_CSTOTAL     192U
#define SB_FMOD        208U
#define SB_CLEAN       209U
#define SB_OLDFLAGS    211U
#define SB_CSTOTAL64  1008U
#define SB_SIZE64     1080U
#define SB_CSADDR64   1100U
#define SB_CONTIGSUM  1316U
#define SB_MAXSYMLEN  1320U
#define SB_INODEFMT   1324U
#define SB_NRPOS      1360U
#define SB_MAGIC      1372U
#define SB_BYTES      1380U             /* up to and with fs_magic */
#define F2_MAGIC      0x00011954U
#define F2_SB_AT      8192U
#define F2_FLAGS_UPDATED 0x80U

/* group block */
#define CG_MAGIC_AT      4U
#define CG_CGX          12U
#define CG_NCYL         16U
#define CG_NIBLK        18U
#define CG_NDBLK        20U
#define CG_NDIR         24U
#define CG_NBFREE       28U
#define CG_NIFREE       32U
#define CG_NFFREE       36U
#define CG_FRSUM        52U
#define CG_BTOTOFF      84U
#define CG_BOFF         88U
#define CG_IUSEDOFF     92U
#define CG_FREEOFF      96U
#define CG_NEXTFREEOFF 100U
#define CG_HDRSIZE     168U
#define CG_MAGIC        0x090255U

/* inode */
#define DI_MODE           0U
#define DI_NLINK          2U
#define DI_SIZE_HI        8U
#define DI_SIZE_LO       12U
#define DI_DB            40U
#define DI_IB            88U
#define DI_BLOCKS       104U
#define DI_GEN          108U
#define DI_SIZE         128U
#define NDADDR           12U
/* bytes of the pointer words, the most a link kept in the inode can use */
#define F2_FASTLINK      60U

#define IFMT        0170000U
#define IFIFO       0010000U
#define IFCHR       0020000U
#define IFDIR       0040000U
#define IFBLK       0060000U
#define IFREG       0100000U
#define IFLNK       0120000U
#define IFSOCK      0140000U

#define DIRBLKSIZ       512U
#define DE_FIXED          8U
#define DIRSIZ(n)       ((DE_FIXED + (n) + 1U + 3U) & ~3U)
#define DT_FIFO           1U
#define DT_CHR            2U
#define DT_DIR            4U
#define DT_BLK            6U
#define DT_REG            8U
#define DT_LNK           10U
#define DT_SOCK          12U

#define ROOT_INO          2U
#define NOREC    0xFFFFFFFFU
#define MAXREC       16777216U    /* BDAM: a block number of 3 bytes */
#define CSUM_BYTES       16U
#define DEV_BSIZE       512U
#define NDUP              32U      /* duplicate fragments remembered a window */

#define howmany(x, y)  (((x) + ((y) - 1U)) / (y))

/* ============================================================
** The context of a run.  A local of ufsfsck_run; the storage it points to
** is one allocation.
** ============================================================ */
typedef struct ck CK;
struct ck {
    UFSFSCK_IO     io;
    UFSFSCK_MSGFN  msg;
    void          *marg;
    UFSFSCK_RES   *res;
    unsigned       repair;           /* the caller asked for REPAIR       */
    unsigned       canfix;           /* the layout allows it              */
    unsigned       verbose;

    unsigned       bsz;              /* bytes of a record = fs_bsize      */
    unsigned       nrec;             /* records the file system may read   */
    unsigned       nrecs;            /* records of the data set, 0 = unknown */
    unsigned       fsize, frag, fshift, fragshift, nspf, nindir;
    unsigned       ncg, ipg, fpg, sblkno, cblkno, iblkno, dblkno;
    unsigned       cgoffset, cgmask, size, csaddr, cssize, cgsize, inopb;
    unsigned       cpg, ncyl, spc, nrpos, maxsymlen, contig, wide;
    unsigned       clean;
    unsigned       total;            /* inodes of the disk                */

    unsigned char *sbb;              /* the record that holds the superblock */
    unsigned       sbrec, sboff;
    unsigned char *ib;               /* an inode block                    */
    unsigned       ib_rec;
    unsigned char *cgb;              /* a group block                     */
    unsigned char *db;               /* a directory block, or a map       */
    unsigned char *ind[3];           /* indirect blocks, one a level      */
    unsigned char *map;              /* the work area                     */
    unsigned       mapbytes;
    unsigned      *cs;               /* expected: ndir nbfree nifree nffree */

    unsigned       lf_ino;           /* /lost+found, 0 = none             */
    unsigned char  lf[DI_SIZE];      /* its inode                         */
    unsigned       dupl[NDUP];
    unsigned       ndup, dupmore;
    unsigned       io_err;
    unsigned       sbdirty;          /* the superblock record changed      */
    unsigned       keepleaks;        /* inodes with damaged pointers: free no block */
    unsigned       shifted;          /* a group's tables are moved up     */
    unsigned       csclaimed;        /* an inode claims the summary area  */
};

/* ============================================================
** Report
** ============================================================ */
static const unsigned char kind_msg[UFSFSCK_NKIND] = {
    200, 201, 202, 203, 204, 205, 210, 211, 212, 213, 214, 215, 220, 230,
    231, 232, 233, 240, 241
};

static void
say(CK *c, const char *fmt, ...)
{
    char    line[320];
    va_list ap;

    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    c->msg(c->marg, line);
}

/* A finding of the given kind; fixed says it was repaired.  The text goes
** after the message id; the line ends with the verdict. */
static void
found(CK *c, unsigned kind, int fixed, const char *fmt, ...)
{
    char    line[320];
    va_list ap;
    int     n;

    n = snprintf(line, sizeof line, "UFSFSC%uW ", (unsigned)kind_msg[kind]);
    va_start(ap, fmt);
    n += vsnprintf(line + n, sizeof line - n, fmt, ap);
    va_end(ap);
    if (n < 0 || (size_t)n >= sizeof line) n = (int)sizeof line - 1;
    snprintf(line + n, sizeof line - n, "%s",
             !c->repair ? " - NOT REPAIRED (CHECK)"
             : fixed ? " - REPAIRED" : " - NOT REPAIRED");
    c->msg(c->marg, line);
    c->res->kind[kind]++;
    c->res->found++;
    if (fixed && c->repair) c->res->repaired++;
}

/* ============================================================
** Records
** ============================================================ */
static int
rd(CK *c, unsigned rec, void *buf)
{
    c->res->reads++;
    if (rec >= c->nrec || c->io.read(c->io.arg, rec, buf) != 0) {
        c->res->bad_rec = rec;
        c->io_err = 1U;
        return 1;
    }
    return 0;
}

static int
wr(CK *c, unsigned rec, void *buf)
{
    if (!c->repair) return 0;           /* never reached: callers test it */
    c->res->writes++;
    if (rec >= c->nrec || c->io.write(c->io.arg, rec, buf) != 0) {
        c->res->bad_rec = rec;
        c->io_err = 1U;
        return 1;
    }
    return 0;
}

/* ============================================================
** Geometry
** ============================================================ */
static unsigned
cgbase(const CK *c, unsigned g)
{
    return c->fpg * g;
}

/* cgstart: where the group's own tables begin (4.4BSD: the rotational
** offset moves them up) */
static unsigned
cgstart(const CK *c, unsigned g)
{
    return c->fpg * g + c->cgoffset * (g & ~c->cgmask);
}

static unsigned
cg_rec(const CK *c, unsigned g)
{
    return (cgstart(c, g) + c->cblkno) >> c->fragshift;
}

/* fragments of group g in the group, from its base: the first that is
** metadata, and the end of it */
static void
meta_range(const CK *c, unsigned g, unsigned *lo, unsigned *hi)
{
    unsigned shift = cgstart(c, g) - cgbase(c, g);

    *hi = shift + c->dblkno;
    *lo = g == 0U ? 0U : shift + c->sblkno;
}

static unsigned
cg_ndblk(const CK *c, unsigned g)
{
    unsigned n = c->size - cgbase(c, g);

    return n > c->fpg ? c->fpg : n;
}

/* A run of n fragments at frag: inside the file system, inside one group,
** inside one block, clear of the group's tables; a whole block starts on a
** block. */
static int
ptr_ok(const CK *c, unsigned frag, unsigned n)
{
    unsigned g, lo, hi, a, b;

    if (frag == 0U || n == 0U) return 0;
    if (frag >= c->size || n > c->size - frag) return 0;
    if ((frag & (c->frag - 1U)) + n > c->frag) return 0;
    g = frag / c->fpg;
    if ((frag + n - 1U) / c->fpg != g) return 0;
    meta_range(c, g, &lo, &hi);
    a = frag - cgbase(c, g);
    b = a + n;
    if (a < hi && b > lo) return 0;
    return 1;
}

/* Cylinder of a block of a group, by its fragment from the group's base.  The
** tables of the free blocks of each cylinder (cg_btot, cg_b) are kept only
** while the superblock lacks FS_FLAGS_UPDATED: with it (makefs writes it) the
** tables are not used and neither fsck_ffs nor this checks them. */
static unsigned
cyl_of(const CK *c, unsigned fib)
{
    return c->spc ? fib * c->nspf / c->spc : 0U;
}

/* ============================================================
** Inodes
**
** ino_get leaves the record of the inode in c->ib; the pointer stays good
** until the next ino_get.  ino_put writes the record back.
** ============================================================ */
static unsigned
ino_rec(const CK *c, unsigned ino)
{
    unsigned g = ino / c->ipg;
    unsigned frag = cgstart(c, g) + c->iblkno
                    + (((ino % c->ipg) / c->inopb) << c->fragshift);

    return frag >> c->fragshift;
}

static unsigned char *
ino_get(CK *c, unsigned ino)
{
    unsigned rec = ino_rec(c, ino);

    if (rec != c->ib_rec) {
        c->ib_rec = NOREC;
        if (rd(c, rec, c->ib)) return NULL;
        c->ib_rec = rec;
    }
    return c->ib + (ino % c->inopb) * DI_SIZE;
}

static int
ino_put(CK *c, unsigned ino)
{
    if (!c->repair) return 0;
    return wr(c, ino_rec(c, ino), c->ib);
}

/* The size of an inode as 32 bits: a size of 4 GB or more reads as the
** largest, which is all the checks below ask of it. */
static unsigned
ino_size(const unsigned char *di)
{
    return g32(di + DI_SIZE_HI) ? 0xFFFFFFFFU : g32(di + DI_SIZE_LO);
}

/* Bytes of a direct block lbn of a file of the given size, in fragments: a
** short last block is a run of fragments. */
static unsigned
direct_nfrag(const CK *c, unsigned size, unsigned lbn)
{
    unsigned rem;

    if (size / c->bsz > lbn) return c->frag;
    if (size <= lbn * c->bsz) return c->frag;       /* beyond the end */
    rem = size - lbn * c->bsz;
    return howmany(rem, c->fsize);
}

/* The inode keeps its link in the inode, not in blocks. */
static int
is_fastlink(const CK *c, const unsigned char *di)
{
    unsigned size = ino_size(di);

    if ((g16(di + DI_MODE) & IFMT) != IFLNK) return 0;
    if (c->maxsymlen > 0U) return size < c->maxsymlen;
    return g32(di + DI_BLOCKS) == 0U;
}

/* Does the inode own blocks the pointers of which are to be followed?  A
** file, a directory, a long symbolic link, and an inode of a type nobody
** knows: its blocks stay claimed, so that a damaged mode never frees data. */
static int
has_blocks(const CK *c, const unsigned char *di)
{
    unsigned t = g16(di + DI_MODE) & IFMT;

    if (t == IFIFO || t == IFCHR || t == IFBLK || t == IFSOCK) return 0;
    if (t == IFLNK) return !is_fastlink(c, di);
    return 1;
}

/* ============================================================
** The block pointers of an inode, in file order.  fn is called for every
** pointer that is not zero: level 0 a data run (nfrag fragments), levels 1
** to 3 an indirect block (a whole block) before its pointers.  ok says the
** run is valid (ptr_ok), and an invalid run is not followed.  fn returns
** non-zero to stop; so does a failed read.
** ============================================================ */
typedef int (*WALKFN)(CK *c, void *arg, unsigned lbn, unsigned frag,
                      unsigned nfrag, int level, int ok);

static int
walk_ind(CK *c, int level, unsigned p, unsigned lbn, WALKFN fn, void *arg)
{
    unsigned char *buf = c->ind[level - 1];
    unsigned       i, e, span, rc;
    int            ok;

    ok = ptr_ok(c, p, c->frag) && (p & (c->frag - 1U)) == 0U;
    rc = (unsigned)fn(c, arg, lbn, p, c->frag, level, ok);
    if (rc || !ok) return (int)rc;
    if (rd(c, p >> c->fragshift, buf)) return 1;
    span = 1U;
    for (i = 1; i < (unsigned)level; i++) span *= c->nindir;
    for (i = 0; i < c->nindir; i++) {
        e = g32(buf + 4U * i);
        if (e == 0U) continue;
        if (level == 1) {
            ok = ptr_ok(c, e, c->frag) && (e & (c->frag - 1U)) == 0U;
            rc = (unsigned)fn(c, arg, lbn + i, e, c->frag, 0, ok);
        } else {
            rc = (unsigned)walk_ind(c, level - 1, e, lbn + i * span, fn, arg);
        }
        if (rc) return (int)rc;
    }
    return 0;
}

static int
walk(CK *c, const unsigned char *di, WALKFN fn, void *arg)
{
    unsigned size = ino_size(di);
    unsigned i, p, n, lbn, span, rc;
    int      ok;

    for (i = 0; i < NDADDR; i++) {
        p = g32(di + DI_DB + 4U * i);
        if (p == 0U) continue;
        n = direct_nfrag(c, size, i);
        ok = ptr_ok(c, p, n);
        rc = (unsigned)fn(c, arg, i, p, n, 0, ok);
        if (rc) return (int)rc;
    }
    lbn = NDADDR;
    span = c->nindir;
    for (i = 0; i < 3U; i++) {
        p = g32(di + DI_IB + 4U * i);
        if (p != 0U) {
            rc = (unsigned)walk_ind(c, (int)i + 1, p, lbn, fn, arg);
            if (rc) return (int)rc;
        }
        lbn += span;
        span *= c->nindir;
    }
    return 0;
}

/* ============================================================
** The group block
** ============================================================ */

/* A table of need bytes at offset off lies behind the header and inside the
** group block.  off comes from the disk: no sum, it would wrap. */
static int
tab_fits(const CK *c, unsigned off, unsigned need)
{
    return off >= CG_HDRSIZE && off <= c->cgsize && need <= c->cgsize - off;
}

/* Two tables of a group block share no byte.  An empty one shares none.
** Differences, not sums: the offsets come from the disk. */
static int
tabs_apart(unsigned a, unsigned alen, unsigned b, unsigned blen)
{
    if (alen == 0U || blen == 0U) return 1;
    return a < b ? b - a >= alen : a - b >= blen;
}

/* The header is sound: magic, number, the sizes, the tables inside the block
** and apart from each other.
** nrpos comes from the superblock unbounded and is limited before the product;
** cpg, ipg and fpg are bounded by the time a group is read. */
static const char *
cg_bad(const CK *c, unsigned g, const unsigned char *cg)
{
    unsigned bt = g32(cg + CG_BTOTOFF), bo = g32(cg + CG_BOFF);
    unsigned iu = g32(cg + CG_IUSEDOFF), fr = g32(cg + CG_FREEOFF);
    unsigned off[4], len[4], i, j;

    if (g32(cg + CG_MAGIC_AT) != CG_MAGIC) return "BAD MAGIC";
    if (g32(cg + CG_CGX) != g) return "WRONG GROUP NUMBER";
    if (g16(cg + CG_NIBLK) != c->ipg) return "WRONG NUMBER OF INODES";
    if (g32(cg + CG_NDBLK) != cg_ndblk(c, g)) return "WRONG NUMBER OF FRAGMENTS";
    if (!tab_fits(c, iu, howmany(c->ipg, 8U))
        || !tab_fits(c, fr, howmany(c->fpg, 8U))
        || !tab_fits(c, bt, 4U * c->cpg)
        || c->nrpos > c->cgsize / (2U * c->cpg)
        || !tab_fits(c, bo, 2U * c->cpg * c->nrpos))
        return "TABLES OUTSIDE THE GROUP BLOCK";
    off[0] = iu;  len[0] = howmany(c->ipg, 8U);
    off[1] = fr;  len[1] = howmany(c->fpg, 8U);
    off[2] = bt;  len[2] = 4U * c->cpg;
    off[3] = bo;  len[3] = 2U * c->cpg * c->nrpos;
    for (i = 0U; i < 3U; i++)
        for (j = i + 1U; j < 4U; j++)
            if (!tabs_apart(off[i], len[i], off[j], len[j]))
                return "TABLES OVERLAP";
    return NULL;
}

/* Rebuild the header of a group block from the superblock, as UFSFMT lays it
** out; every map and count is recomputed by the passes. */
static void
cg_header(const CK *c, unsigned g, unsigned char *cg)
{
    memset(cg, 0, c->cgsize);
    p32(cg + CG_MAGIC_AT, CG_MAGIC);
    p32(cg + CG_CGX, g);
    /* the cylinders of the group: what the superblock counts since 4.4BSD
    ** (FS_FLAGS_UPDATED), or, without the flag, what UFSFMT writes: the whole
    ** group, and in the last one the remainder, 0 when it divides evenly */
    if (c->wide)
        p16(cg + CG_NCYL, c->ncyl - g * c->cpg < c->cpg ? c->ncyl - g * c->cpg
                                                         : c->cpg);
    else
        p16(cg + CG_NCYL, g == c->ncg - 1U ? c->ncyl % c->cpg : c->cpg);
    p16(cg + CG_NIBLK, c->ipg);
    p32(cg + CG_NDBLK, cg_ndblk(c, g));
    p32(cg + CG_BTOTOFF, CG_HDRSIZE);
    p32(cg + CG_BOFF, CG_HDRSIZE + c->cpg * 4U);
    p32(cg + CG_IUSEDOFF, CG_HDRSIZE + c->cpg * 6U);
    p32(cg + CG_FREEOFF, CG_HDRSIZE + c->cpg * 6U + howmany(c->ipg, 8U));
    p32(cg + CG_NEXTFREEOFF, CG_HDRSIZE + c->cpg * 6U + howmany(c->ipg, 8U)
                             + howmany(c->fpg, 8U));
}

/* Read group g into c->cgb.  0: usable; 1: was not, and is rebuilt in the
** buffer (the caller writes it); 2: not usable.  loud: report it. */
static int
cg_load(CK *c, unsigned g, int loud, int *dirty)
{
    const char *why;

    *dirty = 0;
    if (rd(c, cg_rec(c, g), c->cgb)) return 2;
    why = cg_bad(c, g, c->cgb);
    if (why == NULL) return 0;
    if (c->repair && c->canfix) {
        if (loud)
            found(c, UFSFSCK_K_HDR, 1, "GROUP %u: GROUP BLOCK %s, REBUILT", g,
                  why);
        cg_header(c, g, c->cgb);
        *dirty = 1;
        return 1;
    }
    if (loud) found(c, UFSFSCK_K_HDR, 0, "GROUP %u: GROUP BLOCK %s", g, why);
    return 2;
}

/* ============================================================
** Directories
** ============================================================ */

/* The entries of one run of a directory: fn(entry offset in the chunk, ...)
** is not a callback: the passes below parse the chunks themselves. */

/* the length of a directory run to read: the bytes of the file that lie in
** it, in whole chunks */
static unsigned
dir_avail(const CK *c, const unsigned char *di, unsigned lbn, unsigned nfrag)
{
    unsigned size = ino_size(di);
    unsigned len = nfrag << c->fshift;
    unsigned from = lbn * c->bsz;

    if (size <= from) return 0U;
    if (size - from < len) len = size - from;
    return len & ~(DIRBLKSIZ - 1U);
}

/* Read the run of a directory into c->db; the bytes are at the offset of the
** run in its record. */
static int
run_read(CK *c, unsigned frag)
{
    return rd(c, frag >> c->fragshift, c->db);
}

static unsigned
run_off(const CK *c, unsigned frag)
{
    return (frag & (c->frag - 1U)) << c->fshift;
}

/* the type a directory entry carries for a mode */
static unsigned
dt_of(unsigned mode)
{
    switch (mode & IFMT) {
    case IFIFO: return DT_FIFO;
    case IFCHR: return DT_CHR;
    case IFDIR: return DT_DIR;
    case IFBLK: return DT_BLK;
    case IFREG: return DT_REG;
    case IFLNK: return DT_LNK;
    case IFSOCK: return DT_SOCK;
    default: return 0U;
    }
}


#define BIT(m, i)      (((m)[(i) >> 3] >> ((i) & 7U)) & 1U)
#define SETBIT(m, i)   ((m)[(i) >> 3] |= (unsigned char)(1U << ((i) & 7U)))
#define CLRBIT(m, i)   ((m)[(i) >> 3] &= (unsigned char)~(1U << ((i) & 7U)))

/* A directory entry is sound: it ends inside its chunk, on a word, and holds
** its name. */
static int
entry_ok(unsigned off, unsigned ino, unsigned reclen, unsigned namlen)
{
    if (reclen < DE_FIXED || (reclen & 3U) != 0U || off + reclen > DIRBLKSIZ)
        return 0;
    return ino == 0U || DE_FIXED + namlen <= reclen;
}

/* Clear an inode, as fsck_ffs does: all of it but the generation number. */
static int
ino_clear(CK *c, unsigned ino, unsigned char *di)
{
    unsigned gen = g32(di + DI_GEN);

    memset(di, 0, DI_SIZE);
    p32(di + DI_GEN, gen);
    return ino_put(c, ino);
}

/* ============================================================
** Pass "links": the references of the inodes, window by window
** ============================================================ */
typedef struct linkctx LINKCTX;
struct linkctx {
    const unsigned char *di;    /* the directory being read (a copy)       */
    unsigned       dino;
    unsigned       i0, i1;      /* the window of inodes                    */
    unsigned       first;       /* the first window reports what is not
                                ** about the window: bad chunks, entries
                                ** outside the disk                        */
    unsigned char *cnt;         /* 16 bits for each inode of the window    */
    unsigned char *named;       /* a bit each: named other than . and ..   */
};

static int
cb_links(CK *c, void *arg, unsigned lbn, unsigned frag, unsigned nfrag,
         int level, int ok)
{
    LINKCTX             *l = (LINKCTX *)arg;
    const unsigned char *p;
    unsigned             len, base, ch, off, ino, reclen, namlen, k, n;

    if (level != 0 || !ok) return 0;
    len = dir_avail(c, l->di, lbn, nfrag);
    if (len == 0U) return 0;
    if (run_read(c, frag)) return 1;
    base = run_off(c, frag);
    for (ch = 0U; ch < len; ch += DIRBLKSIZ) {
        p = c->db + base + ch;
        for (off = 0U; off < DIRBLKSIZ; off += reclen) {
            ino    = g32(p + off);
            reclen = g16(p + off + 4U);
            namlen = p[off + 7U];
            if (!entry_ok(off, ino, reclen, namlen)) {
                if (l->first)
                    found(c, UFSFSCK_K_CHUNK, 0,
                          "INODE %u: DIRECTORY BLOCK %u, CHUNK AT BYTE %u "
                          "UNREADABLE FROM OFFSET %u", l->dino, lbn, ch, off);
                break;
            }
            if (ino == 0U) continue;
            if (ino >= c->total) {
                if (l->first)
                    found(c, UFSFSCK_K_ENTRY, 0,
                          "INODE %u: AN ENTRY NAMES INODE %u, WHICH IS NOT ON "
                          "THE DISK", l->dino, ino);
                continue;
            }
            if (ino < l->i0 || ino >= l->i1) continue;
            k = ino - l->i0;
            n = g16(l->cnt + 2U * k);
            if (n < 65535U) p16(l->cnt + 2U * k, n + 1U);
            if (!((namlen == 1U && p[off + 8U] == (unsigned char)'.')
                  || (namlen == 2U && p[off + 8U] == (unsigned char)'.'
                      && p[off + 9U] == (unsigned char)'.')))
                SETBIT(l->named, k);
        }
    }
    return 0;
}

/* ---- /lost+found ------------------------------------------------------ */
typedef struct lfctx LFCTX;
struct lfctx {
    const unsigned char *di;
    unsigned ino;
};

static int
cb_findlf(CK *c, void *arg, unsigned lbn, unsigned frag, unsigned nfrag,
          int level, int ok)
{
    LFCTX               *l = (LFCTX *)arg;
    const unsigned char *p;
    unsigned             len, base, ch, off, ino, reclen, namlen;

    if (level != 0 || !ok) return 0;
    len = dir_avail(c, l->di, lbn, nfrag);
    if (len == 0U) return 0;
    if (run_read(c, frag)) return 1;
    base = run_off(c, frag);
    for (ch = 0U; ch < len; ch += DIRBLKSIZ) {
        p = c->db + base + ch;
        for (off = 0U; off < DIRBLKSIZ; off += reclen) {
            ino    = g32(p + off);
            reclen = g16(p + off + 4U);
            namlen = p[off + 7U];
            if (!entry_ok(off, ino, reclen, namlen)) break;
            if (ino != 0U && namlen == 10U
                && memcmp(p + off + 8U, "lost+found", 10U) == 0) {
                l->ino = ino;
                return 1;
            }
        }
    }
    return 0;
}

/* Find /lost+found: an entry of the root that names a directory. */
static int
lf_find(CK *c)
{
    unsigned char *di;
    unsigned char  root[DI_SIZE];
    LFCTX          l;

    c->lf_ino = 0U;
    di = ino_get(c, ROOT_INO);
    if (!di) return 1;
    if ((g16(di + DI_MODE) & IFMT) != IFDIR) return 0;
    memcpy(root, di, DI_SIZE);
    l.di  = root;
    l.ino = 0U;
    (void)walk(c, root, cb_findlf, &l);
    if (c->io_err) return 1;
    if (l.ino == 0U || l.ino < ROOT_INO || l.ino >= c->total) return 0;
    di = ino_get(c, l.ino);
    if (!di) return 1;
    if ((g16(di + DI_MODE) & IFMT) != IFDIR || g16(di + DI_NLINK) == 0U)
        return 0;
    memcpy(c->lf, di, DI_SIZE);
    c->lf_ino = l.ino;
    return 0;
}

typedef struct addctx ADDCTX;
struct addctx {
    char     name[16];
    unsigned namlen, need, type, ino;
    int      done;
};

/* Put an entry into the room /lost+found has: an empty slot, or the slack
** behind an entry. */
static int
cb_addent(CK *c, void *arg, unsigned lbn, unsigned frag, unsigned nfrag,
          int level, int ok)
{
    ADDCTX        *a = (ADDCTX *)arg;
    unsigned char *p, *e;
    unsigned       len, base, ch, off, ino, reclen, namlen, used, at;

    if (level != 0 || !ok) return 0;
    len = dir_avail(c, c->lf, lbn, nfrag);
    if (len == 0U) return 0;
    if (run_read(c, frag)) return 1;
    base = run_off(c, frag);
    for (ch = 0U; ch < len; ch += DIRBLKSIZ) {
        p = c->db + base + ch;
        for (off = 0U; off < DIRBLKSIZ; off += reclen) {
            ino    = g32(p + off);
            reclen = g16(p + off + 4U);
            namlen = p[off + 7U];
            if (!entry_ok(off, ino, reclen, namlen)) break;
            if (ino == 0U) {
                if (reclen < a->need) continue;
                at = off;
            } else {
                used = DIRSIZ(namlen);
                if (reclen < used + a->need) continue;
                at = off + used;
                p16(p + off + 4U, used);
                p16(p + at + 4U, reclen - used);
            }
            e = p + at;
            p32(e, a->ino);
            e[6] = (unsigned char)a->type;
            e[7] = (unsigned char)a->namlen;
            memcpy(e + 8U, a->name, a->namlen + 1U);
            if (wr(c, frag >> c->fragshift, c->db)) return 1;
            a->done = 1;
            return 1;
        }
    }
    return 0;
}

/* Name the lost inode in /lost+found.  0 done, 1 no room (or no lost+found),
** -1 I/O error. */
static int
reconnect(CK *c, unsigned ino, unsigned mode)
{
    ADDCTX a;

    if (c->lf_ino == 0U) return 1;
    memset(&a, 0, sizeof a);
    snprintf(a.name, sizeof a.name, "#%u", ino);
    a.namlen = (unsigned)strlen(a.name);
    a.need   = DIRSIZ(a.namlen);
    a.type   = dt_of(mode);
    a.ino    = ino;
    (void)walk(c, c->lf, cb_addent, &a);
    if (c->io_err) return -1;
    return a.done ? 0 : 1;
}

static int
pass_links(CK *c)
{
    LINKCTX        l;
    unsigned char  copy[DI_SIZE];
    unsigned char *di;
    unsigned       win, i0, i1, ino, k, n, nm, type, mode, nlink, size;
    int            rc;

    win = (c->mapbytes * 8U) / 17U;
    win &= ~7U;
    if (win == 0U) return 1;
    if (win > c->total) win = c->total;

    if (lf_find(c)) return 1;
    for (i0 = 0U; i0 < c->total; i0 = i1) {
        i1 = c->total - i0 > win ? i0 + win : c->total;
        c->res->pass_links++;
        if (c->verbose)
            say(c, "UFSFSC110I LINKS: INODES %u TO %u", i0, i1 - 1U);
        memset(c->map, 0, c->mapbytes);
        l.i0    = i0;
        l.i1    = i1;
        l.first = i0 == 0U;
        l.cnt   = c->map;
        l.named = c->map + 2U * win;
        l.di    = copy;

        for (ino = ROOT_INO; ino < c->total; ino++) {
            di = ino_get(c, ino);
            if (!di) return 1;
            if ((g16(di + DI_MODE) & IFMT) != IFDIR) continue;
            memcpy(copy, di, DI_SIZE);
            l.dino = ino;
            if (walk(c, copy, cb_links, &l) && c->io_err) return 1;
        }

        for (ino = i0 < ROOT_INO ? ROOT_INO : i0; ino < i1; ino++) {
            di = ino_get(c, ino);
            if (!di) return 1;
            mode  = g16(di + DI_MODE);
            type  = mode & IFMT;
            k     = ino - i0;
            n     = g16(c->map + 2U * k);
            nm    = BIT(l.named, k);
            nlink = g16(di + DI_NLINK);
            size  = ino_size(di);
            if (ino == ROOT_INO) nm = 1U;
            if (type == 0U) {
                if (n != 0U)
                    found(c, UFSFSCK_K_ENTRY, 0,
                          "INODE %u IS FREE AND %u ENTRY(IES) NAME IT", ino, n);
                continue;
            }
            if (!nm) {
                if (type == IFDIR) {
                    found(c, UFSFSCK_K_LOST, 0,
                          "INODE %u: A DIRECTORY NO DIRECTORY NAMES; "
                          "DIRECTORIES ARE NOT RECONNECTED", ino);
                } else if (nlink == 0U || size == 0U) {
                    found(c, UFSFSCK_K_LOST, 1,
                          "INODE %u: NO DIRECTORY NAMES IT, LINK COUNT %u, "
                          "SIZE %u; INODE FREED", ino, nlink, size);
                    if (c->repair && ino_clear(c, ino, di)) return 1;
                    continue;
                } else if (!c->repair) {
                    found(c, UFSFSCK_K_LOST, 0,
                          "INODE %u: NO DIRECTORY NAMES IT, MODE %o, SIZE %u%s",
                          ino, mode, size,
                          c->lf_ino ? "; WOULD GO TO /lost+found"
                                    : "; NO /lost+found");
                    continue;
                } else {
                    rc = reconnect(c, ino, mode);
                    if (rc < 0) return 1;
                    if (rc == 0) {
                        found(c, UFSFSCK_K_LOST, 1,
                              "INODE %u: NO DIRECTORY NAMES IT, MODE %o, "
                              "SIZE %u; NOW /lost+found/#%u", ino, mode, size,
                              ino);
                        p16(di + DI_NLINK, 1U);
                        if (ino_put(c, ino)) return 1;
                    } else {
                        found(c, UFSFSCK_K_LOST, 0,
                              "INODE %u: NO DIRECTORY NAMES IT, MODE %o, "
                              "SIZE %u; %s", ino, mode, size,
                              c->lf_ino ? "/lost+found HAS NO ROOM"
                                        : "THERE IS NO /lost+found");
                    }
                    continue;
                }
            }
            if (nlink != n) {
                found(c, UFSFSCK_K_NLINK, 1,
                      "INODE %u: LINK COUNT %u SHOULD BE %u", ino, nlink, n);
                if (c->repair) {
                    p16(di + DI_NLINK, n);
                    if (ino_put(c, ino)) return 1;
                }
            }
        }
    }
    return 0;
}

/* ============================================================
** Pass "inodes": per group, the inodes and the inode map
** ============================================================ */
typedef struct chkctx CHKCTX;
struct chkctx {
    unsigned frags;             /* fragments the valid pointers cover      */
    unsigned nbad, firstbad;
    unsigned maxlbn, have;      /* the highest data block                   */
};

static int
cb_check(CK *c, void *arg, unsigned lbn, unsigned frag, unsigned nfrag,
         int level, int ok)
{
    CHKCTX *x = (CHKCTX *)arg;

    (void)c;
    if (!ok) {
        if (x->nbad == 0U) x->firstbad = frag;
        x->nbad++;
        return 0;
    }
    x->frags += nfrag;
    if (level == 0 && (!x->have || lbn > x->maxlbn)) {
        x->maxlbn = lbn;
        x->have   = 1U;
    }
    return 0;
}

/* An inode in use.  1 on an I/O error. */
static int
check_inode(CK *c, unsigned ino, unsigned char *di)
{
    unsigned mode = g16(di + DI_MODE);
    unsigned type = mode & IFMT;
    unsigned size = ino_size(di);
    unsigned want, have;
    CHKCTX   x;

    if (type != IFIFO && type != IFCHR && type != IFDIR && type != IFBLK
        && type != IFREG && type != IFLNK && type != IFSOCK) {
        found(c, UFSFSCK_K_TYPE, 0, "INODE %u: UNKNOWN FILE TYPE, MODE %o",
              ino, mode);
    }
    if (!has_blocks(c, di)) return 0;

    memset(&x, 0, sizeof x);
    if (walk(c, di, cb_check, &x) && c->io_err) return 1;
    if (x.nbad)
        found(c, UFSFSCK_K_BADPTR, 0,
              "INODE %u: %u BLOCK POINTER(S) POINT OUTSIDE THE DATA AREA, THE "
              "FIRST AT FRAGMENT %u", ino, x.nbad, x.firstbad);
    want = x.frags * c->nspf;
    have = g32(di + DI_BLOCKS);
    if (want != have) {
        found(c, UFSFSCK_K_BLKCOUNT, x.nbad == 0U,
              "INODE %u: BLOCK COUNT %u SHOULD BE %u", ino, have, want);
        if (c->repair && x.nbad == 0U) {
            p32(di + DI_BLOCKS, want);
            if (ino_put(c, ino)) return 1;
        }
    }
    if (x.have && (size == 0U || (size != 0xFFFFFFFFU
                                  && (size - 1U) / c->bsz < x.maxlbn)))
        found(c, UFSFSCK_K_SIZE, 0,
              "INODE %u: SIZE %u ENDS BEFORE THE LAST BLOCK, NUMBER %u", ino,
              size, x.maxlbn);
    if (type == IFDIR && (size & (DIRBLKSIZ - 1U)) != 0U)
        found(c, UFSFSCK_K_DIRSIZE, 0,
              "INODE %u: DIRECTORY SIZE %u IS NOT A MULTIPLE OF %u", ino, size,
              DIRBLKSIZ);
    return 0;
}

/* An inode that is not in use must hold nothing that says it is: no mode, no
** size, no pointers (fsck_ffs: "partially allocated").  Its times, owner and
** link count are left behind by a free and mean nothing. */
static int
ino_junk(const unsigned char *di)
{
    unsigned i;

    if (g16(di + DI_MODE) != 0U || g32(di + DI_SIZE_HI) != 0U
        || g32(di + DI_SIZE_LO) != 0U)
        return 1;
    for (i = 0U; i < NDADDR + 3U; i++)
        if (g32(di + DI_DB + 4U * i) != 0U) return 1;
    return 0;
}

static int
pass_inodes(CK *c)
{
    unsigned char *di, *iexp, *cgi;
    unsigned       g, i, ino, ndir, nused, st, dirty, e, a, uf, lk, fuf, flk;
    unsigned       hndir, hnifree, wnifree;
    int            rc;

    iexp = c->db;
    for (g = 0U; g < c->ncg; g++) {
        st = (unsigned)cg_load(c, g, 1, (int *)&dirty);
        if (c->io_err) return 1;
        if (c->verbose && (g == 0U || (g & 15U) == 0U))
            say(c, "UFSFSC111I INODES: GROUP %u", g);
        memset(iexp, 0, howmany(c->ipg, 8U));
        ndir = 0U;
        nused = 0U;
        for (i = 0U; i < c->ipg; i++) {
            ino = g * c->ipg + i;
            if (ino < ROOT_INO) {
                SETBIT(iexp, i);
                nused++;
                continue;
            }
            di = ino_get(c, ino);
            if (!di) return 1;
            if ((g16(di + DI_MODE) & IFMT) == 0U) {
                if (ino_junk(di)) {
                    found(c, UFSFSCK_K_PARTIAL, 1,
                          "INODE %u: NOT IN USE, BUT NOT EMPTY (MODE %o); "
                          "CLEARED", ino, g16(di + DI_MODE));
                    if (c->repair && ino_clear(c, ino, di)) return 1;
                }
                continue;
            }
            SETBIT(iexp, i);
            nused++;
            if ((g16(di + DI_MODE) & IFMT) == IFDIR) ndir++;
            if (check_inode(c, ino, di)) return 1;
        }
        c->cs[4U * g]      = ndir;
        c->cs[4U * g + 2U] = c->ipg - nused;
        if (st == 2U) continue;

        cgi = c->cgb + g32(c->cgb + CG_IUSEDOFF);
        uf = lk = fuf = flk = 0U;
        if (st == 0U) {
            for (i = 0U; i < c->ipg; i++) {
                e = BIT(iexp, i);
                a = BIT(cgi, i);
                if (e && !a) {
                    if (uf++ == 0U) fuf = g * c->ipg + i;
                } else if (!e && a) {
                    if (lk++ == 0U) flk = g * c->ipg + i;
                }
            }
            if (uf)
                found(c, UFSFSCK_K_IUSED_FREE, 1,
                      "GROUP %u: %u INODE(S) IN USE ARE MARKED FREE, THE FIRST "
                      "IS %u", g, uf, fuf);
            if (lk)
                found(c, UFSFSCK_K_ILEAK, 1,
                      "GROUP %u: %u FREE INODE(S) ARE MARKED IN USE, THE FIRST "
                      "IS %u", g, lk, flk);
        }
        hndir   = g32(c->cgb + CG_NDIR);
        hnifree = g32(c->cgb + CG_NIFREE);
        wnifree = c->ipg - nused;
        if (st == 0U && (hndir != ndir || hnifree != wnifree)) {
            found(c, UFSFSCK_K_CGCOUNT, 1,
                  "GROUP %u: DIRECTORIES %u SHOULD BE %u, FREE INODES %u "
                  "SHOULD BE %u", g, hndir, ndir, hnifree, wnifree);
            uf = 1U;
        }
        if (c->repair && (uf || lk || dirty || st == 1U
                          || hndir != ndir || hnifree != wnifree)) {
            memcpy(cgi, iexp, howmany(c->ipg, 8U));
            p32(c->cgb + CG_NDIR, ndir);
            p32(c->cgb + CG_NIFREE, wnifree);
            rc = wr(c, cg_rec(c, g), c->cgb);
            if (rc) return 1;
        }
    }
    return 0;
}

/* ============================================================
** Pass "blocks": the fragments of the inodes against the fragment maps
** ============================================================ */
typedef struct markctx MARKCTX;
struct markctx {
    unsigned       lo, hi;      /* the window: fragments [lo, hi)          */
    unsigned char *map;
    unsigned       duplast;
    unsigned       ino;
    unsigned       nowner;
};

static void
dup_add(CK *c, MARKCTX *m, unsigned f)
{
    if (c->ndup != 0U && m->duplast != 0U && f == m->duplast + 1U) {
        m->duplast = f;
        return;
    }
    m->duplast = f;
    if (c->ndup < NDUP) c->dupl[c->ndup++] = f;
    else c->dupmore++;
}

/* mark [a, b) in the window; claimed = a pointer of an inode (a duplicate is
** looked for), not the group's own tables */
static void
mark_range(CK *c, MARKCTX *m, unsigned a, unsigned b, int claimed)
{
    unsigned f, i;

    if (a < m->lo) a = m->lo;
    if (b > m->hi) b = m->hi;
    for (f = a; f < b; f++) {
        i = f - m->lo;
        if (claimed && BIT(m->map, i)) dup_add(c, m, f);
        SETBIT(m->map, i);
    }
}

static int
cb_mark(CK *c, void *arg, unsigned lbn, unsigned frag, unsigned nfrag,
        int level, int ok)
{
    MARKCTX *m = (MARKCTX *)arg;

    (void)lbn; (void)level;
    if (!ok) return 0;
    if (frag < c->csaddr + howmany(c->cssize, c->fsize)
        && frag + nfrag > c->csaddr)
        c->csclaimed = 1U;
    if (frag + nfrag <= m->lo || frag >= m->hi) return 0;
    mark_range(c, m, frag, frag + nfrag, 1);
    return 0;
}

static int
cb_owner(CK *c, void *arg, unsigned lbn, unsigned frag, unsigned nfrag,
         int level, int ok)
{
    MARKCTX *m = (MARKCTX *)arg;
    unsigned k;

    (void)lbn; (void)level;
    if (!ok) return 0;
    for (k = 0U; k < c->ndup; k++) {
        unsigned d = c->dupl[k];

        if (d >= frag && d < frag + nfrag) {
            say(c, "UFSFSC221I FRAGMENT %u IS CLAIMED BY INODE %u", d, m->ino);
            m->nowner++;
        }
    }
    return 0;
}

/* Walk every inode with blocks; the call fn gets the walk. */
static int
sweep(CK *c, WALKFN fn, MARKCTX *m)
{
    unsigned char *di;
    unsigned char  copy[DI_SIZE];
    unsigned       ino;

    for (ino = ROOT_INO; ino < c->total; ino++) {
        di = ino_get(c, ino);
        if (!di) return 1;
        if (!has_blocks(c, di)) continue;
        memcpy(copy, di, DI_SIZE);
        m->ino = ino;
        if (walk(c, copy, fn, m) && c->io_err) return 1;
    }
    return 0;
}

/* The group g against the used map. */
static int
cg_blocks(CK *c, unsigned g, MARKCTX *m)
{
    unsigned       ndblk = cg_ndblk(c, g);
    unsigned       base = cgbase(c, g) - m->lo;
    unsigned       full = (1U << c->frag) - 1U;
    unsigned       blk, j, bits, run, i, cyl, st, dirty, k;
    unsigned       nbfree = 0U, nffree = 0U, fs[8];
    unsigned       fu = 0U, fl = 0U, ffu = 0U, ffl = 0U, bad = 0U;
    unsigned char *cgm = NULL, *ebt, *eb;
    unsigned       bt = 0U, bo = 0U;
    char           why[80];

    why[0] = '\0';
    st = (unsigned)cg_load(c, g, 0, (int *)&dirty);
    if (c->io_err) return 1;

    /* the fragment map of the group against the fragments the inodes own */
    if (st == 0U) {
        cgm = c->cgb + g32(c->cgb + CG_FREEOFF);
        for (i = 0U; i < ndblk; i++) {
            unsigned used = BIT(m->map, base + i), isfree = BIT(cgm, i);

            if (used && isfree) {
                if (fu++ == 0U) ffu = cgbase(c, g) + i;
            } else if (!used && !isfree) {
                if (fl++ == 0U) ffl = cgbase(c, g) + i;
                /* an inode with a pointer nobody can follow may own it: it
                ** stays allocated */
                if (c->keepleaks) SETBIT(m->map, base + i);
            }
        }
        if (fu)
            found(c, UFSFSCK_K_FUSED_FREE, 1,
                  "GROUP %u: %u FRAGMENT(S) IN USE ARE MARKED FREE, THE FIRST "
                  "IS %u", g, fu, ffu);
        if (fl)
            found(c, UFSFSCK_K_FLEAK, !c->keepleaks,
                  "GROUP %u: %u FREE FRAGMENT(S) ARE MARKED IN USE, THE FIRST "
                  "IS %u%s", g, fl, ffl,
                  c->keepleaks ? " (KEPT: A POINTER CANNOT BE FOLLOWED)" : "");
        if (c->keepleaks) fl = 0U;
    }

    /* the counts the used map gives */
    memset(fs, 0, sizeof fs);
    ebt = c->db;                          /* expected tables: 6 bytes a cylinder */
    eb  = c->db + 4U * c->cpg;
    memset(c->db, 0, 6U * c->cpg);
    for (blk = 0U; blk + c->frag <= ndblk; blk += c->frag) {
        bits = 0U;
        for (j = 0U; j < c->frag; j++)
            if (!BIT(m->map, base + blk + j)) bits |= 1U << j;
        if (bits == full) {
            nbfree++;
            cyl = cyl_of(c, blk);
            if (cyl < c->cpg) {
                p32(ebt + 4U * cyl, g32(ebt + 4U * cyl) + 1U);
                p16(eb + 2U * cyl, g16(eb + 2U * cyl) + 1U);
            }
        } else if (bits != 0U) {
            run = 0U;
            for (j = 0U; j <= c->frag; j++) {
                if (j < c->frag && (bits & (1U << j))) {
                    run++;
                    nffree++;
                    continue;
                }
                if (run != 0U) fs[run]++;
                run = 0U;
            }
        }
    }
    c->cs[4U * g + 1U] = nbfree;
    c->cs[4U * g + 3U] = nffree;
    if (st == 2U) return 0;

    if (st == 0U) {
        bt = g32(c->cgb + CG_BTOTOFF);
        bo = g32(c->cgb + CG_BOFF);
        if (g32(c->cgb + CG_NBFREE) != nbfree)
            snprintf(why, sizeof why, "FREE BLOCKS %u SHOULD BE %u",
                    g32(c->cgb + CG_NBFREE), nbfree);
        else if (g32(c->cgb + CG_NFFREE) != nffree)
            snprintf(why, sizeof why, "FREE FRAGMENTS %u SHOULD BE %u",
                    g32(c->cgb + CG_NFFREE), nffree);
        for (k = 1U; why[0] == '\0' && k < c->frag; k++)
            if (g32(c->cgb + CG_FRSUM + 4U * k) != fs[k])
                snprintf(why, sizeof why, "RUNS OF %u FRAGMENTS %u SHOULD BE %u", k,
                        g32(c->cgb + CG_FRSUM + 4U * k), fs[k]);
        for (k = 0U; why[0] == '\0' && !c->wide && k < c->cpg; k++) {
            if (g32(c->cgb + bt + 4U * k) != g32(ebt + 4U * k))
                snprintf(why, sizeof why, "FREE BLOCKS OF CYLINDER %u: %u SHOULD BE %u", k,
                        g32(c->cgb + bt + 4U * k), g32(ebt + 4U * k));
            else if (c->nrpos == 1U
                     && g16(c->cgb + bo + 2U * k) != g16(eb + 2U * k))
                snprintf(why, sizeof why, "BLOCKS OF CYLINDER %u: %u SHOULD BE %u", k,
                        g16(c->cgb + bo + 2U * k), g16(eb + 2U * k));
        }
        if (why[0] != '\0') {
            bad = 1U;
            found(c, UFSFSCK_K_CGCOUNT, 1, "GROUP %u: %s", g, why);
        }
    }
    if (c->repair && (fu || fl || bad || dirty || st == 1U)) {
        cgm = c->cgb + g32(c->cgb + CG_FREEOFF);
        bt = g32(c->cgb + CG_BTOTOFF);
        bo = g32(c->cgb + CG_BOFF);
        for (i = 0U; i < ndblk; i++) {
            if (BIT(m->map, base + i)) CLRBIT(cgm, i);
            else SETBIT(cgm, i);
        }
        p32(c->cgb + CG_NBFREE, nbfree);
        p32(c->cgb + CG_NFFREE, nffree);
        for (k = 1U; k < c->frag; k++) p32(c->cgb + CG_FRSUM + 4U * k, fs[k]);
        for (k = 0U; !c->wide && k < c->cpg; k++) {
            p32(c->cgb + bt + 4U * k, g32(ebt + 4U * k));
            p16(c->cgb + bo + 2U * k, g16(eb + 2U * k));
        }
        if (wr(c, cg_rec(c, g), c->cgb)) return 1;
    }
    return 0;
}

static int
pass_blocks(CK *c)
{
    MARKCTX  m;
    unsigned gpw, g0, g1, g, lo, hi, a, b, k;

    gpw = (c->mapbytes * 8U) / c->fpg;
    if (gpw == 0U) return 1;
    if (gpw > c->ncg) gpw = c->ncg;
    for (g0 = 0U; g0 < c->ncg; g0 += gpw) {
        g1 = g0 + gpw;
        if (g1 > c->ncg) g1 = c->ncg;
        c->res->pass_blocks++;
        c->keepleaks = c->res->kind[UFSFSCK_K_BADPTR]
                       + c->res->kind[UFSFSCK_K_TYPE] != 0U;
        if (c->verbose)
            say(c, "UFSFSC112I BLOCKS: GROUPS %u TO %u", g0, g1 - 1U);
        m.lo = cgbase(c, g0);
        m.hi = cgbase(c, g1 - 1U) + cg_ndblk(c, g1 - 1U);
        m.map = c->map;
        m.duplast = 0U;
        m.ino = 0U;
        m.nowner = 0U;
        c->ndup = 0U;
        c->dupmore = 0U;
        memset(c->map, 0, howmany(m.hi - m.lo, 8U));
        for (g = g0; g < g1; g++) {
            meta_range(c, g, &a, &b);
            mark_range(c, &m, cgbase(c, g) + a, cgbase(c, g) + b, 0);
        }
        mark_range(c, &m, c->csaddr, c->csaddr + howmany(c->cssize, c->fsize), 0);
        if (sweep(c, cb_mark, &m)) return 1;

        if (c->ndup != 0U) {
            for (k = 0U; k < c->ndup; k++)
                found(c, UFSFSCK_K_DUP, 0,
                      "FRAGMENT %u IS CLAIMED MORE THAN ONCE (OR LIES IN THE "
                      "SUMMARY AREA)", c->dupl[k]);
            if (c->dupmore)
                found(c, UFSFSCK_K_DUP, 0, "AND %u MORE FRAGMENT(S) IN THIS "
                      "PART OF THE DISK", c->dupmore);
            if (sweep(c, cb_owner, &m)) return 1;
        }
        for (g = g0; g < g1; g++)
            if (cg_blocks(c, g, &m)) return 1;
    }
    (void)lo; (void)hi;
    return 0;
}

/* ============================================================
** Pass "summary": the area of the group summaries and the superblock
** ============================================================ */
static int
pass_summary(CK *c)
{
    unsigned char *e;
    unsigned       g, at, rec, off, cur = NOREC, dirty = 0U;
    unsigned       sum[4], i, have, want, bad;
    unsigned char *sb = c->sbb + c->sboff;

    sum[0] = sum[1] = sum[2] = sum[3] = 0U;
    for (g = 0U; g < c->ncg; g++) {
        /* from the record of the area: its byte address on the disk would
        ** not have to fit 32 bits */
        at  = ((c->csaddr & (c->frag - 1U)) << c->fshift) + g * CSUM_BYTES;
        rec = (c->csaddr >> c->fragshift) + at / c->bsz;
        off = at % c->bsz;
        if (rec != cur) {
            if (dirty && wr(c, cur, c->db)) return 1;
            dirty = 0U;
            if (rd(c, rec, c->db)) return 1;
            cur = rec;
        }
        e = c->db + off;
        bad = 0U;
        for (i = 0U; i < 4U; i++) {
            want = c->cs[4U * g + i];
            sum[i] += want;
            if (g32(e + 4U * i) != want) bad = 1U;
        }
        if (bad) {
            found(c, UFSFSCK_K_CSUM, !c->csclaimed,
                  "GROUP %u: SUMMARY %u/%u/%u/%u SHOULD BE %u/%u/%u/%u "
                  "(DIRS/FREE BLKS/INODES/FRAGS)", g,
                  g32(e), g32(e + 4U), g32(e + 8U), g32(e + 12U),
                  c->cs[4U * g], c->cs[4U * g + 1U], c->cs[4U * g + 2U],
                  c->cs[4U * g + 3U]);
            /* a file holds these bytes: they are its data, not ours */
            if (c->csclaimed) continue;
            for (i = 0U; i < 4U; i++) p32(e + 4U * i, c->cs[4U * g + i]);
            dirty = 1U;
        }
    }
    if (dirty && c->repair && wr(c, cur, c->db)) return 1;

    bad = 0U;
    for (i = 0U; i < 4U; i++) {
        have = g32(sb + SB_CSTOTAL + 4U * i);
        if (have != sum[i]) bad = 1U;
        if (c->wide && g32(sb + SB_CSTOTAL64 + 8U * i + 4U) != sum[i]) bad = 1U;
    }
    if (bad) {
        found(c, UFSFSCK_K_TOTALS, 1,
              "SUPERBLOCK TOTALS %u/%u/%u/%u SHOULD BE %u/%u/%u/%u "
              "(DIRS/FREE BLKS/INODES/FRAGS)",
              g32(sb + SB_CSTOTAL), g32(sb + SB_CSTOTAL + 4U),
              g32(sb + SB_CSTOTAL + 8U), g32(sb + SB_CSTOTAL + 12U),
              sum[0], sum[1], sum[2], sum[3]);
        for (i = 0U; i < 4U; i++) {
            p32(sb + SB_CSTOTAL + 4U * i, sum[i]);
            if (c->wide) {
                p32(sb + SB_CSTOTAL64 + 8U * i, 0U);
                p32(sb + SB_CSTOTAL64 + 8U * i + 4U, sum[i]);
            }
        }
        c->sbdirty = 1U;
    }
    return 0;
}

/* ============================================================
** Reading the superblock
** ============================================================ */
static int
pow2(unsigned v)
{
    return v != 0U && (v & (v - 1U)) == 0U;
}

static void
fatal(CK *c, const char *fmt, ...)
{
    char    line[320];
    va_list ap;
    int     n;

    n = snprintf(line, sizeof line, "UFSFSC150E ");
    va_start(ap, fmt);
    vsnprintf(line + n, sizeof line - n, fmt, ap);
    va_end(ap);
    c->msg(c->marg, line);
}

/* Values the superblock holds twice agree: a group is cpg cylinders of spc
** sectors, its inode table ends where the data starts, and the file system
** ends with a whole block.  Where one of them is wrong the passes look for the
** groups or their tables at the wrong place, or rebuild them for the wrong
** number of inodes.  fpg, nspf and the inode table are bounded by the caller's
** checks; spc is compared with a quotient, as cpg * spc would wrap. */
static int
values_agree(const CK *c)
{
    unsigned sectors = c->fpg * c->nspf;          /* of a group */

    return sectors % c->cpg == 0U && c->spc == sectors / c->cpg
           && (c->ipg / c->inopb) * c->frag == c->dblkno - c->iblkno
           && c->size % c->frag == 0U;
}

/* The parts of every group are in the order UFSD, UFSFMT, makefs and newfs lay
** them out -- superblock copy, group block, inode table, data -- and lie inside
** their group.  The passes write to these places, so a disk where they do not
** is not one to write to.  Values from the disk are subtracted and divided, not
** added or multiplied: a sum or a product would wrap.  The product of ipg and
** frag is bounded: ipg is checked before. */
static int
parts_ok(const CK *c)
{
    unsigned copy = howmany(SB_BYTES, c->fsize);

    return c->sblkno <= c->cblkno && c->cblkno - c->sblkno >= copy
           /* group 0: the group block lies behind the superblock */
           && c->cblkno >= howmany(F2_SB_AT + SB_BYTES, c->fsize)
           && c->cblkno <= c->iblkno && c->iblkno - c->cblkno >= c->frag
           && c->iblkno <= c->dblkno
           && (c->ipg / c->inopb) * c->frag <= c->dblkno - c->iblkno;
}

/* Every group, with the shift of its tables (cgoffset, cgmask): they end inside
** the group, and the summary area shares no fragment with them.  Notes a
** shifted group in c->shifted. */
static int
groups_ok(CK *c)
{
    unsigned n = howmany(c->cssize, c->fsize);
    unsigned g, k, nd, lo, hi;

    for (g = 0U; g < c->ncg; g++) {
        nd = cg_ndblk(c, g);
        k  = g & ~c->cgmask;
        if (c->dblkno > nd
            || (k != 0U && c->cgoffset > (nd - c->dblkno) / k))
            return 0;
        if (k != 0U && c->cgoffset != 0U) c->shifted = 1U;
        meta_range(c, g, &lo, &hi);
        if (c->csaddr < cgbase(c, g) + hi
            && c->csaddr + n > cgbase(c, g) + lo)
            return 0;
    }
    return 1;
}

static void
bad_geometry(CK *c)
{
    fatal(c, "THE GEOMETRY OF THE FILE SYSTEM IS NOT ONE UFSFSCK READS");
}

static int
read_super(CK *c)
{
    const unsigned char *sb;
    unsigned             fs, nrec;

    c->sbrec = F2_SB_AT / c->bsz;
    c->sboff = F2_SB_AT % c->bsz;
    if (rd(c, c->sbrec, c->sbb)) {
        fatal(c, "CANNOT READ RECORD %u", c->sbrec);
        return 1;
    }
    sb = c->sbb + c->sboff;
    if (g32(sb + SB_MAGIC) != F2_MAGIC || g32(sb + SB_INODEFMT) != 2U) {
        fatal(c, "THE DATA SET HOLDS NO FORMAT 2 FILE SYSTEM (NO SUPERBLOCK)");
        return 1;
    }
    if (g32(sb + SB_BSIZE) != c->bsz) {
        fatal(c, "BLOCK SIZE OF THE FILE SYSTEM IS %u, OF THE DATA SET %u",
              g32(sb + SB_BSIZE), c->bsz);
        return 1;
    }
    c->wide    = (sb[SB_OLDFLAGS] & F2_FLAGS_UPDATED) != 0U;
    c->fsize   = g32(sb + SB_FSIZE);
    c->ncg     = g32(sb + SB_NCG);
    c->ipg     = g32(sb + SB_IPG);
    c->fpg     = g32(sb + SB_FPG);
    c->sblkno  = g32(sb + SB_SBLKNO);
    c->cblkno  = g32(sb + SB_CBLKNO);
    c->iblkno  = g32(sb + SB_IBLKNO);
    c->dblkno  = g32(sb + SB_DBLKNO);
    c->cgoffset = g32(sb + SB_CGOFFSET);
    c->cgmask  = g32(sb + SB_CGMASK);
    c->size    = g32(sb + SB_SIZE);
    if (c->size == 0U) c->size = g32(sb + SB_SIZE64 + 4U);
    c->csaddr  = g32(sb + SB_CSADDR);
    if (c->csaddr == 0U) c->csaddr = g32(sb + SB_CSADDR64);
    c->cssize  = g32(sb + SB_CSSIZE);
    c->cgsize  = g32(sb + SB_CGSIZE);
    c->cpg     = g32(sb + SB_CPG);
    c->ncyl    = g32(sb + SB_NCYL);
    c->spc     = g32(sb + SB_SPC);
    c->nrpos   = g32(sb + SB_NRPOS);
    c->maxsymlen = g32(sb + SB_MAXSYMLEN);
    /* no more than UFSD uses (src/ufsd#u1.c): a larger value would take a
    ** link kept in a block for one kept in the inode and free the block */
    if (c->maxsymlen > F2_FASTLINK) c->maxsymlen = F2_FASTLINK;
    c->contig  = g32(sb + SB_CONTIGSUM);
    c->clean   = sb[SB_CLEAN];

    if (!pow2(c->fsize) || c->fsize < DEV_BSIZE || c->fsize > c->bsz
        || c->bsz / c->fsize > 8U) {
        fatal(c, "FRAGMENT SIZE %u IS NOT SUPPORTED", c->fsize);
        return 1;
    }
    c->frag = c->bsz / c->fsize;
    c->nspf = c->fsize / DEV_BSIZE;
    for (c->fshift = 0U; (1U << c->fshift) < c->fsize; c->fshift++) ;
    for (c->fragshift = 0U; (1U << c->fragshift) < c->frag; c->fragshift++) ;
    c->inopb  = c->bsz / DI_SIZE;
    c->nindir = c->bsz / 4U;
    if (g32(sb + SB_FRAG) != c->frag || g32(sb + SB_NINDIR) != c->nindir
        || g32(sb + SB_INOPB) != c->inopb || g32(sb + SB_FRAGSHIFT) != c->fragshift
        || g32(sb + SB_NSPF) != c->nspf) {
        fatal(c, "THE FRAGMENT FIELDS OF THE SUPERBLOCK ARE INCONSISTENT");
        return 1;
    }
    if (c->ncg == 0U || c->ipg == 0U || c->fpg == 0U || c->cpg == 0U
        || c->cpg > c->bsz / 6U           /* the expected tables: 6 bytes each */
        || c->ipg % c->inopb != 0U || c->ipg > 32767U
        || c->fpg % c->frag != 0U || c->iblkno % c->frag != 0U
        || c->cblkno % c->frag != 0U || c->cgoffset % c->frag != 0U
        || c->dblkno >= c->fpg || !parts_ok(c)
        || c->cgsize < CG_HDRSIZE || c->cgsize > c->bsz
        /* from here on divide and subtract: a product or a sum of values
        ** from the disk would wrap */
        || c->size == 0U
        || c->ncg != (c->size - 1U) / c->fpg + 1U     /* groups of the size  */
        || c->ncg > 0xFFFFFFFFU / c->ipg              /* inodes, ncg * ipg   */
        || c->ncg > c->cssize / CSUM_BYTES            /* a summary a group   */
        || c->cssize > 0xFFFFFFFFU - c->fsize         /* howmany() below     */
        || c->size < c->frag                          /* a record at least   */
        || c->csaddr == 0U || c->csaddr >= c->size
        || howmany(c->cssize, c->fsize) > c->size - c->csaddr) {
        bad_geometry(c);
        return 1;
    }
    fs = c->size / c->frag;
    if (fs > MAXREC) {
        /* the block number of a record above this is that of another one */
        fatal(c, "THE FILE SYSTEM HAS %u RECORDS, MORE THAN %u CANNOT BE "
                 "ADDRESSED", fs, MAXREC);
        return 1;
    }
    nrec = c->nrecs;
    if (nrec == 0U) {
        /* The number of records is not known: the last one the file system
        ** uses must be there.  Read before anything is written, and before
        ** the loop over the groups, whose number is then that of a disk that
        ** exists.  Not counted: the report counts the records of the passes. */
        if (c->io.read(c->io.arg, fs - 1U, c->db) != 0) {
            fatal(c, "CANNOT READ RECORD %u, THE LAST ONE OF THE FILE SYSTEM",
                  fs - 1U);
            return 1;
        }
        c->nrec = fs;
    } else if (nrec < fs) {
        fatal(c, "THE DATA SET HAS %u RECORDS, THE FILE SYSTEM USES %u", nrec,
              fs);
        return 1;
    } else c->nrec = nrec;
    if (!groups_ok(c)) {
        bad_geometry(c);
        return 1;
    }
    c->total = c->ncg * c->ipg;

    /* What a repair rewrites must be what UFSD and UFSFMT lay out: no
    ** cluster maps, no shifted group, one rotational position, tables that fit
    ** the block, values that agree.  fpg is bounded first, so that neither the
    ** sum below nor the product in values_agree() wraps. */
    c->canfix = c->contig == 0U && !c->shifted && c->nrpos == 1U
                && c->fpg <= 8U * c->cgsize
                && CG_HDRSIZE + 6U * c->cpg + howmany(c->ipg, 8U)
                   + howmany(c->fpg, 8U) <= c->cgsize
                && values_agree(c)
                && c->cpg * 6U <= c->cgsize;
    return 0;
}

/* ============================================================
** ufsfsck_run
** ============================================================ */
int
ufsfsck_run(const UFSFSCK_IO *io, unsigned nrec, unsigned bsize,
            unsigned flags, unsigned work_bytes, UFSFSCK_MSGFN msg,
            void *msg_arg, UFSFSCK_RES *res)
{
    CK             c;
    unsigned char *mem;
    unsigned       ask, i, rc, left, nlost;
    const char    *vrb;

    memset(res, 0, sizeof *res);
    memset(&c, 0, sizeof c);
    c.io      = *io;
    c.msg     = msg;
    c.marg    = msg_arg;
    c.res     = res;
    c.repair  = (flags & UFSFSCK_REPAIR) != 0U;
    c.verbose = (flags & UFSFSCK_VERBOSE) != 0U;
    c.bsz     = bsize;
    c.nrec    = NOREC;                /* until the superblock says */
    c.nrecs   = nrec;
    c.ib_rec  = NOREC;
    if (work_bytes == 0U) work_bytes = UFSFSCK_WORK_DEF;
    if (work_bytes < UFSFSCK_WORK_MIN || work_bytes > UFSFSCK_WORK_MAX
        || bsize < 4096U || bsize > 8192U || !pow2(bsize)) {
        fatal(&c, "BLOCK SIZE %u OR WORK AREA %u BYTES OUT OF RANGE", bsize,
              work_bytes);
        return UFSFSCK_RC_FATAL;
    }
    work_bytes &= ~7U;

    ask = 7U * bsize + work_bytes + 8U;
    mem = (unsigned char *)malloc(ask);
    if (!mem) {
        fatal(&c, "NO STORAGE FOR %u BYTES", ask);
        return UFSFSCK_RC_FATAL;
    }
    res->heap = ask;
    c.sbb = mem;
    c.ib  = mem + bsize;
    c.cgb = mem + 2U * bsize;
    c.db  = mem + 3U * bsize;
    for (i = 0U; i < 3U; i++) c.ind[i] = mem + (4U + i) * bsize;
    c.map = mem + 7U * bsize;
    c.mapbytes = work_bytes;
    c.cs = NULL;

    rc = UFSFSCK_RC_FATAL;
    if (read_super(&c)) goto done;
    c.cs = (unsigned *)calloc(c.ncg, CSUM_BYTES);
    if (!c.cs) {
        fatal(&c, "NO STORAGE FOR THE SUMMARIES OF %u GROUPS", c.ncg);
        goto done;
    }
    res->heap += c.ncg * CSUM_BYTES;
    res->work = work_bytes;
    res->ncg = c.ncg;
    res->ninodes = c.total;
    if (c.repair && !c.canfix) {
        say(&c, "UFSFSC151W THE DISK HAS CLUSTER MAPS OR OTHER TABLES THAN UFSD "
                "WRITES: CHECK ONLY");
        c.repair = 0U;
    }
    if (c.fpg > work_bytes * 8U) {
        fatal(&c, "A GROUP OF %u FRAGMENTS NEEDS A WORK AREA OF %u BYTES, "
                  "NOT %u", c.fpg, howmany(c.fpg, 8U), work_bytes);
        goto done;
    }
    vrb = c.repair ? "REPAIR" : "CHECK";
    say(&c, "UFSFSC100I %s: FORMAT 2, %u GROUPS, %u INODES, BLOCK %u, "
            "FRAGMENT %u, SUPERBLOCK %s", vrb, c.ncg, c.total, c.bsz,
        c.fsize, c.clean ? "CLEAN" : "NOT CLEAN");

    if (pass_links(&c) || pass_inodes(&c) || pass_blocks(&c)
        || pass_summary(&c))
        goto ioerr;
    (void)nlost;

    /* The superblock: marked clean when nothing is left, otherwise not. */
    left = res->found - res->repaired;
    {
        unsigned char *sb = c.sbb + c.sboff;
        unsigned       want = (c.repair && left == 0U) ? 1U : c.clean;

        if (c.repair && left != 0U) want = 0U;
        if (want != c.clean && c.repair) {
            sb[SB_CLEAN] = (unsigned char)want;
            sb[SB_FMOD] = 0U;
            say(&c, "UFSFSC102I SUPERBLOCK MARKED %s",
                want ? "CLEAN" : "NOT CLEAN");
            c.clean = want;
            c.sbdirty = 1U;
        } else if (!c.repair && !c.clean) {
            say(&c, "UFSFSC101I THE SUPERBLOCK IS MARKED NOT CLEAN (THE DISK "
                    "WAS NOT UNMOUNTED)");
        }
        if (c.repair && c.sbdirty && wr(&c, c.sbrec, c.sbb)) goto ioerr;
    }
    res->clean = c.clean;
    res->left = res->found - res->repaired;
    say(&c, "UFSFSC190I %u FINDING(S), %u REPAIRED, %u LEFT; %u PASS(ES) OVER "
            "THE DIRECTORIES, %u OVER THE BLOCKS", res->found, res->repaired,
        res->left, res->pass_links, res->pass_blocks);
    if (res->found == 0U) rc = UFSFSCK_RC_CLEAN;
    else if (res->left == 0U) rc = UFSFSCK_RC_FIXED;
    else rc = UFSFSCK_RC_LEFT;
    goto done;

ioerr:
    if (c.io_err)
        fatal(&c, "READ OR WRITE OF RECORD %u FAILED", res->bad_rec);
    else
        fatal(&c, "THE WORK AREA IS TOO SMALL");
    res->left = res->found - res->repaired;
    rc = UFSFSCK_RC_FATAL;
done:
    free(c.cs);
    free(mem);
    return (int)rc;
}
