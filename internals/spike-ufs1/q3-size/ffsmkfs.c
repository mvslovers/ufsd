/* FFSMKFS.C - UFS1 allocation spike: geometry and initial cylinder groups
**
** SPIKE CODE for ufsd#209 question 3. Not production code. This is the part
** UFSFMT would need on format 2; it is measured separately from the
** allocator.
**
** Re-written for measurement after 4.4BSD/FreeBSD/NetBSD newfs mkfs.c
** (mkfs, initcg), BSD licence. Differences: the group count and size come
** from the parameters; no rotational layout (nrpos = 1, rotdelay = 0), no
** cluster maps; inode 2 (the root directory) is marked in use and counted, the caller writes
** the inode and its data; inodes are not zeroed here (the caller's disk is zero or
** the format utility clears the inode area); the last group is trimmed to
** whole blocks. The layout is not claimed to be byte-identical to makefs
** output; that comparison belongs to question 2.
*/
#include <stdlib.h>
#include <string.h>
#include "ffs.h"

/* -DFFS_MONOLITH folds the helpers below into ffs_mkfs again. With cc370
** 1.6.3 that one function (about 4.9 KB of code) does not assemble: "ERROR:
** Addressability error - no active USING covers the operand's section" on the
** literals after its first page. The helpers exist to avoid that; the macro
** keeps the failing form reproducible: cc370 -O1 -std=gnu99 -DFFS_MONOLITH -c */
#ifdef FFS_MONOLITH
#define MK_STATIC static inline __attribute__((always_inline))
#else
#define MK_STATIC static
#endif

static int
ilog2(u32 v)
{
    int n = 0;

    while (v > 1) {
        v >>= 1;
        n++;
    }
    return n;
}

static int
ispow2(u32 v)
{
    return v != 0 && (v & (v - 1)) == 0;
}

/* bytes of one cylinder group block, before rounding to a fragment */
static u32
cgbytes(u32 cpg, u32 ipg, u32 fpg)
{
    return CG_HDRSIZE + cpg * 4U + cpg * 1U * 2U + howmany(ipg, 8U) +
           howmany(fpg, 8U);
}

/* mark one whole block free in a group being built */
static void
mkfree_blk(const struct fs *fs, struct cg *cgp, u32 blk)
{
    u32 i;

    for (i = 0; i < (u32)fs->fs_frag; i++)
        setbit(cg_blksfree(cgp), blk + i);
    cgp->cg_cs.cs_nbfree++;
    (*cg_blks(cgp, fsbtodb(fs, blk) / (u32)fs->fs_spc))++;
    cg_blktot(cgp)[fsbtodb(fs, blk) / (u32)fs->fs_spc]++;
}

MK_STATIC int
initcg(struct fs *fs, struct csum *cs, u32 cgx, const struct ffs_io *io,
       u8 *cgbuf, u8 *sbbuf)
{
    struct cg *cgp = (struct cg *)cgbuf;
    u32 ndblk, dmin, i, blk, frag = (u32)fs->fs_frag;
    u32 cscnt = 0;
    u8 *map;

    ndblk = (u32)fs->fs_size - cgbase(fs, cgx);
    if (ndblk > (u32)fs->fs_fpg)
        ndblk = (u32)fs->fs_fpg;
    dmin = (u32)fs->fs_dblkno;
    memset(cgbuf, 0, (u32)fs->fs_cgsize);
    cgp->cg_magic = CG_MAGIC;
    cgp->cg_cgx = (i32)cgx;
    /* the last group carries the remainder, which is 0 when the cylinders
    ** divide evenly: that is what fsck_ffs expects of a superblock without
    ** the "updated" flag, which is how this one is written */
    cgp->cg_ncyl = (i16)(cgx == (u32)fs->fs_ncg - 1 ? fs->fs_ncyl % fs->fs_cpg
                                                     : fs->fs_cpg);
    cgp->cg_niblk = (i16)fs->fs_ipg;
    cgp->cg_ndblk = (i32)ndblk;
    cgp->cg_btotoff = (i32)CG_HDRSIZE;
    cgp->cg_boff = cgp->cg_btotoff + fs->fs_cpg * 4;
    cgp->cg_iusedoff = cgp->cg_boff + fs->fs_cpg * 2;
    cgp->cg_freeoff = cgp->cg_iusedoff + (i32)howmany((u32)fs->fs_ipg, 8U);
    cgp->cg_nextfreeoff = cgp->cg_freeoff + (i32)howmany((u32)fs->fs_fpg, 8U);
    map = cg_blksfree(cgp);
    cgp->cg_cs.cs_nifree = fs->fs_ipg;
    if (cgx == 0) {
        setbit(cg_inosused(cgp), 0);
        setbit(cg_inosused(cgp), 1);
        setbit(cg_inosused(cgp), ROOTINO);      /* the root directory */
        cgp->cg_cs.cs_nifree -= 3;
        cgp->cg_cs.cs_ndir = 1;
        cscnt = howmany((u32)fs->fs_cssize, (u32)fs->fs_fsize);
    }
    /* groups after the first start with data: the blocks before the
    ** superblock copy are free (only group 0 keeps the boot area there) */
    if (cgx > 0)
        for (blk = 0; blk + frag <= (u32)fs->fs_sblkno; blk += frag)
            mkfree_blk(fs, cgp, blk);
    /* group 0: the summary area takes whole fragments, the rest of its last
    ** block is a run of free fragments */
    if (cgx == 0 && cscnt % frag != 0) {
        u32 b0 = dmin + cscnt - cscnt % frag;

        for (i = cscnt % frag; i < frag; i++)
            setbit(map, b0 + i);
        cgp->cg_cs.cs_nffree += (i32)(frag - cscnt % frag);
        cgp->cg_frsum[frag - cscnt % frag]++;
        cscnt += frag - cscnt % frag;
    }
    for (blk = dmin + cscnt; blk + frag <= ndblk; blk += frag)
        mkfree_blk(fs, cgp, blk);
    cs[cgx] = cgp->cg_cs;
    fs->fs_cstotal.cs_nbfree += cgp->cg_cs.cs_nbfree;
    fs->fs_cstotal.cs_nffree += cgp->cg_cs.cs_nffree;
    fs->fs_cstotal.cs_nifree += cgp->cg_cs.cs_nifree;
    fs->fs_cstotal.cs_ndir += cgp->cg_cs.cs_ndir;
    if (io->write(io->arg, fsbtodb(fs, cgtod(fs, cgx)), cgbuf,
                  (u32)fs->fs_cgsize) != 0)
        return FFS_EIO;
    if (io->write(io->arg, fsbtodb(fs, cgsblock(fs, cgx)), sbbuf,
                  (u32)fs->fs_sbsize) != 0)
        return FFS_EIO;
    return FFS_OK;
}

/* fs_maxfilesize = bsize * (NDADDR + n + n^2 + n^3) - 1 with n = fs_nindir,
** as the BSD mkfs computes it, in a pair of 32-bit words (no 64-bit type);
** n and bsize are powers of two, so every term is a shift. fs_qbmask and
** fs_qfmask are the complements of the block and fragment masks. */
static void
mk_maxfilesize(struct fs *fs)
{
    u32 hi = 0, lo = 0, t_hi, t_lo;
    int sh = fs->fs_bshift, nsh = fs->fs_bshift - 2, k;

    lo = (u32)fs->fs_bsize * NDADDR;
    for (k = 1; k <= NIADDR; k++) {
        int s = sh + nsh * k;               /* the term is 1 << s */

        if (s >= 32) {
            t_hi = 1U << (s - 32);
            t_lo = 0;
        } else {
            t_hi = 0;
            t_lo = 1U << s;
        }
        lo += t_lo;
        if (lo < t_lo)
            hi++;
        hi += t_hi;
    }
    if (lo-- == 0)
        hi--;
    fs->fs_maxfilesize_hi = hi;
    fs->fs_maxfilesize_lo = lo;
    fs->fs_qbmask_hi = 0;
    fs->fs_qbmask_lo = ~(u32)fs->fs_bmask;
    fs->fs_qfmask_hi = 0;
    fs->fs_qfmask_lo = ~(u32)fs->fs_fmask;
}

/* constants of the layout that follow from the block and fragment size */
MK_STATIC void
mk_fields(struct fs *fs, const struct ffs_mkparm *p)
{
    u32 frag = p->bsize / p->fsize, nspf = p->fsize / DEV_BSIZE;

    fs->fs_bsize = (i32)p->bsize;
    fs->fs_fsize = (i32)p->fsize;
    fs->fs_frag = (i32)frag;
    fs->fs_bmask = (i32)~(p->bsize - 1);
    fs->fs_fmask = (i32)~(p->fsize - 1);
    fs->fs_bshift = ilog2(p->bsize);
    fs->fs_fshift = ilog2(p->fsize);
    fs->fs_fragshift = ilog2(frag);
    fs->fs_fsbtodb = ilog2(nspf);
    fs->fs_nspf = (i32)nspf;
    fs->fs_nindir = (i32)(p->bsize / 4U);
    fs->fs_inopb = (i32)(p->bsize / (u32)sizeof(struct dinode));
    fs->fs_ntrak = (i32)p->ntrak;
    fs->fs_nsect = (i32)p->nsect;
    fs->fs_npsect = (i32)p->nsect;
    fs->fs_spc = (i32)(p->ntrak * p->nsect);
    fs->fs_interleave = 1;
    fs->fs_rps = 60;
    fs->fs_rotdelay = 0;
    fs->fs_maxcontig = 1;
    fs->fs_minfree = (i32)p->minfree;
    fs->fs_maxbpg = (i32)(p->maxbpg ? p->maxbpg : p->bsize / 4U);
    fs->fs_optim = 0;
    fs->fs_nrpos = 1;
    fs->fs_postblformat = 1;
    fs->fs_inodefmt = 2;
    fs->fs_maxsymlinklen = (NDADDR + NIADDR) * 4;
    fs->fs_contigsumsize = 0;
    fs->fs_magic = (i32)FS_MAGIC;
    fs->fs_clean = FS_CLEAN;
    fs->fs_sbsize = (i32)fragroundup(fs, sizeof(struct fs));
    fs->fs_cgmask = -1;
    mk_maxfilesize(fs);
    fs->fs_cgoffset = (i32)roundup(howmany(p->nsect, nspf), frag);
    fs->fs_sblkno = (i32)roundup(howmany(BBSIZE + SBSIZE, p->fsize), frag);
    fs->fs_cblkno = fs->fs_sblkno +
                    (i32)roundup(howmany(SBSIZE, p->fsize), frag);
    fs->fs_iblkno = fs->fs_cblkno + (i32)frag;
}

/* group size and count from the device size: the largest group whose
** block fits in one block, trimmed to the wanted fragments per group */
MK_STATIC int
mk_geometry(struct fs *fs, const struct ffs_mkparm *p)
{
    u32 frag = (u32)fs->fs_frag, nspf = (u32)fs->fs_nspf;
    u32 spc = (u32)fs->fs_spc, inopb = (u32)fs->fs_inopb;
    u32 ncyl, cpg, fpg = 0, ipg = 0, nrcg, size, lastn;

    size = p->nfrags & ~(frag - 1);
    ncyl = size * nspf / spc;
    if (ncyl == 0)
        return FFS_EINVAL;
    size = ncyl * spc / nspf & ~(frag - 1);
    cpg = ncyl < 32767U ? ncyl : 32767U;
    if (p->fpg_target && p->fpg_target * nspf / spc >= 1 &&
        p->fpg_target * nspf / spc < cpg)
        cpg = p->fpg_target * nspf / spc;
    for (; cpg >= 1; cpg--) {
        fpg = cpg * spc / nspf;
        if (fpg % frag != 0 || fpg == 0)
            continue;
        ipg = roundup(howmany(fpg * p->fsize, p->nbpi), inopb);
        if (fragroundup(fs, cgbytes(cpg, ipg, fpg)) <= p->bsize &&
            (u32)fs->fs_iblkno + ipg / inopb * frag + frag <= fpg)
            break;
    }
    if (cpg == 0)
        return FFS_EINVAL;
    fs->fs_cpg = (i32)cpg;
    fs->fs_fpg = (i32)fpg;
    fs->fs_ipg = (i32)ipg;
    fs->fs_dblkno = fs->fs_iblkno + (i32)(ipg / inopb * frag);
    fs->fs_cgsize = (i32)fragroundup(fs, cgbytes(cpg, ipg, fpg));
    nrcg = howmany(ncyl, cpg);
    lastn = size - (nrcg - 1U) * fpg;
    if (nrcg > 1 && lastn < (u32)fs->fs_dblkno + 2U * frag) {
        nrcg--;                         /* last group too small: drop it */
        size = nrcg * fpg;
    }
    fs->fs_ncg = (i32)nrcg;
    fs->fs_size = (i32)size;
    fs->fs_ncyl = (i32)(size * nspf / spc);
    fs->fs_cssize = (i32)fragroundup(fs, nrcg * (u32)sizeof(struct csum));
    fs->fs_csaddr = (i32)cgdmin(fs, 0);
    fs->fs_csmask = fs->fs_bmask;
    fs->fs_csshift = fs->fs_bshift;
    fs->fs_dsize = (i32)(size - (u32)fs->fs_sblkno -
                         nrcg * (u32)(fs->fs_dblkno - fs->fs_sblkno) -
                         howmany((u32)fs->fs_cssize, p->fsize));
    return FFS_OK;
}

MK_STATIC int
mk_write(struct fs *fs, const struct ffs_io *io)
{
    struct csum *cs;
    u8 *cgbuf, *sbbuf;
    u32 c;
    int rc = FFS_OK;

    cs = (struct csum *)calloc(1, (u32)fs->fs_cssize);
    cgbuf = (u8 *)calloc(1, (u32)fs->fs_cgsize);
    sbbuf = (u8 *)calloc(1, (u32)fs->fs_sbsize);
    if (!cs || !cgbuf || !sbbuf) {
        rc = FFS_ENOMEM;
    } else {
        memcpy(sbbuf, fs, sizeof(*fs));
        for (c = 0; c < (u32)fs->fs_ncg && rc == FFS_OK; c++)
            rc = initcg(fs, cs, c, io, cgbuf, sbbuf);
    }
    if (rc == FFS_OK) {
        if (io->write(io->arg, fsbtodb(fs, (u32)fs->fs_csaddr), cs,
                      (u32)fs->fs_cssize) != 0)
            rc = FFS_EIO;
        memset(sbbuf, 0, (u32)fs->fs_sbsize);
        memcpy(sbbuf, fs, sizeof(*fs));
        if (io->write(io->arg, SBOFF / DEV_BSIZE, sbbuf,
                      (u32)fs->fs_sbsize) != 0)
            rc = FFS_EIO;
    }
    free(cs);
    free(cgbuf);
    free(sbbuf);
    return rc;
}

int
ffs_mkfs(const struct ffs_mkparm *p, const struct ffs_io *io, struct fs *out)
{
    struct fs *fs;
    int rc;

    if (!ispow2(p->bsize) || !ispow2(p->fsize) || p->fsize > p->bsize ||
        p->fsize < DEV_BSIZE || p->bsize > MAXBSIZE ||
        p->bsize / p->fsize > MAXFRAG || p->ntrak == 0 || p->nsect == 0 ||
        p->nbpi < p->fsize)
        return FFS_EINVAL;
    fs = (struct fs *)calloc(1, SBSIZE);
    if (fs == NULL)
        return FFS_ENOMEM;
    mk_fields(fs, p);
    rc = mk_geometry(fs, p);
    if (rc == FFS_OK)
        rc = mk_write(fs, io);
    if (rc == FFS_OK && out != NULL)
        *out = *fs;
    free(fs);
    return rc;
}
