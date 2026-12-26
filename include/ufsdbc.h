/*
** UFSDBC.H - the block buffer for partial-block updates
**
** Format 2 (4.4BSD UFS1) keeps one BDAM record per 4096-byte block, and a
** fragment is an offset inside it: changing a fragment is a read, a change
** and a write of the record (internals/spike-ufs1/RESULT.md, 3.2).  This
** buffer absorbs the read half, and the write half too when the caller lets
** it wait: a partial update changes the copy in storage and marks it; the
** record goes to disk when it is flushed or when its place is needed.
**
** One buffer serves every mounted filesystem (UFSD_STC.bcache).  It is one
** allocation, taken when the first filesystem that wants it is mounted
** (ufsd_bc_attach) and given back when the last one is unmounted; with
** read-only mounts only, nothing is allocated and UFSD_DISK.bc stays NULL.
**
** Storage, in bytes asked for, n = number of buffers (1 to UFSD_BC_MAXBUF):
**
**   header                      sizeof(UFSD_BCACHE) - 16    48
**   per buffer, bookkeeping     sizeof(UFSD_BCSLOT)         16
**   per buffer, data            block size                  4096
**   total  48 + n x 4,112 + 8 (alignment), see ufsd_bc_size(); cc370's
**   sizes, tools/mem-budget.py prints them
**
** It does not grow with sessions or open files.  The data of all buffers is
** inside the one allocation: libc370's malloc takes (size + 8) rounded up to
** whole pages, so n buffers take n + 1 pages (n = 8: 32,952 asked for, 36,864
** taken), where n separate 4,096-byte buffers would take 2n.
**
** Rules a caller follows:
**   - The functions take the UFSD_DISK.  A disk with bc == NULL gets the
**     same result without buffering: ufsd_bc_update reads, changes and
**     writes the record.  The server writes no disk that way: ufsd_f2_attach
**     refuses a read/write mount that gets no buffer.
**   - The buffer is write-back for partial updates only.  ufsd_bc_write, a
**     whole record, goes to disk at once and refreshes the copy.
**   - A filesystem is flushed (ufsd_bc_flush) at every sync of the storage
**     layer, at unmount and at stop; ufsd_bc_detach does the last two.
**   - A changed record goes to disk only after the cylinder groups of its
**     disk (#491): an inode in it may name fragments that only the groups in
**     storage mark as taken.  A caller of ufsd_bc_flush writes the groups
**     first; a push-out and ufsd_bc_detach do that themselves.  When the
**     groups cannot be written, the record is held and a detach drops it.
**     When every buffer is held, ufsd_bc_read reads past the buffer, and
**     ufsd_bc_update writes past it for a disk whose groups can be written
**     and fails for the others.
**   - A record the buffer holds is the newest copy: the data, inode and
**     indirect blocks of a format 2 volume are read and written only through
**     it, so a block given back to the allocator and handed out again is seen
**     by its new owner through the same copy, and a stale one is never
**     written over it.
*/

#ifndef UFSDBC_H
#define UFSDBC_H

#define UFSD_BC_MAXBUF    64U     /* hard upper bound of the start parameter */
#define UFSD_BC_DEFBUF    8U      /* default of BLKBUF()                     */

typedef struct ufsd_bcslot  UFSD_BCSLOT;
typedef struct ufsd_bcstat  UFSD_BCSTAT;

/* What the buffer did, since it was created (read by the tests only,
** test/host/ufsdtst.h). */
struct ufsd_bcstat {
    unsigned  nbuf;          /* buffers (the bound)                          */
    unsigned  blksize;       /* bytes of one record                          */
    unsigned  hits;          /* requests served from storage                 */
    unsigned  misses;        /* requests that had to place a record          */
    unsigned  disk_reads;    /* records read from disk                       */
    unsigned  disk_writes;   /* records written to disk                      */
    unsigned  evictions;     /* records pushed out for room                  */
    unsigned  dirty;         /* records waiting to be written now            */
};

/* One buffer's bookkeeping. */
struct ufsd_bcslot {
    UFSD_DISK *disk;         /* owner, NULL = free                           */
    unsigned   sector;       /* relative record number on that disk          */
    unsigned   tick;         /* time of the last use                         */
    unsigned   dirty;        /* 1 = changed since read or written            */
};                           /* 16 bytes                                     */

struct ufsd_bcache {
    char          eye[8];    /* "UFSDBCAC"                                   */
    unsigned      nbuf;
    unsigned      blksize;
    unsigned      tick;      /* use counter, wraps                           */
    unsigned      nattach;   /* disks that use this buffer                   */
    unsigned char *data;     /* nbuf records of blksize bytes                */
    unsigned      hits;
    unsigned      misses;
    unsigned      disk_reads;
    unsigned      disk_writes;
    unsigned      evictions;
    UFSD_BCSLOT   slot[1];   /* nbuf of them, then the data                  */
};

/* Bytes the allocation of an nbuf-buffer cache of blksize-byte records
** asks for. */
unsigned ufsd_bc_size(unsigned nbuf, unsigned blksize)               asm("UFSD@BCZ");

/* Create / destroy.  nbuf is clamped to 1..UFSD_BC_MAXBUF.  NULL when the
** storage is not there.  destroy does not write: flush first. */
UFSD_BCACHE *ufsd_bc_create(unsigned nbuf, unsigned blksize)         asm("UFSD@BCC");
void         ufsd_bc_destroy(UFSD_BCACHE *bc)                        asm("UFSD@BCD");

/* Let disk use the buffer of stc, creating it (stc->bc_max buffers, the
** block size of disk) if there is none yet.  UFSD_RC_OK; UFSD_RC_NOSTOR
** when the storage is not there, UFSD_RC_NOSPACE when the block size differs
** from the buffer's.  On failure disk->bc stays NULL, and ufsd_f2_attach
** does not let the disk be written. */
int  ufsd_bc_attach(UFSD_STC *stc, UFSD_DISK *disk)                  asm("UFSD@BCA");

/* Write what disk has waiting, forget its records, and release the buffer
** when it was the last user.  Call before the disk is closed, and before its
** group cache is detached.  Returns UFSD_RC_IO if a record could not be
** written, or if the groups could not be and the changed records were
** therefore not written at all (the records are dropped in both cases: the
** disk is going away). */
int  ufsd_bc_detach(UFSD_STC *stc, UFSD_DISK *disk)                  asm("UFSD@BCT");

/* Read a whole record into buf (disk->blksize bytes). */
int  ufsd_bc_read(UFSD_DISK *disk, unsigned sector, void *buf)       asm("UFSD@BCR");

/* Change len bytes at offset off of a record.  fresh = 1: the record has no
** contents yet (a block just allocated); it is taken as zeros and not read.
** A change that leaves the bytes as they are does not mark the record.
** UFSD_RC_IO for off + len beyond the record, on a read-only disk, or on an
** I/O error. */
int  ufsd_bc_update(UFSD_DISK *disk, unsigned sector, unsigned off,
                    const void *data, unsigned len, int fresh)       asm("UFSD@BCU");

/* Write a whole record now; a copy in storage is refreshed, not kept dirty. */
int  ufsd_bc_write(UFSD_DISK *disk, unsigned sector, void *buf)       asm("UFSD@BCW");

/* Write every record of disk that has changed.  UFSD_RC_OK, or UFSD_RC_IO
** if any write failed (the others are still written; the failed one stays
** marked). */
int  ufsd_bc_flush(UFSD_DISK *disk)                                  asm("UFSD@BCF");

/* Drop every record of disk, the changed ones without writing them (a
** request that did not finish; the abend path, #272). */
void ufsd_bc_discard(UFSD_DISK *disk)                                asm("UFSD@BCK");

#endif /* UFSDBC_H */
