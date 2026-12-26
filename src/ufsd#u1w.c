/* UFSD#U1W.C - format 2: writing an inode, the block map and file data
**
** Plan 2.0, step B.  The block map follows the 4.4BSD Fast File System
** (McKusick, Joy, Leffler, Fabry; the sys/ufs/ffs sources of 4.4BSD, FreeBSD
** and NetBSD, BSD licence): ffs_balloc.c and ffs_inode.c (ffs_truncate,
** ffs_indirtrunc).  A rewrite for this server, not a copy.
**
** ufsd_f2_ino_write       an inode, read-modify-write         (UFSD@U1W)
** ufsd_f2_ino_alloc       take an inode                       (UFSD@U1C)
** ufsd_f2_ino_free        zero an inode and give it back      (UFSD@U1Z)
** ufsd_f2_ino_release     the end of an inode                 (UFSD@U12)
** ufsd_f2_balloc          room for a block of a file          (UFSD@U1O)
** ufsd_f2_bmap_free_from  free every block from a block on    (UFSD@U1X)
** ufsd_f2_bmap_free_all   free the whole block map            (UFSD@U1Y)
** ufsd_f2_trunc           set the size of a file              (UFSD@U1T)
** ufsd_f2_file_write      write bytes at a position           (UFSD@U1V)
** ufsd_f2_run_write       bytes into a run of fragments       (UFSD@U1H)
** ufsd_f2_data_write      a whole block                       (UFSD@U1D)
** ufsd_f2_sync            counters, summaries, records        (UFSD@U1G)
** ufsd_f2_close           sync, then mark the mount clean     (UFSD@U10)
** ufsd_f2_abort           the abend path: never clean         (UFSD@U18)
** ufsd_f2_attach          the storage a read/write mount needs (UFSD@U11)
**
** The contract of ufsd_f2_balloc, which the check of #230 found missing from
** the spike: it gives the caller a place for the bytes up to `size` of block
** lbn.  What it adds to the file reads as zeros, except a whole block it
** allocated new (*fresh = 1): that one holds whatever its last owner left and
** the caller writes all of it.  dino->filesize is the size before the write;
** the caller sets it after each block.  The one change balloc makes to it is
** the one BSD makes: a short last block grows to a whole block before a later
** block, and the size becomes the end of that block.  dino->addr carries the
** pointers, and addr[F2_ADDR_BLOCKS] the 512-byte units the file owns.  The
** caller writes the inode, also after "no space" in the middle of a write.
** The one exception is a short last block that moves to a new run: balloc
** writes the groups and the inode before it frees the old run (#480), so
** that no inode on the disk names a free fragment.  A failed call leaves the
** inode as it was, except when that move failed with the inode already in the
** block buffer: then the inode names the new run, and the old one stays
** allocated until fsck_ffs gets it back.
**
** The recursion of the indirect blocks is three deep at most (ind_free), one
** frame of about 80 bytes each.  Storage: the one indirect buffer of all
** mounts (ufsdcg.h), a block buffer of the caller.  No writable static: this
** is part of the AC(1) module UFSD.
*/

#include "ufsd.h"
#include "ufsdf2.h"
#include <string.h>
#include <stdlib.h>

#define NDADDR  UFSD_F2_NDADDR

static inline unsigned
ptr_get(const unsigned char *ib, unsigned i)
{ return f2_get32(ib + 4U * i); }

static inline void
ptr_put(unsigned char *ib, unsigned i, unsigned v)
{ f2_put32(ib + 4U * i, v); }

/* ============================================================
** Times
**
** UFSD_DINODE keeps a time as seconds and microseconds (what a format 2 read
** gives, and what a format 1 inode may hold) or as milliseconds since 1970 in
** 64 bits (what ufsd_stamp writes): v1.useconds below a million tells the two
** apart.  The disk holds seconds and nanoseconds.  The 64-bit value is
** divided by 1000 here in 16-bit digits so that no 64-bit arithmetic of the
** C library is needed; its two words are in storage order of the machine.
** ============================================================ */
static void __attribute__((noinline))
f2_ms_split(const UFSTIMEV *t, unsigned *sec, unsigned *msec)
{
    unsigned char b[8];
    unsigned      probe = 1U;
    unsigned      i;
    unsigned      cur;
    unsigned      rem = 0U;
    unsigned      q   = 0U;

    memcpy(b, &t->v2, 8);
    if (*(unsigned char *)&probe == 1U) {       /* little endian host: flip */
        unsigned char x;
        for (i = 0U; i < 4U; i++) { x = b[i]; b[i] = b[7U - i]; b[7U - i] = x; }
    }
    for (i = 0U; i < 8U; i += 2U) {
        cur = rem * 65536U + (((unsigned)b[i] << 8) | b[i + 1U]);
        q   = (q << 16) | (cur / 1000U);        /* only the low word is kept */
        rem = cur % 1000U;
    }
    *sec  = q;
    *msec = rem;
}

static void __attribute__((noinline))
f2_time_put(unsigned char *p, const UFSTIMEV *t)
{
    unsigned sec;
    unsigned nsec;

    if (t->v1.useconds < 1000000U) {
        sec  = t->v1.seconds;
        nsec = t->v1.useconds * 1000U;
    } else {
        f2_ms_split(t, &sec, &nsec);
        nsec *= 1000000U;
    }
    f2_put32(p, sec);
    f2_put32(p + 4U, nsec);
}

/* An owner or group of digits only is the uid or gid; anything else leaves
** what the disk has (plan 2.0 C.4 maps names, step C). */
static int
f2_id_parse(const char *s, unsigned *out)
{
    unsigned n = 0U;
    unsigned v = 0U;

    while (s[n] >= '0' && s[n] <= '9' && n < 9U) v = v * 10U + (unsigned)(s[n++] - '0');
    if (n == 0U || s[n] != '\0') return 0;
    *out = v;
    return 1;
}

/* ============================================================
** ufsd_f2_ino_write
**
** The inode is read, the fields UFSD_DINODE holds are put into it, and the
** 128 bytes go back through the block buffer; what UFSD_DINODE cannot hold
** (generation, flags, a uid or gid that is not a number) stays as it was.  A
** mode of 0 is the end of an inode: it is zeroed, and keeps its generation
** plus one, as a deleted inode must be zero for fsck_ffs.
** ============================================================ */
int
ufsd_f2_ino_write(UFSD_DISK *disk, unsigned ino, const UFSD_DINODE *in)
{
    const UFSD_F2 *f = disk->f2;
    unsigned char *buf;
    unsigned char *di;
    unsigned       rec;
    unsigned       off;
    unsigned       i;
    unsigned       id;
    int            rc;

    if (!f || ino == 0U || ino / f->ipg >= f->ncg) return UFSD_RC_IO;
    f2_ino_at(f, F2_BSZ, ino, &rec, &off);
    buf = (unsigned char *)f2_workbuf(disk, F2_BSZ);
    if (!buf) return UFSD_RC_IO;
    if (off + DI_INODE_SIZE > F2_BSZ
        || ufsd_bc_read(disk, rec, buf) != UFSD_RC_OK) {
        free(buf);
        return UFSD_RC_IO;
    }
    di = buf + off;

    if (in->mode == 0U) {
        id = f2_get32(di + DI_GEN) + 1U;
        memset(di, 0, DI_INODE_SIZE);
        f2_put32(di + DI_GEN, id);
    } else {
        f2_put16(di + DI_MODE, in->mode);
        f2_put16(di + DI_NLINK, in->nlink);
        f2_put32(di + DI_SIZE_HI, 0U);
        f2_put32(di + DI_SIZE_LO, in->filesize);
        f2_time_put(di + DI_ATIME, &in->atime);
        f2_time_put(di + DI_MTIME, &in->mtime);
        f2_time_put(di + DI_CTIME, &in->ctime);
        if ((in->mode & UFSD_IFMT) == UFSD_IFLNK && in->filesize < f->symlen) {
            memcpy(di + DI_DB, in->addr, F2_FASTLINK);
        } else {
            for (i = 0U; i < F2_NADDR; i++)
                f2_put32(di + DI_DB + 4U * i, in->addr[i]);
        }
        f2_put32(di + DI_BLOCKS, in->addr[F2_ADDR_BLOCKS]);
        if (f2_id_parse(in->owner, &id)) f2_put32(di + DI_UID, id);
        if (f2_id_parse(in->group, &id)) f2_put32(di + DI_GID, id);
        f2_put32(di + DI_CODEPAGE, in->codepage);
    }
    rc = ufsd_bc_update(disk, rec, off, di, DI_INODE_SIZE, 0);
    free(buf);
    return rc == UFSD_RC_OK ? UFSD_RC_OK : UFSD_RC_IO;
}

/* ============================================================
** Inodes: take one, give one back
** ============================================================ */
int
ufsd_f2_ino_alloc(UFSD_DISK *disk, unsigned parent, int isdir, unsigned *ino)
{
    return ufsd_f2a_ialloc(disk, parent, isdir, ino);
}

/* The inode on disk is zeroed first (its generation goes up by one), then the
** bit goes, so that a failure between the two leaves a free-looking inode
** that is still marked used, which fsck_ffs repairs, and never one that is
** marked free and not zero. */
int
ufsd_f2_ino_free(UFSD_DISK *disk, unsigned ino, int isdir)
{
    UFSD_DINODE zero;
    int         rc;

    memset(&zero, 0, sizeof zero);
    rc = ufsd_f2_ino_write(disk, ino, &zero);
    if (rc != UFSD_RC_OK) return rc;
    return ufsd_f2a_ifree(disk, ino, isdir);
}

/* ============================================================
** Writing into the fragments of a run
** ============================================================ */
int
ufsd_f2_run_write(UFSD_DISK *disk, unsigned frag, unsigned off,
                  const void *data, unsigned len)
{
    const UFSD_F2 *f = disk->f2;
    unsigned       o;

    o = (F2_FOFF(f, frag) << f->fshift) + off;
    if (o > F2_BSZ || len > F2_BSZ - o)
        return UFSD_RC_IO;
    return ufsd_bc_update(disk, F2_FBLK(f, frag), o, data, len, 0)
           == UFSD_RC_OK ? UFSD_RC_OK : UFSD_RC_IO;
}

/* A whole block, at a fragment address that starts one. */
int
ufsd_f2_data_write(UFSD_DISK *disk, unsigned frag, void *blk)
{
    const UFSD_F2 *f = disk->f2;

    if (F2_FOFF(f, frag) != 0U) return UFSD_RC_IO;
    return ufsd_bc_write(disk, F2_FBLK(f, frag), blk) == UFSD_RC_OK
           ? UFSD_RC_OK : UFSD_RC_IO;
}

/* len zero bytes at off of the run at fragment address frag. */
static int
f2_run_zero(UFSD_DISK *disk, unsigned frag, unsigned off, unsigned len)
{
    unsigned char *z = (unsigned char *)ufsd_cg_dibuf(disk);

    if (!z || len > F2_BSZ) return UFSD_RC_IO;
    memset(z, 0, len);
    return ufsd_f2_run_write(disk, frag, off, z, len);
}

/* A whole block, zeroed (a new block that nobody writes all of). */
static int
f2_zero_block(UFSD_DISK *disk, unsigned frag)
{
    unsigned char *z = (unsigned char *)ufsd_cg_dibuf(disk);

    if (!z) return UFSD_RC_IO;
    memset(z, 0, F2_BSZ);
    return ufsd_f2_data_write(disk, frag, z);
}

/* ============================================================
** Growing the last block (BSD ffs_realloccg, ffs_balloc)
**
** Direct block lbn, which holds osize bytes of a run, gets nsize bytes: in
** place when the fragments behind it are free, else in a new run to which
** the data is copied and from which the old run is freed.  What the run
** gained reads as zeros.
** ============================================================ */

/* The data of the run has been copied to the new run nb.  The old run is free
** only when the disk says so no longer: the groups with the new run taken,
** the copied data, then the inode that names it (#480).  *named says that the
** inode names nb, in the block buffer at least: from then on neither run may
** be given back unless everything went through.  The size in the inode is
** still the old one, and so is the block count: the inode that goes out here
** claims as many fragments as it did before. */
static int
bal_move(UFSD_DISK *disk, unsigned ino, UFSD_DINODE *dino, unsigned lbn,
         unsigned nb, int *named)
{
    unsigned old = dino->addr[lbn];
    int      rc;

    if (ufsd_cg_flush(disk) != UFSD_RC_OK
        || ufsd_bc_flush(disk) != UFSD_RC_OK)
        return UFSD_RC_IO;
    dino->addr[lbn] = nb;
    rc = ufsd_f2_ino_write(disk, ino, dino);
    if (rc != UFSD_RC_OK) {
        dino->addr[lbn] = old;
        return rc;
    }
    *named = 1;
    return ufsd_bc_flush(disk) == UFSD_RC_OK ? UFSD_RC_OK : UFSD_RC_IO;
}

static int
bal_grow(UFSD_DISK *disk, unsigned ino, UFSD_DINODE *dino, unsigned lbn,
         unsigned osize, unsigned nsize)
{
    const UFSD_F2 *f = disk->f2;
    unsigned       old = dino->addr[lbn];
    unsigned       nb;
    unsigned       pref;
    unsigned char *tmp;
    int            moved;
    int            named = 0;
    int            rc;

    pref = ufsd_f2a_pref(disk, ino, lbn, lbn, lbn ? dino->addr[lbn - 1U] : 0U);
    rc = ufsd_f2a_realloc(disk, old, pref, osize, nsize, &nb, &moved);
    if (rc != UFSD_RC_OK) return rc;

    if (moved) {
        tmp = (unsigned char *)ufsd_cg_dibuf(disk);
        if (!tmp) return UFSD_RC_IO;
        if (ufsd_bc_read(disk, F2_FBLK(f, old), tmp) != UFSD_RC_OK) {
            (void)ufsd_f2a_free(disk, nb, nsize);
            return UFSD_RC_IO;
        }
        rc = ufsd_f2_run_write(disk, nb, 0,
                               tmp + (F2_FOFF(f, old) << f->fshift), osize);
        if (rc == UFSD_RC_OK) rc = f2_run_zero(disk, nb, osize, nsize - osize);
        if (rc == UFSD_RC_OK) rc = bal_move(disk, ino, dino, lbn, nb, &named);
        if (rc != UFSD_RC_OK && !named) {
            (void)ufsd_f2a_free(disk, nb, nsize);
            return rc;
        }
    } else {
        rc = f2_run_zero(disk, nb, osize, nsize - osize);
        if (rc != UFSD_RC_OK) return rc;
        dino->addr[lbn] = nb;
    }
    dino->addr[F2_ADDR_BLOCKS] += (nsize - osize) / 512U;
    if (moved && rc == UFSD_RC_OK) rc = ufsd_f2a_free(disk, old, osize);
    return rc;
}

/* A short last block (direct, a run of fragments) grows to a whole block
** before a block after it is used, and the size becomes the end of it. */
static int
bal_last(UFSD_DISK *disk, unsigned ino, UFSD_DINODE *dino, unsigned lbn)
{
    const UFSD_F2 *f = disk->f2;
    unsigned       bsz = F2_BSZ;
    unsigned       last;
    unsigned       osize;
    int            rc;

    if (dino->filesize == 0U) return UFSD_RC_OK;
    last = (dino->filesize - 1U) / bsz;
    if (last >= NDADDR || last >= lbn || dino->addr[last] == 0U)
        return UFSD_RC_OK;
    osize = f2_blksize(f, bsz, dino->filesize, last);
    if (osize < bsz) {
        rc = bal_grow(disk, ino, dino, last, osize, bsz);
        if (rc != UFSD_RC_OK) return rc;
    }
    dino->filesize = (last + 1U) * bsz;
    return UFSD_RC_OK;
}

/* A direct block: exists (maybe to grow) or is new. */
static int
bal_direct(UFSD_DISK *disk, unsigned ino, UFSD_DINODE *dino, unsigned lbn,
           unsigned size, unsigned *phys, int *fresh)
{
    const UFSD_F2 *f = disk->f2;
    unsigned       bsz = F2_BSZ;
    unsigned       nb = dino->addr[lbn];
    unsigned       osize;
    unsigned       nsize;
    int            rc;

    if (nb != 0U) {
        if (dino->filesize <= lbn * bsz) return UFSD_RC_CORRUPT;
        osize = f2_blksize(f, bsz, dino->filesize, lbn);
        *phys = nb;
        if (size <= osize) return UFSD_RC_OK;
        rc = bal_grow(disk, ino, dino, lbn, osize, size);
        *phys = dino->addr[lbn];                /* it may have moved */
        return rc;
    }
    nsize = (dino->filesize < (lbn + 1U) * bsz) ? size : bsz;
    rc = ufsd_f2a_alloc(disk, ufsd_f2a_pref(disk, ino, lbn, lbn,
                        lbn ? dino->addr[lbn - 1U] : 0U), nsize, &nb);
    if (rc != UFSD_RC_OK) return rc;
    if (nsize < bsz) {
        rc = f2_run_zero(disk, nb, 0, nsize);
        if (rc != UFSD_RC_OK) {
            (void)ufsd_f2a_free(disk, nb, nsize);
            return rc;
        }
    } else {
        *fresh = 1;
    }
    dino->addr[lbn] = nb;
    dino->addr[F2_ADDR_BLOCKS] += nsize / 512U;
    *phys = nb;
    return UFSD_RC_OK;
}

/* ============================================================
** The indirect part of ufsd_f2_balloc
**
** The path from the inode to block lbn is up to three indirect blocks.  Each
** block the call allocates is noted; on an error they are freed again and
** the first of them is cut off the inode or the block it hangs on, so that a
** failed call leaves no indirect block that the file's size does not reach.
** ============================================================ */
#define BAL_NEWMAX  4U      /* the top of the tree and three levels below it at most */

typedef struct bal_undo {
    unsigned newblk[BAL_NEWMAX];
    unsigned nnew;
    unsigned anch_blk;      /* the indirect block the first new block hangs on */
    unsigned anch_idx;
    int      anch_inode;    /* ... or the inode, slot */
    unsigned slot;
} BAL_UNDO;

static void
bal_undo(UFSD_DISK *disk, UFSD_DINODE *dino, BAL_UNDO *u, unsigned char *ib)
{
    const UFSD_F2 *f = disk->f2;
    unsigned       bsz = F2_BSZ;
    unsigned       k;

    for (k = 0U; k < u->nnew; k++) {
        (void)ufsd_f2a_free(disk, u->newblk[k], bsz);
        dino->addr[F2_ADDR_BLOCKS] -= bsz / 512U;
    }
    if (u->nnew == 0U) return;
    if (u->anch_inode) {
        dino->addr[NDADDR + u->slot] = 0U;
    } else if (ufsd_bc_read(disk, F2_FBLK(f, u->anch_blk), ib) == UFSD_RC_OK) {
        ptr_put(ib, u->anch_idx, 0U);
        (void)ufsd_bc_write(disk, F2_FBLK(f, u->anch_blk), ib);
    }
}

/* Where block lbn (>= NDADDR) is in the tree: the number of levels, the slot
** of the root in the inode, and the index at each level.  0: past the tree. */
static unsigned
bal_path(unsigned lbn, unsigned *slot, unsigned *idx)
{
    const unsigned n = F2_BSZ / 4U;         /* pointers in an indirect block */
    unsigned l = lbn - NDADDR;

    if (l < n) {
        *slot = 0U; idx[0] = l;
        return 1U;
    }
    l -= n;
    if (l / n < n) {
        *slot = 1U; idx[0] = l / n; idx[1] = l % n;
        return 2U;
    }
    l -= n * n;
    if (l / n / n >= n) return 0U;
    *slot = 2U; idx[0] = l / n / n; idx[1] = (l / n) % n; idx[2] = l % n;
    return 3U;
}

/* Allocate a whole block, enter it in the node at ib (block nb) at index ix,
** write the node, and note it for the undo. */
static int
bal_enter(UFSD_DISK *disk, unsigned ino, UFSD_DINODE *dino, BAL_UNDO *u,
          unsigned char *ib, unsigned nb, unsigned ix, unsigned lbn,
          unsigned *out)
{
    const UFSD_F2 *f = disk->f2;
    unsigned       bsz = F2_BSZ;
    unsigned       newb;
    int            rc;

    rc = ufsd_f2a_alloc(disk, ufsd_f2a_pref(disk, ino, lbn, ix,
                        ix ? ptr_get(ib, ix - 1U) : 0U), bsz, &newb);
    if (rc != UFSD_RC_OK) return rc;
    if (u->nnew == 0U) {
        u->anch_inode = 0;
        u->anch_blk   = nb;
        u->anch_idx   = ix;
    }
    ptr_put(ib, ix, newb);
    dino->addr[F2_ADDR_BLOCKS] += bsz / 512U;
    if (u->nnew >= BAL_NEWMAX) return UFSD_RC_CORRUPT;
    u->newblk[u->nnew++] = newb;
    rc = ufsd_bc_write(disk, F2_FBLK(f, nb), ib);
    *out = newb;
    return rc == UFSD_RC_OK ? UFSD_RC_OK : UFSD_RC_IO;
}

static int
bal_ind_walk(UFSD_DISK *disk, unsigned ino, UFSD_DINODE *dino, BAL_UNDO *u,
             unsigned levels, const unsigned *idx, unsigned lbn,
             unsigned *phys, int *fresh)
{
    const UFSD_F2 *f = disk->f2;
    unsigned       bsz = F2_BSZ;
    unsigned char *ib = (unsigned char *)ufsd_cg_dibuf(disk);
    unsigned       nb = dino->addr[NDADDR + u->slot];
    unsigned       newb;
    unsigned       k;
    int            loaded = 0;
    int            rc;

    if (!ib) return UFSD_RC_IO;
    for (k = 0U; k < levels; k++) {
        if (nb == 0U) {                         /* the top of the tree is new */
            rc = ufsd_f2a_alloc(disk, ufsd_f2a_pref(disk, ino, 0U, 0U, 0U),
                                bsz, &nb);
            if (rc != UFSD_RC_OK) return rc;
            dino->addr[NDADDR + u->slot] = nb;
            dino->addr[F2_ADDR_BLOCKS] += bsz / 512U;
            if (u->nnew >= BAL_NEWMAX) return UFSD_RC_CORRUPT;
            u->newblk[u->nnew++] = nb;
            u->anch_inode = 1;
            memset(ib, 0, bsz);
            loaded = 1;
            if (ufsd_bc_write(disk, F2_FBLK(f, nb), ib) != UFSD_RC_OK)
                return UFSD_RC_IO;
        } else if (!loaded) {
            if (ufsd_bc_read(disk, F2_FBLK(f, nb), ib) != UFSD_RC_OK)
                return UFSD_RC_IO;
        }
        loaded = 0;
        newb = ptr_get(ib, idx[k]);
        if (newb == 0U) {
            rc = bal_enter(disk, ino, dino, u, ib, nb, idx[k],
                           k == levels - 1U ? lbn : 0U, &newb);
            if (rc != UFSD_RC_OK) return rc;
            if (k == levels - 1U) {
                *fresh = 1;
            } else {
                memset(ib, 0, bsz);
                if (ufsd_bc_write(disk, F2_FBLK(f, newb), ib) != UFSD_RC_OK)
                    return UFSD_RC_IO;
                loaded = 1;
            }
        }
        if (k == levels - 1U) {
            *phys = newb;
            return UFSD_RC_OK;
        }
        nb = newb;
    }
    return UFSD_RC_CORRUPT;
}

static int
bal_indirect(UFSD_DISK *disk, unsigned ino, UFSD_DINODE *dino, unsigned lbn,
             unsigned *phys, int *fresh)
{
    BAL_UNDO u;
    unsigned idx[3];
    unsigned levels;
    int      rc;

    memset(&u, 0, sizeof u);
    levels = bal_path(lbn, &u.slot, idx);
    if (levels == 0U) return UFSD_RC_NOSPACE;
    rc = bal_ind_walk(disk, ino, dino, &u, levels, idx, lbn, phys, fresh);
    if (rc != UFSD_RC_OK) {
        *fresh = 0;
        bal_undo(disk, dino, &u, (unsigned char *)ufsd_cg_dibuf(disk));
    }
    return rc;
}

/* ============================================================
** ufsd_f2_balloc
** ============================================================ */
int
ufsd_f2_balloc(UFSD_DISK *disk, unsigned ino, UFSD_DINODE *dino,
               unsigned lbn, unsigned size, unsigned *phys, int *fresh)
{
    const UFSD_F2 *f = disk->f2;
    unsigned       bsz = F2_BSZ;
    int            rc;

    *phys  = 0U;
    *fresh = 0;
    if (size == 0U || size > bsz) return UFSD_RC_INVALID;
    size = F2_FSROUND(f, size);

    rc = bal_last(disk, ino, dino, lbn);
    if (rc != UFSD_RC_OK) return rc;
    if (lbn < NDADDR)
        return bal_direct(disk, ino, dino, lbn, size, phys, fresh);
    return bal_indirect(disk, ino, dino, lbn, phys, fresh);
}

/* ============================================================
** Freeing blocks (BSD ffs_truncate, ffs_indirtrunc)
**
** ind_free frees every block of the indirect tree at blk, `level` levels
** deep (1: it points to data), whose relative block number is `first` or
** more; with first 0 the whole tree, which the caller then frees itself.  A
** block it frees is counted off *blocks.  The one indirect buffer holds one
** node at a time, so a node is read again after each child.  *empty is 1
** when no pointer is left in the node.  Depth three at most.
** ============================================================ */
static int
ind_free(UFSD_DISK *disk, unsigned blk, unsigned level, unsigned first,
         unsigned *blocks, int *empty)
{
    const UFSD_F2 *f = disk->f2;
    unsigned       bsz = F2_BSZ;
    unsigned       n = bsz / 4U;
    unsigned char *ib = (unsigned char *)ufsd_cg_dibuf(disk);
    unsigned       span = 1U;
    unsigned       i;
    unsigned       p;
    unsigned       sub;
    int            ch = 0;
    int            sub_empty;
    int            rc;

    for (i = 1U; i < level; i++) span *= n;
    *empty = 0;
    if (!ib || ufsd_bc_read(disk, F2_FBLK(f, blk), ib) != UFSD_RC_OK)
        return UFSD_RC_IO;
    for (i = 0U; i < n; i++) {
        p = ptr_get(ib, i);
        if (p == 0U || (i + 1U) * span <= first) continue;
        sub = (i * span >= first) ? 0U : first - i * span;
        if (level > 1U) {
            rc = ind_free(disk, p, level - 1U, sub, blocks, &sub_empty);
            if (rc != UFSD_RC_OK) return rc;
            if (ufsd_bc_read(disk, F2_FBLK(f, blk), ib) != UFSD_RC_OK)
                return UFSD_RC_IO;
            if (!sub_empty) continue;
        }
        rc = ufsd_f2a_free(disk, p, bsz);
        if (rc != UFSD_RC_OK) return rc;
        *blocks -= bsz / 512U;
        ptr_put(ib, i, 0U);
        ch = 1;
        /* The node is read again after the next child, so the zeroed
        ** pointer must be on disk by then. */
        if (level > 1U
            && ufsd_bc_write(disk, F2_FBLK(f, blk), ib) != UFSD_RC_OK)
            return UFSD_RC_IO;
    }
    for (i = 0U; i < n && ptr_get(ib, i) == 0U; i++) ;
    *empty = (i == n);
    if (ch && first != 0U && !*empty
        && ufsd_bc_write(disk, F2_FBLK(f, blk), ib) != UFSD_RC_OK)
        return UFSD_RC_IO;
    return UFSD_RC_OK;
}

/* One root of the tree (slot 0, 1, 2 of the inode) whose first block is
** lbn0: free what lies at first or later. */
static int
free_root(UFSD_DISK *disk, UFSD_DINODE *dino, unsigned slot, unsigned lbn0,
          unsigned span, unsigned first)
{
    unsigned bsz = F2_BSZ;
    unsigned root = dino->addr[NDADDR + slot];
    unsigned rel;
    int      empty;
    int      rc;

    if (root == 0U || first >= lbn0 + span) return UFSD_RC_OK;
    rel = first > lbn0 ? first - lbn0 : 0U;
    rc = ind_free(disk, root, slot + 1U, rel,
                  &dino->addr[F2_ADDR_BLOCKS], &empty);
    if (rc != UFSD_RC_OK) return rc;
    if (!empty) return UFSD_RC_OK;
    rc = ufsd_f2a_free(disk, root, bsz);
    if (rc != UFSD_RC_OK) return rc;
    dino->addr[NDADDR + slot] = 0U;
    dino->addr[F2_ADDR_BLOCKS] -= bsz / 512U;
    return UFSD_RC_OK;
}

/* ============================================================
** ufsd_f2_bmap_free_from
**
** Free every block of the file from logical block first on: the indirect
** trees from the highest down, then the direct blocks (a short last one is
** a run of fragments, sized from dino->filesize, the size before the cut).
** The pointers freed are zero in *dino; the caller writes the inode.  A
** short last block that stays is the caller's: ufsd_f2_trunc.
** ============================================================ */
int
ufsd_f2_bmap_free_from(UFSD_DISK *disk, UFSD_DINODE *dino, unsigned first)
{
    const UFSD_F2 *f = disk->f2;
    unsigned       bsz = F2_BSZ;
    unsigned       n = bsz / 4U;
    unsigned       lbn;
    unsigned       size;
    int            rc;

    if ((dino->mode & UFSD_IFMT) == UFSD_IFLNK && dino->filesize < f->symlen) {
        if (first == 0U) memset(dino->addr, 0, F2_NADDR * sizeof dino->addr[0]);
        return UFSD_RC_OK;
    }
    rc = free_root(disk, dino, 2U, NDADDR + n + n * n, n * n * n, first);
    if (rc == UFSD_RC_OK) rc = free_root(disk, dino, 1U, NDADDR + n, n * n, first);
    if (rc == UFSD_RC_OK) rc = free_root(disk, dino, 0U, NDADDR, n, first);
    for (lbn = NDADDR; rc == UFSD_RC_OK && lbn > first; ) {
        lbn--;
        if (dino->addr[lbn] == 0U) continue;
        size = f2_blksize(f, bsz, dino->filesize, lbn);
        rc = ufsd_f2a_free(disk, dino->addr[lbn], size);
        if (rc != UFSD_RC_OK) break;
        dino->addr[lbn] = 0U;
        dino->addr[F2_ADDR_BLOCKS] -= size / 512U;
    }
    return rc;
}

int
ufsd_f2_bmap_free_all(UFSD_DISK *disk, UFSD_DINODE *dino)
{
    int rc = ufsd_f2_bmap_free_from(disk, dino, 0U);

    if (rc == UFSD_RC_OK) dino->addr[F2_ADDR_BLOCKS] = 0U;
    return rc;
}

/* ============================================================
** ufsd_f2_trunc: set the size of a regular file or a directory to length.
**
** Shorter: the part of the block that holds the new end past `length` is
** zeroed, the blocks after it are freed, and a short last block gives back
** the fragments it no longer needs.  Longer: the last block is allocated, as
** BSD does, so that the file ends in a block of its own; what lies between
** is a hole.  The caller writes the inode.
** ============================================================ */
static int
trunc_tail(UFSD_DISK *disk, UFSD_DINODE *dino, unsigned length)
{
    const UFSD_F2 *f = disk->f2;
    unsigned       bsz = F2_BSZ;
    unsigned       lbn = length / bsz;
    unsigned       off = length % bsz;
    unsigned       osize;
    unsigned       nsize;
    unsigned       phys;
    UFSD_BMWALK    w;
    int            rc;

    ufsd_bmap_init(&w, disk, dino);
    rc = ufsd_f2_bmap_get(&w, lbn, &phys);
    ufsd_bmap_end(&w);
    if (rc != UFSD_RC_OK) return rc;
    if (phys == 0U) return UFSD_RC_OK;
    osize = f2_blksize(f, bsz, dino->filesize, lbn);
    rc = f2_run_zero(disk, phys, off, osize - off);
    if (rc != UFSD_RC_OK || lbn >= NDADDR) return rc;
    nsize = F2_FSROUND(f, off);
    if (nsize < osize) {
        rc = ufsd_f2a_free(disk, phys + F2_NFRAG(f, nsize), osize - nsize);
        if (rc == UFSD_RC_OK) dino->addr[F2_ADDR_BLOCKS] -= (osize - nsize) / 512U;
    }
    return rc;
}

int
ufsd_f2_trunc(UFSD_DISK *disk, unsigned ino, UFSD_DINODE *dino,
              unsigned length)
{
    unsigned bsz = F2_BSZ;
    unsigned phys;
    int      fresh;
    int      rc;

    if (length == dino->filesize) return UFSD_RC_OK;
    if (length > dino->filesize) {
        rc = ufsd_f2_balloc(disk, ino, dino, (length - 1U) / bsz,
                            (length - 1U) % bsz + 1U, &phys, &fresh);
        if (rc == UFSD_RC_OK && fresh) rc = f2_zero_block(disk, phys);
        if (rc == UFSD_RC_OK) dino->filesize = length;
        return rc;
    }
    if (length % bsz != 0U) {
        rc = trunc_tail(disk, dino, length);
        if (rc != UFSD_RC_OK) return rc;
    }
    rc = ufsd_f2_bmap_free_from(disk, dino, length / bsz
                                + (length % bsz != 0U ? 1U : 0U));
    if (rc == UFSD_RC_OK) dino->filesize = length;
    return rc;
}

/* ============================================================
** ufsd_f2_file_write
**
** Write count bytes at *pos block by block: ufsd_f2_balloc gives the place,
** a whole new block is built from zeros and the data and written at once, any
** other change goes into the run as it is.  *pos and the size in *dino move
** with each block, so after "no space" they say how far it got.
** ============================================================ */
int
ufsd_f2_file_write(UFSD_DISK *disk, unsigned ino, UFSD_DINODE *dino,
                   unsigned *pos, const char *src, unsigned count,
                   unsigned *written)
{
    unsigned bsz = F2_BSZ;
    char    *blk;
    unsigned lbn;
    unsigned off;
    unsigned chunk;
    unsigned phys;
    int      fresh;
    int      rc = UFSD_RC_OK;

    *written = 0U;
    blk = (char *)f2_workbuf(disk, bsz);
    if (!blk) return UFSD_RC_IO;
    while (*written < count) {
        lbn   = *pos / bsz;
        off   = *pos % bsz;
        chunk = bsz - off;
        if (chunk > count - *written) chunk = count - *written;

        rc = ufsd_f2_balloc(disk, ino, dino, lbn, off + chunk, &phys, &fresh);
        if (rc != UFSD_RC_OK) break;
        if (fresh) {
            memset(blk, 0, bsz);
            memcpy(blk + off, src + *written, chunk);
            rc = ufsd_f2_data_write(disk, phys, blk);
        } else {
            rc = ufsd_f2_run_write(disk, phys, off, src + *written, chunk);
        }
        if (rc != UFSD_RC_OK) break;
        *written += chunk;
        *pos     += chunk;
        if (*pos > dino->filesize) dino->filesize = *pos;
    }
    free(blk);
    return rc;
}

/* ============================================================
** ufsd_f2_release: the end of an inode, whatever it was
** ============================================================ */
int
ufsd_f2_ino_release(UFSD_DISK *disk, unsigned ino)
{
    UFSD_DINODE old;

    if (ufsd_f2_ino_read(disk, ino, &old) != UFSD_RC_OK) return UFSD_RC_IO;
    return ufsd_f2_ino_free(disk, ino,
                            (old.mode & UFSD_IFMT) == UFSD_IFDIR);
}

/* ============================================================
** The superblock and the group summaries
**
** What changes while mounted is the totals (fs_cstotal, and its 64-bit copy
** when the superblock has one), the summary of each group (fs_cs, ncg x 16
** bytes at fs_csaddr) and fs_clean.  Only the primary superblock is written:
** the copies in the groups keep what UFSFMT or makefs wrote, which is what
** fsck_ffs expects of them.  Everything goes through the block buffer.
** ============================================================ */
static int
f2_write_cs(UFSD_DISK *disk)
{
    const UFSD_F2 *f = disk->f2;
    unsigned char  e[16];
    unsigned       i;
    unsigned       at;

    for (i = 0U; i < f->ncg; i++) {
        f2_put32(e,       (unsigned)f->cs[i].ndir);
        f2_put32(e + 4U,  (unsigned)f->cs[i].nbfree);
        f2_put32(e + 8U,  (unsigned)f->cs[i].nifree);
        f2_put32(e + 12U, (unsigned)f->cs[i].nffree);
        at = (f->csaddr << f->fshift) + i * 16U;
        if (ufsd_bc_update(disk, at / F2_BSZ,
                           at % F2_BSZ, e, 16U, 0)
            != UFSD_RC_OK)
            return UFSD_RC_IO;
    }
    return UFSD_RC_OK;
}

/* fs_fmod and fs_clean alone */
static int
f2_write_flags(UFSD_DISK *disk)
{
    unsigned char fl[2];

    fl[0] = 0U;                                 /* fs_fmod */
    fl[1] = (unsigned char)disk->f2->clean;     /* fs_clean */
    return ufsd_bc_update(disk, F2_SB_AT / F2_BSZ,
                          F2_SB_AT % F2_BSZ + SB_FMOD, fl, 2U, 0)
           == UFSD_RC_OK ? UFSD_RC_OK : UFSD_RC_IO;
}

static int
f2_write_sb(UFSD_DISK *disk)
{
    const UFSD_F2 *f = disk->f2;
    unsigned       rec = F2_SB_AT / F2_BSZ;
    unsigned       off = F2_SB_AT % F2_BSZ;
    unsigned char  t[32];

    f2_put32(t,       f->ndir);
    f2_put32(t + 4U,  f->nbfree);
    f2_put32(t + 8U,  f->nifree);
    f2_put32(t + 12U, f->nffree);
    if (ufsd_bc_update(disk, rec, off + SB_CSTOTAL, t, 16U, 0) != UFSD_RC_OK)
        return UFSD_RC_IO;
    if (f->wide) {                      /* the same four counts, 64 bits each */
        memset(t, 0, sizeof t);
        f2_put32(t + 4U,  f->ndir);
        f2_put32(t + 12U, f->nbfree);
        f2_put32(t + 20U, f->nifree);
        f2_put32(t + 28U, f->nffree);
        if (ufsd_bc_update(disk, rec, off + SB_CSTOTAL64, t, 32U, 0)
            != UFSD_RC_OK)
            return UFSD_RC_IO;
    }
    return f2_write_flags(disk);
}

/* ============================================================
** ufsd_f2_sync: write what the mount holds in storage.
**
** The groups that changed, the summaries and the superblock when a counter
** moved, then the block buffer.  Called after every request that writes, at
** unmount and at stop.  A read-only mount has nothing to write.  When a group
** cannot be written, nothing of the block buffer is written either: an inode
** in it may name fragments the group on the disk still has as free (#480).
** The next sync tries the groups again.
** ============================================================ */
int
ufsd_f2_sync(UFSD_DISK *disk)
{
    UFSD_F2 *f = disk->f2;
    int      rc = UFSD_RC_OK;

    if (!f || (disk->flags & UFSD_DISK_RDONLY)) return UFSD_RC_OK;
    if (disk->cg && ufsd_cg_flush(disk) != UFSD_RC_OK) return UFSD_RC_IO;
    if (f->dirty) {
        if (f2_write_cs(disk) != UFSD_RC_OK || f2_write_sb(disk) != UFSD_RC_OK)
            rc = UFSD_RC_IO;
        else
            f->dirty = 0U;
    }
    if (ufsd_bc_flush(disk) != UFSD_RC_OK) rc = UFSD_RC_IO;
    return rc;
}

/* The mount is closed cleanly: the superblock says so if it did when the
** mount began, and only when everything else is on the disk.  A write or a
** read that failed at any time since the mount, or a work buffer that could
** not be had (f2_workbuf), leaves the disk not clean (UFSD_FS_NOTCLEAN): the
** request it belonged to may be half on the disk, however well the later
** writes went.  A read-only mount is asked first: it was never written.  The
** mark has a write of its own after a sync that went through: the block buffer writes
** slot by slot and goes on after an error, so a mark that went with the rest
** could reach the disk while another record did not. */
int
ufsd_f2_close(UFSD_DISK *disk)
{
    UFSD_F2 *f = disk->f2;
    int      rc;

    rc = ufsd_f2_sync(disk);
    if (rc != UFSD_RC_OK) return rc;
    if (!f || (disk->flags & UFSD_DISK_RDONLY)) return UFSD_RC_OK;
    if (disk->no_clean_mark) return UFSD_FS_NOTCLEAN;
    if (!f->wasclean || f->clean) return UFSD_RC_OK;

    f->clean = 1U;
    if (f2_write_sb(disk) == UFSD_RC_OK && ufsd_bc_flush(disk) == UFSD_RC_OK)
        return UFSD_RC_OK;

    /* The mark is taken back, also in the block buffer: ufsd_bc_detach
    ** writes what is still changed there once more.  Only the mark is
    ** written: the counters are on the disk, and an error on them must not
    ** keep it from being taken back. */
    f->clean = 0U;
    (void)f2_write_flags(disk);
    return UFSD_RC_IO;
}

/* The abend path (the ESTAE routine, or a failure to enter supervisor state):
** the mount is NOT marked clean, so that fsck_ffs does not skip it.  When a
** request did not finish (inflight), what it changed is only in the group
** cache, the block buffer and the counters: all of it is dropped, because the
** state is half way (a bitmap taken, the directory entry not yet written) and
** the disk must not get it.  The disk then holds the state of the last
** request that finished, with "not clean" as the mount left it.  Without a
** request in flight everything finished is on the disk already; it is
** written again for the case a write failed before. */
int
ufsd_f2_abort(UFSD_DISK *disk, int inflight)
{
    UFSD_F2 *f = disk->f2;

    if (!f || (disk->flags & UFSD_DISK_RDONLY)) return UFSD_RC_OK;
    if (!inflight) return ufsd_f2_sync(disk);
    ufsd_cg_discard(disk);
    ufsd_bc_discard(disk);
    f->dirty = 0U;
    return UFSD_RC_OK;
}

/* ============================================================
** ufsd_f2_attach: the storage a read/write mount needs
**
** The group cache and the block buffer.  Without either of them the disk is
** not written: UFSD_RC_NOSTOR when the storage is not there, UFSD_RC_NOSPACE
** for a volume the caches cannot hold, and the caller mounts read-only
** (without the buffer a write of an inode that fails can leave a file
** inconsistent, ufsd#381).  The group cache comes first: it checks the block
** size, so that such a volume is not put down to storage.  The superblock
** says "not clean" until the mount is closed; when that cannot be written
** the answer is UFSD_RC_IO, and the disk must not be written (ufsd#374).
** ============================================================ */
static unsigned
f2_cg_rec(UFSD_DISK *disk, unsigned cgx)
{
    const UFSD_F2 *f = disk->f2;

    return F2_FBLK(f, f2_cgstart(f, cgx) + f->cblkno);
}

int
ufsd_f2_attach(UFSD_STC *stc, UFSD_DISK *disk)
{
    UFSD_F2   *f = disk->f2;
    UFSD_CGGEO geo;
    int        rc;

    if (!f) return UFSD_RC_INVALID;
    /* The group blocks and the inode blocks must start on a record, and the
    ** groups must have no cluster maps (UFSD does not keep them: a disk
    ** that has them, makefs writes them, stays read-only; ufsd#u1a.c). */
    if (F2_FOFF(f, f->cgoffset) != 0U || F2_FOFF(f, f->cblkno) != 0U
        || f->contig != 0U)
        return UFSD_RC_NOSPACE;
    geo.ncg    = f->ncg;
    geo.cgsize = f->cgsize;
    geo.rec    = f2_cg_rec;
    rc = ufsd_cg_attach(stc, disk, &geo);
    if (rc != UFSD_RC_OK) return rc;
    rc = ufsd_bc_attach(stc, disk);
    if (rc != UFSD_RC_OK) {
        (void)ufsd_cg_detach(stc, disk);
        return rc;
    }
    if (f->clean) {
        f->wasclean = 1U;
        f->clean    = 0U;
        f->dirty    = 1U;
        /* Nothing but the mark has changed.  When it cannot be written,
        ** what is left of it in storage is dropped: the detach must not
        ** write it after all. */
        if (ufsd_f2_sync(disk) != UFSD_RC_OK) {
            ufsd_bc_discard(disk);
            (void)ufsd_cg_detach(stc, disk);
            (void)ufsd_bc_detach(stc, disk);
            f->clean    = 1U;
            f->wasclean = 0U;
            f->dirty    = 0U;
            return UFSD_RC_IO;
        }
    }
    return UFSD_RC_OK;
}
