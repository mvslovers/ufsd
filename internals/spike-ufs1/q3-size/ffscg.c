/* FFSCG.C - UFS1 allocation spike: mount, cylinder group cache, sync
**
** SPIKE CODE for ufsd#209 question 3. Not production code.
** Mirrors: ffs_mountfs/ffs_sbupdate (read the superblock and the summary
** area, write them back), and the buffer-cache access ffs_alloccg does
** through bread()/bwrite(). The cache is a small fixed set of cylinder
** group buffers (LRU), because 24-bit storage decides how many groups can
** be resident. ffs_cgget() hands out one group at a time: the pointer stays
** valid until the next ffs_cgget().
*/
#include <stdlib.h>
#include <string.h>
#include "ffs.h"

int
ffs_mount(struct ffs *f, const struct ffs_io *io, int nslots)
{
    struct fs *fs = &f->fs;
    u8 *sbuf;
    int i, rc;

    memset(f, 0, sizeof(*f));
    f->io = *io;
    sbuf = (u8 *)malloc(SBSIZE);
    if (sbuf == NULL)
        return FFS_ENOMEM;
    rc = io->read(io->arg, SBOFF / DEV_BSIZE, sbuf, SBSIZE);
    if (rc != 0) {
        free(sbuf);
        return FFS_EIO;
    }
    memcpy(fs, sbuf, sizeof(*fs));
    free(sbuf);
    if (fs->fs_magic != (i32)FS_MAGIC || fs->fs_ncg <= 0 ||
        fs->fs_bsize < 512 || fs->fs_bsize > (i32)MAXBSIZE ||
        fs->fs_cgsize > fs->fs_bsize || fs->fs_cssize <= 0)
        return FFS_ECORRUPT;
    if (nslots < 1)
        nslots = 1;
    if (nslots > fs->fs_ncg)
        nslots = fs->fs_ncg;
    f->nslots = nslots;
    f->cs = (struct csum *)calloc(1, (u32)fs->fs_cssize);
    f->slot = (struct ffs_slot *)calloc((u32)nslots, sizeof(struct ffs_slot));
    f->cgbuf = (u8 *)calloc((u32)nslots, (u32)fs->fs_cgsize);
    f->ibuf = (u8 *)calloc(1, (u32)fs->fs_bsize);
    if (!f->cs || !f->slot || !f->cgbuf || !f->ibuf) {
        ffs_unmount(f);
        return FFS_ENOMEM;
    }
    for (i = 0; i < nslots; i++)
        f->slot[i].cgx = -1;
    rc = io->read(io->arg, fsbtodb(fs, fs->fs_csaddr), f->cs,
                  (u32)fs->fs_cssize);
    if (rc != 0) {
        ffs_unmount(f);
        return FFS_EIO;
    }
    fs->fs_fmod = 0;
    fs->fs_ronly = 0;
    return FFS_OK;
}

static int
flush_slot(struct ffs *f, int i)
{
    struct fs *fs = &f->fs;
    struct ffs_slot *s = &f->slot[i];

    if (s->cgx < 0 || !s->dirty)
        return 0;
    s->dirty = 0;
    return f->io.write(f->io.arg, fsbtodb(fs, cgtod(fs, (u32)s->cgx)),
                       f->cgbuf + (u32)i * (u32)fs->fs_cgsize,
                       (u32)fs->fs_cgsize);
}

struct cg *
ffs_cgget(struct ffs *f, u32 cgx, int modify, int *err)
{
    struct fs *fs = &f->fs;
    struct cg *cgp;
    int i, v;

    *err = 0;
    if (cgx >= (u32)fs->fs_ncg) {
        *err = FFS_EINVAL;
        return NULL;
    }
    f->clock++;
    for (i = 0; i < f->nslots; i++) {
        if (f->slot[i].cgx == (i32)cgx) {
            f->slot[i].stamp = f->clock;
            if (modify)
                f->slot[i].dirty = 1;
            return (struct cg *)(f->cgbuf + (u32)i * (u32)fs->fs_cgsize);
        }
    }
    v = 0;                              /* victim: empty or least recent */
    for (i = 0; i < f->nslots; i++) {
        if (f->slot[i].cgx < 0) {
            v = i;
            break;
        }
        if (f->slot[i].stamp < f->slot[v].stamp)
            v = i;
    }
    if (flush_slot(f, v) != 0) {
        *err = FFS_EIO;
        return NULL;
    }
    cgp = (struct cg *)(f->cgbuf + (u32)v * (u32)fs->fs_cgsize);
    f->slot[v].cgx = -1;
    if (f->io.read(f->io.arg, fsbtodb(fs, cgtod(fs, cgx)), cgp,
                   (u32)fs->fs_cgsize) != 0) {
        *err = FFS_EIO;
        return NULL;
    }
    if (cgp->cg_magic != CG_MAGIC || cgp->cg_cgx != (i32)cgx) {
        *err = FFS_ECORRUPT;
        return NULL;
    }
    f->slot[v].cgx = (i32)cgx;
    f->slot[v].dirty = modify ? 1 : 0;
    f->slot[v].stamp = f->clock;
    return cgp;
}

void
ffs_cgmod(struct ffs *f, struct cg *cgp)
{
    f->slot[((u8 *)cgp - f->cgbuf) / (u32)f->fs.fs_cgsize].dirty = 1;
}

int
ffs_sync(struct ffs *f)
{
    struct fs *fs = &f->fs;
    u8 *sbuf;
    int i, rc = 0;

    for (i = 0; i < f->nslots; i++)
        if (flush_slot(f, i) != 0)
            rc = FFS_EIO;
    if (f->io.write(f->io.arg, fsbtodb(fs, fs->fs_csaddr), f->cs,
                    (u32)fs->fs_cssize) != 0)
        rc = FFS_EIO;
    sbuf = (u8 *)calloc(1, SBSIZE);
    if (sbuf == NULL)
        return FFS_ENOMEM;
    memcpy(sbuf, fs, sizeof(*fs));
    if (f->io.write(f->io.arg, SBOFF / DEV_BSIZE, sbuf, SBSIZE) != 0)
        rc = FFS_EIO;
    free(sbuf);
    fs->fs_fmod = 0;
    return rc;
}

void
ffs_unmount(struct ffs *f)
{
    free(f->cs);
    free(f->slot);
    free(f->cgbuf);
    free(f->ibuf);
    f->cs = NULL;
    f->slot = NULL;
    f->cgbuf = NULL;
    f->ibuf = NULL;
}

/* Bytes held for this mount: the control block with its in-core superblock,
** the summary array (fs_cssize), the slot table, the cylinder group buffers
** and the indirect-block buffer. Allocator overhead is not included. */
u32
ffs_memsize(const struct ffs *f)
{
    return (u32)sizeof(struct ffs) + (u32)f->fs.fs_cssize +
           (u32)f->nslots * (u32)sizeof(struct ffs_slot) +
           (u32)f->nslots * (u32)f->fs.fs_cgsize + (u32)f->fs.fs_bsize;
}
