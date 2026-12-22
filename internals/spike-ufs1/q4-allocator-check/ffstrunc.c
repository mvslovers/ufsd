/* FFSTRUNC.C - truncate a file to a length that is not zero
**
** SPIKE CODE for ufsd#230 (step B1). Host only. The spike allocator has only
** ffs_free_all (truncate to zero); the part-3 result lists "truncate to a
** non-zero length" as left out. This is that part, written for the check:
** it shortens a file with the allocator's own ffs_blkfree and I/O, after the
** logic of the 4.4BSD/NetBSD ffs_truncate and ffs_indirtrunc (BSD licence;
** re-written, not copied):
**   - direct blocks past the new end are freed whole;
**   - the last direct block, if it ends inside a block, is cut to the
**     fragments the new length needs and the freed tail fragments go back;
**   - the part of an indirect tree past the new end is freed, a pointer
**     block that becomes empty is freed with it;
**   - the bytes between the new length and the end of the stored run are
**     zeroed, so a later growth does not show old data.
** The indirect walk is recursive (depth three); this is the host check, a
** production version on MVS would iterate like ffs_free_all does.
*/
#include <stdlib.h>
#include <string.h>
#include "ffs.h"

#define btodb(n) ((i32)((u32)(n) / DEV_BSIZE))

static int
rd(struct ffs *f, u32 bno, void *buf, u32 size)
{
    return f->io.read(f->io.arg, fsbtodb(&f->fs, bno), buf, size) ? FFS_EIO : 0;
}

static int
wr(struct ffs *f, u32 bno, const void *buf, u32 size)
{
    return f->io.write(f->io.arg, fsbtodb(&f->fs, bno), buf, size) ? FFS_EIO : 0;
}

static u32
span(u32 nindir, int level)
{
    u32 s = 1;

    while (level-- > 1)
        s *= nindir;
    return s;
}

/* free the data blocks of the tree at blk (level 1..3) from block number
** `keep` on, `keep` counted in data blocks within this tree; keep == 0 frees
** the tree including blk. */
static int
indtrunc(struct ffs *f, struct dinode *ip, u32 blk, int level, u32 keep)
{
    struct fs *fs = &f->fs;
    u32 ni = (u32)fs->fs_nindir, bs = (u32)fs->fs_bsize, sp = span(ni, level);
    u32 i, first;
    i32 *p;
    int rc = 0, err, changed = 0;

    p = (i32 *)malloc(bs);
    if (p == NULL)
        return FFS_ENOMEM;
    if ((rc = rd(f, blk, p, bs)) != 0) {
        free(p);
        return rc;
    }
    first = keep / sp;                  /* entries kept whole */
    for (i = ni; i-- > first + (keep % sp ? 1U : 0U);) {
        if (p[i] == 0)
            continue;
        if (level > 1)
            rc = indtrunc(f, ip, (u32)p[i], level - 1, 0);
        else {
            ffs_blkfree(f, (u32)p[i], bs, &err);
            rc = err;
            ip->di_blocks -= btodb(bs);
        }
        if (rc)
            break;
        p[i] = 0;
        changed = 1;
    }
    if (rc == 0 && level > 1 && keep % sp != 0 && p[first] != 0)
        rc = indtrunc(f, ip, (u32)p[first], level - 1, keep % sp);
    if (rc == 0 && keep == 0) {
        ffs_blkfree(f, blk, bs, &err);
        rc = err;
        ip->di_blocks -= btodb(bs);
    } else if (rc == 0 && changed) {
        rc = wr(f, blk, p, bs);
    }
    free(p);
    return rc;
}

/* stored size of direct block lbn for a file of `size` bytes */
static u32
stored(const struct fs *fs, u32 size, u32 lbn)
{
    if (lbn >= NDADDR || size >= ((lbn + 1) << fs->fs_bshift))
        return (u32)fs->fs_bsize;
    return fragroundup(fs, blkoff(fs, size));
}

/* the data block of logical block lbn (any level), or 0 */
static u32
lbn_to_blk(struct ffs *f, const struct dinode *ip, u32 lbn)
{
    struct fs *fs = &f->fs;
    u32 ni = (u32)fs->fs_nindir, l, nb, idx[3], k, lv;
    i32 *ib;

    if (lbn < NDADDR)
        return (u32)ip->di_db[lbn];
    l = lbn - NDADDR;
    if (l < ni) {
        lv = 1; nb = (u32)ip->di_ib[0]; idx[0] = l;
    } else if ((l -= ni) < ni * ni) {
        lv = 2; nb = (u32)ip->di_ib[1]; idx[0] = l / ni; idx[1] = l % ni;
    } else {
        l -= ni * ni;
        lv = 3; nb = (u32)ip->di_ib[2];
        idx[0] = l / (ni * ni); idx[1] = (l / ni) % ni; idx[2] = l % ni;
    }
    ib = (i32 *)f->ibuf;
    for (k = 0; k < lv && nb != 0; k++) {
        if (rd(f, nb, ib, (u32)fs->fs_bsize) != 0)
            return 0;
        nb = (u32)ib[idx[k]];
    }
    return nb;
}

int
ffs_truncate(struct ffs *f, u32 ino, struct dinode *ip, u32 length)
{
    struct fs *fs = &f->fs;
    u32 ni = (u32)fs->fs_nindir, bs = (u32)fs->fs_bsize;
    u32 oldsize = ip->di_size_lo, keepblks, lbn, base, tree, tsp, k;
    u32 oldspace, newspace, nb, run;
    int rc, err;
    u8 *buf;

    if (length == 0 && oldsize == 0)
        return FFS_OK;
    if (length >= oldsize)
        return FFS_EINVAL;              /* only shortens */
    if (length == 0)
        return ffs_free_all(f, ino, ip);

    keepblks = howmany(length, bs);     /* logical blocks that stay */

    /* indirect trees, highest first */
    base = NDADDR;
    for (tree = 0; tree < NIADDR; tree++) {
        tsp = span(ni, (int)tree + 2);   /* data blocks under this root */
        if (ip->di_ib[tree] != 0 && keepblks < base + tsp) {
            k = keepblks > base ? keepblks - base : 0;
            if ((rc = indtrunc(f, ip, (u32)ip->di_ib[tree], (int)tree + 1,
                               k)) != 0)
                return rc;
            if (k == 0)
                ip->di_ib[tree] = 0;
        }
        base += tsp;
    }
    /* direct blocks past the end */
    for (lbn = NDADDR; lbn-- > keepblks;) {
        if (ip->di_db[lbn] == 0)
            continue;
        ffs_blkfree(f, (u32)ip->di_db[lbn], stored(fs, oldsize, lbn), &err);
        if (err)
            return err;
        ip->di_blocks -= btodb(stored(fs, oldsize, lbn));
        ip->di_db[lbn] = 0;
    }
    /* the last block that stays: zero its tail, give back fragments */
    lbn = keepblks - 1;
    nb = lbn_to_blk(f, ip, lbn);
    if (nb != 0) {
        if (lbn < NDADDR) {
            oldspace = stored(fs, oldsize, lbn);
            newspace = (length >= ((lbn + 1) << fs->fs_bshift))
                           ? bs : fragroundup(fs, blkoff(fs, length));
        } else {
            oldspace = newspace = bs;
        }
        run = oldspace;
        buf = (u8 *)calloc(1, bs);
        if (buf == NULL)
            return FFS_ENOMEM;
        if ((rc = rd(f, nb, buf, run)) == 0) {
            if (blkoff(fs, length) != 0)
                memset(buf + blkoff(fs, length), 0,
                       run - blkoff(fs, length));
            rc = wr(f, nb, buf, run);
        }
        free(buf);
        if (rc)
            return rc;
        if (oldspace > newspace) {
            ffs_blkfree(f, nb + numfrags(fs, newspace), oldspace - newspace,
                        &err);
            if (err)
                return err;
            ip->di_blocks -= btodb(oldspace - newspace);
        }
    }
    ip->di_size_lo = length;
    return FFS_OK;
}
