/* UFSD#U1.C - format 2: reading a 4.4BSD UFS1 disk
**
** Plan 2.0, step B.  A UFS1 file system is big-endian, with 4096-byte blocks
** cut into fragments (1024 bytes by default); a disk is a BDAM data set whose
** record is one block.  This file reads it: mount, inode, block map, directory
** lookup and listing, symbolic links, totals.  It writes nothing; the layer
** above (ufsdfs.h) refuses every write of a format 2 disk.
**
** ufsd_f2_mount      read and check the superblock          (UFSD@U1M)
** ufsd_f2_umount     give back what the mount took          (UFSD@U1U)
** ufsd_f2_ino_read   an inode as a UFSD_DINODE              (UFSD@U1I)
** ufsd_f2_bmap_get   logical block to fragment address      (UFSD@U1B)
** ufsd_f2_data_read  the data at a fragment address         (UFSD@U1R)
** ufsd_f2_dir_lookup a name in a directory                  (UFSD@U1L)
** ufsd_f2_dir_next   the next entry of a directory          (UFSD@U1N)
** ufsd_f2_link_read  the target of a symbolic link          (UFSD@U1K)
** ufsd_f2_stat       sizes and free counts                  (UFSD@U1S)
**
** Every number is read from the bytes of the block with explicit big-endian
** loads, never through a structure laid over the buffer.  On MVS that costs a
** few instructions; on the host it is what lets the same code read the image
** `makefs` writes.  Nothing else is kept of the superblock than UFSD_F2.
**
** Storage: UFSD_F2 per mount.  A call holds one block, and a walk of the
** block map up to three more (single, double, triple indirect), taken and
** freed inside the call.  No writable static: this is part of the AC(1)
** module UFSD.
*/

#include "ufsd.h"
#include <string.h>
#include <stdlib.h>

/* The superblock is at byte 8192; these are the offsets of what is used. */
#define F2_SB_AT        8192U
#define F2_SB_SIZE      1380U           /* up to and with fs_magic          */
#define SB_IBLKNO       16U
#define SB_CGOFFSET     24U             /* fs_old_cgoffset                  */
#define SB_CGMASK       28U             /* fs_old_cgmask                    */
#define SB_OLD_DSIZE    40U
#define SB_NCG          44U
#define SB_BSIZE        48U
#define SB_FSIZE        52U
#define SB_FRAG         56U
#define SB_INOPB        120U
#define SB_IPG          184U
#define SB_FPG          188U
#define SB_CSTOTAL      192U            /* ndir, nbfree, nifree, nffree     */
#define SB_CLEAN        209U
#define SB_DSIZE_LO     1092U           /* low word of the 64-bit fs_dsize  */
#define SB_MAXSYMLEN    1320U
#define SB_INODEFMT     1324U           /* 2 = 4.4BSD inodes                */
#define SB_MAGIC        1372U
#define F2_MAGIC        0x00011954U
#define F2_INODEFMT     2U

/* The inode: 128 bytes, the fields UFSD_DINODE can hold. */
#define DI_MODE         0U
#define DI_NLINK        2U
#define DI_SIZE_HI      8U
#define DI_SIZE_LO      12U
#define DI_ATIME        16U             /* then nsec; mtime 24, ctime 32    */
#define DI_MTIME        24U
#define DI_CTIME        32U
#define DI_DB           40U             /* 12 direct, then 3 indirect       */
#define DI_UID          112U
#define DI_GID          116U
#define DI_CODEPAGE     120U            /* the spike's choice (RESULT.md 2) */
#define DI_INODE_SIZE   128U
#define F2_NADDR        15U             /* pointers kept in addr[]          */
#define F2_FASTLINK     60U             /* bytes of a link kept in the inode */

/* A directory is cut into chunks of 512 bytes; no entry crosses one.  An
** entry is: inode (4), record length (2), type (1), name length (1), name. */
#define F2_DIRBLK       512U
#define F2_DIR_MAX      (16U * 1024U * 1024U)   /* largest directory read */
#define DE_FIXED        8U

/* ============================================================
** Big-endian loads
** ============================================================ */
static unsigned
be32(const unsigned char *p)
{
    return ((unsigned)p[0] << 24) | ((unsigned)p[1] << 16)
         | ((unsigned)p[2] << 8) | (unsigned)p[3];
}

static unsigned
be16(const unsigned char *p)
{
    return ((unsigned)p[0] << 8) | (unsigned)p[1];
}

/* ============================================================
** ufsd_f2_mount / ufsd_f2_umount
**
** Rejects what UFSD cannot read: a block size that is not the record size
** of the data set (and at least 4096, the least UFS1 allows), inodes of the
** old 16-bit-id form, geometry that is zero or does not add up.
** ============================================================ */
int
ufsd_f2_mount(UFSD_DISK *disk)
{
    unsigned char *buf;
    const unsigned char *sb;
    UFSD_F2       *f;
    unsigned       bsz;
    unsigned       rec;
    unsigned       off;
    unsigned       bsize;
    unsigned       fsize;
    unsigned       frag;
    int            rc;

    bsz = (unsigned)disk->blksize;
    if (bsz < 4096U || (bsz & (bsz - 1U)) != 0U) return UFSD_RC_INVALID;

    buf = (unsigned char *)malloc(bsz);
    if (!buf) return UFSD_RC_IO;

    rec = F2_SB_AT / bsz;
    off = F2_SB_AT % bsz;
    if (off + F2_SB_SIZE > bsz
        || ufsd_blk_read(disk, rec, buf) != UFSD_RC_OK) {
        free(buf);
        return UFSD_RC_IO;
    }
    sb = buf + off;

    bsize = be32(sb + SB_BSIZE);
    fsize = be32(sb + SB_FSIZE);
    frag  = be32(sb + SB_FRAG);

    rc = UFSD_RC_INVALID;
    if (be32(sb + SB_MAGIC) != F2_MAGIC) goto done;
    if (be32(sb + SB_INODEFMT) != F2_INODEFMT) goto done;
    if (bsize != bsz) goto done;
    if (frag != 1U && frag != 2U && frag != 4U && frag != 8U) goto done;
    if (fsize < 512U || fsize != bsz / frag) goto done;
    if (be32(sb + SB_INOPB) != bsz / DI_INODE_SIZE) goto done;
    if (be32(sb + SB_NCG) == 0U || be32(sb + SB_IPG) == 0U
        || be32(sb + SB_FPG) == 0U || be32(sb + SB_IBLKNO) == 0U)
        goto done;
    /* An inode block and a group start on a block boundary; otherwise the
    ** inode table does not lie in whole blocks of one record. */
    if (be32(sb + SB_IBLKNO) % frag != 0U || be32(sb + SB_FPG) % frag != 0U)
        goto done;

    f = (UFSD_F2 *)calloc(1U, sizeof *f);
    if (!f) {
        rc = UFSD_RC_IO;
        goto done;
    }
    f->fsize    = fsize;
    f->frag     = frag;
    f->ncg      = be32(sb + SB_NCG);
    f->ipg      = be32(sb + SB_IPG);
    f->fpg      = be32(sb + SB_FPG);
    f->iblkno   = be32(sb + SB_IBLKNO);
    f->cgoffset = be32(sb + SB_CGOFFSET);
    f->cgmask   = be32(sb + SB_CGMASK);
    f->symlen   = be32(sb + SB_MAXSYMLEN);
    if (f->symlen > F2_FASTLINK) f->symlen = F2_FASTLINK;
    f->dsize    = be32(sb + SB_OLD_DSIZE);
    if (f->dsize == 0U) f->dsize = be32(sb + SB_DSIZE_LO);
    f->nbfree   = be32(sb + SB_CSTOTAL + 4U);
    f->nifree   = be32(sb + SB_CSTOTAL + 8U);
    f->nffree   = be32(sb + SB_CSTOTAL + 12U);
    f->clean    = sb[SB_CLEAN];
    disk->f2    = f;
    rc = UFSD_RC_OK;

done:
    free(buf);
    return rc;
}

void
ufsd_f2_umount(UFSD_DISK *disk)
{
    free(disk->f2);
    disk->f2 = NULL;
}

/* ============================================================
** f2_read_frag
**
** The block that holds fragment address frag, into buf (disk->blksize
** bytes); *off is the byte offset of the fragment in it.
** ============================================================ */
static int
f2_read_frag(UFSD_DISK *disk, unsigned frag, void *buf, unsigned *off)
{
    const UFSD_F2 *f = disk->f2;

    unsigned o = (frag % f->frag) * f->fsize;

    if (o >= (unsigned)disk->blksize) return UFSD_RC_IO;
    if (off) *off = o;
    return ufsd_blk_read(disk, frag / f->frag, buf);
}

/* ============================================================
** ufsd_f2_data_read
**
** The data that starts at fragment address frag, from its first byte on.  A
** whole block starts at a multiple of the fragments per block; the tail of a
** file or directory is a run of fragments somewhere inside a block, and it
** is moved to the start of the buffer, with zeros after it, so that the
** caller sees what a format 1 block would give.
** ============================================================ */
int
ufsd_f2_data_read(UFSD_DISK *disk, unsigned frag, void *buf)
{
    unsigned off;
    unsigned bsz;

    if (!disk->f2 || frag == 0U) return UFSD_RC_IO;
    if (f2_read_frag(disk, frag, buf, &off) != UFSD_RC_OK) return UFSD_RC_IO;
    if (off != 0U) {
        bsz = (unsigned)disk->blksize;
        memmove(buf, (char *)buf + off, bsz - off);
        memset((char *)buf + (bsz - off), 0, off);
    }
    return UFSD_RC_OK;
}

/* ============================================================
** ufsd_f2_ino_read
**
** The inode is in the inode area of its cylinder group:
**   group  = ino / ipg
**   block  = start of the group + iblkno + (ino % ipg) / inodes-per-block
**   slot   = ino % inodes-per-block
** where the start of a group is fpg * group, plus the stagger that old
** layouts add (cgoffset * (group & ~cgmask), zero in a layout without it).
**
** The 12 direct and 3 indirect pointers go into addr[0..14] as numbers.  A
** symbolic link shorter than fs_maxsymlinklen keeps its target in that very
** area; there the bytes are copied as they are (ufsd_f2_link_read).  A size
** of 4 GiB or more cannot be held and makes the inode unreadable.
**
** The owner is the numeric uid and the group the numeric gid, as decimal
** text: the name mapping of plan 2.0 C.4 does not exist yet.  A number of
** more than eight digits does not fit and is left empty.  Times are seconds
** and microseconds, the first of the two forms of UFSTIMEV.
** ============================================================ */
static void
f2_id_text(char *dst, unsigned id)
{
    char     tmp[10];
    unsigned n;
    unsigned i;

    dst[0] = '\0';
    if (id >= 100000000U) return;

    n = 0;
    do {
        tmp[n++] = (char)('0' + (id % 10U));
        id /= 10U;
    } while (id != 0U);
    for (i = 0; i < n; i++) dst[i] = tmp[n - 1U - i];
    dst[n] = '\0';
}

static void
f2_time(UFSTIMEV *t, const unsigned char *p)
{
    unsigned nsec = be32(p + 4U);

    t->v1.seconds  = be32(p);
    t->v1.useconds = (nsec < 1000000000U) ? nsec / 1000U : 0U;
}

int
ufsd_f2_ino_read(UFSD_DISK *disk, unsigned ino, UFSD_DINODE *out)
{
    const UFSD_F2 *f = disk->f2;
    unsigned char *buf;
    const unsigned char *di;
    unsigned       inopb;
    unsigned       group;
    unsigned       frag;
    unsigned       off;
    unsigned       i;
    int            rc;

    if (!f || ino == 0U || ino / f->ipg >= f->ncg) return UFSD_RC_IO;

    inopb = (unsigned)disk->blksize / DI_INODE_SIZE;
    group = ino / f->ipg;
    frag  = f->fpg * group + f->cgoffset * (group & ~f->cgmask)
            + f->iblkno + ((ino % f->ipg) / inopb) * f->frag;

    buf = (unsigned char *)malloc(disk->blksize);
    if (!buf) return UFSD_RC_IO;

    rc = f2_read_frag(disk, frag, buf, &off);
    if (rc != UFSD_RC_OK) {
        free(buf);
        return UFSD_RC_IO;
    }
    if (off + ((ino % inopb) + 1U) * DI_INODE_SIZE > (unsigned)disk->blksize) {
        free(buf);
        return UFSD_RC_IO;
    }
    di = buf + off + (ino % inopb) * DI_INODE_SIZE;

    if (be32(di + DI_SIZE_HI) != 0U) {
        free(buf);
        return UFSD_RC_IO;
    }

    memset(out, 0, sizeof *out);
    out->mode     = (unsigned short)be16(di + DI_MODE);
    out->nlink    = (unsigned short)be16(di + DI_NLINK);
    out->filesize = be32(di + DI_SIZE_LO);
    f2_time(&out->atime, di + DI_ATIME);
    f2_time(&out->mtime, di + DI_MTIME);
    f2_time(&out->ctime, di + DI_CTIME);
    f2_id_text(out->owner, be32(di + DI_UID));
    f2_id_text(out->group, be32(di + DI_GID));
    i = be32(di + DI_CODEPAGE);
    out->codepage = (unsigned short)((i <= 0xFFFFU) ? i : 0U);

    if ((out->mode & UFSD_IFMT) == UFSD_IFLNK && out->filesize < f->symlen) {
        memcpy(out->addr, di + DI_DB, F2_FASTLINK);
    } else {
        for (i = 0; i < F2_NADDR; i++)
            out->addr[i] = be32(di + DI_DB + 4U * i);
    }

    free(buf);
    return UFSD_RC_OK;
}

/* ============================================================
** ufsd_f2_bmap_get
**
** Logical block lbn of the inode: 12 direct pointers, then the blocks that
** one, two and three levels of indirect blocks reach.  An indirect block
** holds blksize / 4 pointers.  The walk keeps the last indirect block of
** each level it read, so a sequential read reads each of them once.  A
** pointer of 0 is a hole, and so is an index past the triple range.
** ============================================================ */

/* Makes *cache hold the block at fragment address frag. */
static int
f2_load(UFSD_DISK *disk, char **buf, unsigned *cached, unsigned frag)
{
    if (*cached == frag && *buf != NULL) return UFSD_RC_OK;

    *cached = 0;
    if (*buf == NULL) {
        *buf = (char *)malloc(disk->blksize);
        if (*buf == NULL) return UFSD_RC_IO;
    }
    if (f2_read_frag(disk, frag, *buf, NULL) != UFSD_RC_OK) return UFSD_RC_IO;
    *cached = frag;
    return UFSD_RC_OK;
}

/* Pointer idx of the indirect block at fragment address frag; 0 for a hole. */
static int
f2_ptr(UFSD_DISK *disk, char **buf, unsigned *cached, unsigned frag,
       unsigned idx, unsigned *out)
{
    int rc;

    *out = 0;
    if (frag == 0U) return UFSD_RC_OK;
    rc = f2_load(disk, buf, cached, frag);
    if (rc != UFSD_RC_OK) return rc;
    *out = be32((const unsigned char *)*buf + 4U * idx);
    return UFSD_RC_OK;
}

int
ufsd_f2_bmap_get(UFSD_BMWALK *w, unsigned lbn, unsigned *phys)
{
    UFSD_DISK *disk = w->disk;
    unsigned   n    = (unsigned)disk->blksize / 4U;
    unsigned   k;
    unsigned   p;
    int        rc;

    *phys = 0;

    if (lbn < UFSD_F2_NDADDR) {
        *phys = w->dino->addr[lbn];
        return UFSD_RC_OK;
    }

    k = lbn - UFSD_F2_NDADDR;
    if (k < n) {                                    /* single indirect */
        return f2_ptr(disk, &w->sbuf, &w->sblk, w->dino->addr[UFSD_F2_IND],
                      k, phys);
    }

    k -= n;
    if (k / n < n) {                                /* double indirect */
        rc = f2_ptr(disk, &w->dbuf, &w->dblk, w->dino->addr[UFSD_F2_IND + 1U],
                    k / n, &p);
        if (rc != UFSD_RC_OK) return rc;
        return f2_ptr(disk, &w->sbuf, &w->sblk, p, k % n, phys);
    }

    k -= n * n;                                     /* triple indirect */
    if (k / n / n >= n) return UFSD_RC_OK;
    rc = f2_ptr(disk, &w->tbuf, &w->tblk, w->dino->addr[UFSD_F2_IND + 2U],
                k / n / n, &p);
    if (rc != UFSD_RC_OK) return rc;
    rc = f2_ptr(disk, &w->dbuf, &w->dblk, p, (k / n) % n, &p);
    if (rc != UFSD_RC_OK) return rc;
    return f2_ptr(disk, &w->sbuf, &w->sblk, p, k % n, phys);
}

/* ============================================================
** f2_scan
**
** The one walk over the entries of a directory.  From the byte position *pos
** (an entry boundary: 0, or what an earlier call returned) it finds the next
** entry that is in use, or, with name given, the first one of that name,
** and stores it in *out; *pos is the position after it.  UFSD_FS_END when
** there is none.
**
** An entry that does not fit its 512-byte chunk, or whose length is not a
** multiple of 4, or whose name does not fit it, spoils the rest of its chunk:
** the walk goes on at the next chunk.  A hole in a directory is skipped as a
** whole; a block that cannot be read ends the walk with UFSD_RC_IO, so that a
** short list is never taken for a complete one.  A directory above F2_DIR_MAX
** bytes is refused with UFSD_RC_IO, so that no walk is longer than that.  An
** entry whose name holds a NUL or a '/' is skipped like a damaged one.
** ============================================================ */
static int
f2_scan(UFSD_DISK *disk, const UFSD_DINODE *dir, unsigned *pos,
        const char *name, UFSD_DIRITEM *out)
{
    UFSD_BMWALK    w;
    unsigned char *buf;
    const unsigned char *e;
    unsigned       bsz;
    unsigned       size;
    unsigned       p;
    unsigned       lbn;
    unsigned       boff;
    unsigned       end;
    unsigned       cend;
    unsigned       reclen;
    unsigned       namlen;
    unsigned       ino;
    unsigned       phys;
    unsigned       nlen;
    unsigned       nblk;
    int            found;
    int            rc;

    bsz  = (unsigned)disk->blksize;
    size = dir->filesize;
    if (size > F2_DIR_MAX) return UFSD_RC_IO;
    nblk = size / bsz + ((size % bsz != 0U) ? 1U : 0U);
    nlen = (name != NULL) ? (unsigned)strlen(name) : 0U;

    buf = (unsigned char *)malloc(bsz);
    if (!buf) return UFSD_RC_IO;

    ufsd_bmap_init(&w, disk, dir);
    p     = *pos;
    found = 0;
    rc    = UFSD_RC_OK;

    while (!found && p < size) {
        lbn  = p / bsz;
        boff = p % bsz;
        rc = ufsd_f2_bmap_get(&w, lbn, &phys);
        if (rc != UFSD_RC_OK) break;
        if (phys != 0U && ufsd_f2_data_read(disk, phys, buf) != UFSD_RC_OK) {
            rc = UFSD_RC_IO;
            break;
        }
        if (phys == 0U) {                       /* a hole holds no entries */
            p = (lbn + 1U >= nblk) ? size : (lbn + 1U) * bsz;
            continue;
        }
        end = size - lbn * bsz;
        if (end > bsz) end = bsz;

        while (!found && boff < end) {
            cend = (boff / F2_DIRBLK + 1U) * F2_DIRBLK;
            if (cend > end) cend = end;

            if (boff + DE_FIXED > cend) {       /* not even a header is left */
                boff = cend;
                continue;
            }
            e      = buf + boff;
            reclen = be16(e + 4U);
            namlen = e[7];
            if (reclen < DE_FIXED || (reclen & 3U) != 0U
                || boff + reclen > cend || DE_FIXED + namlen > reclen) {
                boff = cend;
                continue;
            }
            ino   = be32(e);
            boff += reclen;
            if (ino == 0U || namlen == 0U) continue;
            if (memchr(e + DE_FIXED, '\0', namlen) != NULL
                || memchr(e + DE_FIXED, '/', namlen) != NULL)
                continue;                       /* no name a path can hold */
            if (name != NULL && (namlen != nlen
                                 || memcmp(e + DE_FIXED, name, nlen) != 0))
                continue;

            out->ino = ino;
            memset(out->name, 0, sizeof out->name);
            memcpy(out->name, e + DE_FIXED, namlen);
            out->name[namlen] = '\0';
            found = 1;
        }
        p = lbn * bsz + boff;
    }

    ufsd_bmap_end(&w);
    free(buf);
    if (rc != UFSD_RC_OK) return UFSD_RC_IO;
    if (found) *pos = p;
    return found ? UFSD_RC_OK : UFSD_FS_END;
}

/* ============================================================
** ufsd_f2_dir_next / ufsd_f2_dir_lookup
** ============================================================ */
int
ufsd_f2_dir_next(UFSD_DISK *disk, const UFSD_DINODE *dir, unsigned *pos,
                 UFSD_DIRITEM *out)
{
    return f2_scan(disk, dir, pos, NULL, out);
}

/* 0 is "no such entry" as in format 1: the lookup contract of the layer has
** no room for an error, and an unreadable directory block ends the walk. */
unsigned
ufsd_f2_dir_lookup(UFSD_DISK *disk, unsigned dir_ino, const char *name)
{
    UFSD_DINODE  dino;
    UFSD_DIRITEM item;
    unsigned     pos;

    if (!name || dir_ino == 0U) return 0U;
    if (ufsd_f2_ino_read(disk, dir_ino, &dino) != UFSD_RC_OK) return 0U;
    if ((dino.mode & UFSD_IFMT) != UFSD_IFDIR) return 0U;

    pos = 0U;
    if (f2_scan(disk, &dino, &pos, name, &item) != UFSD_RC_OK) return 0U;
    return item.ino;
}

/* ============================================================
** ufsd_f2_link_read
**
** A target shorter than fs_maxsymlinklen is in the inode (ufsd_f2_ino_read
** copied it into addr[]); a longer one is the first block of the link.  The
** answers are those of format 1: empty is UFSD_RC_NOFILE, and a size that
** does not fit bufsz or a block, an unreadable block or a NUL inside the
** target is UFSD_RC_IO.
** ============================================================ */
int
ufsd_f2_link_read(UFSD_DISK *disk, const UFSD_DINODE *dino,
                  char *buf, unsigned bufsz, unsigned *len)
{
    const char *src;
    char       *blk;
    unsigned    size;
    int         rc;

    size = dino->filesize;
    if (size == 0U) return UFSD_RC_NOFILE;
    if (!disk->f2 || size >= bufsz || size > (unsigned)disk->blksize)
        return UFSD_RC_IO;

    blk = NULL;
    if (size < disk->f2->symlen) {
        src = (const char *)dino->addr;
    } else {
        if (dino->addr[0] == 0U) return UFSD_RC_IO;
        blk = (char *)malloc(disk->blksize);
        if (!blk) return UFSD_RC_IO;
        if (ufsd_f2_data_read(disk, dino->addr[0], blk) != UFSD_RC_OK) {
            free(blk);
            return UFSD_RC_IO;
        }
        src = blk;
    }

    if (memchr(src, '\0', size) != NULL) {
        rc = UFSD_RC_IO;
    } else {
        memcpy(buf, src, size);
        buf[size] = '\0';
        *len      = size;
        rc        = UFSD_RC_OK;
    }
    free(blk);
    return rc;
}

/* ============================================================
** ufsd_f2_stat
**
** From the totals the superblock holds: data blocks of the file system, free
** whole blocks, inodes of all groups and free inodes.  UFSD keeps no free
** blocks or inodes ready, so those two are 0.
** ============================================================ */
void
ufsd_f2_stat(const UFSD_DISK *disk, UFSD_FSSTAT *out)
{
    const UFSD_F2 *f = disk->f2;

    memset(out, 0, sizeof *out);
    out->bsize  = (unsigned)disk->blksize;
    if (!f) return;
    out->blocks = f->dsize / f->frag;
    out->bfree  = f->nbfree;
    out->inodes = f->ncg * f->ipg - 2U;
    out->ifree  = f->nifree;
}
