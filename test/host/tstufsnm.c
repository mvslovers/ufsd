/* TSTUFSNM.C - names and links (#213)
**
** Host-only.  RENAME, LINK, UTIME and STATFS, and an open file that outlives
** its last name.  A client calls libufs; the request goes to the real file
** layer (src/ufsd#fil.c), the naming layer (src/ufsd#nam.c), the directory
** layer (src/ufsd#dir.c), the inode layer (src/ufsd#ino.c) and the
** superblock/allocator (src/ufsd#sbl.c).  Only the two ends are stand-ins:
** iefssreq() below plays the SSI router and ufsd_dispatch's response copying,
** and ufsd_blk_read/write keep up to two volumes in RAM images, so a second
** filesystem can be mounted at /m.  The volumes are formatted the way UFSFMT
** does it, from ufsfmt_geometry().
**
** What it checks, per request: every error code the request can answer
** (ENOENT, EEXIST, EXDEV, ENOTEMPTY, EISDIR, ENOTDIR, EINVAL, EPERM, and the
** read-only and owner refusals), then the result on the volume: names, link
** counts, the ".." entry of a moved directory, the blocks.
**
** The audit() is a small fsck over a volume.  Run after a clean request it
** wants every link count to equal the number of names, no name to point at a
** free inode and every ".." to name the real parent.  Run on a volume frozen
** at the Nth block write of a request (the writes that follow all fail, as
** if the server had stopped) it wants the weaker properties a crash may
** leave -- no name for a free inode, never fewer links than names, the moved
** file still reachable -- for every N.  That is the order of the directory
** updates.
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
#include "ufsfmt.h"
#include "../common/nmutil.h"
#include <ibm/mvs/iefssobh.h>
#include <mvs/subsys.h>

#define TOKEN     1U
#define BLK0      512U          /* block size of the root filesystem   */
#define NBLK0     1500U
#define BLK1      1024U         /* block size of the filesystem on /m  */
#define NBLK1     800U

/* ============================================================
** Volumes: two RAM images behind the block device calls
** ============================================================ */

typedef struct vol {
    unsigned char *img;
    unsigned       nblk;
    unsigned       blk;                 /* block size                  */
} VOL;

static VOL       g_vol[2];
static UFSD_DISK g_disk[2];
static unsigned  g_writes;              /* block writes since arm_crash()    */
static unsigned  g_fail_at;             /* this write and every later one fail */
static unsigned  g_reclaimed;           /* UFSD160I messages                 */

static const VOL *
vol_of(const UFSD_DISK *disk)
{
    return (const VOL *)disk->dcb;
}

int
ufsd_blk_read(UFSD_DISK *disk, unsigned sector, void *buf)
{
    const VOL *v = vol_of(disk);

    if (v == NULL || sector >= v->nblk) return UFSD_RC_IO;
    memcpy(buf, v->img + (size_t)sector * v->blk, v->blk);
    return UFSD_RC_OK;
}

int
ufsd_blk_write(UFSD_DISK *disk, unsigned sector, void *buf)
{
    const VOL *v = vol_of(disk);

    if (v == NULL || sector >= v->nblk) return UFSD_RC_IO;
    g_writes++;
    if (g_fail_at != 0U && g_writes >= g_fail_at) return UFSD_RC_IO;
    memcpy(v->img + (size_t)sector * v->blk, buf, v->blk);
    return UFSD_RC_OK;
}

void
wtof(const char *text, ...)
{
    if (strncmp(text, "UFSD160I", 8) == 0) g_reclaimed++;
}

/* Stand-ins for what the file layer asks of the time library and of the
** global file table; the real table enters supervisor state to start. */
void mtime64(mtime64_t *t) { memset(t, 0, sizeof *t); }
void __64_from_u32(__64 *r, unsigned v) { (void)v; memset(r, 0, sizeof *r); }
void __64_mul_u32(__64 *a, unsigned v, __64 *r) { (void)a; (void)v; (void)r; }
void __64_add_u32(__64 *a, unsigned v, __64 *r) { (void)a; (void)v; (void)r; }

int
ufsd_gft_alloc(UFSD_ANCHOR *anchor, unsigned *out_idx)
{
    unsigned i = 0;

    while (i < anchor->max_gfiles && (anchor->gfiles[i].flags & UFSD_GF_USED))
        i++;
    if (i == anchor->max_gfiles) return UFSD_RC_NOREQ;

    memset(&anchor->gfiles[i], 0, sizeof anchor->gfiles[i]);
    anchor->gfiles[i].flags = UFSD_GF_USED;
    *out_idx = i;
    return UFSD_RC_OK;
}

void
ufsd_gft_release(UFSD_ANCHOR *anchor, unsigned idx)
{
    memset(&anchor->gfiles[idx], 0, sizeof anchor->gfiles[idx]);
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

static UFSD_STC     g_stc;
static UFSD_ANCHOR  g_anchor;
static UFSD_SESSION g_sess;
static UFSD_UFS     g_ufs;
static UFSD_GFILE   g_gfiles[UFSD_MAX_GFILES];

static unsigned char *
sector(int v, unsigned s)
{
    return g_vol[v].img + (size_t)s * g_vol[v].blk;
}

/* The superblock of a volume of this geometry. */
static void
make_super(UFSD_SB *sb, const UFSFMT_GEOM *g)
{
    memset(sb, 0, sizeof *sb);
    sb->datablock_start  = g->datablock_start;
    sb->volume_size      = g->total_blocks;
    sb->total_freeblock  = g->total_freeblock;
    sb->total_freeinode  = g->total_freeinode;
    sb->nfreeblock       = g->nfreeblock;
    sb->nfreeinode       = g->nfreeinode;
    sb->inodes_per_block = g->inodes_per_block;
    sb->blksize_shift    = g->blksize_shift;
    sb->ilist_sector     = UFSFMT_ILIST_SECTOR;
    memcpy(sb->freeblock, g->freeblock, sizeof sb->freeblock);
    memcpy(sb->freeinode, g->freeinode, sizeof sb->freeinode);
}

/* The root directory: inode 2 and its block with "." and "..". */
static void
make_root(int v, const UFSFMT_GEOM *g)
{
    UFSD_DINODE root;
    UFSD_DIRENT ent[2];

    memset(&root, 0, sizeof root);
    root.mode     = (unsigned short)(UFSD_IFDIR | 0755U);
    root.nlink    = 2;
    root.filesize = 2U * UFSFMT_DIRENT_SIZE;
    root.addr[0]  = g->root_block;
    memcpy(sector(v, UFSFMT_ILIST_SECTOR) + UFSFMT_INODE_SIZE, &root,
           sizeof root);

    memset(ent, 0, sizeof ent);
    ent[0].ino = UFSFMT_ROOT_INO;
    strcpy(ent[0].name, ".");
    ent[1].ino = UFSFMT_ROOT_INO;
    strcpy(ent[1].name, "..");
    memcpy(sector(v, g->root_block), ent, sizeof ent);
}

/* A volume formatted as UFSFMT does it, without the V7 chain: every refill of
** the free list is the scan. */
static void
format_vol(int v, unsigned blksize, unsigned nblk, const char *mountpath)
{
    UFSFMT_GEOM g;
    UFSD_SB     sb;
    UFSD_DISK  *d = &g_disk[v];

    free(g_vol[v].img);
    g_vol[v].blk  = blksize;
    g_vol[v].nblk = nblk;
    g_vol[v].img  = (unsigned char *)calloc(nblk, blksize);

    CHECK_EQ(ufsfmt_geometry(&g, nblk, blksize, 20.0), UFSFMT_GEOM_OK,
             "geometry of the test volume");
    memset(sector(v, UFSFMT_ILIST_SECTOR), 0xFF, 2U * UFSFMT_INODE_SIZE);
    make_root(v, &g);
    make_super(&sb, &g);
    memcpy(sector(v, 1U), &sb, sizeof sb);

    memset(d, 0, sizeof *d);
    d->dcb        = &g_vol[v];
    d->blksize    = (unsigned short)blksize;
    d->flags      = UFSD_DISK_OPEN | (v == 0 ? UFSD_DISK_ROOT : 0U);
    d->mount_mode = UFSD_MOUNT_RW;
    strcpy(d->dsn, v == 0 ? "TEST.ROOT" : "TEST.MOUNT");
    strcpy(d->mountpath, mountpath);
    d->sb = sb;
}

/* The server state a session needs: one disk, an empty file table, a cwd. */
static void
reset_server(void)
{
    unsigned i;

    memset(&g_stc, 0, sizeof g_stc);
    g_stc.ndisks   = 1;
    g_stc.disks[0] = &g_disk[0];
    for (i = 0; i < UFSD_MAX_DISKS; i++)
        g_stc.mountpt[i].pdisk = UFSD_MNT_NOPARENT;

    memset(g_gfiles, 0, sizeof g_gfiles);
    memset(&g_anchor, 0, sizeof g_anchor);
    g_anchor.gfiles     = g_gfiles;
    g_anchor.max_gfiles = UFSD_MAX_GFILES;
    g_anchor.server_stc = &g_stc;

    memset(&g_ufs, 0, sizeof g_ufs);
    strcpy(g_ufs.cwd, "/");
    g_ufs.cwd_ino = UFSD_ROOT_INO;

    memset(&g_sess, 0, sizeof g_sess);
    memcpy(g_sess.eye, "UFSDSESS", 8);
    g_sess.token = TOKEN;
    g_sess.flags = UFSD_SESS_ACTIVE;
    g_sess.ufs   = &g_ufs;
    for (i = 0; i < UFSD_MAX_FD; i++)
        g_sess.fd_table[i].gfile_idx = UFSD_FD_UNUSED;

    g_fail_at   = 0;
    g_reclaimed = 0;
}

/* Mount the second filesystem on directory /m of the first. */
static int
mount_second(UFS *ufs)
{
    UFSDLIST st;

    if (ufs_mkdir(ufs, "/m") != UFSD_RC_OK
        || ufs_stat(ufs, "/m", &st) != UFSD_RC_OK)
        return 0;

    format_vol(1, BLK1, NBLK1, "/m");
    g_stc.disks[1]         = &g_disk[1];
    g_stc.ndisks           = 2;
    g_stc.mountpt[1].pdisk = 0;
    g_stc.mountpt[1].ino   = st.inode_number;
    g_stc.mountpt[1].pino  = UFSD_ROOT_INO;
    return 1;
}

/* A session on a fresh root filesystem; with `mount`, the second one is
** mounted on /m. */
static UFS *
start(int mount)
{
    UFS *ufs;

    format_vol(0, BLK0, NBLK0, "/");
    reset_server();

    ufs = ufsnew();
    if (ufs != NULL && mount && !mount_second(ufs)) {
        ufsfree(&ufs);
        return NULL;
    }
    return ufs;
}

/* ============================================================
** The SSI router stand-in: what the router and ufsd_dispatch do with a
** request, minus the key-0 window and the cross-address-space post.
** ============================================================ */

static UFSREQ *
request_from(const UFSSSOB *u)
{
    UFSREQ *req = (UFSREQ *)calloc(1, sizeof *req);

    memcpy(req->eye, "UFSREQ__", 8);
    req->func          = u->func;
    req->session_token = u->token;
    req->data_len      = u->data_len;
    memcpy(req->data, u->data, sizeof req->data);

    /* a 4K transfer travels in a pool buffer on both sides */
    if ((u->func == UFSREQ_FWRITE && u->buf_ptr != NULL)
        || (u->func == UFSREQ_FREAD && u->data_len >= 8U
            && *(const unsigned *)(u->data + 4) > UFSREQ_MAX_INLINE - 4U)) {
        req->buf = (UFSBUF *)calloc(1, sizeof(UFSBUF));
        if (u->func == UFSREQ_FWRITE)
            memcpy(req->buf->data, u->buf_ptr, u->buf_len);
    }
    return req;
}

/* The answer: the response data, and for a 4K FREAD the bytes that the
** server staged on the heap. */
static void
answer_to(UFSSSOB *u, int rc, const char *resp, unsigned rlen)
{
    u->rc       = rc;
    u->data_len = 0;

    if (u->func == UFSREQ_FREAD && rc == UFSD_RC_OK && rlen == 4U) {
        unsigned    got = *(const unsigned *)resp;
        char       *stg = *(char * const *)(resp + 4);

        memcpy(u->data, resp, 4U);
        u->data_len = 4U;
        if (stg != NULL && got > 0 && u->buf_ptr != NULL)
            memcpy(u->buf_ptr, stg, got);
        free(stg);
    } else if (rlen > 0) {
        u->data_len = rlen;
        memcpy(u->data, resp, rlen);
    }
}

static int
serve(UFSSSOB *u)
{
    UFSREQ  *req;
    char     resp[UFSREQ_MAX_INLINE];
    unsigned rlen = 0;
    int      rc;

    if (u->func == UFSREQ_SESS_OPEN) {
        memcpy(u->data, &(unsigned){ TOKEN }, sizeof(unsigned));
        u->data_len = (unsigned)sizeof(unsigned);
        u->rc       = UFSD_RC_OK;
        return SSRTOK;
    }
    if (u->func == UFSREQ_SESS_CLOSE) {
        u->data_len = 0;
        u->rc       = UFSD_RC_OK;
        return SSRTOK;
    }

    req = request_from(u);
    memset(resp, 0, sizeof resp);
    rc = ufsd_fil_dispatch(&g_anchor, &g_sess, req, resp, &rlen);
    answer_to(u, rc, resp, rlen);

    free(req->buf);
    free(req);
    return SSRTOK;
}

int
iefssreq(SSOB *ssob)
{
    return serve((UFSSSOB *)ssob->SSOBINDV);
}

/* ============================================================
** Reading what is on a volume
** ============================================================ */

/* The inode as it is on volume v now. */
static int
dino_of(int v, unsigned ino, UFSD_DINODE *d)
{
    return ufsd_ino_read(&g_disk[v], ino, d);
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
    unsigned shared;        /* blocks referenced by more than one inode      */
    unsigned cache_used;    /* free-cache blocks an inode references         */
    unsigned cache_twice;   /* free-cache blocks listed twice                */
    unsigned unreferenced;  /* data blocks no inode references               */
} AUDIT;

#define MAXINO 4096U

static void
count_refs(int v, unsigned char *refs, const UFSD_DINODE *d)
{
    unsigned ind[4096U / 4U];
    unsigned i;
    unsigned nblk = g_vol[v].nblk;

    for (i = 0; i < 17U; i++)
        if (d->addr[i] != 0 && d->addr[i] < nblk) refs[d->addr[i]]++;
    if (d->addr[16] == 0 || d->addr[16] >= nblk) return;
    memcpy(ind, sector(v, d->addr[16]), g_vol[v].blk);
    for (i = 0; i < g_vol[v].blk / 4U; i++)
        if (ind[i] != 0 && ind[i] < nblk) refs[ind[i]]++;
}

/* What the directories of a volume say about each inode. */
typedef struct census {
    unsigned names[MAXINO];     /* entries that name the inode             */
    unsigned subdirs[MAXINO];   /* subdirectories a directory holds        */
    unsigned holder[MAXINO];    /* a directory that names the inode        */
    unsigned dotdot[MAXINO];    /* what a directory's ".." says            */
} CENSUS;

static CENSUS g_census;

/* One entry of directory `dir`. */
static void
census_entry(int v, unsigned dir, const UFSD_DIRENT *e, AUDIT *a)
{
    UFSD_DINODE t;

    if (e->ino == 0 || strcmp(e->name, ".") == 0) return;
    if (strcmp(e->name, "..") == 0) {
        g_census.dotdot[dir] = e->ino;
        return;
    }
    if (e->ino >= MAXINO) return;

    if (dino_of(v, e->ino, &t) != UFSD_RC_OK || t.mode == 0) {
        a->dangling++;
        return;
    }
    g_census.names[e->ino]++;
    g_census.holder[e->ino] = dir;
    if ((t.mode & UFSD_IFMT) == UFSD_IFDIR) g_census.subdirs[dir]++;
}

/* The direct blocks of directory `dir` (the test directories stay small). */
static void
census_dir(int v, unsigned dir, const UFSD_DINODE *d, AUDIT *a)
{
    const UFSD_DIRENT *de;
    unsigned           nde = g_vol[v].blk / UFSD_DIRENT_SIZE;
    unsigned           i;
    unsigned           j;

    for (i = 0; i < UFSD_NADDR_DIRECT; i++) {
        if (d->addr[i] == 0) continue;
        de = (const UFSD_DIRENT *)sector(v, d->addr[i]);
        for (j = 0; j < nde; j++) census_entry(v, dir, &de[j], a);
    }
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

/* The blocks: referenced twice, and the free list against the references. */
static void
judge_blocks(int v, const unsigned char *refs, AUDIT *a)
{
    const UFSD_DISK *disk = &g_disk[v];
    unsigned char   *seen = (unsigned char *)calloc(g_vol[v].nblk, 1);
    unsigned         b;
    unsigned         i;

    for (b = disk->sb.datablock_start; b < g_vol[v].nblk; b++) {
        if (refs[b] == 0) a->unreferenced++;
    }
    for (b = 0; b < g_vol[v].nblk; b++) {
        if (refs[b] > 1) a->shared++;
    }
    for (i = 0; i < disk->sb.nfreeblock; i++) {
        b = disk->sb.freeblock[i];
        if (b == 0 || b >= g_vol[v].nblk) continue;
        if (refs[b]) a->cache_used++;
        if (seen[b]++) a->cache_twice++;
    }
    free(seen);
}

static void
audit(int v, AUDIT *a)
{
    const UFSD_DISK *disk = &g_disk[v];
    unsigned         ipb  = disk->sb.inodes_per_block;
    unsigned         nino = (disk->sb.datablock_start - disk->sb.ilist_sector)
                            * ipb;
    unsigned char   *refs = (unsigned char *)calloc(g_vol[v].nblk, 1);
    UFSD_DINODE      d;
    unsigned         ino;

    memset(a, 0, sizeof *a);
    memset(&g_census, 0, sizeof g_census);
    if (nino > MAXINO - 1U) nino = MAXINO - 1U;

    for (ino = 2; ino <= nino; ino++) {
        if (dino_of(v, ino, &d) != UFSD_RC_OK || d.mode == 0) continue;
        count_refs(v, refs, &d);
        if ((d.mode & UFSD_IFMT) == UFSD_IFDIR) census_dir(v, ino, &d, a);
    }
    for (ino = 2; ino <= nino; ino++) {
        if (dino_of(v, ino, &d) == UFSD_RC_OK && d.mode != 0)
            judge_inode(ino, &d, a);
    }
    judge_blocks(v, refs, a);
    free(refs);
}

/* Everything a clean volume has to be. */
static void
check_clean(int v, const char *what)
{
    AUDIT a;
    char  msg[160];

    audit(v, &a);
    snprintf(msg, sizeof msg, "%s: no name points at a free inode", what);
    CHECK_EQ(a.dangling, 0, msg);
    snprintf(msg, sizeof msg, "%s: no inode in use without a name", what);
    CHECK_EQ(a.unlinked, 0, msg);
    snprintf(msg, sizeof msg, "%s: every link count is the number of names", what);
    CHECK_EQ(a.miscount, 0, msg);
    snprintf(msg, sizeof msg, "%s: every .. names its parent", what);
    CHECK_EQ(a.badparent, 0, msg);
    snprintf(msg, sizeof msg, "%s: no block referenced twice", what);
    CHECK_EQ(a.shared, 0, msg);
    snprintf(msg, sizeof msg, "%s: no free-cache block is in use", what);
    CHECK_EQ(a.cache_used, 0, msg);
    snprintf(msg, sizeof msg, "%s: no block in the free cache twice", what);
    CHECK_EQ(a.cache_twice, 0, msg);
}

/* Blocks no inode references: what is free, whatever the superblock says. */
static unsigned
free_blocks(int v)
{
    AUDIT a;

    audit(v, &a);
    return a.unreferenced;
}

/* ============================================================
** UTIME
** ============================================================ */

static void
test_utime(void)
{
    UFS        *ufs = start(1);
    UFSD_DINODE d;
    mtime64_t   a1 = nm_stamp(1), m1 = nm_stamp(2), m2 = nm_stamp(3), now;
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
    CHECK(nm_same8(&st.mtime, &m1), "utime: stat reports the modification time");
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
    unsigned   nino0, nino1;

    printf("\n--- STATFS ---\n");
    CHECK(ufs != NULL, "statfs: session and /m");
    if (!ufs) return;

    CHECK_EQ(ufs_statfs(ufs, "/", &s0), UFSD_RC_OK, "statfs: /");
    nino0 = (g_disk[0].sb.datablock_start - g_disk[0].sb.ilist_sector)
            * g_disk[0].sb.inodes_per_block - 1U;
    CHECK_EQ(s0.bsize, BLK0, "statfs: block size of the root filesystem");
    CHECK_EQ(s0.blocks, g_vol[0].nblk - g_disk[0].sb.datablock_start,
             "statfs: data blocks");
    CHECK_EQ(s0.bfree, g_disk[0].sb.total_freeblock, "statfs: free blocks");
    CHECK_EQ(s0.files, nino0, "statfs: inodes, inode 1 not counted");
    CHECK_EQ(s0.ffree, g_disk[0].sb.total_freeinode, "statfs: free inodes");
    CHECK_EQ(s0.namemax, UFSD_NAME_MAX, "statfs: longest name");
    CHECK_EQ(s0.flags, 0, "statfs: read/write mount");

    CHECK_EQ(ufs_statfs(ufs, "/m", &s1), UFSD_RC_OK, "statfs: the mount point");
    nino1 = (g_disk[1].sb.datablock_start - g_disk[1].sb.ilist_sector)
            * g_disk[1].sb.inodes_per_block - 1U;
    CHECK_EQ(s1.bsize, BLK1, "statfs: the mounted filesystem has its own block size");
    CHECK_EQ(s1.blocks, g_vol[1].nblk - g_disk[1].sb.datablock_start,
             "statfs: data blocks of the mounted filesystem");
    CHECK_EQ(s1.files, nino1, "statfs: inodes of the mounted filesystem");
    CHECK_EQ(s1.bfree, g_disk[1].sb.total_freeblock, "statfs: its free blocks");

    CHECK(nm_put_file(ufs, "/m/g", 3U * BLK1, 1), "statfs: a file on /m");
    CHECK_EQ(ufs_statfs(ufs, "/m/g", &s2), UFSD_RC_OK, "statfs: a file on /m answers for /m");
    CHECK_EQ(s2.bsize, BLK1, "statfs: the file's filesystem is /m's");
    CHECK_EQ(s2.bfree, s1.bfree - 3U, "statfs: three blocks used");
    CHECK_EQ(s2.ffree, s1.ffree - 1U, "statfs: one inode used");
    CHECK_EQ(s2.blocks, s1.blocks, "statfs: the total does not change");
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
** performs the request; `unreachable` is the name that has to be reachable
** in the frozen volume under the old or the new path of the moved thing. */
typedef struct crash_case {
    const char *label;
    void      (*build)(UFS *ufs);
    int       (*op)(UFS *ufs);
    int         allow_leak;     /* the request destroys an inode: a crash may
                                ** leave it without a name (nlink > 0)    */
} CRASH_CASE;

static void
crash_run(const CRASH_CASE *cc)
{
    unsigned total, n;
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
        (void)ufsd_sb_read(&g_disk[0]); /* the superblock the volume holds,
                                        ** not the one in the lost server */
        audit(0, &a);
        bad = a.dangling + a.low + a.shared + a.cache_used + a.cache_twice;
        if (!cc->allow_leak) bad += a.unlinked;
        else if (a.unlinked > 1U) bad += a.unlinked;
        if (bad != 0U) {
            snprintf(msg, sizeof msg,
                     "%s: stopped at write %u of %u: dangling %u, low %u, "
                     "unlinked %u, shared %u", cc->label, n, total,
                     a.dangling, a.low, a.unlinked, a.shared);
            CHECK(bad == 0U, msg);
        }
        ufsfree(&ufs);
    }
    snprintf(msg, sizeof msg,
             "%s: no crash point leaves a name without an inode, fewer links "
             "than names, or an inode with no name", cc->label);
    CHECK(1, msg);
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
                                      op_link, 0 };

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
    ufsd_ino_write(&g_disk[0], ino, &d);
    CHECK_EQ(ufs_link(ufs, "/f", "/more"), UFSD_RC_MLINK, "link: EMLINK at 65535 links");
    CHECK(!nm_exists(ufs, "/more"), "link: and no name was made");
    d.nlink = 1;
    ufsd_ino_write(&g_disk[0], ino, &d);

    g_disk[1].mount_mode = UFSD_MOUNT_RO;
    CHECK_EQ(ufs_link(ufs, "/m/p", "/m/r"), UFSD_RC_ROFS, "link: read-only filesystem");
    CHECK_EQ(ufs_link(ufs, "/m/nofile", "/m/r"), UFSD_RC_NOFILE, "link: ENOENT before the read-only refusal");
    g_disk[1].mount_mode = UFSD_MOUNT_RW;
    strcpy(g_disk[1].mount_owner, "OTHER");
    strcpy(g_sess.owner, "USER");
    CHECK_EQ(ufs_link(ufs, "/m/p", "/m/r"), UFSD_RC_EACCES, "link: mount of another owner");
    g_disk[1].mount_owner[0] = '\0';
    CHECK(!nm_exists(ufs, "/m/r"), "link: nothing made on the refused mount");

    /* a name of 59 characters fits, one of 60 does not */
    {
        char path[80];
        char name59[60];

        memset(name59, 'n', 59);
        name59[59] = '\0';
        snprintf(path, sizeof path, "/%s", name59);
        CHECK_EQ(ufs_link(ufs, "/f", path), UFSD_RC_OK, "link: a name of 59 characters");
        snprintf(path, sizeof path, "/%sx", name59);
        CHECK_EQ(ufs_link(ufs, "/f", path), UFSD_RC_NAMETOOLONG,
                 "link: a name of 60 characters is refused");
        CHECK_EQ(ufs_stat(ufs, "/f", &st), UFSD_RC_OK, "link: /f still there");
        CHECK_EQ(st.nlink, 2, "link: only the 59 character name was added");
    }
    check_clean(0, "link: after the errors");
    ufsfree(&ufs);

    crash_run(&crash);
}

/* ============================================================
** Remove (and rename over) a file that is open
** ============================================================ */

#define BIG  (40U * BLK0)       /* 40 blocks: direct and single indirect */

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
    CHECK(used >= 40U, "open: the file takes its blocks (and an indirect block)");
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
    CHECK(nm_put_file(ufs, "/f", 3U * BLK0, 12), "open: /f written anew");
    CHECK(nm_ino_of(ufs, "/f") != ino, "open: the new file has another inode");
    CHECK(nm_file_is(ufs, "/f", 3U * BLK0, 12), "open: the new file reads as written");
    audit(0, &a);
    CHECK_EQ(a.shared, 0, "open: no block shared with the open file");
    CHECK(nm_read_matches(r, BIG, 11), "open: the open file still reads all it had");

    ufs_fclose(&r);
    audit(0, &a);
    CHECK_EQ(a.open_unnamed, 0, "open: the close frees the inode");
    CHECK_EQ(dino_of(0, ino, &d), UFSD_RC_OK, "open: inode read after the close");
    CHECK_EQ(d.mode, 0, "open: it is cleared on the volume");
    CHECK_EQ(free_blocks(0), free_before - 3U,
             "open: the close frees every block of the old file");
    ufs_remove(ufs, "/f");
    CHECK_EQ(free_blocks(0), free_before, "open: after the close every block is free");
    check_clean(0, "open: after the close");

    /* a rebuild scan finds the same free blocks: none twice, none lost */
    CHECK_EQ(ufsd_sb_rebuild_free(&g_disk[0]), UFSD_RC_OK, "open: rebuild scan");
    check_clean(0, "open: after a rebuild scan");
    CHECK_EQ(free_blocks(0), free_before, "open: the scan agrees");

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

/* The server ended with an unlinked file open: nothing is open at the next
** mount, and the inode and its blocks have to come back. */
static void
test_orphans_reclaimed(void)
{
    UFS        *ufs = start(0);
    UFSFILE    *r;
    unsigned    free_before, i;
    AUDIT       a;
    UFSD_DINODE d;

    printf("\n--- an inode left with no name and no open file ---\n");
    CHECK(ufs != NULL, "reclaim: session");
    if (!ufs) return;

    free_before = free_blocks(0);
    for (i = 0; i < 3U; i++) {
        char path[16];
        snprintf(path, sizeof path, "/f%u", i);
        CHECK(nm_put_file(ufs, path, BIG, 20 + (int)i), "reclaim: file written");
        r = ufs_fopen(ufs, path, "r");
        ufs_remove(ufs, path);
        (void)r;                                /* never closed */
    }
    CHECK(nm_put_file(ufs, "/keep", 3U * BLK0, 30), "reclaim: a file that stays");
    audit(0, &a);
    CHECK_EQ(a.open_unnamed, 3, "reclaim: three unnamed inodes are held");

    /* The server stops: the open file table is gone. */
    memset(g_gfiles, 0, sizeof g_gfiles);
    CHECK_EQ(ufsd_nam_reclaim(&g_disk[0]), UFSD_RC_OK, "reclaim: scan at mount");
    audit(0, &a);
    CHECK_EQ(a.open_unnamed, 0, "reclaim: no unnamed inode is left");
    CHECK_EQ(g_reclaimed, 1, "reclaim: one message");
    CHECK_EQ(free_blocks(0), free_before - 3U, "reclaim: every block but the kept file's is free");
    CHECK(nm_file_is(ufs, "/keep", 3U * BLK0, 30), "reclaim: the file with a name is untouched");
    dino_of(0, nm_ino_of(ufs, "/keep"), &d);
    CHECK_EQ(d.nlink, 1, "reclaim: and keeps its link");
    check_clean(0, "reclaim");

    /* a second scan finds nothing to do and says nothing */
    g_reclaimed = 0;
    CHECK_EQ(ufsd_nam_reclaim(&g_disk[0]), UFSD_RC_OK, "reclaim: second scan");
    CHECK_EQ(g_reclaimed, 0, "reclaim: no message when there is nothing");

    /* a read-only mount never writes */
    g_disk[0].flags |= UFSD_DISK_RDONLY;
    CHECK_EQ(ufsd_nam_reclaim(&g_disk[0]), UFSD_RC_OK, "reclaim: read-only mount");
    g_disk[0].flags &= ~UFSD_DISK_RDONLY;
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
                                   build_rename_file, op_rename_same_dir, 0 };
    static const CRASH_CASE c2 = { "rename file, other directory",
                                   build_rename_file, op_rename_other_dir, 0 };
    static const CRASH_CASE c3 = { "rename file over a file",
                                   build_rename_over_file, op_rename_over_file, 1 };
    static const CRASH_CASE c4 = { "rename directory to another parent",
                                   build_rename_dir, op_rename_dir_across, 0 };
    static const CRASH_CASE c5 = { "rename directory over an empty directory",
                                   build_rename_dir_over, op_rename_dir_across, 1 };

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
    CHECK(nm_put_file(ufs, "/g", 5U * BLK0, 2), "rename: /g, to be replaced");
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
        ufsd_ino_write(&g_disk[0], ino, &d);
        CHECK_EQ(ufs_rmdir(ufs, "/a/t"), UFSD_RC_OK, "dircount: rmdir under an old parent");
        CHECK_EQ(nm_nlink_of(ufs, "/a"), 2, "dircount: never below 2");
    }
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
    mtime64_t   a1 = nm_stamp(1), m1 = nm_stamp(2);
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
    CHECK_EQ(sf.bsize, BLK1, "statfs: it describes the mounted filesystem");
    CHECK_EQ(ufs_statfs(ufs, "/ld", &sf), UFSD_RC_OK, "statfs: a link to a directory");
    CHECK_EQ(sf.bsize, BLK0, "statfs: it describes the root filesystem");

    check_clean(0, "symbolic links");
    check_clean(1, "symbolic links: the mounted filesystem");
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
    test_orphans_reclaimed();
    test_rename();
    test_dir_link_counts();
    test_malformed();
    test_symlinks();
    return mbt_test_summary("TSTUFSNM");
}
