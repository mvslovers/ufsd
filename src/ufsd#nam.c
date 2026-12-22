/* UFSD#NAM.C - Names and links
**
** #213: RENAME, LINK, UTIME and STATFS, and the open count that lets a file
** outlive its last name.
**
** ufsd_nam_dispatch   RENAME, LINK, UTIME, STATFS
** ufsd_nam_open_count open files of an inode (counted in the global file table)
** ufsd_nam_unlink     one name less for an inode whose entry is already gone
** ufsd_nam_close      release a file table entry; the last close of an inode
**                     without a name frees it
** ufsd_nam_reclaim    at mount: free inodes without a name nobody has open
** ufsd_nam_dir_nlink  a directory's link count, one subdirectory more or less
**
** Request/response data marshalling: see include/ufsd.h (RENAME and LINK
** carry two NUL-terminated paths, UTIME its times first, STATFS answers
** seven unsigned words).
**
** The order of the writes is the crash-safety of the requests: a link count is
** raised before the name that needs it is added, and lowered after the name
** it no longer needs is gone.  A server that stops half way leaves a count
** too high (a leak a REBUILD cannot see but nothing can lose), never a name
** that points at a free inode or a count below the number of names.
**
** Nothing here is writable static data: the module is part of UFSD, which is
** linked AC(1) (see CLAUDE.md, constraint 7).
*/

#include "ufsd.h"
#include <string.h>
#include <stdlib.h>
#include <ext/time64.h>
#include <mvs/wto.h>

#define NAM_NLINK_MAX   0xFFFFU   /* nlink is 16 bits                     */
#define NAM_WALK_MAX    4096U     /* directory levels to climb at most    */
#define NAM_IPB_MAX     64U       /* inodes per block at 8192-byte blocks */

/* ============================================================
** Small helpers
** ============================================================ */

/* The NUL-terminated string at req->data[off..] ends inside the request. */
static const char *
req_str(const UFSREQ *req, unsigned off, unsigned *len)
{
    const char *p;
    const char *nul;

    if (req->data_len <= off || req->data_len > UFSREQ_MAX_INLINE) return NULL;
    p   = req->data + off;
    nul = (const char *)memchr(p, '\0', req->data_len - off);
    if (nul == NULL) return NULL;
    *len = (unsigned)(nul - p);
    return p;
}

static int
is_dir(const UFSD_DINODE *d)
{
    return (d->mode & UFSD_IFMT) == UFSD_IFDIR;
}

static int
is_dot(const char *name)
{
    return strcmp(name, ".") == 0 || strcmp(name, "..") == 0;
}

/* Same filesystem, same inode: is it the directory a filesystem is mounted
** on?  The mount table keys on that pair, and a relative path reaches the
** covered directory itself. */
static int
is_mount_point(const UFSD_STC *stc, int disk_idx, unsigned ino)
{
    return ufsd_mount_child(stc->mountpt, stc->ndisks, disk_idx, ino) >= 0;
}

/* ============================================================
** ufsd_nam_dir_nlink
**
** A directory's link count is 2 plus its subdirectories.  Directories made
** by earlier releases never counted their children, so a decrement stops at
** 2: the count then stays what it was instead of going below the "." and
** ".." every directory has.
** ============================================================ */
int
ufsd_nam_dir_nlink(UFSD_DISK *disk, unsigned ino, int delta)
{
    UFSD_DINODE d;

    if (ufsd_ino_read(disk, ino, &d) != UFSD_RC_OK) return UFSD_RC_IO;
    if (!is_dir(&d)) return UFSD_RC_OK;

    if (delta > 0) {
        if (d.nlink >= NAM_NLINK_MAX) return UFSD_RC_OK;
        d.nlink++;
    } else {
        if (d.nlink <= 2U) return UFSD_RC_OK;
        d.nlink--;
    }
    return ufsd_ino_write(disk, ino, &d) == UFSD_RC_OK ? UFSD_RC_OK : UFSD_RC_IO;
}

/* ============================================================
** ufsd_nam_open_count
**
** The global file table is the one record of what is open: every FOPEN adds
** an entry, every close, session end and abend cleanup takes it out.  An
** entry of a directory handle does not keep an inode alive.
** ============================================================ */
unsigned
ufsd_nam_open_count(const UFSD_ANCHOR *anchor, int disk_idx, unsigned ino)
{
    const UFSD_GFILE *g;
    unsigned          i;
    unsigned          n;

    if (!anchor || !anchor->gfiles) return 0;

    n = 0;
    for (i = 0; i < anchor->max_gfiles; i++) {
        g = &anchor->gfiles[i];
        if (!(g->flags & UFSD_GF_USED) || (g->flags & UFSD_GF_DIR)) continue;
        if (g->disk_idx == disk_idx && g->ino == ino) n++;
    }
    return n;
}

/* ============================================================
** ufsd_nam_unlink
**
** The directory entry of inode `ino` is gone; *dino is the inode as read
** before.  One link less.  At zero the inode and its blocks are freed -- but
** not while a file is open on it: the inode then stays, with no link, until
** the last close (ufsd_nam_close) or, if the server stops first, the next
** mount (ufsd_nam_reclaim).  The scans count it as in use, so nothing else
** is given its blocks.
**
** The caller persists the superblock.
** ============================================================ */
int
ufsd_nam_unlink(UFSD_ANCHOR *anchor, int disk_idx, UFSD_DISK *disk,
                unsigned ino, UFSD_DINODE *dino)
{
    int rc;

    if (dino->nlink > 0) dino->nlink--;

    if (dino->nlink > 0 || ufsd_nam_open_count(anchor, disk_idx, ino) > 0)
        return ufsd_ino_write(disk, ino, dino) == UFSD_RC_OK
               ? UFSD_RC_OK : UFSD_RC_IO;

    /* The directory entry is already gone.  Report a failure rather than
    ** claiming a clean unlink: what could not be released stays attributed
    ** to the inode until MODIFY REBUILD or the next mount. */
    rc = ufsd_fil_free_blocks(disk, dino);
    if (rc != UFSD_RC_OK) return rc;
    return ufsd_fil_release_inode(disk, ino);
}

/* ============================================================
** ufsd_nam_close
**
** Release global file table entry `gidx`.  When it was the last open file
** of an inode that has no name any more, free the blocks and the inode.
** ============================================================ */
int
ufsd_nam_close(UFSD_ANCHOR *anchor, unsigned gidx)
{
    UFSD_GFILE  g;
    const UFSD_STC *stc;
    UFSD_DISK  *disk;
    UFSD_DINODE dino;
    int         rc;

    if (!anchor || !anchor->gfiles || gidx >= anchor->max_gfiles)
        return UFSD_RC_OK;

    g = anchor->gfiles[gidx];
    ufsd_gft_release(anchor, gidx);

    if (!(g.flags & UFSD_GF_USED) || (g.flags & UFSD_GF_DIR)) return UFSD_RC_OK;

    stc = (const UFSD_STC *)anchor->server_stc;
    if (!stc || g.disk_idx < 0 || (unsigned)g.disk_idx >= stc->ndisks)
        return UFSD_RC_OK;
    disk = stc->disks[g.disk_idx];
    if (!disk) return UFSD_RC_OK;

    if (ufsd_nam_open_count(anchor, g.disk_idx, g.ino) > 0) return UFSD_RC_OK;

    if (ufsd_ino_read(disk, g.ino, &dino) != UFSD_RC_OK) return UFSD_RC_IO;
    if (dino.mode == 0 || dino.nlink != 0) return UFSD_RC_OK;

    rc = ufsd_fil_free_blocks(disk, &dino);
    if (rc != UFSD_RC_OK) return rc;
    rc = ufsd_fil_release_inode(disk, g.ino);
    if (rc != UFSD_RC_OK) return rc;
    return ufsd_sb_write(disk);
}

/* ============================================================
** ufsd_nam_reclaim
**
** A file that is open when its last name goes keeps its inode, with a link
** count of 0.  If the server stops before the last close, nobody has the file
** open at the next mount, and nothing names it: its inode and blocks are
** garbage that the scans would count as used for ever.  Every inode in use
** with no link is freed here.  No writer of this format leaves a named inode
** at 0 links.
**
** A read-only mount scans and writes never.  One message when something was
** reclaimed, one when the scan could not finish.  A failure does not fail the
** mount: the inodes stay as they were and the next mount tries again.
** ============================================================ */

/* The inodes of one block of the inode list that are in use and have no
** link; base is the number of the first inode in the block. */
static unsigned
orphans_in_block(const char *buf, unsigned base, unsigned ipb, unsigned *cand)
{
    const UFSD_DINODE *dip;
    unsigned           i;
    unsigned           n;

    n = 0;
    for (i = 0; i < ipb; i++) {
        if (base + i <= 1U) continue;           /* reserved */
        dip = (const UFSD_DINODE *)(buf + i * UFSD_INODE_SIZE);
        if (dip->mode != 0 && dip->nlink == 0) cand[n++] = base + i;
    }
    return n;
}

static int
reclaim_one(UFSD_DISK *disk, unsigned ino)
{
    UFSD_DINODE d;
    int         rc;

    if (ufsd_ino_read(disk, ino, &d) != UFSD_RC_OK) return UFSD_RC_IO;
    rc = ufsd_fil_free_blocks(disk, &d);
    if (rc != UFSD_RC_OK) return rc;
    return ufsd_fil_release_inode(disk, ino);
}

int
ufsd_nam_reclaim(UFSD_DISK *disk)
{
    char     *buf;
    unsigned  cand[NAM_IPB_MAX];
    unsigned  ipb;
    unsigned  sector;
    unsigned  k;
    unsigned  ncand;
    unsigned  found;
    unsigned  before;
    int       rc;

    if (!disk) return UFSD_RC_IO;
    if ((disk->flags & UFSD_DISK_RDONLY) || disk->mount_mode == UFSD_MOUNT_RO)
        return UFSD_RC_OK;

    ipb = disk->sb.inodes_per_block;
    if (ipb == 0) ipb = (unsigned)disk->blksize / UFSD_INODE_SIZE;
    if (ipb > NAM_IPB_MAX) return UFSD_RC_CORRUPT;

    buf = (char *)malloc(disk->blksize);
    if (!buf) return UFSD_RC_IO;

    found  = 0;
    before = disk->sb.total_freeblock;
    rc     = UFSD_RC_OK;

    for (sector = disk->sb.ilist_sector;
         sector < disk->sb.datablock_start && rc == UFSD_RC_OK;
         sector++) {

        if (ufsd_blk_read(disk, sector, buf) != UFSD_RC_OK) {
            rc = UFSD_RC_IO;
            continue;
        }

        /* Collect first, free after: freeing writes this very block. */
        ncand = orphans_in_block(buf, (sector - disk->sb.ilist_sector) * ipb
                                      + 1U, ipb, cand);
        for (k = 0; k < ncand && rc == UFSD_RC_OK; k++) {
            rc = reclaim_one(disk, cand[k]);
            if (rc == UFSD_RC_OK) found++;
        }
    }
    free(buf);

    if (found > 0) {
        int wrc = ufsd_sb_write(disk);

        if (rc == UFSD_RC_OK) rc = wrc;
        wtof("UFSD160I %u UNLINKED INODE(S) OF DSN=%s RECLAIMED "
             "(%u BLOCKS FREED)", found, disk->dsn,
             disk->sb.total_freeblock - before);
    }
    if (rc != UFSD_RC_OK)
        wtof("UFSD161W RECLAIM OF UNLINKED INODES OF DSN=%s STOPPED RC=%d",
             disk->dsn, rc);
    return rc;
}

/* ============================================================
** Names for a request: the leaf of a path that does not exist yet
** ============================================================ */

/* Resolve `path` for a name that may be new.  On OK, *ino is the inode the
** name has now (0 when it is free) and, when it is free, *parent is the
** directory that takes it and `name` the name to give.
**
** A name that does not exist and cannot be made fails the same way MKDIR
** does: NOFILE when a directory on the way is missing, NAMETOOLONG when
** the last component is longer than a name can be, NOTDIR when the directory
** it goes into is a file. */
static int
leaf_for_new(UFSD_DISK *disk, unsigned start, const char *mnt_path,
             unsigned *ino, unsigned *parent, char *name)
{
    UFSD_DINODE pd;
    const char *slash;
    const char *base;

    *parent  = 0;
    name[0]  = '\0';
    *ino = ufsd_path_lookup(disk, start, mnt_path, parent, name);
    if (*ino != 0) return UFSD_RC_OK;

    if (*parent == 0 || name[0] == '\0') return UFSD_RC_NOFILE;

    /* path_lookup stops at the first missing component: it is the leaf only
    ** when it is the last one. */
    slash = strrchr(mnt_path, '/');
    base  = slash ? slash + 1 : mnt_path;
    if (strcmp(name, base) != 0) {
        if (strlen(base) > UFSD_NAME_MAX
            && strncmp(name, base, UFSD_NAME_MAX) == 0)
            return UFSD_RC_NAMETOOLONG;
        return UFSD_RC_NOFILE;
    }
    if (is_dot(name)) return UFSD_RC_INVALID;

    if (ufsd_ino_read(disk, *parent, &pd) != UFSD_RC_OK) return UFSD_RC_IO;
    if (!is_dir(&pd)) return UFSD_RC_NOTDIR;
    return UFSD_RC_OK;
}


/* ============================================================
** do_utime
**
** Request:  [0..3] flags, [4..11] atime, [12..19] mtime, [20..] path.
** A time that is not given is the current time.
** ============================================================ */
static int
do_utime(UFSD_STC *stc, UFSD_SESSION *sess, const UFSREQ *req)
{
    UFSD_UFS    *ufs;
    UFSD_DISK   *disk;
    UFSD_DINODE  dino;
    mtime64_t    now;
    const char  *path;
    const char  *mnt_path;
    unsigned     len;
    unsigned     flags;
    unsigned     start_ino;
    unsigned     ino;
    int          didx;
    int          rc;

    ufs = (UFSD_UFS *)sess->ufs;
    if (!ufs) return UFSD_RC_BADSESS;

    path = req_str(req, UFSD_UTIME_PATH, &len);
    if (path == NULL || len == 0) return UFSD_RC_INVALID;
    memcpy(&flags, req->data, sizeof flags);

    disk = ufsd_fil_resolve(stc, ufs, path, &didx, &start_ino, &mnt_path);
    if (!disk) return UFSD_RC_IO;

    ino = ufsd_path_lookup(disk, start_ino, mnt_path, NULL, NULL);
    if (ino == 0) return UFSD_RC_NOFILE;

    rc = ufsd_fil_check_write(disk, sess);
    if (rc != UFSD_RC_OK) return rc;

    if (ufsd_ino_read(disk, ino, &dino) != UFSD_RC_OK) return UFSD_RC_IO;

    mtime64(&now);
    if (flags & UFSD_UTIME_ATIME) memcpy(&dino.atime, req->data + 4, 8);
    else                          dino.atime.v2 = now;
    if (flags & UFSD_UTIME_MTIME) memcpy(&dino.mtime, req->data + 12, 8);
    else                          dino.mtime.v2 = now;

    return ufsd_ino_write(disk, ino, &dino) == UFSD_RC_OK
           ? UFSD_RC_OK : UFSD_RC_IO;
}

/* ============================================================
** do_statfs
**
** Request:  [0..] path.   Response: UFSD_STATFS_RLEN bytes.
** ============================================================ */
static int
do_statfs(UFSD_STC *stc, UFSD_SESSION *sess, const UFSREQ *req,
          char *resp_data, unsigned *resp_data_len)
{
    UFSD_UFS    *ufs;
    UFSD_DISK   *disk;
    const char  *path;
    const char  *mnt_path;
    unsigned     len;
    unsigned     start_ino;
    unsigned     ipb;
    unsigned     v[7];
    int          didx;

    ufs = (UFSD_UFS *)sess->ufs;
    if (!ufs) return UFSD_RC_BADSESS;

    path = req_str(req, 0U, &len);
    if (path == NULL || len == 0) return UFSD_RC_INVALID;

    disk = ufsd_fil_resolve(stc, ufs, path, &didx, &start_ino, &mnt_path);
    if (!disk) return UFSD_RC_IO;

    if (ufsd_path_lookup(disk, start_ino, mnt_path, NULL, NULL) == 0)
        return UFSD_RC_NOFILE;

    ipb = disk->sb.inodes_per_block;
    if (ipb == 0) ipb = (unsigned)disk->blksize / UFSD_INODE_SIZE;

    v[0] = (unsigned)disk->blksize;
    v[1] = disk->sb.volume_size - disk->sb.datablock_start;
    v[2] = disk->sb.total_freeblock;
    v[3] = (disk->sb.datablock_start - disk->sb.ilist_sector) * ipb - 1U;
    v[4] = disk->sb.total_freeinode;
    v[5] = UFSD_NAME_MAX;
    v[6] = 0;
    if (disk->mount_mode == UFSD_MOUNT_RO || (disk->flags & UFSD_DISK_RDONLY))
        v[6] |= UFSD_STFS_RDONLY;
    if (disk->mount_owner[0] != '\0')
        v[6] |= UFSD_STFS_OWNER;

    memcpy(resp_data, v, sizeof v);
    *resp_data_len = UFSD_STATFS_RLEN;
    return UFSD_RC_OK;
}

/* ============================================================
** The two names of LINK and RENAME
** ============================================================ */

typedef struct nam_pair NAM_PAIR;
struct nam_pair {
    UFSD_DISK *odisk;                       /* filesystem of the old name  */
    UFSD_DISK *ndisk;                       /* filesystem of the new name  */
    int        odidx;
    int        ndidx;
    unsigned   oino;                        /* inode of the old name       */
    unsigned   opar;                        /* its directory (0: a root)   */
    unsigned   nino;                        /* inode of the new name or 0  */
    unsigned   npar;                        /* directory the new name is in */
    char       oname[UFSD_NAME_MAX + 1];
    char       nname[UFSD_NAME_MAX + 1];
};

/* Request [0..]: old path, NUL, new path, NUL, both ending inside the
** request. */
static int
req_two_paths(const UFSREQ *req, const char **opath, const char **npath)
{
    unsigned olen;
    unsigned nlen;

    *opath = req_str(req, 0U, &olen);
    if (*opath == NULL || olen == 0) return UFSD_RC_INVALID;
    *npath = req_str(req, olen + 1U, &nlen);
    if (*npath == NULL || nlen == 0) return UFSD_RC_INVALID;
    return UFSD_RC_OK;
}

/* Both names looked up: the old one has to exist (NOFILE), the new one has
** to be a name that exists or can be made (leaf_for_new). */
static int
pair_resolve(UFSD_STC *stc, UFSD_SESSION *sess, const UFSREQ *req,
             NAM_PAIR *p)
{
    UFSD_UFS   *ufs;
    const char *opath;
    const char *npath;
    const char *omnt;
    const char *nmnt;
    unsigned    ostart;
    unsigned    nstart;
    int         rc;

    ufs = (UFSD_UFS *)sess->ufs;
    if (!ufs) return UFSD_RC_BADSESS;

    rc = req_two_paths(req, &opath, &npath);
    if (rc != UFSD_RC_OK) return rc;

    p->odisk = ufsd_fil_resolve(stc, ufs, opath, &p->odidx, &ostart, &omnt);
    p->ndisk = ufsd_fil_resolve(stc, ufs, npath, &p->ndidx, &nstart, &nmnt);
    if (!p->odisk || !p->ndisk) return UFSD_RC_IO;

    p->opar     = 0;
    p->oname[0] = '\0';
    p->oino = ufsd_path_lookup(p->odisk, ostart, omnt, &p->opar, p->oname);
    if (p->oino == 0) return UFSD_RC_NOFILE;

    return leaf_for_new(p->ndisk, nstart, nmnt, &p->nino, &p->npar, p->nname);
}

/* ============================================================
** do_link
**
** Request:  [0..] old path, then new path.
**
** Order of the answers, as in Unix: the old name has to exist (NOFILE), the
** new one must not (EXIST) and must have a directory to go into (NOFILE,
** NOTDIR), both on one filesystem (XDEV); then the mount's write rules
** (ROFS, EACCES), a directory is refused (PERM), and a link count at its
** limit (MLINK).
**
** Order of the writes: the count first, then the name.  A stop between them
** leaves one link too many, never a second name for an inode that would be
** freed at the first remove.
** ============================================================ */
static int
do_link(UFSD_STC *stc, UFSD_SESSION *sess, const UFSREQ *req)
{
    NAM_PAIR    p;
    UFSD_DINODE dino;
    int         rc;

    rc = pair_resolve(stc, sess, req, &p);
    if (rc != UFSD_RC_OK) return rc;
    if (p.nino != 0) return UFSD_RC_EXIST;
    if (p.odidx != p.ndidx) return UFSD_RC_XDEV;

    rc = ufsd_fil_check_write(p.odisk, sess);
    if (rc != UFSD_RC_OK) return rc;

    if (ufsd_ino_read(p.odisk, p.oino, &dino) != UFSD_RC_OK) return UFSD_RC_IO;
    if (is_dir(&dino)) return UFSD_RC_PERM;
    if (dino.nlink >= NAM_NLINK_MAX) return UFSD_RC_MLINK;

    dino.nlink++;
    if (ufsd_ino_write(p.odisk, p.oino, &dino) != UFSD_RC_OK)
        return UFSD_RC_IO;

    rc = ufsd_dir_add(p.odisk, p.npar, p.nname, p.oino);
    if (rc != UFSD_RC_OK) {
        dino.nlink--;
        (void)ufsd_ino_write(p.odisk, p.oino, &dino);   /* already failing */
        return rc;
    }

    return ufsd_sb_write(p.odisk);
}

/* ============================================================
** dotdot_set
**
** Point the ".." entry of directory `dir_ino` at `parent_ino`.  The "." and
** ".." entries are the first two of a directory's first block and nothing
** ever removes them.
** ============================================================ */
static UFSD_DIRENT *
find_entry(char *buf, unsigned nde, const char *name)
{
    UFSD_DIRENT *de = (UFSD_DIRENT *)buf;
    unsigned     j;

    for (j = 0; j < nde; j++, de++) {
        if (de->ino != 0 && strcmp(de->name, name) == 0) return de;
    }
    return NULL;
}

static int
dotdot_set(UFSD_DISK *disk, unsigned dir_ino, unsigned parent_ino)
{
    UFSD_DINODE  d;
    UFSD_DIRENT *de;
    char        *buf;
    int          rc;

    if (ufsd_ino_read(disk, dir_ino, &d) != UFSD_RC_OK) return UFSD_RC_IO;
    if (d.addr[0] == 0) return UFSD_RC_IO;

    buf = (char *)malloc(disk->blksize);
    if (!buf) return UFSD_RC_IO;

    rc = UFSD_RC_IO;
    if (ufsd_blk_read(disk, d.addr[0], buf) == UFSD_RC_OK) {
        de = find_entry(buf, (unsigned)disk->blksize / UFSD_DIRENT_SIZE, "..");
        if (de != NULL) {
            de->ino = parent_ino;
            if (ufsd_blk_write(disk, d.addr[0], buf) == UFSD_RC_OK)
                rc = UFSD_RC_OK;
        }
    }
    free(buf);
    return rc;
}

/* Is directory `dir` the directory `top`, or somewhere below it?  Walks up
** through the ".." entries; the root is its own parent.  1 yes, 0 no, -1 when
** the walk cannot be finished (damaged directory, or no end in sight). */
static int
dir_is_within(UFSD_DISK *disk, unsigned top, unsigned dir)
{
    unsigned cur = dir;
    unsigned up;
    unsigned i;

    for (i = 0; i < NAM_WALK_MAX; i++) {
        if (cur == top) return 1;
        if (cur == UFSD_ROOT_INO) return 0;
        up = ufsd_dir_lookup(disk, cur, "..");
        if (up == 0) return -1;
        if (up == cur) return 0;
        cur = up;
    }
    return -1;
}

/* ============================================================
** do_rename
**
** Request:  [0..] old path, then new path.
**
** Order of the answers: the old name has to exist (NOFILE; the root, a mount
** point's root, "." and ".." are INVALID), the new one needs a directory to go
** into (NOFILE, NAMETOOLONG, NOTDIR), both are on one filesystem (XDEV), the
** mount's write rules (ROFS, EACCES), a mount point is BUSY, a directory goes
** nowhere below itself (INVALID), and then what is already under the new name:
**   - the same inode: nothing happens, and that is success;
**   - a file replaces a file; a directory replaces an empty directory
**     (NOTEMPTY otherwise); a file over a directory is ISDIR, a directory
**     over a file NOTDIR.
**
** Order of the writes, for a name that changes the directory and so on:
**   1. a file's link count + 1; a directory's new parent's count + 1
**   2. the entry under the new name is removed, if there was one
**   3. the new entry is added
**   4. a directory that changed its parent gets its ".." rewritten
**   5. the old entry is removed
**   6. the file's count - 1; the old parent's count - 1
**   7. what the new name used to be loses a link, and is freed unless a file
**      is open on it
** At every step each name points at an inode in use and each count is at
** least the number of names.  What a stop at step 2 to 5 leaves is a file under
** two names with a count of 2, or a directory under two names; step 7 not done
** leaves the replaced inode with no name (a leak, but never a loss).
** ============================================================ */

typedef struct nam_ren NAM_REN;
struct nam_ren {
    NAM_PAIR    p;
    UFSD_DINODE odino;                      /* the inode that moves        */
    UFSD_DINODE ndino;                      /* what the new name was       */
    int         odir;                       /* the moving inode is a directory */
    int         moved;                      /* a directory changes its parent */
    int         bumped;                     /* the file's count was raised */
};

#define NAM_SAME  (-1)    /* both names are one inode: nothing to do */

/* A directory goes nowhere below itself, and a mount point stays. */
static int
rename_check_source(const UFSD_STC *stc, const NAM_REN *r)
{
    int within;

    if (!r->odir) return UFSD_RC_OK;
    if (is_mount_point(stc, r->p.odidx, r->p.oino)) return UFSD_RC_BUSY;

    within = dir_is_within(r->p.odisk, r->p.oino, r->p.npar);
    if (within < 0) return UFSD_RC_IO;
    return within > 0 ? UFSD_RC_INVALID : UFSD_RC_OK;
}

/* What is already under the new name decides what the request does. */
static int
rename_check_target(const UFSD_STC *stc, NAM_REN *r)
{
    if (r->p.nino == 0) return UFSD_RC_OK;
    if (r->p.nino == r->p.oino) return NAM_SAME;

    if (ufsd_ino_read(r->p.odisk, r->p.nino, &r->ndino) != UFSD_RC_OK)
        return UFSD_RC_IO;
    if (!is_dir(&r->ndino)) return r->odir ? UFSD_RC_NOTDIR : UFSD_RC_OK;

    if (is_mount_point(stc, r->p.ndidx, r->p.nino)) return UFSD_RC_BUSY;
    if (!r->odir) return UFSD_RC_ISDIR;
    return ufsd_fil_dir_empty(r->p.odisk, r->p.nino)
           ? UFSD_RC_OK : UFSD_RC_NOTEMPTY;
}

static int
rename_check(const UFSD_STC *stc, UFSD_SESSION *sess, NAM_REN *r)
{
    int rc;

    if (r->p.opar == 0 || is_dot(r->p.oname)) return UFSD_RC_INVALID;
    if (r->p.nino != 0 && (r->p.npar == 0 || is_dot(r->p.nname)))
        return UFSD_RC_INVALID;
    if (r->p.odidx != r->p.ndidx) return UFSD_RC_XDEV;

    rc = ufsd_fil_check_write(r->p.odisk, sess);
    if (rc != UFSD_RC_OK) return rc;

    if (ufsd_ino_read(r->p.odisk, r->p.oino, &r->odino) != UFSD_RC_OK)
        return UFSD_RC_IO;
    r->odir = is_dir(&r->odino);

    rc = rename_check_source(stc, r);
    if (rc != UFSD_RC_OK) return rc;
    return rename_check_target(stc, r);
}

/* Step 1: a count never lower than the number of names. */
static int
rename_raise(NAM_REN *r)
{
    if (r->odir) {
        return r->moved ? ufsd_nam_dir_nlink(r->p.odisk, r->p.npar, 1)
                        : UFSD_RC_OK;
    }
    if (r->odino.nlink >= NAM_NLINK_MAX) return UFSD_RC_OK;

    r->odino.nlink++;
    if (ufsd_ino_write(r->p.odisk, r->p.oino, &r->odino) != UFSD_RC_OK)
        return UFSD_RC_IO;
    r->bumped = 1;
    return UFSD_RC_OK;
}

/* Nothing is named differently yet: take the raised count back. */
static void
rename_undo(NAM_REN *r)
{
    if (r->bumped) {
        r->odino.nlink--;
        (void)ufsd_ino_write(r->p.odisk, r->p.oino, &r->odino);
        r->bumped = 0;
    } else if (r->moved) {
        (void)ufsd_nam_dir_nlink(r->p.odisk, r->p.npar, -1);
    }
}

/* Steps 2 to 4: the new name goes in (the replaced one out first), and a
** moved directory's ".." follows.  A failure puts back what it took. */
static int
rename_swap(NAM_REN *r)
{
    const NAM_PAIR *p = &r->p;
    int             rc;

    if (p->nino != 0) {
        rc = ufsd_dir_remove(p->odisk, p->npar, p->nname);
        if (rc != UFSD_RC_OK) return rc;
    }

    rc = ufsd_dir_add(p->odisk, p->npar, p->nname, p->oino);
    if (rc == UFSD_RC_OK && r->moved)
        rc = dotdot_set(p->odisk, p->oino, p->npar);
    if (rc == UFSD_RC_OK) return UFSD_RC_OK;

    /* the new name is not there, or not complete: back to what was */
    if (p->nino != 0 || r->moved)
        (void)ufsd_dir_remove(p->odisk, p->npar, p->nname);
    if (p->nino != 0)
        (void)ufsd_dir_add(p->odisk, p->npar, p->nname, p->nino);
    return rc;
}

/* Step 7: what the new name used to be. */
static int
rename_release_target(UFSD_ANCHOR *anchor, NAM_REN *r)
{
    const NAM_PAIR *p = &r->p;
    int             rc;

    if (!is_dir(&r->ndino))
        return ufsd_nam_unlink(anchor, p->ndidx, p->odisk, p->nino, &r->ndino);

    rc = ufsd_nam_dir_nlink(p->odisk, p->npar, -1);   /* its ".." */
    if (rc != UFSD_RC_OK) return rc;
    r->ndino.nlink = 0;
    rc = ufsd_fil_free_blocks(p->odisk, &r->ndino);
    if (rc != UFSD_RC_OK) return rc;
    return ufsd_fil_release_inode(p->odisk, p->nino);
}

/* Steps 5 to 7: from the removal of the old name the request is done,
** whatever fails. */
static int
rename_settle(UFSD_ANCHOR *anchor, NAM_REN *r)
{
    const NAM_PAIR *p = &r->p;
    int             rc;

    rc = ufsd_dir_remove(p->odisk, p->opar, p->oname);
    if (rc != UFSD_RC_OK) return rc;

    if (r->bumped) {
        r->odino.nlink--;
        if (ufsd_ino_write(p->odisk, p->oino, &r->odino) != UFSD_RC_OK)
            return UFSD_RC_IO;
    }
    if (r->moved) {
        rc = ufsd_nam_dir_nlink(p->odisk, p->opar, -1);
        if (rc != UFSD_RC_OK) return rc;
    }

    if (p->nino != 0) {
        rc = rename_release_target(anchor, r);
        if (rc != UFSD_RC_OK) return rc;
    }
    return ufsd_sb_write(p->odisk);
}

static int
do_rename(UFSD_ANCHOR *anchor, UFSD_STC *stc, UFSD_SESSION *sess,
          const UFSREQ *req)
{
    NAM_REN r;
    int     rc;

    memset(&r, 0, sizeof r);
    rc = pair_resolve(stc, sess, req, &r.p);
    if (rc != UFSD_RC_OK) return rc;

    rc = rename_check(stc, sess, &r);
    if (rc == NAM_SAME) return UFSD_RC_OK;
    if (rc != UFSD_RC_OK) return rc;

    r.moved = r.odir && r.p.opar != r.p.npar;

    rc = rename_raise(&r);
    if (rc != UFSD_RC_OK) return rc;

    rc = rename_swap(&r);
    if (rc != UFSD_RC_OK) {
        rename_undo(&r);
        return rc;
    }
    return rename_settle(anchor, &r);
}

/* ============================================================
** ufsd_nam_dispatch
** ============================================================ */
int
ufsd_nam_dispatch(UFSD_ANCHOR *anchor, UFSD_STC *stc, UFSD_SESSION *sess,
                  const UFSREQ *req, char *resp_data,
                  unsigned *resp_data_len)
{
    switch (req->func) {

    case UFSREQ_RENAME:
        return do_rename(anchor, stc, sess, req);

    case UFSREQ_LINK:
        return do_link(stc, sess, req);

    case UFSREQ_UTIME:
        return do_utime(stc, sess, req);

    case UFSREQ_STATFS:
        return do_statfs(stc, sess, req, resp_data, resp_data_len);

    default:
        return UFSD_RC_NOTIMPL;
    }
}
