/* LIBUFS.C - UFS API Client Stub Library
**
** AP-1f: Thin layer that replaces local ufs370 filesystem access.
** Every UFS API call is forwarded to the UFSD STC through the UFSD SVC
** (plan-2.0 step C: 238 unless the server was started with another number).
**
** The caller need not be APF-authorized: the SVC routine copies the
** parameter list and the transfer buffer in and out in the caller's own
** storage key, so a program may only name storage it may access itself.
**
** Wire protocol (inline parm area, UFSREQ_MAX_INLINE = 256 bytes):
**   FOPEN   req: [0..3]=mode(unsigned), [4..]=path(NUL-term)
**           rsp: [0..3]=fd(int)
**   FCLOSE  req: [0..3]=fd(int)
**   FREAD   req: [0..3]=fd(int), [4..7]=count(unsigned)
**           rsp: [0..3]=bytes_read(unsigned), [4..]=data
**   FWRITE  req: [0..3]=fd(int), [4..7]=count(unsigned), [8..]=data
**           rsp: [0..3]=bytes_written(unsigned)
**   MKDIR/RMDIR/CHGDIR/REMOVE
**           req: [0..]=path(NUL-terminated)
**   GETCWD  rsp: [0..]=path(NUL-terminated)
**   DIROPEN  req: [0..]=path(NUL-term)
**            rsp: [0..3]=dir_fd(int)
**   LDIROPEN as DIROPEN
**   DIROPENAT/REMOVEAT/RMDIRAT
**            req: [0]=dir_fd(one byte), [1..]=name of one entry, no NUL
**   DIRREAD  req: [0..3]=dir_fd(int)
**            rsp: [0..3]=ino(0=end), [4..7]=filesize, [8..9]=mode, [12..71]=name
**   DIRCLOSE req: [0..3]=dir_fd(int)
**   STAT     req: [0..]=path(NUL-term)
**            rsp: DIRREAD format (98 bytes): ino, filesize, mode, nlink, name, mtime, owner, group
**   RENAME/LINK req: [0..]=old path(NUL-term), then new path(NUL-term)
**   UTIME   req: [0..3]=flags(unsigned), [4..11]=atime, [12..19]=mtime
**                (mtime64_t), [20..]=path(NUL-term)
**   STATFS  req: [0..]=path(NUL-term)
**           rsp: 7 unsigned: bsize, blocks, bfree, files, ffree, namemax,
**                flags
**   SESS_OPEN  rsp: [0..3]=token(unsigned)
**   SESS_CLOSE req: (session token in ufscall.token)
*/

#include "libufs.h"
#include "ufsd.h"
#include <string.h>
#include <stdlib.h>

/* Error code for a request that never got an answer (no server: no SSCT,
** no active anchor, no SVC); the same -1 the path and session calls return
** for it. */
#define LIBUFS_RC_SSI  (-1)

/* What libufs_issue() returns when the request reached the server's side:
** the answer, or a refusal of the routine, is in the UFSCALL. */
#define LIBUFS_TOK  0

/* Forward declarations */
static int libufs_wbuf_flush(UFSFILE *fp);

/* ============================================================
** The transport: find UFSD, issue the SVC
**
** libufs_transport() returns -1 when there is no server to reach -- no SSCT of the
** name UFSD_SSNAME (a UFSD of 1.x registers "UFS1" and is not found, which
** is the clean failure of an old client against a new server and the other
** way round), an anchor of another layout, a server not active, or no SVC
** taken -- and touches nothing.  Otherwise it issues the SVC and returns
** R15: 0 when the server answered (rc in the UFSCALL is the server's), else
** one of the UFSCALL_RC_* refusals of the routine.
**
** On the host the test supplies libufs_transport(): it is the one MVS
** call libufs makes (test/host/tstlibuf.c).
**
** Two fetches of key-0 CSA happen here, in the caller's own key and
** state: the SSCT chain (ssct_find) and the anchor header.  Both are
** readable from problem state; nothing is stored.
** ============================================================ */
#ifdef __MVS__

/* Issue the SVC with R1 = A(parameter list).  The number is not known at
** assembly time, so it rides in R6 and EX ORs its low byte into a stored
** "SVC 0": no storage is modified and the sequence stays RENT-safe.  The
** answer in R15 goes to storage because R15 is clobbered by the routine
** and cannot also be an output operand.  noinline, so the two labels exist
** once. */
static void __attribute__((noinline))
libufs_svc(UFSCALL *call, unsigned svcn, unsigned *out)
{
    __asm__ __volatile__(
        "         LR    1,%1\n"
        "         LR    6,%2\n"
        "         EX    6,UFSCSV0\n"
        "         B     UFSCSVX\n"
        "UFSCSV0  SVC   0\n"
        "UFSCSVX  ST    15,0(,%0)\n"
        :
        : "r"(out), "r"(call), "r"(svcn)
        : "0", "1", "6", "15", "memory");
}

static int
libufs_transport(UFSCALL *call)
{
    SSCT        *ssct;
    UFSD_ANCHOR *a;
    unsigned     svcn;
    unsigned     out;

    ssct = ssct_find(UFSD_SSNAME);
    if (!ssct) return -1;
    a = (UFSD_ANCHOR *)ssct->ssctsuse;
    if (!a || memcmp(a->eye, "UFSDANCR", 8) != 0)         return -1;
    if (a->version != UFSD_ANCHOR_VERSION)                 return -1;
    if (!(a->flags & UFSD_ANCHOR_ACTIVE) || !a->svc_taken) return -1;

    /* The number is read and checked, never trusted into an EX: a
    ** corrupted anchor must not make this issue SVC 13. */
    svcn = a->svc_no;
    if (svcn < 200U || svcn > 255U) return -1;

    out = (unsigned)UFSCALL_RC_DOWN;
    libufs_svc(call, svcn, &out);
    return (int)out;
}

#else
extern int libufs_transport(UFSCALL *call);
#endif

/* ============================================================
** libufs_issue
**
** On entry:  ufscall->func, token, data_len, data[] are filled.
** On return: ufscall->rc, errno_val, data_len, data[] are filled.
**
** The routine reports its own refusals (bad parameter list, no free
** request block, server going away) through R15 and leaves the UFSCALL
** untouched.  A refusal is turned into rc, with no response data, so every
** caller sees it where it already looks.
** ============================================================ */
static int
libufs_issue(UFSCALL *ufscall)
{
    int r;

    r = libufs_transport(ufscall);
    if (r < 0) return r;
    if (r != 0 && ufscall->rc == UFSD_RC_OK) {
        ufscall->rc       = r;
        ufscall->data_len = 0;
    }
    return LIBUFS_TOK;
}

/* Flag a handle as failed.  ferror() reports the code, so it is never 0. */
static void
fp_fail(UFSFILE *fp, int rc)
{
    fp->flags |= LIBUFS_F_ERR;
    fp->error  = (rc != UFSD_RC_OK) ? rc : LIBUFS_RC_SSI;
}

/* An empty request of one function for one session. */
static void
call_init(UFSCALL *call, unsigned func, unsigned token)
{
    memset(call, 0, sizeof(*call));
    memcpy(call->eye, UFSCALL_EYE, 4);
    call->func  = func;
    call->token = token;
}

/* ============================================================
** path_req
**
** Send a function with a single path string parameter.
** Used for MKDIR, RMDIR, CHGDIR, REMOVE.
** A path that does not fit the inline area with its NUL (256 or more
** characters) is refused with UFSD_RC_INVALID before any request is
** built: sending a cut-off path would act on a different one.
** Returns UFSD_RC_* (0 = ok, negative = UFSD not reached).
** ============================================================ */
static int
path_req(unsigned func, unsigned token, const char *path)
{
    UFSCALL  ufscall;
    unsigned pathlen;

    if (!path || path[0] == '\0') return UFSD_RC_INVALID;

    pathlen = strlen(path);
    if (pathlen >= (unsigned)UFSREQ_MAX_INLINE) return UFSD_RC_INVALID;

    call_init(&ufscall, func, token);
    ufscall.data_len = pathlen + 1U;
    memcpy(ufscall.data, path, pathlen + 1U);

    if (libufs_issue(&ufscall) != LIBUFS_TOK) return -1;
    return ufscall.rc;
}

/* ============================================================
** release_req
**
** Hand a server-side resource back on a failure path: SESS_CLOSE
** (handle_len 0) or DIRCLOSE (handle_len 4).  Both session
** and file slots are finite server-side, so dropping one without
** this leaks it until the server restarts.
**
** Best effort by design: the caller is already returning an error
** and has nothing useful to do with a second failure.
** ============================================================ */
static void
release_req(unsigned func, unsigned token,
            unsigned handle, unsigned handle_len)
{
    UFSCALL  ufscall;

    memset(&ufscall, 0, sizeof(ufscall));
    memcpy(ufscall.eye, UFSCALL_EYE, 4);
    ufscall.func     = func;
    ufscall.token    = token;
    if (handle_len == 4U)
        *(unsigned *)ufscall.data = handle;
    ufscall.data_len = handle_len;

    libufs_issue(&ufscall);
}

/* ============================================================
** Session lifecycle
** ============================================================ */

UFS *
ufsnew(void)
{
    UFSCALL  ufscall;
    UFS     *ufs;

    memset(&ufscall, 0, sizeof(ufscall));
    memcpy(ufscall.eye, UFSCALL_EYE, 4);
    ufscall.func     = UFSREQ_SESS_OPEN;
    ufscall.token    = 0;
    ufscall.data_len = 0;

    if (libufs_issue(&ufscall) != LIBUFS_TOK)        return NULL;
    if (ufscall.rc != UFSD_RC_OK)                return NULL;
    if (ufscall.data_len < (unsigned)sizeof(unsigned)) return NULL;

    ufs = (UFS *)calloc(1, sizeof(UFS));
    if (!ufs) {
        /* SESS_OPEN already took one of the server's finite session
        ** slots.  Give it back -- nothing else ever will, the token
        ** only existed in the response we are about to discard. */
        release_req(UFSREQ_SESS_CLOSE, *(unsigned *)ufscall.data, 0U, 0U);
        return NULL;
    }

    memcpy(ufs->eye,      "LIBUFSUFS", 8);
    ufs->token        = *(unsigned *)ufscall.data;
    ufs->create_perm  = 0755U;
    ufs->last_rc      = UFSD_RC_OK;
    memcpy(ufs->cwd.eye,  "LIBCWD  ", 8);
    ufs->cwd.path[0]  = '/';
    ufs->cwd.path[1]  = '\0';

    return ufs;
}

void
ufsfree(UFS **ufs_pp)
{
    UFSCALL  ufscall;
    UFS     *ufs;

    if (!ufs_pp || !*ufs_pp) return;

    ufs = *ufs_pp;
    if (memcmp(ufs->eye, "LIBUFSUFS", 8) != 0) return;

    memset(&ufscall, 0, sizeof(ufscall));
    memcpy(ufscall.eye, UFSCALL_EYE, 4);
    ufscall.func     = UFSREQ_SESS_CLOSE;
    ufscall.token    = ufs->token;
    ufscall.data_len = 0;

    libufs_issue(&ufscall); /* best-effort: ignore R15 */

    ufs->token = 0;
    free(ufs);
    *ufs_pp = NULL;
}

/* ============================================================
** System handle stubs
** ============================================================ */

UFSSYS *
ufs_sys_new(void)
{
    UFSSYS *sys;

    sys = (UFSSYS *)calloc(1, sizeof(UFSSYS));
    if (sys) memcpy(sys->eye, "LIBUFSSY", 8);
    return sys;
}

void
ufs_sys_term(UFSSYS **sys)
{
    if (sys && *sys) {
        free(*sys);
        *sys = NULL;
    }
}

UFSSYS *
ufs_get_sys(UFS *ufs)
{
    if (!ufs) return NULL;
    return ufs->sys;
}

UFSSYS *
ufs_set_sys(UFS *ufs, UFSSYS *sys)
{
    UFSSYS *old;

    if (!ufs) return NULL;
    old      = ufs->sys;
    ufs->sys = sys;
    return old;
}

UFSCWD *
ufs_get_cwd(UFS *ufs)
{
    if (!ufs) return NULL;
    return &ufs->cwd;
}

UFSCWD *
ufs_set_cwd(UFS *ufs, UFSCWD *cwd)
{
    if (!ufs || !cwd) return NULL;
    memcpy(ufs->cwd.path, cwd->path, sizeof(ufs->cwd.path));
    ufs->cwd.path[sizeof(ufs->cwd.path) - 1] = '\0';
    return &ufs->cwd;
}

void *
ufs_get_acee(UFS *ufs)
{
    if (!ufs) return NULL;
    return ufs->acee;
}

void *
ufs_set_acee(UFS *ufs, void *acee)
{
    void *old;

    if (!ufs) return NULL;
    old      = ufs->acee;
    ufs->acee = acee;
    return old;
}

UINT32
ufs_get_create_perm(UFS *ufs)
{
    if (!ufs) return 0755U;
    return ufs->create_perm;
}

UINT32
ufs_set_create_perm(UFS *ufs, UINT32 perm)
{
    UINT32 old;

    if (!ufs) return 0U;
    old = ufs->create_perm;

    /* Handing back the value the handle started with, while the handle still
    ** runs on that start, is the restore of a caller that set and restores
    ** ("to put the default back"): the handle goes back to creating with the
    ** defaults instead of sending 0755 with every create. */
    if ((ufs->flags & LIBUFS_U_PERMDEF) && perm == 0755U) {
        ufs->create_perm = 0755U;
        ufs->flags      &= ~(LIBUFS_U_PERM | LIBUFS_U_PERMDEF);
        return old;
    }

    if (!(ufs->flags & LIBUFS_U_PERM))
        ufs->flags |= LIBUFS_U_PERMDEF;
    ufs->create_perm = perm;
    ufs->flags      |= LIBUFS_U_PERM;
    return old;
}

/* ============================================================
** Signon / signoff  (Phase 1 stubs)
** ============================================================ */

int
ufs_signon(UFS *ufs, const char *userid, const char *password,
           const char *group)
{
    (void)ufs;
    (void)userid;
    (void)password;
    (void)group;
    return 0;   /* always succeed */
}

void
ufs_signoff(UFS *ufs)
{
    (void)ufs;
}

/* ============================================================
** ufs_setuser
**
** Tell UFSD to change the session owner userid and group.
** This allows a shared session (e.g. HTTPD STC) to assume a
** per-user identity for permission checks on owner-restricted
** mount points.
**
** UFSD maps the user id to uid, gid and supplementary gids through
** /etc/passwd and /etc/group.  The group name is kept as given and does
** not change the gid.  If group is NULL or "", the session has no group
** name: UFSD keeps no group names and looks none up, so ufs_getuser
** returns it empty.  Only an authorized caller may: any other gets
** UFSD_RC_PERM (#288).
**
** Wire: data[0..8]  = userid (8 chars + NUL)
**       data[9..17] = group  (8 chars + NUL, or all-zero = no name)
** Returns UFSD_RC_* (0 = ok).
** ============================================================ */
int
ufs_setuser(UFS *ufs, const char *userid, const char *group)
{
    UFSCALL  ufscall;
    unsigned len;

    if (!ufs || !userid) return UFSD_RC_INVALID;

    memset(&ufscall, 0, sizeof(ufscall));
    memcpy(ufscall.eye, UFSCALL_EYE, 4);
    ufscall.func     = UFSREQ_SETUSER;
    ufscall.token    = ufs->token;

    /* data[0..8]: userid (max 8 chars + NUL) */
    len = strlen(userid);
    if (len > 8U) len = 8U;
    memcpy(ufscall.data, userid, len);
    ufscall.data[len] = '\0';

    /* data[9..17]: group (max 8 chars + NUL, or zero = no name) */
    if (group && group[0]) {
        len = strlen(group);
        if (len > 8U) len = 8U;
        memcpy(ufscall.data + 9, group, len);
        ufscall.data[9 + len] = '\0';
    }
    ufscall.data_len = 18U;

    if (libufs_issue(&ufscall) != LIBUFS_TOK) return -1;
    ufs->last_rc = ufscall.rc;
    return ufscall.rc;
}

/* ============================================================
** ufs_setids
**
** SETUSER with the numbers: the user id and group names as for
** ufs_setuser, then uid, gid and n supplementary gids (at most
** UFS_MAXGROUPS).  Authorized callers only (UFSD_RC_PERM otherwise).
**
** Wire: data[0..17]  as ufs_setuser
**       data[18..21] uid, data[22..25] gid
**       data[26..27] n, data[28..29] zero, data[30..]  n gids
** ============================================================ */
int
ufs_setids(UFS *ufs, const char *userid, const char *group,
           unsigned uid, unsigned gid, const unsigned *groups,
           unsigned ngroups)
{
    UFSCALL        ufscall;
    unsigned       len;
    unsigned short n = (unsigned short)ngroups;

    if (!ufs || !userid || ngroups > UFS_MAXGROUPS
        || (ngroups > 0U && !groups))
        return UFSD_RC_INVALID;

    memset(&ufscall, 0, sizeof(ufscall));
    memcpy(ufscall.eye, UFSCALL_EYE, 4);
    ufscall.func     = UFSREQ_SETUSER;
    ufscall.token    = ufs->token;

    len = strlen(userid);
    if (len > 8U) len = 8U;
    memcpy(ufscall.data, userid, len);
    if (group && group[0]) {
        len = strlen(group);
        if (len > 8U) len = 8U;
        memcpy(ufscall.data + 9, group, len);
    }
    memcpy(ufscall.data + 18, &uid, sizeof uid);
    memcpy(ufscall.data + 22, &gid, sizeof gid);
    memcpy(ufscall.data + 26, &n, sizeof n);
    if (ngroups > 0U) memcpy(ufscall.data + 30, groups, ngroups * 4U);
    ufscall.data_len = 30U + 4U * ngroups;

    if (libufs_issue(&ufscall) != LIBUFS_TOK) return -1;
    ufs->last_rc = ufscall.rc;
    return ufscall.rc;
}

/* ============================================================
** ufs_getuser
**
** The identity of this session (UFSREQ_GETUSER, UFSD_GETUSER_RLEN bytes).
** Returns UFSD_RC_* (0 = ok), -1 when UFSD could not be reached.
** ============================================================ */
int
ufs_getuser(UFS *ufs, UFS_USER *out)
{
    UFSCALL        ufscall;
    unsigned char  n, src;

    if (!ufs || !out) return UFSD_RC_INVALID;

    memset(&ufscall, 0, sizeof(ufscall));
    memcpy(ufscall.eye, UFSCALL_EYE, 4);
    ufscall.func     = UFSREQ_GETUSER;
    ufscall.token    = ufs->token;
    ufscall.data_len = 0;

    if (libufs_issue(&ufscall) != LIBUFS_TOK) return -1;
    ufs->last_rc = ufscall.rc;
    if (ufscall.rc != UFSD_RC_OK) return ufscall.rc;
    if (ufscall.data_len < UFSD_GETUSER_RLEN) return UFSD_RC_INVALID;

    memset(out, 0, sizeof *out);
    memcpy(&out->uid, ufscall.data, 4);
    memcpy(&out->gid, ufscall.data + 4, 4);
    n   = (unsigned char)ufscall.data[72];
    src = (unsigned char)ufscall.data[73];
    out->ngroups = (n > UFS_MAXGROUPS) ? UFS_MAXGROUPS : n;
    out->source  = src;
    memcpy(out->groups, ufscall.data + 8, sizeof out->groups);
    memcpy(out->owner, ufscall.data + 74, 9);
    out->owner[8] = '\0';
    memcpy(out->group, ufscall.data + 83, 9);
    out->group[8] = '\0';
    return UFSD_RC_OK;
}

/* ============================================================
** ufs_last_rc
**
** Return the UFSD_RC_* code from the last failed operation.
** ============================================================ */
int
ufs_last_rc(UFS *ufs)
{
    if (!ufs) return -1;
    return ufs->last_rc;
}

/* ============================================================
** Directory operations
** ============================================================ */

int
ufs_chgdir(UFS *ufs, const char *path)
{
    int      rc;
    unsigned pathlen;

    if (!ufs) return -1;

    rc = path_req(UFSREQ_CHGDIR, ufs->token, path);
    ufs->last_rc = rc;
    if (rc == UFSD_RC_OK) {
        /* Mirror the new cwd in the local UFS handle */
        pathlen = strlen(path);
        if (pathlen >= sizeof(ufs->cwd.path))
            pathlen = sizeof(ufs->cwd.path) - 1U;
        memcpy(ufs->cwd.path, path, pathlen);
        ufs->cwd.path[pathlen] = '\0';
    }
    return rc;
}

int
ufs_mkdir(UFS *ufs, const char *path)
{
    UFSCALL  ufscall;
    unsigned pathlen;
    unsigned perm;
    int      rc;

    if (!ufs) return -1;
    if (!(ufs->flags & LIBUFS_U_PERM)) {
        rc = path_req(UFSREQ_MKDIR, ufs->token, path);
        ufs->last_rc = rc;
        return rc;
    }

    /* The permission bits the program set go behind the NUL of the path. */
    if (!path || path[0] == '\0') {
        ufs->last_rc = UFSD_RC_INVALID;
        return UFSD_RC_INVALID;
    }
    pathlen = strlen(path);
    if (pathlen + 1U + (unsigned)sizeof perm > (unsigned)UFSREQ_MAX_INLINE) {
        ufs->last_rc = UFSD_RC_INVALID;
        return UFSD_RC_INVALID;
    }
    perm = ufs->create_perm & 07777U;

    memset(&ufscall, 0, sizeof(ufscall));
    memcpy(ufscall.eye, UFSCALL_EYE, 4);
    ufscall.func     = UFSREQ_MKDIR;
    ufscall.token    = ufs->token;
    ufscall.data_len = pathlen + 1U + (unsigned)sizeof perm;
    memcpy(ufscall.data, path, pathlen + 1U);
    memcpy(ufscall.data + pathlen + 1U, &perm, sizeof perm);

    rc = (libufs_issue(&ufscall) != LIBUFS_TOK) ? -1 : ufscall.rc;
    ufs->last_rc = rc;
    return rc;
}

int
ufs_rmdir(UFS *ufs, const char *path)
{
    int rc;
    if (!ufs) return -1;
    rc = path_req(UFSREQ_RMDIR, ufs->token, path);
    ufs->last_rc = rc;
    return rc;
}

int
ufs_remove(UFS *ufs, const char *path)
{
    int rc;
    if (!ufs) return -1;
    rc = path_req(UFSREQ_REMOVE, ufs->token, path);
    ufs->last_rc = rc;
    return rc;
}

/* ============================================================
** Names, times and filesystem totals
** ============================================================ */

/* One request that carries two paths, back to back.  Both must be non-empty
** and, with their two NULs, fit the inline area: a cut-off path would act on
** a different one. */
static int
two_path_req(UFS *ufs, unsigned func, const char *oldpath,
             const char *newpath)
{
    UFSCALL  ufscall;
    unsigned oldlen;
    unsigned newlen;
    int      rc;

    if (!ufs) return -1;

    if (!oldpath || oldpath[0] == '\0' || !newpath || newpath[0] == '\0') {
        ufs->last_rc = UFSD_RC_INVALID;
        return UFSD_RC_INVALID;
    }
    oldlen = strlen(oldpath);
    newlen = strlen(newpath);
    if (oldlen + newlen + 2U > (unsigned)UFSREQ_MAX_INLINE) {
        ufs->last_rc = UFSD_RC_INVALID;
        return UFSD_RC_INVALID;
    }

    memset(&ufscall, 0, sizeof(ufscall));
    memcpy(ufscall.eye, UFSCALL_EYE, 4);
    ufscall.func     = func;
    ufscall.token    = ufs->token;
    ufscall.data_len = oldlen + newlen + 2U;
    memcpy(ufscall.data, oldpath, oldlen + 1U);
    memcpy(ufscall.data + oldlen + 1U, newpath, newlen + 1U);

    rc = (libufs_issue(&ufscall) != LIBUFS_TOK) ? -1 : ufscall.rc;
    ufs->last_rc = rc;
    return rc;
}

int
ufs_rename(UFS *ufs, const char *oldpath, const char *newpath)
{
    return two_path_req(ufs, UFSREQ_RENAME, oldpath, newpath);
}

int
ufs_link(UFS *ufs, const char *oldpath, const char *newpath)
{
    return two_path_req(ufs, UFSREQ_LINK, oldpath, newpath);
}

int
ufs_utime(UFS *ufs, const char *path, const mtime64_t *atime,
          const mtime64_t *mtime)
{
    UFSCALL  ufscall;
    unsigned pathlen;
    unsigned flags;
    int      rc;

    if (!ufs) return -1;

    if (!path || path[0] == '\0') {
        ufs->last_rc = UFSD_RC_INVALID;
        return UFSD_RC_INVALID;
    }
    pathlen = strlen(path);
    if (UFSD_UTIME_PATH + pathlen + 1U > (unsigned)UFSREQ_MAX_INLINE) {
        ufs->last_rc = UFSD_RC_INVALID;
        return UFSD_RC_INVALID;
    }

    flags = 0;
    memset(&ufscall, 0, sizeof(ufscall));
    memcpy(ufscall.eye, UFSCALL_EYE, 4);
    ufscall.func  = UFSREQ_UTIME;
    ufscall.token = ufs->token;
    if (atime != NULL) {
        flags |= UFSD_UTIME_ATIME;
        memcpy(ufscall.data + 4, atime, 8);
    }
    if (mtime != NULL) {
        flags |= UFSD_UTIME_MTIME;
        memcpy(ufscall.data + 12, mtime, 8);
    }
    memcpy(ufscall.data, &flags, sizeof(flags));
    memcpy(ufscall.data + UFSD_UTIME_PATH, path, pathlen + 1U);
    ufscall.data_len = UFSD_UTIME_PATH + pathlen + 1U;

    rc = (libufs_issue(&ufscall) != LIBUFS_TOK) ? -1 : ufscall.rc;
    ufs->last_rc = rc;
    return rc;
}

/* CHMOD: [0..3] permission bits, [4..] path.  CHOWN: [0..3] uid, [4..7] gid,
** [8..] path; UFS_NOID leaves one alone. */
static int
id_req(UFS *ufs, unsigned func, const unsigned *words, unsigned nwords,
       const char *path)
{
    UFSCALL  ufscall;
    unsigned pathlen;
    unsigned off = nwords * (unsigned)sizeof(unsigned);
    int      rc;

    if (!ufs) return -1;

    if (!path || path[0] == '\0') {
        ufs->last_rc = UFSD_RC_INVALID;
        return UFSD_RC_INVALID;
    }
    pathlen = strlen(path);
    if (off + pathlen + 1U > (unsigned)UFSREQ_MAX_INLINE) {
        ufs->last_rc = UFSD_RC_INVALID;
        return UFSD_RC_INVALID;
    }

    memset(&ufscall, 0, sizeof(ufscall));
    memcpy(ufscall.eye, UFSCALL_EYE, 4);
    ufscall.func     = func;
    ufscall.token    = ufs->token;
    memcpy(ufscall.data, words, off);
    memcpy(ufscall.data + off, path, pathlen + 1U);
    ufscall.data_len = off + pathlen + 1U;

    rc = (libufs_issue(&ufscall) != LIBUFS_TOK) ? -1 : ufscall.rc;
    ufs->last_rc = rc;
    return rc;
}

int
ufs_chmod(UFS *ufs, const char *path, UINT32 mode)
{
    unsigned w[1];

    w[0] = (unsigned)mode;
    return id_req(ufs, UFSREQ_CHMOD, w, 1U, path);
}

int
ufs_chown(UFS *ufs, const char *path, UINT32 uid, UINT32 gid)
{
    unsigned w[2];

    w[0] = (unsigned)uid;
    w[1] = (unsigned)gid;
    return id_req(ufs, UFSREQ_CHOWN, w, 2U, path);
}

int
ufs_statfs(UFS *ufs, const char *path, UFSSTATFS *out)
{
    UFSCALL  ufscall;
    unsigned pathlen;
    unsigned v[7];

    if (!ufs) return -1;

    if (!path || path[0] == '\0' || !out) {
        ufs->last_rc = UFSD_RC_INVALID;
        return UFSD_RC_INVALID;
    }
    pathlen = strlen(path);
    if (pathlen >= (unsigned)UFSREQ_MAX_INLINE) {
        ufs->last_rc = UFSD_RC_INVALID;
        return UFSD_RC_INVALID;
    }

    memset(&ufscall, 0, sizeof(ufscall));
    memcpy(ufscall.eye, UFSCALL_EYE, 4);
    ufscall.func     = UFSREQ_STATFS;
    ufscall.token    = ufs->token;
    ufscall.data_len = pathlen + 1U;
    memcpy(ufscall.data, path, pathlen + 1U);

    if (libufs_issue(&ufscall) != LIBUFS_TOK) {
        ufs->last_rc = -1;
        return -1;
    }
    if (ufscall.rc != UFSD_RC_OK) {
        ufs->last_rc = ufscall.rc;
        return ufscall.rc;
    }
    if (ufscall.data_len < UFSD_STATFS_RLEN) {
        ufs->last_rc = UFSD_RC_INVALID;
        return UFSD_RC_INVALID;
    }

    memcpy(v, ufscall.data, sizeof(v));
    out->bsize   = v[0];
    out->blocks  = v[1];
    out->bfree   = v[2];
    out->files   = v[3];
    out->ffree   = v[4];
    out->namemax = v[5];
    out->flags   = v[6];

    ufs->last_rc = UFSD_RC_OK;
    return UFSD_RC_OK;
}

/* ============================================================
** Directory listing (AP-1f)
**
** ufs_diropen reads the whole directory and keeps it sorted.  What it keeps
** of an entry is LIBUFS_DIRCENT (libufs.h), 44 bytes (a UFSDLIST would be 312 now that a name
** may have 255 characters), and the names go one after another into one
** buffer, so a directory of short names costs less than it did with 112
** bytes an entry.  ufs_dirread builds the UFSDLIST of the entry it hands out.
** ============================================================ */

/* strcmp-style comparator for qsort: sort by name, "." and ".." first */
static int
dirlist_cmp(const void *a, const void *b)
{
    const char *na = ((const LIBUFS_DIRCENT *)a)->name.ptr;
    const char *nb = ((const LIBUFS_DIRCENT *)b)->name.ptr;
    int da;
    int db;

    /* "." and ".." always sort first */
    da = (na[0] == '.' && (na[1] == '\0' ||
          (na[1] == '.' && na[2] == '\0')));
    db = (nb[0] == '.' && (nb[1] == '\0' ||
          (nb[1] == '.' && nb[2] == '\0')));
    if (da != db) return db - da;  /* dot entries first */

    /* Among the dot entries, strcmp puts "." before "..". */
    return strcmp(na, nb);
}

/* ============================================================
** diropen_fail
**
** Roll back a half-built directory descriptor: close the server
** handle, free whatever was allocated locally, and record why via
** ufs_last_rc -- ftpd's LIST handler reports from it, so leaving
** it at the value of some earlier call would name the wrong error.
**
** Always returns NULL so callers can "return diropen_fail(...)".
** ddesc, entries and names may be NULL.
** ============================================================ */
static UFSDDESC *
diropen_fail(UFS *ufs, UFSDDESC *ddesc, void *entries, char *names,
             unsigned fd)
{
    release_req(UFSREQ_DIRCLOSE, ufs->token, fd, 4U);
    if (entries) free(entries);
    if (names)   free(names);
    if (ddesc)   free(ddesc);
    ufs->last_rc = UFSD_RC_IO;
    return NULL;
}

/* ============================================================
** mode_attr
**
** "drwxrwxrwx" style attribute string from an inode mode.  The first
** character is the type: d directory, l symbolic link, - anything else.
** ============================================================ */
static void
mode_attr(unsigned short mode, char *attr)
{
    const char *perms = "rwxrwxrwx";
    int         k;

    switch (mode & 0xF000U) {
    case 0x4000U: attr[0] = 'd'; break;
    case 0xA000U: attr[0] = 'l'; break;
    default:      attr[0] = '-'; break;
    }
    for (k = 0; k < 9; k++)
        attr[1 + k] = (mode & (1 << (8 - k))) ? perms[k] : '-';
    attr[10] = '\0';
}

/* The whole name of the entry DIRREAD cut: a second request with the
** position DIRREAD gave.  name is UFS_FNAME_MAX + 1 bytes. */
static int
dirname_long(UFSDDESC *ddesc, unsigned pos, char *name)
{
    UFSCALL ufscall;

    memset(&ufscall, 0, sizeof(ufscall));
    memcpy(ufscall.eye, UFSCALL_EYE, 4);
    ufscall.func                   = UFSREQ_DIRNAME;
    ufscall.token                  = ddesc->token;
    *(unsigned *)ufscall.data      = ddesc->rec;
    *(unsigned *)(ufscall.data + 4) = pos;
    ufscall.data_len               = 8U;

    if (libufs_issue(&ufscall) != LIBUFS_TOK)    return -1;
    if (ufscall.rc != UFSD_RC_OK)            return -1;
    if (ufscall.data_len < 2U || ufscall.data_len > UFS_FNAME_MAX + 1U
        || ufscall.data[ufscall.data_len - 1U] != '\0')
        return -1;
    memcpy(name, ufscall.data, ufscall.data_len);
    return 0;
}

/* Read one raw DIRREAD entry from the server into *out and its name into
** name (UFS_FNAME_MAX + 1 bytes).  0: end of directory, 1: an entry, -1: the
** read failed. */
static int
dirread_one(UFSDDESC *ddesc, LIBUFS_DIRCENT *out, char *name)
{
    UFSCALL        ufscall;
    unsigned       ino;

    memset(&ufscall, 0, sizeof(ufscall));
    memcpy(ufscall.eye, UFSCALL_EYE, 4);
    ufscall.func              = UFSREQ_DIRREAD;
    ufscall.token             = ddesc->token;
    *(unsigned *)ufscall.data = ddesc->rec;
    ufscall.data_len          = 4U;

    if (libufs_issue(&ufscall) != LIBUFS_TOK)    return -1;
    if (ufscall.rc != UFSD_RC_OK)            return -1;
    if (ufscall.data_len < 4U)               return -1;

    ino = *(unsigned *)ufscall.data;
    if (ino == 0) return 0;  /* end of directory */

    memset(out, 0, sizeof(*out));
    out->inode_number = ino;
    out->filesize     = *(unsigned *)(ufscall.data + 4);
    out->mode         = *(unsigned short *)(ufscall.data + 8);

    memcpy(name, ufscall.data + 12, 59);
    name[59] = '\0';

    if (ufscall.data_len >= 80U) {
        out->nlink = *(unsigned short *)(ufscall.data + 10);
        memcpy(&out->mtime, ufscall.data + 72, 8);
    }
    if (ufscall.data_len >= UFSD_DIRREAD_RLEN) {
        memcpy(out->owner, ufscall.data + 80, 9);
        out->owner[8] = '\0';
        memcpy(out->group, ufscall.data + 89, 9);
        out->group[8] = '\0';
    }
    /* A name over 59 characters came cut; the position tells where to ask
    ** for the rest.  If that fails the entry is not shown cut: the listing
    ** fails (the caller sees NULL), as for any other failed read. */
    if (ufscall.data_len >= UFSD_DIRREAD_RLEN_LONG) {
        unsigned pos;

        memcpy(&pos, ufscall.data + UFSD_DIRREAD_RLEN, sizeof pos);
        if (dirname_long(ddesc, pos, name) != 0) return -1;
    }

    return 1;  /* got an entry */
}

/* ============================================================
** dir_load
**
** Send the request that opens a directory (DIROPEN, LDIROPEN, DIROPENAT, all
** answered alike), read all entries and sort them.
** ============================================================ */
static UFSDDESC *
dir_load(UFS *ufs, UFSCALL *call)
{
    UFSDDESC *ddesc;
    LIBUFS_DIRCENT  *entries;
    char     *names;
    char      name[UFS_FNAME_MAX + 1];
    LIBUFS_DIRCENT   entry;
    unsigned  cap;
    unsigned  n;
    unsigned  ncap;
    unsigned  nlen;
    unsigned  used;
    int       fd;
    int       rc;

    if (libufs_issue(call) != LIBUFS_TOK) {
        ufs->last_rc = -1;
        return NULL;
    }
    if (call->rc != UFSD_RC_OK) {
        ufs->last_rc = call->rc;      /* UFSD_RC_EACCES: not a directory to list */
        return NULL;
    }
    if (call->data_len < sizeof(int))      return NULL;

    fd = *(int *)call->data;
    if (fd < 0) return NULL;

    ddesc = (UFSDDESC *)calloc(1, sizeof(UFSDDESC));
    if (!ddesc)
        return diropen_fail(ufs, NULL, NULL, NULL, (unsigned)fd);

    memcpy(ddesc->eye, "LIBUFSDD", 8);
    ddesc->token = ufs->token;
    ddesc->rec   = (unsigned)fd;

    /* Read all entries and sort them */
    cap     = 32;
    n       = 0;
    ncap    = 512;
    used    = 0;
    entries = (LIBUFS_DIRCENT *)malloc(cap * sizeof(LIBUFS_DIRCENT));
    names   = (char *)malloc(ncap);
    if (!entries || !names)
        return diropen_fail(ufs, ddesc, entries, names, (unsigned)fd);

    for (;;) {
        /* dirread_one separates the two: 0 is end of directory, a
        ** negative rc is a failed read.  Stopping on both would hand
        ** back a partial directory that looks complete. */
        rc = dirread_one(ddesc, &entry, name);
        if (rc == 0) break;
        if (rc < 0)
            return diropen_fail(ufs, ddesc, entries, names, (unsigned)fd);

        if (n >= cap) {
            LIBUFS_DIRCENT *tmp;
            cap *= 2;
            tmp = (LIBUFS_DIRCENT *)realloc(entries, cap * sizeof(LIBUFS_DIRCENT));
            if (!tmp)
                return diropen_fail(ufs, ddesc, entries, names, (unsigned)fd);
            entries = tmp;
        }
        /* The name is NUL-terminated inside name[]; count it by hand so
        ** that the copy below is visibly bounded by UFS_FNAME_MAX + 1. */
        for (nlen = 0; nlen <= (unsigned)UFS_FNAME_MAX; nlen++)
            if (name[nlen] == '\0') break;
        if (nlen > (unsigned)UFS_FNAME_MAX)
            return diropen_fail(ufs, ddesc, entries, names, (unsigned)fd);
        nlen++;
        if (used + nlen > ncap) {
            char *tmp;
            while (used + nlen > ncap) ncap *= 2;
            tmp = (char *)realloc(names, ncap);
            if (!tmp)
                return diropen_fail(ufs, ddesc, entries, names, (unsigned)fd);
            names = tmp;
        }
        memcpy(names + used, name, nlen);
        entry.name.off = used;
        used += nlen;
        entries[n++] = entry;
    }

    /* The pool does not move any more: offsets become pointers. */
    for (cap = 0; cap < n; cap++)
        entries[cap].name.ptr = names + entries[cap].name.off;
    if (n > 0) qsort(entries, n, sizeof(LIBUFS_DIRCENT), dirlist_cmp);

    ddesc->entries  = entries;
    ddesc->names    = names;
    ddesc->nentries = n;
    ddesc->cur      = 0;

    return ddesc;
}

/* DIROPEN and LDIROPEN: the request carries the path with its NUL. */
static UFSDDESC *
diropen_path(UFS *ufs, unsigned func, const char *path)
{
    UFSCALL  ufscall;
    unsigned pathlen;

    if (!ufs || !path) return NULL;

    pathlen = strlen(path);
    if (pathlen >= (unsigned)UFSREQ_MAX_INLINE) {
        /* ufs_diropen has never set last_rc here, and keeps that */
        if (func != UFSREQ_DIROPEN) ufs->last_rc = UFSD_RC_INVALID;
        return NULL;
    }

    call_init(&ufscall, func, ufs->token);
    ufscall.data_len = pathlen + 1U;
    memcpy(ufscall.data, path, pathlen + 1U);

    return dir_load(ufs, &ufscall);
}

UFSDDESC *
ufs_diropen(UFS *ufs, const char *path, const char *pattern)
{
    (void)pattern;  /* Phase 1: no pattern matching */

    return diropen_path(ufs, UFSREQ_DIROPEN, path);
}

UFSDDESC *
ufs_ldiropen(UFS *ufs, const char *path)
{
    return diropen_path(ufs, UFSREQ_LDIROPEN, path);
}

/* ============================================================
** Directory-relative calls
**
** One entry of an open directory: the request carries the directory fd and
** the name, without a NUL, so that a name of 255 characters fits.
** ============================================================ */

/* Build such a request.  The fd means something in the session that opened
** the directory only: with another session's handle it would name another
** directory, so that is refused here. */
static int
at_call(UFSCALL *call, unsigned func, const UFS *ufs, const UFSDDESC *dir,
        const char *name)
{
    unsigned len;

    if (!dir || !name || memcmp(dir->eye, "LIBUFSDD", 8) != 0)
        return UFSD_RC_INVALID;
    if (dir->token != ufs->token) return UFSD_RC_BADFD;

    len = strlen(name);
    if (len > (unsigned)UFS_FNAME_MAX) return UFSD_RC_NAMETOOLONG;
    if (len == 0U || strchr(name, '/') != NULL || ufsd_is_dot(name))
        return UFSD_RC_INVALID;

    call_init(call, func, ufs->token);
    call->data[0]  = (char)dir->rec;
    memcpy(call->data + 1, name, len);
    call->data_len = len + 1U;
    return UFSD_RC_OK;
}

UFSDDESC *
ufs_diropenat(UFS *ufs, const UFSDDESC *dir, const char *name)
{
    UFSCALL ufscall;
    int     rc;

    if (!ufs) return NULL;

    rc = at_call(&ufscall, UFSREQ_DIROPENAT, ufs, dir, name);
    if (rc != UFSD_RC_OK) {
        ufs->last_rc = rc;
        return NULL;
    }
    return dir_load(ufs, &ufscall);
}

/* REMOVEAT and RMDIRAT: nothing but the return code comes back. */
static int
at_req(unsigned func, UFS *ufs, const UFSDDESC *dir, const char *name)
{
    UFSCALL ufscall;
    int     rc;

    if (!ufs) return -1;

    rc = at_call(&ufscall, func, ufs, dir, name);
    if (rc == UFSD_RC_OK)
        rc = (libufs_issue(&ufscall) != LIBUFS_TOK) ? -1 : ufscall.rc;
    ufs->last_rc = rc;
    return rc;
}

int
ufs_removeat(UFS *ufs, const UFSDDESC *dir, const char *name)
{
    return at_req(UFSREQ_REMOVEAT, ufs, dir, name);
}

int
ufs_rmdirat(UFS *ufs, const UFSDDESC *dir, const char *name)
{
    return at_req(UFSREQ_RMDIRAT, ufs, dir, name);
}

UFSDLIST *
ufs_dirread(UFSDDESC *ddesc)
{
    const LIBUFS_DIRCENT *e;
    UFSDLIST      *r;

    if (!ddesc) return NULL;
    if (memcmp(ddesc->eye, "LIBUFSDD", 8) != 0) return NULL;
    if (!ddesc->entries || ddesc->cur >= ddesc->nentries) return NULL;

    e = (const LIBUFS_DIRCENT *)ddesc->entries + ddesc->cur++;
    r = &ddesc->result;
    memset(r, 0, sizeof *r);
    r->inode_number = e->inode_number;
    r->filesize     = e->filesize;
    strcpy(r->name, e->name.ptr);
    mode_attr(e->mode, r->attr);
    memcpy(r->owner, e->owner, sizeof r->owner);
    memcpy(r->group, e->group, sizeof r->group);
    r->nlink = e->nlink;
    r->mtime = e->mtime;
    return r;
}

void
ufs_dirclose(UFSDDESC **pddesc)
{
    UFSCALL   ufscall;
    UFSDDESC *ddesc;

    if (!pddesc || !*pddesc) return;

    ddesc = *pddesc;
    if (memcmp(ddesc->eye, "LIBUFSDD", 8) != 0) return;

    memset(&ufscall, 0, sizeof(ufscall));
    memcpy(ufscall.eye, UFSCALL_EYE, 4);
    ufscall.func              = UFSREQ_DIRCLOSE;
    ufscall.token             = ddesc->token;
    *(unsigned *)ufscall.data = ddesc->rec;
    ufscall.data_len          = 4U;

    libufs_issue(&ufscall);  /* best-effort */

    if (ddesc->entries) free(ddesc->entries);
    if (ddesc->names)   free(ddesc->names);
    free(ddesc);
    *pddesc = NULL;
}

/* ============================================================
** Stat (metadata lookup without open)
** ============================================================ */

/* The server cut the name of the entry a STAT answered for: it is a name of
** a format 2 directory, over 59 characters.  It is the last component of the
** path that was asked for (a link followed on the way is not looked at: the
** name of what the link names is the one case this gets wrong). */
static void
stat_longname(const char *path, char *name)
{
    const char *base = path;
    const char *p;
    unsigned    n;

    for (p = path; *p; p++)
        if (*p == '/' && p[1] != '\0' && p[1] != '/') base = p + 1;
    n = 0;
    while (base[n] && base[n] != '/') n++;
    if (n > UFS_FNAME_MAX) n = UFS_FNAME_MAX;
    memcpy(name, base, n);
    name[n] = '\0';
}

/* STAT and LSTAT differ only in the function code. */
static int
stat_req(unsigned func, UFS *ufs, const char *path, UFSDLIST *out)
{
    UFSCALL        ufscall;
    unsigned       pathlen;
    unsigned short mode;

    if (!ufs || !path || !out) return UFSD_RC_INVALID;

    pathlen = strlen(path);
    if (pathlen == 0 || pathlen >= (unsigned)UFSREQ_MAX_INLINE)
        return UFSD_RC_INVALID;

    memset(&ufscall, 0, sizeof(ufscall));
    memcpy(ufscall.eye, UFSCALL_EYE, 4);
    ufscall.func     = func;
    ufscall.token    = ufs->token;
    ufscall.data_len = pathlen + 1U;
    memcpy(ufscall.data, path, pathlen + 1U);

    if (libufs_issue(&ufscall) != LIBUFS_TOK) {
        ufs->last_rc = -1;
        return -1;
    }
    if (ufscall.rc != UFSD_RC_OK) {
        ufs->last_rc = ufscall.rc;
        return ufscall.rc;
    }
    if (ufscall.data_len < UFSD_DIRREAD_RLEN) {
        ufs->last_rc = UFSD_RC_INVALID;
        return UFSD_RC_INVALID;
    }

    memset(out, 0, sizeof(*out));
    out->inode_number = *(unsigned *)ufscall.data;
    out->filesize     = *(unsigned *)(ufscall.data + 4);

    mode = *(unsigned short *)(ufscall.data + 8);
    mode_attr(mode, out->attr);

    out->nlink = *(unsigned short *)(ufscall.data + 10);

    memcpy(out->name, ufscall.data + 12, 59);
    out->name[59] = '\0';
    if (ufscall.data_len >= UFSD_DIRREAD_RLEN_LONG) {
        unsigned token;

        memcpy(&token, ufscall.data + UFSD_DIRREAD_RLEN, sizeof token);
        if (token == UFSD_STAT_NOTOKEN) stat_longname(path, out->name);
    }

    memcpy(&out->mtime, ufscall.data + 72, 8);

    memcpy(out->owner, ufscall.data + 80, 9);
    out->owner[8] = '\0';
    memcpy(out->group, ufscall.data + 89, 9);
    out->group[8] = '\0';

    ufs->last_rc = UFSD_RC_OK;
    return UFSD_RC_OK;
}

int
ufs_stat(UFS *ufs, const char *path, UFSDLIST *out)
{
    return stat_req(UFSREQ_STAT, ufs, path, out);
}

/* ufs_stat() that does not follow a symbolic link in the last component:
** it describes the link itself (attr[0] is 'l'). */
int
ufs_lstat(UFS *ufs, const char *path, UFSDLIST *out)
{
    return stat_req(UFSREQ_LSTAT, ufs, path, out);
}

/* ============================================================
** Symbolic links
** ============================================================ */

/* Create the symbolic link `path` whose content is `target`.  The target is
** stored as given and is not looked at.  Target and path travel together in
** the inline area, each with its NUL, so together they take 254 characters
** at most; a longer pair is refused with UFSD_RC_INVALID before it is sent. */
int
ufs_symlink(UFS *ufs, const char *target, const char *path)
{
    UFSCALL  ufscall;
    unsigned tlen;
    unsigned plen;

    if (!ufs) return -1;
    if (!target || target[0] == '\0' || !path || path[0] == '\0') {
        ufs->last_rc = UFSD_RC_INVALID;
        return UFSD_RC_INVALID;
    }

    tlen = strlen(target);
    plen = strlen(path);
    if (tlen + 1U + plen + 1U > (unsigned)UFSREQ_MAX_INLINE) {
        ufs->last_rc = UFSD_RC_INVALID;
        return UFSD_RC_INVALID;
    }

    memset(&ufscall, 0, sizeof(ufscall));
    memcpy(ufscall.eye, UFSCALL_EYE, 4);
    ufscall.func     = UFSREQ_SYMLINK;
    ufscall.token    = ufs->token;
    ufscall.data_len = tlen + 1U + plen + 1U;
    memcpy(ufscall.data, target, tlen + 1U);
    memcpy(ufscall.data + tlen + 1U, path, plen + 1U);

    if (libufs_issue(&ufscall) != LIBUFS_TOK) {
        ufs->last_rc = -1;
        return -1;
    }
    ufs->last_rc = ufscall.rc;
    return ufscall.rc;
}

/* Copy the target of the symbolic link `path` into buf (NUL-terminated).
** A buffer too small for the target and its NUL is refused with
** UFSD_RC_NAMETOOLONG and written to not at all: a cut-off target is a
** different path.  A path that is not a symbolic link gives UFSD_RC_INVALID. */
int
ufs_readlink(UFS *ufs, const char *path, char *buf, unsigned size)
{
    UFSCALL  ufscall;
    unsigned pathlen;

    if (!ufs) return -1;
    if (!path || path[0] == '\0' || !buf || size == 0U) {
        ufs->last_rc = UFSD_RC_INVALID;
        return UFSD_RC_INVALID;
    }

    pathlen = strlen(path);
    if (pathlen >= (unsigned)UFSREQ_MAX_INLINE) {
        ufs->last_rc = UFSD_RC_INVALID;
        return UFSD_RC_INVALID;
    }

    memset(&ufscall, 0, sizeof(ufscall));
    memcpy(ufscall.eye, UFSCALL_EYE, 4);
    ufscall.func     = UFSREQ_READLINK;
    ufscall.token    = ufs->token;
    ufscall.data_len = pathlen + 1U;
    memcpy(ufscall.data, path, pathlen + 1U);

    if (libufs_issue(&ufscall) != LIBUFS_TOK) {
        ufs->last_rc = -1;
        return -1;
    }
    if (ufscall.rc != UFSD_RC_OK) {
        ufs->last_rc = ufscall.rc;
        return ufscall.rc;
    }

    /* The answer is the target and its NUL; anything else is not ours. */
    if (ufscall.data_len < 2U || ufscall.data_len > (unsigned)UFSREQ_MAX_INLINE
        || ufscall.data[ufscall.data_len - 1U] != '\0') {
        ufs->last_rc = UFSD_RC_INVALID;
        return UFSD_RC_INVALID;
    }
    if (ufscall.data_len > size) {
        ufs->last_rc = UFSD_RC_NAMETOOLONG;
        return UFSD_RC_NAMETOOLONG;
    }

    memcpy(buf, ufscall.data, ufscall.data_len);
    ufs->last_rc = UFSD_RC_OK;
    return UFSD_RC_OK;
}

/* ============================================================
** File open / close / sync
** ============================================================ */

UFSFILE *
ufs_fopen(UFS *ufs, const char *path, const char *mode_str)
{
    UFSCALL  ufscall;
    UFSFILE *fp;
    unsigned mode;
    unsigned pathlen;

    if (!ufs || !path || !mode_str) return NULL;

    /* Parse mode: "r" or "rb" = read, anything else = write */
    if (mode_str[0] == 'r' || mode_str[0] == 'R')
        mode = UFSD_OPEN_READ;
    else
        mode = UFSD_OPEN_WRITE;

    pathlen = strlen(path);
    if (pathlen > (unsigned)UFSREQ_MAX_INLINE - 1U) return NULL;

    memset(&ufscall, 0, sizeof(ufscall));
    memcpy(ufscall.eye, UFSCALL_EYE, 4);
    ufscall.func             = UFSREQ_FOPEN;
    ufscall.token            = ufs->token;
    if (4U + pathlen + 1U <= (unsigned)UFSREQ_MAX_INLINE) {
        /* 4 bytes mode + path + NUL.  The permission bits of a file that is
        ** created ride in the mode word once the program has set them. */
        if (ufs->flags & LIBUFS_U_PERM)
            mode |= UFSD_OPEN_PERM
                    | ((ufs->create_perm & 07777U) << UFSD_OPEN_PERM_SHIFT);
        *(unsigned *)ufscall.data = mode;
        memcpy(ufscall.data + 4, path, pathlen + 1U);
        ufscall.data_len         = 4U + pathlen + 1U;
    } else {
        /* A path of 252 to 255 characters: one byte of mode with the top
        ** bit set, then the path without its NUL (ufsd#fil.c, do_fopen). */
        ufscall.data[0]          = (char)(0x80U | mode);
        memcpy(ufscall.data + 1, path, pathlen);
        ufscall.data_len         = 1U + pathlen;
    }

    /* The handle comes first: an open for writing empties the file, and the
    ** library must not run short of storage after that (#509). */
    fp = (UFSFILE *)calloc(1, sizeof(UFSFILE));
    if (!fp) {
        ufs->last_rc = UFSD_RC_IO;
        return NULL;
    }

    if (libufs_issue(&ufscall) != LIBUFS_TOK) {
        ufs->last_rc = -1;
        free(fp);
        return NULL;
    }
    if (ufscall.rc != UFSD_RC_OK) {
        ufs->last_rc = ufscall.rc;
        free(fp);
        return NULL;
    }
    if (ufscall.data_len < (unsigned)sizeof(int)) {
        free(fp);
        return NULL;
    }

    ufs->last_rc = UFSD_RC_OK;
    memcpy(fp->eye, "LIBUFSFP", 8);
    fp->token = ufs->token;
    fp->fd    = *(int *)ufscall.data;
    fp->flags = 0;
    fp->error = 0;

    return fp;
}

void
ufs_fclose(UFSFILE **fpp)
{
    UFSCALL  ufscall;
    UFSFILE *fp;

    if (!fpp || !*fpp) return;

    fp = *fpp;
    if (memcmp(fp->eye, "LIBUFSFP", 8) != 0) return;

    /* Flush write-behind buffer before closing */
    if (fp->wbuf_len > 0)
        libufs_wbuf_flush(fp);

    memset(&ufscall, 0, sizeof(ufscall));
    memcpy(ufscall.eye, UFSCALL_EYE, 4);
    ufscall.func              = UFSREQ_FCLOSE;
    ufscall.token             = fp->token;
    *(unsigned *)ufscall.data = (unsigned)fp->fd;
    ufscall.data_len          = 4U;

    libufs_issue(&ufscall); /* best-effort: ignore R15 */

    fp->fd = -1;
    free(fp);
    *fpp = NULL;
}

void
ufs_fsync(UFSFILE *file)
{
    if (file && file->wbuf_len > 0)
        libufs_wbuf_flush(file);
}

void
ufs_sync(UFS *ufs)
{
    (void)ufs;
    /* no-op in Phase 1 */
}

/* ============================================================
** Bulk read / write
**
** FREAD  max inline data: 256 - 4  = 252 bytes per call
** FWRITE max inline data: 256 - 8  = 248 bytes per call
** Chunked automatically for larger transfers.
** ============================================================ */

/* Max bytes per call for inline path (UFSREQ_MAX_INLINE - overhead) */
#define LIBUFS_READ_INLINE  252U    /* FREAD inline: 256 - 4 (bytes_read)  */
#define LIBUFS_WRITE_INLINE 248U    /* FWRITE inline: 256 - 8 (fd + count) */

/* Max bytes per call for 4K pool path */
#define LIBUFS_READ_CHUNK   4096U
#define LIBUFS_WRITE_CHUNK  4096U   /* FWRITE 4K path via CSA buffer pool */

UINT32
ufs_fread(void *ptr, UINT32 size, UINT32 nitems, UFSFILE *fp)
{
    UFSCALL  ufscall;
    char    *dst;
    unsigned total;
    unsigned done;
    unsigned want;
    unsigned got;

    if (!ptr || !fp || fp->fd < 0)           return 0;
    if (fp->flags & (LIBUFS_F_ERR | LIBUFS_F_EOF)) return 0;

    total = size * nitems;
    if (total == 0) return 0;

    dst  = (char *)ptr;
    done = 0;

    while (done < total) {
        want = total - done;
        if (want > LIBUFS_READ_CHUNK) want = LIBUFS_READ_CHUNK;

        memset(&ufscall, 0, sizeof(ufscall));
        memcpy(ufscall.eye, UFSCALL_EYE, 4);
        ufscall.func                    = UFSREQ_FREAD;
        ufscall.token                   = fp->token;
        *(unsigned *)ufscall.data       = (unsigned)fp->fd;
        *(unsigned *)(ufscall.data + 4) = want;
        ufscall.data_len                = 8U;

        if (want > LIBUFS_READ_INLINE) {
            /*
            ** 4K path: provide client buffer as destination.
            ** The SVC routine copies from the CSA UFSBUF directly here.
            ** If the server is short of storage it answers inline instead
            ** (data_len > 4) and leaves buf_ptr alone -- handled below.
            */
            ufscall.buf_ptr = dst + done;
            ufscall.buf_len = want;
        }

        if (libufs_issue(&ufscall) != LIBUFS_TOK) {
            fp_fail(fp, LIBUFS_RC_SSI);
            break;
        }
        if (ufscall.rc != UFSD_RC_OK) {
            fp_fail(fp, ufscall.rc);
            break;
        }
        if (ufscall.data_len < (unsigned)sizeof(unsigned)) {
            /* No byte count came back; the response area still holds
            ** the request (the fd), not an answer. */
            fp_fail(fp, UFSD_RC_INVALID);
            break;
        }

        got = *(unsigned *)ufscall.data;
        if (got == 0) {
            fp->flags |= LIBUFS_F_EOF;
            break;
        }
        if (ufscall.data_len > (unsigned)sizeof(unsigned)) {
            /*
            ** Inline reply: data_len - 4 bytes in data[4..], whatever
            ** buf_ptr says.  A 4K request answered this way was clamped
            ** by the server to 252 bytes, so 252 is the whole chunk and
            ** only a shorter reply is EOF.
            */
            if (want > LIBUFS_READ_INLINE) want = LIBUFS_READ_INLINE;
            if (got > ufscall.data_len - (unsigned)sizeof(unsigned))
                got = ufscall.data_len - (unsigned)sizeof(unsigned);
            if (got > want) got = want;
            memcpy(dst + done, ufscall.data + 4, got);
        } else {
            /* data_len == 4: the SVC routine stored 'got' bytes through buf_ptr,
            ** which only a 4K request offered. */
            if (want <= LIBUFS_READ_INLINE) {
                fp_fail(fp, UFSD_RC_INVALID);
                break;
            }
            if (got > want) got = want; /* clamp: should never happen */
        }
        done += got;

        if (got < want) {
            /* Partial read: EOF reached mid-transfer */
            fp->flags |= LIBUFS_F_EOF;
            break;
        }
    }

    if (size == 0) return 0;
    return done / size;
}

UINT32
ufs_fwrite(void *ptr, UINT32 size, UINT32 nitems, UFSFILE *fp)
{
    UFSCALL     ufscall;
    char       *src;
    unsigned    total;
    unsigned    done;
    unsigned    want;
    unsigned    written;
    unsigned    inline_until;

    if (!ptr || !fp || fp->fd < 0)  return 0;
    if (fp->flags & LIBUFS_F_ERR)   return 0;

    total = size * nitems;
    if (total == 0) return 0;

    src  = (char *)ptr;
    done = 0;
    inline_until = 0;

    while (done < total) {
        want = total - done;
        if (want > LIBUFS_WRITE_CHUNK) want = LIBUFS_WRITE_CHUNK;
        if (done < inline_until) {
            /* Resending a refused chunk: stay inline up to its end. */
            want = inline_until - done;
            if (want > LIBUFS_WRITE_INLINE) want = LIBUFS_WRITE_INLINE;
        }

        memset(&ufscall, 0, sizeof(ufscall));
        memcpy(ufscall.eye, UFSCALL_EYE, 4);
        ufscall.func                    = UFSREQ_FWRITE;
        ufscall.token                   = fp->token;
        *(unsigned *)ufscall.data       = (unsigned)fp->fd;
        *(unsigned *)(ufscall.data + 4) = want;

        if (want > LIBUFS_WRITE_INLINE) {
            /* 4K path: pass the client buffer pointer to the SVC routine */
            ufscall.buf_ptr  = src + done;
            ufscall.buf_len  = want;
            ufscall.data_len = 8U;  /* fd + count only, data via buf */
        } else {
            /* Inline path: data in ufscall.data[8..] */
            memcpy(ufscall.data + 8, src + done, want);
            ufscall.data_len = 8U + want;
        }

        if (libufs_issue(&ufscall) != LIBUFS_TOK) {
            /* The request never reached the server, so nothing in the
            ** response block means anything. */
            fp_fail(fp, LIBUFS_RC_SSI);
            break;
        }

        /* A rejected request comes back with rc and no length, and the
        ** response area still holds the request (the fd): read a count
        ** only if one was sent. */
        written = (ufscall.data_len >= (unsigned)sizeof(unsigned))
                  ? *(unsigned *)ufscall.data : 0U;

        if (ufscall.rc == UFSD_RC_INVALID && written == 0
            && want > LIBUFS_WRITE_INLINE) {
            /* The SVC routine had no CSA buffer for the 4K path, so do_fwrite
            ** found a count and no data and refused before it wrote
            ** anything (INVALID, byte count 0).  That is back-pressure,
            ** not a bad request: send this chunk again inline, 248 bytes
            ** at a time.  The inline request cannot hit the same
            ** refusal, so this cannot loop. */
            inline_until = done + want;
            continue;
        }

        if (ufscall.rc != UFSD_RC_OK) {
            /* A failed write may still have moved part of the data --
            ** do_fwrite fills the byte count before it returns the rc,
            ** and ufsd_dispatch copies the response back either way.
            ** Dropping it would under-report what is on the disk and
            ** leave the caller's idea of the file position behind the
            ** server's, which owns it (#72). */
            fp_fail(fp, ufscall.rc);
            done += written;
            break;
        }
        if (ufscall.data_len < (unsigned)sizeof(unsigned)) {
            fp_fail(fp, UFSD_RC_INVALID);
            break;
        }

        done += written;

        if (written < want) break; /* short write */
    }

    if (size == 0) return 0;
    return done / size;
}

/* ============================================================
** ufs_ftruncate
**
** FTRUNCATE: fd and the new length.  Pending write-behind bytes go to the
** server first, so the size it sets is the size of what the caller wrote.  A
** refusal leaves the handle as it was: no sticky error, the caller may read
** or write on.
** ============================================================ */

int
ufs_ftruncate(UFSFILE *fp, UINT32 length)
{
    UFSCALL ufscall;

    if (!fp || fp->fd < 0 || memcmp(fp->eye, "LIBUFSFP", 8) != 0)
        return UFSD_RC_BADFD;
    if (fp->flags & LIBUFS_F_ERR) return fp->error;
    if (fp->wbuf_len > LIBUFS_PUTC_BUFSZ) return UFSD_RC_INVALID;

    if (fp->wbuf_len > 0 && libufs_wbuf_flush(fp) != 0)
        return (fp->flags & LIBUFS_F_ERR) ? fp->error : UFSD_RC_IO;

    memset(&ufscall, 0, sizeof(ufscall));
    memcpy(ufscall.eye, UFSCALL_EYE, 4);
    ufscall.func                    = UFSREQ_FTRUNCATE;
    ufscall.token                   = fp->token;
    *(unsigned *)ufscall.data       = (unsigned)fp->fd;
    *(unsigned *)(ufscall.data + 4) = length;
    ufscall.data_len                = 8U;

    if (libufs_issue(&ufscall) != LIBUFS_TOK) return LIBUFS_RC_SSI;

    /* What was read ahead may lie past the new end; the size may also have
    ** grown, so an end of file seen before is no longer true. */
    fp->rbuf_pos = 0;
    fp->rbuf_len = 0;
    fp->flags   &= ~LIBUFS_F_EOF;
    return ufscall.rc;
}

/* ============================================================
** ufs_flock
**
** FLOCK: fd and op (UFS_LOCK_*).  The server holds the call until the lock is
** granted when it has to wait, so this blocks in the SVC routine like any other
** request; the answer is the server's code.  Pending write-behind bytes go
** first, so that whoever gets the file next reads what this handle wrote.
** The handle is otherwise left as it was.
** ============================================================ */

typedef char libufs_lock_ops_match[
    (UFS_LOCK_SH == UFSD_LOCK_SH && UFS_LOCK_EX == UFSD_LOCK_EX
     && UFS_LOCK_NB == UFSD_LOCK_NB && UFS_LOCK_UN == UFSD_LOCK_UN) ? 1 : -1];

int
ufs_flock(UFSFILE *fp, unsigned op)
{
    UFSCALL ufscall;

    if (!fp || fp->fd < 0 || memcmp(fp->eye, "LIBUFSFP", 8) != 0)
        return UFSD_RC_BADFD;
    if (fp->flags & LIBUFS_F_ERR) return fp->error;
    if (fp->wbuf_len > LIBUFS_PUTC_BUFSZ) return UFSD_RC_INVALID;

    if (fp->wbuf_len > 0 && libufs_wbuf_flush(fp) != 0)
        return (fp->flags & LIBUFS_F_ERR) ? fp->error : UFSD_RC_IO;

    memset(&ufscall, 0, sizeof(ufscall));
    memcpy(ufscall.eye, UFSCALL_EYE, 4);
    ufscall.func                    = UFSREQ_FLOCK;
    ufscall.token                   = fp->token;
    *(unsigned *)ufscall.data       = (unsigned)fp->fd;
    *(unsigned *)(ufscall.data + 4) = op;
    ufscall.data_len                = 8U;

    if (libufs_issue(&ufscall) != LIBUFS_TOK) return LIBUFS_RC_SSI;
    return ufscall.rc;
}

/* ============================================================
** Character / line I/O  (built on ufs_fread / ufs_fwrite)
** ============================================================ */

INT32
ufs_fgetc(UFSFILE *file)
{
    UINT32 n;

    if (!file || file->fd < 0) return UFS_EOF;

    /* Drain read-ahead buffer before issuing a new request */
    if (file->rbuf_pos < file->rbuf_len)
        return (INT32)(unsigned char)file->rbuf[file->rbuf_pos++];

    /* Buffer empty -- bail out if EOF or error already flagged */
    if (file->flags & (LIBUFS_F_ERR | LIBUFS_F_EOF)) return UFS_EOF;

    /* Refill: one ufs_fread call = one request = LIBUFS_GETC_BUFSZ bytes */
    n = ufs_fread(file->rbuf, 1, (UINT32)LIBUFS_GETC_BUFSZ, file);
    if (n == 0) return UFS_EOF;
    file->rbuf_len = n;
    file->rbuf_pos = 0;

    return (INT32)(unsigned char)file->rbuf[file->rbuf_pos++];
}

/* Flush the write-behind buffer to the server */
static int
libufs_wbuf_flush(UFSFILE *fp)
{
    UINT32 n;

    if (!fp || fp->wbuf_len == 0) return 0;
    n = ufs_fwrite(fp->wbuf, 1, fp->wbuf_len, fp);
    fp->wbuf_len = 0;
    return (n > 0) ? 0 : -1;
}

INT32
ufs_fputc(INT32 c, UFSFILE *file)
{
    if (!file || file->fd < 0) return UFS_EOF;
    if (file->flags & LIBUFS_F_ERR) return UFS_EOF;

    file->wbuf[file->wbuf_len++] = (char)c;
    if (file->wbuf_len >= LIBUFS_PUTC_BUFSZ) {
        if (libufs_wbuf_flush(file) != 0)
            return UFS_EOF;
    }
    return (INT32)(unsigned char)c;
}

INT32
ufs_fputs(const char *str, UFSFILE *file)
{
    unsigned len;
    unsigned i;

    if (!str || !file) return UFS_EOF;
    if (file->flags & LIBUFS_F_ERR) return UFS_EOF;

    len = strlen(str);
    for (i = 0; i < len; i++) {
        if (ufs_fputc((INT32)(unsigned char)str[i], file) == UFS_EOF)
            return UFS_EOF;
    }
    return (INT32)len;
}

char *
ufs_fgets(char *str, int num, UFSFILE *fp)
{
    int   i;
    INT32 c;

    if (!str || num <= 0 || !fp) return NULL;

    for (i = 0; i < num - 1; i++) {
        c = ufs_fgetc(fp);
        if (c == UFS_EOF) {
            if (i == 0) return NULL; /* nothing read */
            break;
        }
        str[i] = (char)c;
        if (c == '\n') { i++; break; }
    }
    str[i] = '\0';
    return str;
}

/* ============================================================
** Seek / status
** ============================================================ */

INT32
ufs_fseek(UFSFILE *fp, INT32 offset, INT32 whence)
{
    /* Deferred to post-AP-1f */
    (void)fp;
    (void)offset;
    (void)whence;
    return -1;
}

INT32
ufs_feof(UFSFILE *file)
{
    if (!file) return 1;
    return (file->flags & LIBUFS_F_EOF) ? 1 : 0;
}

INT32
ufs_ferror(UFSFILE *file)
{
    if (!file) return 1;
    return (file->flags & LIBUFS_F_ERR) ? file->error : 0;
}

void
ufs_clearerr(UFSFILE *file)
{
    if (!file) return;
    file->flags &= ~(LIBUFS_F_EOF | LIBUFS_F_ERR);
    file->error  = 0;
}
