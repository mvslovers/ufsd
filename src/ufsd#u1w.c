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
** ufsd_f2_ino_drop        the end of an inode, with its blocks (UFSD@U12)
** ufsd_f2_balloc          room for a block of a file          (UFSD@U1O)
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
** the spike: it puts len bytes at byte off of block lbn and gives the file
** the room for them first.  What it adds around them reads as zeros.  Blocks
** and fragments it adds are on the disk, zeros and data, before an inode or
** an indirect block names them (#539): a write that fails, or a server that
** ends, never leaves a file that reads what their last owner put there.
** dino->filesize is the size before the write; the caller sets it after each
** block.  The one change balloc makes to it is the one BSD makes: a short
** last block grows to a whole block before a later block, and the size
** becomes the end of that block.  dino->addr carries the pointers, and
** addr[F2_ADDR_BLOCKS] the 512-byte units the file owns.  A pointer it
** follows is checked before it is read from or written to (ufsd_f2_ptr_ok):
** UFSD_RC_CORRUPT, and nothing is allocated for that block.  The caller
** writes the inode, also after "no space" in the middle of a write.  The one
** exception is a short last block that moves to a new run: balloc writes the
** groups and the inode before it frees the old run (#480), so that no inode
** on the disk names a free fragment.  A failed call enters nothing new in
** the inode, except that a grown last block stays, and that a move which
** failed with the inode already in the block buffer leaves the inode naming
** the new run, the old one allocated until fsck_ffs gets it back.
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

/* f2_blksize() as a call, for code size: this file has six places for it */
static unsigned __attribute__((noinline))
blksize(const UFSD_F2 *f, unsigned size, unsigned lbn)
{ return f2_blksize(f, F2_BSZ, size, lbn); }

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

    if (len == 0U) return UFSD_RC_OK;           /* room only: no record read */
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

/* The groups that changed, then what waits in the block buffer (#491). */
static int
f2_settle(UFSD_DISK *disk)
{
    return ufsd_cg_flush(disk) == UFSD_RC_OK
           && ufsd_bc_flush(disk) == UFSD_RC_OK ? UFSD_RC_OK : UFSD_RC_IO;
}

/* New room of nsize bytes at fragment address nb: zeros, and len bytes of src
** at off.  All of it is on the disk when the call returns, so the room may be
** named (#539).  A run of fragments shares its record, so it goes through the
** block buffer and waits there until it is settled. */
static int
new_fill(UFSD_DISK *disk, unsigned nb, unsigned nsize, unsigned off,
         const void *src, unsigned len)
{
    unsigned char *z = (unsigned char *)ufsd_cg_dibuf(disk);
    int            rc;

    if (!z) return UFSD_RC_IO;
    memset(z, 0, F2_BSZ);
    memcpy(z + off, src, len);
    if (nsize == F2_BSZ) return ufsd_f2_data_write(disk, nb, z);
    rc = ufsd_f2_run_write(disk, nb, 0, z, nsize);
    return rc == UFSD_RC_OK ? f2_settle(disk) : rc;
}

/* ============================================================
** Growing the last block (BSD ffs_realloccg, ffs_balloc)
**
** Direct block lbn, which holds osize bytes of a run, gets nsize bytes: in
** place when the fragments behind it are free, else in a new run to which
** the data is copied and from which the old run is freed.  len bytes of src
** go to off; what else the run gained reads as zeros.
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

    if (f2_settle(disk) != UFSD_RC_OK) return UFSD_RC_IO;
    dino->addr[lbn] = nb;
    rc = ufsd_f2_ino_write(disk, ino, dino);
    if (rc != UFSD_RC_OK) {
        dino->addr[lbn] = old;
        return rc;
    }
    *named = 1;
    return f2_settle(disk);
}

static int
bal_grow(UFSD_DISK *disk, unsigned ino, UFSD_DINODE *dino, unsigned lbn,
         unsigned osize, unsigned nsize, unsigned off, const void *src,
         unsigned len)
{
    const UFSD_F2 *f = disk->f2;
    unsigned       old = dino->addr[lbn];
    unsigned       nb;
    unsigned       pref;
    unsigned char *tmp;
    unsigned       keep;
    int            moved;
    int            named = 0;
    int            rc;

    if (!ufsd_f2_ptr_ok(f, old, osize)) return UFSD_RC_CORRUPT;
    pref = ufsd_f2a_pref(disk, ino, lbn, lbn, lbn ? dino->addr[lbn - 1U] : 0U);
    rc = ufsd_f2a_realloc(disk, old, pref, osize, nsize, &nb, &moved);
    if (rc != UFSD_RC_OK) return rc;

    if (moved) {
        tmp = (unsigned char *)ufsd_cg_dibuf(disk);
        rc = tmp && ufsd_bc_read(disk, F2_FBLK(f, old), tmp) == UFSD_RC_OK
             ? ufsd_f2_run_write(disk, nb, 0,
                    tmp + (F2_FOFF(f, old) << f->fshift), osize)
             : UFSD_RC_IO;
    }
    if (rc == UFSD_RC_OK) rc = f2_run_zero(disk, nb, osize, nsize - osize);
    if (rc == UFSD_RC_OK) rc = ufsd_f2_run_write(disk, nb, off, src, len);
    /* what the run gained is on the disk before an inode says so (#539) */
    if (rc == UFSD_RC_OK)
        rc = moved ? bal_move(disk, ino, dino, lbn, nb, &named)
                   : f2_settle(disk);
    if (rc != UFSD_RC_OK && !named) {
        keep = moved ? 0U : osize;          /* in place: the old part stays */
        (void)ufsd_f2a_free(disk, nb + F2_NFRAG(f, keep), nsize - keep);
        return rc;
    }
    dino->addr[F2_ADDR_BLOCKS] += (nsize - osize) / 512U;
    if (moved && rc == UFSD_RC_OK) rc = ufsd_f2a_free(disk, old, osize);
    return rc;
}

/* A short last block (direct, a run of fragments) grows to a whole block
** before a block after it is used, and the size becomes the end of it.
**
** The block the request is for is looked at first: the inode goes out after a
** failure too, so a damaged pointer on the way to it must end the request
** before the last block grows or the size moves.  Behind the last block a
** direct pointer must be free; a tree is walked as far as it is there. */
static int
bal_last(UFSD_DISK *disk, unsigned ino, UFSD_DINODE *dino, unsigned lbn)
{
    const UFSD_F2 *f = disk->f2;
    const unsigned bsz = F2_BSZ;
    unsigned       last;
    unsigned       osize;
    unsigned       phys;
    UFSD_BMWALK    w;
    int            rc;

    if (dino->filesize == 0U) return UFSD_RC_OK;
    last = (dino->filesize - 1U) / bsz;
    if (last >= NDADDR || last >= lbn || dino->addr[last] == 0U)
        return UFSD_RC_OK;
    if (lbn < NDADDR) {
        if (dino->addr[lbn] != 0U) return UFSD_RC_CORRUPT;
    } else {
        ufsd_bmap_init(&w, disk, dino);
        rc = ufsd_f2_bmap_write(&w, lbn, &phys);
        ufsd_bmap_end(&w);
        if (rc != UFSD_RC_OK) return rc;
    }
    osize = blksize(f, dino->filesize, last);
    if (osize < bsz) {
        rc = bal_grow(disk, ino, dino, last, osize, bsz, 0U, "", 0U);
        if (rc != UFSD_RC_OK) return rc;
    }
    dino->filesize = (last + 1U) * bsz;
    return UFSD_RC_OK;
}

/* A direct block: exists (maybe to grow) or is new.  It gets size bytes, of
** which len from off on are src; a new block the file ends in gets at least
** what the size of the file claims of it. */
static int
bal_direct(UFSD_DISK *disk, unsigned ino, UFSD_DINODE *dino, unsigned lbn,
           unsigned size, unsigned off, const void *src, unsigned len)
{
    const UFSD_F2 *f = disk->f2;
    const unsigned bsz = F2_BSZ;
    unsigned       nb = dino->addr[lbn];
    unsigned       osize;
    unsigned       nsize;
    int            rc;

    if (nb != 0U) {
        if (dino->filesize <= lbn * bsz) return UFSD_RC_CORRUPT;
        osize = blksize(f, dino->filesize, lbn);
        if (!ufsd_f2_ptr_ok(f, nb, osize)) return UFSD_RC_CORRUPT;
        if (size <= osize)
            return ufsd_f2_run_write(disk, nb, off, src, len);
        return bal_grow(disk, ino, dino, lbn, osize, size, off, src, len);
    }
    /* the file may end in this block while it is a hole: the fragments up to
    ** that end belong to it as soon as the block is named (#605) */
    nsize = size;
    if (dino->filesize > lbn * bsz) {
        osize = blksize(f, dino->filesize, lbn);
        if (osize > nsize) nsize = osize;
    }
    rc = ufsd_f2a_alloc(disk, ufsd_f2a_pref(disk, ino, lbn, lbn,
                        lbn ? dino->addr[lbn - 1U] : 0U), nsize, &nb);
    if (rc != UFSD_RC_OK) return rc;
    rc = new_fill(disk, nb, nsize, off, src, len);
    if (rc != UFSD_RC_OK) {
        (void)ufsd_f2a_free(disk, nb, nsize);
        return rc;
    }
    dino->addr[lbn] = nb;
    dino->addr[F2_ADDR_BLOCKS] += nsize / 512U;
    return UFSD_RC_OK;
}

/* ============================================================
** The indirect part of ufsd_f2_balloc
**
** The path from the inode to block lbn is up to three indirect blocks and
** the data block.  All that is missing of it is allocated first, and the new
** blocks are written whole, the data block with its data (#539), each new
** indirect block with the pointer to the next one: nothing on the disk names
** them yet.  Then the cylinder groups are written, and only after that the
** one pointer that makes the new blocks part of the file is set, in the
** indirect block that is there already or, for a new root, in the inode
** (#490).
** ============================================================ */
#define BAL_NEWMAX  4U      /* three indirect blocks and the data block */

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

/* Give back the new blocks of a call that enters none of them. */
static void
bal_drop(UFSD_DISK *disk, const unsigned *newb, unsigned n)
{
    while (n != 0U)
        (void)ufsd_f2a_free(disk, newb[--n], F2_BSZ);
}

/* Enter block newb at index ix of the indirect block nb, which is part of the
** file already.  When the write fails, what the disk holds is not known, and
** the pointer is taken out again; *unnamed stays 1 only when the disk
** certainly does not name newb. */
static int
bal_enter(UFSD_DISK *disk, unsigned nb, unsigned ix, unsigned newb,
          unsigned char *ib, int *unnamed)
{
    const UFSD_F2 *f = disk->f2;

    if (ufsd_bc_read(disk, F2_FBLK(f, nb), ib) != UFSD_RC_OK)
        return UFSD_RC_IO;
    ptr_put(ib, ix, newb);
    if (ufsd_bc_write(disk, F2_FBLK(f, nb), ib) == UFSD_RC_OK)
        return UFSD_RC_OK;
    ptr_put(ib, ix, 0U);
    *unnamed = ufsd_bc_write(disk, F2_FBLK(f, nb), ib) == UFSD_RC_OK;
    return UFSD_RC_IO;
}

/* Depth 0 is the root of the tree, depth `levels` the data block.  A failed
** call changes nothing in *dino. */
static int
bal_indirect(UFSD_DISK *disk, unsigned ino, UFSD_DINODE *dino, unsigned lbn,
             unsigned off, const void *src, unsigned len)
{
    const UFSD_F2 *f = disk->f2;
    const unsigned bsz = F2_BSZ;
    unsigned char *ib = (unsigned char *)ufsd_cg_dibuf(disk);
    unsigned       newb[BAL_NEWMAX];
    unsigned       idx[3];
    unsigned       slot;
    unsigned       levels;
    unsigned       nb;          /* the last block of the path that is there */
    unsigned       top = 0U;    /* the depth of the first new block         */
    unsigned       n;           /* how many are new                         */
    unsigned       child;
    unsigned       i;
    unsigned       d;
    unsigned       ix;
    int            unnamed = 1; /* the disk does not name the new blocks    */
    int            rc;

    levels = bal_path(lbn, &slot, idx);
    if (levels == 0U) return UFSD_RC_NOSPACE;
    if (!ib) return UFSD_RC_IO;

    nb = dino->addr[NDADDR + slot];
    while (nb != 0U) {
        /* an indirect block, or at the end of the way the data block */
        if (!ufsd_f2_ptr_ok(f, nb, bsz)) return UFSD_RC_CORRUPT;
        if (top == levels)
            return ufsd_f2_run_write(disk, nb, off, src, len);
        if (ufsd_bc_read(disk, F2_FBLK(f, nb), ib) != UFSD_RC_OK)
            return UFSD_RC_IO;
        child = ptr_get(ib, idx[top++]);
        if (child == 0U) break;
        nb = child;
    }

    /* ib holds nb, which the preference of the first new block looks at */
    n = levels + 1U - top;
    for (i = 0U; i < n; i++) {
        d  = top + i;
        ix = d ? idx[d - 1U] : 0U;
        rc = ufsd_f2a_alloc(disk,
                ufsd_f2a_pref(disk, ino, d == levels ? lbn : 0U, ix,
                              (i == 0U && ix) ? ptr_get(ib, ix - 1U) : 0U),
                bsz, &newb[i]);
        if (rc != UFSD_RC_OK) {
            bal_drop(disk, newb, i);
            return rc;
        }
    }
    rc = new_fill(disk, newb[n - 1U], bsz, off, src, len);
    for (i = 0U; rc == UFSD_RC_OK && i + 1U < n; i++) {
        memset(ib, 0, bsz);
        ptr_put(ib, idx[top + i], newb[i + 1U]);
        rc = ufsd_bc_write(disk, F2_FBLK(f, newb[i]), ib);
    }

    if (rc != UFSD_RC_OK || ufsd_cg_flush(disk) != UFSD_RC_OK)
        rc = UFSD_RC_IO;
    if (rc == UFSD_RC_OK && nb != 0U)
        rc = bal_enter(disk, nb, idx[top - 1U], newb[0], ib, &unnamed);
    if (rc != UFSD_RC_OK) {
        if (unnamed) bal_drop(disk, newb, n);   /* else they stay taken */
        return rc;
    }
    if (nb == 0U) dino->addr[NDADDR + slot] = newb[0];
    dino->addr[F2_ADDR_BLOCKS] += n * (bsz / 512U);
    return UFSD_RC_OK;
}

/* ============================================================
** ufsd_f2_balloc
** ============================================================ */
int
ufsd_f2_balloc(UFSD_DISK *disk, unsigned ino, UFSD_DINODE *dino,
               unsigned lbn, unsigned off, const void *src, unsigned len)
{
    const UFSD_F2 *f = disk->f2;
    const unsigned bsz = F2_BSZ;
    unsigned       size = off + len;
    int            rc;

    if (size == 0U || size > bsz) return UFSD_RC_INVALID;
    size = F2_FSROUND(f, size);

    rc = bal_last(disk, ino, dino, lbn);
    if (rc != UFSD_RC_OK) return rc;
    if (lbn < NDADDR)
        return bal_direct(disk, ino, dino, lbn, size, off, src, len);
    return bal_indirect(disk, ino, dino, lbn, off, src, len);
}

/* ============================================================
** Freeing blocks (BSD ffs_truncate, ffs_indirtrunc)
**
** tree_free takes a subtree that goes as a whole: blk is a data block (level
** 0) or an indirect block with that many levels below it; ind_free takes what
** an indirect block names.  A block is counted off *blocks.  The one indirect
** buffer holds one node at a time, so a node is read again after each child.
** Depth three at most.
**
** how says what the disk still knows of the tree.  IND_NAMED: the inode may
** name it, so a pointer to an indirect block below is zeroed as that goes.
** IND_GONE: nothing names it any more, no node is written.  IND_COUNT: nothing
** is freed, the blocks are only counted.
**
** Every block is checked to lie in the data area before it is read, written
** back or freed (ufsd#575).  IND_COUNT checks them all, so a walk that counts
** first frees nothing of a file with a damaged pointer (cut_walk).
** ============================================================ */
#define IND_NAMED   0
#define IND_GONE    1
#define IND_COUNT   2

static int tree_free(UFSD_DISK *disk, unsigned blk, unsigned level,
                     unsigned *blocks, int how);

static int
ind_free(UFSD_DISK *disk, unsigned blk, unsigned level, unsigned *blocks,
         int how)
{
    const UFSD_F2 *f = disk->f2;
    const unsigned bsz = F2_BSZ;
    unsigned char *ib = (unsigned char *)ufsd_cg_dibuf(disk);
    unsigned       i;
    unsigned       p;
    int            rc;

    if (!ib || ufsd_bc_read(disk, F2_FBLK(f, blk), ib) != UFSD_RC_OK)
        return UFSD_RC_IO;
    for (i = 0U; i < bsz / 4U; i++) {
        p = ptr_get(ib, i);
        if (p == 0U) continue;
        rc = tree_free(disk, p, level - 1U, blocks, how);
        if (rc != UFSD_RC_OK) return rc;
        if (level == 1U) continue;
        if (ufsd_bc_read(disk, F2_FBLK(f, blk), ib) != UFSD_RC_OK)
            return UFSD_RC_IO;
        if (how == IND_NAMED) {
            /* the node is read again after the next child, so the zeroed
            ** pointer must be on disk by then */
            ptr_put(ib, i, 0U);
            if (ufsd_bc_write(disk, F2_FBLK(f, blk), ib) != UFSD_RC_OK)
                return UFSD_RC_IO;
        }
    }
    return UFSD_RC_OK;
}

static int
tree_free(UFSD_DISK *disk, unsigned blk, unsigned level, unsigned *blocks,
          int how)
{
    int rc = UFSD_RC_OK;

    if (!ufsd_f2_ptr_ok(disk->f2, blk, F2_BSZ)) return UFSD_RC_CORRUPT;
    if (level != 0U) rc = ind_free(disk, blk, level, blocks, how);
    if (rc == UFSD_RC_OK && how != IND_COUNT)
        rc = ufsd_f2a_free(disk, blk, F2_BSZ);
    if (rc == UFSD_RC_OK) *blocks -= F2_BSZ / 512U;
    return rc;
}

/* ============================================================
** A shorter file (ufsd#479)
**
** The inode on the disk stops naming a block before the block is free.  What
** goes is first only worked out: the pointers of the inode, and at most three
** indirect blocks on the way to the new end, of which copies are held.  Then
** the indirect blocks that stay are written without what goes, then the inode,
** and both are on the disk (ufsd_f2_sync) before anything is given back.  A
** failure can leave blocks taken that nobody names; UFSFSCK gets them back.
** ============================================================ */
typedef struct cut {
    UFSD_DINODE    old;         /* the inode as it was                      */
    unsigned char *node;        /* copies of the path to the new end        */
    unsigned       nb[3];       /* where those blocks are                   */
    unsigned       from[3];     /* their pointers from here on go           */
    unsigned       kept;        /* how many of them stay, from the root     */
    unsigned       levels;      /* of the tree they are in                  */
    unsigned       slot;        /* and its root in the inode                */
} CUT;

/* The tree that holds block `first` stays in part when `first` is not its
** first block: read the blocks on the way to it and say where each is cut.
** One with no pointer left before its cut goes, with the pointer to it. */
static int
cut_path(UFSD_DISK *disk, CUT *c, unsigned first)
{
    const UFSD_F2 *f = disk->f2;
    const unsigned bsz = F2_BSZ;
    unsigned char *node;
    unsigned       idx[3];
    unsigned       deep;
    unsigned       nb;
    unsigned       d;
    unsigned       i;

    c->levels = bal_path(first, &c->slot, idx);
    deep = c->levels;
    while (deep != 0U && idx[deep - 1U] == 0U) deep--;
    if (deep == 0U) return UFSD_RC_OK;          /* the tree goes as a whole */
    nb = c->old.addr[NDADDR + c->slot];
    if (nb == 0U) return UFSD_RC_OK;
    c->node = (unsigned char *)f2_workbuf(disk, deep * bsz);
    if (!c->node) return UFSD_RC_IO;
    for (d = 0U; d < deep && nb != 0U; d++) {
        node = c->node + d * bsz;
        /* cut_write writes the blocks that stay */
        if (!ufsd_f2_ptr_ok(f, nb, bsz)) return UFSD_RC_CORRUPT;
        if (ufsd_bc_read(disk, F2_FBLK(f, nb), node) != UFSD_RC_OK)
            return UFSD_RC_IO;
        c->nb[d]   = nb;
        c->from[d] = idx[d] + (d + 1U < deep ? 1U : 0U);
        nb = ptr_get(node, idx[d]);
    }
    while (d != 0U) {
        node = c->node + (d - 1U) * bsz;
        for (i = 0U; i < c->from[d - 1U] && ptr_get(node, i) == 0U; i++) ;
        if (i < c->from[d - 1U]) break;
        if (--d != 0U) c->from[d - 1U]--;
    }
    c->kept = d;
    return UFSD_RC_OK;
}

/* What the new inode `in` no longer names: counted off *blocks (IND_COUNT) or
** given back (IND_GONE).  An `in` with mode 0 names nothing: the file goes as a
** whole.  A triple indirect pointer is damage whatever it names, as no size
** reaches it, and its tree can be a walk without a practical end: refused
** before any tree is walked. */
static int
cut_walk(UFSD_DISK *disk, const CUT *c, const UFSD_DINODE *in,
         unsigned *blocks, int how)
{
    const UFSD_F2       *f = disk->f2;
    const unsigned bsz = F2_BSZ;
    const unsigned char *node;
    unsigned             osize;
    unsigned             keep;
    unsigned             p;
    unsigned             d;
    unsigned             i;
    int                  rc = UFSD_RC_OK;

    if (c->old.addr[NDADDR + 2U] != 0U) return UFSD_RC_CORRUPT;
    for (i = 0U; rc == UFSD_RC_OK && i < 3U; i++) {
        p = c->old.addr[NDADDR + i];
        if (p != 0U && in->addr[NDADDR + i] == 0U)
            rc = tree_free(disk, p, i + 1U, blocks, how);
    }
    for (d = 0U; rc == UFSD_RC_OK && d < c->kept; d++) {
        node = c->node + d * bsz;
        for (i = c->from[d]; rc == UFSD_RC_OK && i < bsz / 4U; i++) {
            p = ptr_get(node, i);
            if (p != 0U)
                rc = tree_free(disk, p, c->levels - 1U - d, blocks, how);
        }
    }
    /* direct blocks, and the fragments the new short last one gives back */
    for (i = 0U; rc == UFSD_RC_OK && i < NDADDR; i++) {
        p = c->old.addr[i];
        if (p == 0U) continue;
        osize = blksize(f, c->old.filesize, i);
        keep  = in->addr[i] != 0U ? blksize(f, in->filesize, i) : 0U;
        if (in->addr[i] != 0U && keep >= osize) continue;       /* it stays */
        /* a pointer behind the end of a file that goes as a whole says the
        ** size or the pointer is damaged: the release behind this walk would
        ** fail on it with trees already free.  FTRUNCATE drops it, and there
        ** osize can be 0 */
        if ((in->mode == 0U && c->old.filesize <= i * bsz)
            || !ufsd_f2_ptr_ok(f, p, osize != 0U ? osize : f->fsize))
            return UFSD_RC_CORRUPT;
        if (keep >= osize) continue;
        if (how != IND_COUNT)
            rc = ufsd_f2a_free(disk, p + F2_NFRAG(f, keep), osize - keep);
        if (rc == UFSD_RC_OK) *blocks -= (osize - keep) / 512U;
    }
    return rc;
}

/* ============================================================
** ufsd_f2_bmap_free_all
**
** Free every block of a file that goes as a whole: the indirect trees from the
** highest down, then the direct blocks (a short last one is a run of
** fragments).  A walk that only counts comes first: a damaged pointer, or a
** block it cannot read, ends the call there, with every block still taken
** (ufsd#575).  The pointers freed are
** zero in *dino.  A file that stays is made shorter by ufsd_f2_trunc, which
** frees in the order that needs.
** ============================================================ */
int
ufsd_f2_bmap_free_all(UFSD_DISK *disk, UFSD_DINODE *dino)
{
    const UFSD_F2 *f = disk->f2;
    unsigned       i;
    unsigned       size;
    int            rc;
    UFSD_DINODE    none;            /* what names the blocks afterwards */
    CUT            c;
    unsigned       n = 0U;          /* the count of cut_walk, not used  */

    if ((dino->mode & UFSD_IFMT) == UFSD_IFLNK && dino->filesize < f->symlen)
        memset(dino->addr, 0, F2_NADDR * sizeof dino->addr[0]);
    memset(&none, 0, sizeof none);
    memset(&c, 0, sizeof c);
    c.old = *dino;
    rc = cut_walk(disk, &c, &none, &n, IND_COUNT);
    if (rc != UFSD_RC_OK) return rc;
    for (i = 3U; rc == UFSD_RC_OK && i != 0U; ) {
        i--;
        if (dino->addr[NDADDR + i] == 0U) continue;
        rc = tree_free(disk, dino->addr[NDADDR + i], i + 1U,
                       &dino->addr[F2_ADDR_BLOCKS], IND_NAMED);
        if (rc == UFSD_RC_OK) dino->addr[NDADDR + i] = 0U;
    }
    for (i = NDADDR; rc == UFSD_RC_OK && i != 0U; ) {
        i--;
        if (dino->addr[i] == 0U) continue;
        size = blksize(f, dino->filesize, i);
        rc = ufsd_f2a_free(disk, dino->addr[i], size);
        if (rc != UFSD_RC_OK) break;
        dino->addr[i] = 0U;
        dino->addr[F2_ADDR_BLOCKS] -= size / 512U;
    }
    if (rc == UFSD_RC_OK) dino->addr[F2_ADDR_BLOCKS] = 0U;
    return rc;
}

/* The blocks of the path that stay, without what goes.  They name nothing
** new, so they may be written at once. */
static int
cut_write(UFSD_DISK *disk, const CUT *c)
{
    const UFSD_F2       *f = disk->f2;
    const unsigned bsz = F2_BSZ;
    unsigned char       *ib = (unsigned char *)ufsd_cg_dibuf(disk);
    const unsigned char *node;
    unsigned             d;
    unsigned             i;

    for (d = 0U; d < c->kept; d++) {
        node = c->node + d * bsz;
        for (i = c->from[d]; i < bsz / 4U && ptr_get(node, i) == 0U; i++) ;
        if (i == bsz / 4U) continue;                    /* it loses nothing */
        if (!ib) return UFSD_RC_IO;
        memset(ib, 0, bsz);
        memcpy(ib, node, 4U * c->from[d]);
        if (ufsd_bc_write(disk, F2_FBLK(f, c->nb[d]), ib) != UFSD_RC_OK)
            return UFSD_RC_IO;
    }
    return UFSD_RC_OK;
}

/* The rest of the block that now ends the file reads as zeros later. */
static int
zero_tail(UFSD_DISK *disk, const UFSD_DINODE *old, unsigned length)
{
    const UFSD_F2 *f = disk->f2;
    const unsigned bsz = F2_BSZ;
    unsigned       lbn = length / bsz;
    unsigned       off = length % bsz;
    unsigned       phys;
    UFSD_BMWALK    w;
    int            rc;

    ufsd_bmap_init(&w, disk, old);
    rc = ufsd_f2_bmap_write(&w, lbn, &phys);
    ufsd_bmap_end(&w);
    if (rc != UFSD_RC_OK || phys == 0U) return rc;
    return f2_run_zero(disk, phys, off,
                       blksize(f, old->filesize, lbn) - off);
}

static int
trunc_shorter(UFSD_DISK *disk, unsigned ino, UFSD_DINODE *dino,
              unsigned length)
{
    const unsigned bsz = F2_BSZ;
    unsigned    first = length / bsz + (length % bsz != 0U ? 1U : 0U);
    unsigned    gone = 0U;          /* the first tree that goes as a whole */
    unsigned    freed = 0U;         /* counted into the inode beforehand   */
    unsigned    i;
    UFSD_DINODE in = *dino;
    CUT         c;
    int         rc = UFSD_RC_OK;

    memset(&c, 0, sizeof c);
    c.old = *dino;
    if (first > NDADDR) {
        rc = cut_path(disk, &c, first);
        gone = c.levels == 0U ? 3U : c.slot + (c.kept != 0U ? 1U : 0U);
    }
    in.filesize = length;
    for (i = first; i < NDADDR; i++) in.addr[i] = 0U;
    for (i = gone; i < 3U; i++) in.addr[NDADDR + i] = 0U;

    if (rc == UFSD_RC_OK)
        rc = cut_walk(disk, &c, &in, &in.addr[F2_ADDR_BLOCKS], IND_COUNT);
    if (rc == UFSD_RC_OK && length % bsz != 0U)
        rc = zero_tail(disk, &c.old, length);
    if (rc == UFSD_RC_OK) rc = cut_write(disk, &c);
    if (rc == UFSD_RC_OK) {
        /* from here on the caller's inode is the new one, as the indirect
        ** blocks are */
        *dino = in;
        rc = ufsd_f2_ino_write(disk, ino, dino);
    }
    if (rc == UFSD_RC_OK) rc = ufsd_f2_sync(disk);
    if (rc == UFSD_RC_OK) rc = cut_walk(disk, &c, dino, &freed, IND_GONE);
    free(c.node);
    return rc;
}

/* ============================================================
** ufsd_f2_trunc: set the size of a regular file or a directory to length.
**
** Shorter: the part of the block that holds the new end past `length` is
** zeroed, the blocks after it are freed, and a short last block gives back
** the fragments it no longer needs; the inode is written before anything is
** freed (above).  Longer: the last block is allocated, as BSD does, so that
** the file ends in a block of its own; what lies between is a hole.  The
** caller writes the inode and syncs.
** ============================================================ */
int
ufsd_f2_trunc(UFSD_DISK *disk, unsigned ino, UFSD_DINODE *dino,
              unsigned length)
{
    const unsigned bsz = F2_BSZ;
    int      rc;

    if (length == dino->filesize) return UFSD_RC_OK;
    if (length > dino->filesize) {
        rc = ufsd_f2_balloc(disk, ino, dino, (length - 1U) / bsz,
                            (length - 1U) % bsz + 1U, "", 0U);
        if (rc == UFSD_RC_OK) dino->filesize = length;
        return rc;
    }
    return trunc_shorter(disk, ino, dino, length);
}

/* ============================================================
** ufsd_f2_file_write
**
** Write count bytes at *pos block by block, each with ufsd_f2_balloc.  *pos
** and the size in *dino move with each block, so after "no space" they say
** how far it got.
** ============================================================ */
int
ufsd_f2_file_write(UFSD_DISK *disk, unsigned ino, UFSD_DINODE *dino,
                   unsigned *pos, const char *src, unsigned count,
                   unsigned *written)
{
    const unsigned bsz = F2_BSZ;
    unsigned lbn;
    unsigned off;
    unsigned chunk;
    int      rc = UFSD_RC_OK;

    *written = 0U;
    while (*written < count) {
        lbn   = *pos / bsz;
        off   = *pos % bsz;
        chunk = bsz - off;
        if (chunk > count - *written) chunk = count - *written;

        rc = ufsd_f2_balloc(disk, ino, dino, lbn, off, src + *written, chunk);
        if (rc != UFSD_RC_OK) break;
        *written += chunk;
        *pos     += chunk;
        if (*pos > dino->filesize) dino->filesize = *pos;
    }
    return rc;
}

/* ============================================================
** ufsd_f2_ino_drop: an inode that no name leads to goes, with its blocks
** (ufsd#481).
**
** A sync writes the groups ahead of the inodes, so what has to reach the disk
** first gets a sync of its own: the name is gone and the link count is 0,
** then the inode is zero, then the blocks and the inode are free.  *dino is
** the inode as read; it comes back zeroed.  Nothing is freed unless the zeroed
** inode is on the disk; what a failure leaves taken stays so until UFSFSCK.
** Once it is there the inode is freed whatever becomes of the blocks: with a
** damaged pointer (#575) none is released.
** ============================================================ */
int
ufsd_f2_ino_drop(UFSD_DISK *disk, unsigned ino, UFSD_DINODE *dino)
{
    UFSD_DINODE old;
    int         rc;
    int         wrc;

    dino->nlink = 0U;
    if (ufsd_f2_ino_write(disk, ino, dino) != UFSD_RC_OK
        || ufsd_f2_sync(disk) != UFSD_RC_OK)
        return UFSD_RC_IO;
    old = *dino;
    dino->mode = 0U;
    if (ufsd_f2_ino_write(disk, ino, dino) != UFSD_RC_OK
        || ufsd_f2_sync(disk) != UFSD_RC_OK)
        return UFSD_RC_IO;
    rc = ufsd_f2_bmap_free_all(disk, &old);
    wrc = ufsd_f2a_ifree(disk, ino, (old.mode & UFSD_IFMT) == UFSD_IFDIR);
    if (wrc == UFSD_RC_OK) wrc = ufsd_f2_sync(disk);
    return rc != UFSD_RC_OK ? rc : wrc;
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
        /* from the record of the area, as f2_read_cs */
        at = (F2_FOFF(f, f->csaddr) << f->fshift) + i * 16U;
        if (ufsd_bc_update(disk, F2_FBLK(f, f->csaddr) + at / F2_BSZ,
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
