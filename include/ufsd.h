/*
** UFSD.H - UFSD Filesystem Server Control Blocks
**
** AP-1a: UFSD_STC    local STC state (STC skeleton, no CSA)
** AP-1b: UFSD_ANCHOR, UFSREQ, UFSBUF   CSA structures
** AP-1b: UFSD_TRACE  diagnostic trace ring buffer
** AP-1d: UFSD_SESSION, UFSD_FD         session table (STC-local)
** AP-1d: UFSD_DISK, UFSD_UFS           disk handles + per-session UFS state
** AP-1e: UFSD_SB, UFSD_DINODE, UFSD_DIRENT   on-disk structures
** AP-1e: UFSD_GFILE  global open file table (STC-local)
*/

#ifndef UFSD_H
#define UFSD_H

#include <mvs/ecb.h>
#include <mvs/console.h>
#include <mvs/subsys.h>
#include <ext/time64.h>
#include <ext/int64.h>
#include "ufsdmnt.h"
#include "ufsdown.h"
#include "ufsdidn.h"

/* ============================================================
** UFSTIMEV — Dual-format on-disk timestamp (8 bytes)
**
** Matches ufs370 UFSTIMEV.  On disk the 8 bytes are either:
**   v1 (legacy): { seconds, useconds } — detected by usec < 1000000
**   v2 (current): mtime64_t (__64)     — milliseconds since epoch
**
** ufs370 writes v2 exclusively.  UFSD also writes v2.
** v1 inodes from pre-ufs370 filesystems are detected on read.
** ============================================================ */
typedef union ufstimev {
    struct { unsigned seconds; unsigned useconds; } v1;
    mtime64_t v2;
} UFSTIMEV;

/* ============================================================
** Common status flags
** ============================================================ */

#define UFSD_ACTIVE    0x80000000U
#define UFSD_QUIESCE   0x40000000U  /* in its normal stop (ufsd_recover) */

/* ============================================================
** Forward declarations for all control blocks
** ============================================================ */

typedef struct ufsd_stc     UFSD_STC;
typedef struct ufsd_anchor  UFSD_ANCHOR;
typedef struct ufsreq       UFSREQ;
typedef struct ufsbuf       UFSBUF;
typedef struct ufspool      UFSPOOL;
typedef struct ufsd_session UFSD_SESSION;
typedef struct ufsd_fd      UFSD_FD;
typedef struct ufsd_gfile   UFSD_GFILE;
typedef struct ufsd_trace   UFSD_TRACE;
typedef struct ufsd_disk    UFSD_DISK;
typedef struct ufsd_ufs     UFSD_UFS;
typedef struct ufsd_flktab  UFSD_FLKTAB;
typedef struct ufsd_sb      UFSD_SB;
typedef struct ufsd_f2      UFSD_F2;
typedef struct ufsd_dinode  UFSD_DINODE;
typedef struct ufsd_dirent  UFSD_DIRENT;
typedef struct ufsd_mount_cfg  UFSD_MOUNT_CFG;
typedef struct ufsd_config     UFSD_CONFIG;
typedef struct ufsd_bcache     UFSD_BCACHE;
typedef struct ufsd_cgcache    UFSD_CGCACHE;

/* ============================================================
** AP-1e: On-disk UFS constants
**
** Derived from ufs370/include/ufs/disk.h and inode.h.
** ============================================================ */

#define UFSD_ROOT_INO           2U   /* root dir inode (inode 1 = BALBLK)     */
#define UFSD_ILIST_SECTOR       2U   /* ilist starts at disk sector 2          */
#define UFSD_INODE_SIZE         128U /* on-disk inode size in bytes            */
#define UFSD_DIRENT_SIZE        64U  /* on-disk directory entry size in bytes  */
#define UFSD_NAME_MAX           59U  /* max filename chars, format 1 (excl. NUL) */
#define UFSD_NAME_MAX_ANY       255U /* the same in format 2 (UFS1): the longest
                                     ** of any format; ufsd_fs_name_max says
                                     ** which one a disk has                    */
#define UFSD_NADDR              19U  /* total address slots in inode           */
#define UFSD_NADDR_DIRECT       16U  /* direct data block slots (addr[0..15])  */
#define UFSD_NADDR_SINDIRECT    16U  /* index of the single indirect pointer   */
#define UFSD_NADDR_DINDIRECT    17U  /* index of the double indirect pointer   */

#define UFSD_SB_MAX_FREEBLOCK   51U  /* free block cache size in superblock    */
#define UFSD_SB_MAX_FREEINODE   64U  /* free inode cache size in superblock    */

/* Inode type flags (V7 Unix, matches ufs370 disk.h) */
#define UFSD_IFMT   0xF000U  /* file type mask  */
#define UFSD_IFDIR  0x4000U  /* directory       */
#define UFSD_IFREG  0x8000U  /* regular file    */
#define UFSD_IFLNK  0xA000U  /* symbolic link: data is the target path */

/* File open mode flags (AP-1e) */
#define UFSD_OPEN_READ   0x01U  /* open for reading                           */
#define UFSD_OPEN_WRITE  0x02U  /* open for writing (create + truncate)       */
#define UFSD_OPEN_PERM   0x00100000U  /* the mode word carries the permission bits of a new file */
#define UFSD_OPEN_PERM_SHIFT 8U       /* where they are in it                       */
#define UFSD_DEFAULT_FPERM   0644U    /* a new file without UFSD_OPEN_PERM          */
#define UFSD_DEFAULT_DPERM   0755U    /* a new directory without them               */

/* ============================================================
** AP-1e: On-disk Superblock  (512 bytes at sector 1, offset 0)
**
** Layout exactly matches struct ufs_superblock in
** ufs370/include/ufs/disk.h (time_t = unsigned on MVS 3.8j).
** ============================================================ */

struct ufsd_sb {
    unsigned        datablock_start;        /* 000 first data sector            */
    unsigned        volume_size;            /* 004 total disk sectors           */
    unsigned char   lock_freeblock;         /* 008 freeblock lock byte          */
    unsigned char   lock_freeinode;         /* 009 freeinode lock byte          */
    unsigned char   modified;               /* 00A modified flag                */
    unsigned char   rdonly;                 /* 00B read-only flag               */
    unsigned        update_time;            /* 00C update timestamp (time_t=4)  */
    unsigned        total_freeblock;        /* 010 total free block count       */
    unsigned        total_freeinode;        /* 014 total free inode count       */
    unsigned        create_time;            /* 018 create timestamp (time_t=4)  */
    unsigned        nfreeblock;             /* 01C entries in freeblock[]       */
    unsigned        freeblock[51];          /* 020 free block cache  (204 bytes)*/
    unsigned        nfreeinode;             /* 0EC entries in freeinode[]       */
    unsigned        freeinode[64];          /* 0F0 free inode cache  (256 bytes)*/
    unsigned        inodes_per_block;       /* 1F0 inodes per physical block    */
    unsigned        blksize_shift;          /* 1F4 block size in shift bits     */
    unsigned        ilist_sector;           /* 1F8 sector where ilist begins    */
    unsigned        unused3;               /* 1FC reserved                     */
};                                          /* 200 = 512 bytes                  */

/* ============================================================
** AP-1e: On-disk Inode  (128 bytes per inode)
**
** Layout exactly matches struct ufs_dinode in
** ufs370/include/ufs/inode.h.  Timestamps use UFSTIMEV (v1/v2).
** ============================================================ */

struct ufsd_dinode {
    unsigned short  mode;        /* 000 file type + permissions               */
    unsigned short  nlink;       /* 002 link count                            */
    unsigned        filesize;    /* 004 file size in bytes                    */
    UFSTIMEV        ctime;       /* 008 creation time (UFSTIMEV, 8 bytes)     */
    UFSTIMEV        mtime;       /* 010 modification time (UFSTIMEV, 8 bytes) */
    UFSTIMEV        atime;       /* 018 access time (UFSTIMEV, 8 bytes)      */
    char            owner[9];    /* 020 owner user id + NUL                   */
    char            group[9];    /* 029 group name + NUL                      */
    unsigned short  codepage;    /* 032 code page (0 = default)               */
    unsigned        addr[19];    /* 034 block address list (direct+indirect)  */
};                               /* 080 = 128 bytes                           */

/* ============================================================
** AP-1e: On-disk Directory Entry  (64 bytes per entry)
**
** Layout exactly matches struct ufs_dirent in
** ufs370/include/ufs/dir.h (UFS_NAME_MAX=59, name[60]).
** ============================================================ */

struct ufsd_dirent {
    unsigned        ino;         /* 00 inode number (0 = free entry)         */
    char            name[60];    /* 04 filename: max 59 chars + NUL          */
};                               /* 40 = 64 bytes                            */

/* ============================================================
** AP-1d: Physical Disk Handle  (STC heap)
**
** One per mounted filesystem.  Opened via DYNALLOC at STC startup.
** Closed and freed at STC shutdown.
**
** AP-1f: mountpath added (set by ufsd_ufs_init and ufsd_disk_mount_dyn).
** ============================================================ */

/* Disk flags */
#define UFSD_DISK_OPEN    0x80000000U
#define UFSD_DISK_RDONLY  0x40000000U  /* DISP=SHR allocation      */
#define UFSD_DISK_ROOT    0x20000000U  /* first disk = root (/)    */

/* Mount mode (AP-3a) */
#define UFSD_MOUNT_RO     0x00U
#define UFSD_MOUNT_RW     0x01U

#define UFSD_MAX_DISKS    64           /* max mounted filesystems, root included */

struct ufsd_disk {
    char           ddname[9];       /* DD name + NUL (generated)     */
    char           dsn[45];         /* dataset name from config/JFCB */
    void          *dcb;             /* BDAM DCB (opaque: mvs/osio.h) */
    unsigned       flags;           /* UFSD_DISK_*                   */
    unsigned short blksize;         /* physical block size from DCB  */
    unsigned short io_error;        /* set by SYNAD / blk I/O error  */
    unsigned short no_clean_mark;   /* a change did not reach the disk, or a
                                    ** request ended half way (a read failed,
                                    ** no work buffer): set until the unmount,
                                    ** the disk is not marked clean
                                    ** (ufsd#374, #378, #390)        */
    char           mountpath[128];  /* mount point path              */
    char           mount_owner[9];  /* owner userid (or empty)       */
    unsigned char  format;          /* UFSD_FMT_2 once mounted         */
    UFSD_F2       *f2;              /* format 2: the geometry (ufsdfs.h)  */
    unsigned       mount_mode;      /* UFSD_MOUNT_RO / UFSD_MOUNT_RW */
    UFSD_BCACHE   *bc;              /* block buffer (ufsdbc.h), NULL = none */
    UFSD_CGCACHE  *cg;              /* group cache (ufsdcg.h), NULL = none  */
};

/* ============================================================
** AP-3a: Parmlib Configuration
** ============================================================ */

/* MOUNT statements: the root takes one of the UFSD_MAX_DISKS slots. */
#define UFSD_CFG_MAX_MOUNTS  (UFSD_MAX_DISKS - 1)

struct ufsd_mount_cfg {
    char     dsname[45];     /* dataset name                */
    char     path[128];      /* mount path                  */
    char     owner[9];       /* owner userid (or empty)     */
    unsigned mode;           /* UFSD_MOUNT_RO / UFSD_MOUNT_RW */
};

struct ufsd_config {
    char             root_dsname[45];
    unsigned         root_blksize;    /* block size (default 4096)*/
    unsigned         blkbufs;         /* BLKBUF(): block buffers, 0 = default */
    unsigned         cgbufs;          /* CGBUF(): group buffers, 0 = default  */
    unsigned         svc;             /* SVC NUMBER(): 0 = UFSD_SVC_DEFAULT   */
    unsigned         nmounts;
    unsigned         mcap;            /* entries mounts[] has room for        */
    UFSD_MOUNT_CFG  *mounts;          /* heap, grown as statements are read;
                                      ** ufsd_cfg_free() gives it back       */
};

/* ============================================================
** AP-1d: Per-Session UFS Handle  (STC heap)
**
** Allocated on SESS_OPEN, freed on SESS_CLOSE.
** AP-1e: cwd_ino and disk_idx added.
** ============================================================ */

struct ufsd_ufs {
    char        eye[8];             /* "UFSD_UFS"                    */
    unsigned    flags;
    char        cwd[256];           /* current working directory path */
    unsigned    cwd_ino;            /* inode number of cwd, 0 once
                                    ** that directory is removed or
                                    ** its filesystem unmounted      */
    int         disk_idx;           /* index into stc->disks[] (0),
                                    ** -1 once that disk is unmounted */
};

struct ufsd_stc {
    char            eye[8];         /* "**UFSD**"                   */
    unsigned        flags;          /* UFSD_ACTIVE / UFSD_QUIESCE   */
    ECB             wait_ecb;       /* reserved                     */
    UFSD_ANCHOR    *anchor;         /* AP-1b: CSA anchor, or NULL   */
    /* AP-1d: open disk array (STC-local, not CSA) */
    UFSD_DISK      *disks[UFSD_MAX_DISKS];
    unsigned        ndisks;
    /* #52: where each disk hangs in the tree, same indexing as
    ** disks[].  Filled at mount time, read per directory entry. */
    UFSD_MOUNTPT    mountpt[UFSD_MAX_DISKS];
    /* #64: counters that must not live in module storage.  UFSD is
    ** linked AC(1); fetched from an APF-authorized library it lands in
    ** subpool 252 KEY 0, and the STC runs problem state key 8 -- so a
    ** store into a C static abends S0C4.  This block is a main() local
    ** (key 8) and is reachable from anywhere via anchor->server_stc. */
    unsigned        ddn_seq;        /* DYNALLOC DD name sequence    */
    unsigned        sess_serial;    /* session token serial         */
    UFSD_BADSESS    badsess[UFSD_BADSESS_SLOTS]; /* refusals per ASID (#313) */
    /* The block buffer of ufsdbc.h: one for all mounts, created when the
    ** first disk that wants it is mounted. bc_max is its bound, 0 = default. */
    UFSD_BCACHE    *bcache;
    unsigned        bc_max;
    /* The group cache and indirect buffer of ufsdcg.h, the same way:
    ** cg_max is CGBUF(), 0 = default. */
    UFSD_CGCACHE   *cgcache;
    unsigned        cg_max;
    /* The SVC number of the configuration (SVC NUMBER(), default
    ** UFSD_SVC_DEFAULT): read by ufsd_ufs_init, taken by main() once
    ** everything else is ready. */
    unsigned        svc_no;
    /* The parked FLOCK requests (ufsdflk.h): one allocation, made at start.
    ** flk_ecb is posted by the timer that makes the server look again at
    ** the owners of the sessions while a request is parked; flk_due is the
    ** time() of the next look, kept apart from the timer so that requests and
    ** operator commands, each of which wakes the loop, do not push it back. */
    UFSD_FLKTAB    *flk;
    ECB             flk_ecb;
    unsigned        flk_due;
    /* 1 while the main task is inside a request or an operator command.
    ** The ESTAE routine reads it: what a request that did not finish left
    ** in the caches of a format 2 disk is not written (#272). */
    unsigned        busy;
    /* /etc/passwd and /etc/group (UFSD#IDN), read at start and on REFRESH;
    ** NULL: no entry, every unauthorized caller is nobody (#288). */
    UFSD_IDTAB     *idtab;
};

/* ============================================================
** AP-1b: CSA Anchor Block  (~512 bytes, GETMAIN SP=241)
**
** Located via SSCT->ssctsuse, and by the SVC routine through the word at
** its entry + 4. Eye catcher "UFSDANCR".
** ============================================================ */

/* Anchor flags (same bit positions as STC flags for consistency) */
#define UFSD_ANCHOR_ACTIVE   0x80000000U
#define UFSD_ANCHOR_QUIESCE  0x40000000U
#define UFSD_ANCHOR_TRACE_ON 0x20000000U  /* AP-1f: trace ring enabled */

/* ============================================================
** CDS-protected pool head (issue #142)
**
** Head of a free chain plus a tag that is bumped on every pop and
** push.  The pair is changed only with CDS (compare double and
** swap), so a pop whose snapshot went stale -- another CPU popped
** the same block and pushed it back, head unchanged but its
** successor not (ABA) -- fails the compare on the tag instead of
** handing one block to two owners.
**
** Must sit on a doubleword boundary: CDS on anything else is a
** specification exception (S0C6).  The compiler pads the member into
** place inside the anchor (UFSD#CSA asserts the offsets at compile
** time), and GETMAIN returns the anchor doubleword aligned.
** ============================================================ */
struct ufspool {
    void           *head;           /* first free item, NULL = empty */
    unsigned        tag;            /* bumped on every pop and push  */
} __attribute__((aligned(8)));

/* Anchor layout version.  1: single-word CS heads (free_head,
** buf_free).  2: CDS pool heads (req_pool, buf_pool), appended at the
** end of the anchor; every field of version 1 keeps its offset.  3: the
** SVC transport (UFSDSVC, plan-2.0 step C): the SVC fields at the end;
** the SSVT and the SSI router module are gone, their words are kept so
** no offset moves.  A client checks it before it issues the SVC. */
#define UFSD_ANCHOR_VERSION  3

struct ufsd_anchor {
    char            eye[8];         /* "UFSDANCR"                  */
    unsigned        version;        /* UFSD_ANCHOR_VERSION         */
    unsigned        flags;          /* UFSD_ANCHOR_*               */

    ECB             server_ecb;     /* master ECB: STC WAIT target */

    /* Request Queue (lock-free, many clients / one server, UFSD#RQ).
    ** Clients push onto req_head (LIFO, one CS).  The server swaps the
    ** whole chain out of req_head, turns it into FIFO order and keeps it
    ** in req_ready, which only the server touches. */
    UFSREQ         *req_head;       /* newest first; clients CS-push */
    UFSREQ         *req_ready;      /* oldest first; server only     */

    /* Free Request Pool.  The head is req_pool at the end of the
    ** anchor since version 2; this word is unused but keeps the
    ** offsets of everything behind it, so the reclaim of a
    ** predecessor's anchor (UFSD#RCL) reads the layout it was
    ** written with. */
    UFSREQ         *rsv_free_head;
    unsigned        free_count;     /* diagnostics only            */
    unsigned        total_reqs;

    /* 4K Buffer Pool; head is buf_pool, as above */
    UFSBUF         *rsv_buf_free;
    unsigned        buf_count;      /* diagnostics only            */
    unsigned        buf_total;

    /* Session + Global File Tables (pointers, arrays in STC space) */
    UFSD_SESSION   *sessions;
    unsigned        max_sessions;
    UFSD_GFILE     *gfiles;
    unsigned        max_gfiles;

    /* Trace Ring Buffer */
    UFSD_TRACE     *trace_buf;      /* pointer into CSA            */
    unsigned        trace_next;     /* next write index (wraps)    */
    unsigned        trace_size;     /* ring capacity in entries    */

    /* Statistics */
    unsigned        stat_requests;
    unsigned        stat_errors;
    unsigned        stat_posts_saved; /* conditional POST savings  */

    /* AP-1b: the SSCT that lets a client and the next start find this
    ** anchor.  It has no SSVT since version 3: nothing is routed through it. */
    SSCT           *ssct;
    void           *rsv_ssvt;       /* the SSVT of version 1 and 2, unused  */

    /* AP-1b: base pointers for pool freemain.
    ** Individual items must NOT be freed; only these base pointers
    ** free the entire contiguous pool allocation. */
    UFSREQ         *req_pool_base;
    UFSBUF         *buf_pool_base;

    /* The SVC routine module (UFSDSVC) loaded into CSA */
    void           *svc_lpa;        /* module base (freemain)                */
    unsigned        svc_size;       /* module size in bytes                  */

    /* AP-1c: was the CS mutex serialising the enqueue (#159: the queue
    ** is lock-free now).  Unused; keeps the offsets of what follows. */
    unsigned        rsv_req_lock;

    /* AP-1c: STC ASCB pointer (for __xmpost from client address space) */
    void           *server_ascb;    /* STC ASCB, set at startup              */

    /* AP-1e: STC pointer (for file dispatch access to stc->disks[]) */
    void           *server_stc;     /* UFSD_STC *, set at startup            */

    /* Issue #30: count of callers currently executing inside the SVC
    ** routine.  Incremented (CS) before the routine looks at anything else,
    ** decremented on every way out.  Shutdown clears UFSD_ANCHOR_ACTIVE,
    ** wakes the parked callers and drains this to zero before it frees any
    ** CSA.  The field offsets are shared with UFSDSVC and UFSDCLNP: all
    ** three load modules must be rebuilt and deployed together. */
    unsigned        inflight;

    /* Issue #142: CDS-protected heads of the two free pools.
    ** Doubleword aligned (see struct ufspool).  Appended, so no
    ** version 1 offset moves; a version 1 anchor ends before them
    ** and must never be written here. */
    UFSPOOL         req_pool;       /* free UFSREQ chain           */
    UFSPOOL         buf_pool;       /* free UFSBUF chain           */

    /* Version 3: the SVC slot.  What a client reads to find the number
    ** (svc_no), and what the stop, the ESTAE and the reclaim need to give
    ** the slot back (svc_slot, svc_saved: the eight bytes found there). */
    unsigned        svc_no;         /* SVC number taken, 0 = none  */
    unsigned        svc_taken;      /* 1 until the entry is put back */
    void           *svc_epa;        /* entry point written to it   */
    void           *svc_slot;       /* the SVCENTRY of svc_no      */
    unsigned        svc_saved[2];   /* the entry as it was found   */
};

/* ============================================================
** AP-1b: Request Block  (320 bytes, pre-allocated in CSA pool)
**
** Allocated by the SVC routine in the caller's address space from the
** free pool in the CSA anchor. Chain pointer (next) used for
** both the free pool and the active request queue.
**
** client_ecb_ptr points to the ECB inside this block (ecb), in CSA.
** The SVC routine WAITs on it in supervisor state, which is legal on a
** key-0 ECB; a pointer the caller supplied could not be trusted with a
** key-0 store.  The STC posts it via __xmpost (CVT0PT01).
**
** state says who owns the block while a caller is parked: the routine
** sets UFSREQ_S_PARKED before it queues the block, the server moves it to
** UFSREQ_S_DONE with a CS and only then posts, and the stop or the ESTAE
** moves what is still parked to UFSREQ_S_STOP and posts that.  Whoever
** loses the CS does not post.
**
** A caller whose task ends while it is in the routine (CANCEL, DETACH, a
** program check) runs the routine's recovery exit (#307).  The exit gives
** back what is the routine's to give.  A block the server still has it
** hands over with a CS: PARKED to ABANDONED (the server releases it when
** it has the block in its hands again and posts nobody), or DONE to
** ORPHANED when the answer's POST has not arrived yet (the server
** releases it once the ECB says posted).  Both keep their in-flight
** count until then.  A STOP whose POST has not arrived becomes ORPHANED
** the same way, and the stop counts it down once it has (ufsd_svc_wake).
**
** A server that ends between its CS and its POST (ESTAE, or nothing at all)
** would leave the caller waiting for good.  Both sides that post set
** post_due before the CS and clear it after the POST; ufsd_svc_wake posts
** what is left due.  A DONE block it claims that way moves to STOP and does
** not go back to the pool, whether its POST was issued or not: the routine
** takes an answered block back only by its own CS from DONE to FREE.
** ============================================================ */

#define UFSREQ_S_FREE       0U   /* in the pool, or claimed and not queued  */
#define UFSREQ_S_PARKED     1U   /* queued or in service, caller waiting    */
#define UFSREQ_S_DONE       2U   /* answered, caller to collect             */
#define UFSREQ_S_STOP       3U   /* server going away, caller told so       */
#define UFSREQ_S_ABANDONED  4U   /* caller gone, the server releases it     */
#define UFSREQ_S_ORPHANED   5U   /* caller gone, POST still on its way      */

/* Function codes */
#define UFSREQ_MIN          0x0001U
#define UFSREQ_PING         0x0001U  /* AP-1c: round-trip test       */
#define UFSREQ_SESS_OPEN    0x0010U  /* AP-1d: open session          */
#define UFSREQ_SESS_CLOSE   0x0011U  /* AP-1d: close session         */
#define UFSREQ_SETUSER      0x0012U  /* set session identity (authorized callers only) */
#define UFSREQ_GETUSER      0x0013U  /* the identity of this session  */
#define UFSREQ_FOPEN        0x0020U  /* AP-1e: open file             */
#define UFSREQ_FCLOSE       0x0021U  /* AP-1e: close file            */
#define UFSREQ_FREAD        0x0022U  /* AP-1e: read file             */
#define UFSREQ_FWRITE       0x0023U  /* AP-1e: write file            */
#define UFSREQ_FSEEK        0x0024U  /* AP-1e: seek (deferred)       */
#define UFSREQ_FTRUNCATE    0x0025U  /* set the size of an open file */
#define UFSREQ_FLOCK        0x0026U  /* whole-file advisory lock (ufsdflk.h) */
#define UFSREQ_MKDIR        0x0030U  /* AP-1e: make directory        */
#define UFSREQ_CHGDIR       0x0031U  /* AP-1e: change directory      */
#define UFSREQ_RMDIR        0x0032U  /* AP-1e: remove directory      */
#define UFSREQ_REMOVE       0x0033U  /* AP-1e: remove file           */
#define UFSREQ_SYMLINK      0x0036U  /* create a symbolic link       */
#define UFSREQ_RENAME       0x0034U  /* rename within one filesystem */
#define UFSREQ_LINK         0x0035U  /* hard link                    */
#define UFSREQ_REMOVEAT     0x0037U  /* REMOVE of one entry of an open directory */
#define UFSREQ_RMDIRAT      0x0038U  /* RMDIR of one entry of an open directory  */
#define UFSREQ_DIROPEN      0x0040U  /* AP-1f: open directory            */
#define UFSREQ_DIRREAD      0x0041U  /* AP-1f: read directory entry      */
#define UFSREQ_DIRCLOSE     0x0042U  /* AP-1f: close directory handle    */
#define UFSREQ_DIRNAME      0x0043U  /* the whole name of a long entry   */
#define UFSREQ_LDIROPEN     0x0044U  /* DIROPEN, final symlink not followed */
#define UFSREQ_DIROPENAT    0x0045U  /* DIROPEN of one entry of an open dir */
#define UFSREQ_GETCWD       0x0050U  /* AP-1f: get current work dir  */
#define UFSREQ_STAT         0x0060U  /* stat file/dir metadata       */
#define UFSREQ_READLINK     0x0061U  /* read the target of a symlink */
#define UFSREQ_LSTAT        0x0062U  /* stat, final symlink not followed */
#define UFSREQ_UTIME        0x0063U  /* set access and modify time   */
#define UFSREQ_STATFS       0x0064U  /* filesystem totals            */
#define UFSREQ_CHMOD        0x0065U  /* set the permission bits (ufsdprm.h) */
#define UFSREQ_CHOWN        0x0066U  /* set owner and group          */
#define UFSREQ_MAX          0x00FFU

/* Return codes (shared with libufs.h) */
#include "ufsdrc.h"

#define UFSREQ_MAX_INLINE   256  /* max bytes in data[] field        */

struct ufsreq {
    char            eye[8];         /* "UFSREQ__"                  */
    UFSREQ         *next;           /* free pool or queue chain    */
    ECB            *client_ecb_ptr; /* -> ecb below, in this block  */
    void           *client_ascb;    /* client ASCB (for cleanup)   */
    unsigned        func;           /* function code (UFSREQ_*)   */
    unsigned        session_token;  /* client session ID           */
    unsigned        client_asid;    /* caller ASID (for cleanup)   */
    char            client_jobid[8];/* caller's JES job id, 0s: unknown; on
                                    ** every request (#313) */
    int             rc;             /* return code                 */
    int             errno_val;      /* errno                       */
    unsigned        data_len;       /* bytes used in data[]        */
    UFSBUF         *buf;            /* 4K pool buffer (or NULL)    */
    char            data[UFSREQ_MAX_INLINE]; /* inline parm/result */
    ECB             ecb;            /* the caller's WAIT target (CSA)   */
    unsigned        state;          /* who owns the block while parked  */
    /* Who the caller is, stamped by the SVC routine in supervisor state
    ** from the caller's own control blocks (plan-2.0 C.2 step 3, C.3).  The
    ** caller supplies none of it, and the routine clears both before it
    ** decides. */
    char            client_user[8]; /* the user id of the address space's
                                    ** ACEE, blank padded, upper case as
                                    ** the ACEE has it; all zero: no ACEE,
                                    ** or an authorized caller, whose
                                    ** identity is its SETUSER (#288)       */
    unsigned        client_flags;   /* UFSREQ_CF_*                          */
    unsigned        post_due;       /* the block has been claimed for a POST
                                    ** that may not have been issued yet
                                    ** (ufsd_complete, ufsd_svc_wake)       */
}; /* 336 bytes */

/* client_flags: the caller is authorized, by any of: the job step is APF
** authorized (JSCBAUTH), the SVC was issued in supervisor state, or the
** PSW key of the SVC was 0 to 7.  Only an authorized caller may act for
** someone else (SETUSER). */
#define UFSREQ_CF_AUTH      0x80000000U

/* ============================================================
** AP-1b: 4K Data Buffer  (pre-allocated in CSA pool)
**
** Used for fread/fwrite > 256 bytes. Chunked for > 4K.
** ============================================================ */

struct ufsbuf {
    UFSBUF         *next;           /* free chain                  */
    char            data[4096];
};

/* ============================================================
** AP-1b: Trace Ring Buffer Entry  (16 bytes)
**
** Ring in CSA: 256 entries = 4K (standard), 1024 = 16K (debug).
** Wrap-around; oldest entries overwritten silently.
** ============================================================ */

/* Trace event codes */
#define UFSD_T_REQUEST      0x0001U  /* request received            */
#define UFSD_T_COMPLETE     0x0002U  /* request completed           */
#define UFSD_T_SESS_OPEN    0x0010U  /* session opened              */
#define UFSD_T_SESS_CLOSE   0x0011U  /* session closed              */
#define UFSD_T_SESS_ABEND   0x0012U  /* session cleanup after abend */
#define UFSD_T_MODIFY       0x0020U  /* operator MODIFY command     */
#define UFSD_T_FLKPARK      0x0030U  /* a FLOCK request was parked  */
#define UFSD_T_CORRUPT      0x00F0U  /* corrupt request block       */
#define UFSD_T_BADFUNC      0x00F1U  /* invalid function code       */
#define UFSD_T_BADSESS      0x00F2U  /* invalid session token       */
#define UFSD_T_BADREPT      0x00F3U  /* repeated BADSESS from one address
                                     ** space: token = ASID, rc = count (#313) */

struct ufsd_trace {
    unsigned        timestamp;      /* STCK low word (TOD)         */
    unsigned short  func;           /* event code (UFSD_T_*)       */
    unsigned short  rc;             /* return code                 */
    unsigned        session_token;  /* session that caused event   */
    unsigned        asid;           /* address space ID            */
}; /* exactly 16 bytes */

/* ============================================================
** AP-1d: Session Table  (STC address space, not CSA)
**
** Max 64 concurrent sessions. Token = index | validation byte.
** ============================================================ */

#define UFSD_MAX_FD         64   /* max open files per session     */

/* Identity of a session (plan-2.0 C.3): a uid, a primary gid and up to
** UFSD_ID_MAXGRP supplementary gids.  idsrc says where they came from. */
#define UFSD_ID_MAXGRP      16
#define UFSD_ID_NOBODY      65534U  /* uid and gid of nobody           */
#define UFSD_ID_SRC_NOBODY  0       /* no ACEE, or no entry: nobody    */
#define UFSD_ID_SRC_ACEE    1       /* the ACEE user id, mapped        */
#define UFSD_ID_SRC_SETUSER 2       /* set by an authorized caller     */

/* GETUSER answers this many bytes (ufsd#ids.c has the layout). */
#define UFSD_GETUSER_RLEN   92U
#define UFSD_MAX_SESSIONS   64   /* max concurrent sessions        */

/* AP-1b: CSA pool sizes */
#define UFSD_REQ_POOL_COUNT  32  /* pre-allocated request blocks   */
#define UFSD_BUF_POOL_COUNT  16  /* pre-allocated 4K buffers       */
#define UFSD_TRACE_SIZE     256  /* trace ring buffer entries      */

/* Per-session file descriptor flags */
#define UFSD_FD_UNUSED      0xFFFFFFFFU  /* slot is free            */
#define UFSD_FD_READ        0x80000000U
#define UFSD_FD_WRITE       0x40000000U
#define UFSD_FD_APPEND      0x20000000U

struct ufsd_fd {
    unsigned        gfile_idx;      /* index into global file table */
    unsigned        flags;          /* UFSD_FD_*                    */
};

/* Session flags */
#define UFSD_SESS_ACTIVE    0x80000000U
#define UFSD_SESS_CLEANUP   0x40000000U  /* being cleaned up (abend) */

struct ufsd_session {
    char            eye[8];         /* "UFSDSESS"                  */
    unsigned        token;          /* session token               */
    unsigned        client_asid;    /* client address space        */
    unsigned        flags;          /* UFSD_SESS_*                 */
    void           *ufs;            /* server-side UFS handle      */
    /* The identity (plan-2.0 C.3, #288).  One run of UFSD_GETUSER_RLEN bytes
    ** from uid on: it is what GETUSER answers, as it stands. */
    unsigned        uid;            /* numeric identity                */
    unsigned        gid;            /* primary group                   */
    unsigned        groups[UFSD_ID_MAXGRP]; /* supplementary groups    */
    unsigned char   ngroups;        /* how many of them are in use     */
    unsigned char   idsrc;          /* UFSD_ID_SRC_*                   */
    char            owner[9];       /* client userid + NUL: what a mount's
                                    ** OWNER() checks */
    char            group[9];       /* the name of gid, or empty       */
    UFSD_OWNER      who;            /* what the open knew of the client (#228) */
    UFSD_FD         fd_table[UFSD_MAX_FD];
};

/* ============================================================
** AP-1e: Global Open File Table  (STC address space, not CSA)
**
** Max 256 entries. Refcount tracks sessions referencing a file.
** In Phase 1 refcount is always 1 (no fork, no shared fds).
** ============================================================ */

#define UFSD_MAX_GFILES     256  /* max global open files          */

/* DIRREAD response layout in req->data[] / resp_data[]:
**   [0..3]  = ino (unsigned, 0 = end of directory)
**   [4..7]  = filesize (unsigned)
**   [8..9]  = mode (unsigned short)
**   [10..11]= nlink (unsigned short)
**   [12..71]= name (60 bytes, NUL-terminated)
**   [72..79]= mtime (mtime64_t, 8 bytes, ms since epoch)
**   [80..88]= owner (9 bytes, NUL-terminated)
**   [89..97]= group (9 bytes, NUL-terminated)
** Total: 98 bytes
**
** A name over UFSD_NAME_MAX (59) characters, which only a format 2 directory
** can hold, is cut to 59 in [12..71] and the response is UFSD_DIRREAD_RLEN_LONG
** bytes: the same 98, then
**   [98..101] = where the entry is (unsigned): the position to give DIRNAME
** A STAT or LSTAT of such a name answers the same length with
** UFSD_STAT_NOTOKEN in [98..101]: the name is the last component of the path
** the client asked for.  A client that does not look at the length sees the
** name cut, which is what it saw before there were such names.
**
** DIRNAME req: [0..3]=dir_fd(int), [4..7]=position (the one DIRREAD gave)
**         rsp: the name of the entry that starts at or after the position,
**              NUL-terminated, at most UFSD_NAME_MAX_ANY + 1 bytes
**
** DIROPENAT, REMOVEAT and RMDIRAT req: [0]=directory fd (one byte), from [1]
**         the name of one entry, without a NUL; data_len - 1 is its length.
**         A byte for the fd, so that a name of 255 characters fits.  rsp as
**         DIROPEN, REMOVE and RMDIR. */
#define UFSD_DIRREAD_RLEN       98U
#define UFSD_DIRREAD_RLEN_LONG  102U
#define UFSD_STAT_NOTOKEN       0xFFFFFFFFU

/* The permission bits a new file or directory is asked to have (plan-2.0 C.5):
** FOPEN carries them in the mode word, MKDIR as a word behind the NUL of the
** path.  Without them a file is made rw-r--r-- and a directory rwxr-xr-x.
**   FOPEN  mode word: UFSD_OPEN_PERM set, the bits in UFSD_OPEN_PERM_SHIFT..
**          (the 12 bits of a mode: setuid, setgid, sticky and rwxrwxrwx); a
**          path of 252 to 255 characters, whose mode is one byte, carries none
**   MKDIR  path, NUL, then one unsigned: the bits (data_len says whether it
**          is there)
** CHMOD request: [0..3] the permission bits (0 to 07777), [4..] path
** CHOWN request: [0..3] uid, [4..7] gid, each UFSD_PRM_NOID to leave it, [8..]
**   path.  Both follow a symbolic link in the last component.
** RENAME and LINK request in req->data[]:
**   [0..]   old path (NUL-terminated), then the new path (NUL-terminated)
** UTIME request:
**   [0..3]  flags: UFSD_UTIME_ATIME and/or UFSD_UTIME_MTIME say which of the
**           two times follow as given; a time not given is the current time
**   [4..11] access time (mtime64_t, ms since epoch)
**   [12..19] modification time (mtime64_t)
**   [20..]  path (NUL-terminated)
** STATFS request: [0..] path.  Response, UFSD_STATFS_RLEN bytes, each an
**   unsigned:
**   [0..3]  block size in bytes
**   [4..7]  data blocks of the filesystem
**   [8..11] free data blocks
**   [12..15] inodes the filesystem can hold (inode 1 is reserved)
**   [16..19] free inodes
**   [20..23] longest file name of the filesystem (ufsd_fs_name_max)
**   [24..27] mount flags: UFSD_STFS_* */
#define UFSD_UTIME_ATIME    0x01U
#define UFSD_UTIME_MTIME    0x02U
#define UFSD_UTIME_PATH     20U
#define UFSD_STATFS_RLEN    28U
#define UFSD_STFS_RDONLY    0x01U  /* mounted read-only                   */
#define UFSD_STFS_OWNER     0x02U  /* mount restricted to one owner       */

/* Global file flags */
#define UFSD_GF_USED        0x80000000U
#define UFSD_GF_DIR         0x20000000U  /* AP-1f: directory handle */
#define UFSD_GF_LSHARED     0x08000000U  /* holds a shared lock (ufsdflk.h)    */
#define UFSD_GF_LEXCL       0x04000000U  /* holds an exclusive lock            */
#define UFSD_GF_LOCKED      (UFSD_GF_LSHARED | UFSD_GF_LEXCL)
#define UFSD_GF_GONE        0x02000000U  /* directory handle whose directory is
                                         ** removed: ino is no longer it      */

struct ufsd_gfile {
    char            eye[8];         /* "UFSDGFIL"                  */
    unsigned        flags;          /* UFSD_GF_*                   */
    int             disk_idx;       /* index into stc->disks[], -1
                                    ** once that disk is unmounted  */
    unsigned        ino;            /* UFS inode number            */
    unsigned        position;       /* current file offset (bytes) */
    unsigned        open_mode;      /* UFSD_OPEN_* flags           */
    unsigned        refcount;       /* always 1 in Phase 1         */
};

/* ============================================================
** The parameter list of the SVC
**
** R1 points to one of these in the caller's storage.  The caller fills
** eye, func, token, data_len and data[] (and buf_ptr and buf_len for a 4K
** transfer); the SVC routine fills rc, errno_val, data_len and data[] with
** the answer and stores into buf_ptr for an FREAD.  Every access to it is
** made in the caller's own storage key, never in key 0 (UFSDSVC, plan-2.0
** C.2), and the routine looks at buf_ptr only for UFSREQ_FREAD and
** UFSREQ_FWRITE.  The layout is mirrored by asm/ufsdsvc.asm; UFSD#SVC
** checks every offset before it installs the routine.
** ============================================================ */

#define UFSCALL_EYE      "UFSC"

typedef struct ufscall  UFSCALL;
struct ufscall {
    char            eye[4];         /* "UFSC"                           */
    unsigned        func;           /* UFSREQ_* function code           */
    unsigned        token;          /* session token (0 = no session)   */
    int             rc;             /* return code (output)             */
    int             errno_val;      /* errno (output)                   */
    unsigned        data_len;       /* bytes used in data[]             */
    char            data[UFSREQ_MAX_INLINE]; /* parameters / result    */
    void           *buf_ptr;        /* client buffer for 4K transfers:
                                    ** FREAD: destination in caller AS
                                    ** FWRITE: source in caller AS
                                    ** NULL = use inline data[] path    */
    unsigned        buf_len;        /* capacity of buf_ptr, at most 4096 */
};

/* What the SVC routine returns in R15: 0 when the server answered (then
** rc in the parameter list is the server's), else one of these and the
** parameter list is untouched. */
#define UFSCALL_RC_DOWN     UFSD_RC_CORRUPT   /* no server, or going away   */
#define UFSCALL_RC_NOREQ    UFSD_RC_NOREQ     /* no free request block      */
#define UFSCALL_RC_INVALID  UFSD_RC_INVALID   /* eye, length or range wrong */

/* The SVC: installed by UFSD at start, 238 unless SVC NUMBER() says
** otherwise (register in ~/repos/mvs/.workspace/context/svc.md). */
#define UFSD_SVC_DEFAULT    238U

/* The subsystem name of the SSCT: the directory a client finds the anchor
** (and so the SVC number) by, and the next start finds an orphan by.  No
** SSVT hangs on it.  "UFS1" was the name of the SSI of 1.x, and a client of
** 1.x asks IEFSSREQ for that name: it finds nothing and fails at its first
** request.  The name must not match the procedure name (UFSD): while a
** subsystem of that name is registered, `S UFSD` goes down the master
** subsystem start path (#55).  Deliberately not "UFSC": the eye catcher of
** the parameter list. */
#define UFSD_SSNAME     "UFS2"

/* ============================================================
** Function Prototypes
** ============================================================ */

/* ufsd#cmd.c (AP-1a) */
int  ufsd_process_cib(UFSD_STC *ufsd, CIB *cib);

/* ufsd.c (AP-1a) */
/* Shutdown modes for ufsd_shutdown().
**
** UFSD_SHUT_NORMAL  clean STOP (/P, SHUTDOWN) or startup failure:
**                   clear ANCHOR_ACTIVE and set ANCHOR_QUIESCE, wake the
**                   parked callers, drain in-flight clients, give the SVC
**                   slot back, then release CSA.  Where the CSA is kept,
**                   ANCHOR_QUIESCE is taken off at the end (#577).  The
**                   ESTAE stays for it and only shuts the door (#604).
** UFSD_SHUT_ABEND   ESTAE recovery path: clear ANCHOR_ACTIVE, give the SVC
**                   slot back (the step whose absence costs an IPL) and
**                   wake the parked callers, in this order
**                   (ufsd_svc_close).  No drain (STIMER under
**                   RTM is unsafe) and no CSA release -- the state of
**                   in-flight clients is unknown, and freeing CSA
**                   that a foreign PSW may be executing is exactly
**                   the S0C4 this fix is meant to prevent.
**                   The next start reclaims the CSA (ufsd_reclaim,
**                   #49); UFSDCLNP is the standalone fallback. */
#define UFSD_SHUT_NORMAL  0
#define UFSD_SHUT_ABEND   1

void ufsd_shutdown(UFSD_STC *ufsd, int mode);

/* ufsd#rcl.c (#49) -- orphaned predecessor reclaim, shared by UFSD
** startup and the standalone UFSDCLNP utility.
**
** Finds a registered UFSD_SSNAME SSCT and, unless it belongs to a UFSD
** that is still running or stopping, quiesces and frees it: clear
** ANCHOR_ACTIVE, wake the parked callers, drain inflight with the SVC
** routine still present, give the SVC slot back, then deregister and free
** all CSA.
**
** Still there is decided in two steps (#53, #577).  ANCHOR_ACTIVE is set
** while the server serves.  A normal stop clears it and sets ANCHOR_QUIESCE
** in the same store, and takes that off only when it keeps the CSA and is
** through with it.  With neither flag the anchor is an orphan, or given up.
** A SET flag is not proof of a live server -- an instance killed before its
** ESTAE ran, or in the middle of its stop, leaves it set -- so the anchor's
** server_ascb is looked up in the ASVT to tell the two apart:
**
**   neither flag                          reclaim
**   flag + server_ascb assigned           UFSD_RECLAIM_ACTIVE
**   flag + server_ascb not in the ASVT    reclaim (orphan after FORCE)
**   flag + server_ascb is the caller's    reclaim (SQA handed us the
**                                         predecessor's ASCB block)
**   flag + no ASCB to look up             UFSD_RECLAIM_ACTIVE unless
**                                         `force`
**
** `force` (UFSDCLNP) therefore skips only that last, undecidable case;
** a server that is running or stopping is off limits to both callers.
** Caller must be APF authorized and not under RTM. */
/* Liveness states behind that table.  ufsd_server_state() is exported
** for TSTUFSRC (test/mvs/tstufsrc.c): the DEAD and UNKNOWN branches are
** the half of the guard a host test cannot reach, and the operator
** action that would produce them for real -- FORCE -- needs master
** console authority. */
#define UFSD_SRV_DEAD         0     /* ASCB belongs to no address space  */
#define UFSD_SRV_LIVE         1     /* ASCB assigned -- server running   */
#define UFSD_SRV_UNKNOWN      2     /* nothing to check the ASCB against */

int ufsd_server_state(UFSD_ANCHOR *anchor)                           asm("UFSD@SRV");

#define UFSD_RECLAIM_NONE     0     /* no UFSD SSCT registered           */
#define UFSD_RECLAIM_DONE     1     /* orphaned predecessor reclaimed    */
#define UFSD_RECLAIM_ACTIVE   2     /* live (or undecidable); untouched  */
#define UFSD_RECLAIM_FAIL   (-1)    /* cannot enter supervisor state     */

int ufsd_reclaim(int force)                                          asm("UFSD@RCL");

/* ufsd#csa.c (AP-1b) */
UFSD_ANCHOR *ufsd_anchor_alloc(void)                                 asm("UFSD@ANA");
void         ufsd_anchor_free(UFSD_ANCHOR *anchor)                   asm("UFSD@ANF");
int          ufsd_csa_init(UFSD_ANCHOR *anchor)                      asm("UFSD@CAI");
void         ufsd_csa_free(UFSD_ANCHOR *anchor)                      asm("UFSD@CAF");

/* ufsd#pol.c -- CDS pop/push on a UFSPOOL (portable, host-tested).
** link_off: offset of the chain word inside an item.  Key-0 callers:
** the items live in CSA. */
void *ufsd_pool_pop(UFSPOOL *pool, unsigned link_off)                asm("UFSD@PPO");
void  ufsd_pool_push(UFSPOOL *pool, void *item, unsigned link_off)   asm("UFSD@PPU");

/* ufsd#cds.c -- the one machine-dependent step.  Stores (new_head,
** new_tag) into *pool only if *pool still equals *expect.  Returns 0
** when it did; 1 when it did not, and then *expect is what *pool held.
** Atomic over all 8 bytes; *pool must be doubleword aligned. */
int ufsd_pool_cds(UFSPOOL *pool, UFSPOOL *expect,
                  void *new_head, unsigned new_tag)                  asm("UFSD@PCD");

/* ufsd#buf.c — buffer pool alloc/free (split from ufsd#csa.c) */
UFSBUF      *ufsd_buf_alloc(UFSD_ANCHOR *anchor)                     asm("UFSD@BFA");
void         ufsd_buf_free(UFSD_ANCHOR *anchor, UFSBUF *buf)         asm("UFSD@BFF");

/* ufsd#sct.c (AP-1b): the SSCT that names the anchor; no SSVT */
int  ufsd_ssct_init(UFSD_ANCHOR *anchor)                             asm("UFSD@SSI");
void ufsd_ssct_free(UFSD_ANCHOR *anchor)                             asm("UFSD@SSF");

/* ufsd#svc.c -- the SVC transport: the routine in CSA and the table slot.
** All of them need APF authorization.
**
** ufsd_svc_load    load UFSDSVC into CSA and patch the anchor address into
**                  its word at +4; the routine cannot be reached yet
** ufsd_svc_take    check that slot n still holds the invalid-SVC entry
**                  and reserve it; 0 = taken, -1 = refused (message issued)
** ufsd_svc_restore give the slot back if it is ours: 1 = given back,
**                  0 = nothing written (svc_taken stays set if the entry
**                  is no longer ours), -1 = key 0 unreachable.  Safe from
**                  an ESTAE (no message, no wait)
** ufsd_svc_close   the door shut by an abend, in one key-0 window: ACTIVE off,
**                  the slot back, the parked callers told, QUIESCE off (the
**                  ESTAE, also of a stop that does not end; a stop that keeps
**                  the CSA)
** ufsd_client_alive is the caller's address space of a request still there?
** ufsd_svc_wake    tell every parked caller that there will be no answer;
**                  the caller holds key 0; returns how many it told
** ufsd_svc_unload  free the module
*/
int  ufsd_svc_load(UFSD_ANCHOR *anchor)                              asm("UFSD@VLD");
int  ufsd_svc_take(UFSD_ANCHOR *anchor, unsigned n)                  asm("UFSD@VTK");
int  ufsd_svc_restore(UFSD_ANCHOR *anchor)                           asm("UFSD@VRS");
int  ufsd_svc_close(UFSD_ANCHOR *anchor)                              asm("UFSD@VCL");
int  ufsd_client_alive(const UFSREQ *req)                            asm("UFSD@VCA");
unsigned ufsd_svc_wake(UFSD_ANCHOR *anchor)                              asm("UFSD@VWK");
void ufsd_svc_unload(UFSD_ANCHOR *anchor)                            asm("UFSD@VUL");

/* ufsd#trc.c (AP-1b) */
void ufsd_trace(UFSD_ANCHOR *anchor, unsigned short func,
                unsigned token, unsigned short rc)                   asm("UFSD@TRC");

/* ufsd#trc.c (AP-1f) */
void ufsd_trace_dump(UFSD_ANCHOR *anchor)                            asm("UFSD@TRD");

/* ufsd#rq.c -- the request queue (portable, host-tested).  Key-0 callers:
** the queue words and the requests are CSA.  The clients push in the SVC
** routine (asm/ufsdsvc.asm); pop returns the oldest request or NULL, and
** only the server may call it. */
UFSREQ *ufsd_rq_pop(UFSD_ANCHOR *anchor)                             asm("UFSD@RQO");

/* ufsd#rqc.c -- the one machine-dependent step.  Stores new_val into *word
** only if *word still equals *expect.  Returns 0 when it did; 1 when it did
** not, and then *expect is what *word held. */
int     ufsd_rq_cs(UFSREQ **word, UFSREQ **expect, UFSREQ *new_val)  asm("UFSD@RQC");

/* ufsd#que.c (AP-1c) */
UFSREQ *ufsd_dequeue(UFSD_ANCHOR *anchor)                            asm("UFSD@DEQ");
void    ufsd_dispatch(UFSD_ANCHOR *anchor, UFSREQ *req)              asm("UFSD@DSP");
void    ufsd_complete(UFSD_ANCHOR *anchor, UFSREQ *req)              asm("UFSD@CMP");
void    ufsd_abandon(UFSD_ANCHOR *anchor, UFSREQ *req)               asm("UFSD@ABN");
unsigned ufsd_sweep_orphans(UFSD_ANCHOR *anchor)                      asm("UFSD@ORP");
void    ufsd_flk_post(UFSD_ANCHOR *anchor, UFSREQ *req, int rc)      asm("UFSD@FKP");
void    ufsd_server_ecb_reset(UFSD_ANCHOR *anchor)                   asm("UFSD@ECR");

/* ufsd#ses.c (AP-1d) */
int           ufsd_sess_init(UFSD_ANCHOR *anchor)                    asm("UFSD@SIN");
void          ufsd_sess_free(UFSD_ANCHOR *anchor)                    asm("UFSD@SFR");
int           ufsd_sess_open(UFSD_ANCHOR *anchor, UFSREQ *req,
                             unsigned *out_token)                     asm("UFSD@SOP");
int           ufsd_sess_close(UFSD_ANCHOR *anchor, UFSREQ *req)      asm("UFSD@SCL");
void          ufsd_sess_list(UFSD_ANCHOR *anchor)                    asm("UFSD@SLS");
UFSD_SESSION *ufsd_sess_find(UFSD_ANCHOR *anchor, const UFSREQ *req)  asm("UFSD@SFN");
int           ufsd_sess_setuser(UFSD_ANCHOR *anchor, UFSREQ *req)  asm("UFSD@SSU");

/* UFSD#IDS: the identity of a session (plan-2.0 C.3, #288) */
void          ufsd_ident_open(UFSD_STC *stc, UFSD_SESSION *sess,
                              const UFSREQ *req)                   asm("UFSD@IDO");
int           ufsd_ident_setuser(UFSD_STC *stc, UFSD_SESSION *sess,
                                 const UFSREQ *req)                asm("UFSD@IDS");
unsigned      ufsd_sess_cleanup(UFSD_ANCHOR *anchor)               asm("UFSD@SCU");
int           ufsd_sess_alive(UFSD_ANCHOR *anchor, unsigned token) asm("UFSD@SAL");

/* ufsd#ini.c (AP-1d Step 2) */
int           ufsd_ufs_init(UFSD_STC *stc)                          asm("UFSD@UNI");
void          ufsd_ufs_term(UFSD_STC *stc, int abend)                  asm("UFSD@UNT");

/* ufsd#ini.c -- dynamic mount/unmount (DYNALLOC) */
int           ufsd_disk_mount_dyn(UFSD_STC *stc, const char *dsname,
                                  const char *mountpath, unsigned mode,
                                  const char *owner)                 asm("UFSD@DMD");
int           ufsd_disk_umount(UFSD_STC *stc,
                               const char *mountpath)                asm("UFSD@DUT");

/* ufsd#cfg.c (AP-3a) -- parmlib configuration */
int           ufsd_cfg_read(UFSD_CONFIG *cfg)                        asm("UFSD@CFR");
void          ufsd_cfg_free(UFSD_CONFIG *cfg)                        asm("UFSD@CFF");

/* ufsd#cfi.c -- the line source of ufsd_cfg_read(): a DD read with BSAM */
typedef struct ufsd_cfi UFSD_CFI;
UFSD_CFI     *ufsd_cfi_open(const char *ddname)                      asm("UFSD@CIO");
int           ufsd_cfi_gets(UFSD_CFI *cfi, char *line,
                            unsigned size)                           asm("UFSD@CIG");
void          ufsd_cfi_close(UFSD_CFI *cfi)                          asm("UFSD@CIC");

/* ufsd#blk.c (AP-1e) -- BDAM block I/O */
int  ufsd_blk_read(UFSD_DISK *disk, unsigned sector, void *buf)      asm("UFSD@BRD");
int  ufsd_blk_write(UFSD_DISK *disk, unsigned sector, void *buf)     asm("UFSD@BWR");

/* ufsd#bmp.c (#211) -- the walk state of a block map: a walk keeps the
** indirect blocks it has read.  The map itself is format 2's (ufsd#u1w.c). */
typedef struct ufsd_bmwalk {
    UFSD_DISK         *disk;
    const UFSD_DINODE *dino;
    char              *sbuf;     /* the last single indirect block read    */
    char              *dbuf;     /* the double indirect block              */
    char              *tbuf;     /* the triple indirect block (format 2)   */
    unsigned           sblk;     /* block number held in sbuf, 0 = none    */
    unsigned           dblk;     /* block number held in dbuf, 0 = none    */
    unsigned           tblk;     /* block number held in tbuf, 0 = none    */
    unsigned           check;    /* not 0: check each indirect pointer     */
} UFSD_BMWALK;

void ufsd_bmap_init(UFSD_BMWALK *w, UFSD_DISK *disk,
                    const UFSD_DINODE *dino)                         asm("UFSD@BMI");
void ufsd_bmap_reset(UFSD_BMWALK *w)                                 asm("UFSD@BMX");
void ufsd_bmap_end(UFSD_BMWALK *w)                                   asm("UFSD@BME");

/* ufsd#dir.c (AP-1e) -- directory and path operations */
int  ufsd_path_lookup(UFSD_DISK *disk, unsigned start_ino,
                      const char *path,
                      unsigned *out_parent_ino,
                      char *out_name,
                      unsigned *out_ino)                             asm("UFSD@PLU");
int  ufsd_mkdir_p(UFSD_DISK *disk, const char *path)                 asm("UFSD@MKP");

/* ufsd#gft.c (AP-1e) -- global file table */
int  ufsd_gft_init(UFSD_ANCHOR *anchor)                              asm("UFSD@GTI");
void ufsd_gft_free(UFSD_ANCHOR *anchor)                              asm("UFSD@GTF");
int  ufsd_gft_alloc(UFSD_ANCHOR *anchor, unsigned *out_idx)          asm("UFSD@GTA");
void ufsd_gft_release(UFSD_ANCHOR *anchor, unsigned idx)             asm("UFSD@GTR");

/* ufsd#fil.c (AP-1e) -- file operation dispatch */
int  ufsd_fil_dispatch(UFSD_ANCHOR *anchor, UFSD_SESSION *sess,
                       UFSREQ *req,
                       char *resp_data, unsigned *resp_data_len)      asm("UFSD@FDS");

/* ufsd#fil.c -- helpers the symbolic link handlers (ufsd#sym.c) share with
** the file handlers.  ufsd_req_string_ok: the NUL of the string at
** req->data[off] lies inside the data_len bytes the request carries.
** ufsd_check_write: UFSD_RC_OK, or why a write to disk is refused.
** ufsd_stamp: ctime, mtime and atime of dino set to now. */
int  ufsd_req_string_ok(const UFSREQ *req, unsigned off)             asm("UFSD@RSO");
int  ufsd_check_write(UFSD_DISK *disk, UFSD_SESSION *sess)           asm("UFSD@CKW");
int  ufsd_parent_check(UFSD_DISK *disk, const UFSD_SESSION *sess,
                       unsigned parent_ino, const UFSD_DINODE *entry,
                       UFSD_DINODE *pdino)                           asm("UFSD@CKP");
void ufsd_stamp(UFSD_DINODE *dino)                                   asm("UFSD@STP");

/* ============================================================
** ufsd#sym.c -- path resolution and symbolic links
**
** ufsd_resolve walks a path component by component and follows symbolic
** links (inodes of type UFSD_IFLNK, whose data is the target string).
** Links in the directory part of a path are always followed; the one in
** the last component only without UFSD_RES_NOFOLLOW.  A relative target is
** resolved against the directory that holds the link, an absolute one
** against the root of the tree -- through the mount table, so it may leave
** the filesystem the link is on.  After UFSD_MAX_LINKS links in one
** resolution it gives UFSD_RC_LOOP.  Nothing is cached: every link costs
** one block read.
**
** A relative path starts in ufs->cwd_ino.  0 there says that the current
** directory has been removed (ufsd_nam_dir_gone): UFSD_RC_NOFILE.
**
** The result mirrors what a handler needs to act on the last component:
**
**   ino         inode of the last component on r->disk; 0 when it does not
**               exist (the directory part does, else the rc is NOFILE)
**   parent_ino  directory that holds, or would hold, the last component;
**               0 for the root of a filesystem, which has none
**   name        the last component, "" for a root
**
** Returns UFSD_RC_OK, UFSD_RC_NOFILE (a directory component does not
** exist), UFSD_RC_NOTDIR (a directory component is not a directory),
** UFSD_RC_LOOP, UFSD_RC_NAMETOOLONG (a component over the name length of its
** filesystem, ufsd_fs_name_max, or
** the path grown past UFSD_RESOLVE_MAX by a link target) or UFSD_RC_IO.
** ============================================================ */
#define UFSD_RES_NOFOLLOW   0x00000001U  /* do not follow the last component */
#define UFSD_MAX_LINKS      8U           /* links per resolution             */
#define UFSD_RESOLVE_MAX    512U         /* longest path while resolving     */

typedef struct ufsd_resolved UFSD_RESOLVED;
struct ufsd_resolved {
    UFSD_DISK  *disk;                   /* filesystem of ino / parent_ino  */
    int         didx;                   /* its index in stc->disks[]       */
    unsigned    ino;                    /* last component, 0 = absent      */
    unsigned    parent_ino;             /* directory holding it, 0 = root  */
    char        name[UFSD_NAME_MAX_ANY + 1]; /* last component, "" = root  */
};

int  ufsd_resolve(UFSD_STC *stc, UFSD_UFS *ufs, const UFSD_SESSION *who,
                  const char *path, unsigned flags,
                  UFSD_RESOLVED *out)                                asm("UFSD@RSV");
int  ufsd_sym_symlink(UFSD_STC *stc, UFSD_SESSION *sess, UFSREQ *req,
                      char *resp_data, unsigned *resp_data_len)      asm("UFSD@SYL");
int  ufsd_sym_readlink(UFSD_STC *stc, UFSD_SESSION *sess, UFSREQ *req,
                       char *resp_data, unsigned *resp_data_len)     asm("UFSD@RDL");

/* ufsd#nam.c -- names and links: RENAME, LINK, UTIME, STATFS, and an open
** file that outlives its last name.
**
** ufsd_nam_dispatch   the four requests; NOTIMPL for any other code
** ufsd_nam_open_count how many open files (not directories) of this
**                     filesystem name this inode
** ufsd_nam_unlink     take one name away from an inode whose directory entry
**                     is already gone: nlink - 1, and at 0 the blocks and the
**                     inode go, unless a file is still open on it
** ufsd_nam_close      release a global file table entry; the last close of
**                     an inode with no name frees its blocks and the inode
** ufsd_nam_dir_nlink  one subdirectory more (delta > 0) or less in a
**                     directory's link count
** ufsd_nam_dir_gone   a directory has lost its name: the handles open on it
**                     get UFSD_GF_GONE, and a session that has it as its
**                     current directory gets cwd_ino 0 */
int  ufsd_nam_dispatch(UFSD_ANCHOR *anchor, UFSD_STC *stc,
                       UFSD_SESSION *sess, const UFSREQ *req,
                       char *resp_data, unsigned *resp_data_len)      asm("UFSD@NMD");
unsigned ufsd_nam_open_count(const UFSD_ANCHOR *anchor, int disk_idx,
                             unsigned ino)                            asm("UFSD@NMO");
int  ufsd_nam_unlink(UFSD_ANCHOR *anchor, int disk_idx, UFSD_DISK *disk,
                     unsigned ino, UFSD_DINODE *dino)                 asm("UFSD@NMU");
int  ufsd_nam_close(UFSD_ANCHOR *anchor, unsigned gidx)               asm("UFSD@NMC");
/* Free the open files of disk slot disk_idx that have no name, then close the
** filesystem: the answer of ufsd_fs_close.  For UNMOUNT and the stop. */
int  ufsd_nam_disk_close(UFSD_ANCHOR *anchor, int disk_idx,
                         UFSD_DISK *disk)                asm("UFSD@NDC");
int  ufsd_nam_dir_nlink(UFSD_DISK *disk, unsigned ino, int delta)    asm("UFSD@NML");
void ufsd_nam_dir_gone(const UFSD_ANCHOR *anchor, int disk_idx,
                       unsigned ino)                                  asm("UFSD@NMG");

/* ufsd#umn.c -- UNMOUNT: take slot `removed` out of the table of disks.  The
** disk in it is closed already. */
void ufsd_disk_remove(UFSD_ANCHOR *anchor, UFSD_STC *stc,
                      unsigned removed)                               asm("UFSD@UMN");

/* "." or "..": an entry inside a directory, not a name that RENAME or RMDIR
** may take away. */
static inline int
ufsd_is_dot(const char *name)
{
    return name[0] == '.'
           && (name[1] == '\0' || (name[1] == '.' && name[2] == '\0'));
}

/* The storage layer interface: everything above the disk goes through it. */
#include "ufsdbc.h"
#include "ufsdcg.h"
#include "ufsdfs.h"
#include "ufsdflk.h"
#include "ufsdprm.h"

#endif /* UFSD_H */
