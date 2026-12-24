/*
** UFSDCG.H - the cylinder group cache and the indirect block buffer of
** format 2
**
** The allocator of format 2 (4.4BSD UFS1) works on one cylinder group at a
** time: it reads the group's block (inode and fragment bitmaps, counts),
** changes it and writes it back.  This module keeps the groups in use, for
** all mounted filesystems together, in one cache of at most UFSD_CG_MAXBUF
** buffers, and with it the one 4096-byte buffer the allocator reads indirect
** blocks into.  Design and figures: internals/plan-2.0.md, "The group cache".
**
** One allocation (UFSD_STC.cgcache), taken when the first format 2 filesystem
** is mounted (ufsd_cg_attach) and given back when the last one is unmounted;
** with read-only mounts only, nothing is allocated and UFSD_DISK.cg stays NULL.  No
** group is reserved for a mount: the storage does not grow with the number of
** mounts, sessions or open files.
**
** Storage, in bytes asked for, n = number of buffers (1 to UFSD_CG_MAXBUF):
**
**   header                      sizeof(UFSD_CGCACHE)            48
**   mounts that use the cache   UFSD_CG_MAXDISK x sizeof(UFSD_CGDISK)
**                                                               1,024
**   per buffer, bookkeeping     sizeof(UFSD_CGSLOT)             16
**   per buffer, data            UFSD_CG_SLOT                    4096
**   the indirect block buffer   UFSD_CG_SLOT                    4096
**   total  48 + 1,024 + n x 4,112 + 4,096 + 8 (alignment), see
**   ufsd_cg_size(); cc370's sizes, tools/mem-budget.py prints them
**
** libc370's malloc takes (size + 8) rounded up to whole pages, so n = 8 asks
** for 38,072 and takes 40,960 (10 pages).
**
** Rules a caller follows:
**   - The cache knows nothing of UFS1.  ufsd_cg_attach is given where the
**     group blocks of the volume are (UFSD_CGGEO); the group block is one
**     record of the data set, UFSD_CG_SLOT bytes.
**   - At most one group is held at a time, by any mount, between ufsd_cg_get
**     and ufsd_cg_put.  A group is held inside one allocator call and never
**     across a return to the dispatcher, and never across a request that is
**     parked and resumed later (plan-2.0, C.6): the dispatcher calls
**     ufsd_cg_release when a request ends, and a group it finds held is a
**     defect of the code that took it.
**   - The pointer ufsd_cg_get returns is valid until ufsd_cg_put and not
**     longer; a second ufsd_cg_get before it answers UFSD_RC_BUSY.
**   - ufsd_cg_ibuf is valid inside one allocator call; its contents are
**     undefined on entry and are not kept from one request to the next.
**     ufsd_cg_get does not touch it.
**   - A filesystem is flushed (ufsd_cg_flush) at every sync of the storage
**     layer, at unmount and at stop; ufsd_cg_detach does the last two.
*/

#ifndef UFSDCG_H
#define UFSDCG_H

#define UFSD_CG_MAXBUF    64U     /* hard upper bound of the start parameter */
#define UFSD_CG_DEFBUF    8U      /* default of CGBUF()                      */
#define UFSD_CG_SLOT      4096U   /* bytes of a group buffer = block size    */
#define UFSD_CG_MAXDISK   64U     /* mounts that may use the cache at once   */
#define UFSD_CG_NOREC     0xFFFFFFFFU /* "no such record", see UFSD_CGRECFN  */

typedef struct ufsd_cgslot   UFSD_CGSLOT;
typedef struct ufsd_cgdisk   UFSD_CGDISK;
typedef struct ufsd_cggeo    UFSD_CGGEO;
typedef struct ufsd_cgstat   UFSD_CGSTAT;

/* Where cylinder group cgx of disk lies: the number of the record (of
** disk->blksize bytes) that holds the group block, or UFSD_CG_NOREC when the
** group is not on a record of its own (a group block that does not start on
** a block boundary).  The mount supplies it; the cache calls it on a miss. */
typedef unsigned (*UFSD_CGRECFN)(UFSD_DISK *disk, unsigned cgx);

/* What the mount tells the cache about its volume. */
struct ufsd_cggeo {
    unsigned      ncg;       /* cylinder groups, 1 or more                   */
    unsigned      cgsize;    /* bytes of a group block (fs_cgsize)           */
    UFSD_CGRECFN  rec;       /* group number -> record number                */
};

/* What the cache did, since it was created. */
struct ufsd_cgstat {
    unsigned  nbuf;          /* group buffers (the bound)                    */
    unsigned  hits;          /* requests served from storage                 */
    unsigned  misses;        /* requests that had to place a group           */
    unsigned  reads;         /* group blocks read from disk                  */
    unsigned  writes;        /* group blocks written to disk                 */
    unsigned  evictions;     /* groups pushed out for room                   */
    unsigned  dirty;         /* groups waiting to be written now             */
    unsigned  lost;          /* groups dropped because the write failed      */
    unsigned  held;          /* 1 = a group is held at the moment            */
};

/* One buffer's bookkeeping. */
struct ufsd_cgslot {
    UFSD_DISK *disk;         /* owner, NULL = free                           */
    unsigned   cgx;          /* group number on that disk                    */
    unsigned   tick;         /* time of the last use                         */
    unsigned   dirty;        /* 1 = changed since read or written            */
};                           /* 16 bytes                                     */

/* One mount that uses the cache. */
struct ufsd_cgdisk {
    UFSD_DISK    *disk;      /* NULL = free entry                            */
    unsigned      ncg;
    UFSD_CGRECFN  rec;
    unsigned      lost;      /* groups of this disk dropped unwritten        */
};                           /* 16 bytes                                     */

struct ufsd_cgcache {
    char          eye[8];    /* "UFSDCGCA"                                   */
    unsigned      nbuf;
    unsigned      tick;      /* use counter, wraps                           */
    unsigned      nattach;   /* disks that use this cache                    */
    int           held;      /* slot of the group in hand, -1 = none         */
    unsigned      hits;
    unsigned      misses;
    unsigned      reads;
    unsigned      writes;
    unsigned      evictions;
    unsigned      lost;
    UFSD_CGDISK   disk[UFSD_CG_MAXDISK];
    UFSD_CGSLOT   slot[1];   /* nbuf of them, then the data                  */
};

/* Bytes the allocation of an nbuf-buffer cache asks for. */
unsigned ufsd_cg_size(unsigned nbuf)                                 asm("UFSD@CGZ");

/* Create / destroy.  nbuf is clamped to 1..UFSD_CG_MAXBUF.  NULL when the
** storage is not there.  destroy does not write: flush first. */
UFSD_CGCACHE *ufsd_cg_create(unsigned nbuf)                          asm("UFSD@CGC");
void          ufsd_cg_destroy(UFSD_CGCACHE *cg)                      asm("UFSD@CGX");

/* Let disk use the cache of stc, creating it (stc->cg_max buffers) if there
** is none yet.  UFSD_RC_OK; UFSD_RC_NOSPACE when the storage is not there,
** the table of mounts is full, or the volume does not fit a slot (block size
** other than UFSD_CG_SLOT, group block larger than a slot); UFSD_RC_INVALID
** for a geometry without groups or without a rec function, or a disk that
** is attached already.  On failure disk->cg stays NULL and the cache is
** created only if it is still wanted by another mount. */
int  ufsd_cg_attach(UFSD_STC *stc, UFSD_DISK *disk,
                    const UFSD_CGGEO *geo)                           asm("UFSD@CGA");

/* Write what disk has waiting, drop its groups, and release the cache when
** it was the last user.  Call before the disk is closed.  Returns
** UFSD_RC_IO if a group could not be written, now or earlier (the groups are
** dropped anyway: the disk is going away). */
int  ufsd_cg_detach(UFSD_STC *stc, UFSD_DISK *disk)                  asm("UFSD@CGD");

/* The group block of group cgx of disk, UFSD_CG_SLOT bytes, read if it is not
** in storage.  Held until ufsd_cg_put.  NULL, with *err (may be NULL):
**   UFSD_RC_BUSY     a group is held already, by any mount
**   UFSD_RC_INVALID  disk is not attached or cgx is not a group of it
**   UFSD_RC_IO       the read failed, the group has no record, no slot can
**                    be freed, or an earlier write of this disk's groups
**                    was lost (see ufsd_cg_flush) */
void *ufsd_cg_get(UFSD_DISK *disk, unsigned cgx, int *err)          asm("UFSD@CGG");

/* Release the group.  modified = 1 marks its slot dirty; on a read-only disk
** that is UFSD_RC_IO and the slot stays clean.  UFSD_RC_INVALID when cgp is
** not the group held.  The group stays in storage until its slot is needed. */
int  ufsd_cg_put(UFSD_DISK *disk, void *cgp, int modified)           asm("UFSD@CGP");

/* The end-of-request guard: 1 if a group was still held (it is released and
** marked dirty, since what the caller did to it is not known), 0 if not. */
int  ufsd_cg_release(UFSD_STC *stc)                                  asm("UFSD@CGR");

/* Write every dirty group of disk.  UFSD_RC_OK, or UFSD_RC_IO if one could
** not be written (the others are still written; the failed one stays dirty
** and is tried again at the next flush) or if a group of disk was dropped
** unwritten to make room for another mount (stays so until detach). */
int  ufsd_cg_flush(UFSD_DISK *disk)                                  asm("UFSD@CGF");

/* Drop every group of disk, the changed ones without writing them (a request
** that did not finish left them half changed; the abend path, #272).  The
** disk must be detached or unmounted next. */
void ufsd_cg_discard(UFSD_DISK *disk)                                asm("UFSD@CGK");

/* The one indirect block buffer, UFSD_CG_SLOT bytes; NULL when no format 2
** filesystem is mounted. */
void *ufsd_cg_ibuf(const UFSD_STC *stc)                              asm("UFSD@CGI");

/* The same buffer, found through a mount that uses the cache (disk->cg);
** NULL for a mount that does not. */
void *ufsd_cg_dibuf(const UFSD_DISK *disk)                           asm("UFSD@CGB");

/* The counters of the cache of stc; all zero when there is none. */
void  ufsd_cg_stat(const UFSD_STC *stc, UFSD_CGSTAT *out)            asm("UFSD@CGS");

#endif /* UFSDCG_H */
