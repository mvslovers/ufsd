/* UFSD#FIL.C - File Operation Dispatch
**
** AP-1e: Server-side implementation of all file operations.
** Called from ufsd_dispatch (ufsd#que.c) after session lookup.
**
** AP-1f: Added UFSREQ_GETCWD handler (do_getcwd).
**
** AP-1f: Added UFSREQ_GETCWD handler (do_getcwd) and
**        UFSREQ_DIROPEN/DIRREAD/DIRCLOSE handlers.
**
** AP-1e Simplifications (all intentional for Phase 1 PoC):
**   - Block map: direct and up to triple indirect (ufsd#u1w.c)
**   - Permissions: ufsd#prm.c decides, the handlers ask (plan-2.0 C.5)
**   - Timestamps: mtime64() wallclock (AP-1g)
**   - No inode caching (direct BDAM reads every time)
**   - fseek deferred
**
** Request/response data marshalling in req->data[] / resp_data[]:
**   FOPEN   req: [0..3]=mode(unsigned), [4..]=path(NUL-term)
**           rsp: [0..3]=fd(int, -1 on error)
**   FCLOSE  req: [0..3]=fd(int)
**   FREAD   req: [0..3]=fd(int), [4..7]=count(unsigned)
**           rsp: [0..3]=bytes_read(unsigned), [4..]=data
**   FWRITE  req: [0..3]=fd(int), [4..7]=count(unsigned), [8..]=data
**           rsp: [0..3]=bytes_written(unsigned)
**   FTRUNCATE req: [0..3]=fd(int), [4..7]=length(unsigned)
**           rsp: (none; rc in UFSCALL.rc)
**   FLOCK   req: [0..3]=fd(int), [4..7]=op (UFSD_LOCK_*), see ufsdflk.h
**           rsp: (none; rc in UFSCALL.rc; UFSD_RC_PARKED is not an answer:
**           the request waits and is answered when the lock is granted)
**   MKDIR/RMDIR/CHGDIR/REMOVE
**           req: [0..]=path(NUL-terminated)
**           rsp: (none; rc in UFSCALL.rc)
**   DIROPEN req: [0..]=path(NUL-term)
**           rsp: [0..3]=dir_fd(int)
**   DIRREAD req: [0..3]=dir_fd(int)
**           rsp: see UFSD_DIRREAD_RLEN (98 bytes), ino=0 means end
**   DIRNAME req: [0..3]=dir_fd(int), [4..7]=position
**           rsp: the whole name of a long entry (see ufsd.h)
**   DIRCLOSE req: [0..3]=dir_fd(int)
**
**   LDIROPEN as DIROPEN, but a symbolic link in the last component is not
**   followed
**   DIROPENAT/REMOVEAT/RMDIRAT req: [0]=dir_fd(one byte), [1..]=name of one
**           entry, no NUL (include/ufsd.h); answered as DIROPEN, REMOVE, RMDIR
**
**   LSTAT   as STAT, but a symbolic link in the last component is not followed
**   SYMLINK/READLINK: src/ufsd#sym.c
**
** Every path is resolved by ufsd_resolve (src/ufsd#sym.c), which follows
** symbolic links; a handler says whether the last component is followed.
**
** ufsd_fil_dispatch(UFSD@FDS)  main dispatch switch
*/

#include "ufsd.h"
#include <string.h>
#include <stdlib.h>
#include <ext/time64.h>
#include <ext/int64.h>

/* ============================================================
** Internal helpers (static)
** ============================================================ */

/* ============================================================
** ufsd_stamp
**
** Set ctime/mtime/atime on a UFSD_DINODE to current wallclock.
** Stores in v2 format (mtime64_t = milliseconds since epoch)
** to match ufs370's storage convention.
** ============================================================ */
void
ufsd_stamp(UFSD_DINODE *dino)
{
    mtime64_t now;

    mtime64(&now);
    dino->ctime.v2 = now;
    dino->mtime.v2 = now;
    dino->atime.v2 = now;
}

/* ============================================================
** do_mkdir
**
** Create a new directory at path.
** Allocates one inode and one data block (for "." and "..").
** ============================================================ */
/* ============================================================
** ufsd_check_write
**
** AP-3a: Check whether a write operation is permitted on disk.
** Returns UFSD_RC_OK if allowed, UFSD_RC_ROFS if the mount is
** read-only, UFSD_RC_EACCES if the session owner does not match
** the mount owner.
** ============================================================ */
int
ufsd_check_write(UFSD_DISK *disk, UFSD_SESSION *sess)
{
    if (disk->mount_mode == UFSD_MOUNT_RO)
        return UFSD_RC_ROFS;
    if (disk->mount_owner[0] != '\0'
        && strcmp(sess->owner, disk->mount_owner) != 0)
        return UFSD_RC_EACCES;
    return UFSD_RC_OK;
}

/* ============================================================
** ufsd_req_string_ok
**
** A path in req->data[off..] is only usable if its NUL lies inside
** the data_len bytes the request carries.
** ============================================================ */
int
ufsd_req_string_ok(const UFSREQ *req, unsigned off)
{
    if (req->data_len <= off || req->data_len > UFSREQ_MAX_INLINE) return 0;
    return memchr(req->data + off, '\0', req->data_len - off) != NULL;
}

/* The permission bits MKDIR asks for: the word behind the NUL of the path, or
** `dflt` when it is not there.  UFSD_RC_INVALID for any other length. */
static int
mkdir_perm(const UFSREQ *req, unsigned pathlen, unsigned dflt, unsigned *perm)
{
    *perm = dflt;
    if (req->data_len == pathlen + 1U) return UFSD_RC_OK;
    if (req->data_len != pathlen + 1U + (unsigned)sizeof(unsigned))
        return UFSD_RC_INVALID;
    memcpy(perm, req->data + pathlen + 1U, sizeof *perm);
    if (*perm > UFSD_PRM_BITS) return UFSD_RC_INVALID;
    return UFSD_RC_OK;
}

static int
do_mkdir(UFSD_STC *stc, UFSD_SESSION *sess,
         UFSREQ *req, char *resp_data, unsigned *resp_data_len)
{
    UFSD_UFS    *ufs;
    UFSD_DISK   *disk;
    UFSD_DINODE  dino;
    UFSD_DINODE  pdino;
    unsigned     perm;
    UFSD_RESOLVED r;
    const char  *path;
    const char  *dir_name;
    unsigned     parent_ino;
    unsigned     new_ino;
    int          rc;
    int          wrc;

    (void)resp_data;
    (void)resp_data_len;

    ufs = (UFSD_UFS *)sess->ufs;
    if (!ufs) return UFSD_RC_BADSESS;

    if (!ufsd_req_string_ok(req, 0U)) return UFSD_RC_INVALID;
    path = req->data;
    if (path[0] == '\0') return UFSD_RC_INVALID;
    rc = mkdir_perm(req, (unsigned)strlen(path), UFSD_DEFAULT_DPERM, &perm);
    if (rc != UFSD_RC_OK) return rc;

    /* A link in the last component is not followed: it is a name that
    ** exists, whatever it leads to. */
    rc = ufsd_resolve(stc, ufs, sess, path, UFSD_RES_NOFOLLOW, &r);
    if (rc != UFSD_RC_OK) return rc;
    disk       = r.disk;
    parent_ino = r.parent_ino;
    dir_name   = r.name;

    if (r.ino != 0) return UFSD_RC_EXIST;
    if (parent_ino == 0 || dir_name[0] == '\0') return UFSD_RC_NOFILE;

    /* Write check after path validation: NOFILE takes priority over ROFS */
    wrc = ufsd_check_write(disk, sess);
    if (wrc != UFSD_RC_OK) return wrc;
    rc = ufsd_parent_check(disk, sess, parent_ino, NULL, &pdino);
    if (rc != UFSD_RC_OK) return rc;

    memset(&dino, 0, sizeof(dino));
    rc = ufsd_prm_new(sess, &pdino, &dino, UFSD_IFDIR, perm);
    if (rc != UFSD_RC_OK) return rc;

    if (ufsd_fs_ino_alloc(disk, parent_ino, 1, &new_ino) != UFSD_RC_OK)
        return UFSD_RC_NOINODES;

    rc = ufsd_fs_dir_make(disk, new_ino, parent_ino, &dino);
    if (rc != UFSD_RC_OK) {
        ufsd_fs_ino_free(disk, new_ino, 1);
        return rc;
    }

    dino.nlink    = 2;
    ufsd_stamp(&dino);

    if (ufsd_fs_ino_write(disk, new_ino, &dino) != UFSD_RC_OK) {
        (void)ufsd_fs_bmap_free_all(disk, &dino);
        ufsd_fs_ino_free(disk, new_ino, 1);
        return UFSD_RC_IO;
    }

    /* The new directory's ".." is a link to its parent: the count goes up
    ** before the name that needs it (#213). */
    rc = ufsd_nam_dir_nlink(disk, parent_ino, 1);
    if (rc != UFSD_RC_OK) {
        (void)ufsd_fs_ino_drop(disk, new_ino, &dino);  /* already failing */
        return rc;
    }

    rc = ufsd_fs_dir_add(disk, parent_ino, dir_name, new_ino);
    if (rc != UFSD_RC_OK) {
        (void)ufsd_nam_dir_nlink(disk, parent_ino, -1);
        (void)ufsd_fs_ino_drop(disk, new_ino, &dino);  /* already failing */
        return rc;
    }

    return ufsd_fs_sync(disk);
}

/* The disk of an open file or directory, NULL when its filesystem has been
** unmounted since the open (ufsd#umn.c).  Every access through a descriptor
** gets the disk here. */
static UFSD_DISK *
handle_disk(const UFSD_STC *stc, const UFSD_GFILE *gfile)
{
    if (gfile->disk_idx < 0 || gfile->disk_idx >= (int)stc->ndisks)
        return NULL;
    return stc->disks[gfile->disk_idx];
}

/* The handle behind directory fd `fd` of this session, NULL when fd is not one
** (UFSD_RC_BADFD): out of range, not open, or open on a file. */
static UFSD_GFILE *
dir_gfile(const UFSD_ANCHOR *anchor, const UFSD_SESSION *sess, unsigned fd)
{
    UFSD_GFILE *gfile;

    if (fd >= UFSD_MAX_FD) return NULL;
    if (sess->fd_table[fd].gfile_idx == UFSD_FD_UNUSED) return NULL;
    gfile = &anchor->gfiles[sess->fd_table[fd].gfile_idx];
    if (!(gfile->flags & UFSD_GF_USED)) return NULL;
    if (!(gfile->flags & UFSD_GF_DIR))  return NULL;
    return gfile;
}

/* ============================================================
** req_target
**
** What a request of DIROPEN, REMOVE, RMDIR or one of their relatives names.
** DIROPEN, LDIROPEN, REMOVE and RMDIR carry a path; only DIROPEN follows a
** symbolic link in its last component.  DIROPENAT, REMOVEAT and RMDIRAT carry
** a directory fd and one name.  That name is resolved by ufsd_resolve too,
** started at the directory the handle is open on, so the search right on it is
** checked and a mount point is crossed as in a path.  Nothing the client's
** library checked is taken for granted.
** ============================================================ */
static int
req_target(UFSD_STC *stc, const UFSD_ANCHOR *anchor, UFSD_SESSION *sess,
           const UFSREQ *req, UFSD_RESOLVED *r)
{
    UFSD_UFS          from;     /* the start of the walk: only cwd_ino and
                                ** disk_idx are read */
    UFSD_UFS         *ufs;
    const UFSD_GFILE *gfile;
    char              name[UFSREQ_MAX_INLINE];
    unsigned          len;
    int               rc;

    ufs = (UFSD_UFS *)sess->ufs;
    if (!ufs) return UFSD_RC_BADSESS;

    if (req->func != UFSREQ_DIROPENAT && req->func != UFSREQ_REMOVEAT
        && req->func != UFSREQ_RMDIRAT) {
        if (!ufsd_req_string_ok(req, 0U) || req->data[0] == '\0')
            return UFSD_RC_INVALID;
        return ufsd_resolve(stc, ufs, sess, req->data,
                            req->func == UFSREQ_DIROPEN ? 0U
                                                        : UFSD_RES_NOFOLLOW,
                            r);
    }

    /* Exactly one entry: not empty, no NUL, no '/', not "." or "..". */
    if (req->data_len < 2U || req->data_len > UFSREQ_MAX_INLINE)
        return UFSD_RC_INVALID;
    len = req->data_len - 1U;
    memcpy(name, req->data + 1, len);
    name[len] = '\0';
    if (strlen(name) != len || strchr(name, '/') != NULL || ufsd_is_dot(name))
        return UFSD_RC_INVALID;

    gfile = dir_gfile(anchor, sess, (unsigned char)req->data[0]);
    if (!gfile)                      return UFSD_RC_BADFD;
    if (!handle_disk(stc, gfile))    return UFSD_RC_IO;
    if (gfile->flags & UFSD_GF_GONE) return UFSD_RC_NOFILE;

    from.cwd_ino  = gfile->ino;
    from.disk_idx = gfile->disk_idx;
    rc = ufsd_resolve(stc, &from, sess, name, UFSD_RES_NOFOLLOW, r);
    if (rc != UFSD_RC_OK) return rc;

    /* One name and not "..": no parent means that it is a mount point.  RMDIR
    ** refuses that itself; the other two answer here. */
    if (r->parent_ino == 0U && req->func != UFSREQ_RMDIRAT)
        return req->func == UFSREQ_DIROPENAT ? UFSD_RC_XDEV : UFSD_RC_ISDIR;
    return UFSD_RC_OK;
}

/* ============================================================
** do_rmdir
**
** Remove an empty directory: RMDIR and RMDIRAT.
** ============================================================ */
static int
do_rmdir(UFSD_STC *stc, const UFSD_ANCHOR *anchor, UFSD_SESSION *sess,
         UFSREQ *req, char *resp_data, unsigned *resp_data_len)
{
    UFSD_DISK   *disk;
    UFSD_DINODE  dino;
    UFSD_DINODE  pdino;
    UFSD_RESOLVED r;
    const char  *dir_name;
    unsigned     parent_ino;
    unsigned     dir_ino;
    int          rc;
    int          wrc;

    (void)resp_data;
    (void)resp_data_len;

    /* A link in the last component is not followed: RMDIR on a link is
    ** ENOTDIR below, it never removes the directory the link leads to. */
    rc = req_target(stc, anchor, sess, req, &r);
    if (rc != UFSD_RC_OK) return rc;
    disk       = r.disk;
    parent_ino = r.parent_ino;
    dir_name   = r.name;
    dir_ino    = r.ino;

    if (dir_ino == 0) return UFSD_RC_NOFILE;
    if (parent_ino == 0) return UFSD_RC_INVALID;  /* cannot remove root */
    /* "." and ".." are entries inside a directory, and parent_ino is then not
    ** the directory's parent: removing one would free the directory and keep
    ** its name (ufsd#402). */
    if (ufsd_is_dot(dir_name)) return UFSD_RC_INVALID;

    /* Write check after path validation: NOFILE takes priority over ROFS */
    wrc = ufsd_check_write(disk, sess);
    if (wrc != UFSD_RC_OK) return wrc;

    if (ufsd_fs_ino_read(disk, dir_ino, &dino) != UFSD_RC_OK) return UFSD_RC_IO;
    if ((dino.mode & UFSD_IFMT) != UFSD_IFDIR) return UFSD_RC_NOTDIR;

    rc = ufsd_parent_check(disk, sess, parent_ino, &dino, &pdino);
    if (rc != UFSD_RC_OK) return rc;

    if (!ufsd_fs_dir_isempty(disk, dir_ino)) return UFSD_RC_NOTEMPTY;

    rc = ufsd_fs_dir_remove(disk, parent_ino, dir_name);
    if (rc != UFSD_RC_OK) return rc;

    /* Handles still open on it are dead from here on, whatever fails below. */
    ufsd_nam_dir_gone(anchor, r.didx, dir_ino);

    /* The parent no longer has this directory's ".." (#213), counted after
    ** the name is gone. */
    rc = ufsd_nam_dir_nlink(disk, parent_ino, -1);
    if (rc != UFSD_RC_OK) return rc;

    return ufsd_fs_ino_drop(disk, dir_ino, &dino);
}

/* ============================================================
** do_chgdir
**
** Change the session's current working directory.
** ============================================================ */
static int
do_chgdir(UFSD_STC *stc, UFSD_SESSION *sess,
          UFSREQ *req, char *resp_data, unsigned *resp_data_len)
{
    UFSD_UFS    *ufs;
    UFSD_DISK   *disk;
    UFSD_DINODE  dino;
    UFSD_RESOLVED r;
    const char  *path;
    unsigned     dir_ino;
    unsigned     pathlen;
    int          didx;
    int          rc;

    (void)resp_data;
    (void)resp_data_len;

    ufs = (UFSD_UFS *)sess->ufs;
    if (!ufs) return UFSD_RC_BADSESS;

    if (!ufsd_req_string_ok(req, 0U)) return UFSD_RC_INVALID;
    path = req->data;
    if (path[0] == '\0') return UFSD_RC_INVALID;

    rc = ufsd_resolve(stc, ufs, sess, path, 0U, &r);
    if (rc != UFSD_RC_OK) return rc;
    disk    = r.disk;
    didx    = r.didx;
    dir_ino = r.ino;

    if (dir_ino == 0) return UFSD_RC_NOFILE;
    if (ufsd_fs_ino_read(disk, dir_ino, &dino) != UFSD_RC_OK) return UFSD_RC_IO;
    if ((dino.mode & UFSD_IFMT) != UFSD_IFDIR) return UFSD_RC_NOTDIR;
    rc = ufsd_prm_check(sess, &dino, UFSD_PRM_X);
    if (rc != UFSD_RC_OK) return rc;

    ufs->cwd_ino  = dir_ino;
    ufs->disk_idx = didx;
    pathlen = strlen(path);
    if (pathlen >= sizeof(ufs->cwd))
        pathlen = sizeof(ufs->cwd) - 1U;
    memcpy(ufs->cwd, path, pathlen);
    ufs->cwd[pathlen] = '\0';

    return UFSD_RC_OK;
}

/* ============================================================
** do_remove
**
** Remove a file or a symbolic link: REMOVE and REMOVEAT.
** ============================================================ */
static int
do_remove(UFSD_STC *stc, UFSD_ANCHOR *anchor, UFSD_SESSION *sess,
          UFSREQ *req, char *resp_data, unsigned *resp_data_len)
{
    UFSD_DISK   *disk;
    UFSD_DINODE  dino;
    UFSD_DINODE  pdino;
    UFSD_RESOLVED r;
    const char  *file_name;
    unsigned     parent_ino;
    unsigned     file_ino;
    int          rc;
    int          wrc;

    (void)resp_data;
    (void)resp_data_len;

    /* A link in the last component is not followed: REMOVE on a link
    ** removes the link and leaves what it leads to alone. */
    rc = req_target(stc, anchor, sess, req, &r);
    if (rc != UFSD_RC_OK) return rc;
    disk       = r.disk;
    parent_ino = r.parent_ino;
    file_name  = r.name;
    file_ino   = r.ino;

    if (file_ino == 0) return UFSD_RC_NOFILE;
    if (parent_ino == 0) return UFSD_RC_INVALID;

    /* Write check after path validation: NOFILE takes priority over ROFS */
    wrc = ufsd_check_write(disk, sess);
    if (wrc != UFSD_RC_OK) return wrc;

    if (ufsd_fs_ino_read(disk, file_ino, &dino) != UFSD_RC_OK) return UFSD_RC_IO;
    if ((dino.mode & UFSD_IFMT) == UFSD_IFDIR) return UFSD_RC_ISDIR;

    rc = ufsd_parent_check(disk, sess, parent_ino, &dino, &pdino);
    if (rc != UFSD_RC_OK) return rc;

    rc = ufsd_fs_dir_remove(disk, parent_ino, file_name);
    if (rc != UFSD_RC_OK) return rc;

    /* One name less.  At none the inode and its blocks go, unless a file is
    ** still open on it: then they stay until the last close (#213). */
    rc = ufsd_nam_unlink(anchor, r.didx, disk, file_ino, &dino);
    if (rc != UFSD_RC_OK) return rc;

    return ufsd_fs_sync(disk);
}

/* ============================================================
** fopen_has_room
**
** Whether an open gets an entry of the file table and a descriptor of the
** session (#509).  do_fopen asks before it changes anything on the disk and
** takes the two at its end.  Nothing uses them up in between: the server
** handles one request or command at a time, in one task.
** ============================================================ */
static int
fopen_has_room(const UFSD_ANCHOR *anchor, const UFSD_SESSION *sess)
{
    unsigned i;

    for (i = 0; i < anchor->max_gfiles; i++)
        if (!(anchor->gfiles[i].flags & UFSD_GF_USED)) break;
    if (i >= anchor->max_gfiles) return 0;

    for (int j = 0; j < UFSD_MAX_FD; j++)
        if (sess->fd_table[j].gfile_idx == UFSD_FD_UNUSED) return 1;
    return 0;
}

/* ============================================================
** do_fopen
**
** Open (or create) a file.
** UFSD_OPEN_WRITE: create if absent, truncate if present.
** UFSD_OPEN_READ:  file must exist.
** An open that is refused with UFSD_RC_NOREQ has changed nothing.
** Returns fd number (>=0) in resp_data[0..3] on success.
** ============================================================ */
static int
do_fopen(UFSD_STC *stc, UFSD_ANCHOR *anchor, UFSD_SESSION *sess,
         UFSREQ *req, char *resp_data, unsigned *resp_data_len)
{
    UFSD_UFS    *ufs;
    UFSD_DISK   *disk;
    UFSD_DINODE  dino;
    UFSD_DINODE  pdino;
    UFSD_DINODE  old;
    UFSD_GFILE  *gfile;
    UFSD_RESOLVED r;
    const char  *path;
    const char  *file_name;
    char         pbuf[UFSREQ_MAX_INLINE];
    unsigned     mode;
    unsigned     perm;
    unsigned     parent_ino;
    unsigned     file_ino;
    unsigned     new_ino;
    unsigned     gidx;
    unsigned     fd;
    int          didx;
    int          j;
    int          rc;
    int          wrc;

    ufs = (UFSD_UFS *)sess->ufs;
    if (!ufs) return UFSD_RC_BADSESS;

    perm = UFSD_DEFAULT_FPERM;

    /* The request is the mode as a word and the path with its NUL.  A path of
    ** 252 to 255 characters (names of format 2) leaves no room for that, so
    ** then the mode is one byte with the top bit set and the path follows with
    ** no NUL, as long as data_len says. */
    if (req->data_len >= 2U && req->data_len <= UFSREQ_MAX_INLINE
        && ((unsigned char)req->data[0] & 0x80U) != 0U) {
        mode = (unsigned char)req->data[0] & 0x7FU;
        memcpy(pbuf, req->data + 1, req->data_len - 1U);
        pbuf[req->data_len - 1U] = '\0';
        if (strlen(pbuf) != req->data_len - 1U) return UFSD_RC_INVALID;
        path = pbuf;
    } else {
        if (req->data_len < 5U || !ufsd_req_string_ok(req, 4U))
            return UFSD_RC_INVALID;
        mode = *(unsigned *)req->data;
        path = req->data + 4;
        if (mode & UFSD_OPEN_PERM)
            perm = (mode >> UFSD_OPEN_PERM_SHIFT) & UFSD_PRM_BITS;
        mode &= ~(UFSD_OPEN_PERM | (UFSD_PRM_BITS << UFSD_OPEN_PERM_SHIFT));
    }

    /* A link in the last component is followed; one that leads nowhere
    ** leaves the name it points at to be created, as open(2) does. */
    rc = ufsd_resolve(stc, ufs, sess, path, 0U, &r);
    if (rc != UFSD_RC_OK) return rc;
    disk       = r.disk;
    didx       = r.didx;
    parent_ino = r.parent_ino;
    file_name  = r.name;
    file_ino   = r.ino;

    new_ino = 0;

    if (mode & UFSD_OPEN_WRITE) {
        if (file_ino != 0) {
            /* File exists: truncate */
            if (ufsd_fs_ino_read(disk, file_ino, &dino) != UFSD_RC_OK)
                return UFSD_RC_IO;
            if ((dino.mode & UFSD_IFMT) == UFSD_IFDIR) return UFSD_RC_ISDIR;
            wrc = ufsd_check_write(disk, sess);
            if (wrc != UFSD_RC_OK) return wrc;
            rc = ufsd_prm_check(sess, &dino, UFSD_PRM_W
                    | ((mode & UFSD_OPEN_READ) ? UFSD_PRM_R : 0U));
            if (rc != UFSD_RC_OK) return rc;
            if (!fopen_has_room(anchor, sess)) return UFSD_RC_NOREQ;
            /* The empty inode goes to the disk before a block of the file
            ** is freed (#462).  The inode write only reaches the block
            ** buffer, and a sync writes the groups before it, so the sync
            ** has to be in between.  A failure from here on can lose blocks
            ** until fsck_ffs gets them back, and leaves the file empty or as
            ** it was; the inode never names a free block. */
            old = dino;
            dino.filesize = 0;
            memset(dino.addr, 0, sizeof(dino.addr));
            ufsd_stamp(&dino);
            if (ufsd_fs_ino_write(disk, file_ino, &dino) != UFSD_RC_OK)
                return UFSD_RC_IO;
            if (ufsd_fs_sync(disk) != UFSD_RC_OK) return UFSD_RC_IO;
            rc = ufsd_fs_bmap_free_all(disk, &old);
            if (rc != UFSD_RC_OK) return rc;
            if (ufsd_fs_sync(disk) != UFSD_RC_OK) return UFSD_RC_IO;
            new_ino = file_ino;
        } else {
            /* Create new file.  ufsd_resolve has already refused a path
            ** whose directory part does not exist. */
            if (parent_ino == 0 || file_name[0] == '\0')
                return UFSD_RC_NOFILE;
            wrc = ufsd_check_write(disk, sess);
            if (wrc != UFSD_RC_OK) return wrc;
            rc = ufsd_parent_check(disk, sess, parent_ino, NULL, &pdino);
            if (rc != UFSD_RC_OK) return rc;
            memset(&dino, 0, sizeof(dino));
            rc = ufsd_prm_new(sess, &pdino, &dino, UFSD_IFREG, perm);
            if (rc != UFSD_RC_OK) return rc;
            if (!fopen_has_room(anchor, sess)) return UFSD_RC_NOREQ;
            if (ufsd_fs_ino_alloc(disk, parent_ino, 0, &new_ino) != UFSD_RC_OK)
                return UFSD_RC_NOINODES;
            dino.nlink = 1;
            ufsd_stamp(&dino);
            if (ufsd_fs_ino_write(disk, new_ino, &dino) != UFSD_RC_OK) {
                ufsd_fs_ino_free(disk, new_ino, 0);
                return UFSD_RC_IO;
            }
            rc = ufsd_fs_dir_add(disk, parent_ino, file_name, new_ino);
            if (rc != UFSD_RC_OK) {
                ufsd_fs_ino_free(disk, new_ino, 0);     /* no blocks yet */
                return rc;
            }
            if (ufsd_fs_sync(disk) != UFSD_RC_OK) return UFSD_RC_IO;
        }
    } else {
        /* Read mode: file must exist */
        if (file_ino == 0) return UFSD_RC_NOFILE;
        if (ufsd_fs_ino_read(disk, file_ino, &dino) != UFSD_RC_OK)
            return UFSD_RC_IO;
        if ((dino.mode & UFSD_IFMT) == UFSD_IFDIR) return UFSD_RC_ISDIR;
        rc = ufsd_prm_check(sess, &dino, UFSD_PRM_R);
        if (rc != UFSD_RC_OK) return rc;
        new_ino = file_ino;
    }

    /* Allocate GFT entry */
    if (ufsd_gft_alloc(anchor, &gidx) != UFSD_RC_OK)
        return UFSD_RC_NOREQ;

    gfile            = &anchor->gfiles[gidx];
    gfile->flags     = UFSD_GF_USED;
    gfile->disk_idx  = didx;
    gfile->ino       = new_ino;
    gfile->position  = 0;
    gfile->open_mode = mode;
    gfile->refcount  = 1;

    /* Find first free fd in session */
    fd = (unsigned)UFSD_MAX_FD;
    for (j = 0; j < UFSD_MAX_FD; j++) {
        if (sess->fd_table[j].gfile_idx == UFSD_FD_UNUSED) {
            fd = (unsigned)j;
            break;
        }
    }
    if (fd >= (unsigned)UFSD_MAX_FD) {
        ufsd_gft_release(anchor, gidx);
        return UFSD_RC_NOREQ;
    }

    sess->fd_table[fd].gfile_idx = gidx;
    sess->fd_table[fd].flags     = mode;

    *(int *)resp_data = (int)fd;
    *resp_data_len    = sizeof(int);
    return UFSD_RC_OK;
}

/* ============================================================
** do_fclose
**
** Release GFT entry and mark fd as unused.
** ============================================================ */
static int
do_fclose(UFSD_STC *stc, UFSD_ANCHOR *anchor, UFSD_SESSION *sess,
          UFSREQ *req, char *resp_data, unsigned *resp_data_len)
{
    int      fd;
    unsigned gidx;

    (void)stc;
    (void)resp_data;
    (void)resp_data_len;

    if (req->data_len < 4U) return UFSD_RC_INVALID;
    fd = (int)*(unsigned *)req->data;

    if (fd < 0 || fd >= UFSD_MAX_FD) return UFSD_RC_BADFD;
    if (sess->fd_table[fd].gfile_idx == UFSD_FD_UNUSED) return UFSD_RC_BADFD;

    gidx = sess->fd_table[fd].gfile_idx;
    sess->fd_table[fd].gfile_idx = UFSD_FD_UNUSED;
    sess->fd_table[fd].flags     = 0;

    /* Its lock ends, and so does a FLOCK of it that waits. */
    ufsd_flk_close(anchor, gidx);

    /* The last close of a file that has lost its last name frees it (#213);
    ** the handle is closed either way. */
    return ufsd_nam_close(anchor, gidx);
}

/* ============================================================
** do_fread
**
** Read up to 'count' bytes from the file at the current position.
** Response: resp_data[0..3]=bytes_read, resp_data[4..]=data.
** ============================================================ */
static int
do_fread(UFSD_STC *stc, UFSD_ANCHOR *anchor, UFSD_SESSION *sess,
         UFSREQ *req, char *resp_data, unsigned *resp_data_len)
{
    UFSD_DISK   *disk;
    UFSD_GFILE  *gfile;
    UFSD_DINODE  dino;
    char        *blk;
    char        *dst;
    char        *staging;
    int          fd;
    unsigned     count;
    unsigned     gidx;
    unsigned     blk_idx;
    unsigned     blk_off;
    unsigned     chunk;
    unsigned     bytes_read;
    UFSD_BMWALK  w;
    unsigned     bsz;       /* block size, read once: the block buffer is this long */
    int          rc;

    if (req->data_len < 8U) return UFSD_RC_INVALID;
    fd    = (int)*(unsigned *)req->data;
    count = *(unsigned *)(req->data + 4);

    if (fd < 0 || fd >= UFSD_MAX_FD) return UFSD_RC_BADFD;
    if (sess->fd_table[fd].gfile_idx == UFSD_FD_UNUSED) return UFSD_RC_BADFD;

    gidx  = sess->fd_table[fd].gfile_idx;
    gfile = &anchor->gfiles[gidx];
    if (!(gfile->flags & UFSD_GF_USED)) return UFSD_RC_BADFD;
    /* A directory is read with DIRREAD, never as bytes. */
    if (gfile->flags & UFSD_GF_DIR) return UFSD_RC_ISDIR;
    if (!(gfile->open_mode & UFSD_OPEN_READ)) return UFSD_RC_INVALID;

    disk = handle_disk(stc, gfile);
    if (!disk) return UFSD_RC_IO;

    /* Everything that can fail before the read comes first, so the staging
    ** buffer below is allocated after the last early return. */
    rc = ufsd_fs_ino_read(disk, gfile->ino, &dino);
    if (rc != UFSD_RC_OK) return rc;

    bsz = (unsigned)disk->blksize;
    blk = (char *)malloc(bsz);
    if (!blk) return UFSD_RC_IO;

    /*
    ** Buffer selection: when count > inline max, ufsd_dispatch has already
    ** reserved a CSA pool buffer (req->buf).  Read into a heap staging
    ** buffer; ufsd_dispatch copies it into the reserved buffer in its
    ** key-0 window.  Without a reserved buffer (pool empty) or if malloc
    ** fails, answer inline, clamped to 252 bytes, before anything is read:
    ** the position then only advances by what the reply carries.
    **
    ** do_fread never touches CSA directly -- all CSA writes happen in
    ** ufsd_dispatch's existing key-0 block.  Whoever returns from here,
    ** req->buf stays ufsd_dispatch's to hand on or give back.
    */
    staging = NULL;
    if (count > UFSREQ_MAX_INLINE - 4U) {
        if (count > 4096U) count = 4096U;
        if (req->buf != NULL)
            staging = (char *)malloc(count);
        if (staging == NULL)
            count = UFSREQ_MAX_INLINE - 4U;
    }
    dst = (staging != NULL) ? staging : resp_data + 4;

    bytes_read = 0;
    rc         = UFSD_RC_OK;
    ufsd_fs_bmap_init(&w, disk, &dino);

    while (bytes_read < count && gfile->position < dino.filesize) {
        unsigned phys;

        blk_idx = gfile->position / bsz;
        blk_off = gfile->position % bsz;

        rc = ufsd_fs_bmap_get(&w, blk_idx, &phys);
        if (rc != UFSD_RC_OK) break;

        /* No block: a hole (#214), which reads as zeros. */
        if (phys == 0) {
            memset(blk, 0, bsz);
        } else if (ufsd_fs_data_read(disk, phys, blk) != UFSD_RC_OK) {
            rc = UFSD_RC_IO;
            break;
        }

        chunk = bsz - blk_off;
        if (gfile->position + chunk > dino.filesize)
            chunk = dino.filesize - gfile->position;
        if (chunk > count - bytes_read)
            chunk = count - bytes_read;

        memcpy(dst + bytes_read, blk + blk_off, chunk);
        bytes_read      += chunk;
        gfile->position += chunk;
    }

    ufsd_fs_bmap_end(&w);
    free(blk);

    *(unsigned *)resp_data = bytes_read;
    if (staging != NULL && rc != UFSD_RC_OK) {
        /* ufsd_dispatch only takes the staging pointer on success, so
        ** nobody else would free it. */
        free(staging);
        *resp_data_len = 4U;
    } else if (staging != NULL) {
        /* 4K path: pass staging pointer in resp_data[4..7].
        ** ufsd_dispatch copies to CSA buffer in key-0 and frees staging. */
        *(char **)(resp_data + 4) = staging;
        *resp_data_len = 4U;
    } else {
        /* Inline path: bytes_read + data both in resp_data */
        *resp_data_len = 4U + bytes_read;
    }
    return rc;
}

/* ============================================================
** do_fwrite
**
** Write 'count' bytes to the file at the current position,
** allocating new data blocks as needed.
** Response: resp_data[0..3]=bytes_written.  A write of the data that stops
** part way answers with the bytes written so far (#72).  When the inode or
** the sync at the end cannot be written, none of the bytes count: UFSD_RC_IO,
** 0 bytes, and the position stays where it was (#376).
** ============================================================ */
static int
do_fwrite(UFSD_STC *stc, UFSD_ANCHOR *anchor, UFSD_SESSION *sess,
          UFSREQ *req, char *resp_data, unsigned *resp_data_len)
{
    UFSD_DISK      *disk;
    UFSD_GFILE     *gfile;
    UFSD_DINODE     dino;
    const char     *src;
    int             fd;
    unsigned        count;
    unsigned        bytes_written;
    unsigned        gidx;
    unsigned        start;
    int             rc;
    int             sb_dirty;
    int             wrc;
    int             meta_rc;

    /* Every return below answers with a byte count.  The early ones are
    ** rejections, so it is 0 -- without this the response is empty and
    ** the client's copy of the request (the fd) sits where the count is. */
    *(unsigned *)resp_data = 0;
    *resp_data_len         = 4U;

    if (req->data_len < 8U) return UFSD_RC_INVALID;
    fd    = (int)*(unsigned *)req->data;
    count = *(unsigned *)(req->data + 4);

    /* 4K path: data is in req->buf->data; inline path: data in req->data+8 */
    if (req->buf != NULL)
        src = req->buf->data;
    else
        src = req->data + 8;

    if (fd < 0 || fd >= UFSD_MAX_FD) return UFSD_RC_BADFD;
    if (sess->fd_table[fd].gfile_idx == UFSD_FD_UNUSED) return UFSD_RC_BADFD;

    if (count == 0) {
        *(unsigned *)resp_data = 0;
        *resp_data_len         = 4U;
        return UFSD_RC_OK;
    }

    /* count comes from the request: compare it with what the request
    ** holds, and do not add to it before comparing. */
    if (req->buf != NULL) {
        if (count > (unsigned)sizeof req->buf->data) return UFSD_RC_INVALID;
    } else {
        if (req->data_len > UFSREQ_MAX_INLINE) return UFSD_RC_INVALID;
        if (count > req->data_len - 8U) return UFSD_RC_INVALID;
    }

    gidx  = sess->fd_table[fd].gfile_idx;
    gfile = &anchor->gfiles[gidx];
    if (!(gfile->flags & UFSD_GF_USED)) return UFSD_RC_BADFD;
    if (!(gfile->open_mode & UFSD_OPEN_WRITE)) return UFSD_RC_INVALID;

    disk = handle_disk(stc, gfile);
    if (!disk) return UFSD_RC_IO;
    wrc = ufsd_check_write(disk, sess);
    if (wrc != UFSD_RC_OK) return wrc;

    /* filesize is 32 bits: a write that would pass 4 GB - 1 is refused as
    ** a whole, before it takes a block, rather than wrapping the position. */
    if (count > 0xFFFFFFFFU - gfile->position) return UFSD_RC_NOSPACE;

    rc = ufsd_fs_ino_read(disk, gfile->ino, &dino);
    if (rc != UFSD_RC_OK) return rc;

    bytes_written = 0;
    sb_dirty      = 0;
    start         = gfile->position;
    rc = ufsd_fs_file_write(disk, gfile->ino, &dino, &gfile->position, src,
                            count, &bytes_written, &sb_dirty);

    /* Update inode filesize and mtime after successful write */
    if (bytes_written > 0) {
        if (gfile->position > dino.filesize)
            dino.filesize = gfile->position;
        ufsd_stamp(&dino);
        meta_rc = ufsd_fs_ino_write(disk, gfile->ino, &dino);
        /* the sync runs after a failed inode write too, as in ftr_f2 */
        if (sb_dirty && ufsd_fs_sync(disk) != UFSD_RC_OK)
            meta_rc = UFSD_RC_IO;
        if (meta_rc != UFSD_RC_OK) {
            gfile->position = start;
            bytes_written   = 0;
            rc              = UFSD_RC_IO;
        }
    }

    *(unsigned *)resp_data = bytes_written;
    *resp_data_len         = 4U;
    return rc;
}

/* ============================================================
** do_ftruncate
**
** FTRUNCATE (#214): set the size of an open file.  Request: fd, length.
** No data in the answer.  The file position does not move.
**
** Shrinking gives back every block from the first one past `length` on, with
** the indirect blocks that become empty, and zeros the rest of the block that
** now ends the file, so that growing later reads zeros and not what was
** there.  Growing sets the size and nothing else: the blocks it adds are
** holes, which take no block and read as zeros.
**
** What can fail without changing anything comes first: the request is
** validated, and every indirect block that names something which goes is read.
** The inode and the indirect blocks that stay are on the disk before a block
** is freed (ufsd_f2_trunc, ufsd#479).  A failure can leave the file at its old
** size with zeros behind the new end, or at the new size with blocks taken
** that UFSFSCK gets back; the inode never names a free block.
** ============================================================ */

/* The open file behind fd, for a request that changes it: its table entry,
** disk and inode.  Everything that makes the request wrong is answered here,
** before the inode is touched. */
static int
ftr_find(const UFSD_STC *stc, UFSD_ANCHOR *anchor, UFSD_SESSION *sess, int fd,
         UFSD_GFILE **out_gfile, UFSD_DISK **out_disk, UFSD_DINODE *dino)
{
    UFSD_GFILE *gfile;
    UFSD_DISK  *disk;
    unsigned    gidx;
    int         rc;

    if (fd < 0 || fd >= UFSD_MAX_FD) return UFSD_RC_BADFD;
    gidx = sess->fd_table[fd].gfile_idx;
    if (gidx == UFSD_FD_UNUSED) return UFSD_RC_BADFD;

    gfile = &anchor->gfiles[gidx];
    if (!(gfile->flags & UFSD_GF_USED)) return UFSD_RC_BADFD;
    if (gfile->flags & UFSD_GF_DIR) return UFSD_RC_ISDIR;
    if (!(gfile->open_mode & UFSD_OPEN_WRITE)) return UFSD_RC_INVALID;

    disk = handle_disk(stc, gfile);
    if (!disk) return UFSD_RC_IO;
    rc = ufsd_check_write(disk, sess);
    if (rc != UFSD_RC_OK) return rc;

    rc = ufsd_fs_ino_read(disk, gfile->ino, dino);
    if (rc != UFSD_RC_OK) return rc;
    if ((dino->mode & UFSD_IFMT) == UFSD_IFDIR) return UFSD_RC_ISDIR;
    if ((dino->mode & UFSD_IFMT) != UFSD_IFREG) return UFSD_RC_INVALID;

    *out_gfile = gfile;
    *out_disk  = disk;
    return UFSD_RC_OK;
}

/* Format 2 sets the size in one call: a short last block gives back its
** fragments, a longer file gets its last block (ufsd#u1w.c).  The inode is
** written after a failure too: the call may have changed it (a grown tail).
** A shorter file is written inside the call, so it gets its times first; a
** call that changed nothing gives the old ones back. */
static int
ftr_f2(UFSD_DISK *disk, unsigned ino, UFSD_DINODE *dino, unsigned length)
{
    UFSD_DINODE was = *dino;
    int         shorter = length < was.filesize;
    int         rc;

    if (shorter) ufsd_stamp(dino);
    rc = ufsd_f2_trunc(disk, ino, dino, length);
    if (rc == UFSD_RC_OK && !shorter) ufsd_stamp(dino);
    if (rc != UFSD_RC_OK && shorter && dino->filesize == was.filesize)
        *dino = was;
    if (ufsd_fs_ino_write(disk, ino, dino) != UFSD_RC_OK) rc = UFSD_RC_IO;
    if (ufsd_fs_sync(disk) != UFSD_RC_OK && rc == UFSD_RC_OK) rc = UFSD_RC_IO;
    return rc;
}

static int
do_ftruncate(UFSD_STC *stc, UFSD_ANCHOR *anchor, UFSD_SESSION *sess,
             UFSREQ *req)
{
    UFSD_DISK   *disk;
    UFSD_GFILE  *gfile;
    UFSD_DINODE  dino;
    unsigned     length;
    int          rc;

    if (req->data_len < 8U) return UFSD_RC_INVALID;
    length = *(unsigned *)(req->data + 4);

    rc = ftr_find(stc, anchor, sess, (int)*(unsigned *)req->data,
                  &gfile, &disk, &dino);
    if (rc != UFSD_RC_OK) return rc;

    if (length == dino.filesize) return UFSD_RC_OK;
    return ftr_f2(disk, gfile->ino, &dino, length);
}

/* ============================================================
** do_flock
**
** FLOCK: lock, convert or unlock the whole file behind fd (ufsdflk.h).
** Request: fd, op.  A request that must wait is parked by ufsd_flk_op and
** answered UFSD_RC_PARKED, which tells the dispatcher not to post the client.
** ============================================================ */
static int
do_flock(UFSD_ANCHOR *anchor, const UFSD_SESSION *sess, UFSREQ *req)
{
    int      fd;
    unsigned gidx;

    if (req->data_len < 8U) return UFSD_RC_INVALID;

    fd = (int)*(unsigned *)req->data;

    if (fd < 0 || fd >= UFSD_MAX_FD) return UFSD_RC_BADFD;
    gidx = sess->fd_table[fd].gfile_idx;
    if (gidx == UFSD_FD_UNUSED) return UFSD_RC_BADFD;

    return ufsd_flk_op(anchor, req, gidx, *(unsigned *)(req->data + 4));
}

/* ============================================================
** do_getcwd
**
** AP-1f: Return the session's current working directory as a
** NUL-terminated string in resp_data[].
** ============================================================ */
static int
do_getcwd(UFSD_STC *stc, UFSD_SESSION *sess,
          UFSREQ *req, char *resp_data, unsigned *resp_data_len)
{
    UFSD_UFS *ufs;
    unsigned  pathlen;

    (void)stc;
    (void)req;

    ufs = (UFSD_UFS *)sess->ufs;
    if (!ufs) return UFSD_RC_BADSESS;

    pathlen = strlen(ufs->cwd);
    if (pathlen >= (unsigned)UFSREQ_MAX_INLINE)
        pathlen = (unsigned)UFSREQ_MAX_INLINE - 1U;

    memcpy(resp_data, ufs->cwd, pathlen + 1U);
    *resp_data_len = pathlen + 1U;

    return UFSD_RC_OK;
}

/* ============================================================
** do_diropen
**
** AP-1f: Open a directory for listing: DIROPEN, LDIROPEN and DIROPENAT.
** Resolves the target to an inode, verifies it is a directory, allocates a
** GFT entry with the UFSD_GF_DIR flag, and assigns a session fd slot.
**
** Response: resp_data[0..3] = dir_fd (int).
** ============================================================ */
static int
do_diropen(UFSD_STC *stc, UFSD_ANCHOR *anchor, UFSD_SESSION *sess,
           UFSREQ *req, char *resp_data, unsigned *resp_data_len)
{
    UFSD_DISK   *disk;
    UFSD_DINODE  dino;
    UFSD_GFILE  *gfile;
    UFSD_RESOLVED r;
    unsigned     dir_ino;
    unsigned     gidx;
    unsigned     fd;
    int          didx;
    int          j;
    int          rc;

    rc = req_target(stc, anchor, sess, req, &r);
    if (rc != UFSD_RC_OK) return rc;
    disk    = r.disk;
    didx    = r.didx;
    dir_ino = r.ino;
    if (dir_ino == 0) return UFSD_RC_NOFILE;

    if (ufsd_fs_ino_read(disk, dir_ino, &dino) != UFSD_RC_OK)
        return UFSD_RC_IO;
    if ((dino.mode & UFSD_IFMT) != UFSD_IFDIR) return UFSD_RC_NOTDIR;
    rc = ufsd_prm_check(sess, &dino, UFSD_PRM_R);
    if (rc != UFSD_RC_OK) return rc;

    if (ufsd_gft_alloc(anchor, &gidx) != UFSD_RC_OK) return UFSD_RC_NOREQ;

    gfile            = &anchor->gfiles[gidx];
    gfile->flags     = UFSD_GF_USED | UFSD_GF_DIR;
    gfile->disk_idx  = didx;
    gfile->ino       = dir_ino;
    gfile->position  = 0;
    gfile->open_mode = UFSD_OPEN_READ;
    gfile->refcount  = 1;

    fd = (unsigned)UFSD_MAX_FD;
    for (j = 0; j < UFSD_MAX_FD; j++) {
        if (sess->fd_table[j].gfile_idx == UFSD_FD_UNUSED) {
            fd = (unsigned)j;
            break;
        }
    }
    if (fd >= (unsigned)UFSD_MAX_FD) {
        ufsd_gft_release(anchor, gidx);
        return UFSD_RC_NOREQ;
    }

    sess->fd_table[fd].gfile_idx = gidx;
    sess->fd_table[fd].flags     = UFSD_FD_READ;

    *(int *)resp_data = (int)fd;
    *resp_data_len    = sizeof(int);
    return UFSD_RC_OK;
}

/* ============================================================
** do_dirread
**
** AP-1f: Return the next non-deleted directory entry.
** gfile->position tracks which entry index to start from
** (counting ALL slots including deleted ones).
**
** Response when entry found: UFSD_DIRREAD_RLEN bytes.
** Response at end of dir: 4 bytes, ino field = 0.  A handle whose directory
** has been removed is at its end.
** ============================================================ */
static int
do_dirread(UFSD_STC *stc, UFSD_ANCHOR *anchor, UFSD_SESSION *sess,
           UFSREQ *req, char *resp_data, unsigned *resp_data_len)
{
    UFSD_DISK   *disk;
    UFSD_GFILE  *gfile;
    UFSD_DINODE  dino;
    UFSD_DINODE  edino;
    UFSD_DIRITEM item;
    int          fd;
    unsigned     found_ino;
    unsigned     at;
    int          rc;

    memset(&item, 0, sizeof item);

    if (req->data_len < 4U) return UFSD_RC_INVALID;
    fd = (int)*(unsigned *)req->data;

    gfile = dir_gfile(anchor, sess, (unsigned)fd);
    if (!gfile) return UFSD_RC_BADFD;
    disk = handle_disk(stc, gfile);
    if (!disk) return UFSD_RC_IO;
    if (gfile->flags & UFSD_GF_GONE) {
        *(unsigned *)resp_data = 0U;
        *resp_data_len         = 4U;
        return UFSD_RC_OK;
    }

    if (ufsd_fs_ino_read(disk, gfile->ino, &dino) != UFSD_RC_OK)
        return UFSD_RC_IO;

    at = gfile->position;
    rc = ufsd_fs_dir_next(disk, &dino, &gfile->position, &item);
    if (rc != UFSD_RC_OK && rc != UFSD_FS_END) return rc;

    found_ino = 0;
    if (rc == UFSD_RC_OK) {
        UFSD_DISK *edisk = disk;     /* disk holding the entry's inode */

        found_ino = item.ino;

        /* Mount boundaries.  The entry names a directory on this
        ** disk, but its inode may not be on this disk: "." and
        ** ".." at a mounted root belong to the parent filesystem,
        ** and a mount point directory is covered by the root of
        ** whatever is mounted on it.  Both are read from the disk
        ** that actually holds the inode, so a listing agrees with
        ** a stat of the same path (issue #52) -- as `ls -l` does
        ** in Unix, which stats each entry and crosses mounts. */
        if (item.name[0] == '.' && item.name[1] == '\0') {
            /* "." is this directory -- never a crossing. */
        } else if (item.name[0] == '.' && item.name[1] == '.'
                   && item.name[2] == '\0') {
            if (gfile->ino == UFSD_ROOT_INO && gfile->disk_idx > 0) {
                UFSD_MOUNTPT *mp = &stc->mountpt[gfile->disk_idx];

                /* ".." at a mounted root is the directory
                ** CONTAINING the mount point (/u for /u/user),
                ** not the covered directory itself. */
                if (mp->pdisk >= 0 && mp->pino != 0U
                    && stc->disks[mp->pdisk]) {
                    found_ino = mp->pino;
                    edisk     = stc->disks[mp->pdisk];
                }
            }
        } else {
            int child = ufsd_mount_child(stc->mountpt, stc->ndisks,
                                         gfile->disk_idx, item.ino);
            if (child >= 0 && stc->disks[child]) {
                found_ino = UFSD_ROOT_INO;
                edisk     = stc->disks[child];
            }
        }

        memset(resp_data, 0, UFSD_DIRREAD_RLEN);
        *(unsigned *)resp_data = found_ino;

        if (ufsd_fs_ino_read(edisk, found_ino, &edino) == UFSD_RC_OK) {
            mtime64_t mt;

            *(unsigned *)(resp_data + 4)        = edino.filesize;
            *(unsigned short *)(resp_data + 8)  = edino.mode;
            *(unsigned short *)(resp_data + 10) = edino.nlink;

            /* v1/v2 timestamp detection (matches ufs370):
            ** v1: useconds < 1000000 -> sec+usec pair
            ** v2: raw mtime64_t across both fields */
            if (edino.mtime.v1.useconds < 1000000U) {
                /* v1: convert seconds + usec to milliseconds */
                __64_from_u32(&mt, edino.mtime.v1.seconds);
                __64_mul_u32(&mt, 1000U, &mt);
                __64_add_u32(&mt, edino.mtime.v1.useconds / 1000U, &mt);
            } else {
                /* v2: already mtime64_t (milliseconds) */
                mt = edino.mtime.v2;
            }
            memcpy(resp_data + 72, &mt, 8);

            memcpy(resp_data + 80, edino.owner, 9);
            memcpy(resp_data + 89, edino.group, 9);
        }
        memcpy(resp_data + 12, item.name, UFSD_NAME_MAX);
        resp_data[12 + UFSD_NAME_MAX] = '\0';
        if (strlen(item.name) > UFSD_NAME_MAX)
            memcpy(resp_data + UFSD_DIRREAD_RLEN, &at, sizeof at);
    }

    if (found_ino == 0) {
        *(unsigned *)resp_data = 0U;
        *resp_data_len         = 4U;
    } else {
        *resp_data_len = (strlen(item.name) > UFSD_NAME_MAX)
                         ? UFSD_DIRREAD_RLEN_LONG : UFSD_DIRREAD_RLEN;
    }

    return UFSD_RC_OK;
}

/* ============================================================
** do_dirname
**
** The whole name of an entry DIRREAD cut: the entry that starts at or after
** the position DIRREAD named.  Reads nothing a second DIRREAD would not, and
** does not move the handle.
**
** Response: the name and its NUL.
** ============================================================ */
static int
do_dirname(UFSD_STC *stc, UFSD_ANCHOR *anchor, UFSD_SESSION *sess,
           UFSREQ *req, char *resp_data, unsigned *resp_data_len)
{
    UFSD_DISK   *disk;
    UFSD_GFILE  *gfile;
    UFSD_DINODE  dino;
    UFSD_DIRITEM item;
    int          fd;
    unsigned     pos;
    int          rc;

    memset(&item, 0, sizeof item);

    if (req->data_len < 8U) return UFSD_RC_INVALID;
    fd  = (int)*(unsigned *)req->data;
    pos = *(unsigned *)(req->data + 4);

    gfile = dir_gfile(anchor, sess, (unsigned)fd);
    if (!gfile) return UFSD_RC_BADFD;
    disk = handle_disk(stc, gfile);
    if (!disk) return UFSD_RC_IO;
    if (gfile->flags & UFSD_GF_GONE)    return UFSD_RC_NOFILE;

    if (ufsd_fs_ino_read(disk, gfile->ino, &dino) != UFSD_RC_OK)
        return UFSD_RC_IO;

    rc = ufsd_fs_dir_next(disk, &dino, &pos, &item);
    if (rc == UFSD_FS_END) return UFSD_RC_NOFILE;
    if (rc != UFSD_RC_OK) return rc;

    *resp_data_len = (unsigned)strlen(item.name) + 1U;
    memcpy(resp_data, item.name, *resp_data_len);
    return UFSD_RC_OK;
}

/* ============================================================
** do_dirclose
**
** AP-1f: Release a directory handle (GFT entry + fd slot).
** ============================================================ */
static int
do_dirclose(UFSD_ANCHOR *anchor, UFSD_SESSION *sess,
            UFSREQ *req, char *resp_data, unsigned *resp_data_len)
{
    int      fd;
    unsigned gidx;

    (void)resp_data;
    (void)resp_data_len;

    if (req->data_len < 4U) return UFSD_RC_INVALID;
    fd = (int)*(unsigned *)req->data;

    if (!dir_gfile(anchor, sess, (unsigned)fd)) return UFSD_RC_BADFD;

    gidx = sess->fd_table[fd].gfile_idx;
    ufsd_gft_release(anchor, gidx);
    sess->fd_table[fd].gfile_idx = UFSD_FD_UNUSED;
    sess->fd_table[fd].flags     = 0;

    return UFSD_RC_OK;
}

/* ============================================================
** ufsd_fil_dispatch
**
** Top-level dispatch for AP-1e file operations.
** Called from ufsd_dispatch (ufsd#que.c) after session lookup.
**
** req->data[]     holds the request parameters (read from CSA)
** resp_data[]     receives the response data (STC stack, key-8)
** *resp_data_len  receives the response data length
**
** Returns UFSD_RC_OK or an UFSD_RC_* error code.
** ============================================================ */

/* ============================================================
** do_stat
**
** Stat a file or directory by path. Returns inode metadata in
** the same wire format as DIRREAD (UFSD_DIRREAD_RLEN bytes).
** No file descriptor is allocated — lightweight metadata-only.
**
** flags 0: STAT, a symbolic link in the last component is followed.
** UFSD_RES_NOFOLLOW: LSTAT, the link itself is described.
**
** Request:  data[0..] = path (NUL-terminated)
** Response: DIRREAD format (98 bytes), see UFSD_DIRREAD_RLEN.
** ============================================================ */
static int
do_stat(UFSD_STC *stc, UFSD_SESSION *sess,
        UFSREQ *req, char *resp_data, unsigned *resp_data_len,
        unsigned flags)
{
    UFSD_UFS    *ufs;
    UFSD_DISK   *disk;
    UFSD_DINODE  dino;
    UFSD_RESOLVED r;
    const char  *path;
    char         leaf_name[UFSD_NAME_MAX + 1];
    unsigned     ino;
    int          rc;
    mtime64_t    mt;

    ufs = (UFSD_UFS *)sess->ufs;
    if (!ufs) return UFSD_RC_BADSESS;

    if (!ufsd_req_string_ok(req, 0U)) return UFSD_RC_INVALID;
    path = req->data;
    if (path[0] == '\0') return UFSD_RC_INVALID;

    rc = ufsd_resolve(stc, ufs, sess, path, flags, &r);
    if (rc != UFSD_RC_OK) return rc;
    disk = r.disk;
    ino  = r.ino;
    if (ino == 0) return UFSD_RC_NOFILE;

    if (ufsd_fs_ino_read(disk, ino, &dino) != UFSD_RC_OK)
        return UFSD_RC_IO;

    /* The root of a filesystem has no name of its own */
    memset(leaf_name, 0, sizeof(leaf_name));
    strncpy(leaf_name, (r.name[0] == '\0') ? "/" : r.name, UFSD_NAME_MAX);

    memset(resp_data, 0, UFSD_DIRREAD_RLEN);

    *(unsigned *)resp_data                = ino;
    *(unsigned *)(resp_data + 4)          = dino.filesize;
    *(unsigned short *)(resp_data + 8)    = dino.mode;
    *(unsigned short *)(resp_data + 10)   = dino.nlink;

    memcpy(resp_data + 12, leaf_name, UFSD_NAME_MAX + 1);

    /* v1/v2 timestamp detection (matches ufs370 / do_dirread) */
    if (dino.mtime.v1.useconds < 1000000U) {
        __64_from_u32(&mt, dino.mtime.v1.seconds);
        __64_mul_u32(&mt, 1000U, &mt);
        __64_add_u32(&mt, dino.mtime.v1.useconds / 1000U, &mt);
    } else {
        mt = dino.mtime.v2;
    }
    memcpy(resp_data + 72, &mt, 8);

    memcpy(resp_data + 80, dino.owner, 9);
    memcpy(resp_data + 89, dino.group, 9);

    *resp_data_len = UFSD_DIRREAD_RLEN;
    if (strlen(r.name) > UFSD_NAME_MAX) {
        unsigned notoken = UFSD_STAT_NOTOKEN;

        memcpy(resp_data + UFSD_DIRREAD_RLEN, &notoken, sizeof notoken);
        *resp_data_len = UFSD_DIRREAD_RLEN_LONG;
    }
    return UFSD_RC_OK;
}

int
ufsd_fil_dispatch(UFSD_ANCHOR *anchor, UFSD_SESSION *sess,
                  UFSREQ *req,
                  char *resp_data, unsigned *resp_data_len)
{
    UFSD_STC *stc;

    if (!anchor || !sess || !req) return UFSD_RC_CORRUPT;

    stc = (UFSD_STC *)anchor->server_stc;
    if (!stc) return UFSD_RC_CORRUPT;

    *resp_data_len = 0;

    switch (req->func) {

    case UFSREQ_MKDIR:
        return do_mkdir(stc, sess, req, resp_data, resp_data_len);

    case UFSREQ_RMDIR:
    case UFSREQ_RMDIRAT:
        return do_rmdir(stc, anchor, sess, req, resp_data, resp_data_len);

    case UFSREQ_CHGDIR:
        return do_chgdir(stc, sess, req, resp_data, resp_data_len);

    case UFSREQ_REMOVE:
    case UFSREQ_REMOVEAT:
        return do_remove(stc, anchor, sess, req, resp_data, resp_data_len);

    case UFSREQ_FOPEN:
        return do_fopen(stc, anchor, sess, req, resp_data, resp_data_len);

    case UFSREQ_FCLOSE:
        return do_fclose(stc, anchor, sess, req, resp_data, resp_data_len);

    case UFSREQ_FREAD:
        return do_fread(stc, anchor, sess, req, resp_data, resp_data_len);

    case UFSREQ_FWRITE:
        return do_fwrite(stc, anchor, sess, req, resp_data, resp_data_len);

    case UFSREQ_FTRUNCATE:
        return do_ftruncate(stc, anchor, sess, req);

    case UFSREQ_FLOCK:
        return do_flock(anchor, sess, req);

    case UFSREQ_GETCWD:
        return do_getcwd(stc, sess, req, resp_data, resp_data_len);

    case UFSREQ_DIROPEN:
    case UFSREQ_LDIROPEN:
    case UFSREQ_DIROPENAT:
        return do_diropen(stc, anchor, sess, req, resp_data, resp_data_len);

    case UFSREQ_DIRREAD:
        return do_dirread(stc, anchor, sess, req, resp_data, resp_data_len);

    case UFSREQ_DIRNAME:
        return do_dirname(stc, anchor, sess, req, resp_data, resp_data_len);

    case UFSREQ_DIRCLOSE:
        return do_dirclose(anchor, sess, req, resp_data, resp_data_len);

    case UFSREQ_STAT:
        return do_stat(stc, sess, req, resp_data, resp_data_len, 0U);

    case UFSREQ_LSTAT:
        return do_stat(stc, sess, req, resp_data, resp_data_len,
                       UFSD_RES_NOFOLLOW);

    case UFSREQ_SYMLINK:
        return ufsd_sym_symlink(stc, sess, req, resp_data, resp_data_len);

    case UFSREQ_READLINK:
        return ufsd_sym_readlink(stc, sess, req, resp_data, resp_data_len);

    case UFSREQ_RENAME:
    case UFSREQ_LINK:
    case UFSREQ_UTIME:
    case UFSREQ_STATFS:
    case UFSREQ_CHMOD:
    case UFSREQ_CHOWN:
        return ufsd_nam_dispatch(anchor, stc, sess, req, resp_data,
                                 resp_data_len);

    default:
        return UFSD_RC_NOTIMPL;
    }
}
