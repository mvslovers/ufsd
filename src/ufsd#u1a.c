/* UFSD#U1A.C - format 2: the allocator (cylinder groups, blocks, fragments,
**              inodes)
**
** Plan 2.0, step B.  Follows the logic of the 4.4BSD Fast File System
** (McKusick, Joy, Leffler, Fabry; the sys/ufs/ffs sources of 4.4BSD, FreeBSD
** and NetBSD, BSD licence): ffs_alloc.c.  It is a rewrite for the byte-wise,
** big-endian access of this server, not a copy.  Origin per routine:
**
**   ufsd_f2a_alloc    <- ffs_alloc, ffs_hashalloc, ffs_alloccg, ffs_alloccgblk,
**                        ffs_mapsearch
**   ufsd_f2a_realloc  <- ffs_realloccg, ffs_fragextend
**   ufsd_f2a_free     <- ffs_blkfree, ffs_fragacct
**   ufsd_f2a_ialloc   <- ffs_valloc, ffs_dirpref, ffs_nodealloccg
**   ufsd_f2a_ifree    <- ffs_vfree
**   ufsd_f2a_pref     <- ffs_blkpref (the form without rotational delay)
**
** Left out on purpose: cluster summaries (fs_contigsumsize 0), quotas,
** rotational placement, soft updates, snapshots, the switch between time and
** space optimization (a block is always asked for what it needs, so a file
** that grows by appends moves its tail more often than BSD does and wastes
** less), and the reserve exemption of the superuser (there is none here).
**
** One cylinder group is held at a time (ufsdcg.h).  Every counter moves
** together: the group (cg_cs), the in-core summary (UFSD_F2.cs) and the
** total (UFSD_F2 nbfree ...); the summaries and the totals are written at
** sync (ufsd#u1w.c).  A group that cannot be read or does not look like a
** group fails the call; UFSD_F2.ioerr says which of the two it was.
**
** Storage: nothing of its own.  The group is the cache's, the indirect
** buffer is not used here.  No writable static: this is part of the AC(1)
** module UFSD.
*/

#include "ufsd.h"
#include "ufsdf2.h"
#include <string.h>

typedef unsigned (*A_FN)(UFSD_DISK *d, unsigned cg, unsigned pref,
                         unsigned arg);

/* ---- one bit of a map ---------------------------------------------------- */
#define MAP_ISSET(m, i)  ((m)[(i) >> 3] & (1U << ((i) & 7U)))
#define MAP_SET(m, i)    ((m)[(i) >> 3] |= (unsigned char)(1U << ((i) & 7U)))
#define MAP_CLR(m, i)    ((m)[(i) >> 3] &= (unsigned char)~(1U << ((i) & 7U)))

static inline unsigned
cgbase(const UFSD_F2 *f, unsigned c)
{ return f->fpg * c; }

/* ============================================================
** The group in hand
** ============================================================ */

/* The four tables of a group block: each starts behind the header and ends
** inside the block, and no two share a byte, or a write to one would change
** the other (ufsd#524).  Differences, not sums: the offsets come from the
** disk.  The mount bounds cpg and ipg; fpg is rounded up without adding to
** it. */
static inline int
a_tables(const UFSD_F2 *f, const unsigned char *c)
{
    unsigned off[4];
    unsigned len[4];

    off[0] = f2_get32(c + CG_IUSEDOFF);  len[0] = (f->ipg + 7U) / 8U;
    off[1] = f2_get32(c + CG_FREEOFF);
    len[1] = f->fpg / 8U + (f->fpg % 8U != 0U);
    off[2] = f2_get32(c + CG_BTOTOFF);   len[2] = 4U * f->cpg;
    off[3] = f2_get32(c + CG_BOFF);      len[3] = 2U * f->cpg;

    for (unsigned i = 0U; i < 4U; i++) {
        if (off[i] < CG_HDR_END || off[i] > f->cgsize
            || len[i] > f->cgsize - off[i])
            return 0;
        for (unsigned j = 0U; j < i; j++)
            if (off[i] >= off[j] ? off[i] - off[j] < len[j]
                                 : off[j] - off[i] < len[i])
                return 0;
    }
    return 1;
}

/* The group block of cgx, held, or NULL (f->ioerr says why).  What it shows
** must fit the geometry, so that no offset below leaves the block and no table
** lies over another. */
static unsigned char *
a_cget(UFSD_DISK *d, unsigned cgx)
{
    UFSD_F2       *f = d->f2;
    unsigned char *c;
    int            err;

    c = (unsigned char *)ufsd_cg_get(d, cgx, &err);
    if (!c) {
        f->ioerr = (err == UFSD_RC_BUSY) ? UFSD_RC_IO : err;
        return NULL;
    }
    if (f2_get32(c + CG_MAGIC_AT) != CG_MAGIC || f2_get32(c + CG_CGX) != cgx
        || !a_tables(f, c)) {
        (void)ufsd_cg_put(d, c, 0);
        f->ioerr = UFSD_RC_CORRUPT;
        return NULL;
    }
    return c;
}

static void
a_cput(UFSD_DISK *d, unsigned char *c, int modified)
{
    if (ufsd_cg_put(d, c, modified) != UFSD_RC_OK && modified)
        d->f2->ioerr = UFSD_RC_IO;
}

static inline unsigned char *
a_fmap(const unsigned char *c)
{ return (unsigned char *)c + f2_get32(c + CG_FREEOFF); }

/* The fs_frag bits of the block that starts at group-relative fragment
** fno: a block never straddles a byte, as fs_frag is 1, 2, 4 or 8. */
static inline unsigned
a_bits(const UFSD_F2 *f, const unsigned char *map, unsigned fno)
{
    return ((unsigned)map[fno >> 3] >> (fno & 7U)) & ((1U << f->frag) - 1U);
}

static inline int
a_isblock(const UFSD_F2 *f, const unsigned char *map, unsigned fno)
{ return a_bits(f, map, fno) == (1U << f->frag) - 1U; }

/* Every counter of one kind moves together. */
static void
a_cnt(UFSD_F2 *f, unsigned char *c, unsigned fld, int dlt)
{
    unsigned cgx = f2_get32(c + CG_CGX);

    f2_put32(c + fld, f2_get32(c + fld) + (unsigned)dlt);
    f->dirty = 1;
    switch (fld) {
    case CG_NDIR:   f->cs[cgx].ndir   += dlt; f->ndir   += (unsigned)dlt; break;
    case CG_NBFREE: f->cs[cgx].nbfree += dlt; f->nbfree += (unsigned)dlt; break;
    case CG_NIFREE: f->cs[cgx].nifree += dlt; f->nifree += (unsigned)dlt; break;
    default:        f->cs[cgx].nffree += dlt; f->nffree += (unsigned)dlt; break;
    }
}

/* The per-cylinder count of free blocks (cg_btot, cg_b) of the block that
** starts at group-relative fragment bno. */
static void
a_cyl(const UFSD_F2 *f, unsigned char *c, unsigned bno, int dlt)
{
    unsigned cyl = (bno << f->fsbtodb) / f->spc;
    unsigned char *p;

    if (cyl >= f->cpg) return;
    p = c + f2_get32(c + CG_BTOTOFF) + 4U * cyl;
    f2_put32(p, f2_get32(p) + (unsigned)dlt);
    p = c + f2_get32(c + CG_BOFF) + 2U * cyl;
    f2_put16(p, f2_get16(p) + (unsigned)dlt);
}

/* cg_frsum: one more (cnt = 1) or less (-1) run of each length of the free
** fragments of the block whose fs_frag bits are bits. */
static void
a_fragacct(const UFSD_F2 *f, unsigned char *c, unsigned bits, int cnt)
{
    unsigned i = 0U;
    unsigned n;
    unsigned char *p;

    while (i < f->frag) {
        if (!(bits & (1U << i))) {
            i++;
            continue;
        }
        n = 0U;
        while (i < f->frag && (bits & (1U << i))) {
            n++;
            i++;
        }
        if (n < f->frag) {
            p = c + CG_FRSUM + 4U * n;
            f2_put32(p, f2_get32(p) + (unsigned)cnt);
        }
    }
}

/* ============================================================
** a_mapsearch
**
** A free run of exactly siz fragments (siz == frag: a whole block), starting
** the search at the block that holds fragment gpref of the group, wrapping
** once.  The group-relative fragment number, or -1.
** ============================================================ */
static int
a_mapsearch(const UFSD_F2 *f, unsigned char *c, unsigned gpref, unsigned siz)
{
    const unsigned char *map = a_fmap(c);
    unsigned nblk  = f->fpg >> f->fragshift;
    unsigned blk   = F2_FBLK(f, gpref) % nblk;
    unsigned n;
    unsigned bits;
    unsigned pos;
    unsigned want;

    for (n = 0U; n < nblk; n++, blk++) {
        if (blk == nblk) blk = 0U;
        bits = a_bits(f, map, blk << f->fragshift);
        if (siz == f->frag) {
            if (bits == (1U << f->frag) - 1U) return (int)(blk << f->fragshift);
            continue;
        }
        for (pos = 0U; pos + siz <= f->frag; pos++) {
            want = ((1U << siz) - 1U) << pos;
            if ((bits & want) != want) continue;
            if (pos > 0U && (bits & (1U << (pos - 1U)))) continue;
            if (pos + siz < f->frag && (bits & (1U << (pos + siz)))) continue;
            f2_put32(c + CG_FROTOR, blk << f->fragshift);
            return (int)((blk << f->fragshift) + pos);
        }
    }
    return -1;
}

/* ============================================================
** a_alloccgblk: a whole block of this group; the fragment address or 0.
** ============================================================ */
static unsigned
a_alloccgblk(UFSD_F2 *f, unsigned char *c, unsigned bpref)
{
    unsigned char *map = a_fmap(c);
    unsigned       cgx = f2_get32(c + CG_CGX);
    unsigned       bno;
    int            r;
    unsigned       i;

    if (f2_get32(c + CG_NBFREE) == 0U) return 0U;
    if (bpref == 0U || bpref / f->fpg != cgx) {
        bpref = f2_get32(c + CG_ROTOR);
    } else {
        bpref = (bpref % f->fpg) & ~(f->frag - 1U);
    }
    if (bpref < f->fpg && a_isblock(f, map, bpref)) {
        bno = bpref;
    } else {
        r = a_mapsearch(f, c, bpref, f->frag);
        if (r < 0) return 0U;
        bno = (unsigned)r;
        f2_put32(c + CG_ROTOR, bno);
    }
    for (i = 0U; i < f->frag; i++) MAP_CLR(map, bno + i);
    a_cnt(f, c, CG_NBFREE, -1);
    a_cyl(f, c, bno, -1);
    return cgbase(f, cgx) + bno;
}

/* ============================================================
** a_alloccg: fragments or a block from group cg; the fragment address or 0.
** ============================================================ */
static unsigned
a_alloccg(UFSD_DISK *d, unsigned cg, unsigned bpref, unsigned size)
{
    UFSD_F2       *f = d->f2;
    unsigned char *c;
    unsigned char *map;
    unsigned       frags;
    unsigned       alloc;
    unsigned       bno;
    unsigned       got;
    unsigned       i;
    int            sbno;

    frags = F2_NFRAG(f, size);
    if (f->cs[cg].nbfree == 0 && frags == f->frag) return 0U;
    c = a_cget(d, cg);
    if (!c) return 0U;
    got = 0U;
    map = a_fmap(c);

    if (frags == f->frag) {
        got = a_alloccgblk(f, c, bpref);
    } else {
        for (alloc = frags; alloc < f->frag; alloc++)
            if (f2_get32(c + CG_FRSUM + 4U * alloc) != 0U) break;
        if (alloc == f->frag) {
            /* no partial block fits: break up a whole block */
            got = a_alloccgblk(f, c, bpref);
            if (got != 0U) {
                bno = got % f->fpg;
                for (i = frags; i < f->frag; i++) MAP_SET(map, bno + i);
                a_cnt(f, c, CG_NFFREE, (int)(f->frag - frags));
                f2_put32(c + CG_FRSUM + 4U * (f->frag - frags),
                         f2_get32(c + CG_FRSUM + 4U * (f->frag - frags)) + 1U);
            }
        } else {
            sbno = a_mapsearch(f, c, bpref % f->fpg, alloc);
            if (sbno >= 0) {
                for (i = 0U; i < frags; i++) MAP_CLR(map, (unsigned)sbno + i);
                a_cnt(f, c, CG_NFFREE, -(int)frags);
                f2_put32(c + CG_FRSUM + 4U * alloc,
                         f2_get32(c + CG_FRSUM + 4U * alloc) - 1U);
                if (frags != alloc)
                    f2_put32(c + CG_FRSUM + 4U * (alloc - frags),
                             f2_get32(c + CG_FRSUM + 4U * (alloc - frags)) + 1U);
                got = cgbase(f, cg) + (unsigned)sbno;
            }
        }
    }
    a_cput(d, c, got != 0U);
    return got;
}

/* ============================================================
** a_fragextend: grow the run at bprev in place; bprev, or 0 when the
** fragments behind it are not free or the run would cross a block.
** ============================================================ */
static inline unsigned
a_fragextend(UFSD_DISK *d, unsigned cg, unsigned bprev, unsigned osize,
             unsigned nsize)
{
    UFSD_F2       *f = d->f2;
    unsigned char *c;
    unsigned char *map;
    unsigned       ofr = F2_NFRAG(f, osize);
    unsigned       nfr = F2_NFRAG(f, nsize);
    unsigned       bbase = bprev & (f->frag - 1U);
    unsigned       bno;
    unsigned       i;
    unsigned       ok;

    if ((unsigned)f->cs[cg].nffree < nfr - ofr) return 0U;
    if (bbase + nfr > f->frag) return 0U;
    c = a_cget(d, cg);
    if (!c) return 0U;
    map = a_fmap(c);
    bno = bprev % f->fpg;
    ok  = 1U;
    for (i = ofr; i < nfr; i++)
        if (!MAP_ISSET(map, bno + i)) ok = 0U;
    if (ok) {
        for (i = nfr; i < f->frag - bbase; i++)
            if (!MAP_ISSET(map, bno + i)) break;
        /* the run that started at the end of the old one is now shorter */
        f2_put32(c + CG_FRSUM + 4U * (i - ofr),
                 f2_get32(c + CG_FRSUM + 4U * (i - ofr)) - 1U);
        if (i != nfr)
            f2_put32(c + CG_FRSUM + 4U * (i - nfr),
                     f2_get32(c + CG_FRSUM + 4U * (i - nfr)) + 1U);
        for (i = ofr; i < nfr; i++) {
            MAP_CLR(map, bno + i);
            a_cnt(f, c, CG_NFFREE, -1);
        }
    }
    a_cput(d, c, ok);
    return ok ? bprev : 0U;
}

/* ============================================================
** a_nodealloccg: an inode of group cg; the inode number or 0.
** ============================================================ */
static unsigned
a_nodealloccg(UFSD_DISK *d, unsigned cg, unsigned ipref, unsigned isdir)
{
    UFSD_F2       *f = d->f2;
    unsigned char *c;
    unsigned char *map;
    unsigned       i;
    unsigned       got = 0U;

    if (f->cs[cg].nifree == 0) return 0U;
    c = a_cget(d, cg);
    if (!c) return 0U;
    map = c + f2_get32(c + CG_IUSEDOFF);
    if (ipref != 0U) ipref %= f->ipg;
    if (ipref == 0U || MAP_ISSET(map, ipref)) {
        ipref = f2_get32(c + CG_IROTOR);
        for (i = 0U; i < f->ipg; i++, ipref++) {
            if (ipref >= f->ipg) ipref = 0U;
            if (!MAP_ISSET(map, ipref)) break;
        }
        if (i == f->ipg) ipref = f->ipg;       /* the counts said free */
    }
    if (ipref < f->ipg) {
        MAP_SET(map, ipref);
        f2_put32(c + CG_IROTOR, ipref);
        a_cnt(f, c, CG_NIFREE, -1);
        if (isdir) a_cnt(f, c, CG_NDIR, 1);
        got = cg * f->ipg + ipref;
    }
    a_cput(d, c, got != 0U);
    return got;
}

/* ============================================================
** a_hashalloc: group cg first, then a quadratic rehash, then every group.
** ============================================================ */
static unsigned
a_hashalloc(UFSD_DISK *d, unsigned cg, unsigned pref, unsigned arg, A_FN fn)
{
    unsigned ncg = d->f2->ncg;
    unsigned cgno;
    unsigned i;
    unsigned r;

    r = fn(d, cg, pref, arg);
    if (r != 0U) return r;
    cgno = cg;
    for (i = 1U; i < ncg; i *= 2U) {
        cgno += i;
        if (cgno >= ncg) cgno -= ncg;
        r = fn(d, cgno, 0U, arg);
        if (r != 0U) return r;
    }
    cgno = cg + 2U;
    for (i = 2U; i < ncg; i++) {
        cgno %= ncg;
        r = fn(d, cgno, 0U, arg);
        if (r != 0U) return r;
        cgno++;
    }
    return 0U;
}

/* The answer of a failed allocation: the error the groups gave, else "no
** space" (or "no inodes"). */
static inline int
a_fail(const UFSD_F2 *f, int nospace)
{
    return f->ioerr != 0 ? f->ioerr : nospace;
}

/* Free space above the reserve, in fragments (negative: below it). */
static int
a_freespace(const UFSD_F2 *f)
{
    return (int)((f->nbfree << f->fragshift) + f->nffree)
           - (int)((f->dsize / 100U) * f->minfree
                   + ((f->dsize % 100U) * f->minfree) / 100U);
}

/* ============================================================
** ufsd_f2a_alloc
**
** size is whole fragments, at most a block.  pref is a fragment address the
** block should be near, or 0.  The fragment address of the run, in *bno.
** ============================================================ */
int
ufsd_f2a_alloc(UFSD_DISK *d, unsigned pref, unsigned size, unsigned *bno)
{
    UFSD_F2 *f = d->f2;
    unsigned cg;
    unsigned r;

    *bno = 0U;
    f->ioerr = 0;
    if (size == 0U || size > F2_BSZ || (size & (f->fsize - 1U)) != 0U)
        return UFSD_RC_INVALID;
    if (size == F2_BSZ && f->nbfree == 0U)
        return UFSD_RC_NOSPACE;
    if (a_freespace(f) <= 0) return UFSD_RC_NOSPACE;
    cg = (pref == 0U || pref / f->fpg >= f->ncg) ? 0U : pref / f->fpg;
    r = a_hashalloc(d, cg, pref, size, a_alloccg);
    if (r == 0U) return a_fail(f, UFSD_RC_NOSPACE);
    *bno = r;
    return UFSD_RC_OK;
}

/* ============================================================
** ufsd_f2a_free: give back size bytes at fragment address bno.
** ============================================================ */
int
ufsd_f2a_free(UFSD_DISK *d, unsigned bno, unsigned size)
{
    UFSD_F2       *f = d->f2;
    unsigned char *c;
    unsigned char *map;
    unsigned       frags;
    unsigned       bbase;
    unsigned       i;
    int            rc = UFSD_RC_OK;

    f->ioerr = 0;
    frags = F2_NFRAG(f, size);
    if (size == 0U || size > F2_BSZ || (size & (f->fsize - 1U)) != 0U
        || (bno & (f->frag - 1U)) + frags > f->frag || bno >= f->size)
        return UFSD_RC_INVALID;
    c = a_cget(d, bno / f->fpg);
    if (!c) return f->ioerr;
    map = a_fmap(c);
    bno %= f->fpg;
    if (frags == f->frag) {
        if (a_isblock(f, map, bno)) {
            rc = UFSD_RC_CORRUPT;               /* freeing a free block */
        } else {
            for (i = 0U; i < f->frag; i++) MAP_SET(map, bno + i);
            a_cnt(f, c, CG_NBFREE, 1);
            a_cyl(f, c, bno, 1);
        }
    } else {
        bbase = bno - (bno & (f->frag - 1U));
        for (i = 0U; i < frags; i++)
            if (MAP_ISSET(map, bno + i)) rc = UFSD_RC_CORRUPT;
        if (rc == UFSD_RC_OK) {
            a_fragacct(f, c, a_bits(f, map, bbase), -1);
            for (i = 0U; i < frags; i++) MAP_SET(map, bno + i);
            a_cnt(f, c, CG_NFFREE, (int)frags);
            a_fragacct(f, c, a_bits(f, map, bbase), 1);
            if (a_isblock(f, map, bbase)) {     /* the block is whole again */
                a_cnt(f, c, CG_NFFREE, -(int)f->frag);
                a_cnt(f, c, CG_NBFREE, 1);
                a_cyl(f, c, bbase, 1);
            }
        }
    }
    a_cput(d, c, rc == UFSD_RC_OK);
    return rc != UFSD_RC_OK ? rc : f->ioerr;
}

/* ============================================================
** ufsd_f2a_realloc
**
** Grow the run of osize bytes at fragment address bprev to nsize bytes:
** in place when the fragments behind it are free, else a new run (*moved
** is 1, and the caller copies the old data and then frees bprev).  *bno is
** the fragment address of the grown run.
** ============================================================ */
int
ufsd_f2a_realloc(UFSD_DISK *d, unsigned bprev, unsigned pref, unsigned osize,
                 unsigned nsize, unsigned *bno, int *moved)
{
    UFSD_F2 *f = d->f2;
    unsigned cg;
    unsigned nb;

    *bno   = 0U;
    *moved = 0;
    f->ioerr = 0;
    /* A block pointer of the disk into a group the volume does not have:
    ** f->cs has no entry for it (fs_size is a value of the disk too). */
    if (bprev / f->fpg >= f->ncg) return UFSD_RC_CORRUPT;
    if (osize == 0U || nsize > F2_BSZ || nsize <= osize
        || (osize & (f->fsize - 1U)) != 0U || (nsize & (f->fsize - 1U)) != 0U
        || bprev == 0U || bprev >= f->size)
        return UFSD_RC_INVALID;
    /* A run never crosses a block: the caller copies osize bytes out of one. */
    if (F2_FOFF(f, bprev) + F2_NFRAG(f, osize) > f->frag)
        return UFSD_RC_CORRUPT;
    if (a_freespace(f) <= 0) return UFSD_RC_NOSPACE;
    cg = bprev / f->fpg;
    nb = a_fragextend(d, cg, bprev, osize, nsize);
    if (nb == 0U && f->ioerr != 0) return f->ioerr;
    if (nb != 0U) {
        *bno = nb;
        return UFSD_RC_OK;
    }
    nb = a_hashalloc(d, cg, pref, nsize, a_alloccg);
    if (nb == 0U) return a_fail(f, UFSD_RC_NOSPACE);
    *bno   = nb;
    *moved = 1;
    return UFSD_RC_OK;
}

/* ============================================================
** ufsd_f2a_pref: where the next block of a file should go (a fragment
** address, 0 for "anywhere").  indx is the block's place in the pointer
** array it is entered in (the inode's, or an indirect block's) and prev the
** pointer before it, 0 for none: the block after the one before it, else the
** start of the group of the inode.  BSD moves a file to another group every
** fs_maxbpg blocks so that one file does not fill its group; here a file
** moves when its group is full, which costs placement and nothing else.
** ============================================================ */
unsigned
ufsd_f2a_pref(UFSD_DISK *d, unsigned ino, unsigned lbn, unsigned indx,
              unsigned prev)
{
    const UFSD_F2 *f = d->f2;

    (void)lbn;
    (void)indx;
    if (prev != 0U) return prev + f->frag;
    return cgbase(f, ino / f->ipg) + f->frag;
}

/* A group for a new directory: the fewest directories among the groups with
** at least the average of free inodes and free blocks (an inode number). */
static inline unsigned
a_dirpref(const UFSD_F2 *f)
{
    int      avgifree = (int)(f->nifree / f->ncg);
    int      avgbfree = (int)(f->nbfree / f->ncg);
    int      minndir  = (int)f->ipg;
    unsigned cg;
    unsigned mincg = 0U;

    for (cg = 0U; cg < f->ncg; cg++)
        if (f->cs[cg].ndir < minndir && f->cs[cg].nifree >= avgifree
            && f->cs[cg].nbfree >= avgbfree) {
            mincg  = cg;
            minndir = f->cs[cg].ndir;
        }
    return f->ipg * mincg;
}

/* ============================================================
** ufsd_f2a_ialloc / ufsd_f2a_ifree
**
** Take an inode, near parent (a directory goes to a group of its own).  Give
** it back; isdir says which count to take it from.  The caller has zeroed
** the inode on disk (ufsd_f2_ino_free).
** ============================================================ */
int
ufsd_f2a_ialloc(UFSD_DISK *d, unsigned parent, int isdir, unsigned *ino)
{
    UFSD_F2 *f = d->f2;
    unsigned ipref;
    unsigned r;

    *ino = 0U;
    f->ioerr = 0;
    if (f->nifree == 0U) return UFSD_RC_NOINODES;
    ipref = isdir ? a_dirpref(f) : parent;
    r = a_hashalloc(d, ipref / f->ipg, ipref, (unsigned)isdir, a_nodealloccg);
    if (r == 0U) return a_fail(f, UFSD_RC_NOINODES);
    *ino = r;
    return UFSD_RC_OK;
}

int
ufsd_f2a_ifree(UFSD_DISK *d, unsigned ino, int isdir)
{
    UFSD_F2       *f = d->f2;
    unsigned char *c;
    unsigned char *map;
    int            rc = UFSD_RC_OK;

    f->ioerr = 0;
    if (ino >= f->ipg * f->ncg) return UFSD_RC_INVALID;
    c = a_cget(d, ino / f->ipg);
    if (!c) return f->ioerr;
    map = c + f2_get32(c + CG_IUSEDOFF);
    ino %= f->ipg;
    if (!MAP_ISSET(map, ino)) {
        rc = UFSD_RC_CORRUPT;                   /* freeing a free inode */
    } else {
        MAP_CLR(map, ino);
        if (ino < f2_get32(c + CG_IROTOR)) f2_put32(c + CG_IROTOR, ino);
        a_cnt(f, c, CG_NIFREE, 1);
        if (isdir) a_cnt(f, c, CG_NDIR, -1);
    }
    a_cput(d, c, rc == UFSD_RC_OK);
    return rc != UFSD_RC_OK ? rc : f->ioerr;
}
