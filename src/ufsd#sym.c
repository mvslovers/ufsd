/* UFSD#SYM.C - Path resolution and symbolic links
**
** ufsd_resolve (UFSD@RSV)       resolve a path, following symbolic links
** ufsd_sym_symlink (UFSD@SYL)   SYMLINK: create a symbolic link
** ufsd_sym_readlink (UFSD@RDL)  READLINK: the target of a symbolic link
** ufsd_parent_check (UFSD@CKP)  may the session change a directory (create, remove)
**
** A symbolic link is an inode of type UFSD_IFLNK whose data -- the first
** block, addr[0] -- is the target string, filesize bytes without a NUL.
** The target is never checked when the link is made.  The disk format does
** not change: a 1.5 UFSD reads such an inode as a file of that size.
**
** Wire formats (req->data[] / resp_data[]):
**   SYMLINK   req: [0..]=target(NUL-term), then path(NUL-term)
**             rsp: (none; rc in UFSCALL.rc)
**   READLINK  req: [0..]=path(NUL-term)
**             rsp: [0..]=target(NUL-term)
**   LSTAT is STAT's wire format; do_stat in ufsd#fil.c serves both.
**
** No writable static: UFSD is link-edited AC(1) (CLAUDE.md, constraint 7).
** The resolver keeps all its state on the stack (about 1 KB) and does
** not recurse: a link restarts the same loop.
*/

#include "ufsd.h"
#include <string.h>
#include <stdlib.h>

/* The longest target.  A target and a path travel in one 256-byte request,
** so none can be longer; READLINK answers with the target and its NUL. */
#define SYM_TARGET_MAX  UFSREQ_MAX_INLINE

/* ============================================================
** resolve_mount
**
** AP-3a: Find which mounted disk an absolute path belongs to.
** Returns the disk index with the longest matching mountpath.
** *out_path is set to the remainder of the path after the
** mount prefix (e.g. "/WWW/index.html" with mount "/WWW"
** yields out_path="index.html").
** For root mount "/" or no match, returns disk 0 and the
** original path.
** ============================================================ */
static int
resolve_mount(UFSD_STC *stc, const char *path, const char **out_path)
{
    unsigned i;
    int      best_idx;
    unsigned best_len;
    unsigned mlen;

    best_idx = 0;
    best_len = 1;  /* "/" always matches */

    for (i = 1; i < stc->ndisks; i++) {
        UFSD_DISK *d = stc->disks[i];
        if (!d || d->mountpath[0] == '\0') continue;
        mlen = strlen(d->mountpath);
        if (mlen <= best_len) continue;
        if (strncmp(path, d->mountpath, mlen) == 0
            && (path[mlen] == '/' || path[mlen] == '\0')) {
            best_idx = (int)i;
            best_len = mlen;
        }
    }

    if (best_len > 1) {
        /* Strip the mount prefix */
        *out_path = path + best_len;
        if (**out_path == '/') (*out_path)++;
    } else {
        *out_path = path;
    }
    return best_idx;
}

/* The state of one walk: `work` holds the path still to be walked, `p`
** points at its next component, `cur` is the directory that component is
** looked up in, on disk `didx`. */
typedef struct walk WALK;
struct walk {
    char        work[UFSD_RESOLVE_MAX];
    const char *p;
    UFSD_DISK  *disk;
    int         didx;
    unsigned    cur;
    int         needx;      /* cur has not been checked for search yet (#289) */
};

/* walk_lookup is defined below; walk_mountpath uses it. */
static int walk_lookup(UFSD_STC *stc, WALK *w, const char *comp,
                       unsigned *ino, int *crossed);

/* ============================================================
** walk_mountpath
**
** A path that starts with a mount path is walked from the root of what is
** mounted there; the directories of the mount path itself are skipped.  They
** still guard it: the session needs search on "/" and on each directory of
** the mount path that exists on the filesystem holding it (#289).  The mount
** point need not exist (UFSD126W), so the walk ends quietly at the first
** name that is missing or not a directory.  The mount point itself is the
** root that is mounted on it and is checked as such.
**
** w->work is cut at each name for the lookup and put back; w->p, w->disk,
** w->didx and w->cur are restored.
** ============================================================ */
static int
walk_mountpath(UFSD_STC *stc, const UFSD_SESSION *who, WALK *w)
{
    const char  *keep_p    = w->p;
    UFSD_DISK   *keep_disk = w->disk;
    int          keep_didx = w->didx;
    char        *end_all   = w->work + strlen(stc->disks[w->didx]->mountpath);
    char        *s         = w->work;
    char        *e;
    char         save;
    UFSD_DINODE  dino;
    unsigned     found;
    int          crossed;
    int          rc = UFSD_RC_OK;

    w->didx = 0;
    w->disk = stc->disks[0];
    w->cur  = UFSD_ROOT_INO;
    if (!w->disk) rc = UFSD_RC_IO;

    while (rc == UFSD_RC_OK) {
        if (ufsd_fs_ino_read(w->disk, w->cur, &dino) != UFSD_RC_OK) {
            rc = UFSD_RC_IO;
            break;
        }
        rc = ufsd_prm_check(who, &dino, UFSD_PRM_X);
        if (rc != UFSD_RC_OK) break;

        while (s < end_all && *s == '/') s++;
        e = s;
        while (e < end_all && *e != '/') e++;
        if (s >= end_all || e >= end_all) break;    /* the mount point */

        save = *e;
        *e   = '\0';
        rc = walk_lookup(stc, w, s, &found, &crossed);
        *e = save;
        if (rc != UFSD_RC_OK || found == 0U) break;
        if (ufsd_fs_ino_read(w->disk, found, &dino) != UFSD_RC_OK) {
            rc = UFSD_RC_IO;
            break;
        }
        if ((dino.mode & UFSD_IFMT) != UFSD_IFDIR) break;
        w->cur = found;
        s      = e;
    }

    w->p    = keep_p;
    w->disk = keep_disk;
    w->didx = keep_didx;
    return rc;
}

/* ============================================================
** walk_root
**
** Start the walk at the root of the tree: `work` is an absolute path, and
** the mount table says which filesystem its first part is on.  For a session
** (`who`) the directories above a mount point are checked for search.
** ============================================================ */
static int
walk_root(UFSD_STC *stc, const UFSD_SESSION *who, WALK *w)
{
    w->didx  = resolve_mount(stc, w->work, &w->p);
    w->cur   = UFSD_ROOT_INO;
    w->needx = 1;
    if (w->didx < 0 || w->didx >= (int)stc->ndisks || !stc->disks[w->didx])
        return UFSD_RC_IO;
    w->disk = stc->disks[w->didx];
    if (who != NULL && w->didx > 0) {
        int rc = walk_mountpath(stc, who, w);
        w->cur = UFSD_ROOT_INO;
        return rc;
    }
    return UFSD_RC_OK;
}

/* ============================================================
** walk_lookup
**
** Look `comp` up in the directory w->cur.  *ino is its inode, 0 when it is
** not there.  A mount point is the root of what is mounted on it, and ".."
** in the root of a mounted filesystem is the directory that holds the mount
** point; both move w->didx / w->disk to the other filesystem and set
** *crossed.  UFSD_RC_OK, or UFSD_RC_IO when the directory cannot be read.
** ============================================================ */
static int
walk_lookup(UFSD_STC *stc, WALK *w, const char *comp, unsigned *ino,
            int *crossed)
{
    const UFSD_MOUNTPT *mp = &stc->mountpt[w->didx];
    unsigned            found;
    int                 child;
    int                 rc;

    *crossed = 0;
    if (w->cur == UFSD_ROOT_INO && w->didx > 0 && strcmp(comp, "..") == 0
        && mp->pdisk >= 0 && mp->pdisk < (int)stc->ndisks
        && mp->pino != 0U && stc->disks[mp->pdisk]) {
        w->didx  = mp->pdisk;
        w->disk  = stc->disks[w->didx];
        *crossed = 1;
        *ino     = mp->pino;
        return UFSD_RC_OK;
    }

    rc = ufsd_fs_dir_lookup(w->disk, w->cur, comp, &found);
    *ino = found;
    if (rc != UFSD_RC_OK) return rc;
    if (found == 0U || strcmp(comp, ".") == 0 || strcmp(comp, "..") == 0)
        return UFSD_RC_OK;

    child = ufsd_mount_child(stc->mountpt, stc->ndisks, w->didx, found);
    if (child < 0 || !stc->disks[child]) return UFSD_RC_OK;

    w->didx  = child;
    w->disk  = stc->disks[child];
    *crossed = 1;
    *ino     = UFSD_ROOT_INO;
    return UFSD_RC_OK;
}

/* ============================================================
** walk_link
**
** The component just looked up is the symbolic link `dino`; `rest` is what
** follows it in `work`.  The target replaces the component (target + "/" +
** the rest) and the walk restarts: in the link's own directory for a
** relative target, at the root of the tree for an absolute one, which may
** leave this filesystem.  *nlinks counts the links of the whole resolution.
** ============================================================ */
static int
walk_link(UFSD_STC *stc, const UFSD_SESSION *who, WALK *w,
          const UFSD_DINODE *dino,
          const char *rest, unsigned *nlinks)
{
    char     tbuf[SYM_TARGET_MAX];
    unsigned tlen;
    unsigned rlen;
    int      rc;

    if (++*nlinks > UFSD_MAX_LINKS) return UFSD_RC_LOOP;

    rc = ufsd_fs_link_read(w->disk, dino, tbuf, sizeof tbuf, &tlen);
    if (rc != UFSD_RC_OK) return rc;

    rlen = strlen(rest);
    if (rlen != 0U) {
        if (tlen + 1U + rlen >= sizeof w->work) return UFSD_RC_NAMETOOLONG;
        memmove(w->work + tlen + 1U, rest, rlen + 1U);
        w->work[tlen] = '/';
    } else {
        w->work[tlen] = '\0';
    }
    memcpy(w->work, tbuf, tlen);

    w->p = w->work;
    if (w->work[0] == '/') return walk_root(stc, who, w);
    return UFSD_RC_OK;
}

/* ============================================================
** ufsd_resolve
**
** See include/ufsd.h for what it returns.  How it works: each pass takes
** the next component of the walk (WALK above):
**
**   - not there: the last component is reported absent (parent set); a
**     directory component is NOFILE
**   - a mount point, or ".." out of a mounted root: walk_lookup crosses to
**     the other filesystem, as ufsd_dirread already lists it
**   - a symbolic link that is to be followed: walk_link splices its target
**     into the path and the walk restarts
**   - a directory component must be a directory (NOTDIR), and becomes the
**     directory of the next pass
**   - the last component is the answer
**
** The links followed are counted over the whole resolution.
**
** `who` is the session the path is resolved for: every directory a name is
** looked up in needs search (x) for it (UFSD_RC_EACCES), the start of the
** walk, a root or the directory of a relative path, and each one entered
** after.  A directory the answer names itself is not searched.  NULL is the
** server resolving for itself (UFSD#IDR reads /etc/passwd this way) and
** checks nothing.  A path that starts with a mount path is walked from the
** root of what is mounted there; the directories of the mount path are
** checked for search first (walk_mountpath).
** ============================================================ */
int
ufsd_resolve(UFSD_STC *stc, UFSD_UFS *ufs, const UFSD_SESSION *who,
             const char *path, unsigned flags, UFSD_RESOLVED *out)
{
    WALK         w;
    char         comp[UFSD_NAME_MAX_ANY + 1];
    UFSD_DINODE  dino;
    const char  *end;
    const char  *rest;
    unsigned     found;
    unsigned     nlinks;
    unsigned     n;
    int          crossed;
    int          last;
    int          rc;

    memset(out, 0, sizeof *out);
    if (!stc || !ufs || !path) return UFSD_RC_INVALID;

    n = strlen(path);
    if (n >= sizeof w.work) return UFSD_RC_NAMETOOLONG;
    memcpy(w.work, path, n + 1U);

    nlinks = 0;
    w.p    = w.work;

    if (w.work[0] == '/') {
        rc = walk_root(stc, who, &w);
        if (rc != UFSD_RC_OK) return rc;
    } else {
        /* The current directory was removed (ufsd_nam_dir_gone): its inode
        ** may be another directory by now. */
        if (ufs->cwd_ino == 0U) return UFSD_RC_NOFILE;
        w.didx  = ufs->disk_idx;
        w.cur   = ufs->cwd_ino;
        w.needx = 1;
        if (w.didx < 0 || w.didx >= (int)stc->ndisks || !stc->disks[w.didx])
            return UFSD_RC_IO;
        w.disk = stc->disks[w.didx];
    }

    for (;;) {
        while (*w.p == '/') w.p++;

        if (*w.p == '\0') {
            /* Nothing left to walk: the path names `cur` itself -- a root,
            ** or a directory a trailing slash or a link target ended on. */
            out->disk       = w.disk;
            out->didx       = w.didx;
            out->ino        = w.cur;
            out->parent_ino = 0;
            return UFSD_RC_OK;
        }

        end = w.p;
        while (*end != '\0' && *end != '/') end++;
        n = (unsigned)(end - w.p);
        if (n > ufsd_fs_name_max(w.disk)) return UFSD_RC_NAMETOOLONG;
        memcpy(comp, w.p, n);
        comp[n] = '\0';

        rest = end;
        while (*rest == '/') rest++;
        last = (*rest == '\0');

        if (w.needx && who != NULL) {
            if (ufsd_fs_ino_read(w.disk, w.cur, &dino) != UFSD_RC_OK)
                return UFSD_RC_IO;
            rc = ufsd_prm_check(who, &dino, UFSD_PRM_X);
            if (rc != UFSD_RC_OK) return rc;
        }
        w.needx = 0;

        rc = walk_lookup(stc, &w, comp, &found, &crossed);
        if (rc != UFSD_RC_OK) return rc;

        if (found == 0U) {
            if (!last) return UFSD_RC_NOFILE;
            out->disk       = w.disk;
            out->didx       = w.didx;
            out->ino        = 0;
            out->parent_ino = w.cur;
            memcpy(out->name, comp, n + 1U);
            return UFSD_RC_OK;
        }

        /* The inode is read unless the answer is the last component and
        ** it is to be left as it is. */
        if (!last || !(flags & UFSD_RES_NOFOLLOW)) {
            if (ufsd_fs_ino_read(w.disk, found, &dino) != UFSD_RC_OK)
                return UFSD_RC_IO;

            if ((dino.mode & UFSD_IFMT) == UFSD_IFLNK) {
                /* An absolute target starts at a root nobody has checked
                ** (walk_root sets needx). */
                rc = walk_link(stc, who, &w, &dino, rest, &nlinks);
                if (rc != UFSD_RC_OK) return rc;
                continue;
            }

            if (!last && (dino.mode & UFSD_IFMT) != UFSD_IFDIR)
                return UFSD_RC_NOTDIR;
        }

        if (!last) {
            /* The directory about to be searched: its search bit is that of
            ** the inode just read. */
            if (who != NULL) {
                rc = ufsd_prm_check(who, &dino, UFSD_PRM_X);
                if (rc != UFSD_RC_OK) return rc;
            }
            w.cur = found;
            w.p   = rest;
            continue;
        }

        out->disk = w.disk;
        out->didx = w.didx;
        out->ino  = found;
        if (crossed) {
            /* A root, or ".." out of one: nothing to create or remove. */
            out->parent_ino = 0;
        } else {
            out->parent_ino = w.cur;
            memcpy(out->name, comp, n + 1U);
        }
        return UFSD_RC_OK;
    }
}

/* ============================================================
** ufsd_parent_check
**
** A name is created in, removed from or replaced in the directory parent_ino:
** the session needs write and search on it, and with the sticky bit set also
** the ownership of `entry` (the inode that goes, NULL when none does).  *pdino
** is the inode of the directory, for the group a new object inherits.
** UFSD_RC_OK, UFSD_RC_EACCES, UFSD_RC_PERM or UFSD_RC_IO.
** ============================================================ */
int
ufsd_parent_check(UFSD_DISK *disk, const UFSD_SESSION *sess,
                  unsigned parent_ino, const UFSD_DINODE *entry,
                  UFSD_DINODE *pdino)
{
    if (ufsd_fs_ino_read(disk, parent_ino, pdino) != UFSD_RC_OK)
        return UFSD_RC_IO;
    return ufsd_prm_dirmod(sess, pdino, entry);
}

/* ============================================================
** ufsd_sym_symlink
**
** SYMLINK: create the symbolic link `path` whose data is `target`.
**
** The last component of `path` is not followed: a link that is already
** there is a name that exists (EEXIST), whatever it leads to.  The target
** is stored as given.  Allocation and roll-back follow do_mkdir.
** ============================================================ */
int
ufsd_sym_symlink(UFSD_STC *stc, UFSD_SESSION *sess,
                 UFSREQ *req, char *resp_data, unsigned *resp_data_len)
{
    UFSD_UFS     *ufs;
    UFSD_DISK    *disk;
    UFSD_DINODE   dino;
    UFSD_DINODE   pdino;
    UFSD_RESOLVED r;
    const char   *target;
    const char   *path;
    unsigned      tlen;
    unsigned      new_ino;
    int           rc;

    (void)resp_data;
    (void)resp_data_len;

    ufs = (UFSD_UFS *)sess->ufs;
    if (!ufs) return UFSD_RC_BADSESS;

    /* Both strings, each with its NUL, inside the bytes the request carries */
    if (!ufsd_req_string_ok(req, 0U)) return UFSD_RC_INVALID;
    target = req->data;
    tlen   = strlen(target);
    if (tlen == 0U) return UFSD_RC_INVALID;
    if (!ufsd_req_string_ok(req, tlen + 1U)) return UFSD_RC_INVALID;
    path = req->data + tlen + 1U;
    if (path[0] == '\0') return UFSD_RC_INVALID;

    rc = ufsd_resolve(stc, ufs, sess, path, UFSD_RES_NOFOLLOW, &r);
    if (rc != UFSD_RC_OK) return rc;
    disk = r.disk;

    if (r.ino != 0U) return UFSD_RC_EXIST;
    if (r.parent_ino == 0U || r.name[0] == '\0') return UFSD_RC_NOFILE;

    /* Write check after path validation: NOFILE takes priority over ROFS */
    rc = ufsd_check_write(disk, sess);
    if (rc != UFSD_RC_OK) return rc;
    rc = ufsd_parent_check(disk, sess, r.parent_ino, NULL, &pdino);
    if (rc != UFSD_RC_OK) return rc;

    /* ufsd_resolve reads the target back in one piece. */
    if (tlen > ufsd_fs_link_max(disk) || tlen >= (unsigned)SYM_TARGET_MAX)
        return UFSD_RC_NAMETOOLONG;

    memset(&dino, 0, sizeof(dino));
    rc = ufsd_prm_new(sess, &pdino, &dino, UFSD_IFLNK, 0777U);
    if (rc != UFSD_RC_OK) return rc;

    if (ufsd_fs_ino_alloc(disk, r.parent_ino, 0, &new_ino) != UFSD_RC_OK)
        return UFSD_RC_NOINODES;

    rc = ufsd_fs_link_make(disk, target, tlen, &dino);
    if (rc != UFSD_RC_OK) {
        ufsd_fs_ino_free(disk, new_ino, 0);
        return rc;
    }

    dino.nlink    = 1;
    ufsd_stamp(&dino);

    if (ufsd_fs_ino_write(disk, new_ino, &dino) != UFSD_RC_OK) {
        (void)ufsd_fs_bmap_free_all(disk, &dino);
        ufsd_fs_ino_free(disk, new_ino, 0);
        return UFSD_RC_IO;
    }

    rc = ufsd_fs_dir_add(disk, r.parent_ino, r.name, new_ino);
    if (rc != UFSD_RC_OK) {
        (void)ufsd_fs_bmap_free_all(disk, &dino);
        (void)ufsd_inode_release(disk, new_ino);  /* already failing: keep rc */
        return rc;
    }

    return ufsd_fs_sync(disk);
}

/* ============================================================
** ufsd_sym_readlink
**
** READLINK: the target of the symbolic link `path`, NUL-terminated, in
** resp_data.  The last component is not followed.  Anything that is not a
** symbolic link -- a file, a directory, a root -- is UFSD_RC_INVALID.
** ============================================================ */
int
ufsd_sym_readlink(UFSD_STC *stc, UFSD_SESSION *sess,
                  UFSREQ *req, char *resp_data, unsigned *resp_data_len)
{
    UFSD_UFS     *ufs;
    UFSD_DINODE   dino;
    UFSD_RESOLVED r;
    char          tbuf[SYM_TARGET_MAX];
    const char   *path;
    unsigned      tlen;
    int           rc;

    ufs = (UFSD_UFS *)sess->ufs;
    if (!ufs) return UFSD_RC_BADSESS;

    if (!ufsd_req_string_ok(req, 0U)) return UFSD_RC_INVALID;
    path = req->data;
    if (path[0] == '\0') return UFSD_RC_INVALID;

    rc = ufsd_resolve(stc, ufs, sess, path, UFSD_RES_NOFOLLOW, &r);
    if (rc != UFSD_RC_OK) return rc;
    if (r.ino == 0U) return UFSD_RC_NOFILE;

    if (ufsd_fs_ino_read(r.disk, r.ino, &dino) != UFSD_RC_OK) return UFSD_RC_IO;
    if ((dino.mode & UFSD_IFMT) != UFSD_IFLNK) return UFSD_RC_INVALID;

    rc = ufsd_fs_link_read(r.disk, &dino, tbuf, sizeof tbuf, &tlen);
    if (rc != UFSD_RC_OK) return rc;

    memcpy(resp_data, tbuf, tlen + 1U);
    *resp_data_len = tlen + 1U;
    return UFSD_RC_OK;
}
