/* LIBUFS.H - libufs UFS API Compatibility Header
**
** AP-1f: Drop-in replacement for ufs370's ufs.h / ufs/sys.h.
** Include this header (instead of <ufs/sys.h>) when using the
** UFSD filesystem server.  All operations are forwarded through the UFSD
** SVC (238 unless the server was started with another number) to the UFSD
** STC.  The caller need not be authorized: the SVC routine reads and writes
** the caller's storage in the caller's own storage key.
**
** A program linked with libufs of 1.x cannot reach a UFSD 2.x, nor the other
** way round: ufsnew() fails (returns NULL) and nothing else happens.  Compile
** the program again with the libufs.h of the server's release, then link it
** with the libufs.a of that release.  Linking alone is not enough: UFSDLIST
** is 200 bytes larger in 2.x than in 1.x (name holds 256 bytes, not 60), and
** ufs_stat() fills the whole structure.
**
** Types defined here are intentionally smaller than their ufs370
** counterparts: only the fields that libufs.c needs internally
** are present.  Callers must treat UFS * and UFSFILE * as opaque.
*/

#ifndef LIBUFS_H
#define LIBUFS_H

#include <ext/time64.h>     /* mtime64_t, mlocaltime64() */
#include <ext/int64.h>     /* __64_from_u32, __64_mul_u32 */

#include "ufsdrc.h"     /* UFSD_RC_* return codes */

/* ============================================================
** Atomic types  (mirror ufs/types.h)
** ============================================================ */

#ifndef TYPE_BYTE
#define TYPE_BYTE
typedef unsigned char   BYTE;
#endif

#ifndef TYPE_INT32
#define TYPE_INT32
typedef int             INT32;
#endif

#ifndef TYPE_UINT32
#define TYPE_UINT32
typedef unsigned int    UINT32;
#endif

#ifndef TYPE_UINT16
#define TYPE_UINT16
typedef unsigned short  UINT16;
#endif

/* UFS_PATH_MAX: maximum path length */
#define UFS_PATH_MAX    256

/* UFS_FNAME_MAX: the longest name of a directory entry, without its NUL.  A
** format 1 filesystem stops at 59 (ufs_statfs: namemax), a format 2
** filesystem (4.4BSD UFS1) goes to 255. */
#define UFS_FNAME_MAX   255

/* UFS_EOF: returned on end-of-file by character I/O functions */
#define UFS_EOF     (-1)

/* ufs_fseek() whence constants */
#define UFS_SEEK_SET    0
#define UFS_SEEK_CUR    1
#define UFS_SEEK_END    2

/* ============================================================
** UFSCWD -- current working directory
** Returned by ufs_get_cwd().  The path[] field holds the
** current directory string; all other fields are stubs.
** ============================================================ */

typedef struct libufs_cwd  UFSCWD;
struct libufs_cwd {
    char     eye[8];        /* "LIBCWD  "                    */
    char     path[256];     /* current directory path string */
};

/* ============================================================
** UFSSYS -- filesystem system handle (stub)
** Not used internally by libufs; present for API compatibility
** with code that calls ufs_sys_new() / ufs_get_sys().
** ============================================================ */

typedef struct libufs_sys  UFSSYS;
struct libufs_sys {
    char     eye[8];        /* "LIBUFSSY"                    */
};

/* ============================================================
** UFS -- per-session handle
**
** Allocated by ufsnew() via UFSREQ_SESS_OPEN.
** Freed by ufsfree() via UFSREQ_SESS_CLOSE.
** token holds the UFSD session token returned by the STC.
** ============================================================ */

/* UFSFILE flags */
#define LIBUFS_F_EOF    0x80000000U  /* end-of-file reached */
#define LIBUFS_F_ERR    0x40000000U  /* I/O error occurred  */

/* UFS flags */
#define LIBUFS_U_PERM   0x80000000U  /* ufs_set_create_perm was called: the
                                     ** value goes to UFSD with every create */
#define LIBUFS_U_PERMDEF 0x40000000U /* ... and the handle came to it from the
                                     ** default: setting 0755 puts it back */

typedef struct libufs_ufs  UFS;
struct libufs_ufs {
    char     eye[8];        /* "LIBUFSUFS"                   */
    unsigned token;         /* UFSD session token            */
    unsigned flags;         /* LIBUFS_U_*                    */
    unsigned create_perm;   /* default 0755                  */
    UFSCWD   cwd;           /* local copy of current dir     */
    UFSSYS  *sys;           /* stub system pointer           */
    void    *acee;          /* ACEE pointer (Phase 1 unused) */
    int      last_rc;       /* last UFSD_RC_* from failed op */
};

/* ============================================================
** UFSFILE -- per-file handle
**
** Allocated by ufs_fopen() via UFSREQ_FOPEN.
** Freed by ufs_fclose() via UFSREQ_FCLOSE.
** fd holds the UFSD per-session file descriptor index.
** ============================================================ */

/* Read-ahead buffer size for ufs_fgetc / ufs_fgets.
** When the 4K CSA pool path is available, one refill transfers up to 4096
** bytes in a single round-trip.  Falls back to 252 bytes (inline) if
** the pool is exhausted -- ufs_fread handles the difference transparently. */
#define LIBUFS_GETC_BUFSZ  4096
#define LIBUFS_PUTC_BUFSZ 4096

typedef struct libufs_file  UFSFILE;
struct libufs_file {
    char     eye[8];        /* "LIBUFSFP"                    */
    unsigned token;         /* session token (from UFS)      */
    int      fd;            /* UFSD file descriptor index    */
    unsigned flags;         /* LIBUFS_F_*                    */
    int      error;         /* last error code (UFSD_RC_*)   */
    unsigned rbuf_pos;      /* next byte to consume in rbuf  */
    unsigned rbuf_len;      /* valid bytes in rbuf           */
    char     rbuf[LIBUFS_GETC_BUFSZ]; /* read-ahead buffer   */
    unsigned wbuf_len;      /* pending bytes in wbuf         */
    char     wbuf[LIBUFS_PUTC_BUFSZ]; /* write-behind buffer */
};

/* ============================================================
** UFSDLIST -- directory entry returned by ufs_dirread
** ============================================================ */

typedef struct libufs_dirlist  UFSDLIST;
struct libufs_dirlist {
    unsigned       inode_number;
    unsigned       filesize;
    char           name[UFS_FNAME_MAX + 1]; /* filename + NUL, up to 255 characters */
    char           attr[11];      /* "drwxrwxrwx" + NUL; 'l' for a link */
    char           owner[9];      /* owner name + NUL              */
    char           group[9];      /* group name + NUL              */
    unsigned short nlink;         /* hard link count               */
    unsigned short unused;
    mtime64_t      mtime;         /* modification time (milliseconds, mtime64_t) */
};

/* ============================================================
** UFSSTATFS -- filesystem totals returned by ufs_statfs
**
** Describes the filesystem that holds the path: the root filesystem or the
** one mounted at the longest matching mount point.
** ============================================================ */

#define UFS_STFS_RDONLY  0x01U  /* mounted read-only                 */
#define UFS_STFS_OWNER   0x02U  /* mount restricted to one owner     */

typedef struct libufs_statfs  UFSSTATFS;
struct libufs_statfs {
    unsigned bsize;         /* block size in bytes                   */
    unsigned blocks;        /* data blocks                           */
    unsigned bfree;         /* free data blocks                      */
    unsigned files;         /* inodes the filesystem can hold        */
    unsigned ffree;         /* free inodes                           */
    unsigned namemax;       /* longest file name                     */
    unsigned flags;         /* mount flags: the bits above           */
};

/* ============================================================
** UFSDDESC -- directory handle
**
** AP-1f: Allocated by ufs_diropen(), freed by ufs_dirclose().
** The result field is reused by each ufs_dirread() call.
** ============================================================ */

/* What an open directory keeps of one entry (opaque to a client): the name
** is an offset into UFSDDESC.names while the directory is read, then a
** pointer. */
typedef struct libufs_dircent  LIBUFS_DIRCENT;
struct libufs_dircent {
    union { unsigned off; const char *ptr; } name;
    unsigned       inode_number;
    unsigned       filesize;
    mtime64_t      mtime;
    unsigned short nlink;
    unsigned short mode;
    char           owner[9];
    char           group[9];
};

typedef struct libufs_dirdesc  UFSDDESC;
struct libufs_dirdesc {
    char     eye[8];        /* "LIBUFSDD"                    */
    unsigned token;         /* session token                 */
    unsigned rec;           /* directory fd (from DIROPEN)   */
    void     *entries;      /* the entries, sorted (heap, opaque)   */
    char     *names;        /* their names, one after the other (heap) */
    unsigned nentries;      /* number of entries in array    */
    unsigned cur;           /* next entry index for dirread  */
    UFSDLIST result;        /* reused by ufs_dirread         */
};

/* ============================================================
** Function declarations
**
** asm() aliases match the MVS NCALIB member names exported by
** ufs370.  A program written for ufs370 needs no source changes for libufs:
** compile it with this header and link it with libufs.a.
** ============================================================ */

/* Session lifecycle */
UFS    *ufsnew(void);
void    ufsfree(UFS **ufs);

/* System handle stubs */
UFSSYS *ufs_sys_new(void)                                       asm("UFSSYNEW");
void    ufs_sys_term(UFSSYS **sys)                               asm("UFSSYTRM");

/* Handle accessors */
UFSSYS *ufs_get_sys(UFS *ufs)                                   asm("UFS#GSYS");
UFSSYS *ufs_set_sys(UFS *ufs, UFSSYS *sys)                      asm("UFS#SSYS");
UFSCWD *ufs_get_cwd(UFS *ufs)                                   asm("UFS#GCWD");
UFSCWD *ufs_set_cwd(UFS *ufs, UFSCWD *cwd)                      asm("UFS#SCWD");
void   *ufs_get_acee(UFS *ufs)                                  asm("UFS#GACE");
void   *ufs_set_acee(UFS *ufs, void *acee)                      asm("UFS#SACE");
UINT32  ufs_get_create_perm(UFS *ufs)                           asm("UFS#GCRE");
/* The permission bits of what the program creates after the call: a file or
** a directory gets perm (setuid, setgid, sticky and rwxrwxrwx).  The value
** is 0755 at the start, but until it is set a file is created rw-r--r-- and a
** directory rwxr-xr-x, as in releases before 2.0.0.  The setter returns the
** old value. */
UINT32  ufs_set_create_perm(UFS *ufs, UINT32 perm)              asm("UFS#SCRE");

/* Signon / signoff  (Phase 1 stubs -- no RACF integration) */
int     ufs_signon(UFS *ufs, const char *userid,
                   const char *password,
                   const char *group)                           asm("UFS#SON");
void    ufs_signoff(UFS *ufs)                                   asm("UFS#SOFF");

/* Set session owner userid and group (for per-user permission checks).
** Only an authorized caller may: any other gets UFSD_RC_PERM (#288).  UFSD
** maps the user id through /etc/passwd and /etc/group of its root. */
int     ufs_setuser(UFS *ufs, const char *userid,
                    const char *group)                          asm("UFS#SUSR");

/* The same with the numbers given, for a caller that has mapped the user
** itself: uid, primary gid and up to UFS_MAXGROUPS supplementary gids. */
#define UFS_MAXGROUPS   16
int     ufs_setids(UFS *ufs, const char *userid, const char *group,
                   unsigned uid, unsigned gid, const unsigned *groups,
                   unsigned ngroups)                            asm("UFS#SIDS");

/* The identity UFSD gives this session: the user id of the caller's ACEE
** mapped through /etc/passwd, nobody (65534) when there is none, or what an
** authorized caller set.  source: 0 nobody, 1 from the ACEE, 2 SETUSER. */
typedef struct ufs_user UFS_USER;
struct ufs_user {
    unsigned    uid;
    unsigned    gid;
    unsigned    ngroups;                /* entries of groups[] in use   */
    unsigned    source;
    unsigned    groups[UFS_MAXGROUPS];  /* supplementary gids           */
    char        owner[9];               /* user id of the session       */
    char        group[9];               /* name of its gid, or empty    */
};
int     ufs_getuser(UFS *ufs, UFS_USER *out)                    asm("UFS#GUSR");

/* Last error code from a failed operation */
int     ufs_last_rc(UFS *ufs)                                   asm("UFS#GLRC");

/* Directory operations */
int      ufs_chgdir(UFS *ufs, const char *path)                 asm("UFS#CD");
int      ufs_mkdir(UFS *ufs, const char *path)                  asm("UFS#MD");
int      ufs_rmdir(UFS *ufs, const char *path)                  asm("UFS#RD");
int      ufs_remove(UFS *ufs, const char *path)                 asm("UFS#REM");

/* Directory listing  (AP-1f) */
UFSDDESC *ufs_diropen(UFS *ufs, const char *path,
                      const char *pattern)                      asm("UFS#DOPN");
UFSDLIST *ufs_dirread(UFSDDESC *ddesc)                          asm("UFS#DRD");
void      ufs_dirclose(UFSDDESC **pddesc)                       asm("UFS#DCLS");

/* Like ufs_diropen, but a symbolic link in the last component of the path is
** not followed: the call fails with UFSD_RC_NOTDIR.  (Links in the directory
** part of the path are followed, as everywhere.  So "link/" is refused like
** "link", while "link/." opens the directory the link leads to.) */
UFSDDESC *ufs_ldiropen(UFS *ufs, const char *path)              asm("UFS#DOPL");

/* One entry of an open directory.  The three calls name the entry by the
** handle of its directory and its name, so that what they act on does not
** change when that directory, or one above it, is renamed and something else
** takes its name.  Neither does it change when a filesystem is mounted over
** the open directory: the calls go on working in the covered directory.
**
** dir is a directory opened with the same ufs (else UFSD_RC_BADFD; NULL, which
** is what ufs_dirclose leaves, is UFSD_RC_INVALID).  name is exactly one
** entry: an empty name, ".", ".." or a name with a '/' is
** UFSD_RC_INVALID.  A symbolic link is never followed: ufs_removeat removes
** the link itself, ufs_diropenat and ufs_rmdirat answer UFSD_RC_NOTDIR.
**
** On a mount point ufs_diropenat answers UFSD_RC_XDEV, ufs_rmdirat
** UFSD_RC_INVALID and ufs_removeat UFSD_RC_ISDIR, which is also its answer
** for any directory.  UFSD_RC_NOFILE: no such entry, or the open directory has
** been removed.  UFSD_RC_IO: its filesystem has been unmounted.  Permissions
** and read-only mounts apply as for ufs_diropen, ufs_remove and ufs_rmdir,
** and are checked on every call, the search right on dir included.  A UFSD
** before 2.1.0 answers UFSD_RC_NOTIMPL and changes nothing.
**
** ufs_diropenat returns NULL on a failure (ufs_last_rc says why); the handle
** it returns is used and closed like any other, dir stays open.  The other
** two return UFSD_RC_OK or the code of the failure. */
UFSDDESC *ufs_diropenat(UFS *ufs, const UFSDDESC *dir,
                        const char *name)                       asm("UFS#DOPA");
int       ufs_removeat(UFS *ufs, const UFSDDESC *dir,
                       const char *name)                        asm("UFS#REMA");
int       ufs_rmdirat(UFS *ufs, const UFSDDESC *dir,
                      const char *name)                         asm("UFS#RDA");

/* File open / close / sync */
UFSFILE *ufs_fopen(UFS *ufs, const char *path,
                   const char *mode)                            asm("UFS#FOPN");
void     ufs_fclose(UFSFILE **file)                             asm("UFS#FCLS");
void     ufs_fsync(UFSFILE *file)                               asm("UFS#FSYN");
void     ufs_sync(UFS *ufs)                                     asm("UFS#SYNC");

/* Bulk I/O  (chunked for > 248 bytes) */
UINT32   ufs_fread(void *ptr, UINT32 size, UINT32 nitems,
                   UFSFILE *fp)                                 asm("UFS#FRD");
UINT32   ufs_fwrite(void *ptr, UINT32 size, UINT32 nitems,
                    UFSFILE *fp)                                asm("UFS#FWT");

/* Character / line I/O  (built on ufs_fread / ufs_fwrite) */
char    *ufs_fgets(char *str, int num, UFSFILE *fp)             asm("UFS#FGTS");
INT32    ufs_fputc(INT32 c, UFSFILE *file)                      asm("UFS#FPTC");
INT32    ufs_fputs(const char *str, UFSFILE *file)              asm("UFS#FPTS");
INT32    ufs_fgetc(UFSFILE *file)                               asm("UFS#FGTC");

/* Set the size of a file open for writing.  A shorter size gives back the
** blocks past it; a longer one leaves a hole that reads as zeros and takes no
** block.  The position of the handle does not move.  Pending writes go first.
** Bytes read ahead by ufs_fgetc or ufs_fgets and not yet returned are
** dropped: the next read continues at the server's position.
** Returns UFSD_RC_OK or the UFSD_RC_* code of the failure (UFSD_RC_BADFD,
** UFSD_RC_ISDIR, UFSD_RC_INVALID for a handle that is read-only,
** UFSD_RC_ROFS, UFSD_RC_NOSPACE for a size the file cannot reach).  The
** handle stays usable after a refusal. */
int      ufs_ftruncate(UFSFILE *fp, UINT32 length)              asm("UFS#FTRN");

/* Lock the whole of an open file, advisory (flock(2) in the manner of BSD).
** op is UFS_LOCK_SH (any number of handles may hold it together), UFS_LOCK_EX
** (one handle, and no shared lock besides) or UFS_LOCK_UN (release), with
** UFS_LOCK_NB added to SH or EX to not wait.  A lock belongs to the handle:
** it ends with ufs_fclose, with ufsfree, and when the program's address space
** ends.  Locking a handle that already holds a lock converts it: without
** UFS_LOCK_NB the old lock is given up while the call waits, with it a refusal
** leaves the old lock as it was.  Only handles that ask are held back; a
** program that does not call ufs_flock is not stopped.  Pending writes of the
** handle go to the server before a release or a downgrade, so that the next
** holder sees them.  Bytes read ahead by ufs_fgetc before the lock are not
** refreshed.
** Returns UFSD_RC_OK, UFSD_RC_WOULDBLOCK (UFS_LOCK_NB and the file is locked
** by another handle), UFSD_RC_NOREQ (too many calls already wait),
** UFSD_RC_BUSY (another call of this handle waits), UFSD_RC_BADFD (the handle
** was closed while the call waited), or UFSD_RC_INVALID (op is not one of the
** above).  A waiting call returns when the lock is granted. */
#define UFS_LOCK_SH     1U
#define UFS_LOCK_EX     2U
#define UFS_LOCK_NB     4U
#define UFS_LOCK_UN     8U
int      ufs_flock(UFSFILE *fp, unsigned op)                    asm("UFS#FLCK");

/* Stat (metadata lookup without open) */
int      ufs_stat(UFS *ufs, const char *path, UFSDLIST *out)          asm("UFS#STAT");

/* Symbolic links.  A path that crosses a link follows it (at most 8 links
** per path, then UFSD_RC_LOOP); ufs_stat, ufs_fopen, ufs_chgdir and
** ufs_diropen follow a link in the last component too, ufs_lstat,
** ufs_ldiropen, ufs_readlink, ufs_remove and ufs_symlink do not, and the
** calls on one entry of an open directory never follow it. */
int      ufs_symlink(UFS *ufs, const char *target,
                     const char *path)                          asm("UFS#SYML");
int      ufs_readlink(UFS *ufs, const char *path, char *buf,
                      unsigned size)                            asm("UFS#RDLK");
int      ufs_lstat(UFS *ufs, const char *path, UFSDLIST *out)   asm("UFS#LSTA");
/* Names, times and filesystem totals.  Every one returns UFSD_RC_OK or the
** UFSD_RC_* code of the failure (UFSD_RC_XDEV: the two paths are on different
** mounted filesystems; UFSD_RC_PERM: a hard link to a directory), and stores
** it for ufs_last_rc().  Paths of 255 characters or fewer; two paths together
** must fit one request (UFS_PATH_MAX - 2 characters in all). */
int      ufs_rename(UFS *ufs, const char *oldpath,
                    const char *newpath)                        asm("UFS#REN");
int      ufs_link(UFS *ufs, const char *oldpath,
                  const char *newpath)                          asm("UFS#LNK");
/* A NULL time is the current time. */
int      ufs_utime(UFS *ufs, const char *path, const mtime64_t *atime,
                   const mtime64_t *mtime)                      asm("UFS#UTM");
int      ufs_statfs(UFS *ufs, const char *path,
                    UFSSTATFS *out)                             asm("UFS#STFS");

/* Permissions (plan-2.0 C.5).  UFSD checks them against the identity of the
** session (ufs_getuser): a file needs r to be opened for reading and w for
** writing, a directory x to be searched or entered and r to be listed, and a
** name is made, removed or renamed in a directory that has w and x.  A
** failure is UFSD_RC_EACCES, or UFSD_RC_PERM for what only the owner or uid 0
** may do.
**
** ufs_chmod sets the 12 permission bits (setuid 04000, setgid 02000, sticky
** 01000, rwxrwxrwx) of what the path names, a link in the last component
** followed; the owner and uid 0 may.  ufs_chown sets the owner and the group;
** UFS_NOID leaves one as it is.  Only uid 0 may change the owner; the owner
** may give the file to a group the session is in.  Both return UFSD_RC_OK or
** the code of the failure and store it for ufs_last_rc(). */
#define UFS_NOID        0xFFFFFFFFU
int      ufs_chmod(UFS *ufs, const char *path, UINT32 mode)     asm("UFS#CHM");
int      ufs_chown(UFS *ufs, const char *path, UINT32 uid,
                   UINT32 gid)                                  asm("UFS#CHO");

/* Seek / status */
INT32    ufs_fseek(UFSFILE *fp, INT32 offset, INT32 whence)     asm("UFS#FSEE");
INT32    ufs_feof(UFSFILE *file)                                asm("UFS#FEOF");
INT32    ufs_ferror(UFSFILE *file)                              asm("UFS#FERR");
void     ufs_clearerr(UFSFILE *file)                            asm("UFS#CERR");

#endif /* LIBUFS_H */
