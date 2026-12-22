/* FFSALLOC.C - UFS1 allocation spike: cylinder group choice, block and
**              fragment allocation and free, inode allocation
**
** SPIKE CODE for ufsd#209 question 3. Not production code.
**
** Re-written for measurement after the logic of the 4.4BSD/FreeBSD/NetBSD
** sys/ufs/ffs/ffs_alloc.c (BSD licence). Origin per function:
**   ffs_alloc        <- ffs_alloc           (size checks, freespace test)
**   ffs_realloccg    <- ffs_realloccg       (extend in place, else move;
**                                            FS_OPTTIME/FS_OPTSPACE switch)
**   ffs_blkpref      <- ffs_blkpref         (no rotational delay path)
**   ffs_dirpref      <- ffs_dirpref         (4.4BSD form: fewest directories
**                                            among groups above average)
**   ffs_valloc       <- ffs_valloc
**   ffs_vfree        <- ffs_vfree + ffs_freefile
**   ffs_hashalloc    <- ffs_hashalloc       (quadratic rehash, brute force)
**   ffs_fragextend   <- ffs_fragextend
**   ffs_alloccg      <- ffs_alloccg
**   ffs_alloccgblk   <- ffs_alloccgblk
**   ffs_nodealloccg  <- ffs_nodealloccg
**   ffs_mapsearch    <- ffs_mapsearch       (bit loops instead of the
**                                            fragtbl/scanc lookup tables)
**   ffs_blkfree      <- ffs_blkfree
**   ffs_fragacct     <- ffs_fragacct        (run mask instead of
**                                            fragtbl/inside/around)
** Left out on purpose: cluster summaries (fs_contigsumsize = 0), quotas,
** credentials and the root-user minfree bypass, soft updates, snapshots,
** rotational-delay placement.
**
** Counters: every change is mirrored in the group (cg_cs), the in-core
** summary (fs_cs) and the superblock total (fs_cstotal), as in 4.4BSD.
** A group that cannot be read or is found inconsistent makes the call fail
** (0 / error); the caller decides what to do (UFSD: mark the mount
** read-only).
*/
#include <stdlib.h>
#include <string.h>
#include "ffs.h"

typedef u32 (*alloc_fn)(struct ffs *, u32 cg, u32 pref, u32 arg);

/* ---------------------------------------------------------------- */
/* free-run helpers over one block's fragment bits (1 = free)         */

static u32
blkbits(const struct fs *fs, const u8 *map, u32 fno)
{
    /* the fs_frag bits of the block that starts at frag fno */
    u32 v = 0, i;

    for (i = 0; i < (u32)fs->fs_frag; i++)
        if (isset(map, fno + i))
            v |= 1U << i;
    return v;
}

/* bit n of the result is set when a maximal free run of n frags exists */
static u32
runmask(u32 frag, u32 bits)
{
    u32 mask = 0, i = 0, n;

    while (i < frag) {
        if (!(bits & (1U << i))) {
            i++;
            continue;
        }
        n = 0;
        while (i < frag && (bits & (1U << i))) {
            n++;
            i++;
        }
        mask |= 1U << n;
    }
    return mask;
}

void
ffs_fragacct(struct ffs *f, int fragmap, i32 *fraglist, int cnt)
{
    u32 frag = (u32)f->fs.fs_frag, bits = (u32)fragmap, i = 0, n;

    while (i < frag) {
        if (!(bits & (1U << i))) {
            i++;
            continue;
        }
        n = 0;
        while (i < frag && (bits & (1U << i))) {
            n++;
            i++;
        }
        if (n < frag)
            fraglist[n] += cnt;         /* every run counts, not every size */
    }
}

static int
isblock(const struct fs *fs, const u8 *map, u32 blkno)
{
    return blkbits(fs, map, blkno << fs->fs_fragshift) ==
           (1U << fs->fs_frag) - 1U;
}

static void
setblock(const struct fs *fs, u8 *map, u32 blkno)
{
    u32 i, base = blkno << fs->fs_fragshift;

    for (i = 0; i < (u32)fs->fs_frag; i++)
        setbit(map, base + i);
}

static void
clrblock(const struct fs *fs, u8 *map, u32 blkno)
{
    u32 i, base = blkno << fs->fs_fragshift;

    for (i = 0; i < (u32)fs->fs_frag; i++)
        clrbit(map, base + i);
}

/* ---------------------------------------------------------------- */

/* the three counter sets move together */
static void
count_blk(struct ffs *f, struct cg *cgp, int d)
{
    cgp->cg_cs.cs_nbfree += d;
    f->fs.fs_cstotal.cs_nbfree += d;
    fs_cs(f, cgp->cg_cgx).cs_nbfree += d;
}

static void
count_frag(struct ffs *f, struct cg *cgp, int d)
{
    cgp->cg_cs.cs_nffree += d;
    f->fs.fs_cstotal.cs_nffree += d;
    fs_cs(f, cgp->cg_cgx).cs_nffree += d;
}

static void
count_cyl(struct ffs *f, struct cg *cgp, u32 bno, int d)
{
    u32 cylno = cbtocylno(&f->fs, bno);

    *cg_blks(cgp, cylno) = (i16)(*cg_blks(cgp, cylno) + d);
    cg_blktot(cgp)[cylno] += d;
}

/* ---------------------------------------------------------------- */

/* Find a free run of exactly `siz` frags (siz == fs_frag: a whole block),
** starting the search at the block that holds bpref (or the frag rotor),
** wrapping once. Returns the group-relative frag number, -1 if none. */
static i32
ffs_mapsearch(struct ffs *f, struct cg *cgp, u32 bpref, u32 siz)
{
    struct fs *fs = &f->fs;
    u8 *map = cg_blksfree(cgp);
    u32 nblk = (u32)fs->fs_fpg >> fs->fs_fragshift;
    u32 start = bpref ? dtogd(fs, bpref) : (u32)cgp->cg_frotor;
    u32 blk, n, bits, pos;

    start = fragstoblks(fs, start);
    if (start >= nblk)
        start = 0;
    for (n = 0, blk = start; n < nblk; n++, blk++) {
        if (blk == nblk)
            blk = 0;
        bits = blkbits(fs, map, blk << fs->fs_fragshift);
        if (siz == (u32)fs->fs_frag) {
            if (bits == (1U << fs->fs_frag) - 1U)
                return (i32)(blk << fs->fs_fragshift);
            continue;
        }
        if (!(runmask((u32)fs->fs_frag, bits) & (1U << siz)))
            continue;
        for (pos = 0; pos + siz <= (u32)fs->fs_frag; pos++) {
            u32 want = ((1U << siz) - 1U) << pos;
            u32 edge = 0;

            if ((bits & want) != want)
                continue;
            if (pos > 0)
                edge |= 1U << (pos - 1);
            if (pos + siz < (u32)fs->fs_frag)
                edge |= 1U << (pos + siz);
            if (bits & edge)
                continue;
            cgp->cg_frotor = (i32)(blk << fs->fs_fragshift);
            return (i32)((blk << fs->fs_fragshift) + pos);
        }
    }
    return -1;
}

/* take a whole block in this group; returns the frag address or 0 */
static u32
ffs_alloccgblk(struct ffs *f, struct cg *cgp, u32 bpref)
{
    struct fs *fs = &f->fs;
    u8 *map = cg_blksfree(cgp);
    i32 bno;

    if (cgp->cg_cs.cs_nbfree == 0)
        return 0;
    if (bpref == 0 || dtog(fs, bpref) != (u32)cgp->cg_cgx) {
        bpref = (u32)cgp->cg_rotor;
    } else {
        bpref = dtogd(fs, blknum(fs, bpref));
        if (isblock(fs, map, fragstoblks(fs, bpref))) {
            bno = (i32)bpref;
            goto gotit;
        }
    }
    bno = ffs_mapsearch(f, cgp, cgbase(fs, cgp->cg_cgx) + bpref,
                        (u32)fs->fs_frag);
    if (bno < 0)
        return 0;
    cgp->cg_rotor = bno;
gotit:
    clrblock(fs, map, fragstoblks(fs, (u32)bno));
    count_blk(f, cgp, -1);
    count_cyl(f, cgp, (u32)bno, -1);
    fs->fs_fmod = 1;
    return cgbase(fs, cgp->cg_cgx) + (u32)bno;
}

/* fragments or a block from group cg; returns frag address or 0 */
static u32
ffs_alloccg(struct ffs *f, u32 cg, u32 bpref, u32 size)
{
    struct fs *fs = &f->fs;
    struct cg *cgp;
    u32 frags, allocsiz, i, bno, got;
    i32 sbno;
    int err;
    u8 *map;

    if (fs_cs(f, cg).cs_nbfree == 0 && size == (u32)fs->fs_bsize)
        return 0;
    cgp = ffs_cgget(f, cg, 0, &err);
    if (cgp == NULL)
        return 0;
    if (cgp->cg_cs.cs_nbfree == 0 && size == (u32)fs->fs_bsize)
        return 0;
    map = cg_blksfree(cgp);
    if (size == (u32)fs->fs_bsize) {
        got = ffs_alloccgblk(f, cgp, bpref);
        if (got)
            ffs_cgmod(f, cgp);
        return got;
    }
    frags = numfrags(fs, size);
    for (allocsiz = frags; allocsiz < (u32)fs->fs_frag; allocsiz++)
        if (cgp->cg_frsum[allocsiz] != 0)
            break;
    if (allocsiz == (u32)fs->fs_frag) {
        /* no partial block fits: break up a whole block */
        if (cgp->cg_cs.cs_nbfree == 0)
            return 0;
        got = ffs_alloccgblk(f, cgp, bpref);
        if (got == 0)
            return 0;
        bno = dtogd(fs, got);
        for (i = frags; i < (u32)fs->fs_frag; i++)
            setbit(map, bno + i);
        count_frag(f, cgp, (int)((u32)fs->fs_frag - frags));
        cgp->cg_frsum[fs->fs_frag - (i32)frags]++;
        ffs_cgmod(f, cgp);
        return got;
    }
    sbno = ffs_mapsearch(f, cgp, bpref, allocsiz);
    if (sbno < 0)
        return 0;                       /* map says free run, none found */
    for (i = 0; i < frags; i++)
        clrbit(map, (u32)sbno + i);
    count_frag(f, cgp, -(int)frags);
    cgp->cg_frsum[allocsiz]--;
    if (frags != allocsiz)
        cgp->cg_frsum[allocsiz - frags]++;
    fs->fs_fmod = 1;
    ffs_cgmod(f, cgp);
    return cgbase(fs, cg) + (u32)sbno;
}

/* grow a fragment run in place; returns bprev or 0 */
static u32
ffs_fragextend(struct ffs *f, u32 cg, u32 bprev, u32 osize, u32 nsize)
{
    struct fs *fs = &f->fs;
    struct cg *cgp;
    u32 frags, bbase, bno, i;
    int err;
    u8 *map;

    if (fs_cs(f, cg).cs_nffree < (i32)(numfrags(fs, nsize - osize)))
        return 0;
    frags = numfrags(fs, nsize);
    bbase = fragnum(fs, bprev);
    if (bbase > fragnum(fs, bprev + frags - 1))
        return 0;                       /* would cross a block boundary */
    cgp = ffs_cgget(f, cg, 0, &err);
    if (cgp == NULL)
        return 0;
    map = cg_blksfree(cgp);
    bno = dtogd(fs, bprev);
    for (i = numfrags(fs, osize); i < frags; i++)
        if (isclr(map, bno + i))
            return 0;
    for (i = frags; i < (u32)fs->fs_frag - bbase; i++)
        if (isclr(map, bno + i))
            break;
    cgp->cg_frsum[i - numfrags(fs, osize)]--;
    if (i != frags)
        cgp->cg_frsum[i - frags]++;
    for (i = numfrags(fs, osize); i < frags; i++) {
        clrbit(map, bno + i);
        count_frag(f, cgp, -1);
    }
    fs->fs_fmod = 1;
    ffs_cgmod(f, cgp);
    return bprev;
}

static u32
ffs_nodealloccg(struct ffs *f, u32 cg, u32 ipref, u32 isdir)
{
    struct fs *fs = &f->fs;
    struct cg *cgp;
    u32 i;
    int err;
    u8 *map;

    if (fs_cs(f, cg).cs_nifree == 0)
        return 0;
    cgp = ffs_cgget(f, cg, 0, &err);
    if (cgp == NULL || cgp->cg_cs.cs_nifree == 0)
        return 0;
    map = cg_inosused(cgp);
    if (ipref) {
        ipref %= (u32)fs->fs_ipg;
        if (isclr(map, ipref))
            goto gotit;
    }
    ipref = (u32)cgp->cg_irotor;
    for (i = 0; i < (u32)fs->fs_ipg; i++, ipref++) {
        if (ipref >= (u32)fs->fs_ipg)
            ipref = 0;
        if (isclr(map, ipref)) {
            cgp->cg_irotor = (i32)ipref;
            goto gotit;
        }
    }
    return 0;                           /* counts said free, map says full */
gotit:
    setbit(map, ipref);
    cgp->cg_cs.cs_nifree--;
    fs->fs_cstotal.cs_nifree--;
    fs_cs(f, cg).cs_nifree--;
    if (isdir) {
        cgp->cg_cs.cs_ndir++;
        fs->fs_cstotal.cs_ndir++;
        fs_cs(f, cg).cs_ndir++;
    }
    fs->fs_fmod = 1;
    ffs_cgmod(f, cgp);
    return cg * (u32)fs->fs_ipg + ipref;
}

/* try cg, then a quadratic rehash, then every group; 0 = nothing found */
static u32
ffs_hashalloc(struct ffs *f, u32 cg, u32 pref, u32 arg, alloc_fn fn)
{
    u32 ncg = (u32)f->fs.fs_ncg, cgno, i, r;

    r = fn(f, cg, pref, arg);
    if (r)
        return r;
    cgno = cg;
    for (i = 1; i < ncg; i *= 2) {
        cgno += i;
        if (cgno >= ncg)
            cgno -= ncg;
        r = fn(f, cgno, 0, arg);
        if (r)
            return r;
    }
    cgno = cg + 2;
    for (i = 2; i < ncg; i++) {
        cgno %= ncg;
        r = fn(f, cgno, 0, arg);
        if (r)
            return r;
        cgno++;
    }
    return 0;
}

/* ---------------------------------------------------------------- */

int
ffs_alloc(struct ffs *f, u32 bpref, u32 size, u32 *bno)
{
    struct fs *fs = &f->fs;
    u32 cg, r;

    *bno = 0;
    if (size > (u32)fs->fs_bsize || fragoff(fs, size) != 0 || size == 0)
        return FFS_EINVAL;
    if (size == (u32)fs->fs_bsize && fs->fs_cstotal.cs_nbfree == 0)
        return FFS_ENOSPC;
    if (freespace(f, fs->fs_minfree) <= 0)
        return FFS_ENOSPC;
    cg = (bpref == 0 || dtog(fs, bpref) >= (u32)fs->fs_ncg) ? 0
                                                              : dtog(fs, bpref);
    r = ffs_hashalloc(f, cg, bpref, size, ffs_alloccg);
    if (r == 0)
        return FFS_ENOSPC;
    *bno = r;
    return FFS_OK;
}

void
ffs_blkfree(struct ffs *f, u32 bno, u32 size, int *err)
{
    struct fs *fs = &f->fs;
    struct cg *cgp;
    u32 cg, blkno, bbase, frags, i;
    u8 *map;

    *err = 0;
    if (size > (u32)fs->fs_bsize || fragoff(fs, size) != 0 || size == 0 ||
        fragnum(fs, bno) + numfrags(fs, size) > (u32)fs->fs_frag ||
        bno >= (u32)fs->fs_size) {
        *err = FFS_EINVAL;
        return;
    }
    cg = dtog(fs, bno);
    cgp = ffs_cgget(f, cg, 0, err);
    if (cgp == NULL)
        return;
    map = cg_blksfree(cgp);
    bno = dtogd(fs, bno);
    if (size == (u32)fs->fs_bsize) {
        blkno = fragstoblks(fs, bno);
        if (isblock(fs, map, blkno)) {
            *err = FFS_ECORRUPT;        /* freeing a free block */
            return;
        }
        setblock(fs, map, blkno);
        count_blk(f, cgp, 1);
        count_cyl(f, cgp, bno, 1);
    } else {
        bbase = bno - fragnum(fs, bno);
        frags = numfrags(fs, size);
        for (i = 0; i < frags; i++)
            if (isset(map, bno + i)) {
                *err = FFS_ECORRUPT;    /* freeing a free fragment */
                return;
            }
        ffs_fragacct(f, (int)blkbits(fs, map, bbase), cgp->cg_frsum, -1);
        for (i = 0; i < frags; i++)
            setbit(map, bno + i);
        count_frag(f, cgp, (int)frags);
        ffs_fragacct(f, (int)blkbits(fs, map, bbase), cgp->cg_frsum, 1);
        blkno = fragstoblks(fs, bbase);
        if (isblock(fs, map, blkno)) {
            count_frag(f, cgp, -fs->fs_frag);
            count_blk(f, cgp, 1);
            count_cyl(f, cgp, bbase, 1);
        }
    }
    fs->fs_fmod = 1;
    ffs_cgmod(f, cgp);
}

int
ffs_realloccg(struct ffs *f, u32 bprev, u32 bpref, u32 osize, u32 nsize,
              u32 *bno, int *moved)
{
    struct fs *fs = &f->fs;
    u32 cg, nb, request;

    *bno = 0;
    *moved = 0;
    if (osize == 0 || osize > (u32)fs->fs_bsize || nsize > (u32)fs->fs_bsize ||
        nsize <= osize || fragoff(fs, osize) != 0 || fragoff(fs, nsize) != 0 ||
        bprev == 0 || bprev >= (u32)fs->fs_size)
        return FFS_EINVAL;
    if (freespace(f, fs->fs_minfree) <= 0)
        return FFS_ENOSPC;
    cg = dtog(fs, bprev);
    nb = ffs_fragextend(f, cg, bprev, osize, nsize);
    if (nb) {
        *bno = nb;
        return FFS_OK;
    }
    switch (fs->fs_optim) {
    case 1:                             /* FS_OPTSPACE */
        request = nsize;
        if (fs->fs_cstotal.cs_nffree <
            (i32)((u32)fs->fs_dsize * (u32)fs->fs_minfree / (2U * 100U)))
            fs->fs_optim = 0;           /* back to FS_OPTTIME */
        break;
    default:                            /* FS_OPTTIME: ask for a block */
        request = (u32)fs->fs_bsize;
        if (fs->fs_minfree >= 5 &&
            fs->fs_cstotal.cs_nffree >
            (i32)((u32)fs->fs_dsize * (u32)fs->fs_minfree / (2U * 100U))) {
            fs->fs_optim = 1;
            request = nsize;
        }
        break;
    }
    nb = ffs_hashalloc(f, cg, bpref, request, ffs_alloccg);
    if (nb == 0)
        return FFS_ENOSPC;
    if (request > nsize) {
        int err;

        ffs_blkfree(f, nb + numfrags(fs, nsize), request - nsize, &err);
        if (err)
            return err;
    }
    *bno = nb;
    *moved = 1;                         /* caller copies, then frees bprev */
    return FFS_OK;
}

/* placement hint for the next block of a file (rotdelay == 0 form) */
u32
ffs_blkpref(struct ffs *f, u32 ino, u32 lbn, u32 indx, const i32 *bap)
{
    struct fs *fs = &f->fs;
    u32 cg, startcg, avgbfree;

    if (indx % (u32)fs->fs_maxbpg == 0 || bap[indx - 1] == 0) {
        if (lbn < (u32)(NDADDR + fs->fs_nindir)) {
            cg = ino_to_cg(fs, ino);
            return cgbase(fs, cg) + (u32)fs->fs_frag;
        }
        startcg = (ino_to_cg(fs, ino) + lbn / (u32)fs->fs_maxbpg) %
                  (u32)fs->fs_ncg;
        avgbfree = (u32)fs->fs_cstotal.cs_nbfree / (u32)fs->fs_ncg;
        for (cg = startcg; cg < (u32)fs->fs_ncg; cg++)
            if ((u32)fs_cs(f, cg).cs_nbfree >= avgbfree) {
                fs->fs_cgrotor = (i32)cg;
                return cgbase(fs, cg) + (u32)fs->fs_frag;
            }
        for (cg = 0; cg <= startcg; cg++)
            if ((u32)fs_cs(f, cg).cs_nbfree >= avgbfree) {
                fs->fs_cgrotor = (i32)cg;
                return cgbase(fs, cg) + (u32)fs->fs_frag;
            }
        return 0;
    }
    return (u32)bap[indx - 1] + (u32)fs->fs_frag;
}

/* a group for a new directory: fewest directories among the groups with
** at least the average of free inodes and free blocks */
u32
ffs_dirpref(struct ffs *f)
{
    struct fs *fs = &f->fs;
    i32 avgifree = fs->fs_cstotal.cs_nifree / fs->fs_ncg;
    i32 avgbfree = fs->fs_cstotal.cs_nbfree / fs->fs_ncg;
    i32 minndir = fs->fs_ipg;
    u32 cg, mincg = 0;

    for (cg = 0; cg < (u32)fs->fs_ncg; cg++)
        if (fs_cs(f, cg).cs_ndir < minndir &&
            fs_cs(f, cg).cs_nifree >= avgifree &&
            fs_cs(f, cg).cs_nbfree >= avgbfree) {
            mincg = cg;
            minndir = fs_cs(f, cg).cs_ndir;
        }
    return (u32)fs->fs_ipg * mincg;
}

int
ffs_valloc(struct ffs *f, u32 parent_ino, int isdir, u32 *ino)
{
    struct fs *fs = &f->fs;
    u32 ipref, r;

    *ino = 0;
    if (fs->fs_cstotal.cs_nifree == 0)
        return FFS_ENOSPC;
    ipref = isdir ? ffs_dirpref(f) : parent_ino;
    r = ffs_hashalloc(f, ino_to_cg(fs, ipref), ipref, (u32)isdir,
                      ffs_nodealloccg);
    if (r == 0)
        return FFS_ENOSPC;
    *ino = r;
    return FFS_OK;
}

int
ffs_vfree(struct ffs *f, u32 ino, int isdir)
{
    struct fs *fs = &f->fs;
    struct cg *cgp;
    u32 cg = ino_to_cg(fs, ino);
    int err;
    u8 *map;

    if (ino >= (u32)fs->fs_ipg * (u32)fs->fs_ncg)
        return FFS_EINVAL;
    cgp = ffs_cgget(f, cg, 0, &err);
    if (cgp == NULL)
        return err;
    map = cg_inosused(cgp);
    ino %= (u32)fs->fs_ipg;
    if (isclr(map, ino))
        return FFS_ECORRUPT;            /* freeing a free inode */
    clrbit(map, ino);
    if ((i32)ino < cgp->cg_irotor)
        cgp->cg_irotor = (i32)ino;
    cgp->cg_cs.cs_nifree++;
    fs->fs_cstotal.cs_nifree++;
    fs_cs(f, cg).cs_nifree++;
    if (isdir) {
        cgp->cg_cs.cs_ndir--;
        fs->fs_cstotal.cs_ndir--;
        fs_cs(f, cg).cs_ndir--;
    }
    fs->fs_fmod = 1;
    ffs_cgmod(f, cgp);
    return FFS_OK;
}
