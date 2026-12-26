/* UFSD#U1.C - format 2: mounting and reading a 4.4BSD UFS1 disk
**
** Plan 2.0, step B.  A UFS1 file system is big-endian, with 4096-byte blocks
** cut into fragments (1024 bytes by default); a disk is a BDAM data set whose
** record is one block.  This file mounts it and reads it: inode, block map,
** directory lookup and listing, symbolic links, totals.  What it holds of
** the superblock is UFSD_F2.  Writing is ufsd#u1w.c (inode, block map, file
** data), ufsd#u1d.c (directories, symbolic links) and ufsd#u1a.c (the
** allocator).  Every read goes through the block buffer (ufsd_bc_read), so
** it sees what a write left there; a disk without the buffer reads the disk.
**
** ufsd_f2_mount      read and check the superblock          (UFSD@U1M)
** ufsd_f2_umount     give back what the mount took          (UFSD@U1U)
** ufsd_f2_ino_read   an inode as a UFSD_DINODE              (UFSD@U1I)
** ufsd_f2_bmap_get   logical block to fragment address      (UFSD@U1B)
** ufsd_f2_bmap_write the same, for a write: checked         (UFSD@U1X)
** ufsd_f2_ptr_ok     does a pointer name data?              (UFSD@U19)
** ufsd_f2_data_read  the data at a fragment address         (UFSD@U1R)
** ufsd_f2_dir_lookup a name in a directory                  (UFSD@U1L)
** ufsd_f2_dir_next   the next entry of a directory          (UFSD@U1N)
** ufsd_f2_dir_isempty only "." and ".." left?              (UFSD@FDY)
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
#include "ufsdf2.h"
#include <string.h>
#include <stdlib.h>

/* A directory is cut into chunks of F2_DIRBLK bytes; no entry crosses one.
** The largest directory the scan reads: */
#define F2_DIR_MAX      (16U * 1024U * 1024U)

#define be32(p) f2_get32(p)
#define be16(p) f2_get16(p)

/* Fills *f from the superblock bytes sb (F2_SB_SIZE of them); UFSD_RC_INVALID
** for geometry that is zero, does not add up, or that UFSD cannot hold. */
static int
f2_geometry(UFSD_F2 *f, const unsigned char *sb, unsigned bsz)
{
    unsigned frag = be32(sb + SB_FRAG);

    if (be32(sb + SB_MAGIC) != F2_MAGIC) return UFSD_RC_INVALID;
    if (be32(sb + SB_INODEFMT) != F2_INODEFMT) return UFSD_RC_INVALID;
    if (be32(sb + SB_BSIZE) != bsz) return UFSD_RC_INVALID;
    if (frag != 1U && frag != 2U && frag != 4U && frag != 8U)
        return UFSD_RC_INVALID;
    if (be32(sb + SB_FSIZE) < 512U || be32(sb + SB_FSIZE) != bsz / frag)
        return UFSD_RC_INVALID;
    if (be32(sb + SB_INOPB) != bsz / DI_INODE_SIZE) return UFSD_RC_INVALID;
    if (be32(sb + SB_NCG) == 0U || be32(sb + SB_IPG) == 0U
        || be32(sb + SB_FPG) == 0U || be32(sb + SB_IBLKNO) == 0U)
        return UFSD_RC_INVALID;
    /* An inode block and a group start on a block boundary; otherwise the
    ** inode table does not lie in whole blocks of one record. */
    if (be32(sb + SB_IBLKNO) % frag != 0U || be32(sb + SB_FPG) % frag != 0U)
        return UFSD_RC_INVALID;

    f->fsize    = be32(sb + SB_FSIZE);
    f->frag     = frag;
    f->ncg      = be32(sb + SB_NCG);
    f->ipg      = be32(sb + SB_IPG);
    f->fpg      = be32(sb + SB_FPG);
    f->iblkno   = be32(sb + SB_IBLKNO);
    f->cgoffset = be32(sb + SB_CGOFFSET);
    f->cgmask   = be32(sb + SB_CGMASK);
    f->symlen   = be32(sb + SB_MAXSYMLEN);
    if (f->symlen > F2_FASTLINK) f->symlen = F2_FASTLINK;
    f->contig   = be32(sb + SB_CONTIGSUM);
    f->wide     = (sb[SB_OLD_FLAGS] & F2_FLAGS_UPDATED) != 0U;
    f->dsize    = be32(sb + SB_OLD_DSIZE);
    if (f->dsize == 0U) f->dsize = be32(sb + SB_DSIZE_LO);
    f->size     = be32(sb + SB_OLD_SIZE);
    if (f->size == 0U) f->size = be32(sb + SB_SIZE64 + 4U);
    f->ndir     = be32(sb + SB_CSTOTAL);
    f->nbfree   = be32(sb + SB_CSTOTAL + 4U);
    f->nifree   = be32(sb + SB_CSTOTAL + 8U);
    f->nffree   = be32(sb + SB_CSTOTAL + 12U);
    f->clean    = sb[SB_CLEAN];
    f->cblkno   = be32(sb + SB_CBLKNO);
    f->csaddr   = be32(sb + SB_OLD_CSADDR);
    if (f->csaddr == 0U) f->csaddr = be32(sb + SB_CSADDR64);
    f->cssize   = be32(sb + SB_CSSIZE);
    f->cgsize   = be32(sb + SB_CGSIZE);
    f->cpg      = be32(sb + SB_CPG);
    f->spc      = be32(sb + SB_SPC);
    f->maxbpg   = be32(sb + SB_MAXBPG);
    f->minfree  = be32(sb + SB_MINFREE);
    f->fsbtodb  = be32(sb + SB_FSBTODB);
    f->fragshift = be32(sb + SB_FRAGSHIFT);
    for (f->fshift = 0U; (1U << f->fshift) < f->fsize; f->fshift++) ;
    return UFSD_RC_OK;
}

/* The groups are where the superblock says (ufsd#524).  The server writes
** inodes, group blocks and summaries to the places these values name, so it
** draws the line UFSFSCK draws (ufsfsckf.c, read_super): 0, and the disk is
** not mounted, when the parts of a group are not in order inside it --
** superblock copy, group block, inode table, data, with the shift of the
** group -- or the summary area shares a fragment with them, or a value is one
** no file system has.  Where two values that must agree do not, the groups may
** be somewhere else: f->contig is set, and the disk is not written, as UFSFSCK
** does not repair it.  Nothing is divided by a value of the disk (a division
** is long code here): the divisors are powers of two, or the answer is found
** without one.  No sum or product of disk values can wrap; ncg is bounded by
** the caller. */
static int
f2_layout(UFSD_F2 *f, const unsigned char *sb, unsigned bsz)
{
    unsigned sblkno = be32(sb + SB_SBLKNO);
    unsigned dblkno = be32(sb + SB_DBLKNO);
    unsigned odd    = f->frag - 1U;     /* the bits of a part of a block */
    unsigned ncs;
    unsigned itab;
    unsigned g;
    unsigned k;
    unsigned nd;
    unsigned base;
    unsigned at;

    if (be32(sb + SB_NINDIR) != bsz / 4U
        || be32(sb + SB_NSPF) != f->fsize / 512U
        || (f->ipg & (bsz / DI_INODE_SIZE - 1U)) != 0U || f->ipg > 32767U
        || f->cpg > 0xFFFFU || f->cpg * 6U > bsz
        || ((f->cblkno | f->cgoffset) & odd) != 0U
        || f->cgsize < CG_HDR_END || dblkno >= f->fpg)
        return 0;
    /* fragments of an inode table; ipg is bounded, so the product fits */
    itab = F2_NFRAG(f, f->ipg * DI_INODE_SIZE);
    if (sblkno > f->cblkno
        || f->cblkno - sblkno < F2_NFRAG(f, F2_SB_SIZE + f->fsize - 1U)
        || f->cblkno < F2_NFRAG(f, F2_SB_AT + F2_SB_SIZE + f->fsize - 1U)
        || f->cblkno > f->iblkno || f->iblkno - f->cblkno < f->frag
        || f->iblkno > dblkno || itab > dblkno - f->iblkno)
        return 0;
    /* The file system: its records (a BDAM block number has three bytes)
    ** and its summary area. */
    if (f->size < f->frag || (f->size >> f->fragshift) > 0x1000000U
        || f->cssize > 0xFFFFFFFFU - f->fsize || f->csaddr >= f->size)
        return 0;
    ncs = F2_NFRAG(f, F2_FSROUND(f, f->cssize));
    if (ncs > f->size - f->csaddr) return 0;

    for (g = 0U, base = 0U; g < f->ncg; g++, base += f->fpg) {
        /* ncg is the number of groups of the size: a group has a successor
        ** exactly when more than one group of the file system is left */
        nd = f->size - base;
        if (g + 1U < f->ncg) {
            if (nd <= f->fpg) return 0;
            nd = f->fpg;
        } else if (nd > f->fpg) {
            return 0;
        }
        /* k < UFSD_F2_MAXCG, so the product of a shift below 2^24 fits */
        k  = g & ~f->cgmask;
        at = 0U;
        if (k != 0U) {
            if (f->cgoffset > 0xFFFFFFU) return 0;
            at = f->cgoffset * k;
        }
        if (dblkno > nd || at > nd - dblkno) return 0;
        /* group 0 begins with the boot blocks and the superblock */
        at += base;
        if (f->csaddr < at + dblkno
            && f->csaddr + ncs > (g != 0U ? at + sblkno : 0U))
            return 0;
    }

    /* A group of cpg cylinders holds spc sectors each: taken off one by one,
    ** as cpg * spc could wrap (cpg is bounded above, spc is not 0).  A group
    ** beyond the bits of a group block is wrong too, and the bound keeps the
    ** sectors of a group small. */
    at = f->fpg * (f->fsize / 512U);
    for (k = f->cpg; k != 0U && at >= f->spc; k--) at -= f->spc;
    if (f->fpg > 8U * f->cgsize || k != 0U || at != 0U
        || itab != dblkno - f->iblkno || (f->size & odd) != 0U)
        f->contig = 1U;
    f->sblkno = sblkno;
    f->dblkno = dblkno;
    f->csend  = f->csaddr + ncs;
    return 1;
}

/* A pointer a write follows names data (ufsd#555): size bytes at fragment
** address frag are a run inside one block, in the data area of one group --
** behind its tables, or, from the second group on, before its copy of the
** superblock -- and outside the summary area.  frag comes from an inode or an
** indirect block of the disk; the values of *f are those f2_layout checked. */
int
ufsd_f2_ptr_ok(const UFSD_F2 *f, unsigned frag, unsigned size)
{
    unsigned n  = F2_NFRAG(f, size);
    unsigned g  = frag / f->fpg;
    unsigned o  = frag - g * f->fpg;
    unsigned at = f->cgoffset * (g & ~f->cgmask);

    return frag < f->size && F2_FOFF(f, frag) + n <= f->frag
           && (o >= at + f->dblkno || (g != 0U && o + n <= at + f->sblkno))
           && (frag >= f->csend || frag + n <= f->csaddr);
}

/* The group summaries (fs_cs): ncg x 16 bytes at csaddr, read into f->cs. */
static int
f2_read_cs(UFSD_DISK *disk, UFSD_F2 *f, unsigned char *buf)
{
    unsigned i;
    unsigned at;
    unsigned rec;
    unsigned last;
    unsigned off;

    last = (unsigned)-1;
    for (i = 0; i < f->ncg; i++) {
        /* from the record of the area: its byte address on the disk does
        ** not have to fit 32 bits */
        at  = (F2_FOFF(f, f->csaddr) << f->fshift) + i * 16U;
        rec = F2_FBLK(f, f->csaddr) + at / (unsigned)disk->blksize;
        off = at % (unsigned)disk->blksize;
        if (rec != last) {
            if (ufsd_bc_read(disk, rec, buf) != UFSD_RC_OK) return UFSD_RC_IO;
            last = rec;
        }
        f->cs[i].ndir   = (int)be32(buf + off);
        f->cs[i].nbfree = (int)be32(buf + off + 4U);
        f->cs[i].nifree = (int)be32(buf + off + 8U);
        f->cs[i].nffree = (int)be32(buf + off + 12U);
    }
    return UFSD_RC_OK;
}

/* ============================================================
** ufsd_f2_mount
**
** Rejects what UFSD cannot read: a block size that is not the record size
** of the data set (and at least 4096, the least UFS1 allows), inodes of the
** old 16-bit-id form, geometry that is zero or does not add up (f2_layout),
** more groups than the fixed part of a mount holds.  The mount takes one
** allocation: the geometry and the group summaries (16 bytes a group).
** Nothing is written.
** ============================================================ */
int
ufsd_f2_mount(UFSD_DISK *disk)
{
    unsigned char *buf;
    UFSD_F2       *f;
    unsigned       bsz;
    unsigned       rec;
    unsigned       off;
    unsigned       ncg;
    int            rc;

    bsz = (unsigned)disk->blksize;
    if (bsz < 4096U || (bsz & (bsz - 1U)) != 0U) return UFSD_RC_INVALID;

    buf = (unsigned char *)malloc(bsz);
    if (!buf) return UFSD_RC_IO;

    rec = F2_SB_AT / bsz;
    off = F2_SB_AT % bsz;
    if (off + F2_SB_SIZE > bsz
        || ufsd_bc_read(disk, rec, buf) != UFSD_RC_OK) {
        free(buf);
        return UFSD_RC_IO;
    }

    ncg = be32(buf + off + SB_NCG);
    if (ncg == 0U || ncg > UFSD_F2_MAXCG) {
        free(buf);
        return UFSD_RC_INVALID;
    }
    f = (UFSD_F2 *)calloc(1U, sizeof *f + ncg * sizeof(UFSD_F2CS));
    if (!f) {
        free(buf);
        return UFSD_RC_IO;
    }
    f->cs = (UFSD_F2CS *)(f + 1);

    rc = f2_geometry(f, buf + off, bsz);
    if (rc == UFSD_RC_OK && (f->csaddr == 0U || f->cssize < ncg * 16U
                             || f->cgsize > bsz || f->cpg == 0U
                             || f->spc == 0U || f->fragshift > 3U || (1U << f->fragshift) != f->frag
                             || !f2_layout(f, buf + off, bsz)))
        rc = UFSD_RC_INVALID;
    if (rc == UFSD_RC_OK) rc = f2_read_cs(disk, f, buf);
    free(buf);
    if (rc != UFSD_RC_OK) {
        free(f);
        return rc;
    }
    disk->f2 = f;
    return UFSD_RC_OK;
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

    unsigned o = F2_FOFF(f, frag) << f->fshift;

    if (o >= (unsigned)disk->blksize) return UFSD_RC_IO;
    if (off) *off = o;
    return ufsd_bc_read(disk, F2_FBLK(f, frag), buf);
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
    unsigned       rec;
    unsigned       off;
    unsigned       i;

    if (!f || ino == 0U || ino / f->ipg >= f->ncg) return UFSD_RC_IO;

    f2_ino_at(f, (unsigned)disk->blksize, ino, &rec, &off);

    buf = (unsigned char *)f2_workbuf(disk, disk->blksize);
    if (!buf) return UFSD_RC_IO;

    if (off + DI_INODE_SIZE > (unsigned)disk->blksize
        || ufsd_bc_read(disk, rec, buf) != UFSD_RC_OK) {
        free(buf);
        return UFSD_RC_IO;
    }
    di = buf + off;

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
    out->addr[F2_ADDR_BLOCKS] = be32(di + DI_BLOCKS);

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
**
** A read takes the pointers as they are.  A request that writes where they
** lead walks with ufsd_f2_bmap_write (ufsd#555), and so does the check that a
** directory is empty, for the directory goes on its answer (ufsd#575).
** ============================================================ */

/* Makes *cache hold the block at fragment address frag. */
static int
f2_load(UFSD_DISK *disk, char **buf, unsigned *cached, unsigned frag)
{
    if (*cached == frag && *buf != NULL) return UFSD_RC_OK;

    *cached = 0;
    if (*buf == NULL) {
        *buf = (char *)f2_workbuf(disk, disk->blksize);
        if (*buf == NULL) return UFSD_RC_IO;
    }
    if (f2_read_frag(disk, frag, *buf, NULL) != UFSD_RC_OK) return UFSD_RC_IO;
    *cached = frag;
    return UFSD_RC_OK;
}

/* Pointer idx of the indirect block at fragment address frag; 0 for a hole. */
static int
f2_ptr(const UFSD_BMWALK *w, char **buf, unsigned *cached, unsigned frag,
       unsigned idx, unsigned *out)
{
    int rc;

    *out = 0;
    if (frag == 0U) return UFSD_RC_OK;
    if (w->check && !ufsd_f2_ptr_ok(w->disk->f2, frag, F2_BSZ))
        return UFSD_RC_CORRUPT;
    rc = f2_load(w->disk, buf, cached, frag);
    if (rc != UFSD_RC_OK) return rc;
    *out = be32((const unsigned char *)*buf + 4U * idx);
    return UFSD_RC_OK;
}

int
ufsd_f2_bmap_get(UFSD_BMWALK *w, unsigned lbn, unsigned *phys)
{
    unsigned   n    = (unsigned)w->disk->blksize / 4U;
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
        return f2_ptr(w, &w->sbuf, &w->sblk, w->dino->addr[UFSD_F2_IND],
                      k, phys);
    }

    k -= n;
    if (k / n < n) {                                /* double indirect */
        rc = f2_ptr(w, &w->dbuf, &w->dblk, w->dino->addr[UFSD_F2_IND + 1U],
                    k / n, &p);
        if (rc != UFSD_RC_OK) return rc;
        return f2_ptr(w, &w->sbuf, &w->sblk, p, k % n, phys);
    }

    k -= n * n;                                     /* triple indirect */
    if (k / n / n >= n) return UFSD_RC_OK;
    rc = f2_ptr(w, &w->tbuf, &w->tblk, w->dino->addr[UFSD_F2_IND + 2U],
                k / n / n, &p);
    if (rc != UFSD_RC_OK) return rc;
    rc = f2_ptr(w, &w->dbuf, &w->dblk, p, (k / n) % n, &p);
    if (rc != UFSD_RC_OK) return rc;
    return f2_ptr(w, &w->sbuf, &w->sblk, p, k % n, phys);
}

/* The walk of a request that writes where it leads: every pointer is checked
** before the block it names is read, and the one handed out too. */
int
ufsd_f2_bmap_write(UFSD_BMWALK *w, unsigned lbn, unsigned *phys)
{
    int rc;

    w->check = 1U;
    rc = ufsd_f2_bmap_get(w, lbn, phys);
    if (rc == UFSD_RC_OK && *phys != 0U
        && !ufsd_f2_ptr_ok(w->disk->f2, *phys,
                           f2_blksize(w->disk->f2, F2_BSZ,
                                      w->dino->filesize, lbn)))
        rc = UFSD_RC_CORRUPT;
    return rc;
}

/* ============================================================
** f2_scan
**
** The one walk over the entries of a directory.  From the byte position *pos
** (an entry boundary: 0, or what an earlier call returned) it finds the next
** entry that is in use, or, with name given, the first one of that name,
** and stores it in *out; *pos is the position after it.  UFSD_FS_END when
** there is none.  With check not 0 every pointer is checked before it is
** followed; one that does not name data ends the walk with UFSD_RC_IO.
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
        const char *name, UFSD_DIRITEM *out, int check)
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

    buf = (unsigned char *)f2_workbuf(disk, bsz);
    if (!buf) return UFSD_RC_IO;

    ufsd_bmap_init(&w, disk, dir);
    p     = *pos;
    found = 0;
    rc    = UFSD_RC_OK;

    while (!found && p < size) {
        lbn  = p / bsz;
        boff = p % bsz;
        rc = check ? ufsd_f2_bmap_write(&w, lbn, &phys)
                   : ufsd_f2_bmap_get(&w, lbn, &phys);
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
    return f2_scan(disk, dir, pos, NULL, out, 0);
}

/* Walk the entries until one that is not "." or "..".  A damaged pointer
** reads as "not empty": what lies behind it may hold names (ufsd#575). */
int
ufsd_f2_dir_isempty(UFSD_DISK *disk, unsigned dir_ino)
{
    UFSD_DINODE  dino;
    UFSD_DIRITEM item;
    unsigned     pos;
    int          rc;

    if (ufsd_f2_ino_read(disk, dir_ino, &dino) != UFSD_RC_OK) return 0;
    pos = 0U;
    while ((rc = f2_scan(disk, &dino, &pos, NULL, &item, 1)) == UFSD_RC_OK) {
        if (strcmp(item.name, ".") != 0 && strcmp(item.name, "..") != 0)
            return 0;
    }
    return rc == UFSD_FS_END;
}

/* "No such entry" is said only after the whole directory has been read: a
** request that creates a name on that answer would else add one that is
** there already (#393). */
int
ufsd_f2_dir_lookup(UFSD_DISK *disk, unsigned dir_ino, const char *name,
                   unsigned *ino)
{
    UFSD_DINODE  dino;
    UFSD_DIRITEM item;
    unsigned     pos;
    int          rc;

    *ino = 0U;
    if (!name || dir_ino == 0U) return UFSD_RC_OK;
    if (ufsd_f2_ino_read(disk, dir_ino, &dino) != UFSD_RC_OK)
        return UFSD_RC_IO;
    if ((dino.mode & UFSD_IFMT) != UFSD_IFDIR) return UFSD_RC_OK;

    pos = 0U;
    rc = f2_scan(disk, &dino, &pos, name, &item, 0);
    if (rc == UFSD_FS_END) return UFSD_RC_OK;
    if (rc != UFSD_RC_OK) return rc;
    *ino = item.ino;
    return UFSD_RC_OK;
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
        blk = (char *)f2_workbuf(disk, disk->blksize);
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
    out->blocks = f->dsize >> f->fragshift;
    out->bfree  = f->nbfree;
    out->inodes = f->ncg * f->ipg - 2U;
    out->ifree  = f->nifree;
}
