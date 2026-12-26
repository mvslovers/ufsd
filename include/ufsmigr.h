/*
** UFSMIGR.H - UFSMIGR, the conversion of a format 1 disk to format 2
**
** UFSMIGR is a batch program (src/ufsmigr.c) that runs without the server.
** It reads a disk of format 1, the V7 layout of UFSD 1.x, and never writes it,
** and copies the tree into a format 2 disk that UFSFMT made.  Three portable
** parts, host-tested (TSTUFSMG), carry the work:
**
**   ufsmgrs.c   the reader of format 1: a handful of functions over a read
**               callback, with no storage layer of the server below it (the
**               server no longer has one);
**   ufsmgri.c   the names: /etc/passwd and /etc/group to uid and gid, by the
**               rules of `ufsd-utils convert`;
**   ufsmgrc.c   the walk and the copy: it looks at the whole source first,
**               stops before the first write when it cannot go on, then
**               writes the target through the format 2 layer of the server
**               (ufsdfs.h), the code that UFSD itself writes with.
**
** Message numbers (UFSMIGnnn, the job step adds 0nn, the copy 1nn to 3nn)
** are in src/ufsmigr.c and src/ufsmgrc.c.
*/

#ifndef UFSMIGR_H
#define UFSMIGR_H

#include "ufsd.h"

/* ============================================================
** The source: a format 1 disk, read only (ufsmgrs.c)
**
** Reads are of one record of the data set, counted from 0, of `blksize`
** bytes: format 1 calls a record a sector.  Layout: internals/ufsdisk-spec.md,
** sections 3 to 6.
** ============================================================ */
#define MIGS_OK       0
#define MIGS_END      1     /* migs_dir_next: no further entry              */
#define MIGS_NOTF1    2     /* the boot block is not format 1's             */
#define MIGS_BADSB    3     /* the superblock fails a check of the mount    */
#define MIGS_IO       4     /* a record could not be read                   */
#define MIGS_NOMEM    5
#define MIGS_BADINO   6     /* an inode number outside the inode list       */
#define MIGS_BADBLK   7     /* a block pointer outside the volume           */
#define MIGS_BADDIR   8     /* an entry without a terminated name           */

#define MIGS_NAME_MAX 59U   /* the longest name of format 1                 */

typedef int (*MIG_READFN)(void *arg, unsigned rec, void *buf);

/* The inode as the converter needs it, in host byte order.  The three times
** are ctime, mtime and atime, as seconds and microseconds, the two forms of
** UFSTIMEV already put into one.  A time that format 2 cannot hold (after
** January 2038, the end of its 32-bit seconds) has the last second it holds,
** with its microseconds, and is counted in `clamped` (as ufsd-utils convert). */
typedef struct mig_inode MIG_INODE;
struct mig_inode {
    unsigned short mode;
    unsigned short nlink;
    unsigned       size;
    unsigned       sec[3];
    unsigned       usec[3];
    unsigned char  clamped;         /* of the three times, how many           */
    char           owner[9];
    char           group[9];
    unsigned short codepage;
    unsigned       addr[UFSD_NADDR];
};
#define MIG_T_CTIME   0U
#define MIG_T_MTIME   1U
#define MIG_T_ATIME   2U
#define MIG_TIME_MAX  0x7FFFFFFFU   /* 2038-01-19 03:14:07 UTC */

typedef struct mig_src MIG_SRC;

/* Read the boot block and the superblock and apply the checks of a mount:
** type 2 and its complement, a volume, a data area behind the inode list,
** inodes of 128 bytes that fill a record, a block size that is the data
** set's, the inode list at record 2.  MIGS_NOTF1, MIGS_BADSB, MIGS_IO or
** MIGS_NOMEM when it fails.  The reader keeps four records of storage. */
int  migs_open(MIG_SRC **out, MIG_READFN rd, void *arg, unsigned blksize)  asm("MIGS@OPN");
void migs_close(MIG_SRC *s)  asm("MIGS@CLS");

unsigned migs_blksize(const MIG_SRC *s)  asm("MIGS@BSZ");
unsigned migs_ninodes(const MIG_SRC *s)  asm("MIGS@NIN");        /* the highest inode number */

int  migs_inode(MIG_SRC *s, unsigned ino, MIG_INODE *out)  asm("MIGS@INO");

/* The record that holds logical block lbn of a file or directory: 0 for a
** hole, also for a block past what the double indirect block reaches (as
** UFSD 1.x read it). */
int  migs_bmap(MIG_SRC *s, const MIG_INODE *in, unsigned lbn, unsigned *phys)  asm("MIGS@BMP");

/* One record of the data area, by its number; 0 reads as zeros. */
int  migs_data(MIG_SRC *s, unsigned phys, void *buf)  asm("MIGS@DAT");

/* The entries of a directory in the order of the blocks, free slots left
** out, "." and ".." included.  *pos starts as zero.  name holds
** MIGS_NAME_MAX + 1 bytes. */
typedef struct mig_dirpos MIG_DIRPOS;
struct mig_dirpos {
    unsigned lbn;
    unsigned idx;
};
int  migs_dir_next(MIG_SRC *s, const MIG_INODE *dir, MIG_DIRPOS *pos,
                   unsigned *ino, char *name)  asm("MIGS@DIR");

/* The target of a symbolic link, NUL-terminated in buf, its length in *len.
** MIGS_BADBLK for one that has none, is longer than a block or holds a zero
** byte, which is what UFSD 1.x answered with an I/O error. */
int  migs_link(MIG_SRC *s, const MIG_INODE *in, char *buf, unsigned bufsz,
               unsigned *len)  asm("MIGS@LNK");

/* ============================================================
** The names (ufsmgri.c)
** ============================================================ */
#define MIG_PASSWD    0         /* name:x:uid:gid:comment:home:shell        */
#define MIG_GROUP     1         /* name:x:gid:member,member,...             */

#define MIGI_OK       0
#define MIGI_BAD      1         /* the line is not an entry                 */
#define MIGI_NOMEM    2

typedef struct mig_ids MIG_IDS;

MIG_IDS *mig_ids_new(void)  asm("MIGI@NEW");
void     mig_ids_free(MIG_IDS *ids)  asm("MIGI@FRE");

/* One line, without its newline.  A blank line and one that starts with # are
** accepted and ignored.  A name that occurs twice keeps its first line, names
** are matched in any case, and one of more than 8 characters can match no
** owner of format 1 and is dropped.  MIGI_BAD for too few fields, an empty
** name or an id that is not a number. */
int  mig_ids_line(MIG_IDS *ids, int kind, const char *line, unsigned len)  asm("MIGI@LIN");

/* A text of lines; bad(arg, lineno) is called for each one that is not an
** entry.  Returns the number of such lines, or -1 for no storage. */
typedef void (*MIG_BADFN)(void *arg, unsigned lineno);
int  mig_ids_text(MIG_IDS *ids, int kind, const char *text, unsigned len,
                  MIG_BADFN bad, void *arg)  asm("MIGI@TXT");

/* The uid of an owner name: from passwd.  The gid of a group name: from
** group, else the gid of the user of that name.  An empty name is root (0).
** 1 when there is an answer. */
int  mig_ids_uid(const MIG_IDS *ids, const char *name, unsigned *uid)  asm("MIGI@UID");
int  mig_ids_gid(const MIG_IDS *ids, const char *name, unsigned *gid)  asm("MIGI@GID");

/* ============================================================
** The conversion (ufsmgrc.c)
** ============================================================ */
#define MIG_CHECK     0x01U     /* look at everything, write nothing        */
#define MIG_NOBODY    0x02U     /* a name without an entry is 65534         */
#define MIG_VERBOSE   0x04U     /* a line for each directory                */

#define MIG_NOBODY_ID 65534U

#define MIG_RC_OK       0
#define MIG_RC_WARN     4       /* converted; objects left out, times cut   */
#define MIG_RC_REFUSED  8       /* nothing was written                      */
#define MIG_RC_FAILED  12       /* a read or write failed: format again     */

/* A line of the report, without a newline; the message id is its first nine
** characters ("UFSMIG030I"), the severity the tenth. */
typedef void (*MIG_SAYFN)(void *arg, const char *line);

typedef struct mig_res MIG_RES;
struct mig_res {
    unsigned dirs;              /* directories made (the root is not one)   */
    unsigned files;             /* regular files made                       */
    unsigned symlinks;
    unsigned hardlinks;         /* further names of a file made             */
    unsigned skipped;           /* objects of another type                  */
    unsigned clamped;           /* times cut to January 2038                */
    unsigned kbytes;            /* data of the files, in KB                 */
    unsigned inodes;            /* inodes the target needs                  */
    unsigned mapped;            /* names mapped to 65534 (NOBODY)           */
    unsigned names;             /* distinct owner and group names           */
    unsigned missing;           /* names without an entry                   */
    unsigned written;           /* 1 once the first byte went to the target */
};

/* The conversion is two calls over one context:
**
**   mig_plan   writes nothing, so the target may be mounted read-only (it must
**              be, for CHECK).  In this order: the target must be empty (it may
**              hold the /etc that UFSFMT writes and nothing else); the names of
**              its /etc/passwd and /etc/group are added behind those in ids
**              (the PASSWD and GROUP data sets of the job); the source is read
**              through; every owner and group name must have an id; the target
**              must be able to hold it.  MIG_RC_OK, _WARN (it can be done, and
**              objects are left out or times cut), _REFUSED or _FAILED.
**   mig_copy   writes: t is the same disk mounted read/write
**              (ufsd_fs_mount and ufsd_fs_attach).  It makes everything and
**              syncs; the caller ends the mount with mig_close, which marks
**              the file system clean after a copy that went through.
**
** res is filled by both: the counts of the plan, then those of the copy, which
** must be the same. */
typedef struct mig_ctx MIG_CTX;

MIG_CTX *mig_new(MIG_SRC *src, MIG_IDS *ids, unsigned opt, MIG_SAYFN say,
                 void *say_arg, MIG_RES *res)  asm("MIGC@NEW");
void     mig_free(MIG_CTX *c)  asm("MIGC@FRE");
int      mig_plan(MIG_CTX *c, UFSD_DISK *t)  asm("MIGC@PLN");
int      mig_copy(MIG_CTX *c, UFSD_DISK *t)  asm("MIGC@CPY");

/* The mount of the copy ends; rc is what mig_copy returned.  A copy that went
** through is closed cleanly, any other leaves the file system not clean.
** Returns rc, or MIG_RC_FAILED with UFSMIG152E when the close cannot write. */
int      mig_close(MIG_CTX *c, UFSD_DISK *t, int rc)  asm("MIGC@CLS");

/* What the control statements mean for the step, before a disk is touched:
** MIG_RC_REFUSED for a statement error (also with HELP), MIG_RC_WARN for
** HELP, else MIG_RC_OK.  stmt_rc is the result of reading SYSIN. */
int      mig_statements(int stmt_rc, int help)  asm("MIGC@STM");

#endif /* UFSMIGR_H */
