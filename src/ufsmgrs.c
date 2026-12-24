/* UFSMGRS.C - UFSMIGR: the reader of a format 1 disk
**
** The server carries no format 1 any more (2.0.0), so UFSMIGR reads the old
** disk with code of its own, and only reads it: nothing here writes, and the
** callback it is given has no write.  The layout is internals/ufsdisk-spec.md
** (sections 3 to 6, 11); everything is big-endian and read byte by byte, so
** the code is the same on the host and on MVS.
**
**   sector 0   boot block: type 2, check 0xFFFF - type
**   sector 1   superblock: first data sector, volume size, inodes per sector,
**              log2 of the block size, the inode list (sector 2)
**   sector 2.. the inode list, 128 bytes an inode, inode 1 first
**   data       file blocks; a directory is blocks of 64-byte entries
**
** Storage: the reader (one allocation: the control block and four records, an
** inode sector, a directory block and one indirect block of each level).
*/

#include "ufsmigr.h"
#include <stdlib.h>
#include <string.h>

#define F1_BOOT_TYPE   2U
#define F1_INODE_SIZE  128U
#define F1_DIRENT_SIZE 64U
#define F1_ILIST_SEC   2U
#define F1_NDIRECT     16U          /* addr[0..15]                         */
#define F1_SINDIRECT   16U          /* addr[16]                            */
#define F1_DINDIRECT   17U          /* addr[17]                            */

#define F1_NOREC       0xFFFFFFFFU  /* "nothing cached"                    */

struct mig_src {
    MIG_READFN rd;
    void      *arg;
    unsigned   blksize;
    unsigned   ipb;                 /* inodes per record                   */
    unsigned   dstart;              /* first data record                   */
    unsigned   vsize;               /* records of the volume               */
    unsigned   ninodes;
    unsigned char *ibuf;            /* the inode record in hand            */
    unsigned char *dbuf;            /* the directory block in hand         */
    unsigned char *l1buf;           /* an indirect block (single)          */
    unsigned char *l2buf;           /* the double indirect block           */
    unsigned   isec, dsec, l1sec, l2sec;
};

static unsigned
be16(const unsigned char *p)
{
    return ((unsigned)p[0] << 8) | p[1];
}

static unsigned
be32(const unsigned char *p)
{
    return ((unsigned)p[0] << 24) | ((unsigned)p[1] << 16)
         | ((unsigned)p[2] << 8) | p[3];
}

/* ============================================================
** Open
** ============================================================ */
int
migs_open(MIG_SRC **out, MIG_READFN rd, void *arg, unsigned blksize)
{
    MIG_SRC       *s;
    unsigned char *rec;
    unsigned       shift;
    unsigned       type;
    unsigned       check;
    int            rc = MIGS_OK;

    *out = NULL;
    if (blksize < 512U || blksize > 32768U || (blksize & (blksize - 1U)) != 0U)
        return MIGS_BADSB;

    s = (MIG_SRC *)calloc(1U, sizeof *s + 5U * (size_t)blksize);
    if (!s) return MIGS_NOMEM;
    s->rd      = rd;
    s->arg     = arg;
    s->blksize = blksize;
    rec        = (unsigned char *)(s + 1);
    s->ibuf    = rec + 1U * (size_t)blksize;
    s->dbuf    = rec + 2U * (size_t)blksize;
    s->l1buf   = rec + 3U * (size_t)blksize;
    s->l2buf   = rec + 4U * (size_t)blksize;
    s->isec  = F1_NOREC;
    s->dsec  = F1_NOREC;
    s->l1sec = F1_NOREC;
    s->l2sec = F1_NOREC;

    if (rd(arg, 0U, rec) != 0) { rc = MIGS_IO; goto fail; }
    type  = be16(rec);
    check = be16(rec + 2U);
    if (type != F1_BOOT_TYPE || type + check != 0xFFFFU) {
        rc = MIGS_NOTF1;
        goto fail;
    }

    if (rd(arg, 1U, rec) != 0) { rc = MIGS_IO; goto fail; }
    s->dstart = be32(rec + 0x000U);
    s->vsize  = be32(rec + 0x004U);
    s->ipb    = be32(rec + 0x1F0U);
    shift     = be32(rec + 0x1F4U);

    /* The checks of a mount (spec section 11), and that the inodes fill the
    ** record: the position of an inode is worked out from it. */
    if (s->vsize == 0U || s->dstart < F1_ILIST_SEC || s->dstart >= s->vsize
        || s->ipb == 0U || s->ipb * F1_INODE_SIZE != blksize
        || shift == 0U || shift > 15U || (1U << shift) != blksize
        || be32(rec + 0x1F8U) != F1_ILIST_SEC) {
        rc = MIGS_BADSB;
        goto fail;
    }
    s->ninodes = (s->dstart - F1_ILIST_SEC) * s->ipb;
    *out = s;
    return MIGS_OK;

fail:
    free(s);
    return rc;
}

void
migs_close(MIG_SRC *s)
{
    free(s);
}

unsigned
migs_blksize(const MIG_SRC *s)
{
    return s->blksize;
}

unsigned
migs_ninodes(const MIG_SRC *s)
{
    return s->ninodes;
}

/* ============================================================
** Times
**
** UFSTIMEV is two words: seconds and microseconds (the second word is below
** 1,000,000), or milliseconds in 64 bits.  The milliseconds are divided by
** 1000 without a 64-bit type: the high word, then the low word in two steps
** of 16 bits, each leaving a remainder below 1000.
** ============================================================ */
static void
f1_time(const unsigned char *p, unsigned *sec, unsigned *usec,
        unsigned char *clamped)
{
    unsigned w0 = be32(p);
    unsigned w1 = be32(p + 4U);
    unsigned hi;
    unsigned lo;
    unsigned rem;
    unsigned cur;
    unsigned q1;

    if (w1 < 1000000U) {
        *sec  = w0;
        *usec = w1;
    } else {
        hi  = w0 / 1000U;
        rem = w0 % 1000U;
        cur = rem * 65536U + (w1 >> 16);
        q1  = cur / 1000U;
        rem = cur % 1000U;
        cur = rem * 65536U + (w1 & 0xFFFFU);
        lo  = (q1 << 16) + cur / 1000U;
        rem = cur % 1000U;
        *usec = rem * 1000U;
        if (hi != 0U) {
            *sec = MIG_TIME_MAX + 1U;       /* beyond 2038: cut below */
        } else {
            *sec = lo;
        }
    }
    if (*sec > MIG_TIME_MAX) {
        *sec = MIG_TIME_MAX;                /* the microseconds stay, as in ufsd-utils */
        (*clamped)++;
    }
}

/* ============================================================
** Inodes
** ============================================================ */
static int
f1_record(MIG_SRC *s, unsigned rec, unsigned char *buf, unsigned *have)
{
    if (*have == rec) return MIGS_OK;
    *have = F1_NOREC;
    if (s->rd(s->arg, rec, buf) != 0) return MIGS_IO;
    *have = rec;
    return MIGS_OK;
}

int
migs_inode(MIG_SRC *s, unsigned ino, MIG_INODE *out)
{
    const unsigned char *p;
    unsigned             i;
    int                  rc;

    if (ino < 1U || ino > s->ninodes) return MIGS_BADINO;
    rc = f1_record(s, F1_ILIST_SEC + (ino - 1U) / s->ipb, s->ibuf, &s->isec);
    if (rc != MIGS_OK) return rc;
    p = s->ibuf + ((ino - 1U) % s->ipb) * F1_INODE_SIZE;

    memset(out, 0, sizeof *out);
    out->mode  = (unsigned short)be16(p);
    out->nlink = (unsigned short)be16(p + 2U);
    out->size  = be32(p + 4U);
    f1_time(p + 0x08U, &out->sec[MIG_T_CTIME], &out->usec[MIG_T_CTIME], &out->clamped);
    f1_time(p + 0x10U, &out->sec[MIG_T_MTIME], &out->usec[MIG_T_MTIME], &out->clamped);
    f1_time(p + 0x18U, &out->sec[MIG_T_ATIME], &out->usec[MIG_T_ATIME], &out->clamped);
    memcpy(out->owner, p + 0x20U, 8U);
    memcpy(out->group, p + 0x29U, 8U);
    /* The names end at the first zero or blank. */
    for (i = 0U; i < 8U && out->owner[i] != '\0' && out->owner[i] != ' '; i++)
        ;
    out->owner[i] = '\0';
    for (i = 0U; i < 8U && out->group[i] != '\0' && out->group[i] != ' '; i++)
        ;
    out->group[i] = '\0';
    out->codepage = (unsigned short)be16(p + 0x32U);
    for (i = 0U; i < UFSD_NADDR; i++)
        out->addr[i] = be32(p + 0x34U + 4U * i);
    return MIGS_OK;
}

/* ============================================================
** The block map: direct, single and double indirect
** ============================================================ */
static int
f1_ptr(const MIG_SRC *s, unsigned phys)
{
    return phys == 0U || (phys >= s->dstart && phys < s->vsize);
}

/* The entry idx of the indirect block at record rec, held in buf. */
static int
f1_indirect(MIG_SRC *s, unsigned rec, unsigned char *buf, unsigned *have,
            unsigned idx, unsigned *out)
{
    int rc;

    if (!f1_ptr(s, rec)) return MIGS_BADBLK;
    rc = f1_record(s, rec, buf, have);
    if (rc != MIGS_OK) return rc;
    *out = be32(buf + 4U * idx);
    return f1_ptr(s, *out) ? MIGS_OK : MIGS_BADBLK;
}

int
migs_bmap(MIG_SRC *s, const MIG_INODE *in, unsigned lbn, unsigned *phys)
{
    unsigned n = s->blksize / 4U;
    unsigned mid;
    int      rc;

    *phys = 0U;
    if (lbn < F1_NDIRECT) {
        *phys = in->addr[lbn];
        return f1_ptr(s, *phys) ? MIGS_OK : MIGS_BADBLK;
    }
    lbn -= F1_NDIRECT;
    if (lbn < n) {
        if (in->addr[F1_SINDIRECT] == 0U) return MIGS_OK;
        return f1_indirect(s, in->addr[F1_SINDIRECT], s->l1buf, &s->l1sec,
                           lbn, phys);
    }
    lbn -= n;
    if (lbn < n * n) {
        if (in->addr[F1_DINDIRECT] == 0U) return MIGS_OK;
        rc = f1_indirect(s, in->addr[F1_DINDIRECT], s->l2buf, &s->l2sec,
                         lbn / n, &mid);
        if (rc != MIGS_OK || mid == 0U) return rc;
        return f1_indirect(s, mid, s->l1buf, &s->l1sec, lbn % n, phys);
    }
    return MIGS_OK;                 /* past the double indirect block: a hole */
}

int
migs_data(MIG_SRC *s, unsigned phys, void *buf)
{
    if (phys == 0U) {
        memset(buf, 0, s->blksize);
        return MIGS_OK;
    }
    if (phys < s->dstart || phys >= s->vsize) return MIGS_BADBLK;
    return s->rd(s->arg, phys, buf) == 0 ? MIGS_OK : MIGS_IO;
}

/* ============================================================
** Directories
** ============================================================ */
int
migs_dir_next(MIG_SRC *s, const MIG_INODE *dir, MIG_DIRPOS *pos,
              unsigned *ino, char *name)
{
    unsigned nde  = s->blksize / F1_DIRENT_SIZE;
    unsigned nblk = dir->size / s->blksize + (dir->size % s->blksize != 0U);
    unsigned phys;
    unsigned i;
    int      rc;

    while (pos->lbn < nblk) {
        rc = migs_bmap(s, dir, pos->lbn, &phys);
        if (rc != MIGS_OK) return rc;
        if (phys == 0U) {
            pos->lbn++;
            pos->idx = 0U;
            continue;
        }
        /* The block of the directory may have been replaced by a descent
        ** into a subdirectory: the cache says. */
        rc = f1_record(s, phys, s->dbuf, &s->dsec);
        if (rc != MIGS_OK) return rc;
        while (pos->idx < nde) {
            const unsigned char *e = s->dbuf + pos->idx * F1_DIRENT_SIZE;

            pos->idx++;
            *ino = be32(e);
            if (*ino == 0U) continue;
            for (i = 0U; i < 60U && e[4U + i] != '\0'; i++)
                ;
            if (i == 0U || i > MIGS_NAME_MAX) return MIGS_BADDIR;
            memcpy(name, e + 4U, i);
            name[i] = '\0';
            return MIGS_OK;
        }
        pos->lbn++;
        pos->idx = 0U;
    }
    return MIGS_END;
}

/* ============================================================
** Symbolic links: the target is the first block, filesize bytes of it
** ============================================================ */
int
migs_link(MIG_SRC *s, const MIG_INODE *in, char *buf, unsigned bufsz,
          unsigned *len)
{
    unsigned char *blk;
    unsigned       i;
    int            rc;

    *len = 0U;
    if (in->size == 0U || in->size > s->blksize || in->size >= bufsz
        || in->addr[0] == 0U)
        return MIGS_BADBLK;
    blk = (unsigned char *)malloc(s->blksize);
    if (!blk) return MIGS_NOMEM;
    rc = migs_data(s, in->addr[0], blk);
    if (rc == MIGS_OK) {
        for (i = 0U; i < in->size; i++)
            if (blk[i] == 0U) { rc = MIGS_BADBLK; break; }
    }
    if (rc == MIGS_OK) {
        memcpy(buf, blk, in->size);
        buf[in->size] = '\0';
        *len = in->size;
    }
    free(blk);
    return rc;
}
