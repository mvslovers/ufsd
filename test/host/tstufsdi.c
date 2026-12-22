/* TSTUFSDI - double indirect blocks, block-range truncation, directories on
** the single indirect block (#211)
**
** Host-only.  Same fixture as TSTUFSBA: libufs writes through the real file,
** directory, inode and allocator layers (src/ufsd#fil.c, #dir.c, #bmp.c,
** #sbl.c, #ino.c) over a RAM volume formatted from ufsfmt_geometry(); only
** iefssreq() and the block device are stand-ins.
**
** What is under test, with 512-byte blocks unless it says otherwise (128
** entries per indirect block: 16 direct blocks, then 128 through the single
** indirect block, then 128 x 128 through the double indirect block):
**
**   - a file across the single/double boundary reads back as written, no
**     block is referenced twice, the free block scan and REBUILD count the
**     double indirect block, its single indirect blocks and their entries;
**   - remove gives every block back, indirect ones included;
**   - a directory grows past its 16 direct blocks, into the single and the
**     double indirect block; lookup, remove, reuse of freed slots, rmdir;
**   - a volume that fills up while the double indirect chain is built leaves
**     no block taken: the chain of the failing call is given back;
**   - the block-range truncation helper frees exactly the blocks from an
**     index on, and the indirect blocks that become empty;
**   - a 100 MB file (4 KB blocks) is written, read back, compared and
**     removed; a scan afterwards finds every free block free, none twice.
**
** The image and the counters are file statics: this is a test, not an AC(1)
** module.
*/

#include <mbtcheck.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#include "libufs.h"
#include "ufsd.h"
#include "ufsfmt.h"
#include <ibm/mvs/iefssobh.h>
#include <mvs/subsys.h>

#define MAXBLK    8192U
#define TOKEN     1U

static unsigned char *g_img;
static unsigned       g_nblk;
static unsigned       g_blk;            /* block size of the volume         */
static unsigned       g_scans;          /* UFSD070I: free block scans run   */

/* ============================================================
** Stand-ins below the file layer
** ============================================================ */

int
ufsd_blk_read(UFSD_DISK *disk, unsigned sector, void *buf)
{
    (void)disk;
    if (sector >= g_nblk) return UFSD_RC_IO;
    memcpy(buf, g_img + (size_t)sector * g_blk, g_blk);
    return UFSD_RC_OK;
}

int
ufsd_blk_write(UFSD_DISK *disk, unsigned sector, void *buf)
{
    (void)disk;
    if (sector >= g_nblk) return UFSD_RC_IO;
    memcpy(g_img + (size_t)sector * g_blk, buf, g_blk);
    return UFSD_RC_OK;
}

void
wtof(const char *text, ...)
{
    if (strncmp(text, "UFSD070I", 8) == 0) g_scans++;
}

void mtime64(mtime64_t *t) { memset(t, 0, sizeof *t); }
void __64_from_u32(__64 *r, unsigned v) { (void)v; memset(r, 0, sizeof *r); }
void __64_mul_u32(__64 *a, unsigned v, __64 *r) { (void)a; (void)v; (void)r; }
void __64_add_u32(__64 *a, unsigned v, __64 *r) { (void)a; (void)v; (void)r; }
int  ufsd_mount_child(const UFSD_MOUNTPT *t, unsigned n, int p, unsigned i)
{ (void)t; (void)n; (void)p; (void)i; return -1; }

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

/* ============================================================
** Fixture: a volume formatted like UFSFMT does it
** ============================================================ */

static UFSD_DISK    g_disk;
static UFSD_STC     g_stc;
static UFSD_ANCHOR  g_anchor;
static UFSD_SESSION g_sess;
static UFSD_UFS     g_ufs;
static UFSD_GFILE   g_gfiles[UFSD_MAX_GFILES];

static unsigned char *
sector(unsigned s)
{
    return g_img + (size_t)s * g_blk;
}

/* chain != 0: the V7 free chain UFSFMT writes.  chain == 0: no chain blocks,
** which is what a volume looks like once an old UFSD ran on it; every cache
** refill is then a scan. */
static void
format(unsigned blksize, unsigned nblk, int chain, double inode_pct)
{
    UFSFMT_GEOM  g;
    UFSD_DINODE *root;
    UFSD_DIRENT *de;
    UFSD_SB     *sb;
    struct { unsigned n; unsigned blk[UFSFMT_MAX_FREEBLOCK]; } ch;
    unsigned     b, cs, i;
    int          rc;

    free(g_img);
    g_blk  = blksize;
    g_img  = (unsigned char *)calloc(nblk, g_blk);
    g_nblk = nblk;

    rc = ufsfmt_geometry(&g, nblk, g_blk, inode_pct);
    CHECK_EQ(rc, UFSFMT_GEOM_OK, "geometry of the test volume");

    memset(sector(UFSFMT_ILIST_SECTOR), 0xFF, 2U * UFSFMT_INODE_SIZE);

    /* Free block chain: as format_disk() in src/ufsfmt.c. */
    cs = g.datablock_start;
    memset(&ch, 0, sizeof ch);
    for (b = g.chain_start; b < g.total_blocks; b++) {
        ch.blk[ch.n++] = b;
        if (ch.n == UFSFMT_MAX_FREEBLOCK || b + 1U == g.total_blocks) {
            if (chain) memcpy(sector(cs), &ch, sizeof ch);
            cs = ch.blk[0];
            memset(&ch, 0, sizeof ch);
        }
    }

    /* Root inode (slot 1 of the first inode block) and its directory. */
    root = (UFSD_DINODE *)(sector(UFSFMT_ILIST_SECTOR) + UFSFMT_INODE_SIZE);
    memset(root, 0, sizeof *root);
    root->mode     = (unsigned short)(UFSD_IFDIR | 0755U);
    root->nlink    = 2;
    root->filesize = 2U * UFSFMT_DIRENT_SIZE;
    root->addr[0]  = g.root_block;
    de = (UFSD_DIRENT *)sector(g.root_block);
    de[0].ino = UFSFMT_ROOT_INO;  strcpy(de[0].name, ".");
    de[1].ino = UFSFMT_ROOT_INO;  strcpy(de[1].name, "..");

    sb = (UFSD_SB *)sector(1U);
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

    memset(&g_disk, 0, sizeof g_disk);
    g_disk.blksize    = g_blk;
    g_disk.flags      = UFSD_DISK_OPEN | UFSD_DISK_ROOT;
    g_disk.mount_mode = UFSD_MOUNT_RW;
    strcpy(g_disk.mountpath, "/");
    memcpy(&g_disk.sb, sb, sizeof *sb);

    memset(&g_stc, 0, sizeof g_stc);
    g_stc.ndisks   = 1;
    g_stc.disks[0] = &g_disk;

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

    g_scans = 0;
}

/* ============================================================
** The SSI router stand-in: what ufsd_dispatch and the router do with a
** request, minus the key-0 window and the cross-address-space post.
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
    rc = ufsd_fil_dispatch(&g_anchor, &g_sess, req, resp, &rlen);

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
** Content and audit
** ============================================================ */

static void
fill(unsigned char *p, unsigned len, int file, int salt)
{
    unsigned x = (unsigned)(file * 7919 + salt * 104729 + 1);
    unsigned k;

    for (k = 0; k < len; k++) {
        x = x * 1103515245U + 12345U;
        p[k] = (unsigned char)(x >> 16);
    }
}


/* Counts, in refs[], every block the inode points to: direct, the indirect
** blocks, and the entries of those, down to the data blocks. */
static void
count_refs(unsigned char *refs, const UFSD_DINODE *d)
{
    unsigned ind[MAXBLK / 4U];
    unsigned sind[MAXBLK / 4U];
    unsigned n = g_blk / 4U;
    unsigned i, j;

    for (i = 0; i < 16U; i++)
        if (d->addr[i] != 0 && d->addr[i] < g_nblk) refs[d->addr[i]]++;
    if (d->addr[16] != 0 && d->addr[16] < g_nblk) {
        refs[d->addr[16]]++;
        memcpy(ind, sector(d->addr[16]), g_blk);
        for (i = 0; i < n; i++)
            if (ind[i] != 0 && ind[i] < g_nblk) refs[ind[i]]++;
    }
    if (d->addr[17] != 0 && d->addr[17] < g_nblk) {
        refs[d->addr[17]]++;
        memcpy(ind, sector(d->addr[17]), g_blk);
        for (i = 0; i < n; i++) {
            if (ind[i] == 0 || ind[i] >= g_nblk) continue;
            refs[ind[i]]++;
            memcpy(sind, sector(ind[i]), g_blk);
            for (j = 0; j < n; j++)
                if (sind[j] != 0 && sind[j] < g_nblk) refs[sind[j]]++;
        }
    }
}

/* Blocks the inode holds: data and indirect. */
static unsigned
held_blocks(const UFSD_DINODE *d)
{
    unsigned char *refs = (unsigned char *)calloc(g_nblk, 1);
    unsigned       b, n = 0;

    count_refs(refs, d);
    for (b = 0; b < g_nblk; b++)
        if (refs[b]) n++;
    free(refs);
    return n;
}

typedef struct audit {
    unsigned shared;        /* blocks referenced by more than one inode slot */
    unsigned cache_used;    /* cache entries an inode references            */
    unsigned cache_twice;   /* cache entries that are in the cache twice    */
} AUDIT;

static void
audit(AUDIT *a)
{
    unsigned char *refs  = (unsigned char *)calloc(g_nblk, 1);
    unsigned char *seen  = (unsigned char *)calloc(g_nblk, 1);
    unsigned       ipb   = g_disk.sb.inodes_per_block;
    unsigned       nino  = (g_disk.sb.datablock_start
                            - g_disk.sb.ilist_sector) * ipb;
    unsigned       ino, i, b;
    UFSD_DINODE    d;

    memset(a, 0, sizeof *a);
    for (ino = 2; ino <= nino; ino++) {
        if (ufsd_ino_read(&g_disk, ino, &d) != UFSD_RC_OK) continue;
        if (d.mode != 0) count_refs(refs, &d);
    }
    for (b = 0; b < g_nblk; b++)
        if (refs[b] > 1) a->shared++;
    for (i = 0; i < g_disk.sb.nfreeblock; i++) {
        b = g_disk.sb.freeblock[i];
        if (b >= g_nblk) continue;
        if (refs[b]) a->cache_used++;
        if (seen[b]++) a->cache_twice++;
    }
    free(refs);
    free(seen);
}

/* Blocks no inode references, not counting the boot, super and inode list
** blocks: the blocks a scan can hand out. */
static unsigned
unreferenced_blocks(void)
{
    unsigned char *refs = (unsigned char *)calloc(g_nblk, 1);
    unsigned       ipb  = g_disk.sb.inodes_per_block;
    unsigned       nino = (g_disk.sb.datablock_start
                           - g_disk.sb.ilist_sector) * ipb;
    unsigned       ino, b, n = 0;
    UFSD_DINODE    d;

    for (b = 0; b < g_disk.sb.datablock_start; b++) refs[b] = 1;
    for (ino = 2; ino <= nino; ino++) {
        if (ufsd_ino_read(&g_disk, ino, &d) != UFSD_RC_OK || d.mode == 0)
            continue;
        count_refs(refs, &d);
    }
    for (b = 0; b < g_nblk; b++)
        if (!refs[b]) n++;
    free(refs);
    return n;
}

/* The inode behind a path. */
static int
inode_of(UFS *ufs, const char *path, UFSD_DINODE *d)
{
    UFSDLIST st;

    if (ufs_stat(ufs, path, &st) != UFSD_RC_OK) return -1;
    return ufsd_ino_read(&g_disk, st.inode_number, d) == UFSD_RC_OK ? 0 : -1;
}

static void
audit_clean(const char *label)
{
    char  msg[160];
    AUDIT a;

    audit(&a);
    snprintf(msg, sizeof msg, "%s: no block referenced twice", label);
    CHECK_EQ(a.shared, 0, msg);
    snprintf(msg, sizeof msg, "%s: no free-cache block is in use", label);
    CHECK_EQ(a.cache_used, 0, msg);
    snprintf(msg, sizeof msg, "%s: no block in the free cache twice", label);
    CHECK_EQ(a.cache_twice, 0, msg);
}

/* ============================================================
** Files by content: block i of file `id` is fill(.., id, i)
** ============================================================ */

#define CHUNK 4096U

static UFS *
start(unsigned blksize, unsigned nblk, int chain, double inode_pct)
{
    UFS *ufs;

    format(blksize, nblk, chain, inode_pct);
    ufs = ufsnew();
    if (ufs == NULL) return NULL;
    if (ufs_mkdir(ufs, "/w") != UFSD_RC_OK) {
        ufsfree(&ufs);
        return NULL;
    }
    return ufs;
}

/* Writes nbytes in calls of 4096.  Returns the bytes written. */
static unsigned
put_file(UFS *ufs, const char *path, unsigned nbytes, int id)
{
    unsigned char buf[CHUNK];
    UFSFILE      *fp = ufs_fopen(ufs, path, "w");
    unsigned      off = 0, n, w;

    if (!fp) return 0;
    while (off < nbytes) {
        n = nbytes - off < CHUNK ? nbytes - off : CHUNK;
        fill(buf, n, id, (int)(off / CHUNK));
        w = ufs_fwrite(buf, 1, n, fp);
        off += w;
        if (w < n) break;
    }
    ufs_fclose(&fp);
    return off;
}

/* Reads the file back; returns the number of calls whose data differ from
** what put_file() wrote or came back short, and a file that is longer or
** shorter than nbytes counts one more. */
static unsigned
check_file(UFS *ufs, const char *path, unsigned nbytes, int id)
{
    unsigned char buf[CHUNK], want[CHUNK];
    UFSFILE      *fp = ufs_fopen(ufs, path, "r");
    unsigned      off = 0, n, got, bad = 0;

    if (!fp) return 1;
    while (off < nbytes) {
        n = nbytes - off < CHUNK ? nbytes - off : CHUNK;
        got = ufs_fread(buf, 1, n, fp);
        fill(want, n, id, (int)(off / CHUNK));
        if (got != n || memcmp(buf, want, n) != 0) {
            bad++;
            if (got != n) break;
        }
        off += n;
    }
    if (ufs_fread(buf, 1, 1, fp) != 0) bad++;      /* nothing past the end */
    ufs_fclose(&fp);
    return bad;
}

/* ============================================================
** Calls on the wire, below libufs
** ============================================================ */

static int
srv_open(const char *path)
{
    UFSSSOB u;

    memset(&u, 0, sizeof u);
    u.func = UFSREQ_FOPEN;
    u.token = TOKEN;
    *(unsigned *)u.data = UFSD_OPEN_WRITE;
    strcpy(u.data + 4, path);
    u.data_len = 4U + (unsigned)strlen(path) + 1U;
    serve(&u);
    return u.rc == UFSD_RC_OK ? *(int *)u.data : -1;
}

static void
srv_close(int fd)
{
    UFSSSOB u;

    memset(&u, 0, sizeof u);
    u.func = UFSREQ_FCLOSE;
    u.token = TOKEN;
    *(unsigned *)u.data = (unsigned)fd;
    u.data_len = 4U;
    serve(&u);
}

/* One FWRITE of `count` bytes; the request buffer holds 4096.  Returns the
** rc; *written is the byte count the server answers. */
static int
srv_write(int fd, const unsigned char *data, unsigned count,
          unsigned *written)
{
    UFSREQ  *req = (UFSREQ *)calloc(1, sizeof *req);
    UFSBUF  *buf = (UFSBUF *)calloc(1, sizeof *buf);
    char     resp[UFSREQ_MAX_INLINE];
    unsigned rlen = 0;
    int      rc;

    memcpy(req->eye, "UFSREQ__", 8);
    req->func          = UFSREQ_FWRITE;
    req->session_token = TOKEN;
    req->data_len      = 8U;
    *(unsigned *)req->data       = (unsigned)fd;
    *(unsigned *)(req->data + 4) = count;
    memcpy(buf->data, data,
           count < sizeof buf->data ? count : sizeof buf->data);
    req->buf = buf;

    memset(resp, 0, sizeof resp);
    rc = ufsd_fil_dispatch(&g_anchor, &g_sess, req, resp, &rlen);
    *written = *(unsigned *)resp;
    free(buf);
    free(req);
    return rc;
}

/* Fills the volume with files of at most 16 blocks (direct only), one block
** per call, until `left` blocks are unreferenced. */
static void
leave_free(unsigned left)
{
    unsigned char *data = (unsigned char *)calloc(1, g_blk);
    unsigned       w, n, nfile = 0;
    char           path[32];
    int            fd;

    while (unreferenced_blocks() > left && nfile < 4000U) {
        snprintf(path, sizeof path, "/w/f%u", nfile++);
        fd = srv_open(path);
        if (fd < 0) break;
        for (n = 0; n < 16U && unreferenced_blocks() > left; n++)
            if (srv_write(fd, data, g_blk, &w) != UFSD_RC_OK) break;
        srv_close(fd);
    }
    g_disk.sb.nfreeblock = 0;                   /* the next alloc scans */
    free(data);
}

/* Writes one block per call into /w/z0 (which exists already, so that no
** directory block is needed) until the volume is full or the file has its 16
** direct blocks; returns the blocks taken. */
static unsigned
take_all(void)
{
    unsigned char *data = (unsigned char *)calloc(1, g_blk);
    unsigned       w, taken = 0, n;
    int            fd;

    fd = srv_open("/w/z0");
    if (fd >= 0) {
        for (n = 0; n < 16U; n++) {
            if (srv_write(fd, data, g_blk, &w) != UFSD_RC_OK) break;
            taken++;
        }
        srv_close(fd);
    }
    free(data);
    return taken;
}

/* ============================================================
** A file across the single/double boundary
** ============================================================ */

static void
test_boundary(void)
{
    static const unsigned nb[] = { 144, 145, 150, 272, 273, 400 };
    UFS         *ufs = start(512U, 3000U, 0, 50.0);
    UFSD_DINODE  d;
    unsigned     i;
    char         path[32], msg[160];

    CHECK(ufs != NULL, "boundary: session and /w");
    if (!ufs) return;

    for (i = 0; i < sizeof nb / sizeof nb[0]; i++) {
        snprintf(path, sizeof path, "/w/b%u", nb[i]);
        snprintf(msg, sizeof msg, "boundary: %u blocks written", nb[i]);
        CHECK_EQ(put_file(ufs, path, nb[i] * 512U, (int)i), nb[i] * 512U, msg);
    }
    printf("  boundary: %u scans\n", g_scans);
    CHECK(g_scans > 0, "boundary: the scan path ran");
    audit_clean("boundary");

    for (i = 0; i < sizeof nb / sizeof nb[0]; i++) {
        snprintf(path, sizeof path, "/w/b%u", nb[i]);
        snprintf(msg, sizeof msg, "boundary: %u blocks read back as written",
                 nb[i]);
        CHECK_EQ(check_file(ufs, path, nb[i] * 512U, (int)i), 0, msg);
        snprintf(msg, sizeof msg, "boundary: %u blocks, inode readable", nb[i]);
        CHECK_EQ(inode_of(ufs, path, &d), 0, msg);
        snprintf(msg, sizeof msg, "boundary: %u blocks, addr[17] set iff "
                 "past the single indirect range", nb[i]);
        CHECK_EQ(d.addr[17] != 0, nb[i] > 144U, msg);
    }

    /* REBUILD must count the double indirect chain: files written after it
    ** may not take a block of the old ones. */
    CHECK_EQ(ufsd_sb_rebuild_free(&g_disk), UFSD_RC_OK, "boundary: REBUILD ran");
    audit_clean("boundary after REBUILD");
    CHECK_EQ(put_file(ufs, "/w/after", 300U * 512U, 77), 300U * 512U,
             "boundary: a file after REBUILD");
    audit_clean("boundary, file after REBUILD");
    for (i = 0; i < sizeof nb / sizeof nb[0]; i++) {
        snprintf(path, sizeof path, "/w/b%u", nb[i]);
        snprintf(msg, sizeof msg, "boundary: %u blocks still intact", nb[i]);
        CHECK_EQ(check_file(ufs, path, nb[i] * 512U, (int)i), 0, msg);
    }
    CHECK_EQ(check_file(ufs, "/w/after", 300U * 512U, 77), 0,
             "boundary: the file after REBUILD reads back");
    ufsfree(&ufs);
}

/* Remove gives back every block: data, single and double indirect. */
static void
test_remove_gives_back(void)
{
    UFS         *ufs = start(512U, 3000U, 1, 50.0);
    UFSD_DINODE  d;
    unsigned     before, after, held;

    CHECK(ufs != NULL, "remove: session and /w");
    if (!ufs) return;

    before = g_disk.sb.total_freeblock;
    CHECK_EQ(put_file(ufs, "/w/big", 400U * 512U, 5), 400U * 512U,
             "remove: 400 blocks written");
    CHECK_EQ(inode_of(ufs, "/w/big", &d), 0, "remove: inode readable");
    held = held_blocks(&d);
    /* 400 data blocks; 16 direct + 128 single + 256 double = 2 single
    ** blocks under the double; plus the single and the double block. */
    CHECK_EQ(held, 400U + 1U + 1U + 2U, "remove: data + indirect blocks held");
    CHECK_EQ(before - g_disk.sb.total_freeblock, held,
             "remove: the free count dropped by what the inode holds");

    CHECK_EQ(ufs_remove(ufs, "/w/big"), UFSD_RC_OK, "remove: removed");
    after = g_disk.sb.total_freeblock;
    CHECK_EQ(after, before, "remove: every block is given back");
    audit_clean("remove");
    ufsfree(&ufs);
}

/* ============================================================
** Directories past their 16 direct blocks
** ============================================================ */

static void
ename(char *out, size_t n, const char *pre, unsigned i)
{
    snprintf(out, n, "/d/%s%04u", pre, i);
}

static unsigned
create_entries(UFS *ufs, const char *pre, unsigned from, unsigned to)
{
    char     path[48];
    UFSFILE *fp;
    unsigned i, bad = 0;

    for (i = from; i < to; i++) {
        ename(path, sizeof path, pre, i);
        fp = ufs_fopen(ufs, path, "w");
        if (!fp) { bad++; continue; }
        ufs_fclose(&fp);
    }
    return bad;
}

static unsigned
missing_entries(UFS *ufs, const char *pre, unsigned from, unsigned to,
                unsigned step)
{
    char     path[48];
    UFSDLIST st;
    unsigned i, bad = 0;

    for (i = from; i < to; i += step) {
        ename(path, sizeof path, pre, i);
        if (ufs_stat(ufs, path, &st) != UFSD_RC_OK) bad++;
    }
    return bad;
}

static unsigned
list_entries(UFS *ufs, const char *path)
{
    UFSDDESC *dd = ufs_diropen(ufs, path, NULL);
    unsigned  n = 0;

    if (!dd) return 0xFFFFFFFFU;
    while (ufs_dirread(dd) != NULL) n++;
    ufs_dirclose(&dd);
    return n;
}

static void
test_directory_growth(void)
{
    UFS         *ufs = start(512U, 4000U, 1, 50.0);
    UFSD_DINODE  d;
    unsigned     before_mkdir, i, fsize;
    char         path[48];
    UFSDLIST     st;

    CHECK(ufs != NULL, "directory: session and /w");
    if (!ufs) return;
    before_mkdir = g_disk.sb.total_freeblock;
    CHECK_EQ(ufs_mkdir(ufs, "/d"), UFSD_RC_OK, "directory: mkdir /d");

    /* 8 entries per 512-byte block, 2 taken by "." and "..": 16 direct
    ** blocks hold 126 more entries. */
    CHECK_EQ(create_entries(ufs, "e", 0, 300), 0,
             "directory: 300 entries created (past the 16 direct blocks)");
    CHECK_EQ(inode_of(ufs, "/d", &d), 0, "directory: inode readable");
    CHECK(d.addr[16] != 0, "directory: the single indirect block is in use");
    CHECK_EQ(missing_entries(ufs, "e", 0, 300, 1), 0,
             "directory: all 300 entries found by lookup");
    CHECK_EQ(list_entries(ufs, "/d"), 302U,
             "directory: a listing shows all 300 entries and . and ..");

    /* Past 16 + 128 blocks: the double indirect block. */
    CHECK_EQ(create_entries(ufs, "e", 300, 1300), 0,
             "directory: 1300 entries created (past the single indirect block)");
    CHECK_EQ(inode_of(ufs, "/d", &d), 0, "directory: inode readable");
    CHECK(d.addr[17] != 0, "directory: the double indirect block is in use");
    CHECK_EQ(missing_entries(ufs, "e", 0, 1300, 1), 0,
             "directory: all 1300 entries found by lookup");
    CHECK_EQ(list_entries(ufs, "/d"), 1302U,
             "directory: a listing shows all 1300 entries and . and ..");
    CHECK_EQ(ufs_stat(ufs, "/d/e9999", &st) != UFSD_RC_OK, 1,
             "directory: a name that is not there is not found");
    audit_clean("directory");

    /* Remove every second entry; the freed slots are reused, the
    ** directory does not grow. */
    fsize = d.filesize;
    for (i = 0; i < 1300; i += 2) {
        ename(path, sizeof path, "e", i);
        if (ufs_remove(ufs, path) != UFSD_RC_OK) break;
    }
    CHECK_EQ(i, 1300U, "directory: every second entry removed");
    CHECK_EQ(missing_entries(ufs, "e", 1, 1300, 2), 0,
             "directory: the other half is still found");
    CHECK_EQ(ufs_stat(ufs, "/d/e0000", &st) != UFSD_RC_OK, 1,
             "directory: a removed entry is gone");
    CHECK_EQ(create_entries(ufs, "n", 0, 650), 0,
             "directory: 650 entries into the freed slots");
    CHECK_EQ(inode_of(ufs, "/d", &d), 0, "directory: inode readable");
    CHECK_EQ(d.filesize, fsize, "directory: the freed slots were reused");
    CHECK_EQ(list_entries(ufs, "/d"), 1302U,
             "directory: 650 + 650 entries and . and ..");

    /* rmdir refuses while there are entries, then works. */
    CHECK_EQ(ufs_rmdir(ufs, "/d") != UFSD_RC_OK, 1,
             "directory: rmdir of a directory with entries is refused");
    for (i = 1; i < 1300; i += 2) {
        ename(path, sizeof path, "e", i);
        if (ufs_remove(ufs, path) != UFSD_RC_OK) break;
    }
    CHECK_EQ(i, 1301U, "directory: the rest of the old entries removed");
    for (i = 0; i < 650; i++) {
        ename(path, sizeof path, "n", i);
        if (ufs_remove(ufs, path) != UFSD_RC_OK) break;
    }
    CHECK_EQ(i, 650U, "directory: the new entries removed");
    CHECK_EQ(list_entries(ufs, "/d"), 2U, "directory: only . and .. left");
    CHECK_EQ(ufs_rmdir(ufs, "/d"), UFSD_RC_OK, "directory: rmdir");
    CHECK_EQ(g_disk.sb.total_freeblock, before_mkdir,
             "directory: every block of the directory is given back");
    audit_clean("directory after rmdir");
    ufsfree(&ufs);
}

/* ============================================================
** The volume fills up while the chain is built
** ============================================================ */

/* A file of `boundary` blocks, then one more block, with `left` free blocks
** when the last block is asked for.  The block at the boundary needs `need`
** blocks (indirect blocks and the data block). */
static void
chain_full(unsigned boundary, unsigned need, unsigned left)
{
    UFS           *ufs = start(512U, 700U, 0, 50.0);
    unsigned char *data = (unsigned char *)calloc(1, 4096U);
    unsigned       w = 99, total0, total1, taken;
    unsigned       setup = boundary + 1U + (boundary > 144U ? 2U + (boundary - 272U) / 128U : 0U);
    int            fd, rc, i;
    char           label[80];
    AUDIT          a;

    snprintf(label, sizeof label, "chain full (boundary %u, %u of %u free)",
             boundary, left, need);
    CHECK(ufs != NULL, "chain full: session and /w");
    if (!ufs) return;

    /* The file up to the boundary holds its data blocks, the single indirect
    ** block, and for the second boundary the double and two single blocks
    ** (the single indirect block is counted in `setup` already). */
    /* Both names exist before the volume is filled: a name that has to be
    ** added later might need a directory block of its own. */
    srv_close(srv_open("/w/z0"));
    srv_close(srv_open("/w/t"));
    leave_free(setup + left);
    CHECK_EQ(unreferenced_blocks(), setup + left, "chain full: volume prepared");

    fd = srv_open("/w/t");
    rc = UFSD_RC_OK;
    for (i = 0; i < (int)boundary / 8 && rc == UFSD_RC_OK; i++)
        rc = srv_write(fd, data, 4096U, &w);
    CHECK_EQ(rc, UFSD_RC_OK, "chain full: the file is written up to the boundary");
    CHECK_EQ(unreferenced_blocks(), left, "chain full: free blocks as planned");

    total0 = g_disk.sb.total_freeblock;
    rc = srv_write(fd, data, 512U, &w);
    srv_close(fd);
    total1 = g_disk.sb.total_freeblock;

    if (left >= need) {
        snprintf(label, sizeof label, "chain full (boundary %u, %u of %u free): "
                 "the block is written", boundary, left, need);
        CHECK_EQ(rc, UFSD_RC_OK, label);
        CHECK_EQ(w, 512U, "chain full: all 512 bytes");
        CHECK_EQ(unreferenced_blocks(), left - need, "chain full: blocks taken");
    } else {
        snprintf(label, sizeof label, "chain full (boundary %u, %u of %u free): "
                 "the block is refused", boundary, left, need);
        CHECK_EQ(rc, UFSD_RC_NOSPACE, label);
        CHECK_EQ(w, 0, "chain full: nothing written");
        CHECK_EQ(total1, total0, "chain full: the failing call took no block");
        CHECK_EQ(unreferenced_blocks(), left, "chain full: no block referenced");
        /* Nothing leaked: the blocks that were free can all be had. */
        g_disk.sb.nfreeblock = 0;
        taken = take_all();
        CHECK_EQ(taken, left, "chain full: every free block can still be had");
    }
    audit(&a);
    CHECK_EQ(a.shared, 0, "chain full: no block referenced twice");
    CHECK_EQ(a.cache_used, 0, "chain full: no free-cache block is in use");
    free(data);
    ufsfree(&ufs);
}

static void
test_chain_full(void)
{
    unsigned left;

    for (left = 0; left <= 3U; left++)
        chain_full(144U, 3U, left);       /* double + single + data    */
    for (left = 0; left <= 2U; left++)
        chain_full(272U, 2U, left);       /* second single + data      */
}

/* ============================================================
** The block-range truncation helper
** ============================================================ */

/* Blocks a file of k data blocks holds, 512-byte blocks (n = 128). */
static unsigned
blocks_for(unsigned k)
{
    unsigned held = k;

    if (k > 16U) held += 1U;                           /* single indirect */
    if (k > 144U) held += 1U + (k - 144U + 127U) / 128U;  /* double + singles */
    return held;
}

static void
truncate_to(unsigned k)
{
    UFS         *ufs = start(512U, 3000U, 1, 50.0);
    UFSDLIST     st;
    UFSD_DINODE  d;
    unsigned     before, held, expect;
    char         msg[160];

    snprintf(msg, sizeof msg, "free from %u: session and /w", k);
    CHECK(ufs != NULL, msg);
    if (!ufs) return;

    before = g_disk.sb.total_freeblock;
    CHECK_EQ(put_file(ufs, "/w/t", 400U * 512U, 9), 400U * 512U, "free from: written");
    CHECK_EQ(ufs_stat(ufs, "/w/t", &st), UFSD_RC_OK, "free from: stat");
    CHECK_EQ(ufsd_ino_read(&g_disk, st.inode_number, &d), UFSD_RC_OK,
             "free from: inode read");

    CHECK_EQ(ufsd_bmap_free_from(&g_disk, &d, k), UFSD_RC_OK, "free from: ran");
    if (k < 400U) d.filesize = k * 512U;
    CHECK_EQ(ufsd_ino_write(&g_disk, st.inode_number, &d), UFSD_RC_OK,
             "free from: inode written");

    expect = blocks_for(k < 400U ? k : 400U);
    held   = held_blocks(&d);
    snprintf(msg, sizeof msg, "free from %u: the inode holds %u blocks", k, expect);
    CHECK_EQ(held, expect, msg);
    snprintf(msg, sizeof msg, "free from %u: the others went to the free count", k);
    CHECK_EQ(g_disk.sb.total_freeblock, before - expect, msg);
    snprintf(msg, sizeof msg, "free from %u: single indirect block iff past 16", k);
    CHECK_EQ(d.addr[16] != 0, k > 16U, msg);
    snprintf(msg, sizeof msg, "free from %u: double indirect block iff past 144", k);
    CHECK_EQ(d.addr[17] != 0, k > 144U, msg);
    snprintf(msg, sizeof msg, "free from %u: what is left reads back", k);
    CHECK_EQ(check_file(ufs, "/w/t", (k < 400U ? k : 400U) * 512U, 9), 0, msg);
    audit_clean("free from");

    /* Again from the same index: nothing more to do. */
    CHECK_EQ(ufsd_bmap_free_from(&g_disk, &d, k), UFSD_RC_OK, "free from: again");
    CHECK_EQ(held_blocks(&d), expect, "free from: again changes nothing");
    CHECK_EQ(g_disk.sb.total_freeblock, before - expect,
             "free from: again frees nothing");

    CHECK_EQ(ufs_remove(ufs, "/w/t"), UFSD_RC_OK, "free from: removed");
    CHECK_EQ(g_disk.sb.total_freeblock, before, "free from: the rest goes with it");
    ufsfree(&ufs);
}

static void
test_free_from(void)
{
    static const unsigned at[] = { 5000, 400, 399, 300, 273, 272, 271, 150,
                                   145, 144, 143, 100, 17, 16, 15, 1, 0 };
    unsigned i;

    for (i = 0; i < sizeof at / sizeof at[0]; i++)
        truncate_to(at[i]);
}

/* An indirect block that cannot be read keeps its pointer: what is behind it
** stays reachable, and the helper says so. */
static void
test_indirect_unreadable(void)
{
    UFSD_DINODE d;
    unsigned    phys = 7;
    UFS        *ufs = start(512U, 3000U, 1, 50.0);

    CHECK(ufs != NULL, "unreadable: session");
    if (!ufs) return;

    memset(&d, 0, sizeof d);
    d.addr[16] = g_nblk + 5U;
    CHECK_EQ(ufsd_bmap_resolve(&g_disk, &d, 20U, &phys), UFSD_RC_IO,
             "unreadable: resolve through a bad single indirect block");
    CHECK_EQ(phys, 0, "unreadable: and gives no block");
    CHECK_EQ(ufsd_bmap_free_all(&g_disk, &d), UFSD_RC_IO,
             "unreadable: free_all through a bad single indirect block");
    CHECK_EQ(d.addr[16], g_nblk + 5U, "unreadable: the pointer is kept");

    memset(&d, 0, sizeof d);
    d.addr[17] = g_nblk + 5U;
    CHECK_EQ(ufsd_bmap_resolve(&g_disk, &d, 200U, &phys), UFSD_RC_IO,
             "unreadable: resolve through a bad double indirect block");
    CHECK_EQ(ufsd_bmap_free_from(&g_disk, &d, 150U), UFSD_RC_IO,
             "unreadable: free_from through a bad double indirect block");
    CHECK_EQ(d.addr[17], g_nblk + 5U, "unreadable: the pointer is kept");

    /* A double indirect block that lists a good and a bad single indirect
    ** block: the read error comes before anything is given back. */
    {
        unsigned  base = g_disk.sb.datablock_start;
        unsigned *dbl  = (unsigned *)sector(base + 10U);
        unsigned *sgl  = (unsigned *)sector(base + 11U);
        unsigned  tf   = g_disk.sb.total_freeblock;

        memset(&d, 0, sizeof d);
        d.addr[0]  = base + 20U;
        d.addr[16] = base + 12U;
        d.addr[17] = base + 10U;
        memset(sector(base + 12U), 0, g_blk);
        ((unsigned *)sector(base + 12U))[0] = base + 21U;
        memset(dbl, 0, g_blk);
        memset(sgl, 0, g_blk);
        sgl[0] = base + 22U;
        sgl[1] = base + 23U;
        dbl[3] = base + 11U;
        dbl[5] = g_nblk + 9U;
        CHECK_EQ(ufsd_bmap_free_all(&g_disk, &d), UFSD_RC_IO,
                 "unreadable: free_all through a bad single under the double");
        CHECK_EQ(g_disk.sb.total_freeblock, tf,
                 "unreadable: no block was given back");
        CHECK_EQ(d.addr[0], base + 20U, "unreadable: the direct block stays");
        CHECK_EQ(d.addr[16], base + 12U, "unreadable: the single block stays");
        CHECK_EQ(d.addr[17], base + 10U, "unreadable: the double block stays");
        CHECK_EQ(dbl[3], base + 11U, "unreadable: the good single stays listed");
        CHECK_EQ(sgl[0], base + 22U, "unreadable: and its entries stay");
    }
    ufsfree(&ufs);
}

/* ============================================================
** 100 MB, 4 KB blocks
** ============================================================ */

static void
test_100mb(void)
{
    enum { MB100 = 100 * 1024 * 1024 };
    UFS         *ufs = start(4096U, 26000U, 1, 1.0);
    UFSD_DINODE  d;
    unsigned     before, free0, taken;
    unsigned     held;

    CHECK(ufs != NULL, "100 MB: session and /w");
    if (!ufs) return;
    before = g_disk.sb.total_freeblock;

    CHECK_EQ(put_file(ufs, "/w/big", MB100, 11), (unsigned)MB100,
             "100 MB: written");
    CHECK_EQ(inode_of(ufs, "/w/big", &d), 0, "100 MB: inode readable");
    CHECK_EQ(d.filesize, (unsigned)MB100, "100 MB: size");
    held = held_blocks(&d);
    /* 25600 data blocks; 16 direct, 1024 single, 24560 double = 24 single
    ** blocks under the double; plus the single and the double block. */
    CHECK_EQ(held, 25600U + 1U + 1U + 24U, "100 MB: data and indirect blocks");
    CHECK_EQ(check_file(ufs, "/w/big", MB100, 11), 0, "100 MB: read back as written");
    audit_clean("100 MB");

    CHECK_EQ(ufs_remove(ufs, "/w/big"), UFSD_RC_OK, "100 MB: removed");
    CHECK_EQ(g_disk.sb.total_freeblock, before, "100 MB: every block given back");

    /* A scan finds every free block free, and none twice: a file that takes
    ** the whole volume gets exactly the blocks no inode holds. */
    CHECK_EQ(ufsd_sb_rebuild_free(&g_disk), UFSD_RC_OK, "100 MB: REBUILD");
    free0 = unreferenced_blocks();
    taken = put_file(ufs, "/w/fill", 120U * 1024U * 1024U, 12);
    CHECK_EQ(inode_of(ufs, "/w/fill", &d), 0, "100 MB: fill inode readable");
    printf("  100 MB: %u blocks free, the filler file got %u bytes\n", free0, taken);
    CHECK_EQ(held_blocks(&d), free0, "100 MB: the filler file got every free block");
    CHECK_EQ(unreferenced_blocks(), 0, "100 MB: none left");
    CHECK_EQ(check_file(ufs, "/w/fill", taken, 12), 0, "100 MB: the filler file reads back");
    audit_clean("100 MB, after the fill");
    ufsfree(&ufs);
}

/* filesize is 32 bits: a write that would pass it is refused, not wrapped. */
static void
test_filesize_limit(void)
{
    UFS           *ufs = start(4096U, 400U, 1, 10.0);
    unsigned char *data = (unsigned char *)calloc(1, 4096U);
    unsigned       w = 99, before;
    int            fd, rc;
    UFSD_DINODE    d;

    CHECK(ufs != NULL, "filesize limit: session and /w");
    if (!ufs) return;
    fd = srv_open("/w/huge");
    CHECK(fd >= 0, "filesize limit: opened");
    g_gfiles[g_sess.fd_table[fd].gfile_idx].position = 0xFFFFFF00U;
    before = g_disk.sb.total_freeblock;
    rc = srv_write(fd, data, 4096U, &w);
    srv_close(fd);
    CHECK(rc != UFSD_RC_OK, "filesize limit: a write past 4 GB is refused");
    CHECK_EQ(w, 0, "filesize limit: nothing written");
    CHECK_EQ(g_disk.sb.total_freeblock, before, "filesize limit: no block taken");
    CHECK_EQ(inode_of(ufs, "/w/huge", &d), 0, "filesize limit: inode readable");
    CHECK_EQ(d.filesize, 0, "filesize limit: the size did not change");
    free(data);
    ufsfree(&ufs);
}

int
main(void)
{
    printf("TSTUFSDI: double indirect blocks, directories (#211)\n");
    test_boundary();
    test_remove_gives_back();
    test_directory_growth();
    test_chain_full();
    test_filesize_limit();
    test_free_from();
    test_indirect_unreadable();
    test_100mb();
    return mbt_test_summary("TSTUFSDI");
}
