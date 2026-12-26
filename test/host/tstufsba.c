/* TSTUFSBA.C - no block is handed out twice (#169, #171)
**
** Host-only.  A client writes files through libufs; the request goes to the
** real file layer (src/ufsd#fil.c), directory layer (src/ufsd#dir.c), inode
** layer (src/ufsd#ino.c) and superblock/allocator (src/ufsd#sbl.c).  Only the
** two ends are stand-ins: iefssreq() below plays the SSI router and
** ufsd_dispatch's response copying, and ufsd_blk_read/write keep the volume
** in a RAM image.  The volume is formatted the way UFSFMT does it, from
** ufsfmt_geometry().
**
** The property under test: after every batch of writes
**
**   - each block read back equals the block written,
**   - no block is referenced by two inodes (data blocks and indirect blocks),
**   - no block in the superblock's free cache is referenced by an inode, and
**     none is in the cache twice.
**
** Why it failed: the free block scan only counts the blocks an inode on disk
** points to.  do_fwrite keeps the blocks it assigns in its in-memory copy of
** the inode until the call ends, and the block alloc just popped is in no
** inode at all, so a scan that ran inside the alloc handed those blocks out
** again.  The scan runs whenever the cache cannot be refilled from a V7 chain
** block: on a volume whose chain is gone (formatted by an old UFSD, or after
** the first scan), and after blocks were freed.  Both volume states are run.
**
** libufs sends at most 4096 bytes per call, and the server refuses a count
** above the 4096 bytes of a request buffer.  A call still takes several
** blocks whenever the volume's block size is below 4096 (eight blocks of 512
** bytes per call, direct and indirect) or the call does not start on a block
** boundary (two blocks of 4096), so those are run as well.  test_full_volume()
** runs a call into a volume with fewer free blocks than the call needs.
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
#include <ext/time64.h>
#include <ibm/mvs/iefssobh.h>
#include <mvs/subsys.h>

#define MAXBLK    4096U
#define TOKEN     1U

static unsigned char *g_img;
static unsigned       g_nblk;
static unsigned       g_blk;            /* block size of the volume         */
static unsigned       g_scans;          /* UFSD070I: free block scans run   */
static uclock64_t     g_clock;          /* what the TOD clock shows         */

/* ============================================================
** Stand-ins below the file layer
** ============================================================ */

/* Two further volumes, mounted only by the test of the disk table. */
static UFSD_DISK      g_more[2];
static unsigned char *g_more_img[2];

static unsigned char *
image_of(const UFSD_DISK *disk)
{
    if (disk == &g_more[0]) return g_more_img[0];
    if (disk == &g_more[1]) return g_more_img[1];
    return g_img;
}

/* One sector whose reads or writes fail; 0: none (block 0 is never used). */
static unsigned g_bad_read;
static unsigned g_bad_write;

/* Which read, write or allocation of the server fails: counted from 1,
** 0 is none.  g_hits says that the run got that far.  The allocations of the
** superblock layer are counted only with g_sb_counts. */
static unsigned g_fail_read;
static unsigned g_fail_write;
static unsigned g_fail_alloc;
static unsigned g_reads;
static unsigned g_writes;
static unsigned g_allocs;
static unsigned g_hits;
static int      g_sb_counts;

void *cl_malloc(size_t n);
void *cl_calloc(size_t n, size_t size);
void *cl_sb_malloc(size_t n);
void *cl_sb_calloc(size_t n, size_t size);

static int
no_storage(void)
{
    if (g_fail_alloc == 0) return 0;
    g_allocs++;
    if (g_allocs != g_fail_alloc) return 0;
    g_hits++;
    return 1;
}

void *
cl_malloc(size_t n)
{
    return no_storage() ? NULL : malloc(n);
}

void *
cl_calloc(size_t n, size_t size)
{
    return no_storage() ? NULL : calloc(n, size);
}

void *
cl_sb_malloc(size_t n)
{
    return g_sb_counts && no_storage() ? NULL : malloc(n);
}

void *
cl_sb_calloc(size_t n, size_t size)
{
    return g_sb_counts && no_storage() ? NULL : calloc(n, size);
}

int
ufsd_blk_read(UFSD_DISK *disk, unsigned sector, void *buf)
{
    if (sector >= g_nblk) return UFSD_RC_IO;
    if (g_bad_read != 0 && sector == g_bad_read) return UFSD_RC_IO;
    if (g_fail_read != 0) {
        g_reads++;
        if (g_reads == g_fail_read) {
            g_hits++;
            return UFSD_RC_IO;
        }
    }
    memcpy(buf, image_of(disk) + (size_t)sector * g_blk, g_blk);
    return UFSD_RC_OK;
}

int
ufsd_blk_write(UFSD_DISK *disk, unsigned sector, void *buf)
{
    if (sector >= g_nblk) return UFSD_RC_IO;
    if (g_bad_write != 0 && sector == g_bad_write) return UFSD_RC_IO;
    if (g_fail_write != 0) {
        g_writes++;
        if (g_writes == g_fail_write) {
            g_hits++;
            return UFSD_RC_IO;
        }
    }
    memcpy(image_of(disk) + (size_t)sector * g_blk, buf, g_blk);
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

/* What src/ufsd#ses.c needs and these tests do not reach, or do not check. */
uclock64_t uclock64(void) { return g_clock; }
int __super(unsigned char k, unsigned char *s) { (void)k; (void)s; return 0; }
int __prob(unsigned char k, unsigned char *s)  { (void)k; (void)s; return 0; }
void ufsd_trace(UFSD_ANCHOR *a, unsigned short f, unsigned x, unsigned short r)
{ (void)a; (void)f; (void)x; (void)r; }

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
format(unsigned blksize, unsigned nblk, int chain)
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

    rc = ufsfmt_geometry(&g, nblk, g_blk, 50.0);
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

/* libufs: what it holds (lballoc.c) and what it sends. */
void *lb_calloc(size_t n, size_t size);
void  lb_free(void *p);

static int      g_lb_fail;      /* the next calloc() of libufs fails        */
static int      g_lb_live;      /* what libufs holds                        */
static unsigned g_lb_sent;      /* requests that left the library           */
static int      g_short;        /* cut the answer of an open                */

void *
lb_calloc(size_t n, size_t size)
{
    void *p;

    if (g_lb_fail) return NULL;
    p = calloc(n, size);
    if (p != NULL) g_lb_live++;
    return p;
}

void
lb_free(void *p)
{
    if (p != NULL) g_lb_live--;
    free(p);
}

int
iefssreq(SSOB *ssob)
{
    UFSSSOB *u = (UFSSSOB *)ssob->SSOBINDV;
    int      rc;

    g_lb_sent++;
    rc = serve(u);
    if (g_short && u->func == UFSREQ_FOPEN) u->data_len = 0U;
    return rc;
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

/* Counts, in refs[], every block the inode points to: direct, indirect, and
** the entries of the indirect block. */
static void
count_refs(unsigned char *refs, const UFSD_DINODE *d)
{
    unsigned ind[MAXBLK / 4U];
    unsigned i;

    for (i = 0; i < 17U; i++)               /* 16 direct + the indirect */
        if (d->addr[i] != 0 && d->addr[i] < g_nblk) refs[d->addr[i]]++;
    if (d->addr[16] == 0 || d->addr[16] >= g_nblk) return;
    memcpy(ind, sector(d->addr[16]), g_blk);
    for (i = 0; i < g_blk / 4U; i++)
        if (ind[i] != 0 && ind[i] < g_nblk) refs[ind[i]]++;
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

/* ============================================================
** What a test run is made of
** ============================================================ */

typedef struct run {
    const char *label;
    unsigned    blksize;    /* volume block size                        */
    unsigned    nblk;       /* volume size in blocks                    */
    int         chain;      /* volume carries the V7 free chain         */
    int         nfiles;
    unsigned    fbytes;     /* bytes per file                           */
    unsigned    chunk;      /* bytes per ufs_fwrite call                */
    unsigned    skew;       /* a first call of this many bytes, so the
                            ** calls that follow start off a boundary  */
} RUN;

static void
note_worst(AUDIT *worst, const AUDIT *a)
{
    if (a->shared      > worst->shared)      worst->shared      = a->shared;
    if (a->cache_used  > worst->cache_used)  worst->cache_used  = a->cache_used;
    if (a->cache_twice > worst->cache_twice) worst->cache_twice = a->cache_twice;
}

static void
write_file(UFS *ufs, const RUN *r, int i, unsigned char *want,
           unsigned *errors)
{
    UFSFILE *fp;
    char     path[32];
    unsigned off = 0, n;

    fill(want, r->fbytes, i, 1);
    snprintf(path, sizeof path, "/w/t%d", i);
    fp = ufs_fopen(ufs, path, "w");
    if (!fp) { (*errors)++; return; }
    while (off < r->fbytes) {
        n = off == 0 && r->skew != 0 ? r->skew : r->chunk;
        if (n > r->fbytes - off) n = r->fbytes - off;
        if (ufs_fwrite(want + off, 1, n, fp) < n) {
            (*errors)++;
            break;
        }
        off += n;
    }
    ufs_fclose(&fp);
}

/* Reads file i back and returns the number of blocks that differ. */
static unsigned
verify_file(UFS *ufs, const RUN *r, int i, unsigned char *buf,
            unsigned char *want, unsigned *errors)
{
    UFSFILE *fp;
    char     path[32];
    unsigned got = 0, n, b, bad = 0;

    fill(want, r->fbytes, i, 1);
    snprintf(path, sizeof path, "/w/t%d", i);
    fp = ufs_fopen(ufs, path, "r");
    if (!fp) { (*errors)++; return 0; }
    while (got < r->fbytes) {
        n = ufs_fread(buf + got, 1, r->fbytes - got, fp);
        if (n == 0) break;
        got += n;
    }
    ufs_fclose(&fp);
    if (got != r->fbytes) (*errors)++;
    for (b = 0; b * g_blk < r->fbytes; b++)
        if (memcmp(buf + (size_t)b * g_blk, want + (size_t)b * g_blk,
                   g_blk) != 0)
            bad++;
    return bad;
}

/* Writes the files in batches; each batch is audited, read back block by
** block and removed.  Returns the number of blocks that read back wrong. */
static unsigned
run_files(UFS *ufs, const RUN *r, AUDIT *worst, unsigned *errors)
{
    unsigned char *buf  = (unsigned char *)malloc(r->fbytes);
    unsigned char *want = (unsigned char *)malloc(r->fbytes);
    unsigned       bad = 0;
    int            b0, i, end;
    char           path[32];
    AUDIT          a;

    memset(worst, 0, sizeof *worst);
    for (b0 = 0; b0 < r->nfiles; b0 += 20) {
        end = b0 + 20 < r->nfiles ? b0 + 20 : r->nfiles;
        for (i = b0; i < end; i++)
            write_file(ufs, r, i, want, errors);

        audit(&a);
        note_worst(worst, &a);

        for (i = b0; i < end; i++)
            bad += verify_file(ufs, r, i, buf, want, errors);

        for (i = b0; i < end; i++) {
            snprintf(path, sizeof path, "/w/t%d", i);
            if (ufs_remove(ufs, path) != UFSD_RC_OK) (*errors)++;
        }
    }
    free(buf);
    free(want);
    return bad;
}

static UFS *
start(unsigned blksize, unsigned nblk, int chain)
{
    UFS *ufs;

    format(blksize, nblk, chain);
    ufs = ufsnew();
    if (ufs == NULL) return NULL;
    if (ufs_mkdir(ufs, "/w") != UFSD_RC_OK) {
        ufsfree(&ufs);
        return NULL;
    }
    return ufs;
}

static void
scenario(const RUN *r)
{
    char     msg[160];
    UFS     *ufs = start(r->blksize, r->nblk, r->chain);
    AUDIT    a;
    unsigned errors = 0, bad;

    CHECK(ufs != NULL, "session and /w");
    if (ufs == NULL) return;

    bad = run_files(ufs, r, &a, &errors);
    printf("  %s: %u scans, %u wrong blocks, %u shared, %u cached+used, "
           "%u cached twice, %u errors\n",
           r->label, g_scans, bad, a.shared, a.cache_used, a.cache_twice,
           errors);

    snprintf(msg, sizeof msg, "%s: no request failed", r->label);
    CHECK_EQ(errors, 0, msg);
    snprintf(msg, sizeof msg, "%s: every block reads back as written", r->label);
    CHECK_EQ(bad, 0, msg);
    snprintf(msg, sizeof msg, "%s: no block referenced twice", r->label);
    CHECK_EQ(a.shared, 0, msg);
    snprintf(msg, sizeof msg, "%s: no free-cache block is in use", r->label);
    CHECK_EQ(a.cache_used, 0, msg);
    snprintf(msg, sizeof msg, "%s: no block in the free cache twice", r->label);
    CHECK_EQ(a.cache_twice, 0, msg);
    if (!r->chain) {
        snprintf(msg, sizeof msg, "%s: the scan path ran", r->label);
        CHECK(g_scans > 0, msg);
    }
    ufsfree(&ufs);
}

#define KB32   32768U
#define KB96   98304U

static void
test_libufs_calls(void)
{
    static const RUN runs[] = {
        /* 4096-byte blocks: one block per call, 200 files of 8 blocks.  */
        { "4K blocks, chain, calls of 200",    4096, 1400, 1, 200, KB32,  200, 0 },
        { "4K blocks, no chain, calls of 200", 4096, 1400, 0, 200, KB32,  200, 0 },
        { "4K blocks, chain, calls of 256",    4096, 1400, 1, 200, KB32,  256, 0 },
        { "4K blocks, no chain, calls of 256", 4096, 1400, 0, 200, KB32,  256, 0 },
        { "4K blocks, chain, calls of 3000",   4096, 1400, 1, 200, KB32, 3000, 0 },
        { "4K blocks, no chain, calls of 3000",4096, 1400, 0, 200, KB32, 3000, 0 },
        { "4K blocks, chain, calls of 4096",   4096, 1400, 1, 200, KB32, 4096, 0 },
        { "4K blocks, no chain, calls of 4096",4096, 1400, 0, 200, KB32, 4096, 0 },
        /* 24 blocks per file: the indirect block comes into play.       */
        { "4K blocks, no chain, 24-block files, calls of 4096",
                                               4096, 1400, 0,  40, KB96, 4096, 0 },
        /* calls off a block boundary: every call takes two blocks.      */
        { "4K blocks, no chain, calls of 4096 off the boundary",
                                               4096, 1400, 0, 200, KB32, 4096, 100 },
        /* 512-byte blocks: every call of 4096 takes eight blocks, and a
        ** 32 KB file is 64 blocks, direct and indirect.                 */
        { "512-byte blocks, chain, calls of 4096",
                                                512, 8000, 1, 200, KB32, 4096, 0 },
        { "512-byte blocks, no chain, calls of 4096",
                                                512, 8000, 0, 200, KB32, 4096, 0 },
        { "512-byte blocks, no chain, calls of 4096 off the boundary",
                                                512, 8000, 0, 200, KB32, 4096, 100 },
    };
    unsigned i;

    for (i = 0; i < sizeof runs / sizeof runs[0]; i++)
        scenario(&runs[i]);
}

/* ============================================================
** Calls on the wire, below libufs
** ============================================================ */

static unsigned unreferenced_blocks(void);
/* The request calls below, for a session of the test's choice. */
static unsigned g_rlen;         /* the length of the last answer */

static int
srv_call(UFSD_SESSION *sess, unsigned func, const void *data, unsigned len,
         UFSBUF *buf, char *resp)
{
    UFSREQ  *req = (UFSREQ *)calloc(1, sizeof *req);
    unsigned rlen = 0;
    int      rc;

    memcpy(req->eye, "UFSREQ__", 8);
    req->func          = func;
    req->session_token = sess->token;
    req->data_len      = len;
    memcpy(req->data, data, len);
    req->buf = buf;

    memset(resp, 0, UFSREQ_MAX_INLINE);
    rc = ufsd_fil_dispatch(&g_anchor, sess, req, resp, &rlen);
    g_rlen = rlen;
    free(req);
    return rc;
}

static int
srv_open_as(UFSD_SESSION *sess, const char *path, unsigned mode)
{
    char data[64];
    char resp[UFSREQ_MAX_INLINE];
    int  rc;

    memcpy(data, &mode, sizeof mode);
    strcpy(data + 4, path);
    rc = srv_call(sess, UFSREQ_FOPEN, data, 4U + (unsigned)strlen(path) + 1U,
                  NULL, resp);
    return rc == UFSD_RC_OK ? *(int *)resp : -1;
}

static int
srv_open(const char *path)
{
    return srv_open_as(&g_sess, path, UFSD_OPEN_WRITE);
}

static int
srv_close_as(UFSD_SESSION *sess, int fd)
{
    unsigned data = (unsigned)fd;
    char     resp[UFSREQ_MAX_INLINE];

    return srv_call(sess, UFSREQ_FCLOSE, &data, sizeof data, NULL, resp);
}

static void
srv_close(int fd)
{
    srv_close_as(&g_sess, fd);
}

/* One FWRITE of `count` bytes; the request buffer holds 4096.  Returns the
** rc; *written is the byte count the server answers. */
static int
srv_write_as(UFSD_SESSION *sess, int fd, const unsigned char *data,
             unsigned count, unsigned *written)
{
    UFSBUF  *buf = (UFSBUF *)calloc(1, sizeof *buf);
    unsigned hdr[2];
    char     resp[UFSREQ_MAX_INLINE];
    int      rc;

    hdr[0] = (unsigned)fd;
    hdr[1] = count;
    memcpy(buf->data, data,
           count < sizeof buf->data ? count : sizeof buf->data);
    rc = srv_call(sess, UFSREQ_FWRITE, hdr, sizeof hdr, buf, resp);
    *written = *(unsigned *)resp;
    free(buf);
    return rc;
}

static int
srv_write(int fd, const unsigned char *data, unsigned count,
          unsigned *written)
{
    return srv_write_as(&g_sess, fd, data, count, written);
}

/* One FREAD into `data`.  Returns the rc; *got is the byte count the server
** answers. */
static int
srv_read_rc(UFSD_SESSION *sess, int fd, unsigned char *data, unsigned count,
            unsigned *got)
{
    UFSBUF  *buf = (UFSBUF *)calloc(1, sizeof *buf);
    unsigned hdr[2];
    char     resp[UFSREQ_MAX_INLINE];
    unsigned n;
    int      rc;

    hdr[0] = (unsigned)fd;
    hdr[1] = count;
    rc = srv_call(sess, UFSREQ_FREAD, hdr, sizeof hdr, buf, resp);
    n  = *(unsigned *)resp;
    if (rc == UFSD_RC_OK) {
        /* a length of 4: the data is in the staging buffer; a server
        ** short of storage answers inline instead */
        if (count > UFSREQ_MAX_INLINE - 4U && g_rlen == 4U) {
            char *stg = *(char **)(resp + 4);

            if (n > 0U) memcpy(data, stg, n);
            free(stg);
        } else {
            memcpy(data, resp + 4, n);
        }
    }
    free(buf);
    *got = n;
    return rc;
}

/* One FREAD into `data`; returns the number of bytes read, 0 on an error. */
static unsigned
srv_read_as(UFSD_SESSION *sess, int fd, unsigned char *data, unsigned count)
{
    unsigned n = 0;

    return srv_read_rc(sess, fd, data, count, &n) == UFSD_RC_OK ? n : 0U;
}

/* One path request (MKDIR, REMOVE). */
static int
srv_path(UFSD_SESSION *sess, unsigned func, const char *path)
{
    char resp[UFSREQ_MAX_INLINE];

    return srv_call(sess, func, path, (unsigned)strlen(path) + 1U, NULL,
                    resp);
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

/* The request buffer holds 4096 bytes and the server holds the client to
** that.  If this limit ever goes, calls of many blocks become possible and
** the property tests above must grow to cover them. */
static void
test_oversize_refused(void)
{
    UFS           *ufs = start(4096U, 1400U, 0);
    unsigned char *data;
    unsigned       before, w = 99;
    int            fd, rc;

    CHECK(ufs != NULL, "oversize: session and /w");
    if (!ufs) return;
    data = (unsigned char *)calloc(1, 8192U);

    before = unreferenced_blocks();
    fd = srv_open("/w/big");
    rc = srv_write(fd, data, 8192U, &w);
    srv_close(fd);
    CHECK_EQ(rc, UFSD_RC_INVALID, "oversize: a count above 4096 is refused");
    CHECK_EQ(w, 0, "oversize: nothing is reported written");
    CHECK_EQ(unreferenced_blocks(), before, "oversize: no block was taken");
    ufsfree(&ufs);
    free(data);
}

/* A call that needs more blocks than are left stops with NOSPACE and keeps
** what it wrote; none of the blocks it took is handed out a second time. */
static void
test_full_volume(void)
{
    UFS            *ufs = start(512U, 400U, 0);
    unsigned char  *data;
    unsigned        w = 0, n = 0, nfile = 0;
    int             fd, rc;
    AUDIT           a;
    char            path[32];

    CHECK(ufs != NULL, "full volume: session and /w");
    if (!ufs) return;
    data = (unsigned char *)malloc(4096U);
    fill(data, 4096U, 1, 1);

    /* Leave exactly 5 blocks.  Files of 8 blocks stay direct-only; the
    ** blocks go one at a time so the count lands on 5. */
    while (unreferenced_blocks() > 5U && nfile < 100U) {
        snprintf(path, sizeof path, "/w/f%u", nfile++);
        fd = srv_open(path);
        for (n = 0; n < 8U && unreferenced_blocks() > 5U; n++) {
            rc = srv_write(fd, data, 512U, &w);
            if (rc != UFSD_RC_OK) break;
        }
        srv_close(fd);
    }
    g_disk.sb.nfreeblock = 0;                   /* the next alloc scans */
    CHECK_EQ(unreferenced_blocks(), 5, "full volume: 5 blocks left");

    fd = srv_open("/w/over");
    rc = srv_write(fd, data, 4096U, &w);
    srv_close(fd);
    printf("  full volume: 8 blocks asked, 5 left: rc %d, %u bytes written\n",
           rc, w);
    CHECK_EQ(rc, UFSD_RC_NOSPACE, "full volume: the call ends with NOSPACE");
    CHECK_EQ(w, 5U * 512U, "full volume: exactly the 5 free blocks written");
    CHECK_EQ(unreferenced_blocks(), 0, "full volume: no block left over");

    audit(&a);
    CHECK_EQ(a.shared, 0, "full volume: no block referenced twice");
    CHECK_EQ(a.cache_used, 0, "full volume: no free-cache block is in use");
    ufsfree(&ufs);
    free(data);
}

/* ============================================================
** A chain block handed out by the scan (#171)
** ============================================================ */

/* The scan fills the cache with the lowest free blocks of the volume, in
** ascending order, so the entry popped last is the lowest free block.  On
** a volume that carries the V7 chain, that block can be a chain block that
** is still intact on the disk, and the blocks it lists are the ones the
** scan handed out before it, or blocks that files took long ago.  When the
** cache empties on it, the allocator reads it as a chain and the blocks it
** lists are handed out a second time.
**
** The property is the same as above: after the writes no block is
** referenced twice and no block in the cache is in use.  Two ways into the
** scan on a chained volume: REBUILD (the operator path, which the 1.5.2
** release advised after the upgrade), and a cache that ran dry (the state
** an earlier release could leave in the superblock). */

static void
scenario_after_scan(const char *label, int rebuild)
{
    RUN      r = { "", 4096, 1400, 1, 200, KB32, 4096, 0 };
    UFS     *ufs = start(r.blksize, r.nblk, r.chain);
    AUDIT    a;
    char     msg[160];
    unsigned errors = 0;
    unsigned bad;

    r.label = label;
    snprintf(msg, sizeof msg, "%s: session and /w", label);
    CHECK(ufs != NULL, msg);
    if (ufs == NULL) return;

    if (rebuild) {
        snprintf(msg, sizeof msg, "%s: REBUILD ran", label);
        CHECK_EQ(ufsd_sb_rebuild_free(&g_disk), UFSD_RC_OK, msg);
    } else {
        g_disk.sb.nfreeblock = 0;           /* the next alloc scans */
    }

    bad = run_files(ufs, &r, &a, &errors);
    printf("  %s: %u scans, %u wrong blocks, %u shared, %u cached+used, "
           "%u cached twice, %u errors\n",
           label, g_scans, bad, a.shared, a.cache_used, a.cache_twice,
           errors);

    snprintf(msg, sizeof msg, "%s: no request failed", label);
    CHECK_EQ(errors, 0, msg);
    snprintf(msg, sizeof msg, "%s: every block reads back as written", label);
    CHECK_EQ(bad, 0, msg);
    snprintf(msg, sizeof msg, "%s: no block referenced twice", label);
    CHECK_EQ(a.shared, 0, msg);
    snprintf(msg, sizeof msg, "%s: no free-cache block is in use", label);
    CHECK_EQ(a.cache_used, 0, msg);
    snprintf(msg, sizeof msg, "%s: no block in the free cache twice", label);
    CHECK_EQ(a.cache_twice, 0, msg);
    ufsfree(&ufs);
}

/* REBUILD on a volume in use: the chain is consumed part of the way, so the
** next chain block is intact and lists blocks that are still free -- the
** lowest free blocks, which is exactly what the scan puts into the cache.
** Then files are removed (the cache overflows) and more are written. */
static void
test_rebuild_on_used_volume(void)
{
    static const char *label = "4K blocks, chain, REBUILD after 20 files";
    RUN            r = { "", 4096, 1400, 1, 60, KB32, 4096, 0 };
    UFS           *ufs = start(r.blksize, r.nblk, r.chain);
    unsigned char *buf;
    unsigned char *want;
    unsigned       errors = 0;
    unsigned       bad = 0;
    int            i;
    char           path[32];
    AUDIT          a;

    r.label = label;
    CHECK(ufs != NULL, "REBUILD after 20 files: session and /w");
    if (ufs == NULL) return;
    buf  = (unsigned char *)malloc(r.fbytes);
    want = (unsigned char *)malloc(r.fbytes);
    CHECK(buf != NULL && want != NULL, "REBUILD after 20 files: buffers");
    if (buf == NULL || want == NULL) {
        free(buf);
        free(want);
        ufsfree(&ufs);
        return;
    }

    for (i = 0; i < 20; i++) write_file(ufs, &r, i, want, &errors);
    CHECK_EQ(ufsd_sb_rebuild_free(&g_disk), UFSD_RC_OK,
             "REBUILD after 20 files: REBUILD ran");
    for (i = 0; i < 10; i++) {
        snprintf(path, sizeof path, "/w/t%d", i);
        if (ufs_remove(ufs, path) != UFSD_RC_OK) errors++;
    }
    for (i = 20; i < r.nfiles; i++) write_file(ufs, &r, i, want, &errors);

    audit(&a);
    for (i = 10; i < r.nfiles; i++)
        bad += verify_file(ufs, &r, i, buf, want, &errors);
    printf("  %s: %u scans, %u wrong blocks, %u shared, %u cached+used, "
           "%u cached twice, %u errors\n",
           label, g_scans, bad, a.shared, a.cache_used, a.cache_twice,
           errors);

    CHECK_EQ(errors, 0, "REBUILD after 20 files: no request failed");
    CHECK_EQ(bad, 0, "REBUILD after 20 files: every block reads back as written");
    CHECK_EQ(a.shared, 0, "REBUILD after 20 files: no block referenced twice");
    CHECK_EQ(a.cache_used, 0, "REBUILD after 20 files: no free-cache block is in use");
    CHECK_EQ(a.cache_twice, 0, "REBUILD after 20 files: no block in the free cache twice");
    ufsfree(&ufs);
    free(buf);
    free(want);
}

static void
test_stale_chain_after_scan(void)
{
    scenario_after_scan("4K blocks, chain, REBUILD on the fresh volume", 1);
    scenario_after_scan("4K blocks, chain, cache ran dry", 0);
    test_rebuild_on_used_volume();
}

/* A block freed into an empty cache is the entry popped last, and the
** allocator reads it as a chain block.  Its content is whatever the file
** held: here the first words of a removed file name blocks of another file,
** as a file of small integers might.  The volume is full, so the only
** blocks the new file may get are the eight the removed file gave back. */
static void
test_freed_block_as_chain(void)
{
    UFS           *ufs = start(512U, 400U, 0);
    unsigned char *data;
    unsigned char *got;
    unsigned       w1 = 99;
    unsigned       w2 = 99;
    unsigned       w = 0;
    unsigned       nfile = 0;
    unsigned      *chain;
    int            fd;
    int            rc = UFSD_RC_OK;
    int            rc1;
    int            rc2;
    UFSDLIST       st;
    UFSD_DINODE    d0, d1;
    UFSFILE       *fp;
    AUDIT          a;
    char           path[32];

    CHECK(ufs != NULL, "freed block as chain: session and /w");
    if (!ufs) return;
    data = (unsigned char *)malloc(4096U);
    got  = (unsigned char *)malloc(4096U);
    fill(data, 4096U, 3, 1);

    /* Fill the volume with files of eight blocks until a write runs out. */
    while (rc == UFSD_RC_OK && nfile < 100U) {
        snprintf(path, sizeof path, "/w/f%u", nfile++);
        fd = srv_open(path);
        rc = srv_write(fd, data, 4096U, &w);
        srv_close(fd);
    }
    CHECK_EQ(rc, UFSD_RC_NOSPACE, "freed block as chain: the volume fills up");
    CHECK_EQ(unreferenced_blocks(), 0, "freed block as chain: no block left");
    CHECK(nfile > 2U, "freed block as chain: at least two whole files");

    /* The first block of f0 names the first five blocks of f1. */
    CHECK_EQ(ufs_stat(ufs, "/w/f0", &st), UFSD_RC_OK, "freed block as chain: stat f0");
    CHECK_EQ(ufsd_ino_read(&g_disk, st.inode_number, &d0), UFSD_RC_OK,
             "freed block as chain: inode of f0");
    CHECK_EQ(ufs_stat(ufs, "/w/f1", &st), UFSD_RC_OK, "freed block as chain: stat f1");
    CHECK_EQ(ufsd_ino_read(&g_disk, st.inode_number, &d1), UFSD_RC_OK,
             "freed block as chain: inode of f1");
    chain = (unsigned *)sector(d0.addr[0]);
    chain[0] = 5;
    for (unsigned i = 0; i < 5; i++) chain[i + 1] = d1.addr[i];

    CHECK_EQ(ufs_remove(ufs, "/w/f0"), UFSD_RC_OK, "freed block as chain: f0 removed");

    /* A new file of 16 blocks: 8 can be had, then the volume is full. */
    fd  = srv_open("/w/g");
    rc1 = srv_write(fd, data, 4096U, &w1);
    rc2 = srv_write(fd, data, 4096U, &w2);
    srv_close(fd);
    printf("  freed block as chain: first call rc %d, %u bytes; second call "
           "rc %d, %u bytes\n", rc1, w1, rc2, w2);
    CHECK_EQ(rc1, UFSD_RC_OK, "freed block as chain: the eight freed blocks are written");
    CHECK_EQ(w1, 4096U, "freed block as chain: all 4096 bytes of the first call");
    CHECK_EQ(rc2, UFSD_RC_NOSPACE, "freed block as chain: the second call finds no space");
    CHECK_EQ(w2, 0, "freed block as chain: and writes nothing");

    audit(&a);
    CHECK_EQ(a.shared, 0, "freed block as chain: no block referenced twice");
    CHECK_EQ(a.cache_used, 0, "freed block as chain: no free-cache block is in use");

    /* f1 still reads as written. */
    fp = ufs_fopen(ufs, "/w/f1", "r");
    CHECK(fp != NULL, "freed block as chain: f1 opens");
    if (fp != NULL) {
        w = ufs_fread(got, 1, 4096U, fp);
        ufs_fclose(&fp);
        CHECK_EQ(w, 4096U, "freed block as chain: f1 is still 4096 bytes");
        CHECK_EQ(memcmp(got, data, 4096U), 0, "freed block as chain: f1 reads back as written");
    }
    ufsfree(&ufs);
    free(data);
    free(got);
}

/* ============================================================
** Names below a regular file (#392)
**
** Only a directory can hold names.  A request that names something below a
** regular file has to fail, and the file and the free counts have to stay as
** they were.
** ============================================================ */

/* Inodes on disk that are in use. */
static unsigned
inodes_in_use(void)
{
    unsigned    ipb  = g_disk.sb.inodes_per_block;
    unsigned    nino = (g_disk.sb.datablock_start
                        - g_disk.sb.ilist_sector) * ipb;
    unsigned    ino, n = 0;
    UFSD_DINODE d;

    for (ino = 2; ino <= nino; ino++)
        if (ufsd_ino_read(&g_disk, ino, &d) == UFSD_RC_OK && d.mode != 0) n++;
    return n;
}

/* Everything a refused request must leave alone. */
typedef struct snap {
    unsigned char inode[UFSD_INODE_SIZE];  /* the file's inode, as read  */
    unsigned char block[MAXBLK];    /* its first block, if it has one    */
    unsigned      filesize;
    unsigned      freeblock;
    unsigned      freeinode;
    unsigned      unreferenced;
    unsigned      in_use;
} SNAP;

static void
snapshot(unsigned ino, SNAP *s)
{
    UFSD_DINODE d;

    memset(s, 0, sizeof *s);
    if (ino != 0 && ufsd_ino_read(&g_disk, ino, &d) == UFSD_RC_OK) {
        memcpy(s->inode, &d, sizeof s->inode);
        s->filesize = d.filesize;
        if (d.addr[0] != 0) memcpy(s->block, sector(d.addr[0]), g_blk);
    }
    s->freeblock    = g_disk.sb.total_freeblock;
    s->freeinode    = g_disk.sb.total_freeinode;
    s->unreferenced = unreferenced_blocks();
    s->in_use       = inodes_in_use();
}

static void
check_unchanged(const char *label, const SNAP *was, const SNAP *is)
{
    char msg[160];

    snprintf(msg, sizeof msg, "%s: size unchanged", label);
    CHECK_EQ(is->filesize, was->filesize, msg);
    snprintf(msg, sizeof msg, "%s: inode unchanged", label);
    CHECK_EQ(memcmp(is->inode, was->inode, sizeof is->inode), 0, msg);
    snprintf(msg, sizeof msg, "%s: content unchanged", label);
    CHECK_EQ(memcmp(is->block, was->block, sizeof is->block), 0, msg);
    snprintf(msg, sizeof msg, "%s: free block count unchanged", label);
    CHECK_EQ(is->freeblock, was->freeblock, msg);
    snprintf(msg, sizeof msg, "%s: free inode count unchanged", label);
    CHECK_EQ(is->freeinode, was->freeinode, msg);
    snprintf(msg, sizeof msg, "%s: no block taken", label);
    CHECK_EQ(is->unreferenced, was->unreferenced, msg);
    snprintf(msg, sizeof msg, "%s: no inode taken", label);
    CHECK_EQ(is->in_use, was->in_use, msg);
}

/* The return code of an open; a handle that was given out is closed. */
static int
open_rc(UFS *ufs, const char *path, const char *mode)
{
    UFSFILE *fp = ufs_fopen(ufs, path, mode);

    if (fp == NULL) return ufs_last_rc(ufs);
    ufs_fclose(&fp);
    return UFSD_RC_OK;
}

/* Every request that names something below the regular file `file`.  "x" is
** a name directly below it; "a/b" is deeper; "a/a" is deeper with the last
** name repeated. */
static void
refused_below(UFS *ufs, const char *file)
{
    UFSDLIST st;
    SNAP     was, is;
    char     path[48];
    char     msg[160];
    unsigned ino;
    unsigned found = 1U;

    snprintf(msg, sizeof msg, "%s: stat", file);
    CHECK_EQ(ufs_stat(ufs, file, &st), UFSD_RC_OK, msg);
    ino = st.inode_number;
    snapshot(ino, &was);

#define BELOW(suffix, call, want)                                          \
    do {                                                                   \
        snprintf(path, sizeof path, "%s/%s", file, suffix);                \
        snprintf(msg, sizeof msg, "%s: " #call, path);                     \
        CHECK_EQ(call, want, msg);                                         \
    } while (0)

    BELOW("x", ufs_stat(ufs, path, &st),  UFSD_RC_NOFILE);
    BELOW("x", open_rc(ufs, path, "r"),   UFSD_RC_NOFILE);
    BELOW("x", ufs_remove(ufs, path),     UFSD_RC_NOFILE);
    BELOW("x", ufs_rmdir(ufs, path),      UFSD_RC_NOFILE);
    BELOW("x", ufs_mkdir(ufs, path),      UFSD_RC_NOTDIR);
    BELOW("x", open_rc(ufs, path, "w"),   UFSD_RC_NOTDIR);
    BELOW("a/b", ufs_mkdir(ufs, path),    UFSD_RC_NOFILE);
    BELOW("a/b", open_rc(ufs, path, "w"), UFSD_RC_NOFILE);
    BELOW("a/b", ufs_remove(ufs, path),   UFSD_RC_NOFILE);
    BELOW("a/b", ufs_rmdir(ufs, path),    UFSD_RC_NOFILE);
    BELOW("a/a", ufs_mkdir(ufs, path),    UFSD_RC_NOTDIR);
    BELOW("a/a", open_rc(ufs, path, "w"), UFSD_RC_NOTDIR);
#undef BELOW

    /* The directory layer itself. */
    snprintf(msg, sizeof msg, "%s: dir_lookup finds nothing", file);
    CHECK_EQ(ufsd_dir_lookup(&g_disk, ino, "x", &found), UFSD_RC_OK, msg);
    CHECK_EQ(found, 0, msg);
    snprintf(msg, sizeof msg, "%s: dir_add refuses", file);
    CHECK_EQ(ufsd_dir_add(&g_disk, ino, "new", UFSD_ROOT_INO),
             UFSD_RC_NOTDIR, msg);
    snprintf(msg, sizeof msg, "%s: dir_remove refuses", file);
    CHECK_EQ(ufsd_dir_remove(&g_disk, ino, "x"), UFSD_RC_NOTDIR, msg);

    snapshot(ino, &is);
    check_unchanged(file, &was, &is);
}

static void
put_file(UFS *ufs, const char *path, void *data, unsigned len)
{
    UFSFILE *fp = ufs_fopen(ufs, path, "w");
    char     msg[160];

    snprintf(msg, sizeof msg, "%s: written", path);
    CHECK(fp != NULL, msg);
    if (fp == NULL) return;
    if (len > 0) CHECK_EQ(ufs_fwrite(data, 1, len, fp), len, msg);
    ufs_fclose(&fp);
}

static void
test_below_a_file(void)
{
    UFS          *ufs = start(4096U, 400U, 1);
    unsigned char data[4096];
    UFSD_DIRENT  *de = (UFSD_DIRENT *)data;
    UFSDLIST      st;
    unsigned      i;

    CHECK(ufs != NULL, "below a file: session and /w");
    if (!ufs) return;

    /* No block at all: a new name would need the first one. */
    put_file(ufs, "/w/empty", data, 0);

    /* Zero bytes read as a free directory slot in the first block. */
    memset(data, 0, sizeof data);
    put_file(ufs, "/w/zeros", data, 200);

    /* No free slot: a new name would be appended to the file. */
    memset(data, 0xC1, sizeof data);
    for (i = 63; i < sizeof data; i += 64) data[i] = 0;
    put_file(ufs, "/w/full", data, sizeof data);

    /* Content that reads like directory entries, with the name "x". */
    put_file(ufs, "/w/looks", data, 0);
    CHECK_EQ(ufs_stat(ufs, "/w/looks", &st), UFSD_RC_OK,
             "below a file: stat looks");
    memset(data, 0, sizeof data);
    de[0].ino = st.inode_number;  strcpy(de[0].name, ".");
    de[1].ino = st.inode_number;  strcpy(de[1].name, "x");
    put_file(ufs, "/w/looks", data, 2U * sizeof *de);

    refused_below(ufs, "/w/empty");
    refused_below(ufs, "/w/zeros");
    refused_below(ufs, "/w/full");
    refused_below(ufs, "/w/looks");

    ufsfree(&ufs);
}

/* A relative name after the current directory was removed: there is nothing
** to put it into. */
static void
test_removed_cwd(void)
{
    UFS *ufs = start(4096U, 400U, 1);
    SNAP was, is;

    CHECK(ufs != NULL, "removed cwd: session and /w");
    if (!ufs) return;

    CHECK_EQ(ufs_mkdir(ufs, "/w/gone"), UFSD_RC_OK, "removed cwd: mkdir");
    CHECK_EQ(ufs_chgdir(ufs, "/w/gone"), UFSD_RC_OK, "removed cwd: chdir");
    CHECK_EQ(ufs_rmdir(ufs, "/w/gone"), UFSD_RC_OK, "removed cwd: rmdir");

    snapshot(0, &was);
    CHECK_EQ(ufs_mkdir(ufs, "d"), UFSD_RC_NOTDIR,
             "removed cwd: mkdir is refused");
    CHECK_EQ(open_rc(ufs, "f", "w"), UFSD_RC_NOTDIR,
             "removed cwd: open for write is refused");
    snapshot(0, &is);
    check_unchanged("removed cwd", &was, &is);

    ufsfree(&ufs);
}

/* What has to keep working: create, open, rewrite and remove, directly in the
** root and further down. */
static void
test_names_in_directories(void)
{
    UFS          *ufs = start(4096U, 400U, 1);
    unsigned char data[100];

    CHECK(ufs != NULL, "in directories: session and /w");
    if (!ufs) return;
    fill(data, sizeof data, 5, 1);

    CHECK_EQ(ufs_mkdir(ufs, "/top"), UFSD_RC_OK, "in root: mkdir");
    put_file(ufs, "/rootfile", data, sizeof data);
    put_file(ufs, "/rootfile", data, sizeof data);          /* rewrite */
    CHECK_EQ(open_rc(ufs, "/rootfile", "r"), UFSD_RC_OK, "in root: read");
    CHECK_EQ(ufs_remove(ufs, "/rootfile"), UFSD_RC_OK, "in root: remove");
    CHECK_EQ(ufs_rmdir(ufs, "/top"), UFSD_RC_OK, "in root: rmdir");

    CHECK_EQ(ufs_mkdir(ufs, "/w/sub"), UFSD_RC_OK, "further down: mkdir");
    put_file(ufs, "/w/sub/f", data, sizeof data);
    CHECK_EQ(ufs_chgdir(ufs, "/w/sub"), UFSD_RC_OK, "further down: chdir");
    CHECK_EQ(open_rc(ufs, "f", "r"), UFSD_RC_OK, "further down: relative read");
    CHECK_EQ(ufs_mkdir(ufs, "rel"), UFSD_RC_OK, "further down: relative mkdir");
    CHECK_EQ(ufs_rmdir(ufs, "rel"), UFSD_RC_OK, "further down: relative rmdir");
    CHECK_EQ(ufs_remove(ufs, "f"), UFSD_RC_OK, "further down: relative remove");
    CHECK_EQ(ufs_chgdir(ufs, "/"), UFSD_RC_OK, "further down: back to root");
    CHECK_EQ(ufs_rmdir(ufs, "/w/sub"), UFSD_RC_OK, "further down: rmdir");

    ufsfree(&ufs);
}

/* ============================================================
** A file removed while it is open (#398)
**
** The name is gone at once; the file itself stays for the handles that are
** open, nothing written through them reaches anything else, and the last of
** them to end releases it.
** ============================================================ */

/* Sessions from the real session table, on the volume of start(). */
#define NSESS 3U
static UFSD_SESSION g_table[NSESS];

static UFSD_SESSION *
open_session(unsigned asid)
{
    UFSREQ   req;
    unsigned token = 0;

    memset(&req, 0, sizeof req);
    req.client_asid = asid;
    if (ufsd_sess_open(&g_anchor, &req, &token) != UFSD_RC_OK) return NULL;
    return ufsd_sess_find(&g_anchor, token);
}

static int
close_session(UFSD_SESSION *sess)
{
    UFSREQ req;

    memset(&req, 0, sizeof req);
    req.session_token = sess->token;
    return ufsd_sess_close(&g_anchor, &req);
}

typedef struct rm {
    UFS          *ufs;          /* for stat and mkdir                      */
    UFSD_SESSION *a;            /* holds the file open                     */
    UFSD_SESSION *b;            /* removes it                              */
    unsigned      freeblock;    /* counts before the file existed          */
    unsigned      freeinode;
    unsigned      ino;          /* of the file                             */
} RM;

static unsigned char g_data[200U * 512U];   /* what is written to victim */

/* Volume of 512-byte blocks, two sessions, and /w/victim written with 'len'
** bytes through a write handle of session a, which is returned. */
static int
victim(RM *r, const char *label, unsigned len)
{
    UFSDLIST st;
    UFS     *ufs;
    unsigned done, n, chunk;
    int      fd;

    ufs = start(512U, 600U, 1);
    CHECK(ufs != NULL, label);
    if (!ufs) return -1;
    memset(g_table, 0, sizeof g_table);
    g_anchor.sessions     = g_table;
    g_anchor.max_sessions = NSESS;

    r->ufs       = ufs;
    r->a         = open_session(1U);
    r->b         = open_session(2U);
    r->freeblock = g_disk.sb.total_freeblock;
    r->freeinode = g_disk.sb.total_freeinode;

    fill(g_data, sizeof g_data, 1, 1);
    fd = srv_open_as(r->a, "/w/victim", UFSD_OPEN_WRITE);
    CHECK(fd >= 0, label);
    for (done = 0; done < len; done += n) {
        chunk = len - done < 4096U ? len - done : 4096U;
        if (srv_write_as(r->a, fd, g_data + done, chunk, &n) != UFSD_RC_OK
            || n == 0)
            break;
    }
    CHECK_EQ(done, len, label);
    CHECK_EQ(ufs_stat(ufs, "/w/victim", &st), UFSD_RC_OK, label);
    r->ino = st.inode_number;
    return fd;
}

static void
check_released(const RM *r, const char *label)
{
    UFSD_DINODE d;
    char        msg[120];

    snprintf(msg, sizeof msg, "%s: the inode is free", label);
    CHECK(ufsd_ino_read(&g_disk, r->ino, &d) == UFSD_RC_OK && d.mode == 0, msg);
    snprintf(msg, sizeof msg, "%s: free blocks as before the file", label);
    CHECK_EQ(g_disk.sb.total_freeblock, r->freeblock, msg);
    snprintf(msg, sizeof msg, "%s: free inodes as before the file", label);
    CHECK_EQ(g_disk.sb.total_freeinode, r->freeinode, msg);
}

static void
check_kept(const RM *r, const char *label)
{
    UFSD_DINODE d;
    char        msg[120];

    snprintf(msg, sizeof msg, "%s: the file is still there, without a name",
             label);
    CHECK(ufsd_ino_read(&g_disk, r->ino, &d) == UFSD_RC_OK
          && d.mode != 0 && d.nlink == 0, msg);
}

static void
check_sound(const char *label)
{
    AUDIT a;
    char  msg[120];

    audit(&a);
    snprintf(msg, sizeof msg, "%s: no block used twice or cached while used",
             label);
    CHECK_EQ(a.shared + a.cache_used + a.cache_twice, 0, msg);
}

/* Session a writes, session b removes the file and creates something new;
** a goes on writing. */
static void
removed_then_created(int directory, const char *name)
{
    unsigned char fresh[200], back[300];
    UFSDLIST      st;
    SNAP          was, is;
    RM            r;
    unsigned      n;
    char          label[80];
    int           wfd, rfd, nfd;

    snprintf(label, sizeof label, "removed, then %s %s",
             directory ? "mkdir" : "file", name);
    wfd = victim(&r, label, 100U);
    if (wfd < 0) return;
    fill(fresh, sizeof fresh, 2, 2);

    rfd = srv_open_as(r.a, "/w/victim", UFSD_OPEN_READ);
    CHECK_EQ(srv_path(r.b, UFSREQ_REMOVE, "/w/victim"), UFSD_RC_OK, label);
    CHECK_EQ(ufs_stat(r.ufs, "/w/victim", &st), UFSD_RC_NOFILE,
             "removed while open: the name is gone");

    if (directory) {
        CHECK_EQ(srv_path(r.b, UFSREQ_MKDIR, name), UFSD_RC_OK, label);
    } else {
        nfd = srv_open_as(r.b, name, UFSD_OPEN_WRITE);
        CHECK_EQ(srv_write_as(r.b, nfd, fresh, sizeof fresh, &n),
                 UFSD_RC_OK, label);
        srv_close_as(r.b, nfd);
    }
    CHECK_EQ(ufs_stat(r.ufs, name, &st), UFSD_RC_OK, label);
    snapshot(st.inode_number, &was);

    CHECK_EQ(srv_write_as(r.a, wfd, g_data + 100, 200U, &n), UFSD_RC_OK,
             "removed while open: write through the old handle");
    CHECK_EQ(n, 200U, "removed while open: all of it written");

    snapshot(st.inode_number, &is);
    CHECK_EQ(memcmp(is.inode, was.inode, sizeof is.inode), 0,
             "removed while open: the new inode is unchanged");
    CHECK_EQ(memcmp(is.block, was.block, sizeof is.block), 0,
             "removed while open: the new content is unchanged");
    CHECK_EQ(srv_read_as(r.a, rfd, back, sizeof back), sizeof back,
             "removed while open: the removed file is complete");
    CHECK_EQ(memcmp(back, g_data, sizeof back), 0,
             "removed while open: with its own bytes");

    srv_close_as(r.a, wfd);
    check_kept(&r, "one of two handles closed");
    srv_close_as(r.a, rfd);
    CHECK_EQ(srv_path(r.b, directory ? UFSREQ_RMDIR : UFSREQ_REMOVE, name),
             UFSD_RC_OK, label);
    check_released(&r, label);
    check_sound(label);
    ufsfree(&r.ufs);
}

/* Handles in two sessions; the file grows past its direct blocks after the
** remove. */
static void
test_last_of_two_sessions(void)
{
    unsigned n, done;
    RM       r;
    int      wfd, bfd;

    wfd = victim(&r, "two sessions", 1000U);
    if (wfd < 0) return;
    bfd = srv_open_as(r.b, "/w/victim", UFSD_OPEN_READ);
    CHECK_EQ(srv_path(r.b, UFSREQ_REMOVE, "/w/victim"), UFSD_RC_OK,
             "two sessions: remove");

    /* 16 direct blocks of 512 bytes, then the indirect block. */
    for (done = 1000U; done < 40U * 512U; done += n)
        if (srv_write_as(r.a, wfd, g_data + done, 4096U, &n) != UFSD_RC_OK
            || n == 0)
            break;
    CHECK(done >= 40U * 512U, "two sessions: grown into the indirect block");
    check_sound("two sessions, grown");

    srv_close_as(r.a, wfd);
    check_kept(&r, "writer closed, reader open");
    srv_close_as(r.b, bfd);
    check_released(&r, "last handle closed");
    ufsfree(&r.ufs);
}

/* The other ways a handle ends. */
enum how { SESSION_END, ADDRESS_SPACE_GONE, SHUTDOWN };

static void
test_ends_without_close(enum how how, const char *label)
{
    /* ASID 1 is gone (entry marked available), ASID 2 is there. */
    static const unsigned asvt[2] = { 0x80000000U, 0x00001000U };
    RM r;

    if (victim(&r, label, 20U * 512U) < 0) return;
    CHECK(srv_open_as(r.a, "/w/victim", UFSD_OPEN_READ) >= 0, label);
    CHECK_EQ(srv_path(r.b, UFSREQ_REMOVE, "/w/victim"), UFSD_RC_OK, label);
    check_kept(&r, label);

    switch (how) {
    case SESSION_END:
        CHECK_EQ(close_session(r.a), UFSD_RC_OK, label);
        break;
    case ADDRESS_SPACE_GONE:
        CHECK_EQ(ufsd_sess_reap(&g_anchor, asvt, 2U), 1U, label);
        break;
    case SHUTDOWN:
        ufsd_fil_close_all(&g_anchor);
        break;
    }
    check_released(&r, label);
    check_sound(label);
    ufsfree(&r.ufs);
}

/* Without an open handle the remove releases at once, as before. */
static void
test_remove_closed_file(void)
{
    RM  r;
    int fd = victim(&r, "closed file", 20U * 512U);

    if (fd < 0) return;
    srv_close_as(r.a, fd);
    CHECK_EQ(srv_path(r.b, UFSREQ_REMOVE, "/w/victim"), UFSD_RC_OK,
             "closed file: remove");
    check_released(&r, "closed file, released by the remove");
    ufsfree(&r.ufs);
}

/* The server ends without closing anything and starts again.  Nothing of the
** removed file is handed out again until MODIFY REBUILD releases it. */
static void
test_restart_then_rebuild(void)
{
    unsigned char block[512];
    UFSD_DINODE   d;
    unsigned      n;
    RM            r;
    int           fd;

    if (victim(&r, "restart", 40U * 512U) < 0) return;
    CHECK_EQ(srv_path(r.b, UFSREQ_REMOVE, "/w/victim"), UFSD_RC_OK,
             "restart: remove");
    memcpy(block, (ufsd_ino_read(&g_disk, r.ino, &d), sector(d.addr[0])),
           sizeof block);

    memset(g_gfiles, 0, sizeof g_gfiles);       /* the restart */
    memset(g_table, 0, sizeof g_table);
    memcpy(&g_disk.sb, sector(1U), sizeof g_disk.sb);
    r.a = open_session(1U);

    fd = srv_open_as(r.a, "/w/after", UFSD_OPEN_WRITE);
    CHECK_EQ(srv_write_as(r.a, fd, g_data + 4096, 4096U, &n), UFSD_RC_OK,
             "restart: a new file");
    srv_close_as(r.a, fd);
    check_kept(&r, "restart");
    CHECK_EQ(memcmp(block, sector(d.addr[0]), sizeof block), 0,
             "restart: the removed file's block is not handed out");
    check_sound("restart");
    CHECK_EQ(srv_path(r.a, UFSREQ_REMOVE, "/w/after"), UFSD_RC_OK,
             "restart: remove the new file");

    CHECK_EQ(ufsd_fil_rebuild(&g_anchor, 0U), UFSD_RC_OK, "restart: REBUILD");
    check_released(&r, "restart, after REBUILD");
    check_sound("restart, after REBUILD");
    ufsfree(&r.ufs);
}

/* MODIFY REBUILD on a running server leaves an open file alone. */
static void
test_rebuild_with_open_file(void)
{
    unsigned char back[300];
    unsigned      freeblock;
    RM            r;
    int           wfd, rfd;

    wfd = victim(&r, "REBUILD, open", 20U * 512U);
    if (wfd < 0) return;
    rfd = srv_open_as(r.a, "/w/victim", UFSD_OPEN_READ);
    CHECK_EQ(srv_path(r.b, UFSREQ_REMOVE, "/w/victim"), UFSD_RC_OK,
             "REBUILD, open: remove");
    freeblock = g_disk.sb.total_freeblock;

    CHECK_EQ(ufsd_fil_rebuild(&g_anchor, 0U), UFSD_RC_OK, "REBUILD, open");
    check_kept(&r, "REBUILD, open");
    CHECK_EQ(g_disk.sb.total_freeblock, freeblock,
             "REBUILD, open: no block released");
    check_sound("REBUILD, open");
    CHECK_EQ(srv_read_as(r.a, rfd, back, sizeof back), sizeof back,
             "REBUILD, open: still complete");
    CHECK_EQ(memcmp(back, g_data, sizeof back), 0, "REBUILD, open: its bytes");

    srv_close_as(r.a, wfd);
    srv_close_as(r.a, rfd);
    check_released(&r, "REBUILD, open: closed afterwards");
    ufsfree(&r.ufs);
}

/* A link count of 0 alone does not make a file releasable: it has a name. */
static void
test_rebuild_keeps_named_files(void)
{
    UFSD_DINODE d;
    SNAP        was, is;
    RM          r;
    int         fd = victim(&r, "named", 20U * 512U);

    if (fd < 0) return;
    srv_close_as(r.a, fd);
    ufsd_ino_read(&g_disk, r.ino, &d);
    d.nlink = 0;
    ufsd_ino_write(&g_disk, r.ino, &d);
    snapshot(r.ino, &was);

    CHECK_EQ(ufsd_fil_rebuild(&g_anchor, 0U), UFSD_RC_OK, "named: REBUILD");
    snapshot(r.ino, &is);
    CHECK_EQ(memcmp(is.inode, was.inode, sizeof is.inode), 0,
             "named: inode unchanged");
    CHECK_EQ(memcmp(is.block, was.block, sizeof is.block), 0,
             "named: content unchanged");
    CHECK_EQ(is.freeblock, was.freeblock, "named: no block released");
    ufsfree(&r.ufs);
}

/* The indirect block cannot be read at the last close: the close says so, the
** file stays without a name, and REBUILD releases it once it can, without
** counting a block twice. */
static void
test_release_fails(void)
{
    UFSD_DINODE d;
    unsigned    ind;
    RM          r;
    int         fd = victim(&r, "unreadable", 40U * 512U);

    if (fd < 0) return;
    CHECK_EQ(srv_path(r.b, UFSREQ_REMOVE, "/w/victim"), UFSD_RC_OK,
             "unreadable: remove");
    ufsd_ino_read(&g_disk, r.ino, &d);
    ind = d.addr[16];
    d.addr[16] = g_nblk + 1U;           /* a read of this block fails */
    ufsd_ino_write(&g_disk, r.ino, &d);

    CHECK_EQ(srv_close_as(r.a, fd), UFSD_RC_IO, "unreadable: close");
    check_kept(&r, "unreadable");

    ufsd_ino_read(&g_disk, r.ino, &d);
    d.addr[16] = ind;
    ufsd_ino_write(&g_disk, r.ino, &d);
    CHECK_EQ(ufsd_fil_rebuild(&g_anchor, 0U), UFSD_RC_OK,
             "unreadable: REBUILD");
    check_released(&r, "unreadable, after REBUILD");
    ufsfree(&r.ufs);
}

/* No block of a file or directory that has a name is recorded as free.  A
** file without one is never read again, so what it lists does not count. */
static unsigned
named_blocks_free(const UFSD_SB *sb)
{
    unsigned char *refs = (unsigned char *)calloc(g_nblk, 1);
    unsigned       nino = (g_disk.sb.datablock_start - g_disk.sb.ilist_sector)
                          * g_disk.sb.inodes_per_block;
    unsigned       ino, b;
    unsigned       bad = 0;
    UFSD_DINODE    d;

    for (ino = 2; ino <= nino; ino++) {
        if (ufsd_ino_read(&g_disk, ino, &d) != UFSD_RC_OK) continue;
        if (d.mode != 0 && d.nlink != 0) count_refs(refs, &d);
    }
    for (unsigned i = 0; i < sb->nfreeblock; i++) {
        b = sb->freeblock[i];
        if (b < g_nblk && refs[b]) bad++;
    }
    free(refs);
    return bad;
}

static void
check_no_named_block_free(const char *label)
{
    CHECK_EQ(named_blocks_free(&g_disk.sb), 0, label);
}

/* The inode cannot be cleared at the last close, so it still lists blocks
** that the next file gets.  A REBUILD whose scan fails after a restart must
** not record them as free on the volume. */
static void
test_rebuild_scan_fails(void)
{
    unsigned char sb_was[512];
    UFSD_DINODE   d;
    UFSDLIST      st;
    unsigned      ind, n, done;
    RM            r;
    int           fd, ofd, nfd;

    fd = victim(&r, "scan fails", 20U * 512U);
    if (fd < 0) return;
    ofd = srv_open_as(r.b, "/w/other", UFSD_OPEN_WRITE);
    for (done = 0; done < 20U * 512U; done += n)
        if (srv_write_as(r.b, ofd, g_data + done, 4096U, &n) != UFSD_RC_OK
            || n == 0)
            break;
    srv_close_as(r.b, ofd);
    CHECK_EQ(ufs_stat(r.ufs, "/w/other", &st), UFSD_RC_OK, "scan fails: stat");
    ufsd_ino_read(&g_disk, st.inode_number, &d);
    ind = d.addr[16];
    CHECK(ind != 0, "scan fails: the other file has an indirect block");

    CHECK_EQ(srv_path(r.b, UFSREQ_REMOVE, "/w/victim"), UFSD_RC_OK,
             "scan fails: remove");
    g_bad_write = g_disk.sb.ilist_sector
                  + (r.ino - 1U) / g_disk.sb.inodes_per_block;
    CHECK_EQ(srv_close_as(r.a, fd), UFSD_RC_IO, "scan fails: close");
    g_bad_write = 0;
    check_kept(&r, "scan fails");

    nfd = srv_open_as(r.b, "/w/after", UFSD_OPEN_WRITE);
    CHECK_EQ(srv_write_as(r.b, nfd, g_data + 4096, 4096U, &n), UFSD_RC_OK,
             "scan fails: a new file");
    srv_close_as(r.b, nfd);

    memset(g_gfiles, 0, sizeof g_gfiles);       /* the restart */
    memset(g_table, 0, sizeof g_table);
    memcpy(&g_disk.sb, sector(1U), sizeof g_disk.sb);
    check_no_named_block_free("scan fails, restarted");
    memcpy(sb_was, sector(1U), sizeof sb_was);

    g_bad_read = ind;
    CHECK_EQ(ufsd_fil_rebuild(&g_anchor, 0U), UFSD_RC_IO,
             "scan fails: REBUILD says so");
    g_bad_read = 0;
    CHECK_EQ(memcmp(sector(1U), sb_was, sizeof sb_was), 0,
             "scan fails: the superblock on the volume is unchanged");

    memcpy(&g_disk.sb, sector(1U), sizeof g_disk.sb);   /* and another */
    check_no_named_block_free("scan fails, restarted again");

    CHECK_EQ(ufsd_fil_rebuild(&g_anchor, 0U), UFSD_RC_OK,
             "scan fails: a later REBUILD");
    check_sound("scan fails, after a later REBUILD");
    ufsfree(&r.ufs);
}

/* Three volumes; disks[] loses the middle one while files are open on it and
** on the one above. */
static void
test_disk_table_shrinks(void)
{
    static const char *path[2] = { "/m", "/n" };
    unsigned char      back[100];
    UFSD_DINODE        d;
    UFSDLIST           st;
    unsigned           i, n, gone;
    unsigned           blocks[2], inodes[2];
    RM                 r;
    int                fd, mfd, nfd, dfd;
    char               resp[UFSREQ_MAX_INLINE];

    fd = victim(&r, "disk table", 100U);
    if (fd < 0) return;
    srv_close_as(r.a, fd);
    for (i = 0; i < 2U; i++) {
        free(g_more_img[i]);
        g_more_img[i] = (unsigned char *)malloc((size_t)g_nblk * g_blk);
        memcpy(g_more_img[i], g_img, (size_t)g_nblk * g_blk);
        g_more[i] = g_disk;
        strcpy(g_more[i].mountpath, path[i]);
        g_stc.disks[1U + i] = &g_more[i];
    }
    g_stc.ndisks = 3U;

    mfd = srv_open_as(r.a, "/m/gone", UFSD_OPEN_WRITE);
    CHECK_EQ(srv_write_as(r.a, mfd, g_data, 100U, &n), UFSD_RC_OK,
             "disk table: write on /m");
    CHECK_EQ(ufs_stat(r.ufs, "/m/gone", &st), UFSD_RC_OK, "disk table: stat");
    gone = st.inode_number;
    CHECK_EQ(srv_path(r.b, UFSREQ_REMOVE, "/m/gone"), UFSD_RC_OK,
             "disk table: remove on /m");
    nfd = srv_open_as(r.a, "/n/stays", UFSD_OPEN_WRITE);
    CHECK_EQ(srv_write_as(r.a, nfd, g_data, 100U, &n), UFSD_RC_OK,
             "disk table: write on /n");
    CHECK(srv_open_as(r.a, "/m/gone2", UFSD_OPEN_WRITE) >= 0, "disk table");
    dfd = srv_call(r.a, UFSREQ_DIROPEN, "/m", 3U, NULL, resp) == UFSD_RC_OK
          ? *(int *)resp : -1;
    CHECK(dfd >= 0, "disk table: a directory handle on /m");

    ufsd_fil_drop_disk(&g_anchor, 1U);
    g_stc.disks[1] = &g_more[1];
    g_stc.disks[2] = NULL;
    g_stc.ndisks   = 2U;

    CHECK(ufsd_ino_read(&g_more[0], gone, &d) == UFSD_RC_OK && d.mode == 0,
          "disk table: the removed file is released with its disk");

    blocks[0] = g_disk.sb.total_freeblock;
    inodes[0] = g_disk.sb.total_freeinode;
    blocks[1] = g_more[1].sb.total_freeblock;
    inodes[1] = g_more[1].sb.total_freeinode;

    CHECK_EQ(srv_write_as(r.a, mfd, g_data, 100U, &n), UFSD_RC_BADFD,
             "disk table: a handle without a disk is refused");
    CHECK_EQ(srv_call(r.a, UFSREQ_DIRREAD, &dfd, sizeof dfd, NULL, resp),
             UFSD_RC_BADFD, "disk table: so is a directory read");
    CHECK_EQ(srv_write_as(r.a, nfd, g_data + 100, 100U, &n), UFSD_RC_OK,
             "disk table: the handle above moved with its disk");
    CHECK_EQ(srv_close_as(r.a, mfd), UFSD_RC_OK, "disk table: close");
    CHECK_EQ(srv_close_as(r.a, nfd), UFSD_RC_OK, "disk table: close");
    CHECK_EQ(g_disk.sb.total_freeblock, blocks[0],
             "disk table: close releases no block of /");
    CHECK_EQ(g_disk.sb.total_freeinode, inodes[0],
             "disk table: close releases no inode of /");
    CHECK_EQ(g_more[1].sb.total_freeblock, blocks[1],
             "disk table: close releases no block of /n");
    CHECK_EQ(g_more[1].sb.total_freeinode, inodes[1],
             "disk table: close releases no inode of /n");
    nfd = srv_open_as(r.a, "/n/stays", UFSD_OPEN_READ);
    CHECK_EQ(srv_read_as(r.a, nfd, back, sizeof back), sizeof back,
             "disk table: /n reads");
    CHECK_EQ(memcmp(back, g_data, sizeof back), 0, "disk table: its bytes");

    ufsfree(&r.ufs);
}

static void
test_removed_while_open(void)
{
    removed_then_created(1, "/w/new");
    removed_then_created(0, "/w/new");
    removed_then_created(0, "/w/victim");       /* the same name again */
    test_last_of_two_sessions();
    test_ends_without_close(SESSION_END, "session ends");
    test_ends_without_close(ADDRESS_SPACE_GONE, "address space gone");
    test_ends_without_close(SHUTDOWN, "shutdown");
    test_remove_closed_file();
    test_restart_then_rebuild();
    test_rebuild_with_open_file();
    test_rebuild_keeps_named_files();
    test_release_fails();
    test_rebuild_scan_fails();
    test_disk_table_shrinks();
}

/* ============================================================
** rmdir of a path that ends in "." or ".." (#401)
**
** Such a name is an entry of a directory, not the name the directory has in
** its parent.  Removing it would free a directory and leave its name.  The
** request has to fail and leave the whole volume as it was.
** ============================================================ */

typedef struct dotcase {
    const char *cwd;                /* current directory, NULL: the root    */
    const char *path;               /* what rmdir is given                  */
    int         empty_root;         /* nothing but "." and ".." in the root */
    int         want;
} DOTCASE;

static void
rmdir_dot_case(const DOTCASE *c)
{
    UFS           *ufs = start(4096U, 400U, 1);
    UFSD_SB        sb_was;
    unsigned char *img_was;
    size_t         size;
    char           msg[160];
    char           label[64];

    snprintf(label, sizeof label, "rmdir %s%s%s%s", c->path,
             c->cwd ? " in " : "", c->cwd ? c->cwd : "",
             c->empty_root ? " on an empty root" : "");
    snprintf(msg, sizeof msg, "%s: set up", label);
    CHECK(ufs != NULL, msg);
    if (!ufs) return;

    CHECK_EQ(ufs_rmdir(ufs, "/w"), UFSD_RC_OK, msg);
    if (!c->empty_root)
        CHECK_EQ(ufs_mkdir(ufs, "/x"), UFSD_RC_OK, msg);
    if (c->cwd != NULL)
        CHECK_EQ(ufs_chgdir(ufs, c->cwd), UFSD_RC_OK, msg);

    size    = (size_t)g_nblk * g_blk;
    img_was = (unsigned char *)malloc(size);
    CHECK(img_was != NULL, msg);
    if (img_was != NULL) {
        memcpy(img_was, g_img, size);
        memcpy(&sb_was, &g_disk.sb, sizeof sb_was);

        snprintf(msg, sizeof msg, "%s: rc", label);
        CHECK_EQ(ufs_rmdir(ufs, c->path), c->want, msg);
        snprintf(msg, sizeof msg, "%s: volume unchanged", label);
        CHECK_EQ(memcmp(g_img, img_was, size), 0, msg);
        snprintf(msg, sizeof msg, "%s: free inodes unchanged", label);
        CHECK_EQ(g_disk.sb.total_freeinode, sb_was.total_freeinode, msg);
        snprintf(msg, sizeof msg, "%s: free blocks unchanged", label);
        CHECK_EQ(g_disk.sb.total_freeblock, sb_was.total_freeblock, msg);
        snprintf(msg, sizeof msg, "%s: superblock unchanged", label);
        CHECK_EQ(memcmp(&g_disk.sb, &sb_was, sizeof sb_was), 0, msg);
        free(img_was);
    }
    ufsfree(&ufs);
}

/* The directory's own name, with and without a slash, is removed as before. */
static void
rmdir_by_name(const char *path)
{
    UFS     *ufs = start(4096U, 400U, 1);
    UFSDLIST st;
    unsigned freeinode;
    unsigned freeblock;
    char     msg[160];

    snprintf(msg, sizeof msg, "rmdir %s: set up", path);
    CHECK(ufs != NULL, msg);
    if (!ufs) return;

    freeinode = g_disk.sb.total_freeinode;
    freeblock = g_disk.sb.total_freeblock;
    CHECK_EQ(ufs_mkdir(ufs, "/x"), UFSD_RC_OK, msg);

    snprintf(msg, sizeof msg, "rmdir %s: rc", path);
    CHECK_EQ(ufs_rmdir(ufs, path), UFSD_RC_OK, msg);
    snprintf(msg, sizeof msg, "rmdir %s: the name is gone", path);
    CHECK_EQ(ufs_stat(ufs, "/x", &st), UFSD_RC_NOFILE, msg);
    snprintf(msg, sizeof msg, "rmdir %s: inode free again", path);
    CHECK_EQ(g_disk.sb.total_freeinode, freeinode, msg);
    snprintf(msg, sizeof msg, "rmdir %s: block free again", path);
    CHECK_EQ(g_disk.sb.total_freeblock, freeblock, msg);
    ufsfree(&ufs);
}

static void
test_rmdir_dot(void)
{
    static const DOTCASE cases[] = {
        { NULL, "/x/.",    0, UFSD_RC_INVALID },
        { NULL, "/x/./",   0, UFSD_RC_INVALID },
        { "/x", ".",       0, UFSD_RC_INVALID },
        { "/x", "./",      0, UFSD_RC_INVALID },
        { "/",  "x/..",    0, UFSD_RC_INVALID },
        { NULL, "/x/..",   0, UFSD_RC_INVALID },
        { NULL, "/x/../",  0, UFSD_RC_INVALID },
        { "/x", "..",      0, UFSD_RC_INVALID },
        { NULL, "/.",      1, UFSD_RC_INVALID },
        { NULL, "/..",     1, UFSD_RC_INVALID },
        { NULL, ".",       1, UFSD_RC_INVALID },
        { NULL, "/nope/.", 0, UFSD_RC_NOFILE },
    };

    for (unsigned i = 0; i < sizeof cases / sizeof cases[0]; i++)
        rmdir_dot_case(&cases[i]);

    rmdir_by_name("/x");
    rmdir_by_name("/x/");
}

/* ============================================================
** A directory that cannot be read (#416, #432)
**
** A lookup that could not read the directory, for a failed read or for want
** of its work buffer, answered "no such entry", and a request that creates a
** name added it a second time.  rmdir took a directory it could not read for
** an empty one.  Each case runs one request on the tree below and fails one
** read, or one allocation, per run.
**
**   /w/d/keep    a file in a directory
**   /w/e         an empty directory
**   /w/f         an empty file
** ============================================================ */

typedef struct tree {
    unsigned w;                     /* inode of /w                          */
    unsigned d;                     /* inode of /w/d                        */
} TREE;

static unsigned
ino_of(UFS *ufs, const char *path)
{
    UFSDLIST st;

    return ufs_stat(ufs, path, &st) == UFSD_RC_OK ? st.inode_number : 0U;
}

static UFS *
plant(unsigned blksize, TREE *t)
{
    UFS *ufs = start(blksize, 1000U, 1);
    int  ok;

    if (ufs == NULL) return NULL;
    ok = ufs_mkdir(ufs, "/w/d") == UFSD_RC_OK
         && ufs_mkdir(ufs, "/w/e") == UFSD_RC_OK
         && open_rc(ufs, "/w/d/keep", "w") == UFSD_RC_OK
         && open_rc(ufs, "/w/f", "w") == UFSD_RC_OK;
    if (!ok) CHECK(ok, "unreadable directory: the tree");
    t->w = ino_of(ufs, "/w");
    t->d = ino_of(ufs, "/w/d");
    return ufs;
}

/* Let the n-th read, or the n-th allocation, from here on fail. */
static void
arm(unsigned n, int alloc)
{
    g_reads      = 0U;
    g_allocs     = 0U;
    g_hits       = 0U;
    g_fail_read  = alloc ? 0U : n;
    g_fail_alloc = alloc ? n : 0U;
}

static void
disarm(void)
{
    g_fail_read  = 0U;
    g_fail_write = 0U;
    g_fail_alloc = 0U;
    g_sb_counts  = 0;
}

/* How often `name` is in the directory, read from the volume itself. */
static unsigned
entries(unsigned dir_ino, const char *name)
{
    UFSD_DINODE        d;
    const UFSD_DIRENT *de;
    unsigned           n = 0;

    if (ufsd_ino_read(&g_disk, dir_ino, &d) != UFSD_RC_OK) return 0;
    if ((d.mode & UFSD_IFMT) != UFSD_IFDIR) return 0;
    for (unsigned i = 0; i < 16U; i++) {
        if (d.addr[i] == 0 || i * g_blk >= d.filesize) continue;
        de = (const UFSD_DIRENT *)sector(d.addr[i]);
        for (unsigned j = 0; j < g_blk / sizeof *de; j++, de++)
            if (de->ino != 0 && strcmp(de->name, name) == 0) n++;
    }
    return n;
}

/* The requests, straight to the server: libufs takes no part in a failure.
** A handle an open returns is closed by the caller, with nothing failing. */
static int
open_as(const char *path, unsigned mode, unsigned func)
{
    char data[64];
    char resp[UFSREQ_MAX_INLINE];

    if (func != UFSREQ_FOPEN)
        return srv_path(&g_sess, func, path);
    memcpy(data, &mode, sizeof mode);
    strcpy(data + 4, path);
    return srv_call(&g_sess, UFSREQ_FOPEN, data,
                    4U + (unsigned)strlen(path) + 1U, NULL, resp);
}

typedef struct request {
    const char *name;
    unsigned    func;
    unsigned    mode;               /* of an open                           */
    const char *path;
    const char *gone;               /* leaf in /w the request removes       */
    int         rc;                 /* when nothing fails                   */
} REQUEST;

static const REQUEST g_requests[] = {
    { "mkdir /w/d",    UFSREQ_MKDIR,   0, "/w/d",    NULL, UFSD_RC_EXIST    },
    { "mkdir /w/f",    UFSREQ_MKDIR,   0, "/w/f",    NULL, UFSD_RC_EXIST    },
    { "open /w/f for writing",
                       UFSREQ_FOPEN,   UFSD_OPEN_WRITE,
                                          "/w/f",    NULL, UFSD_RC_OK       },
    { "open /w/f for reading",
                       UFSREQ_FOPEN,   UFSD_OPEN_READ,
                                          "/w/f",    NULL, UFSD_RC_OK       },
    { "stat /w/f",     UFSREQ_STAT,    0, "/w/f",    NULL, UFSD_RC_OK       },
    { "stat /w/none",  UFSREQ_STAT,    0, "/w/none", NULL, UFSD_RC_NOFILE   },
    { "chgdir /w/d",   UFSREQ_CHGDIR,  0, "/w/d",    NULL, UFSD_RC_OK       },
    { "diropen /w/d",  UFSREQ_DIROPEN, 0, "/w/d",    NULL, UFSD_RC_OK       },
    { "remove /w/f",   UFSREQ_REMOVE,  0, "/w/f",    "f",  UFSD_RC_OK       },
    { "rmdir /w/d",    UFSREQ_RMDIR,   0, "/w/d",    "d",  UFSD_RC_NOTEMPTY },
    { "rmdir /w/e",    UFSREQ_RMDIR,   0, "/w/e",    "e",  UFSD_RC_OK       },
};

typedef struct tally {
    unsigned runs;
    unsigned answered;              /* runs not answered with 52            */
    unsigned twice;                 /* a name is in a directory twice       */
    unsigned lost;                  /* /w/d or /w/d/keep is gone            */
    unsigned changed;               /* volume or handles changed although
                                    ** the name was not removed             */
} TALLY;

static void
each_failure(const REQUEST *r, unsigned blksize, int alloc)
{
    TALLY t = { 0U, 0U, 0U, 0U, 0U };
    char  how[100];
    char  msg[160];

    snprintf(how, sizeof how, "%s, %u, one failed %s", r->name, blksize,
             alloc ? "allocation" : "read");
    for (unsigned n = 1U; ; n++) {
        static UFSD_GFILE  none[UFSD_MAX_GFILES];
        TREE               tree;
        UFS               *ufs = plant(blksize, &tree);
        UFSD_SB            sb_was;
        unsigned char     *img_was;
        size_t             size;
        int                rc;

        if (ufs == NULL) {
            CHECK(0, how);
            return;
        }
        size    = (size_t)g_nblk * g_blk;
        img_was = (unsigned char *)malloc(size);
        if (img_was == NULL) return;
        memcpy(img_was, g_img, size);
        memcpy(&sb_was, &g_disk.sb, sizeof sb_was);

        arm(n, alloc);
        rc = open_as(r->path, r->mode, r->func);
        disarm();

        if (g_hits == 0U) {         /* past the last one                    */
            free(img_was);
            snprintf(msg, sizeof msg, "%s: rc when nothing fails", how);
            CHECK_EQ(rc, r->rc, msg);
            ufsfree(&ufs);
            break;
        }

        t.runs++;
        if (rc != UFSD_RC_IO) t.answered++;
        if (entries(tree.w, "d") > 1U || entries(tree.w, "e") > 1U
            || entries(tree.w, "f") > 1U || entries(tree.d, "keep") > 1U)
            t.twice++;
        if (entries(tree.w, "d") == 0U || entries(tree.d, "keep") == 0U)
            t.lost++;
        if ((r->gone == NULL || entries(tree.w, r->gone) != 0U)
            && (memcmp(g_img, img_was, size) != 0
                || memcmp(&g_disk.sb, &sb_was, sizeof sb_was) != 0
                || memcmp(g_gfiles, none, sizeof none) != 0
                || strcmp(g_ufs.cwd, "/") != 0))
            t.changed++;
        free(img_was);
        ufsfree(&ufs);
    }

    snprintf(msg, sizeof msg, "%s: something failed", how);
    CHECK(t.runs > 0U, msg);
    snprintf(msg, sizeof msg, "%s: runs not answered with 52", how);
    CHECK_EQ(t.answered, 0, msg);
    snprintf(msg, sizeof msg, "%s: runs with a name twice", how);
    CHECK_EQ(t.twice, 0, msg);
    snprintf(msg, sizeof msg, "%s: runs that lost /w/d or /w/d/keep", how);
    CHECK_EQ(t.lost, 0, msg);
    snprintf(msg, sizeof msg, "%s: runs that changed something", how);
    CHECK_EQ(t.changed, 0, msg);
}

/* A directory of several blocks: /w/m with NMANY files, m00 first. */
#define NMANY 70U

static const char *
many(unsigned i)
{
    static char path[16];

    snprintf(path, sizeof path, "/w/m/m%02u", i);
    return path;
}

/* Every file from `from` to `to` - 1 stays, the others are removed again. */
static UFS *
plant_many(unsigned blksize, unsigned from, unsigned to, UFSD_DINODE *dir)
{
    UFS      *ufs = start(blksize, 1000U, 1);
    unsigned  i;
    int       ok;

    memset(dir, 0, sizeof *dir);
    if (ufs == NULL) return NULL;
    ok = ufs_mkdir(ufs, "/w/m") == UFSD_RC_OK;
    for (i = 0; i < NMANY; i++)
        ok = ok && open_rc(ufs, many(i), "w") == UFSD_RC_OK;
    for (i = 0; i < NMANY; i++)
        if (i < from || i >= to)
            ok = ok && ufs_remove(ufs, many(i)) == UFSD_RC_OK;
    ok = ok && ufsd_ino_read(&g_disk, ino_of(ufs, "/w/m"), dir) == UFSD_RC_OK
         && dir->addr[1] != 0U;
    CHECK(ok, "several blocks: the tree");
    return ufs;
}

/* rmdir /w/m with the files [from, to) left in it and block `bad` of the
** directory unreadable; bad < 0: every block can be read. */
static void
rmdir_many(unsigned blksize, unsigned from, unsigned to, int bad, int want,
           const char *what)
{
    UFSD_DINODE  dir;
    UFS         *ufs = plant_many(blksize, from, to, &dir);
    char         msg[160];

    if (ufs == NULL) return;
    if (bad >= 0) g_bad_read = dir.addr[bad];
    snprintf(msg, sizeof msg, "several blocks, %u: %s: rc", blksize, what);
    CHECK_EQ(ufs_rmdir(ufs, "/w/m"), want, msg);
    g_bad_read = 0;
    snprintf(msg, sizeof msg, "several blocks, %u: %s: the name", blksize,
             what);
    CHECK_EQ(ino_of(ufs, "/w/m") != 0U, want != UFSD_RC_OK, msg);
    ufsfree(&ufs);
}

/* The first block cannot be read: a name in a later block is still found,
** nothing else counts as "not there". */
static void
names_behind_a_bad_block(unsigned blksize)
{
    UFSD_DINODE  dir;
    UFS         *ufs = plant_many(blksize, 0U, NMANY, &dir);
    UFSDLIST     st;
    unsigned     w_m;
    char         msg[160];

    if (ufs == NULL) return;
    w_m = ino_of(ufs, "/w/m");
    g_bad_read = dir.addr[0];

#define BEHIND(call, want)                                                  \
    do {                                                                    \
        snprintf(msg, sizeof msg, "bad first block, %u: " #call, blksize);  \
        CHECK_EQ(call, want, msg);                                          \
    } while (0)

    BEHIND(ufs_stat(ufs, many(NMANY - 1U), &st), UFSD_RC_OK);
    BEHIND(ufs_stat(ufs, many(0U), &st),         UFSD_RC_IO);
    BEHIND(ufs_stat(ufs, "/w/m/none", &st),      UFSD_RC_IO);
    BEHIND(open_rc(ufs, many(0U), "w"),          UFSD_RC_IO);
    BEHIND(ufs_mkdir(ufs, many(0U)),             UFSD_RC_IO);
    BEHIND(ufs_mkdir(ufs, "/w/m/new"),           UFSD_RC_IO);
    BEHIND(ufs_remove(ufs, many(0U)),            UFSD_RC_IO);
    BEHIND(ufs_remove(ufs, many(NMANY - 1U)),    UFSD_RC_OK);
#undef BEHIND

    /* The directory layer itself: remove reads the blocks a second time. */
    snprintf(msg, sizeof msg, "bad first block, %u: dir_remove of a name "
             "that is not in a readable block", blksize);
    CHECK_EQ(ufsd_dir_remove(&g_disk, w_m, "m00"), UFSD_RC_IO, msg);

    g_bad_read = 0;
    snprintf(msg, sizeof msg, "bad first block, %u: m00 once", blksize);
    CHECK_EQ(entries(w_m, "m00"), 1, msg);
    snprintf(msg, sizeof msg, "bad first block, %u: no new name", blksize);
    CHECK_EQ(entries(w_m, "new"), 0, msg);
    ufsfree(&ufs);
}

/* The mount makes the directory of a mount point (UFSD122W on an error) and
** then looks it up (UFSD126W).  No request runs these two. */
static int
mkdir_p_old(void)
{
    return ufsd_mkdir_p(&g_disk, "/w/d");
}

static int
mkdir_p_new(void)
{
    return ufsd_mkdir_p(&g_disk, "/w/d/new/sub");
}

static int
lookup_keep(void)
{
    unsigned ino = 1U;
    int      rc  = ufsd_path_lookup(&g_disk, UFSD_ROOT_INO, "/w/d/keep",
                                    NULL, NULL, &ino);

    if (rc != UFSD_RC_OK) return ino == 0U ? rc : UFSD_RC_INVALID;
    return ino != 0U ? UFSD_RC_OK : UFSD_RC_NOFILE;
}

/* `complete`: a run that fails must answer 52 and write nothing.  Without it
** the call creates two directories, and a failure behind the first one leaves
** that one; no name may be there twice. */
static void
mount_each_failure(const char *name, int (*call)(void), int complete,
                   unsigned blksize, int alloc)
{
    TALLY t = { 0U, 0U, 0U, 0U, 0U };
    char  how[100];
    char  msg[160];

    snprintf(how, sizeof how, "%s, %u, one failed %s", name, blksize,
             alloc ? "allocation" : "read");
    for (unsigned n = 1U; ; n++) {
        TREE           tree;
        UFS           *ufs = plant(blksize, &tree);
        unsigned char *img_was;
        size_t         size;
        unsigned       made = 0U;
        int            rc;

        if (ufs == NULL) {
            CHECK(0, how);
            return;
        }
        size    = (size_t)g_nblk * g_blk;
        img_was = (unsigned char *)malloc(size);
        if (img_was == NULL) return;
        memcpy(img_was, g_img, size);

        arm(n, alloc);
        rc = call();
        disarm();

        if (entries(tree.d, "new") != 0U) made = ino_of(ufs, "/w/d/new");
        if (entries(tree.w, "d") != 1U || entries(tree.d, "keep") != 1U
            || entries(tree.d, "new") > 1U
            || (made != 0U && entries(made, "sub") > 1U))
            t.twice++;

        if (g_hits == 0U) {         /* past the last one                    */
            free(img_was);
            snprintf(msg, sizeof msg, "%s: rc when nothing fails", how);
            CHECK_EQ(rc, UFSD_RC_OK, msg);
            ufsfree(&ufs);
            break;
        }

        t.runs++;
        if (complete) {
            if (rc != UFSD_RC_IO) t.answered++;
            if (memcmp(g_img, img_was, size) != 0) t.changed++;
        } else if (rc == UFSD_RC_OK
                   && (entries(tree.d, "new") != 1U || made == 0U
                       || entries(made, "sub") != 1U)) {
            /* A failed read in the allocator is not one of the directory:
            ** it takes the next group and the call may still succeed, but
            ** then both directories are there. */
            t.answered++;
        }
        free(img_was);
        ufsfree(&ufs);
    }

    snprintf(msg, sizeof msg, "%s: something failed", how);
    CHECK(t.runs > 0U, msg);
    snprintf(msg, sizeof msg, "%s: runs answered wrongly", how);
    CHECK_EQ(t.answered, 0, msg);
    snprintf(msg, sizeof msg, "%s: runs with a name twice or gone", how);
    CHECK_EQ(t.twice, 0, msg);
    snprintf(msg, sizeof msg, "%s: runs that changed something", how);
    CHECK_EQ(t.changed, 0, msg);
}

static void
test_unreadable_directory(void)
{
    static const unsigned sizes[] = { 512U, 4096U };

    for (unsigned s = 0; s < 2U; s++) {
        unsigned bs = sizes[s];

        for (unsigned i = 0;
             i < sizeof g_requests / sizeof g_requests[0]; i++) {
            each_failure(&g_requests[i], bs, 0);
            each_failure(&g_requests[i], bs, 1);
        }

        for (int alloc = 0; alloc <= 1; alloc++) {
            mount_each_failure("mkdir_p /w/d", mkdir_p_old, 1, bs, alloc);
            mount_each_failure("mkdir_p /w/d/new/sub", mkdir_p_new, 0, bs,
                               alloc);
            mount_each_failure("path lookup of /w/d/keep", lookup_keep, 1, bs,
                               alloc);
        }

        names_behind_a_bad_block(bs);

        /* The last file is in a later block than the first one. */
        rmdir_many(bs, 0U, 0U, -1, UFSD_RC_OK, "emptied");
        rmdir_many(bs, 0U, 0U, 1, UFSD_RC_IO, "emptied, bad block");
        rmdir_many(bs, NMANY - 1U, NMANY, -1, UFSD_RC_NOTEMPTY,
                   "a file in the last block");
        rmdir_many(bs, NMANY - 1U, NMANY, 0, UFSD_RC_IO,
                   "a file behind a bad block");
        rmdir_many(bs, 0U, 1U, 1, UFSD_RC_NOTEMPTY,
                   "a file in front of a bad block");
    }
}

/* ============================================================
** Opening an existing file for writing (#461)
**
** The open releases the blocks of the file.  Whatever read, write or
** allocation fails on the way, no block that an inode on the volume names may
** be free: the next file would get it.
** ============================================================ */

enum { F_READ, F_WRITE, F_ALLOC };

#define OLD_MAX (20U * 4096U)

static unsigned char g_old[OLD_MAX];
static unsigned char g_new[OLD_MAX];
static unsigned char g_back[OLD_MAX];

static int
holds(UFS *ufs, const char *path, const unsigned char *want, unsigned len)
{
    UFSFILE *fp;
    unsigned got;

    if (len > sizeof g_back) return 0;
    fp = ufs_fopen(ufs, path, "r");
    if (fp == NULL) return 0;
    got = ufs_fread(g_back, 1, len, fp);
    ufs_fclose(&fp);
    return got == len && memcmp(g_back, want, len) == 0;
}

typedef struct after {
    unsigned free_named;    /* named blocks in a free list                  */
    unsigned size_wrong;    /* the old file is neither whole nor empty      */
    unsigned shared;        /* blocks two files use, or cached while used   */
    unsigned old_wrong;     /* it kept its size and lost its content        */
    unsigned new_wrong;     /* the next file does not read back             */
} AFTER;

/* What the volume looks like after the open, and after a second file of the
** same size has been written. */
static void
after_open(UFS *ufs, unsigned len, AFTER *t)
{
    UFSDLIST st;
    AUDIT    a;
    unsigned size = len + 1U;

    /* The list of the running server, and the one a restart reads. */
    t->free_named += named_blocks_free(&g_disk.sb)
                     + named_blocks_free((const UFSD_SB *)sector(1U));
    if (ufs_stat(ufs, "/w/old", &st) == UFSD_RC_OK) size = st.filesize;
    if (size != 0U && size != len) t->size_wrong++;

    put_file(ufs, "/w/new", g_new, len);
    audit(&a);
    t->shared += a.shared + a.cache_used;
    if (size == len && !holds(ufs, "/w/old", g_old, len)) t->old_wrong++;
    if (!holds(ufs, "/w/new", g_new, len)) t->new_wrong++;
}

static void
check_after(const char *how, const AFTER *t)
{
    char msg[160];

    snprintf(msg, sizeof msg, "%s: named blocks that are free", how);
    CHECK_EQ(t->free_named, 0, msg);
    snprintf(msg, sizeof msg, "%s: old file neither whole nor empty", how);
    CHECK_EQ(t->size_wrong, 0, msg);
    snprintf(msg, sizeof msg, "%s: blocks used twice", how);
    CHECK_EQ(t->shared, 0, msg);
    snprintf(msg, sizeof msg, "%s: old file overwritten", how);
    CHECK_EQ(t->old_wrong, 0, msg);
    snprintf(msg, sizeof msg, "%s: new file wrong", how);
    CHECK_EQ(t->new_wrong, 0, msg);
}

static UFS *
plant_old(unsigned blksize, unsigned len)
{
    UFS *ufs = start(blksize, 400U, 1);

    fill(g_old, len, 1, 1);
    fill(g_new, len, 2, 1);
    if (ufs != NULL) put_file(ufs, "/w/old", g_old, len);
    return ufs;
}

/* One run per failure; what fails is counted from 1 until a run gets
** through. */
static void
open_each_failure(unsigned blksize, unsigned nblocks, int kind)
{
    static const char *const what[] = { "read", "write", "allocation" };
    unsigned len      = nblocks * blksize;
    unsigned runs     = 0U;
    unsigned answered = 0U;
    AFTER    t        = { 0U, 0U, 0U, 0U, 0U };
    char     how[100];
    char     msg[160];

    snprintf(how, sizeof how, "open for writing, %u, %u blocks, one failed %s",
             blksize, nblocks, what[kind]);
    for (unsigned n = 1U; ; n++) {
        UFS     *ufs = plant_old(blksize, len);
        unsigned hits;
        int      rc;

        if (ufs == NULL) {
            CHECK(0, how);
            return;
        }
        arm(n, kind == F_ALLOC);
        if (kind == F_WRITE) {
            g_fail_read  = 0U;
            g_fail_write = n;
            g_writes     = 0U;
        }
        g_sb_counts = kind == F_ALLOC;
        rc   = open_as("/w/old", UFSD_OPEN_WRITE, UFSREQ_FOPEN);
        hits = g_hits;
        disarm();

        after_open(ufs, len, &t);
        ufsfree(&ufs);
        if (hits == 0U) {           /* past the last one                    */
            snprintf(msg, sizeof msg, "%s: rc when nothing fails", how);
            CHECK_EQ(rc, UFSD_RC_OK, msg);
            break;
        }
        runs++;
        if (rc != UFSD_RC_IO) answered++;
    }

    snprintf(msg, sizeof msg, "%s: something failed", how);
    CHECK(runs > 0U, msg);
    snprintf(msg, sizeof msg, "%s: runs answered wrongly", how);
    CHECK_EQ(answered, 0, msg);
    check_after(how, &t);
}

/* How many of the n blocks are in the server's free list. */
static unsigned
listed_free(const unsigned *blk, unsigned n)
{
    unsigned found = 0U;

    for (unsigned k = 0; k < n; k++)
        for (unsigned i = 0; i < g_disk.sb.nfreeblock; i++)
            if (g_disk.sb.freeblock[i] == blk[k]) {
                found++;
                break;
            }
    return found;
}

/* The two places by name: the inode cannot be written, and the indirect
** block cannot be read.  In the second the indirect block and the blocks
** behind it stay unused; MODIFY REBUILD hands them out again. */
static void
open_bad_sector(const char *what, unsigned blksize, int indirect)
{
    unsigned    len = (indirect ? 20U : 3U) * blksize;
    UFS        *ufs = plant_old(blksize, len);
    AFTER       t   = { 0U, 0U, 0U, 0U, 0U };
    UFSD_DINODE d;
    UFSDLIST    st;
    unsigned    left[1U + 4U];      /* the indirect block and its 4 entries */
    char        how[100];
    char        msg[160];

    snprintf(how, sizeof how, "open for writing, %u, %s", blksize, what);
    if (ufs == NULL || ufs_stat(ufs, "/w/old", &st) != UFSD_RC_OK
        || ufsd_ino_read(&g_disk, st.inode_number, &d) != UFSD_RC_OK) {
        CHECK(0, how);
        return;
    }
    if (indirect) {
        g_bad_read = d.addr[16];
        left[0]    = d.addr[16];
        memcpy(&left[1], sector(d.addr[16]), 4U * sizeof left[0]);
    } else
        g_bad_write = g_disk.sb.ilist_sector
                      + (st.inode_number - 1U) / g_disk.sb.inodes_per_block;
    snprintf(msg, sizeof msg, "%s: rc", how);
    CHECK_EQ(open_as("/w/old", UFSD_OPEN_WRITE, UFSREQ_FOPEN), UFSD_RC_IO,
             msg);
    g_bad_read  = 0U;
    g_bad_write = 0U;

    after_open(ufs, len, &t);
    check_after(how, &t);

    if (indirect) {
        snprintf(msg, sizeof msg, "%s: the blocks left behind are not free",
                 how);
        CHECK_EQ(listed_free(left, 5U), 0, msg);
        snprintf(msg, sizeof msg, "%s: REBUILD", how);
        CHECK_EQ(ufsd_fil_rebuild(&g_anchor, 0U), UFSD_RC_OK, msg);
        snprintf(msg, sizeof msg, "%s: REBUILD frees them", how);
        CHECK_EQ(listed_free(left, 5U), 5U, msg);
        check_sound(how);
    }
    ufsfree(&ufs);
}

static void
test_open_truncate(void)
{
    static const unsigned sizes[] = { 512U, 4096U };

    for (unsigned s = 0; s < 2U; s++) {
        unsigned bs = sizes[s];

        for (int kind = F_READ; kind <= F_ALLOC; kind++) {
            open_each_failure(bs, 3U, kind);        /* direct blocks only */
            open_each_failure(bs, 20U, kind);       /* and an indirect one */
        }
        open_bad_sector("inode not written", bs, 0);
        open_bad_sector("indirect block unreadable", bs, 1);
    }
}

/* ============================================================
** An open that fails changes nothing and holds nothing (#514)
**
** An open for writing empties an existing file, or creates a new one.  When
** the file table (256 entries, all sessions) or the descriptors of the session
** (64) are used up, the open is refused, and it has to be refused before
** either happens.  The same holds when the library gets no storage for the
** handle.  An open that fails for any other reason leaves no table entry and
** no descriptor in use, and the library keeps no handle.
** ============================================================ */

#define OPEN_BLK     512U
#define OPEN_SIZE    (20U * OPEN_BLK + 100U)    /* with an indirect block */
#define SESSIONS     (UFSD_MAX_GFILES / UFSD_MAX_FD)

static unsigned char g_content[OPEN_SIZE];
static unsigned char g_before[400U * OPEN_BLK];
static UFSD_SB       g_sb_before;
static UFSD_SESSION  g_other[SESSIONS];     /* who else has files open */

/* A volume with the file /w/a and the directory /w/d; nothing is open. */
static UFS *
open_volume(void)
{
    UFS *ufs = start(OPEN_BLK, 400U, 1);

    CHECK(ufs != NULL, "open: volume");
    if (ufs == NULL) exit(8);
    fill(g_content, OPEN_SIZE, 1, 1);
    put_file(ufs, "/w/a", g_content, OPEN_SIZE);
    CHECK(ufs_mkdir(ufs, "/w/d") == UFSD_RC_OK, "open: mkdir");
    return ufs;
}

static unsigned
entries_used(void)
{
    unsigned n = 0U;

    for (unsigned i = 0; i < UFSD_MAX_GFILES; i++)
        if (g_gfiles[i].flags & UFSD_GF_USED) n++;
    return n;
}

static unsigned
descriptors_used(void)
{
    unsigned n = 0U;

    for (unsigned i = 0; i < UFSD_MAX_FD; i++)
        if (g_sess.fd_table[i].gfile_idx != UFSD_FD_UNUSED) n++;
    return n;
}

/* n descriptors of this session are taken. */
static void
fill_session(unsigned n)
{
    unsigned ok = 0U;

    for (unsigned i = 0; i < n; i++)
        if (srv_open_as(&g_sess, "/w/a", UFSD_OPEN_READ) >= 0) ok++;
    CHECK_EQ(ok, n, "the session has its files open");
}

/* n entries of the file table are taken by other sessions, 64 each at most. */
static void
fill_table(unsigned n)
{
    unsigned ok = 0U;

    for (unsigned i = 0; i < n; i++) {
        unsigned s = i / UFSD_MAX_FD;

        if (i % UFSD_MAX_FD == 0U) {
            memcpy(&g_other[s], &g_sess, sizeof g_sess);
            for (unsigned fd = 0; fd < UFSD_MAX_FD; fd++)
                g_other[s].fd_table[fd].gfile_idx = UFSD_FD_UNUSED;
        }
        if (srv_open_as(&g_other[s], "/w/a", UFSD_OPEN_READ) >= 0) ok++;
    }
    CHECK_EQ(ok, n, "the other sessions have their files open");
}

/* The volume and the superblock the server holds: what a refused open must
** not change. */
static void
keep_volume(void)
{
    memcpy(g_before, g_img, sizeof g_before);
    g_sb_before = g_disk.sb;
}

static int
volume_unchanged(void)
{
    return memcmp(g_before, g_img, sizeof g_before) == 0
           && memcmp(&g_sb_before, &g_disk.sb, sizeof g_sb_before) == 0;
}

static unsigned
size_of(UFS *ufs, const char *path)
{
    UFSDLIST st;

    memset(&st, 0, sizeof st);
    CHECK(ufs_stat(ufs, path, &st) == UFSD_RC_OK, "stat");
    return st.filesize;
}

static int
absent(UFS *ufs, const char *path)
{
    UFSDLIST st;

    return ufs_stat(ufs, path, &st) == UFSD_RC_NOFILE;
}

/* mine descriptors are taken in this session, others entries by other
** sessions: the open for writing is refused and nothing has changed. */
static void
open_refused(const char *label, unsigned mine, unsigned others)
{
    static unsigned char got[OPEN_SIZE];
    UFS     *ufs = open_volume();
    UFSFILE *fp;

    printf("  %s\n", label);
    fill_session(mine);
    fill_table(others);
    keep_volume();

    fp = ufs_fopen(ufs, "/w/a", "w");
    CHECK(fp == NULL, "existing file: the open is refused");
    CHECK_EQ(ufs->last_rc, UFSD_RC_NOREQ, "existing file: NOREQ");
    CHECK_EQ(size_of(ufs, "/w/a"), OPEN_SIZE,
             "existing file: the size is unchanged");
    CHECK(volume_unchanged(), "existing file: the disk is unchanged");

    fp = ufs_fopen(ufs, "/w/new", "w");
    CHECK(fp == NULL, "new file: the open is refused");
    CHECK_EQ(ufs->last_rc, UFSD_RC_NOREQ, "new file: NOREQ");
    CHECK(absent(ufs, "/w/new"), "new file: it does not exist");
    CHECK(volume_unchanged(), "new file: the disk is unchanged");

    CHECK_EQ(entries_used(), mine + others, "no table entry more");
    CHECK_EQ(descriptors_used(), mine, "no descriptor more");

    /* the content, read in a session with every descriptor free */
    memset(g_gfiles, 0, sizeof g_gfiles);
    for (unsigned i = 0; i < UFSD_MAX_FD; i++)
        g_sess.fd_table[i].gfile_idx = UFSD_FD_UNUSED;
    memset(got, 0, sizeof got);
    fp = ufs_fopen(ufs, "/w/a", "r");
    CHECK(fp != NULL, "existing file: opened for reading");
    if (fp != NULL) {
        CHECK_EQ(ufs_fread(got, 1, OPEN_SIZE, fp), OPEN_SIZE,
                 "existing file: read in full");
        ufs_fclose(&fp);
    }
    CHECK(memcmp(got, g_content, OPEN_SIZE) == 0,
          "existing file: the content is unchanged");
    ufsfree(&ufs);
}

/* One entry and one descriptor are left: the open works. */
static void
open_last_slot(const char *label, unsigned mine, unsigned others,
               const char *path)
{
    UFS     *ufs = open_volume();
    UFSFILE *fp;

    printf("  %s\n", label);
    fill_session(mine);
    fill_table(others);
    fp = ufs_fopen(ufs, path, "w");
    CHECK(fp != NULL, "the last slot is given out");
    CHECK_EQ(entries_used(), mine + others + 1U, "one table entry more");
    CHECK_EQ(descriptors_used(), mine + 1U, "one descriptor more");
    ufs_fclose(&fp);
    CHECK_EQ(size_of(ufs, path), 0U, "the file is empty");
    ufsfree(&ufs);
}

/* With both tables full the other refusals are what they were. */
static void
open_other_refusals_when_full(void)
{
    UFS *ufs = open_volume();

    printf("  full tables, other refusals\n");
    fill_session(UFSD_MAX_FD);
    fill_table(UFSD_MAX_GFILES - UFSD_MAX_FD);
    keep_volume();

    CHECK(ufs_fopen(ufs, "/w/d", "w") == NULL, "a directory");
    CHECK_EQ(ufs->last_rc, UFSD_RC_ISDIR, "a directory: ISDIR");
    CHECK(ufs_fopen(ufs, "/w/none", "r") == NULL, "no such file");
    CHECK_EQ(ufs->last_rc, UFSD_RC_NOFILE, "no such file: NOFILE");
    CHECK(ufs_fopen(ufs, "/none/a", "w") == NULL, "no such directory");
    CHECK_EQ(ufs->last_rc, UFSD_RC_NOFILE, "no such directory: NOFILE");
    CHECK(ufs_fopen(ufs, "/w/a/x", "w") == NULL, "a name below a file");
    CHECK_EQ(ufs->last_rc, UFSD_RC_NOTDIR, "a name below a file: NOTDIR");

    strcpy(g_disk.mount_owner, "OTHER");
    CHECK(ufs_fopen(ufs, "/w/a", "w") == NULL, "not the mount owner");
    CHECK_EQ(ufs->last_rc, UFSD_RC_EACCES, "not the mount owner: EACCES");
    CHECK(ufs_fopen(ufs, "/w/new", "w") == NULL, "no permission to create");
    CHECK_EQ(ufs->last_rc, UFSD_RC_EACCES, "no permission to create: EACCES");
    g_disk.mount_owner[0] = '\0';

    g_disk.mount_mode = UFSD_MOUNT_RO;
    CHECK(ufs_fopen(ufs, "/w/a", "w") == NULL, "read only");
    CHECK_EQ(ufs->last_rc, UFSD_RC_ROFS, "read only: ROFS");
    g_disk.mount_mode = UFSD_MOUNT_RW;

    CHECK(volume_unchanged(), "the disk is unchanged");
    ufsfree(&ufs);
}

static void
open_without_handle(const char *path, const char *mode)
{
    UFS     *ufs = open_volume();
    const UFSFILE *fp;
    unsigned sent;
    int      live;

    printf("  no storage for the handle: %s \"%s\"\n", path, mode);
    keep_volume();
    sent      = g_lb_sent;
    live      = g_lb_live;
    g_lb_fail = 1;
    fp = ufs_fopen(ufs, path, mode);
    g_lb_fail = 0;

    CHECK(fp == NULL, "the open fails");
    CHECK_EQ(ufs->last_rc, UFSD_RC_IO, "with UFSD_RC_IO");
    CHECK_EQ(g_lb_sent - sent, 0U, "no request goes to the server");
    CHECK_EQ(g_lb_live, live, "the library holds nothing more");
    CHECK_EQ(entries_used(), 0U, "no table entry is in use");
    CHECK_EQ(descriptors_used(), 0U, "no descriptor is in use");
    CHECK(volume_unchanged(), "the disk is unchanged");
    CHECK_EQ(size_of(ufs, "/w/a"), OPEN_SIZE, "the file has its size");
    CHECK(absent(ufs, "/w/new"), "the new file does not exist");
    ufsfree(&ufs);
}

/* The open failed: nothing is held, here or in the server. */
static void
open_holds_nothing(UFS *ufs, const char *path, const char *mode,
                   const char *label)
{
    int      live = g_lb_live;
    const UFSFILE *fp = ufs_fopen(ufs, path, mode);
    char     msg[160];

    snprintf(msg, sizeof msg, "%s: the open fails", label);
    CHECK(fp == NULL, msg);
    snprintf(msg, sizeof msg, "%s: no table entry is in use", label);
    CHECK_EQ(entries_used(), 0U, msg);
    snprintf(msg, sizeof msg, "%s: no descriptor is in use", label);
    CHECK_EQ(descriptors_used(), 0U, msg);
    snprintf(msg, sizeof msg, "%s: the library holds no handle", label);
    CHECK_EQ(g_lb_live, live, msg);
}

static void
open_refusals_hold_nothing(void)
{
    UFS *ufs = open_volume();
    int  live;

    printf("  refused opens hold nothing\n");
    open_holds_nothing(ufs, "/w/d", "w", "a directory");
    open_holds_nothing(ufs, "/w/none", "r", "no such file");
    strcpy(g_disk.mount_owner, "OTHER");
    open_holds_nothing(ufs, "/w/a", "w", "not the mount owner");
    g_disk.mount_owner[0] = '\0';

    /* an answer without a descriptor: the handle is given back */
    live    = g_lb_live;
    g_short = 1;
    CHECK(ufs_fopen(ufs, "/w/a", "r") == NULL, "short answer");
    g_short = 0;
    CHECK_EQ(g_lb_live, live, "short answer: the handle is freed");
    ufsfree(&ufs);
}

/* The n-th read, write or allocation of the server fails, for every n the open
** has. */
static void
open_failures_hold_nothing(const char *path)
{
    static const char *const what[] = { "read", "write", "allocation" };

    for (int kind = F_READ; kind <= F_ALLOC; kind++) {
        unsigned failed = 0U;
        unsigned n;
        char     msg[120];

        for (n = 1U; n < 500U; n++) {
            UFS     *ufs = open_volume();
            UFSFILE *fp;
            int      live = g_lb_live;
            unsigned hits;

            arm(n, kind == F_ALLOC);
            if (kind == F_WRITE) {
                g_fail_read  = 0U;
                g_fail_write = n;
                g_writes     = 0U;
            }
            g_sb_counts = kind == F_ALLOC;
            fp   = ufs_fopen(ufs, path, "w");
            hits = g_hits;
            disarm();

            if (fp == NULL) {
                failed++;
                CHECK_EQ(entries_used(), 0U, "failed open: no table entry");
                CHECK_EQ(descriptors_used(), 0U, "failed open: no descriptor");
                CHECK_EQ(g_lb_live, live, "failed open: no handle");
            } else {
                ufs_fclose(&fp);
            }
            ufsfree(&ufs);
            if (hits == 0U) break;
        }
        printf("  %s: %u %ss, %u failed opens\n", path, n - 1U, what[kind],
               failed);
        snprintf(msg, sizeof msg, "%s: opens failed (%s)", path, what[kind]);
        CHECK(failed > 0U, msg);
    }
}

static void
test_open_refused(void)
{
    open_refused("64 files open in the session", UFSD_MAX_FD, 0U);
    open_refused("256 files open in all sessions", 0U, UFSD_MAX_GFILES);
    open_refused("both tables full", UFSD_MAX_FD,
                 UFSD_MAX_GFILES - UFSD_MAX_FD);
    open_last_slot("63 files open in the session", UFSD_MAX_FD - 1U, 0U,
                   "/w/a");
    open_last_slot("255 files open in all sessions", 0U,
                   UFSD_MAX_GFILES - 1U, "/w/a");
    open_last_slot("255 files open, a new file", 0U, UFSD_MAX_GFILES - 1U,
                   "/w/new");
    open_other_refusals_when_full();

    open_without_handle("/w/a", "w");
    open_without_handle("/w/new", "w");
    open_without_handle("/w/none", "r");

    open_refusals_hold_nothing();
    open_failures_hold_nothing("/w/a");
    open_failures_hold_nothing("/w/new");
}

/* ============================================================
** A session token across a restart (#469)
**
** The token is all that names a session.  A client that was running while
** UFSD was stopped and started again still holds its old one.
** ============================================================ */

/* One start of the server, as far as sessions go: main() clears UFSD_STC,
** then the session table is set up. */
static void
server_start(uclock64_t now)
{
    memset(&g_stc, 0, sizeof g_stc);
    memset(&g_anchor, 0, sizeof g_anchor);
    g_anchor.server_stc = &g_stc;
    g_clock = now;
    CHECK_EQ(ufsd_sess_init(&g_anchor), 0, "restart: session table");
}

static void
test_token_after_restart(void)
{
    UFSD_SESSION *sess;
    UFSREQ        req;
    unsigned      old, token;

    server_start(1000000000ULL);
    sess = open_session(1U);
    CHECK(sess != NULL, "restart: session of the first server");
    if (sess == NULL) return;
    old = sess->token;
    ufsd_sess_free(&g_anchor);

    /* 90 seconds later, another job is the first client. */
    server_start(1090000000ULL);
    sess = open_session(2U);
    CHECK(sess != NULL, "restart: session of the second server");
    if (sess == NULL) return;
    token = sess->token;
    printf("  token before the restart %08X, after it %08X\n", old, token);
    CHECK_EQ(token >> 16, old >> 16, "restart: the same slot again");
    CHECK(token != old, "restart: the token is not the old one");

    memset(&req, 0, sizeof req);
    req.session_token = old;
    req.data_len      = 18U;
    memcpy(req.data, "INTRUDER", 9);
    CHECK(ufsd_sess_find(&g_anchor, old) == NULL,
          "restart: the old token finds no session");
    CHECK_EQ(ufsd_sess_setuser(&g_anchor, &req), UFSD_RC_BADSESS,
             "restart: SETUSER with the old token");
    CHECK_EQ(ufsd_sess_close(&g_anchor, &req), UFSD_RC_BADSESS,
             "restart: SESS_CLOSE with the old token");
    CHECK(ufsd_sess_find(&g_anchor, token) == sess,
          "restart: the new session is still there");
    CHECK_EQ(sess->owner[0], '\0', "restart: and its owner unchanged");
    ufsd_sess_free(&g_anchor);
}

/* ============================================================
** The indirect block cannot be looked up (#567)
**
** A failed read of the indirect block, or no storage for its buffer, was
** answered like a block that is not there.  A read then ended without an
** error, and a write put a new, empty block in the place of the existing one.
**
** /w/f has 17 blocks and 100 bytes of 4096: the last two come through the
** indirect block.
** ============================================================ */

#define IBS      4096U
#define IDIRECT  (16U * IBS)            /* what the direct blocks hold      */
#define IHEAD    (17U * IBS + 100U)     /* the size of /w/f                 */
#define IADD     100U                   /* what a request appends to it     */

/* The open file behind a descriptor of the test's session. */
static UFSD_GFILE *
gfile_of(int fd)
{
    return &g_gfiles[g_sess.fd_table[fd].gfile_idx];
}

static UFSD_DINODE
inode_of(int fd)
{
    UFSD_DINODE d;

    memset(&d, 0, sizeof d);
    CHECK_EQ(ufsd_ino_read(&g_disk, gfile_of(fd)->ino, &d), UFSD_RC_OK,
             "indirect: the inode can be read");
    return d;
}

/* /w/f with IHEAD bytes of g_old, open for writing, the position at its end.
** g_new is what a request writes over it. */
static UFS *
plant_head(int *fd)
{
    UFS     *ufs = start(IBS, 400U, 1);
    unsigned at, n, w;

    *fd = -1;
    if (ufs == NULL) return NULL;
    fill(g_old, OLD_MAX, 1, 1);
    fill(g_new, OLD_MAX, 2, 1);
    *fd = srv_open("/w/f");
    if (*fd < 0) {              /* no descriptor to look behind */
        ufsfree(&ufs);
        return NULL;
    }
    for (at = 0; at < IHEAD; at += w) {
        n = IHEAD - at > IBS ? IBS : IHEAD - at;
        w = 0;
        if (srv_write(*fd, g_old + at, n, &w) != UFSD_RC_OK || w == 0) break;
    }
    CHECK_EQ(at, IHEAD, "indirect: /w/f written");
    return ufs;
}

/* Reads /w/f back into g_back and returns its size. */
static unsigned
read_back(UFS *ufs)
{
    UFSFILE *fp = ufs_fopen(ufs, "/w/f", "r");
    unsigned got;

    if (fp == NULL) return 0;
    memset(g_back, 0, sizeof g_back);
    got = ufs_fread(g_back, 1, OLD_MAX, fp);
    ufs_fclose(&fp);
    return got;
}

/* Through libufs: the 16 direct blocks come back, then the read fails.  A
** request that only reaches into the 17th block fails as a whole. */
static void
test_read_indirect_unreadable(void)
{
    UFS     *ufs;
    UFSFILE *fp;
    unsigned got;
    int      fd;

    ufs = plant_head(&fd);
    CHECK(ufs != NULL, "read, indirect unreadable: set up");
    if (ufs == NULL) return;
    g_bad_read = inode_of(fd).addr[16];
    srv_close(fd);

    fp = ufs_fopen(ufs, "/w/f", "r");
    CHECK(fp != NULL, "read, indirect unreadable: open");
    if (fp != NULL) {
        memset(g_back, 0, sizeof g_back);
        got = ufs_fread(g_back, 1, IHEAD, fp);
        CHECK_EQ(got, IDIRECT, "read, indirect unreadable: 16 blocks");
        CHECK_EQ(memcmp(g_back, g_old, IDIRECT), 0,
                 "read, indirect unreadable: the 16 blocks are right");
        CHECK_EQ(ufs_ferror(fp), UFSD_RC_IO,
                 "read, indirect unreadable: error 52");
        CHECK_EQ(ufs_feof(fp), 0,
                 "read, indirect unreadable: not the end of the file");
        ufs_fclose(&fp);
    }

    fp = ufs_fopen(ufs, "/w/f", "r");
    CHECK(fp != NULL, "read in pieces: open");
    if (fp != NULL) {
        unsigned n;

        got = 0;
        while ((n = ufs_fread(g_back, 1, 100U, fp)) != 0U) got += n;
        CHECK_EQ(got, IDIRECT / 100U * 100U,
                 "read in pieces: the requests in front of the 17th block");
        CHECK_EQ(ufs_ferror(fp), UFSD_RC_IO, "read in pieces: error 52");
        ufs_fclose(&fp);
    }
    g_bad_read = 0;
    ufsfree(&ufs);
}

/* One read of a block behind the indirect block, each allocation of the
** server failing once: an error, or the right bytes.  Never "0 bytes, no
** error", which is what the end of the file looks like. */
static void
test_read_no_storage(void)
{
    unsigned char *buf = (unsigned char *)malloc(IBS);
    UFS           *ufs;
    unsigned       runs = 0, wrong = 0, n, got;
    int            fd, rfd, rc;

    ufs = plant_head(&fd);
    CHECK(ufs != NULL && buf != NULL, "read, no storage: set up");
    if (ufs == NULL || buf == NULL) {
        free(buf);
        ufsfree(&ufs);
        return;
    }
    srv_close(fd);
    rfd = srv_open_as(&g_sess, "/w/f", UFSD_OPEN_READ);
    CHECK(rfd >= 0, "read, no storage: open");
    if (rfd < 0) {
        free(buf);
        ufsfree(&ufs);
        return;
    }

    for (n = 1U; ; n++) {
        gfile_of(rfd)->position = IDIRECT;
        got = 0;
        arm(n, 1);
        rc = srv_read_rc(&g_sess, rfd, buf, IBS, &got);
        disarm();
        if (g_hits == 0U) break;
        runs++;
        if (rc == UFSD_RC_OK
                ? got == 0U || memcmp(buf, g_old + IDIRECT, got) != 0
                : rc != UFSD_RC_IO || got != 0U)
            wrong++;
    }
    CHECK(runs > 0U, "read, no storage: something failed");
    CHECK_EQ(wrong, 0, "read, no storage: runs neither 52 nor the data");
    CHECK_EQ(rc, UFSD_RC_OK, "read, no storage: rc when nothing fails");
    CHECK_EQ(got, IBS, "read, no storage: bytes when nothing fails");

    srv_close(rfd);
    free(buf);
    ufsfree(&ufs);
}

/* Appends IADD bytes to /w/f with one read, or one allocation, of the server
** failing: every such request fails and leaves the file as it was.  This goes
** through the lookup of the indirect block and through the inode write. */
static void
append_each_failure(int alloc)
{
    const char *kind = alloc ? "allocation" : "read";
    unsigned    runs = 0, answered = 0, counted = 0, moved = 0, lost = 0,
                taken = 0;
    char        msg[160];

    for (unsigned n = 1U; ; n++) {
        int      fd, rc;
        UFS     *ufs = plant_head(&fd);
        unsigned freeblock, unused, hits, w = 0, pos, size;

        CHECK(ufs != NULL, "append, one failure: set up");
        if (ufs == NULL) return;
        freeblock = g_disk.sb.total_freeblock;
        unused    = unreferenced_blocks();

        arm(n, alloc);
        rc = srv_write(fd, g_old + IHEAD, IADD, &w);
        hits = g_hits;
        disarm();
        pos = gfile_of(fd)->position;
        srv_close(fd);
        size = read_back(ufs);

        if (hits == 0U) {               /* past the last one */
            snprintf(msg, sizeof msg, "append, no failed %s: rc", kind);
            CHECK_EQ(rc, UFSD_RC_OK, msg);
            snprintf(msg, sizeof msg, "append, no failed %s: size", kind);
            CHECK_EQ(size, IHEAD + IADD, msg);
            snprintf(msg, sizeof msg, "append, no failed %s: content", kind);
            CHECK_EQ(memcmp(g_back, g_old, IHEAD + IADD), 0, msg);
            ufsfree(&ufs);
            break;
        }

        runs++;
        if (rc != UFSD_RC_IO) answered++;
        if (w != 0U) counted++;
        if (pos != IHEAD) moved++;
        /* the bytes that were there; a failed request adds none */
        if (size < IHEAD || memcmp(g_back, g_old, IHEAD) != 0) lost++;
        if (g_disk.sb.total_freeblock != freeblock
            || unreferenced_blocks() != unused)
            taken++;
        ufsfree(&ufs);
    }

    snprintf(msg, sizeof msg, "append, one failed %s: something failed", kind);
    CHECK(runs > 0U, msg);
    snprintf(msg, sizeof msg, "append, one failed %s: not answered with 52",
             kind);
    CHECK_EQ(answered, 0, msg);
    snprintf(msg, sizeof msg, "append, one failed %s: bytes counted", kind);
    CHECK_EQ(counted, 0, msg);
    snprintf(msg, sizeof msg, "append, one failed %s: position moved", kind);
    CHECK_EQ(moved, 0, msg);
    snprintf(msg, sizeof msg, "append, one failed %s: earlier bytes lost",
             kind);
    CHECK_EQ(lost, 0, msg);
    snprintf(msg, sizeof msg, "append, one failed %s: a block was taken",
             kind);
    CHECK_EQ(taken, 0, msg);
}

/* The indirect block stays unreadable: 52, and no block is taken. */
static void
test_append_indirect_unreadable(void)
{
    int      fd, rc;
    UFS     *ufs = plant_head(&fd);
    unsigned freeblock, w = 99;

    CHECK(ufs != NULL, "append, indirect unreadable: set up");
    if (ufs == NULL) return;
    freeblock  = g_disk.sb.total_freeblock;
    g_bad_read = inode_of(fd).addr[16];
    rc = srv_write(fd, g_old + IHEAD, IADD, &w);
    g_bad_read = 0;
    CHECK_EQ(rc, UFSD_RC_IO, "append, indirect unreadable: rc");
    CHECK_EQ(w, 0, "append, indirect unreadable: 0 bytes");
    CHECK_EQ(gfile_of(fd)->position, IHEAD,
             "append, indirect unreadable: position");
    CHECK_EQ(g_disk.sb.total_freeblock, freeblock,
             "append, indirect unreadable: no block taken");
    srv_close(fd);
    CHECK_EQ(read_back(ufs), IHEAD, "append, indirect unreadable: size");
    CHECK_EQ(memcmp(g_back, g_old, IHEAD), 0,
             "append, indirect unreadable: content");
    ufsfree(&ufs);
}

/* A write that stops part way still counts what it wrote: the first bytes go
** into the last direct block, then the lookup of the next one fails. */
static void
test_write_stops_at_indirect(void)
{
    const unsigned from = 15U * IBS + 100U;
    int      fd, rc;
    UFS     *ufs = plant_head(&fd);
    unsigned w = 0;

    CHECK(ufs != NULL, "write stops part way: set up");
    if (ufs == NULL) return;
    gfile_of(fd)->position = from;
    arm(3U, 0);             /* inode, data block 15, then the indirect block */
    rc = srv_write(fd, g_new + from, IBS, &w);
    CHECK_EQ(g_hits, 1, "write stops part way: a read failed");
    disarm();
    CHECK_EQ(rc, UFSD_RC_IO, "write stops part way: rc");
    CHECK_EQ(w, IDIRECT - from, "write stops part way: bytes counted");
    CHECK_EQ(gfile_of(fd)->position, IDIRECT,
             "write stops part way: position");
    srv_close(fd);
    CHECK_EQ(read_back(ufs), IHEAD, "write stops part way: size");
    CHECK_EQ(memcmp(g_back, g_old, from), 0,
             "write stops part way: in front of the write");
    CHECK_EQ(memcmp(g_back + from, g_new + from, IDIRECT - from), 0,
             "write stops part way: what was written");
    CHECK_EQ(memcmp(g_back + IDIRECT, g_old + IDIRECT, IHEAD - IDIRECT), 0,
             "write stops part way: behind it");
    ufsfree(&ufs);
}

/* ============================================================
** The inode or the superblock cannot be written (#569)
**
** A request for 4096 bytes at the end of /w/f, which holds `before` bytes.
** One sector cannot be written: the request fails, counts no byte and leaves
** the position.  Sent again without the failure, it is written.
** ============================================================ */

static void
not_recorded(int superblock, unsigned before)
{
    UFS        *ufs = start(IBS, 400U, 1);
    UFSD_DINODE d;
    unsigned    w = 0;
    int         fd, rc;
    char        label[64];
    char        msg[160];

    snprintf(label, sizeof label, "%s not writable, %u bytes before",
             superblock ? "superblock" : "inode", before);
    CHECK(ufs != NULL, label);
    if (ufs == NULL) return;
    fill(g_old, OLD_MAX, 1, 1);
    fd = srv_open("/w/f");
    CHECK(fd >= 0, label);
    if (fd < 0) {
        ufsfree(&ufs);
        return;
    }
    if (before != 0U) {
        rc = srv_write(fd, g_old, before, &w);
        snprintf(msg, sizeof msg, "%s: first request", label);
        CHECK_EQ(rc, UFSD_RC_OK, msg);
    }

    g_bad_write = superblock
                  ? 1U
                  : g_disk.sb.ilist_sector
                    + (gfile_of(fd)->ino - 1U) / g_disk.sb.inodes_per_block;
    w  = 99;
    rc = srv_write(fd, g_old + before, IBS, &w);
    g_bad_write = 0;

    snprintf(msg, sizeof msg, "%s: rc", label);
    CHECK_EQ(rc, UFSD_RC_IO, msg);
    snprintf(msg, sizeof msg, "%s: 0 bytes", label);
    CHECK_EQ(w, 0, msg);
    snprintf(msg, sizeof msg, "%s: position", label);
    CHECK_EQ(gfile_of(fd)->position, before, msg);
    if (!superblock) {
        d = inode_of(fd);
        snprintf(msg, sizeof msg, "%s: size on disk", label);
        CHECK_EQ(d.filesize, before, msg);
        /* the blocks left the free list: that is written all the same */
        snprintf(msg, sizeof msg, "%s: superblock written", label);
        CHECK_EQ(memcmp(sector(1U), &g_disk.sb, sizeof g_disk.sb), 0, msg);
    }

    gfile_of(fd)->position = before;
    rc = srv_write(fd, g_old + before, IBS, &w);
    snprintf(msg, sizeof msg, "%s: again", label);
    CHECK_EQ(rc, UFSD_RC_OK, msg);
    CHECK_EQ(w, IBS, msg);
    srv_close(fd);
    snprintf(msg, sizeof msg, "%s: size after it", label);
    CHECK_EQ(read_back(ufs), before + IBS, msg);
    snprintf(msg, sizeof msg, "%s: content", label);
    CHECK_EQ(memcmp(g_back, g_old, before + IBS), 0, msg);
    ufsfree(&ufs);
}

static void
test_write_io_errors(void)
{
    test_read_indirect_unreadable();
    test_read_no_storage();
    append_each_failure(0);
    append_each_failure(1);
    test_append_indirect_unreadable();
    test_write_stops_at_indirect();
    not_recorded(0, 0U);
    not_recorded(0, IBS);
    not_recorded(1, 0U);
    not_recorded(1, IBS);
}

int
main(void)
{
    printf("TSTUFSBA: block allocation (#169, #171), names below a file (#392), "
           "rmdir of \".\" (#401), removed while open (#398),\n"
           "          unreadable directories (#416, #432), open for writing (#461),\n"
           "          tokens after a restart (#469), an open that fails (#514),\n"
           "          I/O errors of a read or write (#567, #569)\n");
    test_libufs_calls();
    test_oversize_refused();
    test_full_volume();
    test_stale_chain_after_scan();
    test_freed_block_as_chain();
    test_below_a_file();
    test_removed_cwd();
    test_names_in_directories();
    test_removed_while_open();
    test_rmdir_dot();
    test_unreadable_directory();
    test_open_truncate();
    test_open_refused();
    test_token_after_restart();
    test_write_io_errors();
    return mbt_test_summary("TSTUFSBA");
}
