/* UFSFMTF.C - UFSFMT: format 2 (4.4BSD UFS1) geometry and image
**
** Plan 2.0, step B.5.  Portable C, no MVS headers: a host test formats a RAM
** volume with this file and gives it to fsck_ffs (test/host/tstufsfm.c).
**
** Written after the 4.4BSD mkfs (mkfs, initcg; BSD licence) as the spike of
** step B re-wrote it (internals/spike-ufs1/q3-size/ffsmkfs.c) and as step B1
** corrected it (q4-allocator-check, patches 0001 to 0004), but with every
** field stored by hand as big-endian bytes: the image is the same on a host
** and on MVS, and no structure is laid over a buffer.
**
** What is written, in this order, so that an interrupted format leaves a data
** set UFSD does not mount (the superblock is what it looks for):
**
**   every group    the group block and a copy of the superblock
**   group 0        the summary area, the root inode, the root directory
**   byte 8192      the superblock
**
** The boot area (bytes 0 to 8191) stays zero.  The inode table stays zero: an
** inode that is not in use is a zero inode, and the root is the only one set.
**
** Memory: one allocation on the heap, gone when the call returns: a block of
** the data set to read and rewrite part of a record, a group block, a
** superblock, the summary area (16 bytes a group).
*/

#include "ufsfmtf.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ============================================================
** The layout of the structures, as byte offsets (4.4BSD fs.h, UFS1)
** ============================================================ */

/* superblock, struct fs */
#define SB_SBLKNO        8U
#define SB_CBLKNO       12U
#define SB_IBLKNO       16U
#define SB_DBLKNO       20U
#define SB_CGOFFSET     24U
#define SB_CGMASK       28U
#define SB_TIME         32U
#define SB_SIZE         36U
#define SB_DSIZE        40U
#define SB_NCG          44U
#define SB_BSIZE        48U
#define SB_FSIZE        52U
#define SB_FRAG         56U
#define SB_MINFREE      60U
#define SB_ROTDELAY     64U
#define SB_RPS          68U
#define SB_BMASK        72U
#define SB_FMASK        76U
#define SB_BSHIFT       80U
#define SB_FSHIFT       84U
#define SB_MAXCONTIG    88U
#define SB_MAXBPG       92U
#define SB_FRAGSHIFT    96U
#define SB_FSBTODB     100U
#define SB_SBSIZE      104U
#define SB_CSMASK      108U
#define SB_CSSHIFT     112U
#define SB_NINDIR      116U
#define SB_INOPB       120U
#define SB_NSPF        124U
#define SB_OPTIM       128U
#define SB_NPSECT      132U
#define SB_INTERLEAVE  136U
#define SB_CSADDR      152U
#define SB_CSSIZE      156U
#define SB_CGSIZE      160U
#define SB_NTRAK       164U
#define SB_NSECT       168U
#define SB_SPC         172U
#define SB_NCYL        176U
#define SB_CPG         180U
#define SB_IPG         184U
#define SB_FPG         188U
#define SB_CSTOTAL     192U            /* ndir, nbfree, nifree, nffree      */
#define SB_CLEAN       209U
#define SB_CONTIGSUM  1316U
#define SB_MAXSYMLEN  1320U
#define SB_INODEFMT   1324U
#define SB_MAXFSIZE   1328U            /* 64 bits                           */
#define SB_QBMASK     1336U            /* 64 bits                           */
#define SB_QFMASK     1344U            /* 64 bits                           */
#define SB_STATE      1352U
#define SB_POSTBLFMT  1356U
#define SB_NRPOS      1360U
#define SB_MAGIC      1372U
#define SB_BYTES      1380U            /* sizeof(struct fs) of the spike    */

#define F2_MAGIC      0x00011954U
#define F2_SB_AT      8192U            /* byte offset of the superblock     */
#define F2_BOOT_BYTES 8192U            /* boot area, in front of the sb     */
#define F2_SB_AREA    8192U            /* space reserved for a superblock   */

/* group block, struct cg */
#define CG_MAGIC_AT      4U
#define CG_TIME          8U
#define CG_CGX          12U
#define CG_NCYL         16U            /* 16 bits                           */
#define CG_NIBLK        18U            /* 16 bits                           */
#define CG_NDBLK        20U
#define CG_NDIR         24U
#define CG_NBFREE       28U
#define CG_NIFREE       32U
#define CG_NFFREE       36U
#define CG_FRSUM        52U            /* 8 words: runs of 1..7 fragments   */
#define CG_BTOTOFF      84U
#define CG_BOFF         88U
#define CG_IUSEDOFF     92U
#define CG_FREEOFF      96U
#define CG_NEXTFREEOFF 100U
#define CG_HDRSIZE     168U
#define CG_MAGIC        0x090255U

/* inode, struct dinode */
#define DI_MODE           0U           /* 16 bits                           */
#define DI_NLINK          2U           /* 16 bits                           */
#define DI_SIZE_LO       12U
#define DI_ATIME         16U
#define DI_MTIME         24U
#define DI_CTIME         32U
#define DI_DB            40U
#define DI_BLOCKS       104U
#define DI_UID          112U
#define DI_GID          116U

#define DT_DIR            4U
#define DT_REG            8U
#define IFDIR        0040000U
#define IFREG        0100000U
#define ETC_DIR_MODE     0755          /* /etc, as the root                 */
#define ETC_FILE_MODE    0644          /* /etc/passwd and /etc/group        */
#define ETC_INO           3U           /* inodes of /etc, passwd and group  */
#define PASSWD_INO        4U
#define GROUP_INO         5U
#define ETC_FRAGS         4U           /* root, /etc, passwd, group         */
#define DIRBLKSIZ       512U           /* a directory is cut into chunks    */
#define DIRSZ_DOT        12U           /* an entry for "." or any 1 char    */

#define F2_DEV_BSIZE    512U
#define F2_NSECT       2048U           /* sectors of a pseudo cylinder      */
#define F2_MINFREE        5U           /* percent kept back, as the spike   */
#define F2_NDADDR        12U
#define F2_MAXIPG     32767U           /* a 16-bit field                    */
#define F2_CSUM_BYTES    16U           /* summary of one group              */
#define F2_FS_CLEAN       1U
#define F2_INODEFMT       2U           /* FS_44INODEFMT                     */
#define F2_POSTBL_DYN     1U           /* FS_DYNAMICPOSTBLFMT               */

#define howmany(x, y)  (((x) + ((y) - 1U)) / (y))
#define roundup(x, y)  ((((x) + ((y) - 1U)) / (y)) * (y))

/* ============================================================
** Big-endian stores and loads
** ============================================================ */
static void
put32(unsigned char *p, unsigned v)
{
    p[0] = (unsigned char)(v >> 24);
    p[1] = (unsigned char)(v >> 16);
    p[2] = (unsigned char)(v >> 8);
    p[3] = (unsigned char)v;
}

static void
put16(unsigned char *p, unsigned v)
{
    p[0] = (unsigned char)(v >> 8);
    p[1] = (unsigned char)v;
}

static unsigned
get32(const unsigned char *p)
{
    return ((unsigned)p[0] << 24) | ((unsigned)p[1] << 16)
         | ((unsigned)p[2] << 8) | (unsigned)p[3];
}

static unsigned
get16(const unsigned char *p)
{
    return ((unsigned)p[0] << 8) | (unsigned)p[1];
}

static void
add32(unsigned char *p, int delta)
{
    put32(p, get32(p) + (unsigned)delta);
}

static void
add16(unsigned char *p, int delta)
{
    put16(p, get16(p) + (unsigned)delta);
}

static unsigned
ilog2(unsigned v)
{
    unsigned n = 0;

    while (v > 1U) {
        v >>= 1;
        n++;
    }
    return n;
}

static int
ispow2(unsigned v)
{
    return v != 0U && (v & (v - 1U)) == 0U;
}

/* ============================================================
** The size of a group block: header, the free block counts of the cylinders
** (a word and a half-word each), the inode map and the fragment map.
** ============================================================ */
static unsigned
cgbytes(unsigned cpg, unsigned ipg, unsigned fpg)
{
    return CG_HDRSIZE + cpg * 4U + cpg * 2U + howmany(ipg, 8U)
           + howmany(fpg, 8U);
}

/* ============================================================
** ufsfmt_f2_geometry
** ============================================================ */
static int
f2_params(UFSFMT_F2 *g, unsigned bsize, unsigned fsize, unsigned group_mb,
          unsigned nbpi)
{
    if (!ispow2(bsize) || bsize < UFSFMT_F2_MIN_BSIZE
        || bsize > UFSFMT_F2_MAX_BSIZE)
        return UFSFMT_F2_BSIZE;
    if (!ispow2(fsize) || fsize < UFSFMT_F2_MIN_FSIZE || fsize > bsize
        || bsize / fsize > UFSFMT_F2_MAX_FRAG)
        return UFSFMT_F2_FSIZE;
    if (group_mb < UFSFMT_F2_MIN_GROUP_MB || group_mb > UFSFMT_F2_MAX_GROUP_MB)
        return UFSFMT_F2_GROUP;
    if (nbpi < fsize) return UFSFMT_F2_INODES;

    g->bsize = bsize;
    g->fsize = fsize;
    g->frag  = bsize / fsize;
    g->nbpi  = nbpi;
    g->cpg   = group_mb;
    g->inopb = bsize / UFSFMT_F2_INODE_SIZE;

    /* The superblock area starts after the boot area; the group block comes
    ** after the superblock, the inode table after that, whole blocks. */
    g->sbsize = roundup(SB_BYTES, fsize);
    g->sblkno = roundup(howmany(F2_BOOT_BYTES + F2_SB_AREA, fsize), g->frag);
    g->cblkno = g->sblkno + roundup(howmany(F2_SB_AREA, fsize), g->frag);
    g->iblkno = g->cblkno + g->frag;
    return UFSFMT_F2_OK;
}

/* The group: its inodes, its group block, where the data starts. */
static int
f2_group(UFSFMT_F2 *g)
{
    g->fpg = g->cpg * (UFSFMT_F2_CYL_BYTES / g->fsize);
    g->ipg = roundup(howmany(g->fpg * g->fsize, g->nbpi), g->inopb);
    g->cgsize = roundup(cgbytes(g->cpg, g->ipg, g->fpg), g->fsize);

    if (g->ipg > F2_MAXIPG) return UFSFMT_F2_INODES;
    g->dblkno = g->iblkno + g->ipg / g->inopb * g->frag;
    if (g->dblkno + g->frag > g->fpg) return UFSFMT_F2_INODES;
    if (g->cgsize > g->bsize) return UFSFMT_F2_NOFIT;
    return UFSFMT_F2_OK;
}

/* The size of the file system and the number of groups. */
static int
f2_size(UFSFMT_F2 *g)
{
    unsigned cyl_frags = UFSFMT_F2_CYL_BYTES / g->fsize;
    unsigned have;
    unsigned nrcg;
    unsigned lastn;

    have = g->nrec * g->frag;
    g->ncyl = have / cyl_frags;
    if (g->ncyl == 0U) return UFSFMT_F2_TOOSMALL;

    nrcg  = howmany(g->ncyl, g->cpg);
    lastn = g->ncyl * cyl_frags - (nrcg - 1U) * g->fpg;
    if (nrcg > 1U && lastn < g->dblkno + 2U * g->frag) {
        nrcg--;                         /* the last group is too small      */
        g->ncyl = nrcg * g->cpg;
    }
    if (nrcg > UFSFMT_F2_MAX_GROUPS) {
        g->ncg = nrcg;                  /* what the message names           */
        return UFSFMT_F2_TOOMANY;
    }
    g->ncg    = nrcg;
    g->size   = g->ncyl * cyl_frags;
    g->cssize = roundup(nrcg * F2_CSUM_BYTES, g->fsize);
    g->csaddr = g->dblkno;

    /* group 0 holds the summary area and the root directory behind its
    ** inodes; a disk that cannot is too small. */
    if (g->size - (nrcg - 1U) * g->fpg < g->dblkno + g->cssize / g->fsize
                                         + (2U * g->frag > ETC_FRAGS + g->frag
                                            ? 2U * g->frag
                                            : ETC_FRAGS + g->frag))
        return UFSFMT_F2_TOOSMALL;
    g->dsize = g->size - g->sblkno - nrcg * (g->dblkno - g->sblkno)
               - g->cssize / g->fsize;
    g->root_frag = g->dblkno + g->cssize / g->fsize;
    return UFSFMT_F2_OK;
}

int
ufsfmt_f2_geometry(UFSFMT_F2 *g, unsigned nrec, unsigned bsize,
                   unsigned fsize, unsigned group_mb, unsigned nbpi)
{
    int rc;

    if (!g) return UFSFMT_F2_ARG;
    memset(g, 0, sizeof(*g));

    rc = f2_params(g, bsize, fsize, group_mb, nbpi);
    if (rc == UFSFMT_F2_OK) {
        g->nrec = nrec;
        rc = f2_group(g);
    }
    if (rc == UFSFMT_F2_OK) rc = f2_size(g);
    if (rc != UFSFMT_F2_OK) {
        unsigned need = g->cgsize;
        unsigned ncg  = rc == UFSFMT_F2_TOOMANY ? g->ncg : 0U;
        unsigned ncyl = rc == UFSFMT_F2_TOOMANY ? g->ncyl : 0U;

        memset(g, 0, sizeof(*g));
        g->cgsize = need;               /* what the message names           */
        g->ncg    = ncg;
        g->ncyl   = ncyl;
    }
    return rc;
}

/* ============================================================
** ufsfmt_f2_toomany_from
**
** The number of groups does not fall as the records grow (a last group too
** small to stand is left out, and one more record never makes it so), so the
** first number of records that gives too many is found by halving.
** ============================================================ */
unsigned
ufsfmt_f2_toomany_from(unsigned maxrec, unsigned bsize, unsigned fsize,
                       unsigned group_mb, unsigned nbpi)
{
    UFSFMT_F2 g;
    unsigned lo = 1U;               /* not refused as too many, or unknown  */
    unsigned hi = maxrec;           /* refused as too many                  */

    if (maxrec < 2U) return 0U;
    if (ufsfmt_f2_geometry(&g, hi, bsize, fsize, group_mb, nbpi)
        != UFSFMT_F2_TOOMANY)
        return 0U;
    while (hi - lo > 1U) {
        unsigned mid = lo + (hi - lo) / 2U;

        if (ufsfmt_f2_geometry(&g, mid, bsize, fsize, group_mb, nbpi)
            == UFSFMT_F2_TOOMANY)
            hi = mid;
        else
            lo = mid;
    }
    return hi;
}

/* ============================================================
** The superblock
**
** The fields UFS1 and its tools use; the rest of struct fs is zero (the
** rotational tables of 4.4BSD are not used: one position, no delay).  The
** totals are what ufsfmt_f2_write() has counted by then, zero in the copies.
** ============================================================ */
static void
sb_geometry(const UFSFMT_F2 *g, unsigned char *sb)
{
    unsigned nspf = g->fsize / F2_DEV_BSIZE;
    unsigned fsbtodb = ilog2(nspf);
    unsigned nindir = g->bsize / 4U;
    unsigned bshift = ilog2(g->bsize);
    unsigned nsh;
    unsigned hi = 0U;
    unsigned lo;
    unsigned t_lo;
    unsigned t_hi;

    put32(sb + SB_SBLKNO, g->sblkno);
    put32(sb + SB_CBLKNO, g->cblkno);
    put32(sb + SB_IBLKNO, g->iblkno);
    put32(sb + SB_DBLKNO, g->dblkno);
    put32(sb + SB_CGOFFSET, roundup(howmany(F2_NSECT, nspf), g->frag));
    put32(sb + SB_CGMASK, 0xFFFFFFFFU);
    put32(sb + SB_SIZE, g->size);
    put32(sb + SB_DSIZE, g->dsize);
    put32(sb + SB_NCG, g->ncg);
    put32(sb + SB_BSIZE, g->bsize);
    put32(sb + SB_FSIZE, g->fsize);
    put32(sb + SB_FRAG, g->frag);
    put32(sb + SB_MINFREE, F2_MINFREE);
    put32(sb + SB_RPS, 60U);
    put32(sb + SB_BMASK, ~(g->bsize - 1U));
    put32(sb + SB_FMASK, ~(g->fsize - 1U));
    put32(sb + SB_BSHIFT, bshift);
    put32(sb + SB_FSHIFT, ilog2(g->fsize));
    put32(sb + SB_MAXCONTIG, 1U);
    put32(sb + SB_MAXBPG, g->bsize / 4U);
    put32(sb + SB_FRAGSHIFT, ilog2(g->frag));
    put32(sb + SB_FSBTODB, fsbtodb);
    put32(sb + SB_SBSIZE, g->sbsize);
    put32(sb + SB_CSMASK, ~(g->bsize - 1U));
    put32(sb + SB_CSSHIFT, bshift);
    put32(sb + SB_NINDIR, nindir);
    put32(sb + SB_INOPB, g->inopb);
    put32(sb + SB_NSPF, nspf);
    put32(sb + SB_NPSECT, F2_NSECT);
    put32(sb + SB_INTERLEAVE, 1U);
    put32(sb + SB_CSADDR, g->csaddr);
    put32(sb + SB_CSSIZE, g->cssize);
    put32(sb + SB_CGSIZE, g->cgsize);
    put32(sb + SB_NTRAK, 1U);
    put32(sb + SB_NSECT, F2_NSECT);
    put32(sb + SB_SPC, F2_NSECT);
    put32(sb + SB_NCYL, g->ncyl);
    put32(sb + SB_CPG, g->cpg);
    put32(sb + SB_IPG, g->ipg);
    put32(sb + SB_FPG, g->fpg);
    sb[SB_CLEAN] = (unsigned char)F2_FS_CLEAN;
    put32(sb + SB_MAXSYMLEN, (F2_NDADDR + 3U) * 4U);
    put32(sb + SB_INODEFMT, F2_INODEFMT);
    put32(sb + SB_POSTBLFMT, F2_POSTBL_DYN);
    put32(sb + SB_NRPOS, 1U);
    put32(sb + SB_MAGIC, F2_MAGIC);

    /* fs_maxfilesize = bsize * (NDADDR + n + n^2 + n^3) - 1, n = nindir, as
    ** two words: n and bsize are powers of two, so each term is a shift. */
    nsh = bshift - 2U;
    lo = g->bsize * F2_NDADDR;
    for (unsigned i = 1U; i <= 3U; i++) {
        unsigned s = bshift + nsh * i;

        if (s >= 32U) {
            t_hi = 1U << (s - 32U);
            t_lo = 0U;
        } else {
            t_hi = 0U;
            t_lo = 1U << s;
        }
        lo += t_lo;
        if (lo < t_lo) hi++;
        hi += t_hi;
    }
    if (lo-- == 0U) hi--;
    put32(sb + SB_MAXFSIZE, hi);
    put32(sb + SB_MAXFSIZE + 4U, lo);
    put32(sb + SB_QBMASK + 4U, g->bsize - 1U);
    put32(sb + SB_QFMASK + 4U, g->fsize - 1U);
}

static void
sb_build(const UFSFMT_F2 *g, unsigned char *sb, unsigned now, int totals)
{
    memset(sb, 0, g->sbsize);
    sb_geometry(g, sb);
    put32(sb + SB_TIME, now);
    if (totals) {
        put32(sb + SB_CSTOTAL,       g->ndir);
        put32(sb + SB_CSTOTAL + 4U,  g->nbfree);
        put32(sb + SB_CSTOTAL + 8U,  g->nifree);
        put32(sb + SB_CSTOTAL + 12U, g->nffree);
    }
}

/* ============================================================
** The group block
** ============================================================ */

/* the free fragments of one block as bits, lowest fragment in bit 0 */
static unsigned
frag_bits(const UFSFMT_F2 *g, const unsigned char *map, unsigned blk)
{
    unsigned bits = 0U;

    for (unsigned i = 0U; i < g->frag; i++)
        if (map[(blk + i) >> 3] & (1U << ((blk + i) & 7U)))
            bits |= 1U << i;
    return bits;
}

/* count the runs of free fragments in a block that is not wholly free */
static void
frsum_runs(const UFSFMT_F2 *g, unsigned char *cg, unsigned bits, int delta)
{
    unsigned run = 0U;

    for (unsigned i = 0U; i <= g->frag; i++) {
        if (i < g->frag && (bits & (1U << i))) {
            run++;
            continue;
        }
        if (run != 0U && run < g->frag)
            add32(cg + CG_FRSUM + 4U * run, delta);
        run = 0U;
    }
}

/* the cylinder of a fragment, from the start of its group */
static unsigned
cyl_of(const UFSFMT_F2 *g, unsigned frag_in_group)
{
    return frag_in_group * (g->fsize / F2_DEV_BSIZE) / F2_NSECT;
}

/* a whole block free: its fragments, the totals, the cylinder counts */
static void
cg_free_block(const UFSFMT_F2 *g, unsigned char *cg, unsigned blk)
{
    unsigned char *map = cg + get32(cg + CG_FREEOFF);
    unsigned cyl = cyl_of(g, blk);

    for (unsigned i = 0U; i < g->frag; i++)
        map[(blk + i) >> 3] |= (unsigned char)(1U << ((blk + i) & 7U));
    add32(cg + CG_NBFREE, 1);
    add16(cg + get32(cg + CG_BOFF) + 2U * cyl, 1);
    add32(cg + get32(cg + CG_BTOTOFF) + 4U * cyl, 1);
}

/* the fragment fb of a group, free until now, goes to a file */
static void
cg_take_frag(const UFSFMT_F2 *g, unsigned char *cg, unsigned fb)
{
    unsigned char *map = cg + get32(cg + CG_FREEOFF);
    unsigned blk = fb - fb % g->frag;
    unsigned old = frag_bits(g, map, blk);
    unsigned cyl = cyl_of(g, blk);
    unsigned full = (1U << g->frag) - 1U;

    map[fb >> 3] &= (unsigned char)~(1U << (fb & 7U));
    if (old == full) {
        add32(cg + CG_NBFREE, -1);
        add16(cg + get32(cg + CG_BOFF) + 2U * cyl, -1);
        add32(cg + get32(cg + CG_BTOTOFF) + 4U * cyl, -1);
        add32(cg + CG_NFFREE, (int)g->frag - 1);
    } else {
        frsum_runs(g, cg, old, -1);
        add32(cg + CG_NFFREE, -1);
    }
    frsum_runs(g, cg, frag_bits(g, map, blk), 1);
}

static void
cg_header(const UFSFMT_F2 *g, unsigned char *cg, unsigned cgx, unsigned now)
{
    unsigned ndblk = g->size - cgx * g->fpg;

    if (ndblk > g->fpg) ndblk = g->fpg;
    put32(cg + CG_MAGIC_AT, CG_MAGIC);
    put32(cg + CG_TIME, now);
    put32(cg + CG_CGX, cgx);
    /* the last group carries the remainder, which is 0 when the cylinders
    ** divide evenly: that is what fsck_ffs expects of a superblock without
    ** the "updated" flag, which is how this one is written */
    put16(cg + CG_NCYL, cgx == g->ncg - 1U ? g->ncyl % g->cpg : g->cpg);
    put16(cg + CG_NIBLK, g->ipg);
    put32(cg + CG_NDBLK, ndblk);
    put32(cg + CG_BTOTOFF, CG_HDRSIZE);
    put32(cg + CG_BOFF, CG_HDRSIZE + g->cpg * 4U);
    put32(cg + CG_IUSEDOFF, CG_HDRSIZE + g->cpg * 6U);
    put32(cg + CG_FREEOFF, CG_HDRSIZE + g->cpg * 6U + howmany(g->ipg, 8U));
    put32(cg + CG_NEXTFREEOFF, CG_HDRSIZE + g->cpg * 6U + howmany(g->ipg, 8U)
                               + howmany(g->fpg, 8U));
    put32(cg + CG_NIFREE, g->ipg);
}

/* group 0: inodes 0, 1 and the root (and with /etc: /etc, passwd and group)
** are in use; the summary area, the root directory (and /etc and its two
** files, a fragment each) and the boot area are not free */
static void
cg_first(const UFSFMT_F2 *g, unsigned char *cg, int etc)
{
    unsigned char *used = cg + get32(cg + CG_IUSEDOFF);
    unsigned char *map = cg + get32(cg + CG_FREEOFF);
    unsigned cscnt = g->cssize / g->fsize;
    unsigned start = g->dblkno + cscnt;
    unsigned ndblk = g->size;
    unsigned blk;

    if (etc) {
        used[0] |= 0x3FU;               /* inodes 0 to 5                    */
        add32(cg + CG_NIFREE, -6);
        put32(cg + CG_NDIR, 2U);
    } else {
        used[0] |= 0x07U;               /* inodes 0, 1 and 2                */
        add32(cg + CG_NIFREE, -3);
        put32(cg + CG_NDIR, 1U);
    }

    /* the rest of the block the summary area ends in is a run of free
    ** fragments; every whole block after it is free */
    blk = start - start % g->frag;
    if (start % g->frag != 0U) {
        for (unsigned i = start % g->frag; i < g->frag; i++)
            map[(blk + i) >> 3] |= (unsigned char)(1U << ((blk + i) & 7U));
        add32(cg + CG_NFFREE, (int)(g->frag - start % g->frag));
        frsum_runs(g, cg, frag_bits(g, map, blk), 1);
        blk += g->frag;
    }
    if (ndblk > g->fpg) ndblk = g->fpg;
    for (; blk + g->frag <= ndblk; blk += g->frag)
        cg_free_block(g, cg, blk);
    cg_take_frag(g, cg, g->root_frag);
    if (etc) {
        for (unsigned i = 1U; i < ETC_FRAGS; i++)
            cg_take_frag(g, cg, g->root_frag + i);
    }
}

static void
cg_other(const UFSFMT_F2 *g, unsigned char *cg, unsigned cgx)
{
    unsigned ndblk = g->size - cgx * g->fpg;
    unsigned blk;

    if (ndblk > g->fpg) ndblk = g->fpg;

    /* in every group but the first the fragments in front of the superblock
    ** copy are data (only group 0 keeps them for the boot area) */
    for (blk = 0U; blk + g->frag <= g->sblkno; blk += g->frag)
        cg_free_block(g, cg, blk);
    for (blk = g->dblkno; blk + g->frag <= ndblk; blk += g->frag)
        cg_free_block(g, cg, blk);
}

/* ============================================================
** Writing records
** ============================================================ */
typedef struct f2w F2W;
struct f2w {
    UFSFMT_F2            *g;
    const UFSFMT_F2_IO   *io;
    unsigned char        *rec;      /* one block                            */
    unsigned char        *cg;       /* a group block                        */
    unsigned char        *sb;       /* a superblock                         */
    unsigned char        *cs;       /* the summary area                     */
    const UFSFMT_F2_ETC  *etc;      /* /etc to write, or NULL               */
};

/* len bytes at fragment frag: whole records are written as they are, a part
** of a record is merged into what the record holds */
static int
f2_put(F2W *w, unsigned frag, const unsigned char *data, unsigned len)
{
    UFSFMT_F2 *g = w->g;
    unsigned rec = frag / g->frag;
    unsigned off = (frag % g->frag) * g->fsize;
    unsigned n;

    while (len != 0U) {
        n = g->bsize - off;
        if (n > len) n = len;
        if (n != g->bsize && w->io->read(w->io->arg, rec, w->rec) != 0) {
            g->bad_rec = rec;
            return UFSFMT_F2_EREAD;
        }
        memcpy(w->rec + off, data, n);
        if (w->io->write(w->io->arg, rec, w->rec) != 0) {
            g->bad_rec = rec;
            return UFSFMT_F2_EWRITE;
        }
        data += n;
        len  -= n;
        rec++;
        off = 0U;
    }
    return 0;
}

/* a directory entry: inode, record length, type, name length, name */
static void
dir_entry(unsigned char *d, unsigned ino, unsigned reclen, unsigned type,
          const char *name)
{
    unsigned n = (unsigned)strlen(name);

    put32(d, ino);
    put16(d + 4U, reclen);
    d[6] = (unsigned char)type;
    d[7] = (unsigned char)n;
    memcpy(d + 8U, name, n);
}

#define DIRSZ(n)  (8U + (((n) + 1U + 3U) & ~3U))

/* the root directory: "." and "..", both the root (and "etc"), in one chunk
** of 512 bytes; the names are written as this compiler's characters, which is
** EBCDIC on MVS (plan-2.0, B.4) */
static void
root_dir(unsigned char *d, int etc)
{
    memset(d, 0, DIRBLKSIZ);
    dir_entry(d, UFSFMT_F2_ROOT_INO, DIRSZ_DOT, DT_DIR, ".");
    if (!etc) {
        dir_entry(d + DIRSZ_DOT, UFSFMT_F2_ROOT_INO, DIRBLKSIZ - DIRSZ_DOT,
                  DT_DIR, "..");
        return;
    }
    dir_entry(d + DIRSZ_DOT, UFSFMT_F2_ROOT_INO, DIRSZ_DOT, DT_DIR, "..");
    dir_entry(d + 2U * DIRSZ_DOT, ETC_INO, DIRBLKSIZ - 2U * DIRSZ_DOT, DT_DIR,
              "etc");
}

/* /etc: "." and "..", passwd and group */
static void
etc_dir(unsigned char *d)
{
    unsigned off = 2U * DIRSZ_DOT;

    memset(d, 0, DIRBLKSIZ);
    dir_entry(d, ETC_INO, DIRSZ_DOT, DT_DIR, ".");
    dir_entry(d + DIRSZ_DOT, UFSFMT_F2_ROOT_INO, DIRSZ_DOT, DT_DIR, "..");
    dir_entry(d + off, PASSWD_INO, DIRSZ(6U), DT_REG, "passwd");
    off += DIRSZ(6U);
    dir_entry(d + off, GROUP_INO, DIRBLKSIZ - off, DT_REG, "group");
}

/* an inode of one fragment: the root directory, /etc or a file of /etc */
static void
one_frag_inode(const UFSFMT_F2 *g, unsigned char *ino, unsigned now,
               unsigned mode, unsigned nlink, unsigned size, unsigned frag,
               unsigned uid, unsigned gid)
{
    memset(ino, 0, UFSFMT_F2_INODE_SIZE);
    put16(ino + DI_MODE, mode);
    put16(ino + DI_NLINK, nlink);
    put32(ino + DI_SIZE_LO, size);
    put32(ino + DI_ATIME, now);
    put32(ino + DI_MTIME, now);
    put32(ino + DI_CTIME, now);
    put32(ino + DI_DB, frag);
    put32(ino + DI_BLOCKS, g->fsize / F2_DEV_BSIZE);
    put32(ino + DI_UID, uid);
    put32(ino + DI_GID, gid);
}

/* one group: the block, with the counts the summary area and the totals
** take over, and the copy of the superblock */
static int
write_group(F2W *w, unsigned cgx, unsigned now)
{
    UFSFMT_F2 *g = w->g;
    unsigned char *cs = w->cs + cgx * F2_CSUM_BYTES;
    unsigned base = cgx * g->fpg;
    int rc;

    memset(w->cg, 0, g->cgsize);
    cg_header(g, w->cg, cgx, now);
    if (cgx == 0U) cg_first(g, w->cg, w->etc != NULL);
    else cg_other(g, w->cg, cgx);

    memcpy(cs,       w->cg + CG_NDIR,   4U);
    memcpy(cs + 4U,  w->cg + CG_NBFREE, 4U);
    memcpy(cs + 8U,  w->cg + CG_NIFREE, 4U);
    memcpy(cs + 12U, w->cg + CG_NFFREE, 4U);
    g->ndir   += get32(cs);
    g->nbfree += get32(cs + 4U);
    g->nifree += get32(cs + 8U);
    g->nffree += get32(cs + 12U);

    rc = f2_put(w, base + g->cblkno, w->cg, g->cgsize);
    if (rc == 0) rc = f2_put(w, base + g->sblkno, w->sb, g->sbsize);
    return rc;
}

static int
write_root(F2W *w, unsigned now, unsigned uid, unsigned gid)
{
    UFSFMT_F2 *g = w->g;
    unsigned char ino[UFSFMT_F2_INODE_SIZE];
    unsigned char dir[DIRBLKSIZ];
    int etc = w->etc != NULL;
    int rc;

    /* the inodes lie in the first block of the table, from 2 * 128 bytes
    ** in; that record is read and merged, so inodes 0 and 1 and the rest
    ** stay zero */
    if (w->io->read(w->io->arg, g->iblkno / g->frag, w->rec) != 0) {
        g->bad_rec = g->iblkno / g->frag;
        return UFSFMT_F2_EREAD;
    }
    one_frag_inode(g, ino, now, IFDIR | UFSFMT_F2_ROOT_MODE, etc ? 3U : 2U,
                   DIRBLKSIZ, g->root_frag, uid, gid);
    memcpy(w->rec + UFSFMT_F2_ROOT_INO * UFSFMT_F2_INODE_SIZE, ino, sizeof ino);
    if (etc) {
        const UFSFMT_F2_ETC *e = w->etc;

        one_frag_inode(g, ino, now, IFDIR | ETC_DIR_MODE, 2U, DIRBLKSIZ,
                       g->root_frag + 1U, uid, gid);
        memcpy(w->rec + ETC_INO * UFSFMT_F2_INODE_SIZE, ino, sizeof ino);
        one_frag_inode(g, ino, now, IFREG | ETC_FILE_MODE, 1U,
                       (unsigned)strlen(e->passwd), g->root_frag + 2U, uid,
                       gid);
        memcpy(w->rec + PASSWD_INO * UFSFMT_F2_INODE_SIZE, ino, sizeof ino);
        one_frag_inode(g, ino, now, IFREG | ETC_FILE_MODE, 1U,
                       (unsigned)strlen(e->group), g->root_frag + 3U, uid,
                       gid);
        memcpy(w->rec + GROUP_INO * UFSFMT_F2_INODE_SIZE, ino, sizeof ino);
    }
    if (w->io->write(w->io->arg, g->iblkno / g->frag, w->rec) != 0) {
        g->bad_rec = g->iblkno / g->frag;
        return UFSFMT_F2_EWRITE;
    }

    root_dir(dir, etc);
    rc = f2_put(w, g->root_frag, dir, DIRBLKSIZ);
    if (rc == 0 && etc) {
        const UFSFMT_F2_ETC *e = w->etc;

        etc_dir(dir);
        rc = f2_put(w, g->root_frag + 1U, dir, DIRBLKSIZ);
        if (rc == 0)
            rc = f2_put(w, g->root_frag + 2U,
                        (const unsigned char *)e->passwd,
                        (unsigned)strlen(e->passwd));
        if (rc == 0)
            rc = f2_put(w, g->root_frag + 3U,
                        (const unsigned char *)e->group,
                        (unsigned)strlen(e->group));
    }
    return rc;
}

/* does name equal root or nobody, in any case */
static int
is_builtin(const char *name)
{
    static const char *const builtin[2] = { "root", "nobody" };
    unsigned i, k;

    for (i = 0U; i < 2U; i++) {
        for (k = 0U; builtin[i][k] != '\0'; k++) {
            char c = name[k];

            if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
            if (c != builtin[i][k]) break;
        }
        if (builtin[i][k] == '\0' && name[k] == '\0') return 1;
    }
    return 0;
}

/* Count the w bytes snprintf wrote at buf[*n]: 0, or -1 when the line did not
** fit in what is left of UFSFMT_F2_ETC_MAX (the line is then dropped). */
static int
etc_adv(char *buf, unsigned *n, int w)
{
    if (w < 0 || (unsigned)w >= UFSFMT_F2_ETC_MAX - *n) {
        buf[*n] = '\0';
        return -1;
    }
    *n += (unsigned)w;
    return 0;
}

#define ETC_LEFT(n)   (UFSFMT_F2_ETC_MAX - (n))

int
ufsfmt_f2_etc_text(const char *owner, const char *group, unsigned uid,
                   unsigned gid, char *passwd, char *grp)
{
    unsigned pn = 0U, gn = 0U;
    int      rc = 0;

    rc |= etc_adv(passwd, &pn, snprintf(passwd, ETC_LEFT(pn),
                  "root:x:0:0:root:/:\n"));
    rc |= etc_adv(passwd, &pn, snprintf(passwd + pn, ETC_LEFT(pn),
                  "nobody:x:65534:65534:nobody:/:\n"));
    if (owner[0] != '\0' && !is_builtin(owner))
        rc |= etc_adv(passwd, &pn, snprintf(passwd + pn, ETC_LEFT(pn),
                      "%s:x:%u:%u:%s:/:\n", owner, uid, gid, owner));
    rc |= etc_adv(grp, &gn, snprintf(grp, ETC_LEFT(gn), "root:x:0:root\n"));
    rc |= etc_adv(grp, &gn, snprintf(grp + gn, ETC_LEFT(gn),
                  "nobody:x:65534:\n"));
    if (group[0] != '\0' && !is_builtin(group))
        rc |= etc_adv(grp, &gn, snprintf(grp + gn, ETC_LEFT(gn),
                      "%s:x:%u:%s\n", group, gid, owner));
    return rc;
}

int
ufsfmt_f2_write(UFSFMT_F2 *g, const UFSFMT_F2_IO *io, unsigned now,
                unsigned uid, unsigned gid)
{
    return ufsfmt_f2_write_etc(g, io, now, uid, gid, NULL);
}

int
ufsfmt_f2_write_etc(UFSFMT_F2 *g, const UFSFMT_F2_IO *io, unsigned now,
                    unsigned uid, unsigned gid, const UFSFMT_F2_ETC *etc)
{
    F2W w;
    unsigned char *mem;
    unsigned cgx;
    int rc = 0;

    /* each file is one fragment: a text that does not fit is refused before
    ** a byte is written */
    if (etc != NULL
        && (!etc->passwd || !etc->group
            || strlen(etc->passwd) > g->fsize
            || strlen(etc->group) > g->fsize))
        return UFSFMT_F2_ARG;

    /* one allocation: a record, a group block, the superblock, the summary
    ** area, in that order; the summary area has to start as zeros */
    mem = (unsigned char *)calloc(1U, 2U * g->bsize + g->sbsize + g->cssize);
    if (!mem) return UFSFMT_F2_ENOMEM;
    w.g   = g;
    w.io  = io;
    w.rec = mem;
    w.cg  = mem + g->bsize;
    w.sb  = w.cg + g->bsize;
    w.cs  = w.sb + g->sbsize;
    w.etc = etc;

    g->ndir   = 0U;
    g->nbfree = 0U;
    g->nifree = 0U;
    g->nffree = 0U;
    sb_build(g, w.sb, now, 0);          /* the copies carry no totals       */
    for (cgx = 0U; cgx < g->ncg && rc == 0; cgx++)
        rc = write_group(&w, cgx, now);
    if (rc == 0) rc = f2_put(&w, g->csaddr, w.cs, g->cssize);
    if (rc == 0) rc = write_root(&w, now, uid, gid);

    /* the commit point: the superblock the disk is recognised by */
    if (rc == 0) {
        sb_build(g, w.sb, now, 1);
        rc = f2_put(&w, F2_SB_AT / g->fsize, w.sb, g->sbsize);
    }

    free(mem);
    return rc;
}
