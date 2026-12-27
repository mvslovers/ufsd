/* UFSD#NAM.C - Names and links
**
** #213: RENAME, LINK, UTIME and STATFS, and the open count that lets a file
** outlive its last name.  #289: CHMOD and CHOWN, and the permissions the
** other requests need (ufsd#prm.c decides, ufsdprm.h has the rules).
**
** ufsd_nam_dispatch   RENAME, LINK, UTIME, STATFS, CHMOD, CHOWN
** ufsd_nam_open_count open files of an inode (counted in the global file table)
** ufsd_nam_unlink     one name less for an inode whose entry is already gone
** ufsd_nam_close      release a file table entry; the last close of an inode
**                     without a name frees it
** ufsd_nam_disk_close free what is open without a name, then close the
**                     filesystem (UNMOUNT, stop)
** ufsd_nam_dir_nlink  a directory's link count, one subdirectory more or less
** ufsd_nam_dir_gone   a directory loses its inode: mark its handles, and take
**                     it from the sessions that stand in it
**
** Request/response data marshalling: see include/ufsd.h (RENAME and LINK
** carry two NUL-terminated paths, UTIME its times first, STATFS answers
** seven unsigned words).
**
** The order of the writes is the crash-safety of the requests: a link count is
** raised before the name that needs it is added, and lowered after the name
** it no longer needs is gone.  A server that stops half way leaves a count
** too high (a leak UFSFSCK finds but nothing can lose), never a name
** that points at a free inode or a count below the number of names.
** That is the order of the changes in memory.  The changed records of a
** format 2 disk stay in the block buffer and the group cache until the
** ufsd_fs_sync at the end of the request, and reach the disk in the order of
** the records, not of the changes: a stop inside that flush can leave a name
** without its inode or an inode without a name after a RENAME into another
** directory (TSTUFSNM counts the crash points).  UFSFSCK finds what is left.
** A directory whose short last block has to move to take a name writes the
** records earlier, all that has changed up to there (#480, ufsd#u1w.c).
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

/* ============================================================
** Small helpers
**
** The helpers of this file with one or two callers are static inline: cc370
** -O1 inlines only what says so, a function costs about 100 bytes (prologue,
** literal pool, call), and the length of UFSD is bounded
** (tools/mem-budget.py).  The same holds in ufsd#u1a.c.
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

static inline int
is_dir(const UFSD_DINODE *d)
{
    return (d->mode & UFSD_IFMT) == UFSD_IFDIR;
}

/* Same filesystem, same inode: is it the directory a filesystem is mounted
** on?  The mount table keys on that pair, and a relative path reaches the
** covered directory itself. */
static inline int
is_mount_point(const UFSD_STC *stc, int disk_idx, unsigned ino)
{
    return ufsd_mount_child(stc->mountpt, stc->ndisks, disk_idx, ino) >= 0;
}

/* A name the resolver gave without a directory is the root of a filesystem:
** the root of the tree has no name to move or replace (INVALID), the root of
** a mounted filesystem is a mount point that stays (BUSY). */
static inline int
root_rc(int disk_idx, unsigned ino)
{
    return disk_idx > 0 && ino == UFSD_ROOT_INO ? UFSD_RC_BUSY : UFSD_RC_INVALID;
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

    if (ufsd_fs_ino_read(disk, ino, &d) != UFSD_RC_OK) return UFSD_RC_IO;
    if (!is_dir(&d)) return UFSD_RC_OK;

    if (delta > 0) {
        if (d.nlink >= NAM_NLINK_MAX) return UFSD_RC_OK;
        d.nlink++;
    } else {
        if (d.nlink <= 2U) return UFSD_RC_OK;
        d.nlink--;
    }
    return ufsd_fs_ino_write(disk, ino, &d) == UFSD_RC_OK ? UFSD_RC_OK : UFSD_RC_IO;
}

/* ============================================================
** ufsd_nam_open_count
**
** The global file table is the one record of what is open: every FOPEN adds
** an entry, every close, session end and abend cleanup takes it out.  An
** entry of a directory handle does not keep an inode alive (see
** ufsd_nam_dir_gone).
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
** ufsd_nam_dir_gone
**
** Directory `ino` of disk `disk_idx` has lost its name.  Its inode is freed
** without waiting for anybody who still has its number, and can be anything
** next.  So every handle that is open on it is marked -- a marked handle
** reads nothing from the disk again (ufsd#fil.c) -- and every session that
** has it as its current directory loses it: inode 0 is never a directory,
** and ufsd_resolve() refuses a relative path from there.  Call it as soon as
** the name is gone and before anything is freed.
** ============================================================ */
void
ufsd_nam_dir_gone(const UFSD_ANCHOR *anchor, int disk_idx, unsigned ino)
{
    if (!anchor) return;

    for (unsigned i = 0; anchor->gfiles && i < anchor->max_gfiles; i++) {
        UFSD_GFILE *g = &anchor->gfiles[i];

        if (!(g->flags & UFSD_GF_USED) || !(g->flags & UFSD_GF_DIR)) continue;
        if (g->disk_idx == disk_idx && g->ino == ino) g->flags |= UFSD_GF_GONE;
    }

    for (unsigned i = 0; anchor->sessions && i < anchor->max_sessions; i++) {
        const UFSD_SESSION *s = &anchor->sessions[i];
        UFSD_UFS           *ufs;

        if (!(s->flags & UFSD_SESS_ACTIVE) || !s->ufs) continue;
        ufs = (UFSD_UFS *)s->ufs;
        if (ufs->disk_idx == disk_idx && ufs->cwd_ino == ino) ufs->cwd_ino = 0U;
    }
}

/* ============================================================
** ufsd_nam_unlink
**
** The directory entry of inode `ino` is gone; *dino is the inode as read
** before.  One link less.  At zero the inode and its blocks are freed -- but
** not while a file is open on it: the inode then stays, with no link, until
** the last close (ufsd_nam_close), the UNMOUNT or the stop of the server
** (ufsd_nam_disk_close).  After an abend or FORCE it stays in use, so nothing
** else is given its blocks, until UFSFSCK repairs the disk.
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
        return ufsd_fs_ino_write(disk, ino, dino) == UFSD_RC_OK
               ? UFSD_RC_OK : UFSD_RC_IO;

    /* The directory entry is already gone.  Report a failure rather than
    ** claiming a clean unlink: what could not be released stays attributed
    ** to the inode until UFSFSCK repairs the disk.  With a damaged pointer
    ** (#575) the inode goes all the same: UFSFSCK never repairs that pointer,
    ** and the blocks nothing names then are freed by its REPAIR. */
    rc = ufsd_fs_bmap_free_all(disk, dino);
    if (rc == UFSD_RC_CORRUPT) (void)ufsd_inode_release(disk, ino);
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

    if (ufsd_fs_ino_read(disk, g.ino, &dino) != UFSD_RC_OK) return UFSD_RC_IO;
    if (dino.mode == 0 || dino.nlink != 0) return UFSD_RC_OK;

    rc = ufsd_fs_bmap_free_all(disk, &dino);
    if (rc != UFSD_RC_OK) return rc;
    rc = ufsd_inode_release(disk, g.ino);
    if (rc != UFSD_RC_OK) return rc;
    return ufsd_fs_sync(disk);
}

/* ============================================================
** ufsd_nam_disk_close
**
** Close the filesystem in slot `disk_idx`, at UNMOUNT and at the stop of the
** server.  A file that is open and has no name gets no last close any more,
** so every handle of the disk goes through ufsd_nam_close() first: the last
** one of an inode frees it, once.  The entry is then put back, as a session
** still names its slot and a later FOPEN must not get it; it names no inode,
** which is all that changes (a free entry names none either).  A file that
** could not be freed leaves the disk not marked clean.
** ============================================================ */
int
ufsd_nam_disk_close(UFSD_ANCHOR *anchor, int disk_idx, UFSD_DISK *disk)
{
    for (unsigned i = 0; anchor && i < anchor->max_gfiles; i++) {
        UFSD_GFILE *g = &anchor->gfiles[i];

        if (g->disk_idx == disk_idx && g->ino != 0U) {
            UFSD_GFILE keep = *g;

            keep.ino = 0U;
            if (ufsd_nam_close(anchor, i) != UFSD_RC_OK)
                disk->no_clean_mark = 1U;
            *g = keep;
        }
    }
    return ufsd_fs_close(disk);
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
    rc = ufsd_resolve(stc, ufs, sess, path, 0U, &r);
    if (rc != UFSD_RC_OK) return rc;
    if (r.ino == 0) return UFSD_RC_NOFILE;
    disk = r.disk;
    ino  = r.ino;

    rc = ufsd_check_write(disk, sess);
    if (rc != UFSD_RC_OK) return rc;

    if (ufsd_fs_ino_read(disk, ino, &dino) != UFSD_RC_OK) return UFSD_RC_IO;

    /* Times that are given: the owner or uid 0.  The current time: also
    ** anyone who may write the file. */
    rc = ufsd_prm_owner(sess, &dino);
    if (rc != UFSD_RC_OK && (flags & (UFSD_UTIME_ATIME | UFSD_UTIME_MTIME)) == 0U)
        rc = ufsd_prm_check(sess, &dino, UFSD_PRM_W);
    if (rc != UFSD_RC_OK) return rc;

    mtime64(&now);
    if (flags & UFSD_UTIME_ATIME) memcpy(&dino.atime, req->data + 4, 8);
    else                          dino.atime.v2 = now;
    if (flags & UFSD_UTIME_MTIME) memcpy(&dino.mtime, req->data + 12, 8);
    else                          dino.mtime.v2 = now;

    return ufsd_fs_ino_write(disk, ino, &dino) == UFSD_RC_OK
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
    UFSD_RESOLVED r;
    const char  *path;
    unsigned     len;
    UFSD_FSSTAT  st;
    unsigned     v[7];
    int          rc;

    ufs = (UFSD_UFS *)sess->ufs;
    if (!ufs) return UFSD_RC_BADSESS;

    path = req_str(req, 0U, &len);
    if (path == NULL || len == 0) return UFSD_RC_INVALID;

    rc = ufsd_resolve(stc, ufs, sess, path, 0U, &r);
    if (rc != UFSD_RC_OK) return rc;
    if (r.ino == 0) return UFSD_RC_NOFILE;
    disk = r.disk;

    ufsd_fs_stat(disk, &st);
    v[0] = st.bsize;
    v[1] = st.blocks;
    v[2] = st.bfree;
    v[3] = st.inodes;
    v[4] = st.ifree;
    v[5] = ufsd_fs_name_max(disk);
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
    char       oname[UFSD_NAME_MAX_ANY + 1];
    char       nname[UFSD_NAME_MAX_ANY + 1];
};

/* Request [0..]: old path, NUL, new path, NUL, both ending inside the
** request. */
static inline int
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

/* Both names looked up.  A link in the last component is the name, not what
** it points at: LINK links a symbolic link itself, RENAME moves it, and a
** symbolic link under the new name is a name that exists.  The old name has
** to exist (NOFILE); the new one exists or has a directory to go into (the
** resolver gives NOFILE, NOTDIR, NAMETOOLONG for what cannot be made). */
static int
pair_resolve(UFSD_STC *stc, UFSD_SESSION *sess, const UFSREQ *req,
             NAM_PAIR *p)
{
    UFSD_UFS     *ufs;
    UFSD_RESOLVED r;
    const char   *opath;
    const char   *npath;
    int           rc;

    ufs = (UFSD_UFS *)sess->ufs;
    if (!ufs) return UFSD_RC_BADSESS;

    rc = req_two_paths(req, &opath, &npath);
    if (rc != UFSD_RC_OK) return rc;

    rc = ufsd_resolve(stc, ufs, sess, opath, UFSD_RES_NOFOLLOW, &r);
    if (rc != UFSD_RC_OK) return rc;
    if (r.ino == 0) return UFSD_RC_NOFILE;
    p->odisk = r.disk;
    p->odidx = r.didx;
    p->oino  = r.ino;
    p->opar  = r.parent_ino;
    memcpy(p->oname, r.name, sizeof p->oname);

    rc = ufsd_resolve(stc, ufs, sess, npath, UFSD_RES_NOFOLLOW, &r);
    if (rc != UFSD_RC_OK) return rc;
    p->ndisk = r.disk;
    p->ndidx = r.didx;
    p->nino  = r.ino;
    p->npar  = r.parent_ino;
    memcpy(p->nname, r.name, sizeof p->nname);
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
do_link(UFSD_STC *stc, UFSD_SESSION *sess, const UFSREQ *req)
{
    NAM_PAIR    p;
    UFSD_DINODE dino;
    UFSD_DINODE pdino;
    int         rc;

    rc = pair_resolve(stc, sess, req, &p);
    if (rc != UFSD_RC_OK) return rc;
    if (p.nino != 0) return UFSD_RC_EXIST;
    if (p.odidx != p.ndidx) return UFSD_RC_XDEV;

    rc = ufsd_check_write(p.odisk, sess);
    if (rc != UFSD_RC_OK) return rc;

    if (ufsd_fs_ino_read(p.odisk, p.oino, &dino) != UFSD_RC_OK) return UFSD_RC_IO;
    if (is_dir(&dino)) return UFSD_RC_PERM;

    /* The new name goes into a directory the session may change; the file
    ** itself keeps its owner and mode and needs nothing of the session. */
    rc = ufsd_parent_check(p.odisk, sess, p.npar, NULL, &pdino);
    if (rc != UFSD_RC_OK) return rc;
    if (dino.nlink >= NAM_NLINK_MAX) return UFSD_RC_MLINK;

    dino.nlink++;
    if (ufsd_fs_ino_write(p.odisk, p.oino, &dino) != UFSD_RC_OK)
        return UFSD_RC_IO;

    rc = ufsd_fs_dir_add(p.odisk, p.npar, p.nname, p.oino);
    if (rc != UFSD_RC_OK) {
        dino.nlink--;
        (void)ufsd_fs_ino_write(p.odisk, p.oino, &dino);   /* already failing */
        return rc;
    }

    return ufsd_fs_sync(p.odisk);
}

/* ============================================================
** dotdot_set
**
** Point the ".." entry of directory `dir_ino` at `parent_ino`.  The "." and
** ".." entries are the first two of a directory's first block and nothing
** ever removes them.
** ============================================================ */
static inline int
dotdot_set(UFSD_DISK *disk, unsigned dir_ino, unsigned parent_ino)
{
    return ufsd_fs_dir_reparent(disk, dir_ino, parent_ino);
}

/* Is directory `dir` the directory `top`, or somewhere below it?  Walks up
** through the ".." entries; the root is its own parent.  1 yes, 0 no, -1 when
** the walk cannot be finished (damaged directory, or no end in sight). */
static inline int
dir_is_within(UFSD_DISK *disk, unsigned top, unsigned dir)
{
    unsigned cur = dir;
    unsigned up;
    unsigned i;

    for (i = 0; i < NAM_WALK_MAX; i++) {
        if (cur == top) return 1;
        if (cur == UFSD_ROOT_INO) return 0;
        if (ufsd_fs_dir_lookup(disk, cur, "..", &up) != UFSD_RC_OK || up == 0)
            return -1;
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
static inline int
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
static inline int
rename_check_target(const UFSD_STC *stc, NAM_REN *r)
{
    if (r->p.nino == 0) return UFSD_RC_OK;
    if (r->p.nino == r->p.oino) return NAM_SAME;

    if (ufsd_fs_ino_read(r->p.odisk, r->p.nino, &r->ndino) != UFSD_RC_OK)
        return UFSD_RC_IO;
    if (!is_dir(&r->ndino)) return r->odir ? UFSD_RC_NOTDIR : UFSD_RC_OK;

    if (is_mount_point(stc, r->p.ndidx, r->p.nino)) return UFSD_RC_BUSY;
    if (!r->odir) return UFSD_RC_ISDIR;
    return ufsd_fs_dir_isempty(r->p.odisk, r->p.nino)
           ? UFSD_RC_OK : UFSD_RC_NOTEMPTY;
}

/* The name leaves its directory and enters the other: write and search on
** both, the sticky rule of each for the inode that goes (the moving name out
** of the old one, a name that is replaced out of the new one); a directory
** that changes its parent is written too (its "..").  Last, so that the
** answers about names (NOTDIR, NOTEMPTY, ...) stay what they were. */
static inline int
rename_check_perm(const UFSD_SESSION *sess, const NAM_REN *r)
{
    UFSD_DINODE pdino;
    int         rc;

    rc = ufsd_parent_check(r->p.odisk, sess, r->p.opar, &r->odino, &pdino);
    if (rc != UFSD_RC_OK) return rc;
    rc = ufsd_parent_check(r->p.odisk, sess, r->p.npar,
                           r->p.nino != 0 ? &r->ndino : NULL, &pdino);
    if (rc != UFSD_RC_OK) return rc;
    if (r->odir && r->p.opar != r->p.npar)
        return ufsd_prm_check(sess, &r->odino, UFSD_PRM_W);
    return UFSD_RC_OK;
}

static inline int
rename_check(const UFSD_STC *stc, UFSD_SESSION *sess, NAM_REN *r)
{
    int rc;

    if (r->p.opar == 0) return root_rc(r->p.odidx, r->p.oino);
    if (ufsd_is_dot(r->p.oname)) return UFSD_RC_INVALID;
    if (r->p.nino != 0 && r->p.npar == 0)
        return root_rc(r->p.ndidx, r->p.nino);
    if (r->p.nino != 0 && ufsd_is_dot(r->p.nname)) return UFSD_RC_INVALID;
    if (r->p.odidx != r->p.ndidx) return UFSD_RC_XDEV;

    rc = ufsd_check_write(r->p.odisk, sess);
    if (rc != UFSD_RC_OK) return rc;

    if (ufsd_fs_ino_read(r->p.odisk, r->p.oino, &r->odino) != UFSD_RC_OK)
        return UFSD_RC_IO;
    r->odir = is_dir(&r->odino);

    rc = rename_check_source(stc, r);
    if (rc != UFSD_RC_OK) return rc;
    rc = rename_check_target(stc, r);
    if (rc != UFSD_RC_OK) return rc;
    return rename_check_perm(sess, r);
}

/* Step 1: a count never lower than the number of names. */
static inline int
rename_raise(NAM_REN *r)
{
    if (r->odir) {
        return r->moved ? ufsd_nam_dir_nlink(r->p.odisk, r->p.npar, 1)
                        : UFSD_RC_OK;
    }
    if (r->odino.nlink >= NAM_NLINK_MAX) return UFSD_RC_OK;

    r->odino.nlink++;
    if (ufsd_fs_ino_write(r->p.odisk, r->p.oino, &r->odino) != UFSD_RC_OK)
        return UFSD_RC_IO;
    r->bumped = 1;
    return UFSD_RC_OK;
}

/* Nothing is named differently yet: take the raised count back. */
static inline void
rename_undo(NAM_REN *r)
{
    if (r->bumped) {
        r->odino.nlink--;
        (void)ufsd_fs_ino_write(r->p.odisk, r->p.oino, &r->odino);
        r->bumped = 0;
    } else if (r->moved) {
        (void)ufsd_nam_dir_nlink(r->p.odisk, r->p.npar, -1);
    }
}

/* Steps 2 to 4: the new name goes in (the replaced one out first), and a
** moved directory's ".." follows.  A failure puts back what it took. */
static inline int
rename_swap(NAM_REN *r)
{
    const NAM_PAIR *p = &r->p;
    int             rc;

    if (p->nino != 0) {
        rc = ufsd_fs_dir_remove(p->odisk, p->npar, p->nname);
        if (rc != UFSD_RC_OK) return rc;
    }

    rc = ufsd_fs_dir_add(p->odisk, p->npar, p->nname, p->oino);
    if (rc == UFSD_RC_OK && r->moved)
        rc = dotdot_set(p->odisk, p->oino, p->npar);
    if (rc == UFSD_RC_OK) return UFSD_RC_OK;

    /* the new name is not there, or not complete: back to what was */
    if (p->nino != 0 || r->moved)
        (void)ufsd_fs_dir_remove(p->odisk, p->npar, p->nname);
    if (p->nino != 0)
        (void)ufsd_fs_dir_add(p->odisk, p->npar, p->nname, p->nino);
    return rc;
}

/* Step 7: what the new name used to be. */
static inline int
rename_release_target(UFSD_ANCHOR *anchor, NAM_REN *r)
{
    const NAM_PAIR *p = &r->p;
    int             rc;

    if (!is_dir(&r->ndino))
        return ufsd_nam_unlink(anchor, p->ndidx, p->odisk, p->nino, &r->ndino);

    rc = ufsd_nam_dir_nlink(p->odisk, p->npar, -1);   /* its ".." */
    if (rc != UFSD_RC_OK) return rc;
    r->ndino.nlink = 0;
    rc = ufsd_fs_bmap_free_all(p->odisk, &r->ndino);
    if (rc == UFSD_RC_CORRUPT)          /* as in ufsd_nam_unlink */
        (void)ufsd_inode_release(p->odisk, p->nino);
    if (rc != UFSD_RC_OK) return rc;
    return ufsd_inode_release(p->odisk, p->nino);
}

/* Steps 5 to 7: from the removal of the old name the request is done,
** whatever fails. */
static inline int
rename_settle(UFSD_ANCHOR *anchor, NAM_REN *r)
{
    const NAM_PAIR *p = &r->p;
    int             rc;

    /* A directory that was under the new name has lost it. */
    if (p->nino != 0 && is_dir(&r->ndino))
        ufsd_nam_dir_gone(anchor, p->ndidx, p->nino);

    rc = ufsd_fs_dir_remove(p->odisk, p->opar, p->oname);
    if (rc != UFSD_RC_OK) return rc;

    if (r->bumped) {
        r->odino.nlink--;
        if (ufsd_fs_ino_write(p->odisk, p->oino, &r->odino) != UFSD_RC_OK)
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
    return ufsd_fs_sync(p->odisk);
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
** do_chmod, do_chown
**
** Request:  CHMOD [0..3] permission bits, [4..] path
**           CHOWN [0..3] uid, [4..7] gid (UFSD_PRM_NOID leaves one alone),
**                 [8..] path
** A link in the last component is followed.  The mount's write rules first
** (ROFS, EACCES of OWNER()), then the rules of ufsd#prm.c: CHMOD is for the
** owner and uid 0, CHOWN for uid 0, and for the owner who gives the file to
** a group it is in (EPERM otherwise).  The change time of the inode is set.
** ============================================================ */
static int
do_chmod(UFSD_STC *stc, UFSD_SESSION *sess, const UFSREQ *req)
{
    UFSD_UFS     *ufs;
    UFSD_RESOLVED r;
    UFSD_DINODE   dino;
    const char   *path;
    unsigned      len;
    unsigned      perm;
    int           rc;

    ufs = (UFSD_UFS *)sess->ufs;
    if (!ufs) return UFSD_RC_BADSESS;

    path = req_str(req, 4U, &len);
    if (path == NULL || len == 0) return UFSD_RC_INVALID;
    memcpy(&perm, req->data, sizeof perm);
    if (perm > UFSD_PRM_BITS) return UFSD_RC_INVALID;

    rc = ufsd_resolve(stc, ufs, sess, path, 0U, &r);
    if (rc != UFSD_RC_OK) return rc;
    if (r.ino == 0) return UFSD_RC_NOFILE;

    rc = ufsd_check_write(r.disk, sess);
    if (rc != UFSD_RC_OK) return rc;

    if (ufsd_fs_ino_read(r.disk, r.ino, &dino) != UFSD_RC_OK) return UFSD_RC_IO;
    rc = ufsd_prm_chmod(sess, &dino, perm);
    if (rc != UFSD_RC_OK) return rc;

    mtime64(&dino.ctime.v2);
    if (ufsd_fs_ino_write(r.disk, r.ino, &dino) != UFSD_RC_OK) return UFSD_RC_IO;
    return ufsd_fs_sync(r.disk);
}

static int
do_chown(UFSD_STC *stc, UFSD_SESSION *sess, const UFSREQ *req)
{
    UFSD_UFS     *ufs;
    UFSD_RESOLVED r;
    UFSD_DINODE   dino;
    const char   *path;
    unsigned      len;
    unsigned      uid;
    unsigned      gid;
    int           rc;

    ufs = (UFSD_UFS *)sess->ufs;
    if (!ufs) return UFSD_RC_BADSESS;

    path = req_str(req, 8U, &len);
    if (path == NULL || len == 0) return UFSD_RC_INVALID;
    memcpy(&uid, req->data, sizeof uid);
    memcpy(&gid, req->data + 4, sizeof gid);

    rc = ufsd_resolve(stc, ufs, sess, path, 0U, &r);
    if (rc != UFSD_RC_OK) return rc;
    if (r.ino == 0) return UFSD_RC_NOFILE;

    rc = ufsd_check_write(r.disk, sess);
    if (rc != UFSD_RC_OK) return rc;

    if (ufsd_fs_ino_read(r.disk, r.ino, &dino) != UFSD_RC_OK) return UFSD_RC_IO;
    rc = ufsd_prm_chown(sess, &dino, uid, gid);
    if (rc != UFSD_RC_OK) return rc;

    mtime64(&dino.ctime.v2);
    if (ufsd_fs_ino_write(r.disk, r.ino, &dino) != UFSD_RC_OK) return UFSD_RC_IO;
    return ufsd_fs_sync(r.disk);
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

    case UFSREQ_CHMOD:
        return do_chmod(stc, sess, req);

    case UFSREQ_CHOWN:
        return do_chown(stc, sess, req);

    default:
        return UFSD_RC_NOTIMPL;
    }
}
