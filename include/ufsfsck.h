/* UFSFSCK.H - UFSFSCK: consistency check and repair of a format 2 disk
**
** Plan 2.0, step B (#238): the counterpart of MODIFY REBUILD for format 2.
** Like ufsfmtf.h this header and its implementation (src/ufsfsckf.c) are
** free of MVS dependencies: integer arithmetic and byte accesses only, so
** the same source compiles for cc370 and for a host compiler, and a host
** test can check an image file and give the same image to fsck_ffs.  The
** disk is reached through two callbacks that move one BDAM record (one
** block) at a time; src/ufsfsck.c supplies the BDAM ones.
**
** What it does, in this order, each pass over the whole disk:
**
**   links     every directory is read; each inode's references are counted.
**             A wrong link count is set right; an inode no directory names
**             (a lost inode) goes to /lost+found, or is freed when it has
**             no link or no data.
**   inodes    per group: mode, block pointers, di_blocks, and the inode map
**             and the directory and free inode counts of the group block.
**   blocks    per window of groups: the fragments the inodes own, against
**             the fragment map of the group blocks (used but marked free,
**             marked used but free, claimed twice), and the free block,
**             fragment, run and cylinder counts.
**   summary   the group summaries (fs_cs) and the totals of the superblock;
**             fs_clean is set only when nothing is left.
**
** Storage: one allocation, taken at the start and freed at the end: seven
** blocks (the record of the superblock, an inode block, a group block, a
** directory or map block, three indirect blocks), the work area
** (work_bytes: the used map of a window of groups, or the reference counts
** of a window of inodes) and 16 bytes a group.  No group's data is held
** beyond the one group block in hand; a disk larger than the window is read
** in more passes, never in more storage.  No static data, no stack frame
** above 1,024 bytes, recursion at most three deep (the indirect blocks).
*/

#ifndef UFSFSCK_H
#define UFSFSCK_H

#define UFSFSCK_REPAIR      0x01U   /* write what the inodes allow       */
#define UFSFSCK_VERBOSE     0x02U   /* a line for each pass              */

#define UFSFSCK_WORK_DEF    16384U  /* default work area, bytes          */
#define UFSFSCK_WORK_MIN     4096U
#define UFSFSCK_WORK_MAX  1048576U

/* What was found, by kind (UFSFSCK_RES.kind).  The names are the classes of
** fsck_ffs; test/host/f2check.sh maps its messages to them. */
#define UFSFSCK_K_HDR          0    /* group block header                  */
#define UFSFSCK_K_IUSED_FREE   1    /* inode in use, marked free           */
#define UFSFSCK_K_ILEAK        2    /* inode free, marked in use           */
#define UFSFSCK_K_FUSED_FREE   3    /* fragment in use, marked free        */
#define UFSFSCK_K_FLEAK        4    /* fragment free, marked in use        */
#define UFSFSCK_K_CGCOUNT      5    /* counts of a group block             */
#define UFSFSCK_K_TYPE         6    /* inode type not known                */
#define UFSFSCK_K_PARTIAL      7    /* partly allocated inode              */
#define UFSFSCK_K_BADPTR       8    /* block pointer out of range          */
#define UFSFSCK_K_BLKCOUNT     9    /* di_blocks wrong                     */
#define UFSFSCK_K_SIZE        10    /* size does not fit the blocks        */
#define UFSFSCK_K_DIRSIZE     11    /* directory size not a multiple of 512 */
#define UFSFSCK_K_DUP         12    /* fragment claimed twice              */
#define UFSFSCK_K_NLINK       13    /* link count wrong                    */
#define UFSFSCK_K_LOST        14    /* inode no directory names            */
#define UFSFSCK_K_ENTRY       15    /* entry names a free inode            */
#define UFSFSCK_K_CHUNK       16    /* directory chunk unreadable          */
#define UFSFSCK_K_CSUM        17    /* summary of a group                  */
#define UFSFSCK_K_TOTALS      18    /* totals of the superblock            */
#define UFSFSCK_NKIND         19

/* Return codes of ufsfsck_run: what a job step ends with. */
#define UFSFSCK_RC_CLEAN       0    /* nothing found                       */
#define UFSFSCK_RC_FIXED       4    /* found, and every finding repaired   */
#define UFSFSCK_RC_LEFT        8    /* findings remain (CHECK, or not repairable) */
#define UFSFSCK_RC_FATAL      12    /* the disk could not be checked       */

typedef struct ufsfsck_io UFSFSCK_IO;
struct ufsfsck_io {
    int   (*read)(void *arg, unsigned rec, void *buf);
    int   (*write)(void *arg, unsigned rec, void *buf);
    void  *arg;
};

/* One line of the report, without a newline; the message id is its first
** nine characters ("UFSFSC200W"), the severity the tenth. */
typedef void (*UFSFSCK_MSGFN)(void *arg, const char *line);

typedef struct ufsfsck_res UFSFSCK_RES;
struct ufsfsck_res {
    unsigned kind[UFSFSCK_NKIND];   /* findings of each kind               */
    unsigned found;                 /* all findings                        */
    unsigned repaired;              /* of them, repaired                   */
    unsigned left;                  /* found - repaired                    */
    unsigned reads;                 /* records read                        */
    unsigned writes;                /* records written                     */
    unsigned heap;                  /* bytes asked of malloc               */
    unsigned work;                  /* bytes of the work area in use       */
    unsigned ncg;
    unsigned ninodes;
    unsigned pass_links;            /* passes over the directories         */
    unsigned pass_blocks;           /* passes over the block pointers      */
    unsigned bad_rec;               /* the record of a failed read/write   */
    unsigned clean;                 /* 1 = the superblock is marked clean  */
};

/* ============================================================
** ufsfsck_run
**
** Checks the file system on records of bsize bytes; nrec is the number of
** records of the data set or 0 when not known (the superblock says how many
** the file system uses).  The job step does not know it (BDAM gives no
** count) and passes 0: the last record of the file system is then read first,
** and a data set that ends before it is refused.  That read is not counted in
** res->reads.
** flags: UFSFSCK_REPAIR writes, without it nothing is written.  work_bytes:
** the work area, UFSFSCK_WORK_MIN to _MAX, 0 for the default.  msg gets every
** line of the report.
**
** A disk this checks but cannot repair (cluster maps, a block size or a
** group layout other than UFSD writes, shifted cylinder groups, superblock
** values that do not agree with each other) is checked and reported, and
** REPAIR is refused with a message.  A file system of more records than a
** BDAM block number addresses (16777216) is not checked (RC 12).
** ============================================================ */
int ufsfsck_run(const UFSFSCK_IO *io, unsigned nrec, unsigned bsize,
                unsigned flags, unsigned work_bytes,
                UFSFSCK_MSGFN msg, void *msg_arg, UFSFSCK_RES *res)
                                                                 asm("UFSFSC#R");

#endif /* UFSFSCK_H */
