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
is_mount_point(UFSD_STC *stc, int disk_idx, unsigned ino)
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
ufsd_nam_open_count(UFSD_ANCHOR *anchor, int disk_idx, unsigned ino)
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
    return ufsd_inode_release(disk, ino);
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
    UFSD_STC   *stc;
    UFSD_DISK  *disk;
    UFSD_DINODE dino;
    int         rc;

    if (!anchor || !anchor->gfiles || gidx >= anchor->max_gfiles)
        return UFSD_RC_OK;

    g = anchor->gfiles[gidx];
    ufsd_gft_release(anchor, gidx);

    if (!(g.flags & UFSD_GF_USED) || (g.flags & UFSD_GF_DIR)) return UFSD_RC_OK;

    stc = (UFSD_STC *)anchor->server_stc;
    if (!stc || g.disk_idx < 0 || (unsigned)g.disk_idx >= stc->ndisks)
        return UFSD_RC_OK;
    disk = stc->disks[g.disk_idx];
    if (!disk) return UFSD_RC_OK;

    if (ufsd_nam_open_count(anchor, g.disk_idx, g.ino) > 0) return UFSD_RC_OK;

    if (ufsd_ino_read(disk, g.ino, &dino) != UFSD_RC_OK) return UFSD_RC_IO;
    if (dino.mode == 0 || dino.nlink != 0) return UFSD_RC_OK;

    rc = ufsd_fil_free_blocks(disk, &dino);
    if (rc != UFSD_RC_OK) return rc;
    rc = ufsd_inode_release(disk, g.ino);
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
int
ufsd_nam_reclaim(UFSD_DISK *disk)
{
    char        *buf;
    unsigned     cand[NAM_IPB_MAX];
    UFSD_DINODE *dip;
    UFSD_DINODE  d;
    unsigned     ipb;
    unsigned     sector;
    unsigned     i;
    unsigned     k;
    unsigned     ncand;
    unsigned     found;
    unsigned     before;
    int          rc;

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
            break;
        }

        /* Collect first, free after: freeing writes this very block. */
        ncand = 0;
        for (i = 0; i < ipb; i++) {
            unsigned ino = (sector - disk->sb.ilist_sector) * ipb + i + 1U;

            if (ino <= 1U) continue;           /* reserved */
            dip = (UFSD_DINODE *)(buf + i * UFSD_INODE_SIZE);
            if (dip->mode != 0 && dip->nlink == 0) cand[ncand++] = ino;
        }

        for (k = 0; k < ncand && rc == UFSD_RC_OK; k++) {
            if (ufsd_ino_read(disk, cand[k], &d) != UFSD_RC_OK) {
                rc = UFSD_RC_IO;
                break;
            }
            rc = ufsd_fil_free_blocks(disk, &d);
            if (rc != UFSD_RC_OK) break;
            rc = ufsd_inode_release(disk, cand[k]);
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
** do_utime
**
** Request:  [0..3] flags, [4..11] atime, [12..19] mtime, [20..] path.
** A time that is not given is the current time.
** ============================================================ */
static int
do_utime(UFSD_STC *stc, UFSD_SESSION *sess, UFSREQ *req)
{
    UFSD_UFS    *ufs;
    UFSD_DISK   *disk;
    UFSD_DINODE  dino;
    mtime64_t    now;
    UFSD_RESOLVED r;
    const char  *path;
    unsigned     len;
    unsigned     flags;
    unsigned     ino;
    int          rc;

    ufs = (UFSD_UFS *)sess->ufs;
    if (!ufs) return UFSD_RC_BADSESS;

    path = req_str(req, UFSD_UTIME_PATH, &len);
    if (path == NULL || len == 0) return UFSD_RC_INVALID;
    memcpy(&flags, req->data, sizeof flags);

    /* A link in the last component is followed: the times of what it
    ** points at change. */
    rc = ufsd_resolve(stc, ufs, path, 0U, &r);
    if (rc != UFSD_RC_OK) return rc;
    if (r.ino == 0) return UFSD_RC_NOFILE;
    disk = r.disk;
    ino  = r.ino;

    rc = ufsd_check_write(disk, sess);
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
do_statfs(UFSD_STC *stc, UFSD_SESSION *sess, UFSREQ *req,
          char *resp_data, unsigned *resp_data_len)
{
    UFSD_UFS    *ufs;
    UFSD_DISK   *disk;
    UFSD_RESOLVED r;
    const char  *path;
    unsigned     len;
    unsigned     ipb;
    unsigned     v[7];
    int          rc;

    ufs = (UFSD_UFS *)sess->ufs;
    if (!ufs) return UFSD_RC_BADSESS;

    path = req_str(req, 0U, &len);
    if (path == NULL || len == 0) return UFSD_RC_INVALID;

    rc = ufsd_resolve(stc, ufs, path, 0U, &r);
    if (rc != UFSD_RC_OK) return rc;
    if (r.ino == 0) return UFSD_RC_NOFILE;
    disk = r.disk;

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
do_link(UFSD_STC *stc, UFSD_SESSION *sess, UFSREQ *req)
{
    UFSD_UFS    *ufs;
    UFSD_DISK   *odisk;
    UFSD_DINODE  dino;
    UFSD_RESOLVED o;
    UFSD_RESOLVED n;
    const char  *opath;
    const char  *npath;
    unsigned     olen;
    unsigned     nlen;
    int          rc;

    ufs = (UFSD_UFS *)sess->ufs;
    if (!ufs) return UFSD_RC_BADSESS;

    opath = req_str(req, 0U, &olen);
    if (opath == NULL || olen == 0) return UFSD_RC_INVALID;
    npath = req_str(req, olen + 1U, &nlen);
    if (npath == NULL || nlen == 0) return UFSD_RC_INVALID;

    /* A link in the last component is the name, not what it points at: a
    ** link to a symbolic link links the symbolic link itself, and a new
    ** name that is a symbolic link exists. */
    rc = ufsd_resolve(stc, ufs, opath, UFSD_RES_NOFOLLOW, &o);
    if (rc != UFSD_RC_OK) return rc;
    if (o.ino == 0) return UFSD_RC_NOFILE;

    rc = ufsd_resolve(stc, ufs, npath, UFSD_RES_NOFOLLOW, &n);
    if (rc != UFSD_RC_OK) return rc;
    if (n.ino != 0) return UFSD_RC_EXIST;
    if (is_dot(n.name)) return UFSD_RC_INVALID;

    if (o.didx != n.didx) return UFSD_RC_XDEV;
    odisk = o.disk;

    rc = ufsd_check_write(odisk, sess);
    if (rc != UFSD_RC_OK) return rc;

    if (ufsd_ino_read(odisk, o.ino, &dino) != UFSD_RC_OK) return UFSD_RC_IO;
    if (is_dir(&dino)) return UFSD_RC_PERM;
    if (dino.nlink >= NAM_NLINK_MAX) return UFSD_RC_MLINK;

    dino.nlink++;
    if (ufsd_ino_write(odisk, o.ino, &dino) != UFSD_RC_OK) return UFSD_RC_IO;

    rc = ufsd_dir_add(odisk, n.parent_ino, n.name, o.ino);
    if (rc != UFSD_RC_OK) {
        dino.nlink--;
        (void)ufsd_ino_write(odisk, o.ino, &dino);   /* already failing */
        return rc;
    }

    return ufsd_sb_write(odisk);
}

/* ============================================================
** dotdot_set
**
** Point the ".." entry of directory `dir_ino` at `parent_ino`.  The "." and
** ".." entries are the first two of a directory's first block and nothing
** ever removes them.
** ============================================================ */
static int
dotdot_set(UFSD_DISK *disk, unsigned dir_ino, unsigned parent_ino)
{
    UFSD_DINODE  d;
    UFSD_DIRENT *de;
    char        *buf;
    unsigned     j;
    unsigned     nde;
    int          rc;

    if (ufsd_ino_read(disk, dir_ino, &d) != UFSD_RC_OK) return UFSD_RC_IO;
    if (d.addr[0] == 0) return UFSD_RC_IO;

    buf = (char *)malloc(disk->blksize);
    if (!buf) return UFSD_RC_IO;

    rc  = UFSD_RC_IO;
    nde = (unsigned)disk->blksize / UFSD_DIRENT_SIZE;
    if (ufsd_blk_read(disk, d.addr[0], buf) == UFSD_RC_OK) {
        de = (UFSD_DIRENT *)buf;
        for (j = 0; j < nde; j++, de++) {
            if (de->ino != 0 && strcmp(de->name, "..") == 0) {
                de->ino = parent_ino;
                if (ufsd_blk_write(disk, d.addr[0], buf) == UFSD_RC_OK)
                    rc = UFSD_RC_OK;
                break;
            }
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
static int
do_rename(UFSD_ANCHOR *anchor, UFSD_STC *stc, UFSD_SESSION *sess,
          UFSREQ *req)
{
    UFSD_UFS    *ufs;
    UFSD_DISK   *disk;
    UFSD_DINODE  odino;
    UFSD_DINODE  ndino;
    UFSD_RESOLVED o;
    UFSD_RESOLVED n;
    const char  *opath;
    const char  *npath;
    const char  *oname;
    const char  *nname;
    unsigned     olen;
    unsigned     nlen;
    unsigned     oino;
    unsigned     nino;
    unsigned     opar;
    unsigned     npar;
    int          odidx;
    int          ndidx;
    int          odir;
    int          moved;       /* a directory that changes its parent      */
    int          bumped;      /* the file's link count was raised         */
    int          rc;

    ufs = (UFSD_UFS *)sess->ufs;
    if (!ufs) return UFSD_RC_BADSESS;

    opath = req_str(req, 0U, &olen);
    if (opath == NULL || olen == 0) return UFSD_RC_INVALID;
    npath = req_str(req, olen + 1U, &nlen);
    if (npath == NULL || nlen == 0) return UFSD_RC_INVALID;

    /* A link in the last component is the name that moves, or the name that
    ** is replaced: not what it points at. */
    rc = ufsd_resolve(stc, ufs, opath, UFSD_RES_NOFOLLOW, &o);
    if (rc != UFSD_RC_OK) return rc;
    if (o.ino == 0) return UFSD_RC_NOFILE;
    /* the root of a filesystem has no parent and no name; "." and ".." are
    ** not names of their own */
    if (o.parent_ino == 0 || is_dot(o.name)) return UFSD_RC_INVALID;

    rc = ufsd_resolve(stc, ufs, npath, UFSD_RES_NOFOLLOW, &n);
    if (rc != UFSD_RC_OK) return rc;
    if (n.ino != 0 && (n.parent_ino == 0 || is_dot(n.name)))
        return UFSD_RC_INVALID;

    if (o.didx != n.didx) return UFSD_RC_XDEV;

    disk  = o.disk;
    oino  = o.ino;
    opar  = o.parent_ino;
    oname = o.name;
    nino  = n.ino;
    npar  = n.parent_ino;
    nname = n.name;
    ndidx = n.didx;
    odidx = o.didx;

    rc = ufsd_check_write(disk, sess);
    if (rc != UFSD_RC_OK) return rc;

    if (ufsd_ino_read(disk, oino, &odino) != UFSD_RC_OK) return UFSD_RC_IO;
    odir = is_dir(&odino);

    if (odir) {
        if (is_mount_point(stc, odidx, oino)) return UFSD_RC_BUSY;
        rc = dir_is_within(disk, oino, npar);
        if (rc < 0) return UFSD_RC_IO;
        if (rc > 0) return UFSD_RC_INVALID;
    }

    if (nino != 0) {
        if (nino == oino) return UFSD_RC_OK;     /* the same file, twice */

        if (ufsd_ino_read(disk, nino, &ndino) != UFSD_RC_OK) return UFSD_RC_IO;
        if (is_dir(&ndino)) {
            if (is_mount_point(stc, ndidx, nino)) return UFSD_RC_BUSY;
            if (!odir) return UFSD_RC_ISDIR;
            if (!ufsd_fil_dir_empty(disk, nino)) return UFSD_RC_NOTEMPTY;
        } else if (odir) {
            return UFSD_RC_NOTDIR;
        }
    }

    moved  = odir && opar != npar;
    bumped = 0;

    /* 1. a count never lower than the number of names */
    if (!odir) {
        if (odino.nlink < NAM_NLINK_MAX) {
            odino.nlink++;
            if (ufsd_ino_write(disk, oino, &odino) != UFSD_RC_OK)
                return UFSD_RC_IO;
            bumped = 1;
        }
    } else if (moved) {
        rc = ufsd_nam_dir_nlink(disk, npar, 1);
        if (rc != UFSD_RC_OK) return rc;
    }

    /* 2. the name that is replaced goes first */
    if (nino != 0) {
        rc = ufsd_dir_remove(disk, npar, nname);
        if (rc != UFSD_RC_OK) goto undo_count;
    }

    /* 3. the new name */
    rc = ufsd_dir_add(disk, npar, nname, oino);
    if (rc != UFSD_RC_OK) {
        if (nino != 0)                          /* give the old target back */
            (void)ufsd_dir_add(disk, npar, nname, nino);
        goto undo_count;
    }

    /* 4. a directory that changes its parent: ".." follows */
    if (moved) {
        rc = dotdot_set(disk, oino, npar);
        if (rc != UFSD_RC_OK) {
            (void)ufsd_dir_remove(disk, npar, nname);
            if (nino != 0)
                (void)ufsd_dir_add(disk, npar, nname, nino);
            goto undo_count;
        }
    }

    /* 5. the old name; from here on the request is done, whatever fails */
    rc = ufsd_dir_remove(disk, opar, oname);
    if (rc != UFSD_RC_OK) return rc;

    /* 6. the counts the old name held */
    if (bumped) {
        odino.nlink--;
        if (ufsd_ino_write(disk, oino, &odino) != UFSD_RC_OK) return UFSD_RC_IO;
    }
    if (moved) {
        rc = ufsd_nam_dir_nlink(disk, opar, -1);
        if (rc != UFSD_RC_OK) return rc;
    }

    /* 7. what the new name used to be */
    if (nino != 0) {
        if (is_dir(&ndino)) {
            rc = ufsd_nam_dir_nlink(disk, npar, -1);   /* its ".." */
            if (rc != UFSD_RC_OK) return rc;
            ndino.nlink = 0;
            rc = ufsd_fil_free_blocks(disk, &ndino);
            if (rc != UFSD_RC_OK) return rc;
            rc = ufsd_inode_release(disk, nino);
        } else {
            rc = ufsd_nam_unlink(anchor, ndidx, disk, nino, &ndino);
        }
        if (rc != UFSD_RC_OK) return rc;
    }

    return ufsd_sb_write(disk);

undo_count:
    /* Nothing is named differently yet: take the raised count back. */
    if (bumped) {
        odino.nlink--;
        (void)ufsd_ino_write(disk, oino, &odino);
    } else if (moved) {
        (void)ufsd_nam_dir_nlink(disk, npar, -1);
    }
    return rc;
}

/* ============================================================
** ufsd_nam_dispatch
** ============================================================ */
int
ufsd_nam_dispatch(UFSD_ANCHOR *anchor, UFSD_STC *stc, UFSD_SESSION *sess,
                  UFSREQ *req, char *resp_data, unsigned *resp_data_len)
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
