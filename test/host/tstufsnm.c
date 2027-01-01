/* TSTUFSNM.C - names and links (#213)
**
** Host-only.  RENAME, LINK, UTIME and STATFS, and an open file that outlives
** its last name, on format 2 disks.  A client calls libufs; the request goes
** to the real file layer (src/ufsd#fil.c), the naming layer (src/ufsd#nam.c),
** the directory layer (src/ufsd#dir.c) and the format 2 modules
** (src/ufsd#u1*.c) over the real block buffer and group cache.  Only the two
** ends are stand-ins: libufs_transport() plays the SVC routine and
** ufsd_dispatch's response copying (ufsrig.h), and ufsd_blk_read/write keep
** up to two volumes in RAM images of 4096-byte records, so a second
** filesystem can be mounted at /m.  The volumes are written the way UFSFMT
** writes a format 2 disk (ufsfmt_f2_write()).
**
** What it checks, per request: every error code the request can answer
** (ENOENT, EEXIST, EXDEV, ENOTEMPTY, EISDIR, ENOTDIR, EINVAL, EPERM, and the
** read-only and owner refusals), then the result on the volume: names, link
** counts, the ".." entry of a moved directory, the blocks.
**
** The audit() is a small fsck over a volume.  It mounts the image of the
** volume a second time and reads it through the format 2 modules.  Run after
** a clean request it wants every link count to equal the number of names, no
** name to point at a free inode and every ".." to name the real parent;
** check_clean() then adds the check of the bitmaps, counters and summaries
** (ufsf2chk.h) and of the blocks every inode claims.  Run on a volume frozen
** at the Nth block write of a request (the writes that follow all fail, as
** if the server had stopped) it wants the weaker properties a crash may
** leave -- no name for a free inode, never fewer links than names, the moved
** file still reachable -- for every N.  That is the order of the directory
** updates.
**
** A directory handle whose directory is removed (rmdir, or a rename over it)
** is checked with requests of its own, one DIRREAD at a time (libufs reads a
** whole directory when it opens it): the inode number is taken again, by a
** directory and by a file, and the old handle must show neither.  The handles
** then end by a close, by SESS_CLOSE and by the cleanup of a session whose
** owner is gone (src/ufsd#ses.c, which the test includes), and UFSFSCK
** (src/ufsfsckf.c) checks the image.
**
** A session whose current directory is removed (#399) is checked with three
** sessions of one table: every request with a relative path is refused once
** the inode number is another directory, and a directory that is only renamed
** stays the current one.  rmdir and a rename over a directory are then run
** with a failing block write, for every write of the request.
**
** UNMOUNT of one filesystem (#400) is checked with a root and two more, A and
** B, with the same inode numbers and different contents: what ufsd#umn.c
** leaves of handles, locks, waiting locks and current directories on both,
** right after the UNMOUNT and again after a new filesystem has taken the free
** slot, and that no access through A changes a byte of any volume.
**
** A removed file that is still open when the server stops or the filesystem
** is unmounted (ufsd#589) is checked through ufsd_nam_disk_close(), the call
** ufsd#ini.c makes for both (ufsd#ini.c itself is not built here): the free
** blocks and inodes after a fresh mount, the handles after UNMOUNT, the other
** filesystems, one write and one read failing at a time, and a damaged block
** pointer.
**
** The images and the counters are file statics: this is a test, not an AC(1)
** module.
*/

#include <mbtcheck.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "libufs.h"
#include "ufsd.h"
#include "ufsdf2.h"
#include "ufsfmt.h"
#include "ufsfsck.h"
#include <ext/time64.h>
#include "../common/nmutil.h"
#include <ibm/mvs/iefssobh.h>
#include <mvs/subsys.h>

#define TOKEN     1U
#define BSZ       4096U         /* block size of both filesystems      */
#define FPB       4U            /* fragments of 1,024 bytes in a block */
#define NREC0     1024U         /* the root filesystem: 4 MB           */
#define NREC1     512U          /* the filesystem on /m: 2 MB          */
#define NSMALL    256U          /* one cylinder group: 1 MB            */
#define TOKEN_END 0x00010001U   /* slot 1 of the session table         */

/* ============================================================
** Volumes: two RAM images behind the block device calls
** ============================================================ */

typedef struct vol {
    unsigned char *img;
    unsigned       nrec;
} VOL;

static VOL       g_vol[4];              /* 2 and 3: UNMOUNT (#400) only */
static UFSD_DISK g_disk[4];
static unsigned  g_writes;              /* block writes since arm_crash()    */
static unsigned  g_fail_at;             /* this write and every later one fail */
static int       g_fail_once;           /* ... or this write alone             */
static unsigned  g_reads;               /* block reads since arm_read()        */
static unsigned  g_rfail_at;            /* this read fails, this one only      */

/* The image the checker of ufsf2chk.h looks at: set to a volume by
** check_clean(). */
static unsigned char *g_img;
static unsigned       g_nrec;

#include "ufsrig.h"
#include "ufsf2chk.h"

/* Stand-ins for what ufsd#ses.c calls and this test does not run. */
uclock64_t uclock64(void) { return 0; }
void ufsd_trace(UFSD_ANCHOR *a, unsigned short f, unsigned x, unsigned short y)
{ (void)a; (void)f; (void)x; (void)y; }
int  __super(unsigned char key, unsigned char *save)
{ (void)key; (void)save; return 0; }
int  __prob(unsigned char key, unsigned char *save)
{ (void)key; (void)save; return 0; }

/* ufsd#ses.c keeps an ASCB in an unsigned, as the 31-bit target does; the host
** has 64-bit pointers, and the paths that do it are not run here. */
#pragma GCC diagnostic ignored "-Wpointer-to-int-cast"
#pragma GCC diagnostic ignored "-Wint-to-pointer-cast"
#include "../../src/ufsd#ses.c"

static const VOL *
vol_of(const UFSD_DISK *disk)
{
    return (const VOL *)disk->dcb;
}

int
ufsd_blk_read(UFSD_DISK *disk, unsigned sector, void *buf)
{
    const VOL *v = vol_of(disk);

    if (v == NULL || sector >= v->nrec) return UFSD_RC_IO;
    g_reads++;
    if (g_rfail_at != 0U && g_reads == g_rfail_at) return UFSD_RC_IO;
    memcpy(buf, v->img + (size_t)sector * BSZ, BSZ);
    return UFSD_RC_OK;
}

int
ufsd_blk_write(UFSD_DISK *disk, unsigned sector, void *buf)
{
    const VOL *v = vol_of(disk);

    if (v == NULL || sector >= v->nrec) return UFSD_RC_IO;
    g_writes++;
    if (g_fail_at != 0U
        && (g_writes == g_fail_at || (!g_fail_once && g_writes > g_fail_at)))
        return UFSD_RC_IO;
    memcpy(v->img + (size_t)sector * BSZ, buf, BSZ);
    return UFSD_RC_OK;
}

void
wtof(const char *text, ...)
{
    (void)text;
}

/* From the nth block write on, every write fails, as if the server had
** stopped there; 0 lets them all through. */
static void
arm_crash(unsigned n)
{
    g_writes  = 0;
    g_fail_at = n;
}

/* ============================================================
** Fixture
** ============================================================ */

/* A volume written as UFSFMT does it, and the disk handle for it (not yet
** mounted). */
static void
format_vol(int v, unsigned nrec, const char *mountpath)
{
    UFSD_DISK *d = &g_disk[v];

    free(g_vol[v].img);
    g_vol[v].nrec = nrec;
    g_vol[v].img  = (unsigned char *)calloc(nrec, BSZ);

    CHECK_EQ(rig_format2(g_vol[v].img, nrec, BSZ, 8192U), 0,
             "the test volume is formatted");

    memset(d, 0, sizeof *d);
    d->dcb        = &g_vol[v];
    d->blksize    = BSZ;
    d->flags      = UFSD_DISK_OPEN | (v == 0 ? UFSD_DISK_ROOT : 0U);
    d->format     = (unsigned char)UFSD_FMT_2;
    d->mount_mode = UFSD_MOUNT_RW;
    strcpy(d->dsn, v == 0 ? "TEST.ROOT" : "TEST.MOUNT");
    strcpy(d->mountpath, mountpath);
}

/* What the mount does for a read/write disk: the superblock, then the
** storage of the allocator. */
static int
mount_vol(int v)
{
    UFSD_DISK *d = &g_disk[v];

    if (ufsd_fs_mount(d) != UFSD_RC_OK) return 0;
    return ufsd_fs_attach(&g_stc, d) == UFSD_RC_OK;
}

/* The server stops: what the caches hold is written, if the volumes still take
** writes, and given back.  After a crash (writes armed to fail) nothing
** reaches the image. */
static void
stop_server(void)
{
    unsigned i;

    for (i = 0; i < g_stc.ndisks; i++) {
        UFSD_DISK *d = g_stc.disks[i];

        if (d == NULL) continue;
        (void)ufsd_fs_close(d);
        (void)ufsd_bc_detach(&g_stc, d);
        (void)ufsd_cg_detach(&g_stc, d);
        ufsd_f2_umount(d);
        g_stc.disks[i] = NULL;
    }
    g_stc.ndisks = 0;
}

/* The server state a session needs: one disk, an empty file table, a cwd. */
static void
reset_server(void)
{
    unsigned i;

    memset(&g_stc, 0, sizeof g_stc);
    g_stc.ndisks   = 1;
    g_stc.disks[0] = &g_disk[0];
    g_stc.bc_max   = 8U;
    g_stc.cg_max   = 4U;
    for (i = 0; i < UFSD_MAX_DISKS; i++)
        g_stc.mountpt[i].pdisk = UFSD_MNT_NOPARENT;

    rig_session();
    g_fail_at = 0;
}

/* Mount the second filesystem on directory /m of the first. */
static int
mount_second(UFS *ufs)
{
    UFSDLIST st;

    if (ufs_mkdir(ufs, "/m") != UFSD_RC_OK
        || ufs_stat(ufs, "/m", &st) != UFSD_RC_OK)
        return 0;

    format_vol(1, NREC1, "/m");
    g_stc.disks[1]         = &g_disk[1];
    g_stc.ndisks           = 2;
    g_stc.mountpt[1].pdisk = 0;
    g_stc.mountpt[1].ino   = st.inode_number;
    g_stc.mountpt[1].pino  = UFSD_ROOT_INO;
    return mount_vol(1);
}

/* A session on a fresh root filesystem; with `mount`, the second one is
** mounted on /m. */
static UFS *
start(int mount)
{
    UFS *ufs;

    arm_crash(1);                       /* the old server's caches are lost */
    stop_server();
    format_vol(0, NREC0, "/");
    reset_server();
    if (!mount_vol(0)) return NULL;

    ufs = ufsnew();
    if (ufs != NULL && mount && !mount_second(ufs)) {
        ufsfree(&ufs);
        return NULL;
    }
    return ufs;
}

/* ============================================================
** Reading what is on a volume
** ============================================================ */

/* The inode as the server sees it now. */
static int
dino_of(int v, unsigned ino, UFSD_DINODE *d)
{
    return ufsd_fs_ino_read(&g_disk[v], ino, d);
}

/* Free space of a volume in fragments: whole free blocks and the loose free
** fragments of the superblock's totals. */
static unsigned
free_blocks(int v)
{
    const UFSD_F2 *f = g_disk[v].f2;

    return f->nbfree * f->frag + f->nffree;
}

/* ============================================================
** Audit: a small fsck over volume v
** ============================================================ */

typedef struct audit {
    unsigned dangling;      /* names that point at a free inode              */
    unsigned low;           /* inodes with fewer links than names            */
    unsigned unlinked;      /* inodes in use with no name and nlink > 0      */
    unsigned open_unnamed;  /* inodes in use with no name and nlink == 0     */
    unsigned miscount;      /* nlink != names (dirs: 2 + subdirectories)     */
    unsigned badparent;     /* ".." that is not the directory holding it     */
} AUDIT;

#define MAXINO 4096U

/* What the directories of a volume say about each inode. */
typedef struct census {
    unsigned names[MAXINO];     /* entries that name the inode             */
    unsigned subdirs[MAXINO];   /* subdirectories a directory holds        */
    unsigned holder[MAXINO];    /* a directory that names the inode        */
    unsigned dotdot[MAXINO];    /* what a directory's ".." says            */
} CENSUS;

static CENSUS g_census;

/* One entry of directory `dir`, read from the audit's own mount `ad`. */
static void
census_entry(UFSD_DISK *ad, unsigned dir, const UFSD_DIRITEM *e, AUDIT *a)
{
    UFSD_DINODE t;

    if (e->ino == 0 || strcmp(e->name, ".") == 0) return;
    if (strcmp(e->name, "..") == 0) {
        g_census.dotdot[dir] = e->ino;
        return;
    }
    if (e->ino >= MAXINO) return;

    if (ufsd_fs_ino_read(ad, e->ino, &t) != UFSD_RC_OK || t.mode == 0) {
        a->dangling++;
        return;
    }
    g_census.names[e->ino]++;
    g_census.holder[e->ino] = dir;
    if ((t.mode & UFSD_IFMT) == UFSD_IFDIR) g_census.subdirs[dir]++;
}

/* An inode in use that no directory names: still open (no link left) or lost. */
static void
count_unnamed(const UFSD_DINODE *d, AUDIT *a)
{
    if (d->nlink == 0) a->open_unnamed++;
    else               a->unlinked++;
}

/* Is the inode's link count what the census says it should be. */
static void
judge_inode(unsigned ino, const UFSD_DINODE *d, AUDIT *a)
{
    int      dir  = (d->mode & UFSD_IFMT) == UFSD_IFDIR;
    unsigned want = dir ? 2U + g_census.subdirs[ino] : g_census.names[ino];

    if (ino != UFSD_ROOT_INO && g_census.names[ino] == 0) {
        count_unnamed(d, a);
        return;
    }
    if (d->nlink < want) a->low++;
    if (d->nlink != want) a->miscount++;
    if (dir && ino != UFSD_ROOT_INO && g_census.dotdot[ino] != g_census.holder[ino])
        a->badparent++;
}

/* The image of volume v as it is on disk now, mounted read-only a second time
** and read through the format 2 modules.  What the live mount still holds in
** its caches is not in it. */
static void
audit(int v, AUDIT *a)
{
    UFSD_DISK   ad;
    UFSD_DINODE d;
    UFSD_DIRITEM it;
    unsigned    ino, nino, pos;

    memset(a, 0, sizeof *a);
    memset(&g_census, 0, sizeof g_census);
    memset(&ad, 0, sizeof ad);
    ad.dcb        = &g_vol[v];
    ad.blksize    = BSZ;
    ad.flags      = UFSD_DISK_OPEN | UFSD_DISK_RDONLY;
    ad.format     = (unsigned char)UFSD_FMT_2;
    ad.mount_mode = UFSD_MOUNT_RO;
    if (ufsd_fs_mount(&ad) != UFSD_RC_OK) {
        CHECK(0, "audit: the image mounts");
        a->dangling = 1U;
        return;
    }
    nino = ad.f2->ncg * ad.f2->ipg;
    if (nino > MAXINO) nino = MAXINO;

    for (ino = 2; ino < nino; ino++) {
        if (ufsd_fs_ino_read(&ad, ino, &d) != UFSD_RC_OK || d.mode == 0)
            continue;
        if ((d.mode & UFSD_IFMT) != UFSD_IFDIR) continue;
        pos = 0;
        while (ufsd_fs_dir_next(&ad, &d, &pos, &it) == UFSD_RC_OK)
            census_entry(&ad, ino, &it, a);
    }
    for (ino = 2; ino < nino; ino++) {
        if (ufsd_fs_ino_read(&ad, ino, &d) == UFSD_RC_OK && d.mode != 0)
            judge_inode(ino, &d, a);
    }
    ufsd_f2_umount(&ad);
}

/* Everything a clean volume has to be: what the live mount holds goes to the
** image, the directories agree with the inodes, and the bitmaps, counters and
** summaries agree with the blocks the inodes claim. */
static void
check_clean(int v, const char *what)
{
    AUDIT    a;
    char     msg[160];
    unsigned errs;

    CHECK_EQ(ufsd_fs_sync(&g_disk[v]), UFSD_RC_OK, "sync");
    audit(v, &a);
    snprintf(msg, sizeof msg, "%s: no name points at a free inode", what);
    CHECK_EQ(a.dangling, 0, msg);
    snprintf(msg, sizeof msg, "%s: no inode in use without a name", what);
    CHECK_EQ(a.unlinked, 0, msg);
    snprintf(msg, sizeof msg, "%s: every link count is the number of names", what);
    CHECK_EQ(a.miscount, 0, msg);
    snprintf(msg, sizeof msg, "%s: every .. names its parent", what);
    CHECK_EQ(a.badparent, 0, msg);

    g_img  = g_vol[v].img;
    g_nrec = g_vol[v].nrec;
    errs   = check_image(what);
    snprintf(msg, sizeof msg, "%s: no block is claimed twice, and the groups, "
             "summaries and totals agree with the bitmaps and the inodes", what);
    CHECK_EQ(errs, 0U, msg);
}

/* A time a format 2 inode can hold: seconds and microseconds, the first of the
** two forms of UFSTIMEV (the disk keeps seconds and nanoseconds, so a time in
** milliseconds past what 32 bits of seconds reach would not come back). */
static mtime64_t
nm_stamp2(unsigned tag)
{
    UFSTIMEV  t;
    mtime64_t r;

    memset(&t, 0, sizeof t);
    t.v1.seconds  = 1000000000U + tag;
    t.v1.useconds = 123456U + tag;
    memcpy(&r, &t, sizeof r);
    return r;
}

/* ============================================================
** UTIME
** ============================================================ */

static void
test_utime(void)
{
    UFS        *ufs = start(1);
    UFSD_DINODE d;
    mtime64_t   a1 = nm_stamp2(1), m1 = nm_stamp2(2), m2 = nm_stamp2(3), now;
    UFSDLIST    st;
    unsigned    ino;

    printf("\n--- UTIME ---\n");
    CHECK(ufs != NULL, "utime: session and /m");
    if (!ufs) return;
    memset(&now, 0, sizeof now);        /* mtime64() answers zero here */

    CHECK(nm_put_file(ufs, "/f", 100U, 1), "utime: /f written");
    ino = nm_ino_of(ufs, "/f");

    CHECK_EQ(ufs_utime(ufs, "/f", &a1, &m1), UFSD_RC_OK, "utime: both times set");
    CHECK_EQ(dino_of(0, ino, &d), UFSD_RC_OK, "utime: inode read");
    CHECK(nm_same8(&d.atime, &a1), "utime: access time is the one given");
    CHECK(nm_same8(&d.mtime, &m1), "utime: modification time is the one given");
    CHECK_EQ(ufs_stat(ufs, "/f", &st), UFSD_RC_OK, "utime: stat");
    CHECK_EQ(st.filesize, 100U, "utime: size untouched");

    CHECK_EQ(ufs_utime(ufs, "/f", NULL, &m2), UFSD_RC_OK, "utime: access time left to now");
    dino_of(0, ino, &d);
    CHECK(nm_same8(&d.atime, &now), "utime: a missing access time is the current time");
    CHECK(nm_same8(&d.mtime, &m2), "utime: modification time as given");

    ufs_utime(ufs, "/f", &a1, &m1);
    CHECK_EQ(ufs_utime(ufs, "/f", &a1, NULL), UFSD_RC_OK, "utime: modification time left to now");
    dino_of(0, ino, &d);
    CHECK(nm_same8(&d.atime, &a1), "utime: access time as given");
    CHECK(nm_same8(&d.mtime, &now), "utime: a missing modification time is the current time");

    ufs_utime(ufs, "/f", &a1, &m1);
    CHECK_EQ(ufs_utime(ufs, "/f", NULL, NULL), UFSD_RC_OK, "utime: both left to now");
    dino_of(0, ino, &d);
    CHECK(nm_same8(&d.atime, &now) && nm_same8(&d.mtime, &now),
          "utime: both are the current time");

    CHECK_EQ(ufs_utime(ufs, "/m", &a1, &m1), UFSD_RC_OK, "utime: a directory");
    CHECK_EQ(ufs_mkdir(ufs, "/d"), UFSD_RC_OK, "utime: /d");
    CHECK_EQ(ufs_utime(ufs, "/d", &a1, &m1), UFSD_RC_OK, "utime: a directory on the root filesystem");
    dino_of(0, nm_ino_of(ufs, "/d"), &d);
    CHECK(nm_same8(&d.mtime, &m1), "utime: the directory's time is set");

    /* A file on the mounted filesystem: that volume's inode changes. */
    CHECK(nm_put_file(ufs, "/m/g", 10U, 2), "utime: /m/g written");
    CHECK_EQ(ufs_utime(ufs, "/m/g", &a1, &m2), UFSD_RC_OK, "utime: file on the mounted filesystem");
    dino_of(1, nm_ino_of(ufs, "/m/g"), &d);
    CHECK(nm_same8(&d.mtime, &m2), "utime: the mounted filesystem's inode is changed");

    /* Errors */
    CHECK_EQ(ufs_utime(ufs, "/nofile", &a1, &m1), UFSD_RC_NOFILE, "utime: ENOENT");
    CHECK_EQ(ufs_utime(ufs, "/nodir/x", &a1, &m1), UFSD_RC_NOFILE, "utime: ENOENT, missing directory");
    CHECK_EQ(ufs_utime(ufs, "", &a1, &m1), UFSD_RC_INVALID, "utime: empty path");
    CHECK_EQ(ufs_utime(ufs, NULL, &a1, &m1), UFSD_RC_INVALID, "utime: no path");

    g_disk[1].mount_mode = UFSD_MOUNT_RO;
    CHECK_EQ(ufs_utime(ufs, "/m/g", &a1, &m1), UFSD_RC_ROFS, "utime: read-only filesystem");
    CHECK_EQ(ufs_utime(ufs, "/m/nofile", &a1, &m1), UFSD_RC_NOFILE,
             "utime: ENOENT before the read-only refusal");
    g_disk[1].mount_mode = UFSD_MOUNT_RW;
    strcpy(g_disk[1].mount_owner, "OTHER");
    strcpy(g_sess.owner, "USER");
    CHECK_EQ(ufs_utime(ufs, "/m/g", &a1, &m1), UFSD_RC_EACCES, "utime: mount of another owner");
    g_disk[1].mount_owner[0] = '\0';

    CHECK_EQ(ufs_last_rc(ufs), UFSD_RC_EACCES, "utime: last_rc keeps the code");
    check_clean(0, "utime");
    ufsfree(&ufs);
}

/* ============================================================
** STATFS
** ============================================================ */

static void
test_statfs(void)
{
    UFS       *ufs = start(1);
    UFSSTATFS  s0, s1, s2;
    const UFSD_F2 *f0, *f1;

    printf("\n--- STATFS ---\n");
    CHECK(ufs != NULL, "statfs: session and /m");
    if (!ufs) return;
    f0 = g_disk[0].f2;
    f1 = g_disk[1].f2;

    CHECK_EQ(ufs_statfs(ufs, "/", &s0), UFSD_RC_OK, "statfs: /");
    CHECK_EQ(s0.bsize, BSZ, "statfs: block size of the root filesystem");
    CHECK_EQ(s0.blocks, f0->dsize / FPB, "statfs: data blocks, whole blocks of the data fragments");
    CHECK(s0.blocks > 0U && s0.blocks < NREC0, "statfs: fewer data blocks than records");
    CHECK_EQ(s0.bfree, f0->nbfree, "statfs: free blocks");
    CHECK(s0.bfree > 0U && s0.bfree < s0.blocks, "statfs: some blocks are in use, most are free");
    CHECK_EQ(s0.files, f0->ncg * f0->ipg - 2U, "statfs: inodes, 0 and 1 not counted");
    CHECK_EQ(s0.ffree, f0->nifree, "statfs: free inodes");
    CHECK(s0.ffree > 0U && s0.ffree < s0.files, "statfs: the root directory uses an inode");
    CHECK_EQ(s0.namemax, UFSD_NAME_MAX_ANY, "statfs: longest name");
    CHECK_EQ(s0.flags, 0, "statfs: read/write mount");

    CHECK_EQ(ufs_statfs(ufs, "/m", &s1), UFSD_RC_OK, "statfs: the mount point");
    CHECK_EQ(s1.bsize, BSZ, "statfs: the mounted filesystem");
    CHECK_EQ(s1.blocks, f1->dsize / FPB, "statfs: data blocks of the mounted filesystem");
    CHECK(s1.blocks < s0.blocks, "statfs: it is the smaller volume");
    CHECK_EQ(s1.files, f1->ncg * f1->ipg - 2U, "statfs: inodes of the mounted filesystem");
    CHECK_EQ(s1.bfree, f1->nbfree, "statfs: its free blocks");

    CHECK(nm_put_file(ufs, "/m/g", 3U * BSZ, 1), "statfs: a file on /m");
    CHECK_EQ(ufs_statfs(ufs, "/m/g", &s2), UFSD_RC_OK, "statfs: a file on /m answers for /m");
    CHECK_EQ(s2.blocks, s1.blocks, "statfs: the file's filesystem is /m's");
    CHECK_EQ(s2.bfree, s1.bfree - 3U, "statfs: three blocks used");
    CHECK_EQ(s2.ffree, s1.ffree - 1U, "statfs: one inode used");
    CHECK_EQ(s2.files, s1.files, "statfs: the inode total does not change");

    CHECK_EQ(ufs_statfs(ufs, "/", &s2), UFSD_RC_OK, "statfs: / again");
    CHECK_EQ(s2.bfree, s0.bfree, "statfs: the root filesystem did not change");

    CHECK_EQ(ufs_remove(ufs, "/m/g"), UFSD_RC_OK, "statfs: file removed");
    CHECK_EQ(ufs_statfs(ufs, "/m", &s2), UFSD_RC_OK, "statfs: after the remove");
    CHECK_EQ(s2.bfree, s1.bfree, "statfs: the blocks are back");
    CHECK_EQ(s2.ffree, s1.ffree, "statfs: the inode is back");

    g_disk[1].mount_mode = UFSD_MOUNT_RO;
    CHECK_EQ(ufs_statfs(ufs, "/m", &s2), UFSD_RC_OK, "statfs: read-only mount answers");
    CHECK_EQ(s2.flags, UFS_STFS_RDONLY, "statfs: read-only flag");
    g_disk[1].mount_mode = UFSD_MOUNT_RW;
    strcpy(g_disk[1].mount_owner, "OTHER");
    CHECK_EQ(ufs_statfs(ufs, "/m", &s2), UFSD_RC_OK, "statfs: owner mount answers");
    CHECK_EQ(s2.flags, UFS_STFS_OWNER, "statfs: owner flag");
    g_disk[1].mount_owner[0] = '\0';

    CHECK_EQ(ufs_statfs(ufs, "/nofile", &s2), UFSD_RC_NOFILE, "statfs: ENOENT");
    CHECK_EQ(ufs_statfs(ufs, "", &s2), UFSD_RC_INVALID, "statfs: empty path");
    CHECK_EQ(ufs_statfs(ufs, "/", NULL), UFSD_RC_INVALID, "statfs: no result area");
    ufsfree(&ufs);
}

/* ============================================================
** LINK
** ============================================================ */

/* Runs `op` once with the Nth block write and every later one failing, for
** every N up to the writes the clean run needed, and audits each frozen
** volume.  `build` makes the starting state on a fresh volume and `op`
** performs the request.
**
** A request on a format 2 disk changes the cached copies of its blocks and
** the server writes them once, at the end of the request: the order of the
** writes is the order the block buffer and the group cache flush in (by
** place on the disk), not the order of the updates, so a crash inside that
** flush can leave a name removed before the new one is entered.  LINK, a
** rename inside one directory and a rename over a file are flushed in a safe
** order and are held to it (`ordered`); the renames that move a name to
** another directory are not, and their crash points are counted and
** reported, not failed. */
typedef struct crash_case {
    const char *label;
    void      (*build)(UFS *ufs);
    int       (*op)(UFS *ufs);
    int         allow_leak;     /* the request destroys an inode: a crash may
                                ** leave it without a name (nlink > 0)    */
    int         ordered;        /* 1: no crash point may leave a name without
                                ** its inode, fewer links than names or an
                                ** inode without a name; 0: counted only */
} CRASH_CASE;

static void
crash_run(const CRASH_CASE *cc)
{
    unsigned total, n, violations = 0;
    char     msg[160];
    AUDIT    a;
    UFS     *ufs;

    ufs = start(0);
    cc->build(ufs);
    arm_crash(0);
    CHECK_EQ(cc->op(ufs), UFSD_RC_OK, cc->label);
    total = g_writes;
    check_clean(0, cc->label);
    ufsfree(&ufs);
    snprintf(msg, sizeof msg, "%s: the clean run writes blocks", cc->label);
    CHECK(total > 0, msg);

    for (n = 1; n <= total; n++) {
        unsigned bad;

        ufs = start(0);
        cc->build(ufs);
        arm_crash(n);
        (void)cc->op(ufs);
        g_fail_at = 0;                  /* the audit reads only */
        audit(0, &a);                   /* the image, not the lost server's caches */
        bad = a.dangling + a.low;
        if (!cc->allow_leak) bad += a.unlinked;
        else if (a.unlinked > 1U) bad += a.unlinked;
        if (bad != 0U) {
            violations++;
            if (cc->ordered) {
                snprintf(msg, sizeof msg,
                         "%s: stopped at write %u of %u: dangling %u, low %u, "
                         "unlinked %u", cc->label, n, total,
                         a.dangling, a.low, a.unlinked);
                CHECK(bad == 0U, msg);
            }
        }
        ufsfree(&ufs);
    }
    if (cc->ordered) {
        snprintf(msg, sizeof msg,
                 "%s: no crash point leaves a name without an inode, fewer "
                 "links than names, or an inode with no name", cc->label);
        CHECK_EQ(violations, 0U, msg);
    } else {
        printf("  NOTE: %s: %u of %u crash points leave a name without its "
               "inode or an inode without a name\n", cc->label, violations, total);
    }
}

static void
build_one_file(UFS *ufs)
{
    nm_put_file(ufs, "/f", 100U, 1);
    ufs_mkdir(ufs, "/d");
}

static int
op_link(UFS *ufs)
{
    return ufs_link(ufs, "/f", "/d/g");
}

static void
test_link(void)
{
    UFS        *ufs = start(1);
    UFSD_DINODE d;
    unsigned    ino, free0;
    UFSDLIST    st;
    static const CRASH_CASE crash = { "link: crash points", build_one_file,
                                      op_link, 0, 1 };

    printf("\n--- LINK ---\n");
    CHECK(ufs != NULL, "link: session and /m");
    if (!ufs) return;

    CHECK(nm_put_file(ufs, "/f", 1300U, 7), "link: /f written");
    CHECK_EQ(ufs_mkdir(ufs, "/d"), UFSD_RC_OK, "link: /d");
    ino   = nm_ino_of(ufs, "/f");
    free0 = free_blocks(0);

    CHECK_EQ(ufs_link(ufs, "/f", "/g"), UFSD_RC_OK, "link: /f to /g");
    CHECK_EQ(nm_ino_of(ufs, "/g"), ino, "link: both names are the same inode");
    CHECK_EQ(nm_nlink_of(ufs, "/f"), 2, "link: two links");
    CHECK_EQ(nm_nlink_of(ufs, "/g"), 2, "link: two links, seen through the new name");
    CHECK(nm_file_is(ufs, "/g", 1300U, 7), "link: the new name reads the content");
    CHECK_EQ(free_blocks(0), free0, "link: no block is used");
    check_clean(0, "link");

    CHECK_EQ(ufs_link(ufs, "/f", "/d/h"), UFSD_RC_OK, "link: into another directory");
    CHECK_EQ(nm_nlink_of(ufs, "/d/h"), 3, "link: three links");

    CHECK_EQ(ufs_remove(ufs, "/f"), UFSD_RC_OK, "link: first name removed");
    CHECK_EQ(nm_nlink_of(ufs, "/g"), 2, "link: two links remain");
    CHECK(nm_file_is(ufs, "/g", 1300U, 7), "link: the content survives");
    CHECK_EQ(free_blocks(0), free0, "link: still no block freed");
    CHECK_EQ(ufs_remove(ufs, "/g"), UFSD_RC_OK, "link: second name removed");
    CHECK_EQ(ufs_remove(ufs, "/d/h"), UFSD_RC_OK, "link: last name removed");
    CHECK(free_blocks(0) > free0, "link: the last name frees the blocks");
    CHECK_EQ(dino_of(0, ino, &d), UFSD_RC_OK, "link: inode read");
    CHECK_EQ(d.mode, 0, "link: and the inode");
    check_clean(0, "link: after the last remove");

    /* Errors */
    CHECK(nm_put_file(ufs, "/f", 10U, 1), "link: /f again");
    CHECK(nm_put_file(ufs, "/e", 10U, 2), "link: /e");
    CHECK_EQ(ufs_link(ufs, "/nofile", "/x"), UFSD_RC_NOFILE, "link: ENOENT, old name");
    CHECK_EQ(ufs_link(ufs, "/nodir/f", "/x"), UFSD_RC_NOFILE, "link: ENOENT, old directory");
    CHECK_EQ(ufs_link(ufs, "/f", "/e"), UFSD_RC_EXIST, "link: EEXIST");
    CHECK_EQ(ufs_link(ufs, "/f", "/f"), UFSD_RC_EXIST, "link: EEXIST, onto itself");
    CHECK_EQ(ufs_link(ufs, "/f", "/d"), UFSD_RC_EXIST, "link: EEXIST, a directory");
    CHECK_EQ(ufs_link(ufs, "/f", "/nodir/x"), UFSD_RC_NOFILE, "link: ENOENT, new directory");
    CHECK_EQ(ufs_link(ufs, "/f", "/e/x"), UFSD_RC_NOTDIR, "link: ENOTDIR, new parent is a file");
    CHECK_EQ(ufs_link(ufs, "/d", "/dd"), UFSD_RC_PERM, "link: EPERM, a directory");
    CHECK_EQ(ufs_link(ufs, "/d", "/d"), UFSD_RC_EXIST, "link: EEXIST before EPERM");
    CHECK_EQ(ufs_link(ufs, "/f", "/m/f"), UFSD_RC_XDEV, "link: EXDEV, into the mount");
    CHECK(nm_put_file(ufs, "/m/p", 10U, 3), "link: /m/p");
    CHECK_EQ(ufs_link(ufs, "/m/p", "/p"), UFSD_RC_XDEV, "link: EXDEV, out of the mount");
    CHECK_EQ(ufs_link(ufs, "/m/p", "/m/q"), UFSD_RC_OK, "link: inside the mount");
    CHECK_EQ(nm_nlink_of(ufs, "/m/q"), 2, "link: two links on the mounted filesystem");
    CHECK_EQ(ufs_link(ufs, "", "/x"), UFSD_RC_INVALID, "link: empty old path");
    CHECK_EQ(ufs_link(ufs, "/f", ""), UFSD_RC_INVALID, "link: empty new path");
    CHECK_EQ(nm_nlink_of(ufs, "/f"), 1, "link: the refused requests changed nothing");

    /* link count at its limit */
    ino = nm_ino_of(ufs, "/f");
    dino_of(0, ino, &d);
    d.nlink = 0xFFFFU;
    ufsd_fs_ino_write(&g_disk[0], ino, &d);
    CHECK_EQ(ufs_link(ufs, "/f", "/more"), UFSD_RC_MLINK, "link: EMLINK at 65535 links");
    CHECK(!nm_exists(ufs, "/more"), "link: and no name was made");
    d.nlink = 1;
    ufsd_fs_ino_write(&g_disk[0], ino, &d);

    g_disk[1].mount_mode = UFSD_MOUNT_RO;
    CHECK_EQ(ufs_link(ufs, "/m/p", "/m/r"), UFSD_RC_ROFS, "link: read-only filesystem");
    CHECK_EQ(ufs_link(ufs, "/m/nofile", "/m/r"), UFSD_RC_NOFILE, "link: ENOENT before the read-only refusal");
    g_disk[1].mount_mode = UFSD_MOUNT_RW;
    strcpy(g_disk[1].mount_owner, "OTHER");
    strcpy(g_sess.owner, "USER");
    CHECK_EQ(ufs_link(ufs, "/m/p", "/m/r"), UFSD_RC_EACCES, "link: mount of another owner");
    g_disk[1].mount_owner[0] = '\0';
    CHECK(!nm_exists(ufs, "/m/r"), "link: nothing made on the refused mount");

    /* the 59 characters of format 1 are gone: a name of 200 characters fits.
    ** (A request carries 256 bytes, so a longer name than 252 cannot be made
    ** with LINK, and one past 255 cannot be sent at all.) */
    {
        char path[300];
        char name[256];

        memset(name, 'n', 200);
        name[200] = '\0';
        snprintf(path, sizeof path, "/%s", name);
        CHECK_EQ(ufs_link(ufs, "/f", path), UFSD_RC_OK, "link: a name of 200 characters");
        CHECK_EQ(ufs_stat(ufs, "/f", &st), UFSD_RC_OK, "link: /f still there");
        CHECK_EQ(st.nlink, 2, "link: the long name was added");
        CHECK_EQ(ufs_remove(ufs, path), UFSD_RC_OK, "link: the long name is removed");
        memset(name, 'm', 255);
        name[255] = '\0';
        CHECK_EQ(ufs_mkdir(ufs, name), UFSD_RC_OK, "link: a directory of 255 characters");
        CHECK_EQ(ufs_rmdir(ufs, name), UFSD_RC_OK, "link: and it is removed");
    }
    check_clean(0, "link: after the errors");
    ufsfree(&ufs);

    crash_run(&crash);
}

/* ============================================================
** Remove (and rename over) a file that is open
** ============================================================ */

#define BIG  (40U * BSZ)        /* 40 blocks: direct and single indirect */

static void
test_open_survives(void)
{
    UFS        *ufs = start(1);
    UFSFILE    *r, *r2, *w;
    UFSD_DINODE d;
    unsigned    ino, free_before, free_with, used;
    AUDIT       a;

    printf("\n--- an open file outlives its last name ---\n");
    CHECK(ufs != NULL, "open: session");
    if (!ufs) return;

    free_before = free_blocks(0);
    CHECK(nm_put_file(ufs, "/f", BIG, 11), "open: /f written");
    free_with = free_blocks(0);
    used      = free_before - free_with;
    CHECK(used >= 40U * FPB, "open: the file takes its blocks (and an indirect block)");
    ino = nm_ino_of(ufs, "/f");

    r = ufs_fopen(ufs, "/f", "r");
    CHECK(r != NULL, "open: opened for reading");
    CHECK_EQ(ufs_remove(ufs, "/f"), UFSD_RC_OK, "open: removed while open");
    CHECK(!nm_exists(ufs, "/f"), "open: the name is gone");
    CHECK_EQ(free_blocks(0), free_with, "open: the blocks are still the file's");
    CHECK_EQ(dino_of(0, ino, &d), UFSD_RC_OK, "open: inode read");
    CHECK(d.mode != 0 && d.nlink == 0, "open: the inode stays, with no link");
    audit(0, &a);
    CHECK_EQ(a.open_unnamed, 1, "open: one inode kept for the open file");
    CHECK_EQ(a.unlinked, 0, "open: and it counts no link");

    /* The name is free again: a new file under it must not reuse the inode
    ** or a block of the open file. */
    CHECK(nm_put_file(ufs, "/f", 3U * BSZ, 12), "open: /f written anew");
    CHECK(nm_ino_of(ufs, "/f") != ino, "open: the new file has another inode");
    CHECK(nm_file_is(ufs, "/f", 3U * BSZ, 12), "open: the new file reads as written");
    audit(0, &a);
    check_clean(0, "open: the new file beside the open one");
    CHECK(nm_read_matches(r, BIG, 11), "open: the open file still reads all it had");

    ufs_fclose(&r);
    audit(0, &a);
    CHECK_EQ(a.open_unnamed, 0, "open: the close frees the inode");
    CHECK_EQ(dino_of(0, ino, &d), UFSD_RC_OK, "open: inode read after the close");
    CHECK_EQ(d.mode, 0, "open: it is cleared on the volume");
    CHECK_EQ(free_blocks(0), free_before - 3U * FPB,
             "open: the close frees every block of the old file");
    ufs_remove(ufs, "/f");
    CHECK_EQ(free_blocks(0), free_before, "open: after the close every block is free");
    check_clean(0, "open: after the close");

    /* two readers: the first close keeps the blocks */
    CHECK(nm_put_file(ufs, "/f", BIG, 13), "open: /f for two readers");
    free_with = free_blocks(0);
    r  = ufs_fopen(ufs, "/f", "r");
    r2 = ufs_fopen(ufs, "/f", "r");
    CHECK(r != NULL && r2 != NULL, "open: two readers");
    ufs_remove(ufs, "/f");
    ufs_fclose(&r);
    CHECK_EQ(free_blocks(0), free_with, "open: the first close frees nothing");
    CHECK(nm_read_matches(r2, BIG, 13), "open: the other reader reads on");
    ufs_fclose(&r2);
    CHECK_EQ(free_blocks(0), free_before, "open: the last close frees everything");
    check_clean(0, "open: two readers");

    /* a writer keeps writing into the unlinked file */
    w = ufs_fopen(ufs, "/f", "w");
    CHECK(w != NULL, "open: a writer");
    {
        unsigned char *buf = (unsigned char *)malloc(BIG);
        nm_fill(buf, BIG, 14);
        CHECK_EQ(ufs_fwrite(buf, 1, BIG / 2U, w), BIG / 2U, "open: first half written");
        ufs_fsync(w);
        CHECK_EQ(ufs_remove(ufs, "/f"), UFSD_RC_OK, "open: removed under the writer");
        CHECK_EQ(ufs_fwrite(buf + BIG / 2U, 1, BIG / 2U, w), BIG / 2U,
                 "open: second half written to the unlinked file");
        ufs_fclose(&w);
        free(buf);
    }
    CHECK_EQ(free_blocks(0), free_before, "open: the writer's close frees what it took");
    check_clean(0, "open: after the writer closed");

    /* a hard link keeps the file whatever is open */
    CHECK(nm_put_file(ufs, "/f", BIG, 15), "open: /f with a second name");
    ufs_link(ufs, "/f", "/g");
    r = ufs_fopen(ufs, "/f", "r");
    ufs_remove(ufs, "/f");
    audit(0, &a);
    CHECK_EQ(a.open_unnamed, 0, "open: a file with a name left is not held open");
    CHECK_EQ(nm_nlink_of(ufs, "/g"), 1, "open: one link left");
    ufs_remove(ufs, "/g");
    audit(0, &a);
    CHECK_EQ(a.open_unnamed, 1, "open: the second remove keeps it for the reader");
    ufs_fclose(&r);
    CHECK_EQ(free_blocks(0), free_before, "open: the close frees it");
    check_clean(0, "open: hard linked file");

    /* a directory handle is not an open file */
    CHECK_EQ(ufs_mkdir(ufs, "/d"), UFSD_RC_OK, "open: /d");
    CHECK(nm_put_file(ufs, "/d/x", 10U, 1), "open: /d/x");
    {
        UFSDDESC *dd = ufs_diropen(ufs, "/d", "*");
        CHECK(dd != NULL, "open: directory handle");
        ufs_remove(ufs, "/d/x");
        check_clean(0, "open: removed beside an open directory");
        ufs_dirclose(&dd);
    }
    ufsfree(&ufs);
}

/* ============================================================
** RENAME
** ============================================================ */

static void
build_rename_file(UFS *ufs)
{
    nm_put_file(ufs, "/f", 100U, 1);
    ufs_mkdir(ufs, "/d");
}

static int
op_rename_same_dir(UFS *ufs)
{
    return ufs_rename(ufs, "/f", "/g");
}

static int
op_rename_other_dir(UFS *ufs)
{
    return ufs_rename(ufs, "/f", "/d/g");
}

static void
build_rename_over_file(UFS *ufs)
{
    nm_put_file(ufs, "/f", 100U, 1);
    nm_put_file(ufs, "/g", 700U, 2);
}

static int
op_rename_over_file(UFS *ufs)
{
    return ufs_rename(ufs, "/f", "/g");
}

static void
build_rename_dir(UFS *ufs)
{
    ufs_mkdir(ufs, "/a");
    ufs_mkdir(ufs, "/b");
    ufs_mkdir(ufs, "/a/s");
    nm_put_file(ufs, "/a/s/x", 100U, 1);
}

static int
op_rename_dir_across(UFS *ufs)
{
    return ufs_rename(ufs, "/a/s", "/b/t");
}

static void
build_rename_dir_over(UFS *ufs)
{
    ufs_mkdir(ufs, "/a");
    ufs_mkdir(ufs, "/b");
    ufs_mkdir(ufs, "/a/s");
    ufs_mkdir(ufs, "/b/t");
    nm_put_file(ufs, "/a/s/x", 100U, 1);
}

static void
test_rename(void)
{
    UFS        *ufs = start(1);
    UFSD_DINODE d;
    UFSDLIST    st;
    unsigned    ino, ino_g, free0, free1, a_ino, b_ino;
    UFSFILE    *r;
    static const CRASH_CASE c1 = { "rename file, same directory",
                                   build_rename_file, op_rename_same_dir, 0, 1 };
    static const CRASH_CASE c2 = { "rename file, other directory",
                                   build_rename_file, op_rename_other_dir, 0, 0 };
    static const CRASH_CASE c3 = { "rename file over a file",
                                   build_rename_over_file, op_rename_over_file, 1, 1 };
    static const CRASH_CASE c4 = { "rename directory to another parent",
                                   build_rename_dir, op_rename_dir_across, 0, 0 };
    static const CRASH_CASE c5 = { "rename directory over an empty directory",
                                   build_rename_dir_over, op_rename_dir_across, 1, 0 };

    printf("\n--- RENAME ---\n");
    CHECK(ufs != NULL, "rename: session and /m");
    if (!ufs) return;

    /* A file */
    CHECK(nm_put_file(ufs, "/f", 1300U, 7), "rename: /f written");
    CHECK_EQ(ufs_mkdir(ufs, "/d"), UFSD_RC_OK, "rename: /d");
    ino   = nm_ino_of(ufs, "/f");
    free0 = free_blocks(0);

    CHECK_EQ(ufs_rename(ufs, "/f", "/g"), UFSD_RC_OK, "rename: file, same directory");
    CHECK(!nm_exists(ufs, "/f"), "rename: the old name is gone");
    CHECK_EQ(nm_ino_of(ufs, "/g"), ino, "rename: the new name has the same inode");
    CHECK_EQ(nm_nlink_of(ufs, "/g"), 1, "rename: one link");
    CHECK(nm_file_is(ufs, "/g", 1300U, 7), "rename: content kept");
    CHECK_EQ(free_blocks(0), free0, "rename: no block moved");
    check_clean(0, "rename file");

    CHECK_EQ(ufs_rename(ufs, "/g", "/d/h"), UFSD_RC_OK, "rename: file to another directory");
    CHECK(!nm_exists(ufs, "/g"), "rename: gone from the old directory");
    CHECK_EQ(nm_ino_of(ufs, "/d/h"), ino, "rename: same inode in the new one");
    CHECK(nm_file_is(ufs, "/d/h", 1300U, 7), "rename: content kept in the new directory");
    check_clean(0, "rename file to another directory");

    CHECK_EQ(ufs_rename(ufs, "/d/h", "d/i"), UFSD_RC_OK, "rename: relative new path");
    CHECK_EQ(ufs_rename(ufs, "/d/i", "/d/i"), UFSD_RC_OK, "rename: onto itself does nothing");
    CHECK_EQ(nm_ino_of(ufs, "/d/i"), ino, "rename: onto itself leaves the file");
    CHECK_EQ(nm_nlink_of(ufs, "/d/i"), 1, "rename: onto itself leaves one link");

    /* two names of one inode: renaming one onto the other does nothing */
    CHECK_EQ(ufs_link(ufs, "/d/i", "/d/j"), UFSD_RC_OK, "rename: second name");
    CHECK_EQ(ufs_rename(ufs, "/d/i", "/d/j"), UFSD_RC_OK, "rename: one name onto the other");
    CHECK(nm_exists(ufs, "/d/i") && nm_exists(ufs, "/d/j"), "rename: both names stay");
    CHECK_EQ(nm_nlink_of(ufs, "/d/i"), 2, "rename: two links stay");
    ufs_remove(ufs, "/d/j");
    ufs_remove(ufs, "/d/i");

    /* Replacing a file */
    CHECK(nm_put_file(ufs, "/f", 100U, 1), "rename: /f");
    CHECK(nm_put_file(ufs, "/g", 5U * BSZ, 2), "rename: /g, to be replaced");
    ino_g = nm_ino_of(ufs, "/g");
    free1 = free_blocks(0);
    CHECK_EQ(ufs_rename(ufs, "/f", "/g"), UFSD_RC_OK, "rename: over an existing file");
    CHECK(nm_file_is(ufs, "/g", 100U, 1), "rename: the new name has the moved content");
    CHECK(!nm_exists(ufs, "/f"), "rename: old name gone");
    CHECK(free_blocks(0) > free1, "rename: the replaced file's blocks are free");
    dino_of(0, ino_g, &d);
    CHECK_EQ(d.mode, 0, "rename: and its inode");
    check_clean(0, "rename over a file");
    ufs_remove(ufs, "/g");

    /* Replacing a file that is open: it lives until the close */
    CHECK(nm_put_file(ufs, "/f", 100U, 1), "rename: /f");
    CHECK(nm_put_file(ufs, "/g", BIG, 3), "rename: /g, open while replaced");
    free1 = free_blocks(0);
    r = ufs_fopen(ufs, "/g", "r");
    CHECK_EQ(ufs_rename(ufs, "/f", "/g"), UFSD_RC_OK, "rename: over an open file");
    CHECK_EQ(free_blocks(0), free1, "rename: the open file keeps its blocks");
    CHECK(nm_read_matches(r, BIG, 3), "rename: the open file reads on");
    ufs_fclose(&r);
    CHECK(free_blocks(0) > free1, "rename: the close frees them");
    CHECK(nm_file_is(ufs, "/g", 100U, 1), "rename: the name holds the moved file");
    check_clean(0, "rename over an open file");
    ufs_remove(ufs, "/g");

    /* A directory in the same parent */
    CHECK_EQ(ufs_mkdir(ufs, "/a"), UFSD_RC_OK, "rename: /a");
    CHECK_EQ(ufs_mkdir(ufs, "/b"), UFSD_RC_OK, "rename: /b");
    CHECK_EQ(ufs_mkdir(ufs, "/a/s"), UFSD_RC_OK, "rename: /a/s");
    CHECK(nm_put_file(ufs, "/a/s/x", 100U, 1), "rename: /a/s/x");
    a_ino = nm_ino_of(ufs, "/a");
    b_ino = nm_ino_of(ufs, "/b");
    ino   = nm_ino_of(ufs, "/a/s");
    CHECK_EQ(nm_nlink_of(ufs, "/a"), 3, "rename: /a counts its subdirectory");
    CHECK_EQ(nm_nlink_of(ufs, "/b"), 2, "rename: /b counts none");
    check_clean(0, "rename: before the directory moves");

    CHECK_EQ(ufs_rename(ufs, "/a/s", "/a/u"), UFSD_RC_OK, "rename: directory, same parent");
    CHECK_EQ(nm_ino_of(ufs, "/a/u"), ino, "rename: same inode");
    CHECK_EQ(nm_dotdot_of(ufs, "/a/u"), a_ino, "rename: .. still names /a");
    CHECK_EQ(nm_nlink_of(ufs, "/a"), 3, "rename: /a still counts it");
    CHECK(nm_file_is(ufs, "/a/u/x", 100U, 1), "rename: contents reachable");
    check_clean(0, "rename directory, same parent");

    /* A directory to another parent */
    CHECK_EQ(ufs_rename(ufs, "/a/u", "/b/t"), UFSD_RC_OK, "rename: directory to another parent");
    CHECK(!nm_exists(ufs, "/a/u"), "rename: gone from /a");
    CHECK_EQ(nm_ino_of(ufs, "/b/t"), ino, "rename: same inode under /b");
    CHECK_EQ(nm_dotdot_of(ufs, "/b/t"), b_ino, "rename: .. now names /b");
    CHECK_EQ(nm_nlink_of(ufs, "/a"), 2, "rename: /a lost a subdirectory");
    CHECK_EQ(nm_nlink_of(ufs, "/b"), 3, "rename: /b gained one");
    CHECK_EQ(nm_nlink_of(ufs, "/b/t"), 2, "rename: the moved directory keeps its count");
    CHECK(nm_file_is(ufs, "/b/t/x", 100U, 1), "rename: contents reachable at the new place");
    check_clean(0, "rename directory to another parent");

    /* Over directories */
    CHECK_EQ(ufs_mkdir(ufs, "/c"), UFSD_RC_OK, "rename: /c, empty");
    CHECK_EQ(ufs_mkdir(ufs, "/e"), UFSD_RC_OK, "rename: /e");
    CHECK(nm_put_file(ufs, "/e/y", 10U, 1), "rename: /e/y");
    CHECK_EQ(ufs_rename(ufs, "/b/t", "/e"), UFSD_RC_NOTEMPTY, "rename: ENOTEMPTY, target holds a name");
    CHECK_EQ(ufs_rename(ufs, "/c", "/e"), UFSD_RC_NOTEMPTY, "rename: ENOTEMPTY, an empty directory over it");
    CHECK(nm_exists(ufs, "/e/y") && nm_exists(ufs, "/b/t/x"), "rename: ENOTEMPTY changed nothing");
    ufs_remove(ufs, "/e/y");
    ufs_rmdir(ufs, "/e");
    ufs_remove(ufs, "/b/t/x");
    free0 = free_blocks(0);
    CHECK_EQ(ufs_rename(ufs, "/b/t", "/c"), UFSD_RC_OK, "rename: directory over an empty directory");
    CHECK(!nm_exists(ufs, "/b/t"), "rename: source gone");
    CHECK_EQ(nm_ino_of(ufs, "/c"), ino, "rename: the moved directory holds the name");
    CHECK_EQ(nm_dotdot_of(ufs, "/c"), UFSD_ROOT_INO, "rename: .. is the root");
    CHECK_EQ(nm_nlink_of(ufs, "/b"), 2, "rename: /b lost its subdirectory");
    CHECK(free_blocks(0) > free0, "rename: the replaced directory's block is free");
    check_clean(0, "rename over an empty directory");

    /* File vs directory */
    CHECK(nm_put_file(ufs, "/f", 10U, 1), "rename: /f");
    CHECK_EQ(ufs_rename(ufs, "/f", "/c"), UFSD_RC_ISDIR, "rename: EISDIR, a file over a directory");
    CHECK_EQ(ufs_rename(ufs, "/c", "/f"), UFSD_RC_NOTDIR, "rename: ENOTDIR, a directory over a file");
    CHECK_EQ(ufs_rename(ufs, "/f", "/f/x"), UFSD_RC_NOTDIR, "rename: ENOTDIR, new parent is a file");

    /* Below itself */
    CHECK_EQ(ufs_mkdir(ufs, "/p"), UFSD_RC_OK, "rename: /p");
    CHECK_EQ(ufs_mkdir(ufs, "/p/q"), UFSD_RC_OK, "rename: /p/q");
    CHECK_EQ(ufs_mkdir(ufs, "/p/q/r"), UFSD_RC_OK, "rename: /p/q/r");
    CHECK_EQ(ufs_rename(ufs, "/p", "/p/q/r/z"), UFSD_RC_INVALID, "rename: EINVAL, deep below itself");
    CHECK_EQ(ufs_rename(ufs, "/p", "/p/z"), UFSD_RC_INVALID, "rename: EINVAL, directly below itself");
    CHECK_EQ(ufs_rename(ufs, "/p/q", "/p/q/z"), UFSD_RC_INVALID, "rename: EINVAL, inside itself");
    CHECK_EQ(ufs_rename(ufs, "/p/q/r", "/p/z"), UFSD_RC_OK, "rename: up one level is fine");
    CHECK_EQ(ufs_rename(ufs, "/p/q", "/q"), UFSD_RC_OK, "rename: up to the root");
    check_clean(0, "rename: after the refusals");

    /* Errors */
    CHECK_EQ(ufs_rename(ufs, "/nofile", "/x"), UFSD_RC_NOFILE, "rename: ENOENT, old name");
    CHECK_EQ(ufs_rename(ufs, "/nodir/f", "/x"), UFSD_RC_NOFILE, "rename: ENOENT, old directory");
    CHECK_EQ(ufs_rename(ufs, "/f", "/nodir/x"), UFSD_RC_NOFILE, "rename: ENOENT, new directory");
    CHECK_EQ(ufs_rename(ufs, "/", "/x"), UFSD_RC_INVALID, "rename: EINVAL, the root");
    CHECK_EQ(ufs_rename(ufs, "/f", "/"), UFSD_RC_INVALID, "rename: EINVAL, onto the root");
    CHECK_EQ(ufs_rename(ufs, "/c/.", "/x"), UFSD_RC_INVALID, "rename: EINVAL, .");
    CHECK_EQ(ufs_rename(ufs, "/c/..", "/x"), UFSD_RC_INVALID, "rename: EINVAL, ..");
    CHECK_EQ(ufs_rename(ufs, "/f", "/c/."), UFSD_RC_INVALID, "rename: EINVAL, onto .");
    CHECK_EQ(ufs_rename(ufs, "", "/x"), UFSD_RC_INVALID, "rename: empty old path");
    CHECK_EQ(ufs_rename(ufs, "/f", ""), UFSD_RC_INVALID, "rename: empty new path");
    CHECK(nm_exists(ufs, "/f"), "rename: the refused requests changed nothing");

    /* Across mounts */
    CHECK(nm_put_file(ufs, "/m/p", 10U, 3), "rename: /m/p");
    CHECK_EQ(ufs_rename(ufs, "/f", "/m/f"), UFSD_RC_XDEV, "rename: EXDEV, into the mount");
    CHECK_EQ(ufs_rename(ufs, "/m/p", "/p"), UFSD_RC_XDEV, "rename: EXDEV, out of the mount");
    CHECK_EQ(ufs_mkdir(ufs, "/m/dd"), UFSD_RC_OK, "rename: /m/dd");
    CHECK_EQ(ufs_rename(ufs, "/c", "/m/c"), UFSD_RC_XDEV, "rename: EXDEV, a directory");
    CHECK_EQ(ufs_rename(ufs, "/m/p", "/m/q"), UFSD_RC_OK, "rename: inside the mount");
    CHECK(nm_file_is(ufs, "/m/q", 10U, 3), "rename: content in the mount");
    CHECK_EQ(ufs_rename(ufs, "/m/dd", "/m/ee"), UFSD_RC_OK, "rename: directory inside the mount");
    CHECK(nm_exists(ufs, "/f"), "rename: nothing lost across the mount refusals");
    check_clean(1, "rename: the mounted filesystem");

    /* A mount point is not renamed or replaced */
    CHECK_EQ(ufs_rename(ufs, "m", "mm"), UFSD_RC_BUSY, "rename: EBUSY, a mount point");
    CHECK_EQ(ufs_rename(ufs, "/c", "m"), UFSD_RC_BUSY, "rename: EBUSY, onto a mount point");
    CHECK(nm_exists(ufs, "/m/q"), "rename: the mounted filesystem is still reachable");

    /* Read-only and owner */
    g_disk[1].mount_mode = UFSD_MOUNT_RO;
    CHECK_EQ(ufs_rename(ufs, "/m/q", "/m/r"), UFSD_RC_ROFS, "rename: read-only filesystem");
    CHECK_EQ(ufs_rename(ufs, "/m/nofile", "/m/r"), UFSD_RC_NOFILE, "rename: ENOENT before the read-only refusal");
    g_disk[1].mount_mode = UFSD_MOUNT_RW;
    strcpy(g_disk[1].mount_owner, "OTHER");
    strcpy(g_sess.owner, "USER");
    CHECK_EQ(ufs_rename(ufs, "/m/q", "/m/r"), UFSD_RC_EACCES, "rename: mount of another owner");
    g_disk[1].mount_owner[0] = '\0';
    CHECK(nm_exists(ufs, "/m/q") && !nm_exists(ufs, "/m/r"), "rename: refused, nothing moved");

    CHECK_EQ(ufs_stat(ufs, "/f", &st), UFSD_RC_OK, "rename: stat");
    ufsfree(&ufs);

    crash_run(&c1);
    crash_run(&c2);
    crash_run(&c3);
    crash_run(&c4);
    crash_run(&c5);
}

/* ============================================================
** MKDIR and RMDIR keep the parent's link count
** ============================================================ */

static void
test_dir_link_counts(void)
{
    UFS *ufs = start(0);

    printf("\n--- a directory counts its subdirectories ---\n");
    CHECK(ufs != NULL, "dircount: session");
    if (!ufs) return;

    CHECK_EQ(nm_nlink_of(ufs, "/"), 2, "dircount: a new root");
    ufs_mkdir(ufs, "/a");
    ufs_mkdir(ufs, "/b");
    ufs_mkdir(ufs, "/a/s");
    CHECK_EQ(nm_nlink_of(ufs, "/"), 4, "dircount: root counts two subdirectories");
    CHECK_EQ(nm_nlink_of(ufs, "/a"), 3, "dircount: /a counts one");
    CHECK_EQ(nm_nlink_of(ufs, "/a/s"), 2, "dircount: /a/s counts none");
    check_clean(0, "dircount: after mkdir");
    CHECK_EQ(ufs_rmdir(ufs, "/a/s"), UFSD_RC_OK, "dircount: rmdir");
    CHECK_EQ(nm_nlink_of(ufs, "/a"), 2, "dircount: /a lost one");
    CHECK_EQ(ufs_rmdir(ufs, "/b"), UFSD_RC_OK, "dircount: rmdir /b");
    CHECK_EQ(nm_nlink_of(ufs, "/"), 3, "dircount: root lost one");
    check_clean(0, "dircount: after rmdir");

    /* A directory made before this release does not count its children:
    ** removing one must not take the count below 2. */
    {
        UFSD_DINODE d;
        unsigned    ino = nm_ino_of(ufs, "/a");

        ufs_mkdir(ufs, "/a/t");
        dino_of(0, ino, &d);
        d.nlink = 2;                    /* as an older UFSD left it */
        ufsd_fs_ino_write(&g_disk[0], ino, &d);
        CHECK_EQ(ufs_rmdir(ufs, "/a/t"), UFSD_RC_OK, "dircount: rmdir under an old parent");
        CHECK_EQ(nm_nlink_of(ufs, "/a"), 2, "dircount: never below 2");
    }
    ufsfree(&ufs);
}

/* ============================================================
** The mount makes the directories of its mount points (#396)
** ============================================================ */

/* The directories and the inodes of the root volume after write n failed. */
static void
mkdir_p_audit(unsigned n)
{
    AUDIT a;
    char  msg[160];

    (void)ufsd_fs_sync(&g_disk[0]);
    audit(0, &a);
    snprintf(msg, sizeof msg, "mkdir_p: write %u fails: no name points at a "
             "free inode, none is left without a name", n);
    CHECK_EQ(a.dangling + a.unlinked, 0, msg);
    snprintf(msg, sizeof msg, "mkdir_p: write %u fails: every link count is the "
             "number of names", n);
    CHECK_EQ(a.miscount, 0, msg);
}

/* One mkdir_p of two new directories below the root, with no block buffer, so
** that every write of a directory and of an inode reaches the image at once
** and can be the one that fails.  Whatever failed, the directories agree with
** the inodes: every link count is the number of names, and no inode is left
** without one.  A block or fragment may stay allocated after a failed write;
** such a disk is not marked clean and is left to UFSFSCK. */
static void
mkdir_p_write_errors(void)
{
    unsigned n, hits = 0U, refused = 0U;

    for (n = 1U; ; n++) {
        UFS *ufs = start(0);
        int  rc, hit;

        CHECK(ufs != NULL, "mkdir_p: session");
        if (!ufs) return;
        CHECK_EQ(ufsd_bc_detach(&g_stc, &g_disk[0]), UFSD_RC_OK,
                 "mkdir_p: the mount runs without a block buffer");

        arm_crash(n);
        g_fail_once = 1;
        rc = ufsd_fs_mkdir_p(&g_disk[0], "/x/y");
        hit = g_writes >= n;
        g_fail_at   = 0U;
        g_fail_once = 0;

        if (hit) {
            hits++;
            if (rc != UFSD_RC_OK) refused++;
        } else {
            CHECK_EQ(rc, UFSD_RC_OK, "mkdir_p: nothing failed");
        }
        if (!hit) {
            check_clean(0, "mkdir_p: after all writes");
            ufsfree(&ufs);
            break;
        }
        mkdir_p_audit(n);
        ufsfree(&ufs);
    }
    printf("  mkdir_p /x/y: %u writes failed one at a time, %u refused\n",
           hits, refused);
    CHECK(refused > 0U, "mkdir_p: a failed write is answered");
}

static void
test_mkdir_p(void)
{
    static const char *const mounts[] = { "/f2a", "/f2b", "/f2c", "/a/b/c" };
    UFS     *ufs = start(0);
    unsigned i;

    printf("\n--- the directories of the mount points (#396) ---\n");
    CHECK(ufs != NULL, "mkdir_p: session");
    if (!ufs) return;

    for (i = 0; i < sizeof mounts / sizeof mounts[0]; i++)
        CHECK_EQ(ufsd_fs_mkdir_p(&g_disk[0], mounts[i]), UFSD_RC_OK, mounts[i]);
    CHECK_EQ(nm_nlink_of(ufs, "/"), 6, "mkdir_p: root counts four directories");
    CHECK_EQ(nm_nlink_of(ufs, "/f2a"), 2, "mkdir_p: a mount point counts none");
    CHECK_EQ(nm_nlink_of(ufs, "/a"), 3, "mkdir_p: /a counts /a/b");
    CHECK_EQ(nm_nlink_of(ufs, "/a/b"), 3, "mkdir_p: /a/b counts /a/b/c");
    CHECK_EQ(nm_nlink_of(ufs, "/a/b/c"), 2, "mkdir_p: /a/b/c counts none");
    check_clean(0, "mkdir_p: new directories");

    /* the next start of the server: all of them exist */
    for (i = 0; i < sizeof mounts / sizeof mounts[0]; i++)
        CHECK_EQ(ufsd_fs_mkdir_p(&g_disk[0], mounts[i]), UFSD_RC_OK, mounts[i]);
    CHECK_EQ(nm_nlink_of(ufs, "/"), 6, "mkdir_p: existing, root unchanged");
    CHECK_EQ(nm_nlink_of(ufs, "/a"), 3, "mkdir_p: existing, /a unchanged");
    CHECK_EQ(nm_nlink_of(ufs, "/a/b"), 3, "mkdir_p: existing, /a/b unchanged");
    check_clean(0, "mkdir_p: existing directories");
    ufsfree(&ufs);

    mkdir_p_write_errors();
}

/* ============================================================
** A directory handle whose directory is removed (#397)
** ============================================================ */

/* The second session: its own descriptors, working directory and uid.  The
** first one holds the handles. */
static UFSD_SESSION g_other;
static UFSD_UFS     g_other_ufs;

/* The requests from here on come from the other session. */
static void
switch_session(void)
{
    UFSD_SESSION s = g_sess;
    UFSD_UFS     u = g_ufs;

    g_sess      = g_other;
    g_ufs       = g_other_ufs;
    g_other     = s;
    g_other_ufs = u;
    g_sess.ufs  = &g_ufs;
}

/* A root filesystem of one cylinder group, so that the inode freed last is the
** next one taken, with /t for both sessions; with `mount`, the second
** filesystem on /m. */
static UFS *
start_holder(int mount)
{
    UFS *ufs;

    arm_crash(1);
    stop_server();
    format_vol(0, NSMALL, "/");
    reset_server();
    if (!mount_vol(0)) return NULL;
    CHECK_EQ(g_disk[0].f2->ncg, 1, "dirgone: one cylinder group");
    ufs = ufsnew();
    if (ufs == NULL) return NULL;
    if (ufs_mkdir(ufs, "/t") != UFSD_RC_OK
        || ufs_chmod(ufs, "/t", 0777U) != UFSD_RC_OK
        || (mount && (!mount_second(ufs)
                      || ufs_chmod(ufs, "/m", 0777U) != UFSD_RC_OK))) {
        ufsfree(&ufs);
        return NULL;
    }
    g_other     = g_sess;
    g_other_ufs = g_ufs;
    g_sess.uid  = g_sess.gid  = 100U;
    g_other.uid = g_other.gid = 200U;
    return ufs;
}

/* One request of the session in hand; the answer goes to resp. */
static int
dh_request(unsigned func, const void *data, unsigned len, char *resp,
           unsigned *rlen)
{
    UFSREQ *req = (UFSREQ *)calloc(1, sizeof *req);
    int     rc;

    memcpy(req->eye, "UFSREQ__", 8);
    req->func          = func;
    req->session_token = g_rig_sess->token;
    req->data_len      = len;
    memcpy(req->data, data, len);
    memset(resp, 0, UFSREQ_MAX_INLINE);
    *rlen = 0;
    rc = ufsd_fil_dispatch(&g_anchor, g_rig_sess, req, resp, rlen);
    free(req);
    return rc;
}

/* A request with a descriptor and one more word. */
static int
dh_fd_request(unsigned func, int fd, unsigned arg, unsigned len, char *resp,
              unsigned *rlen)
{
    unsigned word[2];

    word[0] = (unsigned)fd;
    word[1] = arg;
    return dh_request(func, word, len, resp, rlen);
}

/* DIROPEN: the descriptor, or -1. */
static int
dh_open(const char *path)
{
    char     resp[UFSREQ_MAX_INLINE];
    unsigned rlen;

    if (dh_request(UFSREQ_DIROPEN, path, (unsigned)strlen(path) + 1U, resp,
                   &rlen) != UFSD_RC_OK) return -1;
    return *(int *)resp;
}

/* DIRREAD: is the next entry `name`; NULL: is it the end of the directory. */
static int
dh_next_is(int fd, const char *name)
{
    char     resp[UFSREQ_MAX_INLINE];
    unsigned rlen;

    if (dh_fd_request(UFSREQ_DIRREAD, fd, 0, 4U, resp, &rlen) != UFSD_RC_OK)
        return 0;
    if (name == NULL) return rlen == 4U && *(unsigned *)resp == 0U;
    return rlen >= UFSD_DIRREAD_RLEN && *(unsigned *)resp != 0U
           && strcmp(resp + 12, name) == 0;
}

/* The handle of a removed directory: the end of the directory, no name, and no
** bytes either.  `tag` names the case. */
static void
dh_check_gone(int fd, const char *tag)
{
    char     resp[UFSREQ_MAX_INLINE];
    char     msg[160];
    unsigned rlen;

    snprintf(msg, sizeof msg, "%s: DIRREAD says end of directory", tag);
    CHECK(dh_next_is(fd, NULL), msg);
    snprintf(msg, sizeof msg, "%s: and says it again", tag);
    CHECK(dh_next_is(fd, NULL), msg);
    snprintf(msg, sizeof msg, "%s: DIRNAME finds no name", tag);
    CHECK_EQ(dh_fd_request(UFSREQ_DIRNAME, fd, 0, 8U, resp, &rlen),
             UFSD_RC_NOFILE, msg);
    snprintf(msg, sizeof msg, "%s: FREAD is refused", tag);
    CHECK_EQ(dh_fd_request(UFSREQ_FREAD, fd, 128U, 8U, resp, &rlen),
             UFSD_RC_ISDIR, msg);
}

/* File table entries in use. */
static unsigned
dh_handles(void)
{
    unsigned i;
    unsigned n = 0;

    for (i = 0; i < g_anchor.max_gfiles; i++)
        if (g_gfiles[i].flags & UFSD_GF_USED) n++;
    return n;
}

/* The session in hand ends without closing anything: by its SESS_CLOSE, or as
** the cleanup releases one whose owner is gone. */
static void
dh_session_ends(int closes)
{
    UFSREQ *req;

    g_sess.ufs    = NULL;               /* g_ufs is not from the heap */
    g_sess.token  = TOKEN_END;
    g_anchor.sessions     = &g_sess;
    g_anchor.max_sessions = 1U;
    if (closes) {
        req = (UFSREQ *)calloc(1, sizeof *req);
        memcpy(req->eye, "UFSREQ__", 8);
        req->session_token = TOKEN_END;
        CHECK_EQ(ufsd_sess_close(&g_anchor, req), UFSD_RC_OK,
                 "dirgone: SESS_CLOSE");
        free(req);
    } else {
        sess_release(&g_anchor, &g_sess, 0);
    }
    CHECK_EQ(dh_handles(), 0, "dirgone: no handle is left");
}

/* UFSFSCK over the image, check only: nothing to report. */
static int
dh_fsck_read(void *arg, unsigned rec, void *buf)
{
    const VOL *v = (const VOL *)arg;

    if (rec >= v->nrec) return 1;
    memcpy(buf, v->img + (size_t)rec * BSZ, BSZ);
    return 0;
}

static int
dh_fsck_write(void *arg, unsigned rec, void *buf)
{
    (void)arg;
    (void)rec;
    (void)buf;
    return 1;                           /* a check writes nothing */
}

static void
dh_fsck_msg(void *arg, const char *line)
{
    (void)arg;
    if (strlen(line) > 9U && line[9] != 'I') printf("    %s\n", line);
}

/* The server stops; the volume then has to pass UFSFSCK. */
static void
dh_check_fsck(const char *tag)
{
    UFSFSCK_IO  io;
    UFSFSCK_RES res;
    char        msg[160];

    stop_server();
    io.read  = dh_fsck_read;
    io.write = dh_fsck_write;
    io.arg   = &g_vol[0];
    snprintf(msg, sizeof msg, "%s: UFSFSCK finds the volume clean", tag);
    CHECK_EQ(ufsfsck_run(&io, g_vol[0].nrec, BSZ, 0, 0, dh_fsck_msg, NULL,
                         &res), UFSFSCK_RC_CLEAN, msg);
    snprintf(msg, sizeof msg, "%s: and reports nothing", tag);
    CHECK_EQ(res.found, 0, msg);
}

/* 512 bytes a directory reader takes for entries "x" of the root inode. */
static void
dh_entry_bytes(unsigned char *p)
{
    unsigned off;
    unsigned len;

    memset(p, 0, 512);
    for (off = 0; off < 504U; off += len) {
        len = (off + 24U > 512U) ? 512U - off : 12U;
        p[off + 3U] = (unsigned char)UFSD_ROOT_INO;     /* d_ino     */
        p[off + 5U] = (unsigned char)len;               /* d_reclen  */
        p[off + 6U] = 4U;                               /* d_type    */
        p[off + 7U] = 1U;                               /* d_namlen  */
        p[off + 8U] = 'x';
    }
}

/* How a case ends its handles. */
#define DH_DIRCLOSE     0
#define DH_SESS_CLOSE   1
#define DH_CLEANUP      2

/* rmdir by the other session while this one holds two handles, one of them
** read part of the way; the inode is then a directory again (as_file 0) or a
** file (1). */
static void
dh_case_rmdir(int as_file, int ending, const char *tag)
{
    UFS          *ufs = start_holder(0);
    UFSD_DINODE   d;
    UFSFILE      *fp;
    unsigned char bytes[512];
    char          msg[160];
    char          resp[UFSREQ_MAX_INLINE];
    unsigned      blocks, inodes, ino, now, rlen;
    int           h1, h2, ho, hn;

    printf("\n--- rmdir under an open handle: %s ---\n", tag);
    CHECK(ufs != NULL, "dirgone: two sessions");
    if (!ufs) return;
    blocks = free_blocks(0);
    inodes = g_disk[0].f2->nifree;

    CHECK_EQ(ufs_mkdir(ufs, "/t/o"), UFSD_RC_OK, "dirgone: /t/o");
    CHECK_EQ(ufs_mkdir(ufs, "/t/d"), UFSD_RC_OK, "dirgone: /t/d");
    CHECK(nm_put_file(ufs, "/t/o/kept", 10U, 1), "dirgone: /t/o/kept");
    CHECK(nm_put_file(ufs, "/t/d/a", 10U, 1), "dirgone: /t/d/a");
    CHECK(nm_put_file(ufs, "/t/d/b", 10U, 1), "dirgone: /t/d/b");
    ino = nm_ino_of(ufs, "/t/d");

    h1 = dh_open("/t/d");
    h2 = dh_open("/t/d");
    ho = dh_open("/t/o");
    CHECK(h1 >= 0 && h2 >= 0 && ho >= 0, "dirgone: three handles");
    CHECK(dh_next_is(h1, "."), "dirgone: . before the removal");
    CHECK(dh_next_is(h1, ".."), "dirgone: .. before the removal");
    ufs_remove(ufs, "/t/d/a");
    ufs_remove(ufs, "/t/d/b");

    switch_session();
    CHECK_EQ(ufs_rmdir(ufs, "/t/d"), UFSD_RC_OK, "dirgone: rmdir while open");
    switch_session();
    snprintf(msg, sizeof msg, "%s, inode free", tag);
    dh_check_gone(h1, msg);

    switch_session();
    if (as_file) {
        dh_entry_bytes(bytes);
        fp = ufs_fopen(ufs, "/t/n", "w");
        CHECK(fp != NULL, "dirgone: /t/n written");
        if (fp) {
            CHECK_EQ(ufs_fwrite(bytes, 1, sizeof bytes, fp), sizeof bytes,
                     "dirgone: its content");
            ufs_fclose(&fp);
        }
    } else {
        CHECK_EQ(ufs_mkdir(ufs, "/t/n"), UFSD_RC_OK, "dirgone: /t/n made");
        CHECK(nm_put_file(ufs, "/t/n/theirs", 10U, 2), "dirgone: /t/n/theirs");
    }
    now = nm_ino_of(ufs, "/t/n");
    switch_session();
    CHECK_EQ(now, ino, "dirgone: /t/n has the inode number /t/d had");
    CHECK_EQ(dino_of(0, ino, &d), UFSD_RC_OK, "dirgone: inode read");
    CHECK(strcmp(d.owner, "200") == 0, "dirgone: it is the other session's");

    snprintf(msg, sizeof msg, "%s, read part of the way", tag);
    dh_check_gone(h1, msg);
    snprintf(msg, sizeof msg, "%s, not read yet", tag);
    dh_check_gone(h2, msg);

    CHECK(dh_next_is(ho, ".") && dh_next_is(ho, "..") && dh_next_is(ho, "kept")
          && dh_next_is(ho, NULL), "dirgone: another directory reads as ever");
    if (!as_file) {
        hn = dh_open("/t/n");
        CHECK(hn >= 0 && dh_next_is(hn, ".") && dh_next_is(hn, "..")
              && dh_next_is(hn, "theirs") && dh_next_is(hn, NULL),
              "dirgone: a new handle on the inode reads the new directory");
        dh_fd_request(UFSREQ_DIRCLOSE, hn, 0, 4U, resp, &rlen);
    }

    if (ending == DH_DIRCLOSE) {
        CHECK_EQ(dh_fd_request(UFSREQ_DIRCLOSE, h1, 0, 4U, resp, &rlen),
                 UFSD_RC_OK, "dirgone: DIRCLOSE of the old handle");
        CHECK_EQ(dh_fd_request(UFSREQ_FCLOSE, h2, 0, 4U, resp, &rlen),
                 UFSD_RC_OK, "dirgone: FCLOSE of the other one");
        CHECK_EQ(dh_fd_request(UFSREQ_DIRCLOSE, ho, 0, 4U, resp, &rlen),
                 UFSD_RC_OK, "dirgone: DIRCLOSE");
        CHECK_EQ(dh_handles(), 0, "dirgone: no handle is left");
    }

    switch_session();
    if (!as_file) ufs_remove(ufs, "/t/n/theirs");
    CHECK_EQ(as_file ? ufs_remove(ufs, "/t/n") : ufs_rmdir(ufs, "/t/n"),
             UFSD_RC_OK, "dirgone: /t/n removed");
    switch_session();
    ufs_remove(ufs, "/t/o/kept");
    CHECK_EQ(ufs_rmdir(ufs, "/t/o"), UFSD_RC_OK, "dirgone: /t/o removed");

    if (ending != DH_DIRCLOSE) dh_session_ends(ending == DH_SESS_CLOSE);

    CHECK_EQ(free_blocks(0), blocks, "dirgone: every block is free again");
    CHECK_EQ(g_disk[0].f2->nifree, inodes, "dirgone: every inode is free again");
    check_clean(0, tag);
    ufsfree(&ufs);
    dh_check_fsck(tag);
}

/* A rename over an empty directory removes it; the one that moves stays. */
static void
dh_case_rename(void)
{
    UFS      *ufs = start_holder(0);
    unsigned  blocks, inodes, ino, now;
    int       h1, he;

    printf("\n--- rename over an open directory ---\n");
    CHECK(ufs != NULL, "replaced: two sessions");
    if (!ufs) return;
    blocks = free_blocks(0);
    inodes = g_disk[0].f2->nifree;

    CHECK_EQ(ufs_mkdir(ufs, "/t/e"), UFSD_RC_OK, "replaced: /t/e");
    CHECK_EQ(ufs_mkdir(ufs, "/t/d"), UFSD_RC_OK, "replaced: /t/d");
    ino = nm_ino_of(ufs, "/t/d");
    h1 = dh_open("/t/d");
    he = dh_open("/t/e");
    CHECK(h1 >= 0 && he >= 0, "replaced: two handles");
    CHECK(dh_next_is(h1, "."), "replaced: . before the rename");

    switch_session();
    CHECK_EQ(ufs_rename(ufs, "/t/e", "/t/d"), UFSD_RC_OK,
             "replaced: rename over the open directory");
    CHECK_EQ(ufs_mkdir(ufs, "/t/n"), UFSD_RC_OK, "replaced: /t/n made");
    CHECK(nm_put_file(ufs, "/t/n/theirs", 10U, 2), "replaced: /t/n/theirs");
    now = nm_ino_of(ufs, "/t/n");
    switch_session();
    CHECK_EQ(now, ino, "replaced: /t/n has the inode number /t/d had");

    dh_check_gone(h1, "replaced");
    CHECK(dh_next_is(he, ".") && dh_next_is(he, "..") && dh_next_is(he, NULL),
          "replaced: the handle of the directory that moved reads on");

    switch_session();
    ufs_remove(ufs, "/t/n/theirs");
    CHECK_EQ(ufs_rmdir(ufs, "/t/n"), UFSD_RC_OK, "replaced: /t/n removed");
    CHECK_EQ(ufs_rmdir(ufs, "/t/d"), UFSD_RC_OK, "replaced: /t/d removed");
    switch_session();
    dh_check_gone(he, "moved, then removed");
    dh_session_ends(1);

    CHECK_EQ(free_blocks(0), blocks, "replaced: every block is free again");
    CHECK_EQ(g_disk[0].f2->nifree, inodes, "replaced: every inode is free again");
    check_clean(0, "replaced");
    ufsfree(&ufs);
    dh_check_fsck("replaced");
}

/* The same inode number on another filesystem is another directory. */
static void
dh_case_other_filesystem(void)
{
    UFS      *ufs = start_holder(1);
    char      path[16];
    unsigned  ino;
    unsigned  k;
    int       h1, hm;

    printf("\n--- the same inode number on another filesystem ---\n");
    CHECK(ufs != NULL, "twin: session and /m");
    if (!ufs) return;
    CHECK_EQ(ufs_mkdir(ufs, "/t/d"), UFSD_RC_OK, "twin: /t/d");
    ino = nm_ino_of(ufs, "/t/d");
    path[0] = '\0';
    for (k = 0; k < 40U; k++) {
        snprintf(path, sizeof path, "/m/k%u", k);
        if (ufs_mkdir(ufs, path) != UFSD_RC_OK) break;
        if (nm_ino_of(ufs, path) == ino) break;
    }
    CHECK_EQ(nm_ino_of(ufs, path), ino, "twin: a directory on /m has the number");
    h1 = dh_open("/t/d");
    hm = dh_open(path);
    CHECK(h1 >= 0 && hm >= 0, "twin: two handles");
    CHECK_EQ(ufs_rmdir(ufs, "/t/d"), UFSD_RC_OK, "twin: rmdir /t/d");
    dh_check_gone(h1, "twin: removed");
    CHECK(dh_next_is(hm, ".") && dh_next_is(hm, "..") && dh_next_is(hm, NULL),
          "twin: the directory on /m reads as ever");
    dh_session_ends(0);
    check_clean(0, "twin: root");
    check_clean(1, "twin: /m");
    ufsfree(&ufs);
}

static void
test_removed_directory(void)
{
    dh_case_rmdir(0, DH_DIRCLOSE, "a directory, handles closed");
    dh_case_rmdir(0, DH_SESS_CLOSE, "a directory, SESS_CLOSE");
    dh_case_rmdir(0, DH_CLEANUP, "a directory, session cleanup");
    dh_case_rmdir(1, DH_DIRCLOSE, "a file, handles closed");
    dh_case_rmdir(1, DH_CLEANUP, "a file, session cleanup");
    dh_case_rename();
    dh_case_other_filesystem();
}

/* Nothing is made below a name that is missing. */
static void
test_missing_parent(void)
{
    UFS      *ufs = start(0);
    UFSFILE  *fp;
    unsigned  blocks, inodes;

    printf("\n--- create below a name that is missing ---\n");
    CHECK(ufs != NULL, "missing: session");
    if (!ufs) return;
    CHECK_EQ(ufs_mkdir(ufs, "/d"), UFSD_RC_OK, "missing: /d");
    blocks = free_blocks(0);
    inodes = g_disk[0].f2->nifree;

    CHECK_EQ(ufs_mkdir(ufs, "/d/x/x"), UFSD_RC_NOFILE, "missing: mkdir /d/x/x");
    fp = ufs_fopen(ufs, "/d/x/x", "w");
    CHECK(fp == NULL, "missing: fopen /d/x/x for writing");
    CHECK_EQ(ufs_last_rc(ufs), UFSD_RC_NOFILE, "missing: and it says why");
    if (fp) ufs_fclose(&fp);
    CHECK(!nm_exists(ufs, "/d/x"), "missing: no /d/x was made");
    CHECK_EQ(free_blocks(0), blocks, "missing: no block taken");
    CHECK_EQ(g_disk[0].f2->nifree, inodes, "missing: no inode taken");
    check_clean(0, "missing parent");
    ufsfree(&ufs);
}

/* ============================================================
** Requests that are not what libufs sends
** ============================================================ */

static int
raw_request(unsigned func, const void *data, unsigned len)
{
    UFSREQ  *req = (UFSREQ *)calloc(1, sizeof *req);
    char     resp[UFSREQ_MAX_INLINE];
    unsigned rlen = 0;
    int      rc;

    memcpy(req->eye, "UFSREQ__", 8);
    req->func          = func;
    req->session_token = TOKEN;
    req->data_len      = len;
    memset(req->data, 'z', sizeof req->data);   /* no NUL by accident */
    if (len != 0U && len <= sizeof req->data) memcpy(req->data, data, len);
    rc = ufsd_fil_dispatch(&g_anchor, &g_sess, req, resp, &rlen);
    free(req);
    return rc;
}

static void
test_malformed(void)
{
    UFS     *ufs = start(0);
    char     two[16];
    char     ut[40];
    unsigned flags = UFSD_UTIME_ATIME | UFSD_UTIME_MTIME;

    printf("\n--- requests that are not what libufs sends ---\n");
    CHECK(ufs != NULL, "malformed: session");
    if (!ufs) return;
    CHECK(nm_put_file(ufs, "/f", 10U, 1), "malformed: /f");

    /* RENAME and LINK: two strings, both ending inside the request */
    memcpy(two, "/f\0/g\0", 6);
    CHECK_EQ(raw_request(UFSREQ_LINK, two, 0U), UFSD_RC_INVALID, "malformed: LINK, no data");
    CHECK_EQ(raw_request(UFSREQ_LINK, two, 2U), UFSD_RC_INVALID, "malformed: LINK, old path without NUL");
    CHECK_EQ(raw_request(UFSREQ_LINK, two, 3U), UFSD_RC_INVALID, "malformed: LINK, no new path");
    CHECK_EQ(raw_request(UFSREQ_LINK, two, 5U), UFSD_RC_INVALID, "malformed: LINK, new path without NUL");
    CHECK_EQ(raw_request(UFSREQ_LINK, two, UFSREQ_MAX_INLINE + 1U), UFSD_RC_INVALID,
             "malformed: LINK, more data than a request holds");
    CHECK_EQ(raw_request(UFSREQ_RENAME, two, 0U), UFSD_RC_INVALID, "malformed: RENAME, no data");
    CHECK_EQ(raw_request(UFSREQ_RENAME, two, 2U), UFSD_RC_INVALID, "malformed: RENAME, old path without NUL");
    CHECK_EQ(raw_request(UFSREQ_RENAME, two, 3U), UFSD_RC_INVALID, "malformed: RENAME, no new path");
    CHECK_EQ(raw_request(UFSREQ_RENAME, two, 5U), UFSD_RC_INVALID, "malformed: RENAME, new path without NUL");
    memcpy(two, "\0/g\0", 4);
    CHECK_EQ(raw_request(UFSREQ_RENAME, two, 4U), UFSD_RC_INVALID, "malformed: RENAME, empty old path");
    memcpy(two, "/f\0\0", 4);
    CHECK_EQ(raw_request(UFSREQ_RENAME, two, 4U), UFSD_RC_INVALID, "malformed: RENAME, empty new path");
    memcpy(two, "/f\0/g\0", 6);
    CHECK_EQ(raw_request(UFSREQ_RENAME, two, 6U), UFSD_RC_OK, "malformed: the well-formed one works");
    CHECK(nm_exists(ufs, "/g") && !nm_exists(ufs, "/f"), "malformed: and moved the file");

    /* UTIME: the flags and the times come first */
    memset(ut, 0, sizeof ut);
    memcpy(ut, &flags, sizeof flags);
    strcpy(ut + UFSD_UTIME_PATH, "/g");
    CHECK_EQ(raw_request(UFSREQ_UTIME, ut, 0U), UFSD_RC_INVALID, "malformed: UTIME, no data");
    CHECK_EQ(raw_request(UFSREQ_UTIME, ut, UFSD_UTIME_PATH), UFSD_RC_INVALID,
             "malformed: UTIME, no path");
    CHECK_EQ(raw_request(UFSREQ_UTIME, ut, UFSD_UTIME_PATH + 2U), UFSD_RC_INVALID,
             "malformed: UTIME, path without NUL");
    CHECK_EQ(raw_request(UFSREQ_UTIME, ut, UFSREQ_MAX_INLINE + 1U), UFSD_RC_INVALID,
             "malformed: UTIME, more data than a request holds");
    ut[UFSD_UTIME_PATH] = '\0';
    CHECK_EQ(raw_request(UFSREQ_UTIME, ut, UFSD_UTIME_PATH + 1U), UFSD_RC_INVALID,
             "malformed: UTIME, empty path");
    strcpy(ut + UFSD_UTIME_PATH, "/g");
    CHECK_EQ(raw_request(UFSREQ_UTIME, ut, UFSD_UTIME_PATH + 3U), UFSD_RC_OK,
             "malformed: the well-formed one works");

    /* STATFS */
    CHECK_EQ(raw_request(UFSREQ_STATFS, "/", 0U), UFSD_RC_INVALID, "malformed: STATFS, no data");
    CHECK_EQ(raw_request(UFSREQ_STATFS, "/", 1U), UFSD_RC_INVALID, "malformed: STATFS, path without NUL");
    CHECK_EQ(raw_request(UFSREQ_STATFS, "/", 2U), UFSD_RC_OK, "malformed: the well-formed one works");

    /* no session */
    g_sess.ufs = NULL;
    memcpy(two, "/g\0/h\0", 6);
    CHECK_EQ(raw_request(UFSREQ_RENAME, two, 6U), UFSD_RC_BADSESS, "malformed: RENAME without a session handle");
    CHECK_EQ(raw_request(UFSREQ_LINK, two, 6U), UFSD_RC_BADSESS, "malformed: LINK without a session handle");
    CHECK_EQ(raw_request(UFSREQ_UTIME, ut, UFSD_UTIME_PATH + 3U), UFSD_RC_BADSESS, "malformed: UTIME without a session handle");
    CHECK_EQ(raw_request(UFSREQ_STATFS, "/", 2U), UFSD_RC_BADSESS, "malformed: STATFS without a session handle");
    g_sess.ufs = &g_ufs;
    check_clean(0, "malformed");
    ufsfree(&ufs);
}

/* ============================================================
** Symbolic links (#212 with #213): the name RENAME and LINK work on is the
** link, not what it points at; UTIME and STATFS look through it.
** ============================================================ */

static int
nm_is_link(UFS *ufs, const char *path)
{
    UFSDLIST st;

    return ufs_lstat(ufs, path, &st) == UFSD_RC_OK && st.attr[0] == 'l';
}

static unsigned
nm_lino_of(UFS *ufs, const char *path)
{
    UFSDLIST st;

    return ufs_lstat(ufs, path, &st) == UFSD_RC_OK ? st.inode_number : 0U;
}

static void
test_symlinks(void)
{
    UFS        *ufs = start(1);
    UFSD_DINODE d;
    UFSDLIST    st;
    UFSSTATFS   sf;
    mtime64_t   a1 = nm_stamp2(1), m1 = nm_stamp2(2);
    char        buf[32];
    unsigned    fino, lino, free0;

    printf("\n--- symbolic links (#212) ---\n");
    CHECK(ufs != NULL, "symlinks: session and /m");
    if (!ufs) return;

    CHECK(nm_put_file(ufs, "/f", 100U, 1), "symlinks: /f written");
    CHECK_EQ(ufs_mkdir(ufs, "/d"), UFSD_RC_OK, "symlinks: /d");
    CHECK(nm_put_file(ufs, "/d/x", 50U, 2), "symlinks: /d/x written");
    CHECK_EQ(ufs_symlink(ufs, "/f", "/l"), UFSD_RC_OK, "symlinks: /l -> /f");
    CHECK_EQ(ufs_symlink(ufs, "/d", "/ld"), UFSD_RC_OK, "symlinks: /ld -> /d");
    CHECK_EQ(ufs_symlink(ufs, "/nowhere", "/dang"), UFSD_RC_OK, "symlinks: /dang -> nothing");
    CHECK_EQ(ufs_symlink(ufs, "/m", "/lm"), UFSD_RC_OK, "symlinks: /lm -> /m");
    fino = nm_ino_of(ufs, "/f");
    lino = nm_lino_of(ufs, "/l");
    check_clean(0, "symlinks: before");

    /* LINK: the last component of both names is not followed */
    CHECK_EQ(ufs_link(ufs, "/l", "/l2"), UFSD_RC_OK, "link: a name for the symbolic link");
    CHECK_EQ(nm_lino_of(ufs, "/l2"), lino, "link: it is the link's inode, not the file's");
    CHECK(nm_is_link(ufs, "/l2"), "link: the new name is a symbolic link");
    CHECK_EQ(ufs_lstat(ufs, "/l", &st), UFSD_RC_OK, "link: lstat the link");
    CHECK_EQ(st.nlink, 2U, "link: the link has two names");
    CHECK_EQ(nm_nlink_of(ufs, "/f"), 1, "link: the file keeps one name");
    CHECK_EQ(ufs_readlink(ufs, "/l2", buf, sizeof buf), UFSD_RC_OK, "link: readlink on the new name");
    CHECK(strcmp(buf, "/f") == 0, "link: the target is the same");
    check_clean(0, "link to a symbolic link");
    CHECK_EQ(ufs_remove(ufs, "/l2"), UFSD_RC_OK, "link: remove the second name");
    CHECK(nm_is_link(ufs, "/l"), "link: the first name stays");

    CHECK_EQ(ufs_link(ufs, "/f", "/l"), UFSD_RC_EXIST, "link: onto a symbolic link is EEXIST");
    CHECK_EQ(ufs_link(ufs, "/f", "/dang"), UFSD_RC_EXIST,
             "link: onto a dangling symbolic link is EEXIST");
    CHECK_EQ(ufs_link(ufs, "/f", "/ld/y"), UFSD_RC_OK, "link: through a link in the directory part");
    CHECK_EQ(nm_ino_of(ufs, "/d/y"), fino, "link: the name is in the directory the link points at");
    CHECK_EQ(ufs_remove(ufs, "/d/y"), UFSD_RC_OK, "link: remove it");
    CHECK_EQ(ufs_link(ufs, "/f", "/lm/y"), UFSD_RC_XDEV, "link: through a link into another filesystem");
    CHECK_EQ(ufs_link(ufs, "/ld", "/ld2"), UFSD_RC_OK,
             "link: a symbolic link to a directory is not a directory");
    CHECK_EQ(ufs_remove(ufs, "/ld2"), UFSD_RC_OK, "link: remove it");
    CHECK_EQ(ufs_link(ufs, "/dang", "/dang2"), UFSD_RC_OK, "link: a dangling link has a name too");
    CHECK_EQ(ufs_remove(ufs, "/dang2"), UFSD_RC_OK, "link: remove it");
    CHECK_EQ(ufs_link(ufs, "/ld/x", "/xx"), UFSD_RC_OK, "link: old name through a directory link");
    CHECK_EQ(ufs_remove(ufs, "/xx"), UFSD_RC_OK, "link: remove it");

    /* RENAME: the link moves, what it points at stays */
    CHECK_EQ(ufs_rename(ufs, "/l", "/k"), UFSD_RC_OK, "rename: a symbolic link");
    CHECK(nm_is_link(ufs, "/k"), "rename: still a symbolic link");
    CHECK_EQ(nm_lino_of(ufs, "/k"), lino, "rename: the same inode");
    CHECK(!nm_is_link(ufs, "/l"), "rename: the old name is gone");
    CHECK_EQ(nm_ino_of(ufs, "/f"), fino, "rename: the file is where it was");
    CHECK(nm_file_is(ufs, "/k", 100U, 1), "rename: the link still leads to the file");
    CHECK_EQ(ufs_rename(ufs, "/k", "/ld/k"), UFSD_RC_OK, "rename: a symbolic link into a directory");
    CHECK(nm_is_link(ufs, "/d/k"), "rename: it is in /d now");
    CHECK_EQ(ufs_rename(ufs, "/d/k", "/l"), UFSD_RC_OK, "rename: and back");
    check_clean(0, "rename a symbolic link");

    CHECK_EQ(ufs_rename(ufs, "/ld/x", "/ld/z"), UFSD_RC_OK, "rename: through a link in the directory part");
    CHECK(nm_file_is(ufs, "/d/z", 50U, 2), "rename: the file is renamed in the directory behind the link");
    CHECK_EQ(ufs_rename(ufs, "/ld/z", "/ld/x"), UFSD_RC_OK, "rename: back");
    CHECK_EQ(ufs_rename(ufs, "/f", "/lm/f"), UFSD_RC_XDEV,
             "rename: through a link into another filesystem is EXDEV");
    CHECK_EQ(ufs_rename(ufs, "/nodir/x", "/q"), UFSD_RC_NOFILE, "rename: ENOENT is kept");

    /* a symbolic link under the new name is replaced, not followed */
    free0 = free_blocks(0);
    CHECK_EQ(ufs_rename(ufs, "/f", "/ld"), UFSD_RC_OK,
             "rename: a file over a link to a directory replaces the link");
    CHECK(nm_file_is(ufs, "/ld", 100U, 1), "rename: /ld is the file now");
    CHECK(nm_exists(ufs, "/d/x"), "rename: the directory the link pointed at is untouched");
    CHECK(free_blocks(0) >= free0, "rename: the replaced link's block is free again");
    check_clean(0, "rename over a symbolic link");

    CHECK_EQ(ufs_rename(ufs, "/ld", "/f"), UFSD_RC_OK, "rename: back");
    CHECK_EQ(ufs_symlink(ufs, "/d", "/ld"), UFSD_RC_OK, "rename: /ld -> /d again");
    CHECK_EQ(ufs_rename(ufs, "/d", "/ld"), UFSD_RC_NOTDIR,
             "rename: a directory over a link to a directory is ENOTDIR");
    CHECK_EQ(ufs_rename(ufs, "/f", "/dang"), UFSD_RC_OK, "rename: a file over a dangling link");
    CHECK(nm_file_is(ufs, "/dang", 100U, 1), "rename: it took the name");
    check_clean(0, "rename over a dangling link");

    /* the links of one loop can be moved and linked, not walked */
    CHECK_EQ(ufs_symlink(ufs, "/p2", "/p1"), UFSD_RC_OK, "loop: /p1 -> /p2");
    CHECK_EQ(ufs_symlink(ufs, "/p1", "/p2"), UFSD_RC_OK, "loop: /p2 -> /p1");
    CHECK_EQ(ufs_rename(ufs, "/p1/x", "/q"), UFSD_RC_LOOP, "loop: a path through it is ELOOP");
    CHECK_EQ(ufs_link(ufs, "/p1/x", "/q"), UFSD_RC_LOOP, "loop: link through it is ELOOP");
    CHECK_EQ(ufs_utime(ufs, "/p1", &a1, &m1), UFSD_RC_LOOP, "loop: utime follows it, ELOOP");
    CHECK_EQ(ufs_statfs(ufs, "/p1", &sf), UFSD_RC_LOOP, "loop: statfs follows it, ELOOP");
    CHECK_EQ(ufs_link(ufs, "/p1", "/p3"), UFSD_RC_OK, "loop: the link itself can be linked");
    CHECK_EQ(ufs_rename(ufs, "/p3", "/p4"), UFSD_RC_OK, "loop: and renamed");
    CHECK_EQ(ufs_remove(ufs, "/p4"), UFSD_RC_OK, "loop: remove");
    CHECK_EQ(ufs_remove(ufs, "/p1"), UFSD_RC_OK, "loop: remove /p1");
    CHECK_EQ(ufs_remove(ufs, "/p2"), UFSD_RC_OK, "loop: remove /p2");

    /* UTIME and STATFS look through the link */
    CHECK_EQ(ufs_symlink(ufs, "/dang", "/lf"), UFSD_RC_OK, "utime: /lf -> /dang");
    CHECK_EQ(ufs_utime(ufs, "/lf", &a1, &m1), UFSD_RC_OK, "utime: through a link");
    dino_of(0, nm_ino_of(ufs, "/dang"), &d);
    CHECK(nm_same8(&d.atime, &a1) && nm_same8(&d.mtime, &m1),
          "utime: the times of what the link points at are set");
    CHECK_EQ(ufs_lstat(ufs, "/lf", &st), UFSD_RC_OK, "utime: lstat the link");
    CHECK(!nm_same8(&st.mtime, &m1), "utime: the link's own time is not");
    CHECK_EQ(ufs_utime(ufs, "/ld", &a1, &m1), UFSD_RC_OK, "utime: a link to a directory");
    CHECK_EQ(ufs_remove(ufs, "/dang"), UFSD_RC_OK, "utime: the file goes");
    CHECK_EQ(ufs_utime(ufs, "/lf", &a1, &m1), UFSD_RC_NOFILE, "utime: now the link dangles, ENOENT");
    CHECK_EQ(ufs_statfs(ufs, "/lf", &sf), UFSD_RC_NOFILE, "statfs: a dangling link is ENOENT");
    CHECK_EQ(ufs_statfs(ufs, "/lm", &sf), UFSD_RC_OK, "statfs: a link to a mount point");
    CHECK_EQ(sf.blocks, g_disk[1].f2->dsize / FPB, "statfs: it describes the mounted filesystem");
    CHECK_EQ(ufs_statfs(ufs, "/ld", &sf), UFSD_RC_OK, "statfs: a link to a directory");
    CHECK_EQ(sf.blocks, g_disk[0].f2->dsize / FPB, "statfs: it describes the root filesystem");

    check_clean(0, "symbolic links");
    check_clean(1, "symbolic links: the mounted filesystem");
    ufsfree(&ufs);
}

/* ============================================================
** RMDIR of a path that ends in "." or ".." (ufsd#402)
** ============================================================ */

/* What a refused RMDIR must leave as it was. */
typedef struct keep {
    unsigned blocks, inodes;
    unsigned ino;                       /* of /x */
    int      nlink_root, nlink_x;
} KEEP;

static void
keep_take(UFS *ufs, KEEP *k)
{
    k->blocks     = free_blocks(0);
    k->inodes     = g_disk[0].f2->nifree;
    k->ino        = nm_ino_of(ufs, "/x");
    k->nlink_root = nm_nlink_of(ufs, "/");
    k->nlink_x    = nm_nlink_of(ufs, "/x");
}

/* rmdir(path) is INVALID and /x, its parent and the volume are unchanged.
** A second mkdir then gets an inode of its own. */
static void
dot_refused(UFS *ufs, const char *path, const char *label)
{
    KEEP k;
    char msg[128];

    keep_take(ufs, &k);

    snprintf(msg, sizeof msg, "%s: is refused", label);
    CHECK_EQ(ufs_rmdir(ufs, path), UFSD_RC_INVALID, msg);
    snprintf(msg, sizeof msg, "%s: /x keeps its name and inode", label);
    CHECK_EQ(nm_ino_of(ufs, "/x"), k.ino, msg);
    snprintf(msg, sizeof msg, "%s: /x/. is still /x", label);
    CHECK_EQ(nm_ino_of(ufs, "/x/."), k.ino, msg);
    snprintf(msg, sizeof msg, "%s: /x/.. is still the root", label);
    CHECK_EQ(nm_ino_of(ufs, "/x/.."), UFSD_ROOT_INO, msg);
    snprintf(msg, sizeof msg, "%s: link count of /x", label);
    CHECK_EQ(nm_nlink_of(ufs, "/x"), k.nlink_x, msg);
    snprintf(msg, sizeof msg, "%s: link count of the root", label);
    CHECK_EQ(nm_nlink_of(ufs, "/"), k.nlink_root, msg);
    snprintf(msg, sizeof msg, "%s: no block freed", label);
    CHECK_EQ(free_blocks(0), k.blocks, msg);
    snprintf(msg, sizeof msg, "%s: no inode freed", label);
    CHECK_EQ(g_disk[0].f2->nifree, k.inodes, msg);

    snprintf(msg, sizeof msg, "%s: mkdir /y afterwards", label);
    CHECK_EQ(ufs_mkdir(ufs, "/y"), UFSD_RC_OK, msg);
    snprintf(msg, sizeof msg, "%s: /y is not /x", label);
    CHECK(nm_ino_of(ufs, "/y") != nm_ino_of(ufs, "/x"), msg);
    check_clean(0, label);
}

/* A fresh volume with the empty directory /x; `cwd` is where the session
** stands. */
static UFS *
start_dot(const char *cwd)
{
    UFS *ufs = start(0);

    if (ufs == NULL) return NULL;
    if (ufs_mkdir(ufs, "/x") != UFSD_RC_OK
        || ufs_chgdir(ufs, cwd) != UFSD_RC_OK) {
        ufsfree(&ufs);
        return NULL;
    }
    return ufs;
}

static void
dot_case(const char *cwd, const char *path, const char *label)
{
    UFS *ufs = start_dot(cwd);

    CHECK(ufs != NULL, label);
    if (!ufs) return;
    dot_refused(ufs, path, label);
    ufsfree(&ufs);
}

/* The root has no parent either: on an empty filesystem nothing else stops
** the removal.  `path` names the root of volume v. */
static void
dot_root_case(int v, const char *path, const char *label)
{
    UFS     *ufs = start(v);
    unsigned blocks, inodes;
    int      nlink;
    char     msg[128];

    CHECK(ufs != NULL, label);
    if (!ufs) return;
    blocks = free_blocks(v);
    inodes = g_disk[v].f2->nifree;
    nlink  = nm_nlink_of(ufs, v == 0 ? "/" : "/m");

    snprintf(msg, sizeof msg, "%s: is refused", label);
    CHECK_EQ(ufs_rmdir(ufs, path), UFSD_RC_INVALID, msg);
    snprintf(msg, sizeof msg, "%s: the root keeps its link count", label);
    CHECK_EQ(nm_nlink_of(ufs, v == 0 ? "/" : "/m"), nlink, msg);
    snprintf(msg, sizeof msg, "%s: no block freed", label);
    CHECK_EQ(free_blocks(v), blocks, msg);
    snprintf(msg, sizeof msg, "%s: no inode freed", label);
    CHECK_EQ(g_disk[v].f2->nifree, inodes, msg);
    check_clean(v, label);
    ufsfree(&ufs);
}

static void
test_rmdir_dot(void)
{
    UFS *ufs;

    printf("\n--- rmdir of a path that ends in . or .. (ufsd#402) ---\n");
    dot_case("/x", ".", "rmdir . in /x");
    dot_case("/", "/x/.", "rmdir /x/.");
    dot_case("/", "/x/./", "rmdir /x/./");
    dot_case("/", "x/..", "rmdir x/..");
    dot_case("/", "/x/..", "rmdir /x/..");
    dot_case("/x", "..", "rmdir .. in /x");
    dot_root_case(0, "/.", "rmdir /. on an empty filesystem");
    dot_root_case(0, "/..", "rmdir /.. on an empty filesystem");
    dot_root_case(1, "/m/.", "rmdir /m/. on an empty mounted filesystem");

    /* a symbolic link in the directory part */
    ufs = start_dot("/");
    CHECK(ufs != NULL, "rmdir /l/.: session");
    if (!ufs) return;
    CHECK_EQ(ufs_symlink(ufs, "/x", "/l"), UFSD_RC_OK, "rmdir /l/.: /l -> /x");
    dot_refused(ufs, "/l/.", "rmdir /l/.");
    ufsfree(&ufs);

    /* INVALID comes before the permission checks.  Uid 100 may write in /x
    ** and not in the root. */
    ufs = start_dot("/");
    CHECK(ufs != NULL, "rmdir rights: session");
    if (!ufs) return;
    CHECK_EQ(ufs_chmod(ufs, "/x", 0777U), UFSD_RC_OK, "rmdir rights: /x for everybody");
    g_sess.uid = g_sess.gid = 100U;
    CHECK_EQ(ufs_rmdir(ufs, "/x/."), UFSD_RC_INVALID, "rmdir rights: /x/. is INVALID");
    CHECK_EQ(ufs_rmdir(ufs, "/x"), UFSD_RC_EACCES, "rmdir rights: /x is EACCES");
    CHECK(nm_exists(ufs, "/x"), "rmdir rights: /x stays");
    check_clean(0, "rmdir rights");
    ufsfree(&ufs);

    /* what goes on working */
    ufs = start_dot("/");
    CHECK(ufs != NULL, "rmdir names: session");
    if (!ufs) return;
    CHECK_EQ(ufs_rmdir(ufs, "/nodir/."), UFSD_RC_NOFILE, "rmdir names: /nodir/. is ENOENT");
    CHECK_EQ(ufs_rmdir(ufs, "/x"), UFSD_RC_OK, "rmdir names: /x");
    CHECK_EQ(ufs_mkdir(ufs, "/x"), UFSD_RC_OK, "rmdir names: /x again");
    CHECK_EQ(ufs_rmdir(ufs, "/x/"), UFSD_RC_OK, "rmdir names: /x/");
    CHECK_EQ(ufs_mkdir(ufs, "/.x"), UFSD_RC_OK, "rmdir names: mkdir /.x");
    CHECK_EQ(ufs_rmdir(ufs, "/.x"), UFSD_RC_OK, "rmdir names: /.x");
    CHECK_EQ(ufs_mkdir(ufs, "/..."), UFSD_RC_OK, "rmdir names: mkdir /...");
    CHECK_EQ(ufs_rmdir(ufs, "/..."), UFSD_RC_OK, "rmdir names: /...");
    CHECK_EQ(nm_nlink_of(ufs, "/"), 2, "rmdir names: the root is empty again");
    check_clean(0, "rmdir names");
    ufsfree(&ufs);
}

/* ============================================================
** A current directory that is removed (#399)
** ============================================================ */

/* Three sessions of one session table, as the server has them: the one that
** stands in the directory, a second one, and one elsewhere. */
#define CW_A 0
#define CW_B 1
#define CW_C 2

static UFSD_SESSION g_tab[3];
static UFSD_UFS     g_tabufs[3];

/* The requests from here on come from session i. */
static void
cw_use(int i)
{
    g_rig_sess = &g_tab[i];
}

/* A root filesystem of one cylinder group, so that the inode freed last is the
** next one taken, with `bufs` block buffers, /t, and three sessions at the
** root; with `mount`, the second filesystem on /m. */
static UFS *
cw_start(int mount, unsigned bufs)
{
    UFS *ufs;
    int  i;

    arm_crash(1);
    stop_server();
    format_vol(0, NSMALL, "/");
    reset_server();
    g_stc.bc_max = bufs;
    if (!mount_vol(0)) return NULL;
    ufs = ufsnew();
    if (ufs == NULL) return NULL;
    if (ufs_mkdir(ufs, "/t") != UFSD_RC_OK || (mount && !mount_second(ufs))) {
        ufsfree(&ufs);
        return NULL;
    }
    for (i = 0; i < 3; i++) {
        g_tabufs[i]  = g_ufs;
        g_tab[i]     = g_sess;
        g_tab[i].ufs = &g_tabufs[i];
    }
    g_anchor.sessions     = g_tab;
    g_anchor.max_sessions = 3U;
    cw_use(CW_A);
    return ufs;
}

/* The entries of a directory other than "." and "..", or -1 when it cannot be
** opened; *found says whether `name` is one of them. */
static int
cw_list(UFS *ufs, const char *path, const char *name, int *found)
{
    UFSDDESC *d = ufs_diropen(ufs, path, NULL);
    UFSDLIST *e;
    int       n = 0;

    if (found) *found = 0;
    if (d == NULL) return -1;
    while ((e = ufs_dirread(d)) != NULL) {
        if (strcmp(e->name, ".") == 0 || strcmp(e->name, "..") == 0) continue;
        if (found && name && strcmp(e->name, name) == 0) *found = 1;
        n++;
    }
    ufs_dirclose(&d);
    return n;
}

#define CW_REFUSED(call, what) \
    do { \
        snprintf(msg, sizeof msg, "%s: %s", tag, what); \
        CHECK_EQ((call), UFSD_RC_NOFILE, msg); \
    } while (0)

#define CW_NO_OPEN(open, what) \
    do { \
        snprintf(msg, sizeof msg, "%s: %s", tag, what); \
        CHECK((open) == NULL && ufs_last_rc(ufs) == UFSD_RC_NOFILE, msg); \
    } while (0)

/* Every request with a relative path, from a session whose current directory
** is gone.  /t/n holds the file f and the directory sub. */
static void
cw_all_refused(UFS *ufs, const char *tag)
{
    UFSDLIST  st;
    UFSSTATFS sf;
    mtime64_t at = nm_stamp2(1);
    char      buf[32];
    char      msg[200];

    CW_NO_OPEN(ufs_fopen(ufs, "f", "r"), "read a file");
    CW_NO_OPEN(ufs_fopen(ufs, "f", "w"), "open a file for writing");
    CW_NO_OPEN(ufs_fopen(ufs, "new", "w"), "create a file");
    CW_REFUSED(ufs_mkdir(ufs, "q"), "mkdir");
    CW_REFUSED(ufs_remove(ufs, "f"), "remove");
    CW_REFUSED(ufs_rmdir(ufs, "sub"), "rmdir");
    CW_REFUSED(ufs_rename(ufs, "f", "/t/x"), "rename, old name relative");
    CW_REFUSED(ufs_rename(ufs, "/t/n/f", "y"), "rename, new name relative");
    CW_REFUSED(ufs_link(ufs, "f", "/t/x"), "link, old name relative");
    CW_REFUSED(ufs_link(ufs, "/t/n/f", "y"), "link, new name relative");
    CW_REFUSED(ufs_symlink(ufs, "/t", "l"), "symlink");
    CW_REFUSED(ufs_readlink(ufs, "f", buf, sizeof buf), "readlink");
    CW_REFUSED(ufs_stat(ufs, "f", &st), "stat");
    CW_REFUSED(ufs_lstat(ufs, "f", &st), "lstat");
    CW_REFUSED(ufs_chmod(ufs, "f", 0600U), "chmod");
    CW_REFUSED(ufs_chown(ufs, "f", 7U, 7U), "chown");
    CW_REFUSED(ufs_utime(ufs, "f", &at, &at), "utime");
    CW_REFUSED(ufs_statfs(ufs, ".", &sf), "statfs");
    CW_NO_OPEN(ufs_diropen(ufs, ".", NULL), "opendir .");
    CW_NO_OPEN(ufs_diropen(ufs, "sub", NULL), "opendir of a subdirectory");
    CW_REFUSED(ufs_chgdir(ufs, "sub"), "chdir");
    CW_REFUSED(ufs_chgdir(ufs, "."), "chdir .");
    CW_REFUSED(ufs_chgdir(ufs, ".."), "chdir ..");
    CW_REFUSED(ufs_chgdir(ufs, "../n"), "chdir ../n");
    CW_REFUSED(ufs_mkdir(ufs, "../n/up"), "mkdir ../n/up");
    CW_NO_OPEN(ufs_fopen(ufs, "../n/f", "r"), "read ../n/f");
}

/* A stands in /t/a.  `who` takes the directory away, by rmdir or by renaming
** the directory /t/e over it; the inode it had is then taken again, by a
** directory. */
static void
cw_case_removed(int by_rename, int who, const char *tag)
{
    UFS      *ufs = cw_start(0, 8U);
    UFSDLIST  st;
    unsigned  ino, fino, subino, blocks, inodes;
    char      msg[200];
    int       rc;

    CHECK(ufs != NULL, tag);
    if (!ufs) return;
    ufs_mkdir(ufs, "/t/a");
    ufs_mkdir(ufs, "/t/c");
    if (by_rename) ufs_mkdir(ufs, "/t/e");
    CHECK_EQ(ufs_chgdir(ufs, "/t/a"), UFSD_RC_OK, tag);
    cw_use(CW_C);
    CHECK_EQ(ufs_chgdir(ufs, "/t/c"), UFSD_RC_OK, tag);
    ino = nm_ino_of(ufs, "/t/a");

    cw_use(who);
    if (by_rename)
        rc = ufs_rename(ufs, "/t/e", who == CW_A ? "../a" : "/t/a");
    else
        rc = ufs_rmdir(ufs, who == CW_A ? "../a" : "/t/a");
    snprintf(msg, sizeof msg, "%s: the directory is taken away", tag);
    CHECK_EQ(rc, UFSD_RC_OK, msg);

    /* the inode is free */
    cw_use(CW_A);
    CW_REFUSED(ufs_mkdir(ufs, "q"), "mkdir while the inode is free");

    cw_use(CW_B);
    CHECK_EQ(ufs_mkdir(ufs, "/t/n"), UFSD_RC_OK, tag);
    snprintf(msg, sizeof msg, "%s: the same inode number is a directory again", tag);
    CHECK_EQ(nm_ino_of(ufs, "/t/n"), ino, msg);
    CHECK(nm_put_file(ufs, "/t/n/f", 100U, 1), tag);
    CHECK_EQ(ufs_mkdir(ufs, "/t/n/sub"), UFSD_RC_OK, tag);
    fino   = nm_ino_of(ufs, "/t/n/f");
    subino = nm_ino_of(ufs, "/t/n/sub");
    blocks = free_blocks(0);
    inodes = g_disk[0].f2->nifree;

    cw_use(CW_A);
    cw_all_refused(ufs, tag);

    cw_use(CW_B);
    snprintf(msg, sizeof msg, "%s: the new directory holds f and sub, nothing else", tag);
    CHECK_EQ(cw_list(ufs, "/t/n", NULL, NULL), 2, msg);
    snprintf(msg, sizeof msg, "%s: f is the file it was", tag);
    CHECK(nm_ino_of(ufs, "/t/n/f") == fino && nm_file_is(ufs, "/t/n/f", 100U, 1), msg);
    snprintf(msg, sizeof msg, "%s: sub is the directory it was", tag);
    CHECK_EQ(nm_ino_of(ufs, "/t/n/sub"), subino, msg);
    snprintf(msg, sizeof msg, "%s: nothing taken, nothing freed", tag);
    CHECK(free_blocks(0) == blocks && g_disk[0].f2->nifree == inodes, msg);
    snprintf(msg, sizeof msg, "%s: nothing was made outside", tag);
    CHECK(!nm_exists(ufs, "/t/x"), msg);

    /* absolute paths work, and they do not bring the current directory back */
    cw_use(CW_A);
    snprintf(msg, sizeof msg, "%s: absolute paths work", tag);
    CHECK(ufs_stat(ufs, "/t/n/f", &st) == UFSD_RC_OK
          && ufs_mkdir(ufs, "/t/abs") == UFSD_RC_OK
          && ufs_rmdir(ufs, "/t/abs") == UFSD_RC_OK, msg);
    CW_REFUSED(ufs_mkdir(ufs, "q"), "relative paths are still refused");
    CW_REFUSED(ufs_chgdir(ufs, "/t/nodir"), "a chdir that fails");
    CW_REFUSED(ufs_mkdir(ufs, "q"), "and leaves them refused");

    /* a chdir to a directory that is there */
    snprintf(msg, sizeof msg, "%s: chdir /t, then relative paths work", tag);
    CHECK(ufs_chgdir(ufs, "/t") == UFSD_RC_OK
          && ufs_mkdir(ufs, "q") == UFSD_RC_OK
          && nm_exists(ufs, "/t/q")
          && ufs_chgdir(ufs, "n") == UFSD_RC_OK
          && nm_file_is(ufs, "f", 100U, 1), msg);

    /* a session elsewhere noticed nothing */
    cw_use(CW_C);
    snprintf(msg, sizeof msg, "%s: the session in /t/c goes on there", tag);
    CHECK(ufs_mkdir(ufs, "cc") == UFSD_RC_OK && nm_exists(ufs, "/t/c/cc"), msg);

    check_clean(0, tag);
    ufsfree(&ufs);
}

/* What must not lose the current directory: a rename of it, and a request
** that is refused. */
static void
cw_case_kept(void)
{
    UFS *ufs = cw_start(0, 8U);

    CHECK(ufs != NULL, "cwd kept: session");
    if (!ufs) return;
    ufs_mkdir(ufs, "/t/a");
    ufs_mkdir(ufs, "/t/e");
    ufs_mkdir(ufs, "/u");
    CHECK_EQ(ufs_chgdir(ufs, "/t/a"), UFSD_RC_OK, "cwd kept: chdir");

    cw_use(CW_B);
    CHECK_EQ(ufs_rename(ufs, "/t/a", "/t/z"), UFSD_RC_OK, "cwd kept: renamed");
    cw_use(CW_A);
    CHECK(ufs_mkdir(ufs, "q") == UFSD_RC_OK && nm_exists(ufs, "/t/z/q"),
          "cwd kept: a renamed current directory is still the current one");

    cw_use(CW_B);
    CHECK_EQ(ufs_rename(ufs, "/t/z", "/u/z"), UFSD_RC_OK, "cwd kept: moved");
    cw_use(CW_A);
    CHECK(ufs_mkdir(ufs, "r") == UFSD_RC_OK && nm_exists(ufs, "/u/z/r"),
          "cwd kept: a moved current directory is still the current one");
    CHECK(ufs_chgdir(ufs, "..") == UFSD_RC_OK
          && ufs_mkdir(ufs, "s") == UFSD_RC_OK && nm_exists(ufs, "/u/s"),
          "cwd kept: and .. is its new parent");

    CHECK_EQ(ufs_chgdir(ufs, "/u/z"), UFSD_RC_OK, "cwd kept: back in it");
    cw_use(CW_B);
    CHECK_EQ(ufs_rmdir(ufs, "/u/z"), UFSD_RC_NOTEMPTY, "cwd kept: rmdir refused");
    CHECK_EQ(ufs_rename(ufs, "/t/e", "/u/z"), UFSD_RC_NOTEMPTY,
             "cwd kept: rename over it refused");
    cw_use(CW_A);
    CHECK(ufs_mkdir(ufs, "v") == UFSD_RC_OK && nm_exists(ufs, "/u/z/v"),
          "cwd kept: after the refusals too");
    check_clean(0, "cwd kept");
    ufsfree(&ufs);
}

/* The same inode number on two filesystems: only the directory that is removed
** is lost. */
static void
cw_case_other_disk(void)
{
    UFS     *ufs = cw_start(1, 8U);
    unsigned ino, other = 0U;
    char     path[32];
    int      i;

    CHECK(ufs != NULL, "cwd two disks: session and /m");
    if (!ufs) return;
    ufs_mkdir(ufs, "/t/a");
    ino = nm_ino_of(ufs, "/t/a");
    for (i = 0; i < 16 && other != ino; i++) {
        snprintf(path, sizeof path, "/m/d%d", i);
        CHECK_EQ(ufs_mkdir(ufs, path), UFSD_RC_OK, "cwd two disks: mkdir on /m");
        other = nm_ino_of(ufs, path);
    }
    CHECK_EQ(other, ino, "cwd two disks: the same inode number on both");

    CHECK_EQ(ufs_chgdir(ufs, "/t/a"), UFSD_RC_OK, "cwd two disks: A in /t/a");
    cw_use(CW_C);
    CHECK_EQ(ufs_chgdir(ufs, path), UFSD_RC_OK, "cwd two disks: C on /m");

    cw_use(CW_B);
    CHECK_EQ(ufs_rmdir(ufs, "/t/a"), UFSD_RC_OK, "cwd two disks: rmdir /t/a");
    cw_use(CW_C);
    CHECK_EQ(ufs_mkdir(ufs, "q"), UFSD_RC_OK,
             "cwd two disks: the session on /m keeps its directory");
    cw_use(CW_A);
    CHECK_EQ(ufs_mkdir(ufs, "q"), UFSD_RC_NOFILE, "cwd two disks: A's is gone");
    check_clean(0, "cwd two disks");
    check_clean(1, "cwd two disks: /m");
    ufsfree(&ufs);
}

/* ============================================================
** The same, with a block write that fails (#397, #399)
**
** rmdir or a rename over a directory, with the nth block write failing, alone
** or together with all the later ones, for every n until the request gets
** through without reaching it.  A second session then makes new objects,
** which take what was given back.  Neither an open handle on the old
** directory nor a current directory on it may show or change any of them, and
** once a block or an inode has been given back the current directory is gone.
**
** An inode reaches the disk when the block buffer gives its block up.  With
** `far`, the inodes of /t and /t/a are in different blocks, so that with one
** buffer the release of the inode can fail after the blocks of the directory
** are free: what is left on the volume is a directory that still reads.
** ============================================================ */
#define CF_RMDIR      0
#define CF_REN_SAME   1
#define CF_REN_OTHER  2

static unsigned g_cf_reused[2];         /* runs that reused the inode: dir, file */
static unsigned g_cf_partial;           /* failed runs that gave something back  */
static unsigned g_cf_blocks_only;       /* ... the blocks but not the inode      */

/* One run; returns whether the failing write was reached. */
static int
cf_run(int kind, int once, int as_file, int far, unsigned bufs, unsigned n)
{
    UFS          *ufs = cw_start(0, bufs);
    unsigned char entries[512];
    unsigned      ino, blocks, inodes;
    char          tag[160];
    char          msg[240];
    char          path[32];
    int           handle, fired, gave_back, reused, found, i, rc;

    snprintf(tag, sizeof tag, "write %u fails%s: %s, %s, %u buffer(s)%s", n,
             once ? "" : " and all later ones",
             kind == CF_RMDIR ? "rmdir" : kind == CF_REN_SAME
                 ? "rename, one parent" : "rename, two parents",
             as_file ? "a file next" : "a directory next", bufs,
             far ? ", inode far from its parent's" : "");
    if (ufs == NULL) {
        CHECK(0, tag);
        return 0;
    }
    ufs_mkdir(ufs, "/u");
    for (i = 0; far && i < 40; i++) {   /* a block holds 32 inodes */
        UFSFILE *fp;

        snprintf(path, sizeof path, "/u/p%d", i);
        fp = ufs_fopen(ufs, path, "w");
        if (fp != NULL) ufs_fclose(&fp);
    }
    ufs_mkdir(ufs, "/t/a");
    if (kind == CF_REN_SAME) ufs_mkdir(ufs, "/t/e");
    if (kind == CF_REN_OTHER) ufs_mkdir(ufs, "/u/e");
    ufs_chgdir(ufs, "/t/a");
    handle = dh_open(".");
    ino    = nm_ino_of(ufs, "/t/a");
    blocks = free_blocks(0);
    inodes = g_disk[0].f2->nifree;

    cw_use(CW_B);
    g_fail_once = once;
    arm_crash(n);
    if (kind == CF_RMDIR)
        rc = ufs_rmdir(ufs, "/t/a");
    else
        rc = ufs_rename(ufs, kind == CF_REN_SAME ? "/t/e" : "/u/e", "/t/a");
    fired       = g_writes >= n;
    g_fail_at   = 0;
    g_fail_once = 0;
    if (!fired) {
        snprintf(msg, sizeof msg, "%s: a run nothing fails in succeeds", tag);
        CHECK_EQ(rc, UFSD_RC_OK, msg);
    }

    gave_back = free_blocks(0) > blocks || g_disk[0].f2->nifree > inodes;
    if (gave_back) {
        if (fired) g_cf_partial++;
        if (fired && g_disk[0].f2->nifree == inodes) g_cf_blocks_only++;
        snprintf(msg, sizeof msg,
                 "%s: the current directory is gone before anything is given back",
                 tag);
        CHECK_EQ(g_tabufs[CW_A].cwd_ino, 0U, msg);
    }

    /* what takes the inode and the blocks next */
    reused = 0;
    dh_entry_bytes(entries);
    for (i = 1; i <= 2; i++) {
        snprintf(path, sizeof path, "/t/n%d", i);
        if (as_file) {
            UFSFILE *fp = ufs_fopen(ufs, path, "w");

            if (fp != NULL) {
                (void)ufs_fwrite(entries, 1U, sizeof entries, fp);
                ufs_fclose(&fp);
            }
        } else if (ufs_mkdir(ufs, path) == UFSD_RC_OK) {
            snprintf(path, sizeof path, "/t/n%d/x", i);
            (void)ufs_mkdir(ufs, path);
        }
        snprintf(path, sizeof path, "/t/n%d", i);
        if (nm_ino_of(ufs, path) == ino) reused = 1;
        if (!as_file) {
            snprintf(path, sizeof path, "/t/n%d/x", i);
            if (nm_ino_of(ufs, path) == ino) reused = 1;
        }
    }
    if (reused) g_cf_reused[as_file]++;

    /* the old handle: nothing of the new objects, which only hold "x" */
    cw_use(CW_A);
    {
        char     resp[UFSREQ_MAX_INLINE];
        unsigned rlen;

        found = 0;
        for (i = 0; i < 64 && handle >= 0; i++) {
            if (dh_fd_request(UFSREQ_DIRREAD, handle, 0, 4U, resp, &rlen)
                    != UFSD_RC_OK
                || rlen < UFSD_DIRREAD_RLEN || *(unsigned *)resp == 0U) break;
            if (strcmp(resp + 12, "x") == 0) found = 1;
        }
        snprintf(msg, sizeof msg, "%s: the old handle shows nothing new", tag);
        CHECK(handle >= 0 && !found, msg);
    }

    /* the old current directory: the same */
    (void)cw_list(ufs, ".", "x", &found);
    snprintf(msg, sizeof msg, "%s: the current directory shows nothing new", tag);
    CHECK(!found, msg);
    rc = ufs_mkdir(ufs, "q");
    if (reused || gave_back) {
        snprintf(msg, sizeof msg, "%s: mkdir in the current directory", tag);
        CHECK_EQ(rc, UFSD_RC_NOFILE, msg);
    }

    cw_use(CW_B);
    found = 0;
    for (i = 1; i <= 2; i++) {
        snprintf(path, sizeof path, "/t/n%d/q", i);
        if (nm_exists(ufs, path)) found = 1;
        snprintf(path, sizeof path, "/t/n%d/x/q", i);
        if (nm_exists(ufs, path)) found = 1;
    }
    snprintf(msg, sizeof msg, "%s: and changes nothing new", tag);
    CHECK(!found, msg);

    ufsfree(&ufs);
    return fired;
}

static void
test_cwd_write_errors(void)
{
    unsigned bufs, n;
    int      kind, once, as_file, far;

    printf("\n--- a removed directory and a failing block write ---\n");
    g_cf_reused[0] = g_cf_reused[1] = g_cf_partial = g_cf_blocks_only = 0U;
    for (bufs = 1U; bufs <= 8U; bufs += 7U)
        for (kind = CF_RMDIR; kind <= CF_REN_OTHER; kind++)
            for (once = 0; once <= 1; once++)
                for (as_file = 0; as_file <= 1; as_file++)
                    for (far = 0; far <= 1; far++) {
                        for (n = 1U; n < 100U; n++)
                            if (!cf_run(kind, once, as_file, far, bufs, n))
                                break;
                        CHECK(n > 1U && n < 100U,
                              "write errors: the request writes, and gets through");
                    }
    CHECK(g_cf_reused[0] > 0U, "write errors: a directory took the inode again");
    CHECK(g_cf_reused[1] > 0U, "write errors: a file took the inode again");
    CHECK(g_cf_partial > 0U,
          "write errors: some failed request gave something back");
    CHECK_EQ(g_cf_blocks_only, 0U,
             "write errors: no failed request gave the blocks back without the "
             "inode (#481)");
}

static void
test_removed_cwd(void)
{
    printf("\n--- a current directory that is removed (#399) ---\n");
    cw_case_removed(0, CW_B, "cwd, rmdir by another session");
    cw_case_removed(0, CW_A, "cwd, rmdir by the session itself");
    cw_case_removed(1, CW_B, "cwd, renamed over by another session");
    cw_case_removed(1, CW_A, "cwd, renamed over by the session itself");
    cw_case_kept();
    cw_case_other_disk();
}

/* ============================================================
** UNMOUNT of one filesystem (#400)
** ============================================================ */

#define UM_ROOT 0       /* volumes */
#define UM_A    1
#define UM_B    2
#define UM_C    3
#define UM_SIZE 3000U

static unsigned char *g_um_img[3];     /* what the images held before    */
static unsigned char *g_um_img_a;      /* A as UNMOUNT left it           */

static int      g_um_posts;            /* parked requests answered       */
static int      g_um_post_rc;          /* ... the last answer            */
static unsigned g_um_post_token;       /* ... and whose it was           */

static void
um_post(UFSD_ANCHOR *a, UFSREQ *req, int rc)
{
    (void)a;
    g_um_posts++;
    g_um_post_rc    = rc;
    g_um_post_token = req->session_token;
    free(req);
}

/* Write what the caches hold for every mounted disk. */
static void
um_flush(void)
{
    for (unsigned i = 0; i < g_stc.ndisks; i++) {
        CHECK_EQ(ufsd_fs_sync(g_stc.disks[i]), UFSD_RC_OK, "unmount: sync");
        CHECK_EQ(ufsd_bc_flush(g_stc.disks[i]), UFSD_RC_OK, "unmount: buffers");
        CHECK_EQ(ufsd_cg_flush(g_stc.disks[i]), UFSD_RC_OK, "unmount: groups");
    }
}

/* Remember the images of the mounted disks, by their slot. */
static void
um_snap(void)
{
    um_flush();
    for (unsigned i = 0; i < g_stc.ndisks; i++) {
        const VOL *v = vol_of(g_stc.disks[i]);

        free(g_um_img[i]);
        g_um_img[i] = (unsigned char *)malloc((size_t)v->nrec * BSZ);
        memcpy(g_um_img[i], v->img, (size_t)v->nrec * BSZ);
    }
}

/* No byte of a mounted disk, or of the one that was unmounted, has changed
** since um_snap(). */
static void
um_unchanged(const char *tag, const char *what)
{
    char msg[200];

    um_flush();
    for (unsigned i = 0; i < g_stc.ndisks; i++) {
        const VOL *v = vol_of(g_stc.disks[i]);

        snprintf(msg, sizeof msg, "%s: %s leaves %s as it was", tag, what,
                 g_stc.disks[i]->mountpath);
        CHECK(memcmp(g_um_img[i], v->img, (size_t)v->nrec * BSZ) == 0, msg);
    }
    if (g_um_img_a != NULL) {
        snprintf(msg, sizeof msg, "%s: %s leaves the unmounted disk as it was",
                 tag, what);
        CHECK(memcmp(g_um_img_a, g_vol[UM_A].img,
                     (size_t)g_vol[UM_A].nrec * BSZ) == 0, msg);
    }
}

/* What UNMOUNT does (ufsd_disk_umount): close the filesystem, give back its
** buffers, take it out of the tables. */
static void
um_unmount(unsigned slot)
{
    UFSD_DISK *d = g_stc.disks[slot];

    CHECK_EQ(ufsd_fs_close(d), UFSD_RC_OK, "unmount: close");
    CHECK_EQ(ufsd_bc_detach(&g_stc, d), UFSD_RC_OK, "unmount: buffers gone");
    CHECK_EQ(ufsd_cg_detach(&g_stc, d), UFSD_RC_OK, "unmount: groups gone");
    ufsd_f2_umount(d);
    ufsd_disk_remove(&g_anchor, &g_stc, slot);
}

/* A formatted disk on the directory `path` of the root, in the next slot. */
static int
um_mount(UFS *ufs, UFSD_DISK *d, const char *path)
{
    UFSDLIST st;
    unsigned slot = g_stc.ndisks;

    if (ufs_stat(ufs, path, &st) != UFSD_RC_OK) return 0;
    g_stc.disks[slot]         = d;
    g_stc.mountpt[slot].pdisk = 0;
    g_stc.mountpt[slot].ino   = st.inode_number;
    g_stc.mountpt[slot].pino  = UFSD_ROOT_INO;
    g_stc.ndisks              = slot + 1U;
    if (ufsd_fs_mount(d) != UFSD_RC_OK) return 0;
    return ufsd_fs_attach(&g_stc, d) == UFSD_RC_OK;
}

/* The same layout on every filesystem, so that the same inode numbers hold
** different things: the files f and w, the directory d with a file that names
** the filesystem. */
static int
um_fill(UFS *ufs, const char *mnt, const char *tag, int seed)
{
    char path[64];

    snprintf(path, sizeof path, "%s/f", mnt);
    if (!nm_put_file(ufs, path, UM_SIZE, seed)) return 0;
    snprintf(path, sizeof path, "%s/w", mnt);
    if (!nm_put_file(ufs, path, UM_SIZE, seed + 1)) return 0;
    snprintf(path, sizeof path, "%s/d", mnt);
    if (ufs_mkdir(ufs, path) != UFSD_RC_OK) return 0;
    snprintf(path, sizeof path, "%s/d/in_%s", mnt, tag);
    return nm_put_file(ufs, path, 100U, seed + 2);
}

#define SEED_ROOT 10
#define SEED_A    20
#define SEED_B    30
#define SEED_C    40

/* The root with /a, /b and /c, A mounted on /a (slot 1) and B on /b (slot 2),
** three sessions, the lock table. */
static UFS *
um_start(void)
{
    UFS *ufs;
    int  i;

    arm_crash(1);
    stop_server();
    free(g_um_img_a);
    g_um_img_a = NULL;
    format_vol(UM_ROOT, NREC0, "/");
    format_vol(UM_A, NREC1, "/a");
    format_vol(UM_B, NREC1, "/b");
    strcpy(g_disk[UM_A].dsn, "TEST.A");
    strcpy(g_disk[UM_B].dsn, "TEST.B");
    reset_server();
    g_stc.anchor = &g_anchor;           /* as in the server: what stands before
                                        ** disks[] is not a null pointer   */
    g_um_posts = 0;
    ufsd_flk_destroy(g_stc.flk);
    g_stc.flk = ufsd_flk_create(um_post, NULL, NULL);
    if (g_stc.flk == NULL || !mount_vol(UM_ROOT)) return NULL;

    ufs = ufsnew();
    if (ufs == NULL) return NULL;
    if (ufs_mkdir(ufs, "/a") != UFSD_RC_OK
        || ufs_mkdir(ufs, "/b") != UFSD_RC_OK
        || ufs_mkdir(ufs, "/c") != UFSD_RC_OK
        || !um_mount(ufs, &g_disk[UM_A], "/a")
        || !um_mount(ufs, &g_disk[UM_B], "/b")
        || !um_fill(ufs, "", "root", SEED_ROOT)
        || !um_fill(ufs, "/a", "a", SEED_A)
        || !um_fill(ufs, "/b", "b", SEED_B)) {
        ufsfree(&ufs);
        return NULL;
    }
    CHECK_EQ(nm_ino_of(ufs, "/a/f"), nm_ino_of(ufs, "/b/f"),
             "unmount: /a/f and /b/f have the same inode number");

    for (i = 0; i < 3; i++) {
        g_tabufs[i]    = g_ufs;
        g_tab[i]       = g_sess;
        g_tab[i].ufs   = &g_tabufs[i];
        g_tab[i].token = TOKEN + (unsigned)i;
    }
    g_anchor.sessions     = g_tab;
    g_anchor.max_sessions = 3U;
    cw_use(CW_A);
    return ufs;
}

/* A new filesystem C on /c, filled like the others: it takes the slot the
** UNMOUNT left free. */
static int
um_mount_c(UFS *ufs)
{
    format_vol(UM_C, NREC1, "/c");
    strcpy(g_disk[UM_C].dsn, "TEST.C");
    return um_mount(ufs, &g_disk[UM_C], "/c")
           && um_fill(ufs, "/c", "c", SEED_C);
}

/* FOPEN: the descriptor, or the return code as a negative number. */
static int
um_fopen(const char *path, unsigned mode)
{
    char     data[UFSREQ_MAX_INLINE];
    char     resp[UFSREQ_MAX_INLINE];
    unsigned rlen;
    int      rc;

    memcpy(data, &mode, 4U);
    strcpy(data + 4, path);
    rc = dh_request(UFSREQ_FOPEN, data, 5U + (unsigned)strlen(path), resp,
                    &rlen);
    return rc == UFSD_RC_OK ? *(int *)resp : -rc;
}

/* FREAD of `n` bytes (at most 200): are they the ones at `off` of the stream
** `seed`?  The return code goes to *rc. */
static int
um_read_is(int fd, unsigned off, unsigned n, int seed, int *rc)
{
    unsigned char want[UM_SIZE];
    char          resp[UFSREQ_MAX_INLINE];
    unsigned      rlen;

    *rc = dh_fd_request(UFSREQ_FREAD, fd, n, 8U, resp, &rlen);
    if (*rc != UFSD_RC_OK) return 0;
    nm_fill(want, UM_SIZE, seed);
    return *(unsigned *)resp == n && memcmp(resp + 4, want + off, n) == 0;
}

/* FWRITE of the `n` bytes at `off` of the stream `seed`, inline. */
static int
um_write(int fd, unsigned off, unsigned n, int seed)
{
    unsigned char all[UM_SIZE];
    char          data[UFSREQ_MAX_INLINE];
    char          resp[UFSREQ_MAX_INLINE];
    unsigned      rlen;
    unsigned      ufd = (unsigned)fd;

    nm_fill(all, UM_SIZE, seed);
    memcpy(data, &ufd, 4U);
    memcpy(data + 4, &n, 4U);
    memcpy(data + 8, all + off, n);
    return dh_request(UFSREQ_FWRITE, data, 8U + n, resp, &rlen);
}

/* A request with a descriptor and one word; only the return code matters. */
static int
um_fd(unsigned func, int fd, unsigned arg, unsigned len)
{
    char     resp[UFSREQ_MAX_INLINE];
    unsigned rlen;

    return dh_fd_request(func, fd, arg, len, resp, &rlen);
}

static int
um_flock(int fd, unsigned op)
{
    return um_fd(UFSREQ_FLOCK, fd, op, 8U);
}

/* A FLOCK that may wait: the request stays with the table, um_post() takes
** it. */
static int
um_flock_wait(int fd, unsigned op)
{
    UFSREQ  *req = (UFSREQ *)calloc(1, sizeof *req);
    char     resp[UFSREQ_MAX_INLINE];
    unsigned word[2];
    unsigned rlen = 0;
    int      rc;

    word[0] = (unsigned)fd;
    word[1] = op;
    memcpy(req->eye, "UFSREQ__", 8);
    req->func          = UFSREQ_FLOCK;
    req->session_token = g_rig_sess->token;
    req->data_len      = 8U;
    memcpy(req->data, word, sizeof word);
    rc = ufsd_fil_dispatch(&g_anchor, g_rig_sess, req, resp, &rlen);
    if (rc != UFSD_RC_PARKED) free(req);
    return rc;
}

/* Is the next entry of the directory handle that is not "." or ".." `name`? */
static int
um_entry_is(int fd, const char *name)
{
    char     resp[UFSREQ_MAX_INLINE];
    unsigned rlen;

    for (;;) {
        if (dh_fd_request(UFSREQ_DIRREAD, fd, 0, 4U, resp, &rlen)
            != UFSD_RC_OK || rlen < UFSD_DIRREAD_RLEN
            || *(unsigned *)resp == 0U) return 0;
        if (strcmp(resp + 12, ".") != 0 && strcmp(resp + 12, "..") != 0)
            return strcmp(resp + 12, name) == 0;
    }
}

/* The handles a session holds on one filesystem. */
typedef struct um_handles {
    int r;          /* f, open for reading, 100 bytes read, locked */
    int w;          /* w, open for writing, 100 bytes written      */
    int d;          /* d, open as a directory                      */
} UM_HANDLES;

static void
um_hold(UM_HANDLES *h, const char *mnt, int seed, const char *tag)
{
    char path[64];
    char msg[160];
    int  rc;

    snprintf(path, sizeof path, "%s/f", mnt);
    h->r = um_fopen(path, UFSD_OPEN_READ);
    snprintf(path, sizeof path, "%s/w", mnt);
    h->w = um_fopen(path, UFSD_OPEN_WRITE);
    snprintf(path, sizeof path, "%s/d", mnt);
    h->d = dh_open(path);
    snprintf(msg, sizeof msg, "%s: the three handles are open", tag);
    CHECK(h->r >= 0 && h->w >= 0 && h->d >= 0, msg);
    snprintf(msg, sizeof msg, "%s: first read", tag);
    CHECK(um_read_is(h->r, 0U, 100U, seed, &rc), msg);
    snprintf(msg, sizeof msg, "%s: first write", tag);
    CHECK_EQ(um_write(h->w, 0U, 100U, seed + 5), UFSD_RC_OK, msg);
    snprintf(msg, sizeof msg, "%s: lock", tag);
    CHECK_EQ(um_flock(h->r, UFSD_LOCK_EX), UFSD_RC_OK, msg);
}

/* UNMOUNT of A with handles, locks, waiting locks and current directories on
** A and B; `remount`: C is mounted into the free slot before anything is
** tried. */
static void
um_case_a(int remount)
{
    const char *tag = remount ? "after a new MOUNT" : "after UNMOUNT";
    UM_HANDLES  ha, hb;
    UFSDLIST    st;
    UFS        *ufs = um_start();
    char        msg[200];
    int         wait_a, wait_b, other;
    int         rc;

#define UM_EQ(call, want, what) \
    do { \
        snprintf(msg, sizeof msg, "%s: %s", tag, what); \
        CHECK_EQ((call), (want), msg); \
    } while (0)
#define UM_OK(expr, what) \
    do { \
        snprintf(msg, sizeof msg, "%s: %s", tag, what); \
        CHECK((expr), msg); \
    } while (0)

    UM_OK(ufs != NULL, "setup");
    if (ufs == NULL) return;

    /* session A stands on A, session B on B, session C holds no directory
    ** and waits for locks */
    UM_EQ(ufs_chgdir(ufs, "/a/d"), UFSD_RC_OK, "chdir of the session on A");
    cw_use(CW_B);
    UM_EQ(ufs_chgdir(ufs, "/b/d"), UFSD_RC_OK, "chdir of the session on B");

    cw_use(CW_B);
    um_hold(&hb, "/b", SEED_B, "holder on B");
    cw_use(CW_A);
    um_hold(&ha, "/a", SEED_A, "holder on A");

    cw_use(CW_C);
    wait_a = um_fopen("/a/f", UFSD_OPEN_READ);
    wait_b = um_fopen("/b/f", UFSD_OPEN_READ);
    UM_EQ(um_flock_wait(wait_a, UFSD_LOCK_EX), UFSD_RC_PARKED, "a lock waits on A");
    UM_EQ(um_flock_wait(wait_b, UFSD_LOCK_EX), UFSD_RC_PARKED, "a lock waits on B");

    um_unmount(1U);
    free(g_um_img_a);
    g_um_img_a = (unsigned char *)malloc((size_t)g_vol[UM_A].nrec * BSZ);
    memcpy(g_um_img_a, g_vol[UM_A].img, (size_t)g_vol[UM_A].nrec * BSZ);
    if (remount) {
        cw_use(CW_C);
        UM_OK(um_mount_c(ufs), "C is mounted on /c");
    }
    um_snap();

    /* the waiting locks */
    UM_EQ(g_um_posts, 1, "one waiting lock was answered");
    UM_EQ(g_um_post_rc, UFSD_RC_IO, "the lock that waited on A fails");
    UM_EQ(g_um_post_token, TOKEN + CW_C, "... to the session that waited");

    /* the handles on A */
    cw_use(CW_A);
    um_read_is(ha.r, 100U, 100U, SEED_A, &rc);
    UM_EQ(rc, UFSD_RC_IO, "FREAD through a handle on A fails");
    um_unchanged(tag, "that FREAD");
    UM_EQ(um_write(ha.w, 100U, 100U, SEED_A + 5), UFSD_RC_IO,
          "FWRITE through a handle on A fails");
    um_unchanged(tag, "that FWRITE");
    UM_EQ(um_fd(UFSREQ_FTRUNCATE, ha.w, 10U, 8U), UFSD_RC_IO,
          "FTRUNCATE through a handle on A fails");
    um_unchanged(tag, "that FTRUNCATE");
    UM_EQ(um_fd(UFSREQ_DIRREAD, ha.d, 0U, 4U), UFSD_RC_IO,
          "DIRREAD through a handle on A fails");
    UM_EQ(um_fd(UFSREQ_DIRNAME, ha.d, 0U, 8U), UFSD_RC_IO,
          "DIRNAME through a handle on A fails");
    UM_EQ(um_flock(ha.r, UFSD_LOCK_SH), UFSD_RC_IO,
          "a new FLOCK on a handle on A is refused");

    /* relative paths of the session that stood on A */
    UM_EQ(um_fopen("in_a", UFSD_OPEN_READ), -UFSD_RC_NOFILE,
          "a relative open from the directory on A fails");
    UM_EQ(um_fopen("new", UFSD_OPEN_WRITE), -UFSD_RC_NOFILE,
          "a relative create from the directory on A fails");
    UM_EQ(ufs_mkdir(ufs, "q"), UFSD_RC_NOFILE, "a relative mkdir fails");
    um_unchanged(tag, "the relative requests");
    UM_EQ(ufs_stat(ufs, "/b/f", &st), UFSD_RC_OK, "an absolute path works");
    UM_EQ(ufs_chgdir(ufs, "/b/d"), UFSD_RC_OK, "chdir works");
    UM_EQ(ufs_stat(ufs, "in_b", &st), UFSD_RC_OK,
          "after chdir a relative path works");
    UM_OK(nm_file_is(ufs, "in_b", 100U, SEED_B + 2), "... and reads B");

    /* closing the handles of A releases them and touches nothing */
    um_snap();
    UM_EQ(um_fd(UFSREQ_FCLOSE, ha.r, 0U, 4U), UFSD_RC_OK, "close, read handle on A");
    UM_EQ(um_fd(UFSREQ_FCLOSE, ha.w, 0U, 4U), UFSD_RC_OK, "close, write handle on A");
    UM_EQ(um_fd(UFSREQ_DIRCLOSE, ha.d, 0U, 4U), UFSD_RC_OK, "close, directory on A");
    UM_EQ(um_fd(UFSREQ_FCLOSE, ha.r, 0U, 4U), UFSD_RC_BADFD, "... and it is free");
    UM_EQ(um_fd(UFSREQ_DIRCLOSE, ha.d, 0U, 4U), UFSD_RC_BADFD, "... the directory too");
    um_unchanged(tag, "closing the handles of A");

    /* B goes on as before */
    cw_use(CW_B);
    UM_OK(um_read_is(hb.r, 100U, 100U, SEED_B, &rc), "FREAD on B reads B");
    UM_EQ(um_write(hb.w, 100U, 100U, SEED_B + 5), UFSD_RC_OK, "FWRITE on B");
    UM_OK(um_entry_is(hb.d, "in_b"), "the open directory of B lists B");
    UM_OK(nm_file_is(ufs, "in_b", 100U, SEED_B + 2),
          "the relative path of the session on B reads B");
    other = um_fopen("/b/f", UFSD_OPEN_READ);
    UM_EQ(um_flock(other, UFSD_LOCK_SH | UFSD_LOCK_NB), UFSD_RC_WOULDBLOCK,
          "the lock on B is still held");
    UM_EQ(um_fd(UFSREQ_FCLOSE, hb.r, 0U, 4U), UFSD_RC_OK, "close of the lock holder");
    UM_EQ(g_um_posts, 2, "the lock that waited on B is answered then");
    UM_EQ(g_um_post_rc, UFSD_RC_OK, "... and granted");
    cw_use(CW_C);
    UM_EQ(um_fd(UFSREQ_FCLOSE, wait_b, 0U, 4U), UFSD_RC_OK, "close of the waiter");
    cw_use(CW_B);
    UM_EQ(um_flock(other, UFSD_LOCK_SH | UFSD_LOCK_NB), UFSD_RC_OK,
          "with both closed the file of B can be locked");
    UM_EQ(um_fd(UFSREQ_FCLOSE, other, 0U, 4U), UFSD_RC_OK, "close");
    UM_EQ(um_fd(UFSREQ_FCLOSE, hb.w, 0U, 4U), UFSD_RC_OK, "close, write handle on B");
    UM_EQ(um_fd(UFSREQ_DIRCLOSE, hb.d, 0U, 4U), UFSD_RC_OK, "close, directory on B");
    cw_use(CW_C);
    UM_EQ(um_fd(UFSREQ_FCLOSE, wait_a, 0U, 4U), UFSD_RC_OK, "close of the failed waiter");

    UM_OK(nm_file_is(ufs, "/b/f", UM_SIZE, SEED_B), "/b/f is what it was");
    {
        unsigned char want[200], got[200];
        UFSFILE      *fp = ufs_fopen(ufs, "/b/w", "r");
        unsigned      n  = fp ? ufs_fread(got, 1, sizeof got, fp) : 0U;

        nm_fill(want, sizeof want, SEED_B + 5);
        UM_OK(n == sizeof got && memcmp(got, want, n) == 0,
              "/b/w holds what was written before and after");
        if (fp) ufs_fclose(&fp);
    }
    UM_OK(nm_file_is(ufs, "/f", UM_SIZE, SEED_ROOT), "/f is what it was");
    if (remount)
        UM_OK(nm_file_is(ufs, "/c/f", UM_SIZE, SEED_C)
              && nm_file_is(ufs, "/c/w", UM_SIZE, SEED_C + 1), "C is what it was");

    um_flush();
    check_clean(UM_ROOT, tag);
    check_clean(UM_B, tag);
    if (remount) check_clean(UM_C, tag);
    ufsfree(&ufs);
}

/* The other way round: UNMOUNT of B, the higher slot, leaves A and the root
** alone. */
static void
um_case_b(void)
{
    const char *tag = "UNMOUNT of B";
    UM_HANDLES  ha, hr;
    UFS        *ufs = um_start();
    char        msg[200];
    int         hb;
    int         rc;

    UM_OK(ufs != NULL, "setup");
    if (ufs == NULL) return;
    UM_EQ(ufs_chgdir(ufs, "/a/d"), UFSD_RC_OK, "chdir to A");
    um_hold(&ha, "/a", SEED_A, "holder on A");
    cw_use(CW_B);
    UM_EQ(ufs_chgdir(ufs, "/d"), UFSD_RC_OK, "chdir to the root");
    um_hold(&hr, "", SEED_ROOT, "holder on the root");
    hb = um_fopen("/b/f", UFSD_OPEN_READ);

    um_unmount(2U);

    um_read_is(hb, 0U, 100U, SEED_B, &rc);
    UM_EQ(rc, UFSD_RC_IO, "the handle on B fails");
    UM_OK(um_read_is(hr.r, 100U, 100U, SEED_ROOT, &rc), "the root handle reads on");
    UM_OK(um_entry_is(hr.d, "in_root"), "the root directory handle reads on");
    UM_OK(nm_file_is(ufs, "in_root", 100U, SEED_ROOT + 2),
          "the relative path on the root works");
    cw_use(CW_A);
    UM_OK(um_read_is(ha.r, 100U, 100U, SEED_A, &rc), "the handle on A reads on");
    UM_EQ(um_write(ha.w, 100U, 100U, SEED_A + 5), UFSD_RC_OK, "and writes");
    UM_OK(um_entry_is(ha.d, "in_a"), "the directory handle on A reads on");
    UM_OK(nm_file_is(ufs, "in_a", 100U, SEED_A + 2),
          "the relative path on A works");
    um_flush();
    check_clean(UM_ROOT, tag);
    check_clean(UM_A, tag);
    ufsfree(&ufs);
}

#undef UM_EQ
#undef UM_OK

static void
test_unmount(void)
{
    printf("\n--- UNMOUNT of one filesystem (ufsd#400) ---\n");
    um_case_a(0);
    um_case_a(1);
    um_case_b();
    ufsd_flk_destroy(g_stc.flk);
    g_stc.flk = NULL;
}

/* ============================================================
** P UFSD and UNMOUNT release a removed file that is still open (ufsd#589)
**
** ufsd#ini.c is not built on the host: rm_close() is the call it makes for a
** disk written read/write, at UNMOUNT and at the stop.
** ============================================================ */

#define RM_SIZE (20U * BSZ)         /* past the 12 direct blocks */

/* The free counts of a volume, as STATFS reports them. */
typedef struct rm_free { unsigned blocks, inodes; } RM_FREE;

static int
rm_close(unsigned slot)
{
    return ufsd_nam_disk_close(&g_anchor, (int)slot, g_stc.disks[slot]);
}

static RM_FREE
rm_free_of(const UFSD_DISK *d)
{
    UFSD_FSSTAT st;
    RM_FREE     f;

    ufsd_fs_stat(d, &st);
    f.blocks = (unsigned)st.bfree;
    f.inodes = (unsigned)st.ifree;
    return f;
}

/* The stop, as ufsd_ufs_term(stc, abend) does it; rc[] gets the answer for
** each slot. */
static void
rm_stop(int abend, int *rc)
{
    for (unsigned i = 0; i < g_stc.ndisks; i++) {
        UFSD_DISK *d = g_stc.disks[i];

        rc[i] = abend ? ufsd_fs_abort(d, 0) : rm_close(i);
        (void)ufsd_bc_detach(&g_stc, d);
        (void)ufsd_cg_detach(&g_stc, d);
        ufsd_f2_umount(d);
        g_stc.disks[i] = NULL;
    }
    g_stc.ndisks = 0;
}

/* The image of volume v mounted again, as after a restart: the free counts
** and whether it says clean, and the inodes left without a name. */
static int
rm_restart(int v, RM_FREE *f, unsigned *unnamed)
{
    UFSD_DISK *d = &g_disk[v];
    AUDIT      a;
    int        clean;

    d->flags         = UFSD_DISK_OPEN | (v == UM_ROOT ? UFSD_DISK_ROOT : 0U);
    d->no_clean_mark = 0U;
    if (ufsd_fs_mount(d) != UFSD_RC_OK) return -1;
    *f    = rm_free_of(d);
    clean = (int)d->f2->clean;
    audit(v, &a);
    *unnamed = a.open_unnamed;
    ufsd_f2_umount(d);
    return clean;
}

/* What is open when the server stops or the filesystem is unmounted: /a/g
** with three handles of three sessions, /a/h with one, /g on the root with
** one; all three removed.  /a/w keeps its name and is open for writing.
** before[] gets the free counts before the files to be removed existed. */
typedef struct rm_open {
    int      g1, g2, g3, h, w, r;
    unsigned wino, hino;            /* the inodes of /a/w and /a/h */
} RM_OPEN;

/* /a/w still has its name and holds the 100 bytes written to it. */
static void
rm_named_file_is_there(unsigned ino, const char *tag)
{
    UFSD_DISK    *d = &g_disk[UM_A];
    UFSD_DINODE   dino;
    unsigned char buf[BSZ], want[UM_SIZE];
    char          msg[120];

    d->flags = UFSD_DISK_OPEN;
    nm_fill(want, sizeof want, SEED_A + 7);
    snprintf(msg, sizeof msg, "%s: /a/w keeps its name and what was written", tag);
    CHECK(ufsd_fs_mount(d) == UFSD_RC_OK
          && ufsd_fs_ino_read(d, ino, &dino) == UFSD_RC_OK
          && dino.nlink == 1U && dino.filesize == 100U
          && ufsd_f2_data_read(d, dino.addr[0], buf) == UFSD_RC_OK
          && memcmp(buf, want, 100U) == 0, msg);
    ufsd_f2_umount(d);
}

static UFS *
rm_setup(RM_OPEN *o, RM_FREE *before)
{
    UFS *ufs = um_start();
    int  ok;

    CHECK(ufs != NULL, "rm: setup");
    if (ufs == NULL) return NULL;
    cw_use(CW_C);
    o->w = um_fopen("/a/w", UFSD_OPEN_WRITE);      /* cuts it to nothing */
    CHECK(o->w >= 0 && um_write(o->w, 0U, 100U, SEED_A + 7) == UFSD_RC_OK,
          "rm: /a/w open and written");
    um_flush();
    before[UM_ROOT] = rm_free_of(g_stc.disks[0]);
    before[UM_A]    = rm_free_of(g_stc.disks[1]);
    before[UM_B]    = rm_free_of(g_stc.disks[2]);

    ok = nm_put_file(ufs, "/a/g", RM_SIZE, 51) && nm_put_file(ufs, "/a/h", RM_SIZE, 52)
         && nm_put_file(ufs, "/g", RM_SIZE, 53);
    o->wino = nm_ino_of(ufs, "/a/w");
    o->hino = nm_ino_of(ufs, "/a/h");
    cw_use(CW_A);
    /* /a/h before /a/g in the file table: the file with three handles is not
    ** the first one the close reads */
    o->h  = um_fopen("/a/h", UFSD_OPEN_READ);
    o->g1 = um_fopen("/a/g", UFSD_OPEN_READ);
    o->r  = um_fopen("/g", UFSD_OPEN_READ);
    cw_use(CW_B);
    o->g2 = um_fopen("/a/g", UFSD_OPEN_READ);
    cw_use(CW_C);
    o->g3 = um_fopen("/a/g", UFSD_OPEN_READ);
    ok = ok && o->g1 >= 0 && o->g2 >= 0 && o->g3 >= 0 && o->h >= 0
         && o->r >= 0
         && ufs_remove(ufs, "/a/g") == UFSD_RC_OK
         && ufs_remove(ufs, "/a/h") == UFSD_RC_OK
         && ufs_remove(ufs, "/g") == UFSD_RC_OK;
    cw_use(CW_A);
    CHECK(ok, "rm: three files open and removed");
    um_flush();
    CHECK(rm_free_of(g_stc.disks[1]).inodes == before[UM_A].inodes - 2U
          && rm_free_of(g_stc.disks[0]).inodes == before[UM_ROOT].inodes - 1U,
          "rm: the removed files are still allocated");
    return ufs;
}

#define RM_SAME(v, got, tag) \
    do { \
        CHECK_EQ((got).blocks, before[v].blocks, tag ": free blocks as before the file"); \
        CHECK_EQ((got).inodes, before[v].inodes, tag ": free inodes as before the file"); \
    } while (0)

static void
rm_case_stop(void)
{
    RM_OPEN  o;
    RM_FREE  before[3], f;
    unsigned unnamed;
    int      rc[UFSD_MAX_DISKS];
    UFS     *ufs = rm_setup(&o, before);

    if (ufs == NULL) return;
    rm_stop(0, rc);
    CHECK(rc[0] == UFSD_RC_OK && rc[1] == UFSD_RC_OK && rc[2] == UFSD_RC_OK,
          "stop: every disk closes");
    CHECK_EQ(rm_restart(UM_ROOT, &f, &unnamed), 1, "stop: the root says clean");
    CHECK_EQ(unnamed, 0U, "stop: no inode without a name on the root");
    RM_SAME(UM_ROOT, f, "stop, root");
    CHECK_EQ(rm_restart(UM_A, &f, &unnamed), 1, "stop: /a says clean");
    CHECK_EQ(unnamed, 0U, "stop: no inode without a name on /a");
    RM_SAME(UM_A, f, "stop, /a");
    rm_named_file_is_there(o.wino, "stop");
    ufsfree(&ufs);
}

/* The abend path releases nothing, as before. */
static void
rm_case_abend(void)
{
    RM_OPEN  o;
    RM_FREE  before[3], f;
    unsigned unnamed;
    int      rc[UFSD_MAX_DISKS];
    UFS     *ufs = rm_setup(&o, before);

    if (ufs == NULL) return;
    rm_stop(1, rc);
    CHECK_EQ(rm_restart(UM_A, &f, &unnamed), 0, "abend: /a says not clean");
    CHECK_EQ(unnamed, 2U, "abend: the removed files of /a stay allocated");
    CHECK_EQ(f.inodes, before[UM_A].inodes - 2U, "abend: two inodes in use");
    ufsfree(&ufs);
}

static void
rm_case_unmount(void)
{
    RM_OPEN  o;
    RM_FREE  before[3], f;
    unsigned unnamed, inodes_b;
    int      hb, hn, rc;
    UFS     *ufs = rm_setup(&o, before);

    if (ufs == NULL) return;
    /* a removed open file on B, which stays mounted */
    CHECK(nm_put_file(ufs, "/b/g", RM_SIZE, 54), "unmount: /b/g");
    cw_use(CW_B);
    hb = um_fopen("/b/g", UFSD_OPEN_READ);
    CHECK_EQ(ufs_remove(ufs, "/b/g"), UFSD_RC_OK, "unmount: /b/g removed");
    um_flush();
    inodes_b = rm_free_of(g_stc.disks[2]).inodes;
    um_snap();

    CHECK_EQ(rm_close(1U), UFSD_RC_OK, "unmount: close of /a");
    (void)ufsd_bc_detach(&g_stc, g_stc.disks[1]);
    (void)ufsd_cg_detach(&g_stc, g_stc.disks[1]);
    ufsd_f2_umount(g_stc.disks[1]);
    ufsd_disk_remove(&g_anchor, &g_stc, 1U);

    um_flush();
    CHECK(memcmp(g_um_img[2], g_vol[UM_B].img,
                 (size_t)g_vol[UM_B].nrec * BSZ) == 0,
          "unmount: /b is not touched");
    CHECK_EQ(rm_free_of(g_stc.disks[1]).inodes, inodes_b,
             "unmount: the removed file of /b stays allocated");
    CHECK(um_read_is(hb, 0U, 100U, 54, &rc), "unmount: and can be read");

    /* a new open before the old handles are used: no slot of theirs */
    cw_use(CW_A);
    hn = um_fopen("/b/f", UFSD_OPEN_READ);
    CHECK(hn >= 0 && hn != o.g1 && hn != o.r, "unmount: a new open");
    um_read_is(o.g1, 0U, 100U, 51, &rc);
    CHECK_EQ(rc, UFSD_RC_IO, "unmount: the old handle gets I/O error");
    CHECK(um_read_is(hn, 0U, 100U, SEED_B, &rc), "unmount: the new one reads /b/f");
    CHECK_EQ(um_fd(UFSREQ_FCLOSE, o.g1, 0U, 4U), UFSD_RC_OK, "unmount: old handle closes");
    CHECK(um_read_is(o.r, 0U, 100U, 53, &rc), "unmount: the removed file of the root reads on");
    CHECK_EQ(um_fd(UFSREQ_FCLOSE, o.r, 0U, 4U), UFSD_RC_OK, "unmount: and its last close");
    CHECK_EQ(um_fd(UFSREQ_FCLOSE, o.h, 0U, 4U), UFSD_RC_OK, "unmount: handle of h closes");
    cw_use(CW_B);
    CHECK_EQ(um_fd(UFSREQ_FCLOSE, o.g2, 0U, 4U), UFSD_RC_OK, "unmount: second handle closes");
    CHECK_EQ(um_fd(UFSREQ_FCLOSE, hb, 0U, 4U), UFSD_RC_OK, "unmount: last close on /b");
    check_clean(UM_ROOT, "unmount of /a, root");
    check_clean(UM_B, "unmount of /a, /b");

    CHECK_EQ(rm_restart(UM_A, &f, &unnamed), 1, "unmount: /a says clean");
    CHECK_EQ(unnamed, 0U, "unmount: no inode without a name on /a");
    RM_SAME(UM_A, f, "unmount, /a");
    rm_named_file_is_there(o.wino, "unmount");
    ufsfree(&ufs);
}

/* One write, or one read, of the close of /a fails.  The close goes on, says
** so, and the disk does not say clean.  A file that was tried once is not
** tried again for another handle: with one handle or three on /a/g, the same
** is left. */
#define RM_TRIES 64U

static void
rm_fail_sweep(int reads)
{
    const char *kind = reads ? "read" : "write";
    unsigned    left[RM_TRIES], total = 0U;

    for (unsigned handles = 1U; handles <= 3U; handles += 2U) {
        unsigned n;

        for (n = 1U; n < RM_TRIES; n++) {
            RM_FREE  before[3], f;
            RM_OPEN  o;
            unsigned unnamed, done;
            int      rc;
            char     msg[120];
            UFS     *ufs = rm_setup(&o, before);

            if (ufs == NULL) return;
            if (handles == 1U) {
                (void)um_fd(UFSREQ_FCLOSE, o.g3, 0U, 4U);
                cw_use(CW_B);
                (void)um_fd(UFSREQ_FCLOSE, o.g2, 0U, 4U);
                cw_use(CW_A);
                um_flush();
            }
            if (reads) {
                g_reads    = 0U;
                g_rfail_at = n;
            } else {
                g_fail_once = 1;
                arm_crash(n);
            }
            rc          = rm_close(1U);
            done        = reads ? g_reads : g_writes;
            g_rfail_at  = 0U;
            g_fail_at   = 0U;
            g_fail_once = 0;

            (void)ufsd_bc_detach(&g_stc, g_stc.disks[1]);
            (void)ufsd_cg_detach(&g_stc, g_stc.disks[1]);
            ufsd_f2_umount(g_stc.disks[1]);
            ufsd_disk_remove(&g_anchor, &g_stc, 1U);

            if (done < n) {                 /* past the last one */
                ufsfree(&ufs);
                break;
            }
            snprintf(msg, sizeof msg, "%s %u, %u handle(s): the close says so",
                     kind, n, handles);
            CHECK(rc != UFSD_RC_OK, msg);
            snprintf(msg, sizeof msg, "%s %u, %u handle(s): not clean",
                     kind, n, handles);
            CHECK_EQ(rm_restart(UM_A, &f, &unnamed), 0, msg);
            if (handles == 1U) {
                left[n] = unnamed;
            } else {
                snprintf(msg, sizeof msg, "%s %u: more handles, the same is left",
                         kind, n);
                CHECK_EQ(unnamed, left[n], msg);
            }
            ufsfree(&ufs);
        }
        CHECK(n > 1U && n < RM_TRIES, "errors: every one of the close was tried");
        if (handles == 1U) total = n;
        else CHECK_EQ(n, total, "errors: more handles, no more writes or reads");
    }
}

/* A removed file with a block pointer that names no block: the inode and the
** other blocks are freed (#481), the close goes through, and the disk does not
** say clean although every write went through. */
static void
rm_case_damaged(void)
{
    RM_OPEN     o;
    RM_FREE     before[3], f;
    UFSD_DINODE dino;
    unsigned    unnamed;
    UFS        *ufs = rm_setup(&o, before);

    if (ufs == NULL) return;
    CHECK_EQ(ufsd_fs_ino_read(g_stc.disks[1], o.hino, &dino), UFSD_RC_OK,
             "damaged: inode of the removed /a/h");
    dino.addr[0] = 0x7FFFFF00U;
    CHECK_EQ(ufsd_fs_ino_write(g_stc.disks[1], o.hino, &dino), UFSD_RC_OK,
             "damaged: a pointer that names no block");
    um_flush();

    CHECK_EQ(rm_close(1U), UFSD_FS_NOTCLEAN, "damaged: the close says not clean");
    (void)ufsd_bc_detach(&g_stc, g_stc.disks[1]);
    (void)ufsd_cg_detach(&g_stc, g_stc.disks[1]);
    ufsd_f2_umount(g_stc.disks[1]);
    ufsd_disk_remove(&g_anchor, &g_stc, 1U);

    CHECK_EQ(rm_restart(UM_A, &f, &unnamed), 0, "damaged: /a does not say clean");
    CHECK_EQ(unnamed, 0U, "damaged: the inode goes all the same");
    ufsfree(&ufs);
}

static void
test_removed_open_at_close(void)
{
    printf("\n--- a removed open file at the stop and at UNMOUNT (ufsd#589) ---\n");
    rm_case_stop();
    rm_case_abend();
    rm_case_unmount();
    rm_fail_sweep(0);
    rm_fail_sweep(1);
    rm_case_damaged();
    ufsd_flk_destroy(g_stc.flk);
    g_stc.flk = NULL;
}

/* ============================================================
** Directory-relative calls (ufsd#645): ufs_ldiropen, ufs_diropenat,
** ufs_removeat, ufs_rmdirat
**
** Every test has a fixed order of calls: a rename, a removal or an UNMOUNT
** sits between the open of a handle and its use.
** ============================================================ */

static int
at_exists(UFS *ufs, const char *path)
{
    UFSDLIST st;

    return ufs_lstat(ufs, path, &st) == UFSD_RC_OK;
}

/* Does the listing of the handle hold `name`?  Reads it from the start. */
static int
at_lists(UFSDDESC *d, const char *name)
{
    const UFSDLIST *e;

    if (d == NULL) return 0;
    d->cur = 0;
    while ((e = ufs_dirread(d)) != NULL)
        if (strcmp(e->name, name) == 0) return 1;
    return 0;
}

/* The three calls on `name`: each has to answer `want` (diropenat by NULL and
** ufs_last_rc). */
static void
at_all_answer(UFS *ufs, const UFSDDESC *dir, const char *name, int want,
              const char *what)
{
    char msg[160];

    snprintf(msg, sizeof msg, "%s: diropenat opens nothing", what);
    CHECK(ufs_diropenat(ufs, dir, name) == NULL, msg);
    snprintf(msg, sizeof msg, "%s: diropenat", what);
    CHECK_EQ(ufs_last_rc(ufs), want, msg);
    snprintf(msg, sizeof msg, "%s: removeat", what);
    CHECK_EQ(ufs_removeat(ufs, dir, name), want, msg);
    snprintf(msg, sizeof msg, "%s: rmdirat", what);
    CHECK_EQ(ufs_rmdirat(ufs, dir, name), want, msg);
}

/* The same three requests built by hand, as a client without libufs could
** send them: [0] the fd, then `len` bytes of name. */
static void
at_server_answers(unsigned fd, const char *name, unsigned len, int want,
                  const char *what)
{
    static const unsigned func[3] = {
        UFSREQ_DIROPENAT, UFSREQ_REMOVEAT, UFSREQ_RMDIRAT
    };
    char     data[UFSREQ_MAX_INLINE];
    char     resp[UFSREQ_MAX_INLINE];
    char     msg[160];
    unsigned rlen;

    data[0] = (char)fd;
    memcpy(data + 1, name, len);
    for (unsigned i = 0; i < 3U; i++) {
        snprintf(msg, sizeof msg, "%s: server, request %04X", what, func[i]);
        CHECK_EQ(dh_request(func[i], data, len + 1U, resp, &rlen), want, msg);
    }
}

/* /p/q/d and /v/d hold the same names: a file x and an empty directory s.
** /v holds an x and an s of its own as well. */
static int
at_build(UFS *ufs)
{
    static const char *const dirs[] = {
        "/p", "/p/q", "/p/q/d", "/p/q/d/s", "/v", "/v/s", "/v/d", "/v/d/s"
    };

    for (unsigned i = 0; i < sizeof dirs / sizeof dirs[0]; i++)
        if (ufs_mkdir(ufs, dirs[i]) != UFSD_RC_OK) return 0;
    return nm_put_file(ufs, "/p/q/d/x", 100U, 1)
           && nm_put_file(ufs, "/v/x", 100U, 2)
           && nm_put_file(ufs, "/v/d/x", 100U, 3);
}

/* The opened directory is renamed and a link to another one takes its
** name. */
static void
test_at_renamed(void)
{
    UFS      *ufs = start(0);
    UFSDDESC *q, *d, *old;

    CHECK(ufs != NULL && at_build(ufs), "renamed: setup");
    q = ufs_diropen(ufs, "/p/q", NULL);
    d = ufs_ldiropen(ufs, "/p/q/d");
    CHECK(q != NULL && d != NULL, "renamed: handles on /p/q and /p/q/d");
    CHECK(at_lists(d, "x"), "renamed: ldiropen lists the directory");

    CHECK_EQ(ufs_rename(ufs, "/p/q/d", "/p/q/old"), UFSD_RC_OK, "renamed: d");
    CHECK_EQ(ufs_symlink(ufs, "/v", "/p/q/d"), UFSD_RC_OK, "renamed: link");

    CHECK_EQ(ufs_removeat(ufs, d, "x"), UFSD_RC_OK, "renamed: removeat");
    CHECK_EQ(ufs_rmdirat(ufs, d, "s"), UFSD_RC_OK, "renamed: rmdirat");
    CHECK(!at_exists(ufs, "/p/q/old/x"), "renamed: x went from the opened directory");
    CHECK(!at_exists(ufs, "/p/q/old/s"), "renamed: s went from the opened directory");
    CHECK(nm_file_is(ufs, "/v/x", 100U, 2), "renamed: /v/x is as it was");
    CHECK(at_exists(ufs, "/v/s"), "renamed: /v/s is as it was");

    CHECK(ufs_diropenat(ufs, q, "d") == NULL, "renamed: the name is a link now");
    CHECK_EQ(ufs_last_rc(ufs), UFSD_RC_NOTDIR, "renamed: diropenat on it");
    CHECK_EQ(ufs_rmdirat(ufs, q, "d"), UFSD_RC_NOTDIR, "renamed: rmdirat on it");
    CHECK(ufs_ldiropen(ufs, "/p/q/d") == NULL, "renamed: ldiropen does not follow");
    CHECK_EQ(ufs_last_rc(ufs), UFSD_RC_NOTDIR, "renamed: ldiropen on it");
    CHECK(ufs_ldiropen(ufs, "/p/q/d/") == NULL, "renamed: nor with a slash");
    CHECK_EQ(ufs_last_rc(ufs), UFSD_RC_NOTDIR, "renamed: ldiropen on link/");
    old = ufs_ldiropen(ufs, "/p/q/d/.");
    CHECK(at_lists(old, "d"), "renamed: link/. opens what the link leads to");
    ufs_dirclose(&old);
    old = ufs_diropen(ufs, "/p/q/d", NULL);
    CHECK(at_lists(old, "x"), "renamed: diropen follows it to /v");
    ufs_dirclose(&old);
    old = ufs_ldiropen(ufs, "/p/q/d/d");
    CHECK(at_lists(old, "x"), "renamed: a link in the directory part is followed");
    ufs_dirclose(&old);

    CHECK_EQ(ufs_removeat(ufs, q, "d"), UFSD_RC_OK, "renamed: removeat takes the link");
    CHECK(!at_exists(ufs, "/p/q/d"), "renamed: the link is gone");
    CHECK(nm_file_is(ufs, "/v/x", 100U, 2), "renamed: what it led to is not");

    ufs_dirclose(&d);
    ufs_dirclose(&q);
    check_clean(0, "renamed");
    ufsfree(&ufs);
}

/* The same with a directory further up in the path. */
static void
test_at_renamed_above(void)
{
    UFS      *ufs = start(0);
    UFSDDESC *d, *s;

    CHECK(ufs != NULL && at_build(ufs), "above: setup");
    CHECK(nm_put_file(ufs, "/p/q/d/s/y", 100U, 4), "above: /p/q/d/s/y");
    CHECK(nm_put_file(ufs, "/v/d/s/y", 100U, 5), "above: /v/d/s/y");
    d = ufs_diropen(ufs, "/p/q/d", NULL);
    CHECK(d != NULL, "above: handle on /p/q/d");

    CHECK_EQ(ufs_rename(ufs, "/p/q", "/p/old"), UFSD_RC_OK, "above: q");
    CHECK_EQ(ufs_symlink(ufs, "/v", "/p/q"), UFSD_RC_OK, "above: link");
    CHECK(nm_file_is(ufs, "/p/q/d/x", 100U, 3), "above: the path leads to /v now");

    s = ufs_diropenat(ufs, d, "s");
    CHECK(at_lists(s, "y"), "above: diropenat opens the child of the opened one");
    CHECK_EQ(ufs_removeat(ufs, s, "y"), UFSD_RC_OK, "above: removeat in the child");
    ufs_dirclose(&s);
    CHECK_EQ(ufs_rmdirat(ufs, d, "s"), UFSD_RC_OK, "above: rmdirat");
    CHECK_EQ(ufs_removeat(ufs, d, "x"), UFSD_RC_OK, "above: removeat");
    CHECK(!at_exists(ufs, "/p/old/d/x"), "above: x went from the opened directory");
    CHECK(!at_exists(ufs, "/p/old/d/s"), "above: s too");
    CHECK(nm_file_is(ufs, "/v/d/x", 100U, 3), "above: /v/d/x is as it was");
    CHECK(nm_file_is(ufs, "/v/d/s/y", 100U, 5), "above: /v/d/s/y is as it was");

    ufs_dirclose(&d);
    check_clean(0, "above");
    ufsfree(&ufs);
}

/* A filesystem is mounted over the opened directory: the calls stay in the
** directory they were opened on, which the mount now covers. */
static void
test_at_mounted_over(void)
{
    UFS      *ufs = start(0);
    UFSDDESC *q, *d, *s;
    UFSDLIST  st;

    CHECK(ufs != NULL && at_build(ufs), "over: setup");
    CHECK(nm_put_file(ufs, "/p/q/d/s/y", 100U, 4), "over: /p/q/d/s/y");
    q = ufs_diropen(ufs, "/p/q", NULL);
    d = ufs_diropen(ufs, "/p/q/d", NULL);
    CHECK(q != NULL && d != NULL, "over: handles on /p/q and /p/q/d");

    CHECK_EQ(ufs_stat(ufs, "/p/q", &st), UFSD_RC_OK, "over: inode of /p/q");
    format_vol(1, NREC1, "/p/q/d");
    CHECK(um_mount(ufs, &g_disk[1], "/p/q/d"), "over: mounted on /p/q/d");
    g_stc.mountpt[1].pino = st.inode_number;

    /* the same names in the mounted filesystem */
    CHECK_EQ(ufs_mkdir(ufs, "/p/q/d/s"), UFSD_RC_OK, "over: mounted s");
    CHECK(nm_put_file(ufs, "/p/q/d/x", 100U, 6), "over: mounted x");
    CHECK(nm_put_file(ufs, "/p/q/d/s/y", 100U, 7), "over: mounted s/y");

    s = ufs_diropenat(ufs, d, "s");
    CHECK(at_lists(s, "y"), "over: diropenat opens the covered s");
    CHECK_EQ(ufs_removeat(ufs, s, "y"), UFSD_RC_OK, "over: removeat in it");
    ufs_dirclose(&s);
    CHECK_EQ(ufs_rmdirat(ufs, d, "s"), UFSD_RC_OK, "over: rmdirat");
    CHECK_EQ(ufs_removeat(ufs, d, "x"), UFSD_RC_OK, "over: removeat");
    CHECK_EQ(ufs_rmdirat(ufs, q, "d"), UFSD_RC_INVALID,
             "over: the covered directory is a mount point to its parent");

    CHECK(nm_file_is(ufs, "/p/q/d/x", 100U, 6), "over: mounted x is as it was");
    CHECK(nm_file_is(ufs, "/p/q/d/s/y", 100U, 7), "over: mounted s/y is as it was");
    check_clean(1, "over: the mounted filesystem");

    um_unmount(1U);
    CHECK(!at_exists(ufs, "/p/q/d/x"), "over: x went from the covered directory");
    CHECK(!at_exists(ufs, "/p/q/d/s"), "over: s too");
    CHECK(at_exists(ufs, "/p/q/d"), "over: the directory itself is there");

    ufs_dirclose(&d);
    ufs_dirclose(&q);
    check_clean(0, "over");
    ufsfree(&ufs);
}

/* What the name may be, and what kind of entry each call takes. */
static void
test_at_names(void)
{
    UFS      *ufs = start(0);
    UFSDDESC *d, *s;
    UFSDDESC  other;
    UFS       second;
    UFSFILE  *fp;
    char      name[UFS_FNAME_MAX + 2];
    char      resp[UFSREQ_MAX_INLINE];
    unsigned  rlen, fd;

    CHECK(ufs != NULL && at_build(ufs), "names: setup");
    d = ufs_diropen(ufs, "/p/q/d", NULL);
    CHECK(d != NULL, "names: handle");

    at_all_answer(ufs, d, "", UFSD_RC_INVALID, "names: empty");
    at_all_answer(ufs, d, ".", UFSD_RC_INVALID, "names: dot");
    at_all_answer(ufs, d, "..", UFSD_RC_INVALID, "names: dot dot");
    at_all_answer(ufs, d, "s/", UFSD_RC_INVALID, "names: trailing slash");
    at_all_answer(ufs, d, "/x", UFSD_RC_INVALID, "names: absolute");
    at_all_answer(ufs, d, "s/y", UFSD_RC_INVALID, "names: two entries");
    at_server_answers(d->rec, "", 0U, UFSD_RC_INVALID, "names: empty");
    at_server_answers(d->rec, ".", 1U, UFSD_RC_INVALID, "names: dot");
    at_server_answers(d->rec, "..", 2U, UFSD_RC_INVALID, "names: dot dot");
    at_server_answers(d->rec, "/x", 2U, UFSD_RC_INVALID, "names: slash");
    at_server_answers(d->rec, "../x", 4U, UFSD_RC_INVALID, "names: path");
    at_server_answers(d->rec, "x\0y", 3U, UFSD_RC_INVALID, "names: NUL inside");
    at_server_answers(d->rec, "x\0", 2U, UFSD_RC_INVALID, "names: NUL at the end");
    CHECK_EQ(dh_request(UFSREQ_REMOVEAT, "", 0U, resp, &rlen), UFSD_RC_INVALID,
             "names: server, no data at all");
    CHECK(at_exists(ufs, "/p/q/d/x") && at_exists(ufs, "/p/q/d/s"),
          "names: nothing was removed");

    at_all_answer(ufs, d, "none", UFSD_RC_NOFILE, "names: no such entry");
    CHECK_EQ(ufs_removeat(ufs, d, "s"), UFSD_RC_ISDIR, "kind: removeat a directory");
    CHECK_EQ(ufs_rmdirat(ufs, d, "x"), UFSD_RC_NOTDIR, "kind: rmdirat a file");
    CHECK(ufs_diropenat(ufs, d, "x") == NULL, "kind: diropenat a file");
    CHECK_EQ(ufs_last_rc(ufs), UFSD_RC_NOTDIR, "kind: diropenat a file, rc");
    CHECK(nm_put_file(ufs, "/p/q/d/s/y", 10U, 1), "kind: s/y");
    CHECK_EQ(ufs_rmdirat(ufs, d, "s"), UFSD_RC_NOTEMPTY, "kind: rmdirat, not empty");

    /* The handle must be a directory of this session. */
    fp = ufs_fopen(ufs, "/p/q/d/x", "r");
    CHECK(fp != NULL, "handle: a file is open");
    at_server_answers((unsigned)fp->fd, "x", 1U, UFSD_RC_BADFD, "handle: a file's fd");
    ufs_fclose(&fp);
    at_server_answers(UFSD_MAX_FD, "x", 1U, UFSD_RC_BADFD, "handle: fd 64");
    at_server_answers(255U, "x", 1U, UFSD_RC_BADFD, "handle: fd 255");
    s  = ufs_diropen(ufs, "/p", NULL);
    fd = s != NULL ? s->rec : 0U;
    ufs_dirclose(&s);
    at_server_answers(fd, "x", 1U, UFSD_RC_BADFD, "handle: a closed fd");
    second = *ufs;
    second.token ^= 0x100U;
    at_all_answer(&second, d, "x", UFSD_RC_BADFD, "handle: of another session");
    other = *d;
    memset(other.eye, 0, sizeof other.eye);
    at_all_answer(ufs, &other, "x", UFSD_RC_INVALID, "handle: not a handle");
    at_all_answer(ufs, NULL, "x", UFSD_RC_INVALID, "handle: NULL");
    at_all_answer(ufs, d, NULL, UFSD_RC_INVALID, "name: NULL");
    CHECK(at_exists(ufs, "/p/q/d/x"), "handle: nothing was removed");

    /* A name of 255 characters, which no absolute path can carry. */
    memset(name, 'n', UFS_FNAME_MAX);
    name[UFS_FNAME_MAX] = '\0';
    CHECK_EQ(ufs_chgdir(ufs, "/p/q/d"), UFSD_RC_OK, "255: chgdir");
    CHECK(nm_put_file(ufs, name, 10U, 7), "255: a file");
    CHECK_EQ(ufs_removeat(ufs, d, name), UFSD_RC_OK, "255: removeat");
    CHECK(!at_exists(ufs, name), "255: the file is gone");
    CHECK_EQ(ufs_mkdir(ufs, name), UFSD_RC_OK, "255: a directory");
    s = ufs_diropenat(ufs, d, name);
    CHECK(at_lists(s, ".."), "255: diropenat");
    ufs_dirclose(&s);
    CHECK_EQ(ufs_rmdirat(ufs, d, name), UFSD_RC_OK, "255: rmdirat");
    CHECK(!at_exists(ufs, name), "255: the directory is gone");
    memset(name, 'n', UFS_FNAME_MAX + 1);
    name[UFS_FNAME_MAX + 1] = '\0';
    at_all_answer(ufs, d, name, UFSD_RC_NAMETOOLONG, "256 characters");

    CHECK_EQ(ufs_chgdir(ufs, "/"), UFSD_RC_OK, "names: back to /");
    ufs_dirclose(&d);
    check_clean(0, "names");
    ufsfree(&ufs);
}

/* Search and write right, the sticky bit, a read-only and an owned mount.
** The handle is opened first: what counts is what holds at the call. */
static void
test_at_rights(void)
{
    UFS      *ufs = start(0);
    UFSDDESC *d, *s;

    CHECK(ufs != NULL && at_build(ufs), "rights: setup");
    CHECK_EQ(ufs_mkdir(ufs, "/p/q/d/closed"), UFSD_RC_OK, "rights: closed");
    CHECK_EQ(ufs_chmod(ufs, "/p/q/d/closed", 0700), UFSD_RC_OK, "rights: 0700");
    d = ufs_diropen(ufs, "/p/q/d", NULL);
    CHECK(d != NULL, "rights: handle, as uid 0");

    g_sess.uid = 100U;
    g_sess.gid = 100U;

    /* 0755, owned by root: search and read, no write */
    s = ufs_diropenat(ufs, d, "s");
    CHECK(s != NULL, "rights: diropenat needs no write right");
    ufs_dirclose(&s);
    CHECK_EQ(ufs_removeat(ufs, d, "x"), UFSD_RC_EACCES, "rights: removeat, no w");
    CHECK_EQ(ufs_rmdirat(ufs, d, "s"), UFSD_RC_EACCES, "rights: rmdirat, no w");
    CHECK(ufs_diropenat(ufs, d, "closed") == NULL, "rights: no r on the entry");
    CHECK_EQ(ufs_last_rc(ufs), UFSD_RC_EACCES, "rights: diropenat, no r");

    g_sess.uid = 0U;
    CHECK_EQ(ufs_chmod(ufs, "/p/q/d", 0700), UFSD_RC_OK, "rights: d 0700");
    g_sess.uid = 100U;
    at_all_answer(ufs, d, "x", UFSD_RC_EACCES, "rights: no search on the handle");

    g_sess.uid = 0U;
    CHECK_EQ(ufs_chmod(ufs, "/p/q/d", 01777), UFSD_RC_OK, "rights: d 1777");
    g_sess.uid = 100U;
    CHECK_EQ(ufs_removeat(ufs, d, "x"), UFSD_RC_PERM, "sticky: removeat");
    CHECK_EQ(ufs_rmdirat(ufs, d, "s"), UFSD_RC_PERM, "sticky: rmdirat");

    g_sess.uid = 0U;
    g_sess.gid = 0U;
    g_disk[0].mount_mode = UFSD_MOUNT_RO;
    CHECK_EQ(ufs_removeat(ufs, d, "x"), UFSD_RC_ROFS, "read-only: removeat");
    CHECK_EQ(ufs_rmdirat(ufs, d, "s"), UFSD_RC_ROFS, "read-only: rmdirat");
    s = ufs_diropenat(ufs, d, "s");
    CHECK(s != NULL, "read-only: diropenat");
    ufs_dirclose(&s);
    g_disk[0].mount_mode = UFSD_MOUNT_RW;

    strcpy(g_disk[0].mount_owner, "ALICE");
    CHECK_EQ(ufs_removeat(ufs, d, "x"), UFSD_RC_EACCES, "owner: removeat");
    CHECK_EQ(ufs_rmdirat(ufs, d, "s"), UFSD_RC_EACCES, "owner: rmdirat");
    g_disk[0].mount_owner[0] = '\0';

    CHECK(at_exists(ufs, "/p/q/d/x") && at_exists(ufs, "/p/q/d/s"),
          "rights: nothing was removed");
    ufs_dirclose(&d);
    check_clean(0, "rights");
    ufsfree(&ufs);
}

/* Mount points, a directory that is removed, a filesystem that is
** unmounted. */
static void
test_at_gone(void)
{
    UFS      *ufs = start(1);
    UFSDDESC *root, *d, *md;

    CHECK(ufs != NULL, "gone: session and /m");
    CHECK(nm_put_file(ufs, "/m/keep", 100U, 1), "gone: /m/keep");
    root = ufs_diropen(ufs, "/", NULL);
    CHECK(root != NULL, "mount: handle on /");

    CHECK(ufs_diropenat(ufs, root, "m") == NULL, "mount: diropenat does not cross");
    CHECK_EQ(ufs_last_rc(ufs), UFSD_RC_XDEV, "mount: diropenat");
    CHECK_EQ(ufs_rmdirat(ufs, root, "m"), UFSD_RC_INVALID, "mount: rmdirat");
    CHECK_EQ(ufs_removeat(ufs, root, "m"), UFSD_RC_ISDIR, "mount: removeat");
    CHECK(nm_file_is(ufs, "/m/keep", 100U, 1), "mount: what is mounted is there");
    md = ufs_ldiropen(ufs, "/m");
    CHECK(at_lists(md, "keep"), "mount: ldiropen opens the mounted root");
    ufs_dirclose(&md);

    /* removed directory: its inode is soon another directory */
    CHECK_EQ(ufs_mkdir(ufs, "/d"), UFSD_RC_OK, "removed: /d");
    d = ufs_diropen(ufs, "/d", NULL);
    CHECK(d != NULL, "removed: handle");
    CHECK_EQ(ufs_rmdirat(ufs, root, "d"), UFSD_RC_OK, "removed: rmdirat of it");
    CHECK_EQ(ufs_mkdir(ufs, "/e"), UFSD_RC_OK, "removed: /e");
    CHECK(nm_put_file(ufs, "/e/x", 100U, 2), "removed: /e/x");
    at_all_answer(ufs, d, "x", UFSD_RC_NOFILE, "removed");
    CHECK(nm_file_is(ufs, "/e/x", 100U, 2), "removed: the new directory is untouched");
    ufs_dirclose(&d);

    /* unmounted filesystem */
    CHECK_EQ(ufs_mkdir(ufs, "/m/sub"), UFSD_RC_OK, "unmounted: /m/sub");
    md = ufs_diropen(ufs, "/m", NULL);
    CHECK(md != NULL, "unmounted: handle on /m");
    um_unmount(1U);
    at_all_answer(ufs, md, "keep", UFSD_RC_IO, "unmounted");
    ufs_dirclose(&md);
    CHECK(at_exists(ufs, "/m"), "unmounted: the mount point is still there");

    ufs_dirclose(&root);
    check_clean(0, "gone");
    ufsfree(&ufs);
}

int
main(void)
{
    printf("TSTUFSNM: names and links (#213)\n");
    test_utime();
    test_statfs();
    test_link();
    test_open_survives();
    test_rename();
    test_dir_link_counts();
    test_mkdir_p();
    test_malformed();
    test_symlinks();
    test_removed_directory();
    test_missing_parent();
    test_rmdir_dot();
    test_removed_cwd();
    test_cwd_write_errors();
    test_unmount();
    test_removed_open_at_close();
    test_at_renamed();
    test_at_renamed_above();
    test_at_mounted_over();
    test_at_names();
    test_at_rights();
    test_at_gone();
    return mbt_test_summary("TSTUFSNM");
}
