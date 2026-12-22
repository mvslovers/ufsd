/* FFSBAL.C - UFS1 allocation spike: map/allocate a file block, free a file
**
** SPIKE CODE for ufsd#209 question 3. Not production code.
**
** Re-written for measurement after the logic of the 4.4BSD/FreeBSD/NetBSD
** sys/ufs/ffs/ffs_balloc.c and the block-freeing part of ffs_inode.c
** (ffs_truncate to length 0, indirect-block walk in indirtrunc).
**   ffs_balloc    <- ffs_balloc  (direct blocks with fragment growth,
**                                 single/double/triple indirect blocks;
**                                 getlbns folded in)
**   ffs_free_all  <- ffs_truncate(0) + ffs_indirtrunc (iterative, one
**                                 indirect buffer, so no recursion and no
**                                 stack buffer)
** Left out: truncate to a non-zero length, buffer cache, data zeroing of
** fresh data blocks (the caller writes the data), quotas.
**
** Contract: ip->di_size is the size BEFORE the write that needs lbn. The
** caller sets di_size afterwards, as the kernel does.
*/
#include <string.h>
#include "ffs.h"

#define btodb(n) ((i32)((u32)(n) / DEV_BSIZE))

static int
blk_read(struct ffs *f, u32 bno, void *buf, u32 size)
{
    return f->io.read(f->io.arg, fsbtodb(&f->fs, bno), buf, size) ? FFS_EIO : 0;
}

static int
blk_write(struct ffs *f, u32 bno, const void *buf, u32 size)
{
    return f->io.write(f->io.arg, fsbtodb(&f->fs, bno), buf, size) ? FFS_EIO : 0;
}

/* stored size of direct block lbn (a fragment run for a short last block) */
static u32
blksize_of(struct ffs *f, const struct dinode *ip, u32 lbn)
{
    struct fs *fs = &f->fs;

    if (lbn >= NDADDR || ip->di_size_lo >= ((lbn + 1) << fs->fs_bshift))
        return (u32)fs->fs_bsize;
    return fragroundup(fs, blkoff(fs, ip->di_size_lo));
}

/* grow direct block lbn from osize to nsize, moving the data if needed */
static int
grow_direct(struct ffs *f, u32 ino, struct dinode *ip, u32 lbn, u32 osize,
            u32 nsize, u32 *bnp)
{
    struct fs *fs = &f->fs;
    u32 nb, old = (u32)ip->di_db[lbn];
    int moved, rc, err;
    u8 *tmp;

    rc = ffs_realloccg(f, old, ffs_blkpref(f, ino, lbn, lbn, ip->di_db),
                       osize, nsize, &nb, &moved);
    if (rc)
        return rc;
    if (moved) {
        tmp = f->ibuf;                  /* free at this point */
        memset(tmp, 0, (u32)fs->fs_bsize);
        if ((rc = blk_read(f, old, tmp, osize)) != 0)
            return rc;
        if ((rc = blk_write(f, nb, tmp, nsize)) != 0)
            return rc;
        ffs_blkfree(f, old, osize, &err);
        if (err)
            return err;
    }
    ip->di_db[lbn] = (i32)nb;
    ip->di_blocks += btodb(nsize - osize);
    *bnp = nb;
    return FFS_OK;
}

int
ffs_balloc(struct ffs *f, u32 ino, struct dinode *ip, u32 lbn, u32 size,
           u32 *bnp)
{
    struct fs *fs = &f->fs;
    u32 nindir = (u32)fs->fs_nindir, l, idx[3], bsize = (u32)fs->fs_bsize;
    u32 nb, osize, nsize, pref, last, newb;
    u32 newblk[NIADDR + 1], nnew = 0, anch_blk = 0, anch_idx = 0;
    int levels, ibslot, k, rc, fresh, anch_inode = 0;
    i32 *ibp;

    *bnp = 0;
    if (size == 0 || size > bsize || fragoff(fs, size) != 0)
        return FFS_EINVAL;

    /* a short last block grows to a whole block before a later one, whether
    ** that later block is direct or behind an indirect block */
    if (ip->di_size_lo != 0) {
        last = (ip->di_size_lo - 1) >> fs->fs_bshift;
        if (last < NDADDR && last < lbn && ip->di_db[last] != 0) {
            osize = blksize_of(f, ip, last);
            if (osize < bsize) {
                rc = grow_direct(f, ino, ip, last, osize, bsize, &nb);
                if (rc)
                    return rc;
            }
            ip->di_size_lo = (last + 1) << fs->fs_bshift;
        }
    }
    if (lbn < NDADDR) {
        nb = (u32)ip->di_db[lbn];
        if (nb != 0) {
            if (ip->di_size_lo >= ((lbn + 1) << fs->fs_bshift)) {
                *bnp = nb;
                return FFS_OK;
            }
            osize = fragroundup(fs, blkoff(fs, ip->di_size_lo));
            if (size <= osize) {
                *bnp = nb;
                return FFS_OK;
            }
            return grow_direct(f, ino, ip, lbn, osize, size, bnp);
        }
        nsize = (ip->di_size_lo < ((lbn + 1) << fs->fs_bshift))
                    ? fragroundup(fs, size) : bsize;
        rc = ffs_alloc(f, ffs_blkpref(f, ino, lbn, lbn, ip->di_db), nsize,
                       &nb);
        if (rc)
            return rc;
        ip->di_db[lbn] = (i32)nb;
        ip->di_blocks += btodb(nsize);
        *bnp = nb;
        return FFS_OK;
    }

    /* indirect: a whole block, never a fragment */
    if (size != bsize)
        return FFS_EINVAL;
    l = lbn - NDADDR;
    if (l < nindir) {
        levels = 1;
        ibslot = 0;
        idx[0] = l;
    } else {
        l -= nindir;
        if (l < nindir * nindir) {
            levels = 2;
            ibslot = 1;
            idx[0] = l / nindir;
            idx[1] = l % nindir;
        } else {
            l -= nindir * nindir;
            if (l / (nindir * nindir) >= nindir)
                return 27;              /* EFBIG: past triple indirect */
            levels = 3;
            ibslot = 2;
            idx[0] = l / (nindir * nindir);
            idx[1] = (l / nindir) % nindir;
            idx[2] = l % nindir;
        }
    }
    ibp = (i32 *)f->ibuf;
    nb = (u32)ip->di_ib[ibslot];
    fresh = 0;
    for (k = 0; k < levels; k++) {
        if (!fresh && nb != 0 && (rc = blk_read(f, nb, f->ibuf, bsize)) != 0)
            goto fail;
        if (nb == 0) {
            /* the top of the tree is new: take a block, hang it on the inode */
            pref = ffs_blkpref(f, ino, 0, 0, ip->di_ib);
            if ((rc = ffs_alloc(f, pref, bsize, &nb)) != 0)
                goto fail;
            ip->di_ib[ibslot] = (i32)nb;
            ip->di_blocks += btodb(bsize);
            newblk[nnew++] = nb;
            anch_inode = 1;
            memset(f->ibuf, 0, bsize);
            if ((rc = blk_write(f, nb, f->ibuf, bsize)) != 0)
                goto fail;
        }
        fresh = 0;
        newb = (u32)ibp[idx[k]];
        if (newb == 0) {
            /* a pointer in this block is empty: the block below is new */
            pref = ffs_blkpref(f, ino, k == levels - 1 ? lbn : 0, idx[k], ibp);
            if ((rc = ffs_alloc(f, pref, bsize, &newb)) != 0)
                goto fail;
            if (nnew == 0) {            /* first new block: remember where it hangs */
                anch_inode = 0;
                anch_blk = nb;
                anch_idx = idx[k];
            }
            ibp[idx[k]] = (i32)newb;
            ip->di_blocks += btodb(bsize);
            newblk[nnew++] = newb;
            if ((rc = blk_write(f, nb, f->ibuf, bsize)) != 0)
                goto fail;
            if (k != levels - 1) {
                memset(f->ibuf, 0, bsize);
                if ((rc = blk_write(f, newb, f->ibuf, bsize)) != 0)
                    goto fail;
                fresh = 1;
            }
        }
        if (k == levels - 1) {
            *bnp = newb;
            return FFS_OK;
        }
        nb = newb;
    }
    return FFS_ECORRUPT;                /* not reached */

fail:
    /* undo what this call allocated: free the new blocks and cut the first
    ** of them off the inode or the block it hangs on, as the BSD balloc does,
    ** so the file does not keep indirect blocks its size does not reach */
    for (k = 0; k < (int)nnew; k++) {
        int err;

        ffs_blkfree(f, newblk[k], bsize, &err);
        ip->di_blocks -= btodb(bsize);
    }
    if (nnew > 0) {
        if (anch_inode) {
            ip->di_ib[ibslot] = 0;
        } else if (blk_read(f, anch_blk, f->ibuf, bsize) == 0) {
            ibp[anch_idx] = 0;
            (void)blk_write(f, anch_blk, f->ibuf, bsize);
        }
    }
    return rc;
}

/* free every block of an indirect tree of `level` levels (1..3), without
** recursion: one buffer, parents are re-read when a child is finished */
static int
free_tree(struct ffs *f, u32 root, int level)
{
    struct fs *fs = &f->fs;
    u32 blk[3], pos[3], nindir = (u32)fs->fs_nindir, i, bsize = (u32)fs->fs_bsize;
    i32 *ibp = (i32 *)f->ibuf;
    int lvl = 0, rc, err;

    blk[0] = root;
    pos[0] = 0;
    while (lvl >= 0) {
        if ((rc = blk_read(f, blk[lvl], f->ibuf, bsize)) != 0)
            return rc;
        for (i = pos[lvl]; i < nindir && ibp[i] == 0; i++)
            ;
        if (i == nindir) {
            ffs_blkfree(f, blk[lvl], bsize, &err);
            if (err)
                return err;
            lvl--;
            continue;
        }
        pos[lvl] = i + 1;
        if (lvl == level - 1) {
            /* data blocks of this indirect block: free the run in a
            ** loop, the buffer is not touched by ffs_blkfree */
            for (; i < nindir; i++) {
                if (ibp[i] == 0)
                    continue;
                ffs_blkfree(f, (u32)ibp[i], bsize, &err);
                if (err)
                    return err;
            }
            pos[lvl] = nindir;
        } else {
            blk[lvl + 1] = (u32)ibp[i];
            pos[lvl + 1] = 0;
            lvl++;
        }
    }
    return FFS_OK;
}

int
ffs_free_all(struct ffs *f, u32 ino, struct dinode *ip)
{
    struct fs *fs = &f->fs;
    u32 lbn, sz;
    int i, rc, err;

    (void)ino;
    for (i = NIADDR - 1; i >= 0; i--) {
        if (ip->di_ib[i] == 0)
            continue;
        if ((rc = free_tree(f, (u32)ip->di_ib[i], i + 1)) != 0)
            return rc;
        ip->di_ib[i] = 0;
    }
    for (lbn = 0; lbn < NDADDR; lbn++) {
        if (ip->di_db[lbn] == 0)
            continue;
        sz = blksize_of(f, ip, lbn);
        ffs_blkfree(f, (u32)ip->di_db[lbn], sz, &err);
        if (err)
            return err;
        ip->di_db[lbn] = 0;
    }
    ip->di_blocks = 0;
    ip->di_size_lo = 0;
    ip->di_size_hi = 0;
    (void)fs;
    return FFS_OK;
}
