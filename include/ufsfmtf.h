/* UFSFMTF.H - UFSFMT: format 2 (4.4BSD UFS1) geometry and image
**
** Plan 2.0, step B.5.  Like ufsfmt.h this header and its implementation
** (src/ufsfmtf.c) are free of MVS dependencies: integer arithmetic and byte
** stores only, so the same source compiles for cc370 and for a host compiler,
** and a host test can format a RAM volume with it and give the result to
** fsck_ffs.  The disk is reached through two callbacks that move one BDAM
** record (one block) at a time; src/ufsfmt.c supplies the BDAM ones.
**
** The layout is the one the spike settled (internals/spike-ufs1/RESULT.md) and
** step B1 checked against fsck_ffs and Linux (q4-allocator-check): 4096-byte
** blocks cut into fragments, cylinder groups made of 1 MB pseudo cylinders,
** big-endian words stored with explicit byte stores, never through a structure
** laid over the buffer.
*/

#ifndef UFSFMTF_H
#define UFSFMTF_H

/* What UFSFMT accepts for format 2.  A block is one BDAM record; UFS1 allows
** 4096 and 8192, and UFSD reads what the data set's record size says. */
#define UFSFMT_F2_MIN_BSIZE      4096U
#define UFSFMT_F2_MAX_BSIZE      8192U
#define UFSFMT_F2_MIN_FSIZE       512U     /* a sector                      */
#define UFSFMT_F2_MAX_FRAG          8U     /* fragments per block, at most  */

#define UFSFMT_F2_DEF_FSIZE      1024U
#define UFSFMT_F2_DEF_GROUP_MB     16U
#define UFSFMT_F2_MIN_GROUP_MB      1U
#define UFSFMT_F2_MAX_GROUP_MB     64U

/* The most groups of one disk.  UFSD refuses more at the mount (UFSD124E,
** UFSD_F2_MAXCG in ufsdfs.h): a mount holds 16 bytes of summary for each
** group in one allocation of 132 + 16 x 240 = 3,972 bytes, which is one page.
** TSTUFSFM checks that the two agree. */
#define UFSFMT_F2_MAX_GROUPS      240U

/* One inode for each 8192 bytes of space is the default: 128 / 8192 = 1.5625
** percent of the disk, 1.7 percent with the table around it. */
#define UFSFMT_F2_DEF_NBPI       8192U
#define UFSFMT_F2_INODE_SIZE      128U

#define UFSFMT_F2_ROOT_INO          2U
#define UFSFMT_F2_ROOT_MODE      0755

/* One pseudo cylinder is 1 MB: one track of 2048 sectors.  A group is a whole
** number of them, so a group of 16 MB is 16 cylinders (spike, section 4). */
#define UFSFMT_F2_CYL_BYTES  1048576U

/* ufsfmt_f2_geometry return codes */
#define UFSFMT_F2_OK              0
#define UFSFMT_F2_ARG             1   /* NULL geometry                      */
#define UFSFMT_F2_BSIZE           2   /* block size is not 4096 or 8192     */
#define UFSFMT_F2_FSIZE           3   /* fragment size not usable           */
#define UFSFMT_F2_GROUP           4   /* group size out of range            */
#define UFSFMT_F2_NOFIT           5   /* the group block is larger than a
                                      ** block with this group size and
                                      ** fragment size                     */
#define UFSFMT_F2_INODES          6   /* too many inodes in a group, or an
                                      ** inode table that leaves no room
                                      ** for data                          */
#define UFSFMT_F2_TOOSMALL        7   /* not enough blocks for a file system */
#define UFSFMT_F2_TOOMANY         8   /* more groups than UFSD mounts: a
                                      ** larger group size is needed        */

/* ufsfmt_f2_write return codes: 0, or the geometry's first failing record in
** UFSFMT_F2.bad_rec */
#define UFSFMT_F2_ENOMEM         10
#define UFSFMT_F2_EREAD          11
#define UFSFMT_F2_EWRITE         12

/* ============================================================
** UFSFMT_F2
**
** The layout of one disk, derived once.  The totals at the end are filled in
** by ufsfmt_f2_write(): what the groups, the root directory and the summary
** area leave free.
** ============================================================ */
typedef struct ufsfmt_f2 UFSFMT_F2;
struct ufsfmt_f2 {
    unsigned bsize;         /* bytes of a block = of a BDAM record          */
    unsigned fsize;         /* bytes of a fragment                          */
    unsigned frag;          /* fragments in a block                         */
    unsigned nrec;          /* records of the data set                      */
    unsigned nbpi;          /* bytes of space for each inode                */

    unsigned size;          /* fs_size: fragments in the file system        */
    unsigned cpg;           /* cylinders per group = megabytes per group    */
    unsigned ncyl;
    unsigned ncg;           /* cylinder groups                              */
    unsigned fpg;           /* fragments per group                          */
    unsigned ipg;           /* inodes per group                             */
    unsigned inopb;         /* inodes per block                             */
    unsigned cgsize;        /* bytes of a group block                       */
    unsigned cssize;        /* bytes of the summary area                    */
    unsigned sbsize;        /* bytes of a superblock                        */

    unsigned sblkno;        /* fragment of the superblock in a group        */
    unsigned cblkno;        /* of the group block                           */
    unsigned iblkno;        /* of the first inode block                     */
    unsigned dblkno;        /* of the first data fragment                   */
    unsigned csaddr;        /* fragment of the summary area (group 0)       */
    unsigned dsize;         /* fragments that can hold data                 */
    unsigned root_frag;     /* the fragment of the root directory           */

    unsigned ndir;          /* totals after ufsfmt_f2_write()               */
    unsigned nbfree;
    unsigned nifree;
    unsigned nffree;

    unsigned bad_rec;       /* the record of a failed read or write         */
};

/* ============================================================
** ufsfmt_f2_geometry
**
** The layout of a file system on nrec records of bsize bytes, with fragments
** of fsize bytes, cylinder groups of group_mb megabytes and one inode for
** each nbpi bytes.  Nothing is rounded to make a combination fit: a block
** size, a fragment size or a group that does not fit is refused with the
** code that names it, and *g is left zeroed (but for what the message names:
** cgsize for NOFIT, ncg and ncyl for TOOMANY).  The last group takes what is
** left; a last group too small to hold its own tables is left out.
**
** Refused with UFSFMT_F2_NOFIT: a group block (its tables are 168 bytes,
** 6 bytes a cylinder, 1 bit an inode and 1 bit a fragment) larger than a
** block; g->cgsize then holds the bytes it would need.  Refused with
** UFSFMT_F2_INODES: more than 32767 inodes in a group, or an inode table that
** leaves no room for data in it.  Refused with UFSFMT_F2_TOOMANY: more than
** UFSFMT_F2_MAX_GROUPS groups; the group size is what to enlarge.
** ============================================================ */
int ufsfmt_f2_geometry(UFSFMT_F2 *g, unsigned nrec, unsigned bsize,
                       unsigned fsize, unsigned group_mb, unsigned nbpi)
                                                                   asm("UFSFMF#G");

/* ============================================================
** ufsfmt_f2_toomany_from
**
** The fewest records, up to maxrec, for which ufsfmt_f2_geometry refuses the
** layout with UFSFMT_F2_TOOMANY; 0 when no number of records up to maxrec
** does (or the layout is refused for another reason).  A data set holds the
** records 0..n-1: it is refused when it holds this many, which a read of
** record (this - 1) can tell without writing a byte.
** ============================================================ */
unsigned ufsfmt_f2_toomany_from(unsigned maxrec, unsigned bsize, unsigned fsize,
                                unsigned group_mb, unsigned nbpi)
                                                                   asm("UFSFMF#L");

/* ============================================================
** Disk access
**
** One block (one BDAM record) at a time, rec counted from 0; both return 0
** when the record was moved.  A read of a record never written returns zeros.
** ============================================================ */
typedef struct ufsfmt_f2_io UFSFMT_F2_IO;
struct ufsfmt_f2_io {
    int   (*read)(void *arg, unsigned rec, void *buf);
    int   (*write)(void *arg, unsigned rec, void *buf);
    void  *arg;
};

/* ============================================================
** ufsfmt_f2_write
**
** Writes the file system: a group block and a copy of the superblock in
** every group, the summary area, the root directory (inode 2, one fragment
** with "." and "..", owner uid and gid, mode 0755; with /etc, see below) and last the superblock at
** byte 8192, the only thing UFSD recognises the disk by.  The records must
** read as zeros before: the format runs after the fill phase.  Everything
** between the records the format writes (inode table, data) stays zero.
**
** now is the time stamp of the file system, seconds since 1970.  Memory: one
** allocation of two blocks, a superblock and the summary area, taken and freed
** here.
** Returns 0, or UFSFMT_F2_ENOMEM, _EREAD, _EWRITE (g->bad_rec is the record).
** ============================================================ */
int ufsfmt_f2_write(UFSFMT_F2 *g, const UFSFMT_F2_IO *io, unsigned now,
                    unsigned uid, unsigned gid)                   asm("UFSFMF#W");

/* ============================================================
** ufsfmt_f2_write_etc
**
** As ufsfmt_f2_write, and the root holds /etc with /etc/passwd and /etc/group
** (plan-2.0 C.4): inodes 3, 4 and 5, mode 0755, 0644 and 0644, owned by uid
** and gid like the root, whose link count is 3.  The texts are written as they
** are (names, as for the directories, as this compiler's characters), a
** fragment each: one longer than a fragment is refused with UFSFMT_F2_ARG
** before anything is written.  etc NULL is ufsfmt_f2_write.
** ============================================================ */
typedef struct ufsfmt_f2_etc UFSFMT_F2_ETC;
struct ufsfmt_f2_etc {
    const char *passwd;
    const char *group;
};
int ufsfmt_f2_write_etc(UFSFMT_F2 *g, const UFSFMT_F2_IO *io, unsigned now,
                        unsigned uid, unsigned gid, const UFSFMT_F2_ETC *etc)
                                                                  asm("UFSFMF#E");

/* ============================================================
** ufsfmt_f2_etc_text
**
** The minimal /etc/passwd and /etc/group of a new root (plan-2.0 C.4): root
** (uid and gid 0), nobody (65534), and the owner and group the job named
** (OWNER and GROUP; "" for none) with the uid and gid of the root directory:
**
**   root:x:0:0:root:/:
**   nobody:x:65534:65534:nobody:/:
**   OWNER:x:uid:gid:OWNER:/:
**   root:x:0:root
**   nobody:x:65534:
**   GROUP:x:gid:OWNER
**
** A name that is root or nobody (in any case) adds no second line.  Into
** passwd[] and group[] of UFSFMT_F2_ETC_MAX bytes each; names of at most 8
** characters (UFSFMT checks them).  Returns 0, or -1 when a line did not fit
** (it is then left out).
** ============================================================ */
#define UFSFMT_F2_ETC_MAX   256U
int ufsfmt_f2_etc_text(const char *owner, const char *group, unsigned uid,
                       unsigned gid, char *passwd, char *grp)
                                                                  asm("UFSFMF#T");

#endif /* UFSFMTF_H */
