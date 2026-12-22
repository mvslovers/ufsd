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
#include <ibm/mvs/iefssobh.h>
#include <mvs/subsys.h>

#define TOKEN     1U
#define BLK0      512U          /* block size of the root filesystem   */
#define NBLK0     1500U
#define BLK1      1024U         /* block size of the filesystem on /m  */
#define NBLK1     800U

/* ============================================================
** Volumes: block device stand-ins
** ============================================================ */

typedef struct vol {
    unsigned char *img;
    unsigned       nblk;
    unsigned       blk;
} VOL;

static VOL      g_vol[2];
static UFSD_DISK g_disk[2];
static unsigned g_writes;           /* block writes since arm_crash()    */
static unsigned g_fail_at;          /* this write and every later one fail */
static unsigned g_reclaimed;        /* UFSD160I messages                 */

int
ufsd_blk_read(UFSD_DISK *disk, unsigned sector, void *buf)
{
    VOL *v = (VOL *)disk->dcb;

    if (v == NULL || sector >= v->nblk) return UFSD_RC_IO;
    memcpy(buf, v->img + (size_t)sector * v->blk, v->blk);
    return UFSD_RC_OK;
}

int
ufsd_blk_write(UFSD_DISK *disk, unsigned sector, void *buf)
{
    VOL *v = (VOL *)disk->dcb;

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

void mtime64(mtime64_t *t) { memset(t, 0, sizeof *t); }
void __64_from_u32(__64 *r, unsigned v) { (void)v; memset(r, 0, sizeof *r); }
void __64_mul_u32(__64 *a, unsigned v, __64 *r) { (void)a; (void)v; (void)r; }
void __64_add_u32(__64 *a, unsigned v, __64 *r) { (void)a; (void)v; (void)r; }

/* The real ufsd#gft.c enters supervisor state for its init; these two are
** its plain table walk. */
int
ufsd_gft_alloc(UFSD_ANCHOR *anchor, unsigned *out_idx)
{
    unsigned i;

    for (i = 0; i < anchor->max_gfiles; i++) {
        if (!(anchor->gfiles[i].flags & UFSD_GF_USED)) {
            memset(&anchor->gfiles[i], 0, sizeof(UFSD_GFILE));
            anchor->gfiles[i].flags = UFSD_GF_USED;
            *out_idx = i;
            return UFSD_RC_OK;
        }
    }
    return UFSD_RC_NOREQ;
}

void
ufsd_gft_release(UFSD_ANCHOR *anchor, unsigned idx)
{
    memset(&anchor->gfiles[idx], 0, sizeof(UFSD_GFILE));
}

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

/* A volume formatted as UFSFMT does it, without the V7 chain (every refill
** of the free list is the scan). */
static void
format_vol(int v, unsigned blksize, unsigned nblk, const char *mountpath)
{
    UFSFMT_GEOM  g;
    UFSD_DINODE *root;
    UFSD_DIRENT *de;
    UFSD_SB     *sb;
    unsigned     i;
    int          rc;

    free(g_vol[v].img);
    g_vol[v].blk  = blksize;
    g_vol[v].img  = (unsigned char *)calloc(nblk, blksize);
    g_vol[v].nblk = nblk;

    rc = ufsfmt_geometry(&g, nblk, blksize, 20.0);
    CHECK_EQ(rc, UFSFMT_GEOM_OK, "geometry of the test volume");

    memset(sector(v, UFSFMT_ILIST_SECTOR), 0xFF, 2U * UFSFMT_INODE_SIZE);

    root = (UFSD_DINODE *)(sector(v, UFSFMT_ILIST_SECTOR) + UFSFMT_INODE_SIZE);
    memset(root, 0, sizeof *root);
    root->mode     = (unsigned short)(UFSD_IFDIR | 0755U);
    root->nlink    = 2;
    root->filesize = 2U * UFSFMT_DIRENT_SIZE;
    root->addr[0]  = g.root_block;
    de = (UFSD_DIRENT *)sector(v, g.root_block);
    de[0].ino = UFSFMT_ROOT_INO;  strcpy(de[0].name, ".");
    de[1].ino = UFSFMT_ROOT_INO;  strcpy(de[1].name, "..");

    sb = (UFSD_SB *)sector(v, 1U);
    sb->datablock_start  = g.datablock_start;
    sb->volume_size      = g.total_blocks;
    sb->total_freeblock  = g.total_freeblock;
    sb->total_freeinode  = g.total_freeinode;
    sb->nfreeblock       = g.nfreeblock;
    sb->nfreeinode       = g.nfreeinode;
    sb->inodes_per_block = g.inodes_per_block;
    sb->blksize_shift    = g.blksize_shift;
    sb->ilist_sector     = UFSFMT_ILIST_SECTOR;
    for (i = 0; i < UFSFMT_MAX_FREEBLOCK; i++) sb->freeblock[i] = g.freeblock[i];
    for (i = 0; i < UFSFMT_MAX_FREEINODE; i++) sb->freeinode[i] = g.freeinode[i];

    memset(&g_disk[v], 0, sizeof g_disk[v]);
    g_disk[v].dcb        = &g_vol[v];
    g_disk[v].blksize    = (unsigned short)blksize;
    g_disk[v].flags      = UFSD_DISK_OPEN | (v == 0 ? UFSD_DISK_ROOT : 0U);
    g_disk[v].mount_mode = UFSD_MOUNT_RW;
    strcpy(g_disk[v].dsn, v == 0 ? "TEST.ROOT" : "TEST.MOUNT");
    strcpy(g_disk[v].mountpath, mountpath);
    memcpy(&g_disk[v].sb, sb, sizeof *sb);
}

/* A session on a fresh root filesystem; with `mount`, a second filesystem
** (other block size) mounted on the directory /m. */
static UFS *
start(int mount)
{
    UFS     *ufs;
    UFSDLIST st;
    unsigned i;

    format_vol(0, BLK0, NBLK0, "/");

    memset(&g_stc, 0, sizeof g_stc);
    g_stc.ndisks   = 1;
    g_stc.disks[0] = &g_disk[0];
    for (i = 0; i < UFSD_MAX_DISKS; i++) g_stc.mountpt[i].pdisk = UFSD_MNT_NOPARENT;

    memset(g_gfiles, 0, sizeof g_gfiles);
    memset(&g_anchor, 0, sizeof g_anchor);
    g_anchor.gfiles     = g_gfiles;
    g_anchor.max_gfiles = UFSD_MAX_GFILES;
    g_anchor.server_stc = &g_stc;

    memset(&g_ufs, 0, sizeof g_ufs);
    strcpy(g_ufs.cwd, "/");
    g_ufs.cwd_ino  = UFSD_ROOT_INO;
    g_ufs.disk_idx = 0;

    memset(&g_sess, 0, sizeof g_sess);
    memcpy(g_sess.eye, "UFSDSESS", 8);
    g_sess.token = TOKEN;
    g_sess.flags = UFSD_SESS_ACTIVE;
    g_sess.ufs   = &g_ufs;
    for (i = 0; i < UFSD_MAX_FD; i++)
        g_sess.fd_table[i].gfile_idx = UFSD_FD_UNUSED;

    g_fail_at   = 0;
    g_reclaimed = 0;

    ufs = ufsnew();
    if (ufs == NULL) return NULL;

    if (mount) {
        if (ufs_mkdir(ufs, "/m") != UFSD_RC_OK
            || ufs_stat(ufs, "/m", &st) != UFSD_RC_OK) {
            ufsfree(&ufs);
            return NULL;
        }
        format_vol(1, BLK1, NBLK1, "/m");
        g_stc.disks[1]         = &g_disk[1];
        g_stc.ndisks           = 2;
        g_stc.mountpt[1].pdisk = 0;
        g_stc.mountpt[1].ino   = st.inode_number;
        g_stc.mountpt[1].pino  = UFSD_ROOT_INO;
    }
    return ufs;
}

/* ============================================================
** The SSI router stand-in
** ============================================================ */

static int
serve(UFSSSOB *u)
{
    UFSREQ  *req;
    char     resp[UFSREQ_MAX_INLINE];
    unsigned rlen = 0;
    int      rc;

    if (u->func == UFSREQ_SESS_OPEN) {
        *(unsigned *)u->data = TOKEN;
        u->data_len = (unsigned)sizeof(unsigned);
        u->rc       = UFSD_RC_OK;
        return SSRTOK;
    }
    if (u->func == UFSREQ_SESS_CLOSE) {
        u->data_len = 0;
        u->rc       = UFSD_RC_OK;
        return SSRTOK;
    }

    req = (UFSREQ *)calloc(1, sizeof *req);
    memcpy(req->eye, "UFSREQ__", 8);
    req->func          = u->func;
    req->session_token = u->token;
    req->data_len      = u->data_len;
    memcpy(req->data, u->data, sizeof req->data);

    if (u->func == UFSREQ_FWRITE && u->buf_ptr != NULL) {
        req->buf = (UFSBUF *)calloc(1, sizeof(UFSBUF));
        memcpy(req->buf->data, u->buf_ptr, u->buf_len);
    }
    if (u->func == UFSREQ_FREAD && u->data_len >= 8U
        && *(unsigned *)(u->data + 4) > UFSREQ_MAX_INLINE - 4U)
        req->buf = (UFSBUF *)calloc(1, sizeof(UFSBUF));

    memset(resp, 0, sizeof resp);
    rc = UFSD_RC_NOTIMPL;
    switch (u->func) {
    case UFSREQ_RENAME:
    case UFSREQ_LINK:
    case UFSREQ_UTIME:
    case UFSREQ_STATFS:
        /* ufsd_dispatch routes these by function code; ufsd_fil_dispatch
        ** hands them on. */
    default:
        rc = ufsd_fil_dispatch(&g_anchor, &g_sess, req, resp, &rlen);
        break;
    }

    u->rc       = rc;
    u->data_len = 0;
    if (u->func == UFSREQ_FREAD && rc == UFSD_RC_OK && rlen == 4U) {
        unsigned bread = *(unsigned *)resp;
        char    *stg   = *(char **)(resp + 4);

        memcpy(u->data, resp, 4U);
        u->data_len = 4U;
        if (stg != NULL && bread > 0 && u->buf_ptr != NULL)
            memcpy(u->buf_ptr, stg, bread);
        free(stg);
    } else if (rlen > 0) {
        u->data_len = rlen;
        memcpy(u->data, resp, rlen);
    }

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
** Content and small helpers
** ============================================================ */

static void
fill(unsigned char *p, unsigned len, int seed)
{
    unsigned x = (unsigned)(seed * 7919 + 1);
    unsigned k;

    for (k = 0; k < len; k++) {
        x = x * 1103515245U + 12345U;
        p[k] = (unsigned char)(x >> 16);
    }
}

/* Writes nbytes of the stream `seed` to path; 1 when all of it was written. */
static int
put_file(UFS *ufs, const char *path, unsigned nbytes, int seed)
{
    UFSFILE       *fp = ufs_fopen(ufs, path, "w");
    unsigned char *buf = (unsigned char *)malloc(nbytes ? nbytes : 1U);
    int            ok;

    if (fp == NULL) { free(buf); return 0; }
    fill(buf, nbytes, seed);
    ok = ufs_fwrite(buf, 1, nbytes, fp) == nbytes;
    ufs_fclose(&fp);
    free(buf);
    return ok;
}

/* Reads `nbytes` from an open handle and compares them with the stream. */
static int
read_matches(UFSFILE *fp, unsigned nbytes, int seed)
{
    unsigned char *got  = (unsigned char *)malloc(nbytes ? nbytes : 1U);
    unsigned char *want = (unsigned char *)malloc(nbytes ? nbytes : 1U);
    unsigned       n    = ufs_fread(got, 1, nbytes, fp);
    int            same;

    fill(want, nbytes, seed);
    same = n == nbytes && memcmp(got, want, nbytes) == 0;
    free(got);
    free(want);
    return same;
}

static int
file_is(UFS *ufs, const char *path, unsigned nbytes, int seed)
{
    UFSFILE *fp = ufs_fopen(ufs, path, "r");
    int      same;

    if (fp == NULL) return 0;
    same = read_matches(fp, nbytes, seed);
    ufs_fclose(&fp);
    return same;
}

static unsigned
ino_of(UFS *ufs, const char *path)
{
    UFSDLIST st;

    return ufs_stat(ufs, path, &st) == UFSD_RC_OK ? st.inode_number : 0U;
}

static int
nlink_of(UFS *ufs, const char *path)
{
    UFSDLIST st;

    return ufs_stat(ufs, path, &st) == UFSD_RC_OK ? (int)st.nlink : -1;
}

static int
exists(UFS *ufs, const char *path)
{
    UFSDLIST st;

    return ufs_stat(ufs, path, &st) == UFSD_RC_OK;
}

/* The inode as it is on the volume now. */
static int
dino_of(int v, unsigned ino, UFSD_DINODE *d)
{
    return ufsd_ino_read(&g_disk[v], ino, d);
}

/* inode number of the ".." entry of directory `dir` */
static unsigned
dotdot_of(UFS *ufs, const char *dir)
{
    UFSDDESC *dd = ufs_diropen(ufs, dir, "*");
    UFSDLIST *e;
    unsigned  r = 0;

    if (dd == NULL) return 0;
    while ((e = ufs_dirread(dd)) != NULL)
        if (strcmp(e->name, "..") == 0) r = e->inode_number;
    ufs_dirclose(&dd);
    return r;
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

static void
audit(int v, AUDIT *a)
{
    UFSD_DISK     *disk = &g_disk[v];
    unsigned       ipb  = disk->sb.inodes_per_block;
    unsigned       nino = (disk->sb.datablock_start - disk->sb.ilist_sector) * ipb;
    unsigned char *refs = (unsigned char *)calloc(g_vol[v].nblk, 1);
    unsigned char *seen = (unsigned char *)calloc(g_vol[v].nblk, 1);
    static unsigned names[MAXINO];
    static unsigned subdirs[MAXINO];
    static unsigned holder[MAXINO];
    static unsigned dotdot[MAXINO];
    UFSD_DINODE    d, t;
    UFSD_DIRENT   *de;
    unsigned       ino, i, j, b, nde;

    memset(a, 0, sizeof *a);
    memset(names, 0, sizeof names);
    memset(subdirs, 0, sizeof subdirs);
    memset(holder, 0, sizeof holder);
    memset(dotdot, 0, sizeof dotdot);
    if (nino > MAXINO - 1U) nino = MAXINO - 1U;
    nde = g_vol[v].blk / UFSD_DIRENT_SIZE;

    for (ino = 2; ino <= nino; ino++) {
        if (dino_of(v, ino, &d) != UFSD_RC_OK || d.mode == 0) continue;
        count_refs(v, refs, &d);
        if ((d.mode & UFSD_IFMT) != UFSD_IFDIR) continue;
        for (i = 0; i < UFSD_NADDR_DIRECT; i++) {
            if (d.addr[i] == 0) continue;
            de = (UFSD_DIRENT *)sector(v, d.addr[i]);
            for (j = 0; j < nde; j++) {
                if (de[j].ino == 0) continue;
                if (strcmp(de[j].name, ".") == 0) continue;
                if (strcmp(de[j].name, "..") == 0) {
                    dotdot[ino] = de[j].ino;
                    continue;
                }
                if (de[j].ino >= MAXINO) continue;
                if (dino_of(v, de[j].ino, &t) != UFSD_RC_OK || t.mode == 0) {
                    a->dangling++;
                    continue;
                }
                names[de[j].ino]++;
                holder[de[j].ino] = ino;
                if ((t.mode & UFSD_IFMT) == UFSD_IFDIR) subdirs[ino]++;
            }
        }
    }

    for (ino = 2; ino <= nino; ino++) {
        unsigned want;

        if (dino_of(v, ino, &d) != UFSD_RC_OK || d.mode == 0) continue;
        if ((d.mode & UFSD_IFMT) == UFSD_IFDIR) {
            want = 2U + subdirs[ino];
            if (ino != UFSD_ROOT_INO && names[ino] == 0) {
                if (d.nlink == 0) a->open_unnamed++; else a->unlinked++;
                continue;
            }
            if (d.nlink < want) a->low++;
            if (d.nlink != want) a->miscount++;
            if (ino != UFSD_ROOT_INO && dotdot[ino] != holder[ino])
                a->badparent++;
            continue;
        }
        if (names[ino] == 0) {
            if (d.nlink == 0) a->open_unnamed++; else a->unlinked++;
            continue;
        }
        if (d.nlink < names[ino]) a->low++;
        if (d.nlink != names[ino]) a->miscount++;
    }

    for (b = disk->sb.datablock_start; b < g_vol[v].nblk; b++)
        if (refs[b] == 0) a->unreferenced++;
    for (b = 0; b < g_vol[v].nblk; b++)
        if (refs[b] > 1) a->shared++;
    for (i = 0; i < disk->sb.nfreeblock; i++) {
        b = disk->sb.freeblock[i];
        if (b == 0 || b >= g_vol[v].nblk) continue;
        if (refs[b]) a->cache_used++;
        if (seen[b]++) a->cache_twice++;
    }
    free(refs);
    free(seen);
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

/* Eight bytes that are a valid millisecond time on both a big-endian and a
** little-endian host: the second word is above 1,000,000, so the inode reads
** as format v2. */
static mtime64_t
stamp(unsigned char tag)
{
    static const unsigned char proto[8] = { 0, 0, 1, 0x23, 0x9A, 0xBC, 0xDE, 0xF0 };
    mtime64_t t;

    memcpy(&t, proto, 8);
    ((unsigned char *)&t)[1] = tag;
    return t;
}

static void
test_utime(void)
{
    UFS        *ufs = start(1);
    UFSD_DINODE d;
    mtime64_t   a1 = stamp(1), m1 = stamp(2), m2 = stamp(3), now;
    UFSDLIST    st;
    unsigned    ino;

    printf("\n--- UTIME ---\n");
    CHECK(ufs != NULL, "utime: session and /m");
    if (!ufs) return;
    memset(&now, 0, sizeof now);        /* mtime64() answers zero here */

    CHECK(put_file(ufs, "/f", 100U, 1), "utime: /f written");
    ino = ino_of(ufs, "/f");

    CHECK_EQ(ufs_utime(ufs, "/f", &a1, &m1), UFSD_RC_OK, "utime: both times set");
    CHECK_EQ(dino_of(0, ino, &d), UFSD_RC_OK, "utime: inode read");
    CHECK(memcmp(&d.atime, &a1, 8) == 0, "utime: access time is the one given");
    CHECK(memcmp(&d.mtime, &m1, 8) == 0, "utime: modification time is the one given");
    CHECK_EQ(ufs_stat(ufs, "/f", &st), UFSD_RC_OK, "utime: stat");
    CHECK(memcmp(&st.mtime, &m1, 8) == 0, "utime: stat reports the modification time");
    CHECK_EQ(st.filesize, 100U, "utime: size untouched");

    CHECK_EQ(ufs_utime(ufs, "/f", NULL, &m2), UFSD_RC_OK, "utime: access time left to now");
    dino_of(0, ino, &d);
    CHECK(memcmp(&d.atime, &now, 8) == 0, "utime: a missing access time is the current time");
    CHECK(memcmp(&d.mtime, &m2, 8) == 0, "utime: modification time as given");

    ufs_utime(ufs, "/f", &a1, &m1);
    CHECK_EQ(ufs_utime(ufs, "/f", &a1, NULL), UFSD_RC_OK, "utime: modification time left to now");
    dino_of(0, ino, &d);
    CHECK(memcmp(&d.atime, &a1, 8) == 0, "utime: access time as given");
    CHECK(memcmp(&d.mtime, &now, 8) == 0, "utime: a missing modification time is the current time");

    ufs_utime(ufs, "/f", &a1, &m1);
    CHECK_EQ(ufs_utime(ufs, "/f", NULL, NULL), UFSD_RC_OK, "utime: both left to now");
    dino_of(0, ino, &d);
    CHECK(memcmp(&d.atime, &now, 8) == 0 && memcmp(&d.mtime, &now, 8) == 0,
          "utime: both are the current time");

    CHECK_EQ(ufs_utime(ufs, "/m", &a1, &m1), UFSD_RC_OK, "utime: a directory");
    CHECK_EQ(ufs_mkdir(ufs, "/d"), UFSD_RC_OK, "utime: /d");
    CHECK_EQ(ufs_utime(ufs, "/d", &a1, &m1), UFSD_RC_OK, "utime: a directory on the root filesystem");
    dino_of(0, ino_of(ufs, "/d"), &d);
    CHECK(memcmp(&d.mtime, &m1, 8) == 0, "utime: the directory's time is set");

    /* A file on the mounted filesystem: that volume's inode changes. */
    CHECK(put_file(ufs, "/m/g", 10U, 2), "utime: /m/g written");
    CHECK_EQ(ufs_utime(ufs, "/m/g", &a1, &m2), UFSD_RC_OK, "utime: file on the mounted filesystem");
    dino_of(1, ino_of(ufs, "/m/g"), &d);
    CHECK(memcmp(&d.mtime, &m2, 8) == 0, "utime: the mounted filesystem's inode is changed");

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

    CHECK(put_file(ufs, "/m/g", 3U * BLK1, 1), "statfs: a file on /m");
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
    put_file(ufs, "/f", 100U, 1);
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

    CHECK(put_file(ufs, "/f", 1300U, 7), "link: /f written");
    CHECK_EQ(ufs_mkdir(ufs, "/d"), UFSD_RC_OK, "link: /d");
    ino   = ino_of(ufs, "/f");
    free0 = free_blocks(0);

    CHECK_EQ(ufs_link(ufs, "/f", "/g"), UFSD_RC_OK, "link: /f to /g");
    CHECK_EQ(ino_of(ufs, "/g"), ino, "link: both names are the same inode");
    CHECK_EQ(nlink_of(ufs, "/f"), 2, "link: two links");
    CHECK_EQ(nlink_of(ufs, "/g"), 2, "link: two links, seen through the new name");
    CHECK(file_is(ufs, "/g", 1300U, 7), "link: the new name reads the content");
    CHECK_EQ(free_blocks(0), free0, "link: no block is used");
    check_clean(0, "link");

    CHECK_EQ(ufs_link(ufs, "/f", "/d/h"), UFSD_RC_OK, "link: into another directory");
    CHECK_EQ(nlink_of(ufs, "/d/h"), 3, "link: three links");

    CHECK_EQ(ufs_remove(ufs, "/f"), UFSD_RC_OK, "link: first name removed");
    CHECK_EQ(nlink_of(ufs, "/g"), 2, "link: two links remain");
    CHECK(file_is(ufs, "/g", 1300U, 7), "link: the content survives");
    CHECK_EQ(free_blocks(0), free0, "link: still no block freed");
    CHECK_EQ(ufs_remove(ufs, "/g"), UFSD_RC_OK, "link: second name removed");
    CHECK_EQ(ufs_remove(ufs, "/d/h"), UFSD_RC_OK, "link: last name removed");
    CHECK(free_blocks(0) > free0, "link: the last name frees the blocks");
    CHECK_EQ(dino_of(0, ino, &d), UFSD_RC_OK, "link: inode read");
    CHECK_EQ(d.mode, 0, "link: and the inode");
    check_clean(0, "link: after the last remove");

    /* Errors */
    CHECK(put_file(ufs, "/f", 10U, 1), "link: /f again");
    CHECK(put_file(ufs, "/e", 10U, 2), "link: /e");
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
    CHECK(put_file(ufs, "/m/p", 10U, 3), "link: /m/p");
    CHECK_EQ(ufs_link(ufs, "/m/p", "/p"), UFSD_RC_XDEV, "link: EXDEV, out of the mount");
    CHECK_EQ(ufs_link(ufs, "/m/p", "/m/q"), UFSD_RC_OK, "link: inside the mount");
    CHECK_EQ(nlink_of(ufs, "/m/q"), 2, "link: two links on the mounted filesystem");
    CHECK_EQ(ufs_link(ufs, "", "/x"), UFSD_RC_INVALID, "link: empty old path");
    CHECK_EQ(ufs_link(ufs, "/f", ""), UFSD_RC_INVALID, "link: empty new path");
    CHECK_EQ(nlink_of(ufs, "/f"), 1, "link: the refused requests changed nothing");

    /* link count at its limit */
    ino = ino_of(ufs, "/f");
    dino_of(0, ino, &d);
    d.nlink = 0xFFFFU;
    ufsd_ino_write(&g_disk[0], ino, &d);
    CHECK_EQ(ufs_link(ufs, "/f", "/more"), UFSD_RC_MLINK, "link: EMLINK at 65535 links");
    CHECK(!exists(ufs, "/more"), "link: and no name was made");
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
    CHECK(!exists(ufs, "/m/r"), "link: nothing made on the refused mount");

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
    CHECK(put_file(ufs, "/f", BIG, 11), "open: /f written");
    free_with = free_blocks(0);
    used      = free_before - free_with;
    CHECK(used >= 40U, "open: the file takes its blocks (and an indirect block)");
    ino = ino_of(ufs, "/f");

    r = ufs_fopen(ufs, "/f", "r");
    CHECK(r != NULL, "open: opened for reading");
    CHECK_EQ(ufs_remove(ufs, "/f"), UFSD_RC_OK, "open: removed while open");
    CHECK(!exists(ufs, "/f"), "open: the name is gone");
    CHECK_EQ(free_blocks(0), free_with, "open: the blocks are still the file's");
    CHECK_EQ(dino_of(0, ino, &d), UFSD_RC_OK, "open: inode read");
    CHECK(d.mode != 0 && d.nlink == 0, "open: the inode stays, with no link");
    audit(0, &a);
    CHECK_EQ(a.open_unnamed, 1, "open: one inode kept for the open file");
    CHECK_EQ(a.unlinked, 0, "open: and it counts no link");

    /* The name is free again: a new file under it must not reuse the inode
    ** or a block of the open file. */
    CHECK(put_file(ufs, "/f", 3U * BLK0, 12), "open: /f written anew");
    CHECK(ino_of(ufs, "/f") != ino, "open: the new file has another inode");
    CHECK(file_is(ufs, "/f", 3U * BLK0, 12), "open: the new file reads as written");
    audit(0, &a);
    CHECK_EQ(a.shared, 0, "open: no block shared with the open file");
    CHECK(read_matches(r, BIG, 11), "open: the open file still reads all it had");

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
    CHECK(put_file(ufs, "/f", BIG, 13), "open: /f for two readers");
    free_with = free_blocks(0);
    r  = ufs_fopen(ufs, "/f", "r");
    r2 = ufs_fopen(ufs, "/f", "r");
    CHECK(r != NULL && r2 != NULL, "open: two readers");
    ufs_remove(ufs, "/f");
    ufs_fclose(&r);
    CHECK_EQ(free_blocks(0), free_with, "open: the first close frees nothing");
    CHECK(read_matches(r2, BIG, 13), "open: the other reader reads on");
    ufs_fclose(&r2);
    CHECK_EQ(free_blocks(0), free_before, "open: the last close frees everything");
    check_clean(0, "open: two readers");

    /* a writer keeps writing into the unlinked file */
    w = ufs_fopen(ufs, "/f", "w");
    CHECK(w != NULL, "open: a writer");
    {
        unsigned char *buf = (unsigned char *)malloc(BIG);
        fill(buf, BIG, 14);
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
    CHECK(put_file(ufs, "/f", BIG, 15), "open: /f with a second name");
    ufs_link(ufs, "/f", "/g");
    r = ufs_fopen(ufs, "/f", "r");
    ufs_remove(ufs, "/f");
    audit(0, &a);
    CHECK_EQ(a.open_unnamed, 0, "open: a file with a name left is not held open");
    CHECK_EQ(nlink_of(ufs, "/g"), 1, "open: one link left");
    ufs_remove(ufs, "/g");
    audit(0, &a);
    CHECK_EQ(a.open_unnamed, 1, "open: the second remove keeps it for the reader");
    ufs_fclose(&r);
    CHECK_EQ(free_blocks(0), free_before, "open: the close frees it");
    check_clean(0, "open: hard linked file");

    /* a directory handle is not an open file */
    CHECK_EQ(ufs_mkdir(ufs, "/d"), UFSD_RC_OK, "open: /d");
    CHECK(put_file(ufs, "/d/x", 10U, 1), "open: /d/x");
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
        CHECK(put_file(ufs, path, BIG, 20 + (int)i), "reclaim: file written");
        r = ufs_fopen(ufs, path, "r");
        ufs_remove(ufs, path);
        (void)r;                                /* never closed */
    }
    CHECK(put_file(ufs, "/keep", 3U * BLK0, 30), "reclaim: a file that stays");
    audit(0, &a);
    CHECK_EQ(a.open_unnamed, 3, "reclaim: three unnamed inodes are held");

    /* The server stops: the open file table is gone. */
    memset(g_gfiles, 0, sizeof g_gfiles);
    CHECK_EQ(ufsd_nam_reclaim(&g_disk[0]), UFSD_RC_OK, "reclaim: scan at mount");
    audit(0, &a);
    CHECK_EQ(a.open_unnamed, 0, "reclaim: no unnamed inode is left");
    CHECK_EQ(g_reclaimed, 1, "reclaim: one message");
    CHECK_EQ(free_blocks(0), free_before - 3U, "reclaim: every block but the kept file's is free");
    CHECK(file_is(ufs, "/keep", 3U * BLK0, 30), "reclaim: the file with a name is untouched");
    dino_of(0, ino_of(ufs, "/keep"), &d);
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
    put_file(ufs, "/f", 100U, 1);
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
    put_file(ufs, "/f", 100U, 1);
    put_file(ufs, "/g", 700U, 2);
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
    put_file(ufs, "/a/s/x", 100U, 1);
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
    put_file(ufs, "/a/s/x", 100U, 1);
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
    CHECK(put_file(ufs, "/f", 1300U, 7), "rename: /f written");
    CHECK_EQ(ufs_mkdir(ufs, "/d"), UFSD_RC_OK, "rename: /d");
    ino   = ino_of(ufs, "/f");
    free0 = free_blocks(0);

    CHECK_EQ(ufs_rename(ufs, "/f", "/g"), UFSD_RC_OK, "rename: file, same directory");
    CHECK(!exists(ufs, "/f"), "rename: the old name is gone");
    CHECK_EQ(ino_of(ufs, "/g"), ino, "rename: the new name has the same inode");
    CHECK_EQ(nlink_of(ufs, "/g"), 1, "rename: one link");
    CHECK(file_is(ufs, "/g", 1300U, 7), "rename: content kept");
    CHECK_EQ(free_blocks(0), free0, "rename: no block moved");
    check_clean(0, "rename file");

    CHECK_EQ(ufs_rename(ufs, "/g", "/d/h"), UFSD_RC_OK, "rename: file to another directory");
    CHECK(!exists(ufs, "/g"), "rename: gone from the old directory");
    CHECK_EQ(ino_of(ufs, "/d/h"), ino, "rename: same inode in the new one");
    CHECK(file_is(ufs, "/d/h", 1300U, 7), "rename: content kept in the new directory");
    check_clean(0, "rename file to another directory");

    CHECK_EQ(ufs_rename(ufs, "/d/h", "d/i"), UFSD_RC_OK, "rename: relative new path");
    CHECK_EQ(ufs_rename(ufs, "/d/i", "/d/i"), UFSD_RC_OK, "rename: onto itself does nothing");
    CHECK_EQ(ino_of(ufs, "/d/i"), ino, "rename: onto itself leaves the file");
    CHECK_EQ(nlink_of(ufs, "/d/i"), 1, "rename: onto itself leaves one link");

    /* two names of one inode: renaming one onto the other does nothing */
    CHECK_EQ(ufs_link(ufs, "/d/i", "/d/j"), UFSD_RC_OK, "rename: second name");
    CHECK_EQ(ufs_rename(ufs, "/d/i", "/d/j"), UFSD_RC_OK, "rename: one name onto the other");
    CHECK(exists(ufs, "/d/i") && exists(ufs, "/d/j"), "rename: both names stay");
    CHECK_EQ(nlink_of(ufs, "/d/i"), 2, "rename: two links stay");
    ufs_remove(ufs, "/d/j");
    ufs_remove(ufs, "/d/i");

    /* Replacing a file */
    CHECK(put_file(ufs, "/f", 100U, 1), "rename: /f");
    CHECK(put_file(ufs, "/g", 5U * BLK0, 2), "rename: /g, to be replaced");
    ino_g = ino_of(ufs, "/g");
    free1 = free_blocks(0);
    CHECK_EQ(ufs_rename(ufs, "/f", "/g"), UFSD_RC_OK, "rename: over an existing file");
    CHECK(file_is(ufs, "/g", 100U, 1), "rename: the new name has the moved content");
    CHECK(!exists(ufs, "/f"), "rename: old name gone");
    CHECK(free_blocks(0) > free1, "rename: the replaced file's blocks are free");
    dino_of(0, ino_g, &d);
    CHECK_EQ(d.mode, 0, "rename: and its inode");
    check_clean(0, "rename over a file");
    ufs_remove(ufs, "/g");

    /* Replacing a file that is open: it lives until the close */
    CHECK(put_file(ufs, "/f", 100U, 1), "rename: /f");
    CHECK(put_file(ufs, "/g", BIG, 3), "rename: /g, open while replaced");
    free1 = free_blocks(0);
    r = ufs_fopen(ufs, "/g", "r");
    CHECK_EQ(ufs_rename(ufs, "/f", "/g"), UFSD_RC_OK, "rename: over an open file");
    CHECK_EQ(free_blocks(0), free1, "rename: the open file keeps its blocks");
    CHECK(read_matches(r, BIG, 3), "rename: the open file reads on");
    ufs_fclose(&r);
    CHECK(free_blocks(0) > free1, "rename: the close frees them");
    CHECK(file_is(ufs, "/g", 100U, 1), "rename: the name holds the moved file");
    check_clean(0, "rename over an open file");
    ufs_remove(ufs, "/g");

    /* A directory in the same parent */
    CHECK_EQ(ufs_mkdir(ufs, "/a"), UFSD_RC_OK, "rename: /a");
    CHECK_EQ(ufs_mkdir(ufs, "/b"), UFSD_RC_OK, "rename: /b");
    CHECK_EQ(ufs_mkdir(ufs, "/a/s"), UFSD_RC_OK, "rename: /a/s");
    CHECK(put_file(ufs, "/a/s/x", 100U, 1), "rename: /a/s/x");
    a_ino = ino_of(ufs, "/a");
    b_ino = ino_of(ufs, "/b");
    ino   = ino_of(ufs, "/a/s");
    CHECK_EQ(nlink_of(ufs, "/a"), 3, "rename: /a counts its subdirectory");
    CHECK_EQ(nlink_of(ufs, "/b"), 2, "rename: /b counts none");
    check_clean(0, "rename: before the directory moves");

    CHECK_EQ(ufs_rename(ufs, "/a/s", "/a/u"), UFSD_RC_OK, "rename: directory, same parent");
    CHECK_EQ(ino_of(ufs, "/a/u"), ino, "rename: same inode");
    CHECK_EQ(dotdot_of(ufs, "/a/u"), a_ino, "rename: .. still names /a");
    CHECK_EQ(nlink_of(ufs, "/a"), 3, "rename: /a still counts it");
    CHECK(file_is(ufs, "/a/u/x", 100U, 1), "rename: contents reachable");
    check_clean(0, "rename directory, same parent");

    /* A directory to another parent */
    CHECK_EQ(ufs_rename(ufs, "/a/u", "/b/t"), UFSD_RC_OK, "rename: directory to another parent");
    CHECK(!exists(ufs, "/a/u"), "rename: gone from /a");
    CHECK_EQ(ino_of(ufs, "/b/t"), ino, "rename: same inode under /b");
    CHECK_EQ(dotdot_of(ufs, "/b/t"), b_ino, "rename: .. now names /b");
    CHECK_EQ(nlink_of(ufs, "/a"), 2, "rename: /a lost a subdirectory");
    CHECK_EQ(nlink_of(ufs, "/b"), 3, "rename: /b gained one");
    CHECK_EQ(nlink_of(ufs, "/b/t"), 2, "rename: the moved directory keeps its count");
    CHECK(file_is(ufs, "/b/t/x", 100U, 1), "rename: contents reachable at the new place");
    check_clean(0, "rename directory to another parent");

    /* Over directories */
    CHECK_EQ(ufs_mkdir(ufs, "/c"), UFSD_RC_OK, "rename: /c, empty");
    CHECK_EQ(ufs_mkdir(ufs, "/e"), UFSD_RC_OK, "rename: /e");
    CHECK(put_file(ufs, "/e/y", 10U, 1), "rename: /e/y");
    CHECK_EQ(ufs_rename(ufs, "/b/t", "/e"), UFSD_RC_NOTEMPTY, "rename: ENOTEMPTY, target holds a name");
    CHECK_EQ(ufs_rename(ufs, "/c", "/e"), UFSD_RC_NOTEMPTY, "rename: ENOTEMPTY, an empty directory over it");
    CHECK(exists(ufs, "/e/y") && exists(ufs, "/b/t/x"), "rename: ENOTEMPTY changed nothing");
    ufs_remove(ufs, "/e/y");
    ufs_rmdir(ufs, "/e");
    ufs_remove(ufs, "/b/t/x");
    free0 = free_blocks(0);
    CHECK_EQ(ufs_rename(ufs, "/b/t", "/c"), UFSD_RC_OK, "rename: directory over an empty directory");
    CHECK(!exists(ufs, "/b/t"), "rename: source gone");
    CHECK_EQ(ino_of(ufs, "/c"), ino, "rename: the moved directory holds the name");
    CHECK_EQ(dotdot_of(ufs, "/c"), UFSD_ROOT_INO, "rename: .. is the root");
    CHECK_EQ(nlink_of(ufs, "/b"), 2, "rename: /b lost its subdirectory");
    CHECK(free_blocks(0) > free0, "rename: the replaced directory's block is free");
    check_clean(0, "rename over an empty directory");

    /* File vs directory */
    CHECK(put_file(ufs, "/f", 10U, 1), "rename: /f");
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
    CHECK(exists(ufs, "/f"), "rename: the refused requests changed nothing");

    /* Across mounts */
    CHECK(put_file(ufs, "/m/p", 10U, 3), "rename: /m/p");
    CHECK_EQ(ufs_rename(ufs, "/f", "/m/f"), UFSD_RC_XDEV, "rename: EXDEV, into the mount");
    CHECK_EQ(ufs_rename(ufs, "/m/p", "/p"), UFSD_RC_XDEV, "rename: EXDEV, out of the mount");
    CHECK_EQ(ufs_mkdir(ufs, "/m/dd"), UFSD_RC_OK, "rename: /m/dd");
    CHECK_EQ(ufs_rename(ufs, "/c", "/m/c"), UFSD_RC_XDEV, "rename: EXDEV, a directory");
    CHECK_EQ(ufs_rename(ufs, "/m/p", "/m/q"), UFSD_RC_OK, "rename: inside the mount");
    CHECK(file_is(ufs, "/m/q", 10U, 3), "rename: content in the mount");
    CHECK_EQ(ufs_rename(ufs, "/m/dd", "/m/ee"), UFSD_RC_OK, "rename: directory inside the mount");
    CHECK(exists(ufs, "/f"), "rename: nothing lost across the mount refusals");
    check_clean(1, "rename: the mounted filesystem");

    /* A mount point is not renamed or replaced */
    CHECK_EQ(ufs_rename(ufs, "m", "mm"), UFSD_RC_BUSY, "rename: EBUSY, a mount point");
    CHECK_EQ(ufs_rename(ufs, "/c", "m"), UFSD_RC_BUSY, "rename: EBUSY, onto a mount point");
    CHECK(exists(ufs, "/m/q"), "rename: the mounted filesystem is still reachable");

    /* Read-only and owner */
    g_disk[1].mount_mode = UFSD_MOUNT_RO;
    CHECK_EQ(ufs_rename(ufs, "/m/q", "/m/r"), UFSD_RC_ROFS, "rename: read-only filesystem");
    CHECK_EQ(ufs_rename(ufs, "/m/nofile", "/m/r"), UFSD_RC_NOFILE, "rename: ENOENT before the read-only refusal");
    g_disk[1].mount_mode = UFSD_MOUNT_RW;
    strcpy(g_disk[1].mount_owner, "OTHER");
    strcpy(g_sess.owner, "USER");
    CHECK_EQ(ufs_rename(ufs, "/m/q", "/m/r"), UFSD_RC_EACCES, "rename: mount of another owner");
    g_disk[1].mount_owner[0] = '\0';
    CHECK(exists(ufs, "/m/q") && !exists(ufs, "/m/r"), "rename: refused, nothing moved");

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

    CHECK_EQ(nlink_of(ufs, "/"), 2, "dircount: a new root");
    ufs_mkdir(ufs, "/a");
    ufs_mkdir(ufs, "/b");
    ufs_mkdir(ufs, "/a/s");
    CHECK_EQ(nlink_of(ufs, "/"), 4, "dircount: root counts two subdirectories");
    CHECK_EQ(nlink_of(ufs, "/a"), 3, "dircount: /a counts one");
    CHECK_EQ(nlink_of(ufs, "/a/s"), 2, "dircount: /a/s counts none");
    check_clean(0, "dircount: after mkdir");
    CHECK_EQ(ufs_rmdir(ufs, "/a/s"), UFSD_RC_OK, "dircount: rmdir");
    CHECK_EQ(nlink_of(ufs, "/a"), 2, "dircount: /a lost one");
    CHECK_EQ(ufs_rmdir(ufs, "/b"), UFSD_RC_OK, "dircount: rmdir /b");
    CHECK_EQ(nlink_of(ufs, "/"), 3, "dircount: root lost one");
    check_clean(0, "dircount: after rmdir");

    /* A directory made before this release does not count its children:
    ** removing one must not take the count below 2. */
    {
        UFSD_DINODE d;
        unsigned    ino = ino_of(ufs, "/a");

        ufs_mkdir(ufs, "/a/t");
        dino_of(0, ino, &d);
        d.nlink = 2;                    /* as an older UFSD left it */
        ufsd_ino_write(&g_disk[0], ino, &d);
        CHECK_EQ(ufs_rmdir(ufs, "/a/t"), UFSD_RC_OK, "dircount: rmdir under an old parent");
        CHECK_EQ(nlink_of(ufs, "/a"), 2, "dircount: never below 2");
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
    CHECK(put_file(ufs, "/f", 10U, 1), "malformed: /f");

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
    CHECK(exists(ufs, "/g") && !exists(ufs, "/f"), "malformed: and moved the file");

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
    return mbt_test_summary("TSTUFSNM");
}
