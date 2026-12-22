/* UFSD#SYM.C - Path resolution and symbolic links
**
** ufsd_resolve (UFSD@RSV)       resolve a path, following symbolic links
** ufsd_sym_symlink (UFSD@SYL)   SYMLINK: create a symbolic link
** ufsd_sym_readlink (UFSD@RDL)  READLINK: the target of a symbolic link
**
** A symbolic link is an inode of type UFSD_IFLNK whose data -- the first
** block, addr[0] -- is the target string, filesize bytes without a NUL.
** The target is never checked when the link is made.  The disk format does
** not change: a 1.6 UFSD reads such an inode as a file of that size.
**
** Wire formats (req->data[] / resp_data[]):
**   SYMLINK   req: [0..]=target(NUL-term), then path(NUL-term)
**             rsp: (none; rc in UFSSSOB.rc)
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

/* ============================================================
** link_target
**
** Copy the target of the symbolic link `dino` into buf, NUL-terminated,
** and return its length in *out_len.  One block read.
**
** An empty target is UFSD_RC_NOFILE, as in Unix.  A size no UFSD wrote
** (over bufsz-1 or over a block), a missing block or an embedded NUL is
** UFSD_RC_IO: the inode is damaged, and a guess would act on another path.
** ============================================================ */
static int
link_target(UFSD_DISK *disk, const UFSD_DINODE *dino,
            char *buf, unsigned bufsz, unsigned *out_len)
{
    char     *blk;
    unsigned  size;
    int       rc;

    size = dino->filesize;
    if (size == 0U) return UFSD_RC_NOFILE;
    if (size >= bufsz || size > (unsigned)disk->blksize
        || dino->addr[0] == 0U)
        return UFSD_RC_IO;

    blk = (char *)malloc(disk->blksize);
    if (!blk) return UFSD_RC_IO;

    rc = ufsd_blk_read(disk, dino->addr[0], blk);
    if (rc == UFSD_RC_OK) {
        if (memchr(blk, '\0', size) != NULL) {
            rc = UFSD_RC_IO;
        } else {
            memcpy(buf, blk, size);
            buf[size] = '\0';
            *out_len  = size;
        }
    } else {
        rc = UFSD_RC_IO;
    }

    free(blk);
    return rc;
}

/* ============================================================
** ufsd_resolve
**
** See include/ufsd.h for what it returns.  How it works:
**
** `work` holds the path still to be walked, `p` points at its next
** component, `cur` is the directory that component is looked up in, on
** disk `didx`.  Each pass takes one component:
**
**   - not there: the last component is reported absent (parent set); a
**     directory component is NOFILE
**   - a mount point (the entry the mount table names): the walk goes on
**     in the root of the mounted filesystem, as ufsd_dirread already lists
**     it; ".." in the root of a mounted filesystem goes to the directory
**     that holds the mount point
**   - a symbolic link that is to be followed: the target replaces the
**     component in `work` (target + "/" + the rest) and the walk restarts
**     in the link's own directory for a relative target, at the root of
**     the filesystem the mount table names for an absolute one
**   - a directory component must be a directory (NOTDIR), and becomes `cur`
**   - the last component is the answer
**
** The links followed are counted over the whole resolution.
** ============================================================ */
int
ufsd_resolve(UFSD_STC *stc, UFSD_UFS *ufs, const char *path,
             unsigned flags, UFSD_RESOLVED *out)
{
    char         work[UFSD_RESOLVE_MAX];
    char         tbuf[SYM_TARGET_MAX];
    char         comp[UFSD_NAME_MAX + 1];
    UFSD_DISK   *disk;
    UFSD_DINODE  dino;
    UFSD_MOUNTPT *mp;
    const char  *p;
    const char  *end;
    const char  *rest;
    unsigned     cur;
    unsigned     found;
    unsigned     nlinks;
    unsigned     n;
    unsigned     tlen;
    unsigned     rlen;
    int          didx;
    int          child;
    int          crossed;
    int          last;
    int          rc;

    memset(out, 0, sizeof *out);
    if (!stc || !ufs || !path) return UFSD_RC_INVALID;

    n = strlen(path);
    if (n >= sizeof work) return UFSD_RC_NAMETOOLONG;
    memcpy(work, path, n + 1U);

    nlinks = 0;
    p      = work;

    if (work[0] == '/') {
        didx = resolve_mount(stc, work, &p);
        cur  = UFSD_ROOT_INO;
    } else {
        didx = ufs->disk_idx;
        cur  = ufs->cwd_ino;
    }
    if (didx < 0 || didx >= (int)stc->ndisks || !stc->disks[didx])
        return UFSD_RC_IO;
    disk = stc->disks[didx];

    for (;;) {
        while (*p == '/') p++;

        if (*p == '\0') {
            /* Nothing left to walk: the path names `cur` itself -- a root,
            ** or a directory a trailing slash or a link target ended on. */
            out->disk       = disk;
            out->didx       = didx;
            out->ino        = cur;
            out->parent_ino = 0;
            return UFSD_RC_OK;
        }

        end = p;
        while (*end != '\0' && *end != '/') end++;
        n = (unsigned)(end - p);
        if (n > UFSD_NAME_MAX) return UFSD_RC_NAMETOOLONG;
        memcpy(comp, p, n);
        comp[n] = '\0';

        rest = end;
        while (*rest == '/') rest++;
        last = (*rest == '\0');

        crossed = 0;
        mp      = &stc->mountpt[didx];
        if (cur == UFSD_ROOT_INO && didx > 0 && strcmp(comp, "..") == 0
            && mp->pdisk >= 0 && mp->pdisk < (int)stc->ndisks
            && mp->pino != 0U && stc->disks[mp->pdisk]) {
            /* ".." in the root of a mounted filesystem is the directory
            ** that holds the mount point, on the filesystem it is on. */
            found   = mp->pino;
            didx    = mp->pdisk;
            disk    = stc->disks[didx];
            crossed = 1;
        } else {
            found = ufsd_dir_lookup(disk, cur, comp);
            if (found != 0U && strcmp(comp, ".") != 0
                && strcmp(comp, "..") != 0) {
                child = ufsd_mount_child(stc->mountpt, stc->ndisks,
                                         didx, found);
                if (child >= 0 && stc->disks[child]) {
                    /* A mount point is the root of what is mounted on it. */
                    didx    = child;
                    disk    = stc->disks[didx];
                    found   = UFSD_ROOT_INO;
                    crossed = 1;
                }
            }
        }

        if (found == 0U) {
            if (!last) return UFSD_RC_NOFILE;
            out->disk       = disk;
            out->didx       = didx;
            out->ino        = 0;
            out->parent_ino = cur;
            memcpy(out->name, comp, n + 1U);
            return UFSD_RC_OK;
        }

        /* The inode is read unless the answer is the last component and
        ** it is to be left as it is. */
        if (!last || !(flags & UFSD_RES_NOFOLLOW)) {
            if (ufsd_ino_read(disk, found, &dino) != UFSD_RC_OK)
                return UFSD_RC_IO;

            if ((dino.mode & UFSD_IFMT) == UFSD_IFLNK) {
                if (++nlinks > UFSD_MAX_LINKS) return UFSD_RC_LOOP;

                rc = link_target(disk, &dino, tbuf, sizeof tbuf, &tlen);
                if (rc != UFSD_RC_OK) return rc;

                /* target + "/" + the rest, in place of this component */
                rlen = strlen(rest);
                if (rlen != 0U) {
                    if (tlen + 1U + rlen >= sizeof work)
                        return UFSD_RC_NAMETOOLONG;
                    memmove(work + tlen + 1U, rest, rlen + 1U);
                    work[tlen] = '/';
                } else {
                    work[tlen] = '\0';
                }
                memcpy(work, tbuf, tlen);

                p = work;
                if (work[0] == '/') {
                    /* An absolute target starts at the root of the tree,
                    ** and may leave this filesystem. */
                    didx = resolve_mount(stc, work, &p);
                    if (didx < 0 || didx >= (int)stc->ndisks
                        || !stc->disks[didx])
                        return UFSD_RC_IO;
                    disk = stc->disks[didx];
                    cur  = UFSD_ROOT_INO;
                }
                /* A relative one starts in the directory of the link. */
                continue;
            }

            if (!last && (dino.mode & UFSD_IFMT) != UFSD_IFDIR)
                return UFSD_RC_NOTDIR;
        }

        if (!last) {
            cur = found;
            p   = rest;
            continue;
        }

        out->disk = disk;
        out->didx = didx;
        out->ino  = found;
        if (crossed) {
            /* A root, or ".." out of one: nothing to create or remove. */
            out->parent_ino = 0;
        } else {
            out->parent_ino = cur;
            memcpy(out->name, comp, n + 1U);
        }
        return UFSD_RC_OK;
    }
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
    UFSD_RESOLVED r;
    const char   *target;
    const char   *path;
    char         *blk;
    unsigned      tlen;
    unsigned      new_ino;
    unsigned      new_blk;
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

    rc = ufsd_resolve(stc, ufs, path, UFSD_RES_NOFOLLOW, &r);
    if (rc != UFSD_RC_OK) return rc;
    disk = r.disk;

    if (r.ino != 0U) return UFSD_RC_EXIST;
    if (r.parent_ino == 0U || r.name[0] == '\0') return UFSD_RC_NOFILE;

    /* Write check after path validation: NOFILE takes priority over ROFS */
    rc = ufsd_check_write(disk, sess);
    if (rc != UFSD_RC_OK) return rc;

    /* The target is one block; ufsd_resolve reads it back with one read. */
    if (tlen >= (unsigned)disk->blksize || tlen >= (unsigned)SYM_TARGET_MAX)
        return UFSD_RC_NAMETOOLONG;

    if (ufsd_sb_alloc_inode(disk, &new_ino) != UFSD_RC_OK)
        return UFSD_RC_NOINODES;

    if (ufsd_sb_alloc_block(disk, &new_blk) != UFSD_RC_OK) {
        ufsd_sb_free_inode(disk, new_ino);
        return UFSD_RC_NOSPACE;
    }

    blk = (char *)calloc(1U, disk->blksize);
    if (!blk) {
        ufsd_sb_free_block(disk, new_blk);
        ufsd_sb_free_inode(disk, new_ino);
        return UFSD_RC_IO;
    }
    memcpy(blk, target, tlen);
    rc = ufsd_blk_write(disk, new_blk, blk);
    free(blk);
    if (rc != UFSD_RC_OK) {
        ufsd_sb_free_block(disk, new_blk);
        ufsd_sb_free_inode(disk, new_ino);
        return UFSD_RC_IO;
    }

    memset(&dino, 0, sizeof(dino));
    dino.mode     = (unsigned short)(UFSD_IFLNK | 0777U);
    dino.nlink    = 1;
    dino.filesize = tlen;
    dino.addr[0]  = new_blk;
    ufsd_stamp(&dino);
    memcpy(dino.owner, sess->owner, 9);
    memcpy(dino.group, sess->group, 9);

    if (ufsd_ino_write(disk, new_ino, &dino) != UFSD_RC_OK) {
        ufsd_sb_free_block(disk, new_blk);
        ufsd_sb_free_inode(disk, new_ino);
        return UFSD_RC_IO;
    }

    rc = ufsd_dir_add(disk, r.parent_ino, r.name, new_ino);
    if (rc != UFSD_RC_OK) {
        ufsd_sb_free_block(disk, new_blk);
        (void)ufsd_inode_release(disk, new_ino);  /* already failing: keep rc */
        return rc;
    }

    return ufsd_sb_write(disk);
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

    rc = ufsd_resolve(stc, ufs, path, UFSD_RES_NOFOLLOW, &r);
    if (rc != UFSD_RC_OK) return rc;
    if (r.ino == 0U) return UFSD_RC_NOFILE;

    if (ufsd_ino_read(r.disk, r.ino, &dino) != UFSD_RC_OK) return UFSD_RC_IO;
    if ((dino.mode & UFSD_IFMT) != UFSD_IFLNK) return UFSD_RC_INVALID;

    rc = link_target(r.disk, &dino, tbuf, sizeof tbuf, &tlen);
    if (rc != UFSD_RC_OK) return rc;

    memcpy(resp_data, tbuf, tlen + 1U);
    *resp_data_len = tlen + 1U;
    return UFSD_RC_OK;
}
