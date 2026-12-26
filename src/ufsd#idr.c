/* UFSD#IDR.C - /etc/passwd and /etc/group from the root filesystem
**
** The byte source UFSD#IDN reads through: the two files of the root
** filesystem (disk 0), a block at a time, through the storage layer, so a
** format 1 and a format 2 root are read the same way.  Nothing is kept
** between loads: the context and its one block buffer are on the heap for
** the length of one load.
**
** The two paths are resolved as a client would (ufsd_resolve): through the
** mount table, so /etc is the directory of the root, or a filesystem mounted
** at /etc.  The root is read-only for clients once the server is up; a
** filesystem mounted read-write at /etc is how an administrator edits the
** files of a running server.  A path that does not lead to a regular file is
** a missing file; a path that cannot be read on the way is UFSD_RC_IO.
**
** ufsd_idr_load    read both files into a new table (UFSD#IDN)
** ufsd_idr_refresh replace the table in use, if both files can be read
*/

#include "ufsd.h"
#include "ufsdfs.h"
#include "ufsdidn.h"
#include <string.h>

/* the biggest block of a filesystem: one buffer for the file that is open */
#define UFSD_ID_BLKMAX  8192U

typedef struct idr {
    UFSD_STC    *stc;
    UFSD_UFS     ufs;           /* the cwd of a client: the root            */
    UFSD_DISK   *disk;          /* the filesystem of the open file          */
    UFSD_DINODE  dino;
    UFSD_BMWALK  w;
    char        *blk;           /* one block of the open file           */
    unsigned     pos;           /* next byte to hand out                */
    unsigned     have;          /* the logical block in blk, plus 1     */
    int          is_open;
} IDR;

static void
idr_close(void *ctx)
{
    IDR *r = (IDR *)ctx;

    if (r->is_open) ufsd_fs_bmap_end(&r->w);
    r->is_open = 0;
}

static int
idr_open(void *ctx, int which)
{
    IDR          *r = (IDR *)ctx;
    UFSD_RESOLVED res;
    int           rc;

    idr_close(r);
    rc = ufsd_resolve(r->stc, &r->ufs, NULL, which ? "/etc/group" : "/etc/passwd",
                      0U, &res);
    if (rc == UFSD_RC_IO) return rc;        /* it may well be there (#393) */
    if (rc != UFSD_RC_OK || res.ino == 0U) return UFSD_RC_NOFILE;
    r->disk = res.disk;
    if ((unsigned)r->disk->blksize > UFSD_ID_BLKMAX) return UFSD_RC_IO;
    rc = ufsd_fs_ino_read(r->disk, res.ino, &r->dino);
    if (rc != UFSD_RC_OK) return rc;
    if ((r->dino.mode & UFSD_IFMT) != UFSD_IFREG) return UFSD_RC_NOFILE;

    ufsd_fs_bmap_init(&r->w, r->disk, &r->dino);
    r->is_open = 1;
    r->pos     = 0U;
    r->have    = 0U;
    return 0;
}

static int
idr_read(void *ctx, char *buf, unsigned max)
{
    IDR     *r   = (IDR *)ctx;
    unsigned bsz = (unsigned)r->disk->blksize;
    unsigned lbn, off, n, phys;

    if (r->pos >= r->dino.filesize) return 0;
    lbn = r->pos / bsz;
    off = r->pos % bsz;
    if (r->have != lbn + 1U) {
        if (ufsd_fs_bmap_get(&r->w, lbn, &phys) != UFSD_RC_OK) return -1;
        if (phys == 0U)                         /* a hole reads as zeros */
            memset(r->blk, 0, bsz);
        else if (ufsd_fs_data_read(r->disk, phys, r->blk) != UFSD_RC_OK)
            return -1;
        r->have = lbn + 1U;
    }
    n = bsz - off;
    if (n > r->dino.filesize - r->pos) n = r->dino.filesize - r->pos;
    if (n > max) n = max;
    memcpy(buf, r->blk + off, n);
    r->pos += n;
    return (int)n;
}

typedef int (*IDNFN)(UFSD_IDSRC *, UFSD_IDTAB **, UFSD_IDINFO *);

/* fn (ufsd_idn_load or ufsd_idn_refresh) with the root as its source */
static int
from_root(UFSD_STC *stc, IDNFN fn, UFSD_IDTAB **tab, UFSD_IDINFO *info)
{
    IDR        *r;
    UFSD_IDSRC  src;
    int         rc;

    r = (IDR *)calloc(1U, sizeof *r + UFSD_ID_BLKMAX);
    if (!r) return UFSD_RC_NOREQ;
    r->stc          = stc;
    r->ufs.cwd[0]   = '/';
    r->ufs.cwd_ino  = UFSD_ROOT_INO;
    r->blk          = (char *)(r + 1);

    src.ctx   = r;
    src.open  = idr_open;
    src.read  = idr_read;
    src.close = idr_close;
    rc = fn(&src, tab, info);

    idr_close(r);
    free(r);
    return rc;
}

int
ufsd_idr_load(UFSD_STC *stc, UFSD_IDTAB **out, UFSD_IDINFO *info)
{
    return from_root(stc, ufsd_idn_load, out, info);
}

int
ufsd_idr_refresh(UFSD_STC *stc, UFSD_IDTAB **tab, UFSD_IDINFO *info)
{
    return from_root(stc, ufsd_idn_refresh, tab, info);
}
