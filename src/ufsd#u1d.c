/* UFSD#U1D.C - format 2: writing directories and symbolic links
**
** Plan 2.0, step B.  A directory is a file of 512-byte chunks, each filled
** to its end by entries (inode, record length, type, name length, name; the
** 4.4BSD struct direct).  The way an entry is found, split, merged and
** removed follows ufs_lookup.c, ufs_dirent and ufs_direnter of the 4.4BSD
** sources (BSD licence); a rewrite for this server, not a copy.
**
** ufsd_f2_dir_make      the first chunk of a new directory     (UFSD@U13)
** ufsd_f2_dir_add       enter a name                           (UFSD@U14)
** ufsd_f2_dir_remove    take a name out                        (UFSD@U15)
** ufsd_f2_dir_reparent  point ".." elsewhere                   (UFSD@U16)
** ufsd_f2_link_make     a symbolic link's target               (UFSD@U17)
**
** An entry that is free has inode 0; the space of a removed entry goes to
** the one before it in its chunk, or, at the start of a chunk, stays as a
** free entry.  A name is entered into the first entry with room for it,
** else the directory grows by one chunk.  Names are stored as received.
**
** Storage: one block buffer a call.  No writable static: this is part of
** the AC(1) module UFSD.
*/

#include "ufsd.h"
#include "ufsdf2.h"
#include <string.h>
#include <stdlib.h>

/* The d_type of an inode of the given mode. */
static unsigned
de_type(unsigned mode)
{
    switch (mode & UFSD_IFMT) {
    case UFSD_IFDIR: return DT_DIR;
    case UFSD_IFLNK: return DT_LNK;
    default:         return DT_REG;
    }
}

/* Put one entry at e: inode, record length, type, name. */
static void
de_put(unsigned char *e, unsigned ino, unsigned reclen, unsigned type,
       const char *name, unsigned namlen)
{
    f2_put32(e, ino);
    f2_put16(e + 4U, reclen);
    e[6] = (unsigned char)type;
    e[7] = (unsigned char)namlen;
    memcpy(e + DE_FIXED, name, namlen);
    e[DE_FIXED + namlen] = '\0';
}

/* ============================================================
** ufsd_f2_dir_make
** ============================================================ */
int
ufsd_f2_dir_make(UFSD_DISK *disk, unsigned self, unsigned parent,
                 UFSD_DINODE *dino)
{
    unsigned char chunk[F2_DIRBLK];
    unsigned      phys;
    int           fresh;
    int           rc;

    dino->filesize = 0U;
    rc = ufsd_f2_balloc(disk, self, dino, 0U, F2_DIRBLK, &phys, &fresh);
    if (rc != UFSD_RC_OK) return rc;

    memset(chunk, 0, sizeof chunk);
    de_put(chunk, self, 12U, DT_DIR, ".", 1U);
    de_put(chunk + 12U, parent, F2_DIRBLK - 12U, DT_DIR, "..", 2U);
    if (fresh) {                                /* fsize 4096: not a layout */
        (void)ufsd_f2_bmap_free_all(disk, dino);
        return UFSD_RC_IO;
    }
    rc = ufsd_f2_run_write(disk, phys, 0U, chunk, F2_DIRBLK);
    if (rc != UFSD_RC_OK) {
        (void)ufsd_f2_bmap_free_all(disk, dino);
        return rc;
    }
    dino->filesize = F2_DIRBLK;
    return UFSD_RC_OK;
}

/* ============================================================
** The chunk in hand: the block that holds it, read once for a run of
** chunks of the same block.
** ============================================================ */
typedef struct dwalk {
    UFSD_DISK   *disk;
    UFSD_DINODE  dino;
    UFSD_BMWALK  w;
    unsigned char *buf;          /* block lbn, from its first byte on      */
    unsigned     lbn;            /* logical block in buf, or ~0            */
    unsigned     phys;           /* its fragment address, 0 = a hole       */
} DWALK;

static int
dw_open(DWALK *d, UFSD_DISK *disk, unsigned dir_ino)
{
    memset(d, 0, sizeof *d);
    d->disk = disk;
    d->lbn  = (unsigned)-1;
    if (ufsd_f2_ino_read(disk, dir_ino, &d->dino) != UFSD_RC_OK)
        return UFSD_RC_IO;
    if ((d->dino.mode & UFSD_IFMT) != UFSD_IFDIR) return UFSD_RC_NOTDIR;
    d->buf = (unsigned char *)f2_workbuf(disk, F2_BSZ);
    if (!d->buf) return UFSD_RC_IO;
    ufsd_bmap_init(&d->w, disk, &d->dino);
    return UFSD_RC_OK;
}

static void
dw_close(DWALK *d)
{
    ufsd_bmap_end(&d->w);
    free(d->buf);
}

/* Block lbn into d->buf; d->phys is 0 for a hole. */
static int
dw_block(DWALK *d, unsigned lbn)
{
    int rc;

    if (d->lbn == lbn) return UFSD_RC_OK;
    d->lbn = (unsigned)-1;
    /* every change of an entry goes to a block this has read (ufsd#555) */
    rc = ufsd_f2_bmap_write(&d->w, lbn, &d->phys);
    if (rc != UFSD_RC_OK) return rc;
    if (d->phys != 0U
        && ufsd_f2_data_read(d->disk, d->phys, d->buf) != UFSD_RC_OK)
        return UFSD_RC_IO;
    d->lbn = lbn;
    return UFSD_RC_OK;
}

/* The entry at byte p of the directory has a sane header: it lies inside its
** chunk, its length is a multiple of 4 and holds its name. */
static int
de_ok(const unsigned char *e, unsigned boff, unsigned cend)
{
    unsigned reclen = f2_get16(e + 4U);

    return boff + DE_FIXED <= cend && reclen >= DE_FIXED
           && (reclen & 3U) == 0U && boff + reclen <= cend
           && DE_FIXED + e[7] <= reclen;
}

/* ============================================================
** dir_find_space: the first entry with room for need bytes, in the chunk
** that starts at byte p of the directory.  Returns the offset of that
** entry in the block, or -1.
** ============================================================ */
static int
dir_space(const unsigned char *buf, unsigned boff, unsigned need)
{
    unsigned cend = boff + F2_DIRBLK;
    unsigned off  = boff;
    unsigned reclen;
    unsigned used;

    while (off < cend) {
        if (!de_ok(buf + off, off, cend)) return -1;    /* a damaged chunk */
        reclen = f2_get16(buf + off + 4U);
        used   = f2_get32(buf + off) != 0U ? F2_DIRSIZ(buf[off + 7U]) : 0U;
        if (reclen - used >= need) return (int)off;
        off += reclen;
    }
    return -1;
}

/* Enter the name in the entry at boff of the block in hand: into it when it
** is free, else split it.  The bytes that change go to disk. */
static int
dir_fill(DWALK *d, unsigned boff, unsigned ino, unsigned type,
         const char *name, unsigned namlen)
{
    unsigned char  e[8 + 256];
    unsigned char *old = d->buf + boff;
    unsigned       reclen = f2_get16(old + 4U);
    unsigned       used;
    unsigned       at = boff;
    unsigned       rec = reclen;
    int            rc;

    if (f2_get32(old) != 0U) {                  /* split: the old entry stays */
        used = F2_DIRSIZ(old[7]);
        f2_put16(old + 4U, used);
        rc = ufsd_f2_run_write(d->disk, d->phys, boff + 4U, old + 4U, 2U);
        if (rc != UFSD_RC_OK) return rc;
        at  = boff + used;
        rec = reclen - used;
    }
    memset(e, 0, sizeof e);
    de_put(e, ino, rec, type, name, namlen);
    return ufsd_f2_run_write(d->disk, d->phys, at, e,
                             DE_FIXED + namlen + 1U);
}

/* Append a chunk holding only the name. */
static int
dir_grow(DWALK *d, unsigned dir_ino, unsigned ino, unsigned type,
         const char *name, unsigned namlen)
{
    const unsigned bsz = F2_BSZ;
    unsigned       size = d->dino.filesize;
    unsigned       boff = size % bsz;
    unsigned       phys;
    int            fresh;
    int            rc;
    unsigned char *c = d->buf;

    rc = ufsd_f2_balloc(d->disk, dir_ino, &d->dino, size / bsz,
                        boff + F2_DIRBLK, &phys, &fresh);
    if (rc != UFSD_RC_OK) return rc;
    memset(c, 0, bsz);
    de_put(c + boff, ino, F2_DIRBLK, type, name, namlen);
    d->lbn = (unsigned)-1;
    if (fresh) rc = ufsd_f2_data_write(d->disk, phys, c);
    else       rc = ufsd_f2_run_write(d->disk, phys, boff, c + boff, F2_DIRBLK);
    if (rc != UFSD_RC_OK) return rc;
    d->dino.filesize = size + F2_DIRBLK;
    return ufsd_f2_ino_write(d->disk, dir_ino, &d->dino);
}

/* ============================================================
** ufsd_f2_dir_add
**
** The type of the entry is taken from the inode it names, which the caller
** has written.  The name is not looked up first: the caller did.
** ============================================================ */
int
ufsd_f2_dir_add(UFSD_DISK *disk, unsigned dir_ino, const char *name,
                unsigned ino)
{
    DWALK       d;
    UFSD_DINODE cino;
    unsigned    namlen;
    const unsigned bsz = F2_BSZ;
    unsigned    p;
    unsigned    type;
    int         at;
    int         rc;

    if (!name || dir_ino == 0U || ino == 0U) return UFSD_RC_INVALID;
    namlen = (unsigned)strlen(name);
    if (namlen == 0U || namlen > UFSD_NAME_MAX_ANY) return UFSD_RC_NAMETOOLONG;
    if (ufsd_f2_ino_read(disk, ino, &cino) != UFSD_RC_OK) return UFSD_RC_IO;
    type = de_type(cino.mode);

    rc = dw_open(&d, disk, dir_ino);
    if (rc != UFSD_RC_OK) return rc;            /* nothing is held yet */
    for (p = 0U; p < d.dino.filesize; p += F2_DIRBLK) {
        rc = dw_block(&d, p / bsz);
        if (rc != UFSD_RC_OK) goto done;
        if (d.phys == 0U) continue;
        at = dir_space(d.buf, p % bsz, F2_DIRSIZ(namlen));
        if (at >= 0) {
            rc = dir_fill(&d, (unsigned)at, ino, type, name, namlen);
            goto done;
        }
    }
    rc = dir_grow(&d, dir_ino, ino, type, name, namlen);
done:
    dw_close(&d);
    return rc;
}

/* ============================================================
** ufsd_f2_dir_remove
** ============================================================ */
int
ufsd_f2_dir_remove(UFSD_DISK *disk, unsigned dir_ino, const char *name)
{
    DWALK          d;
    const unsigned bsz = F2_BSZ;
    unsigned       namlen;
    unsigned       p;
    unsigned       off;
    unsigned       cend;
    unsigned       prev;
    unsigned       reclen;
    unsigned char  v[4];
    int            rc;

    if (!name || dir_ino == 0U) return UFSD_RC_INVALID;
    namlen = (unsigned)strlen(name);
    rc = dw_open(&d, disk, dir_ino);
    if (rc != UFSD_RC_OK) return rc;
    rc = UFSD_RC_NOFILE;
    for (p = 0U; p < d.dino.filesize && rc == UFSD_RC_NOFILE; p += F2_DIRBLK) {
        int err = dw_block(&d, p / bsz);

        if (err != UFSD_RC_OK) { rc = err; break; }
        if (d.phys == 0U) continue;
        off  = p % bsz;
        cend = off + F2_DIRBLK;
        prev = cend;
        while (off < cend && de_ok(d.buf + off, off, cend)) {
            reclen = f2_get16(d.buf + off + 4U);
            if (f2_get32(d.buf + off) != 0U && d.buf[off + 7U] == namlen
                && memcmp(d.buf + off + DE_FIXED, name, namlen) == 0) {
                if (prev != cend) {             /* join it to the one before */
                    f2_put16(v, f2_get16(d.buf + prev + 4U) + reclen);
                    rc = ufsd_f2_run_write(disk, d.phys, prev + 4U, v, 2U);
                } else {                        /* first in the chunk: free  */
                    f2_put32(v, 0U);
                    rc = ufsd_f2_run_write(disk, d.phys, off, v, 4U);
                }
                break;
            }
            prev = off;
            off += reclen;
        }
    }
    dw_close(&d);
    return rc;
}

/* ============================================================
** ufsd_f2_dir_reparent: ".." is the second entry of the first chunk.
** ============================================================ */
int
ufsd_f2_dir_reparent(UFSD_DISK *disk, unsigned dir_ino, unsigned parent)
{
    DWALK         d;
    unsigned char v[4];
    int           rc;

    rc = dw_open(&d, disk, dir_ino);
    if (rc != UFSD_RC_OK) return UFSD_RC_IO;
    rc = dw_block(&d, 0U);
    if (rc == UFSD_RC_OK
        && (d.phys == 0U || d.dino.filesize < F2_DIRBLK
            || f2_get16(d.buf + 4U) != 12U || d.buf[12 + 7] != 2U
            || memcmp(d.buf + 12 + DE_FIXED, "..", 2) != 0))
        rc = UFSD_RC_IO;
    if (rc == UFSD_RC_OK) {
        f2_put32(v, parent);
        rc = ufsd_f2_run_write(disk, d.phys, 12U, v, 4U);
    }
    dw_close(&d);
    return rc;
}

/* ============================================================
** ufsd_f2_link_make
**
** A target shorter than fs_maxsymlinklen lives in the pointer words of the
** inode (a fast symbolic link, 59 bytes at most); a longer one in a run of
** fragments of its own.
** ============================================================ */
int
ufsd_f2_link_make(UFSD_DISK *disk, const char *target, unsigned tlen,
                  UFSD_DINODE *dino)
{
    const UFSD_F2 *f = disk->f2;
    const unsigned bsz = F2_BSZ;
    unsigned       phys;
    char          *blk;
    int            fresh;
    int            rc;

    if (tlen < f->symlen) {
        memset(dino->addr, 0, F2_FASTLINK);
        memcpy(dino->addr, target, tlen);
        dino->filesize = tlen;
        return UFSD_RC_OK;
    }
    dino->filesize = 0U;
    rc = ufsd_f2_balloc(disk, 0U, dino, 0U, tlen, &phys, &fresh);
    if (rc != UFSD_RC_OK) return rc;
    dino->filesize = tlen;
    if (fresh) {
        blk = (char *)f2_workbuf(disk, bsz);
        if (!blk) rc = UFSD_RC_IO;
        else {
            memset(blk, 0, bsz);
            memcpy(blk, target, tlen);
            rc = ufsd_f2_data_write(disk, phys, blk);
            free(blk);
        }
    } else {
        rc = ufsd_f2_run_write(disk, phys, 0U, target, tlen);
    }
    if (rc != UFSD_RC_OK) {
        (void)ufsd_f2_bmap_free_all(disk, dino);
        return rc;
    }
    return UFSD_RC_OK;
}
