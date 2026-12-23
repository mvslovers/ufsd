/* UFSVOL.H - a formatted RAM volume under the real file layer (host tests)
**
** Shared by TSTUFSBA, TSTUFSDI and TSTUFSFT.  libufs writes through the real file,
** directory, inode and allocator layers (src/ufsd#fil.c, #dir.c, #bmp.c,
** #sbl.c, #ino.c); only the two ends are stand-ins: libufs_transport() plays the SSI
** router and ufsd_dispatch's response copying, and ufsd_blk_read/write keep
** the volume in a RAM image.  The volume is formatted the way UFSFMT does it,
** from ufsfmt_geometry().
**
** Included once per test program: the image and the counters are file
** statics (this is a test, not an AC(1) module), and the functions are
** static, so a test program uses what it needs.
*/

#ifndef UFSVOL_H
#define UFSVOL_H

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
#ifndef TOKEN
#define TOKEN     1U
#endif

#include "ufsrig.h"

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

int  ufsd_mount_child(const UFSD_MOUNTPT *t, unsigned n, int p, unsigned i)
{ (void)t; (void)n; (void)p; (void)i; return -1; }

/* ============================================================
** Fixture: a volume formatted like UFSFMT does it
** ============================================================ */

static UFSD_DISK    g_disk;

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
    unsigned     b, cs;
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
    rig_superblock(sb, &g);

    memset(&g_disk, 0, sizeof g_disk);
    g_disk.blksize    = g_blk;
    g_disk.flags      = UFSD_DISK_OPEN | UFSD_DISK_ROOT;
    g_disk.mount_mode = UFSD_MOUNT_RW;
    strcpy(g_disk.mountpath, "/");
    memcpy(&g_disk.sb, sb, sizeof *sb);

    memset(&g_stc, 0, sizeof g_stc);
    g_stc.ndisks   = 1;
    g_stc.disks[0] = &g_disk;

    rig_session();

    g_scans = 0;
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
static inline unsigned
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

/* ============================================================
** Calls on the wire, below libufs
** ============================================================ */

static inline int
srv_open(const char *path)
{
    UFSCALL u;

    memset(&u, 0, sizeof u);
    u.func = UFSREQ_FOPEN;
    u.token = TOKEN;
    *(unsigned *)u.data = UFSD_OPEN_WRITE;
    strcpy(u.data + 4, path);
    u.data_len = 4U + (unsigned)strlen(path) + 1U;
    serve(&u);
    return u.rc == UFSD_RC_OK ? *(int *)u.data : -1;
}

static inline void
srv_close(int fd)
{
    UFSCALL u;

    memset(&u, 0, sizeof u);
    u.func = UFSREQ_FCLOSE;
    u.token = TOKEN;
    *(unsigned *)u.data = (unsigned)fd;
    u.data_len = 4U;
    serve(&u);
}

/* One FWRITE of `count` bytes; the request buffer holds 4096.  Returns the
** rc; *written is the byte count the server answers. */
static inline int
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

/* ============================================================
** Files by content, and the checks on them: shared by TSTUFSDI and TSTUFSFT
** (static inline: a test program that does not use one is not warned)
** ============================================================ */

#define CHUNK 4096U

/* Blocks the inode holds: data and indirect. */
static inline unsigned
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

/* The inode behind a path. */
static inline int
inode_of(UFS *ufs, const char *path, UFSD_DINODE *d)
{
    UFSDLIST st;

    memset(d, 0, sizeof *d);
    if (ufs_stat(ufs, path, &st) != UFSD_RC_OK) return -1;
    return ufsd_ino_read(&g_disk, st.inode_number, d) == UFSD_RC_OK ? 0 : -1;
}

static inline void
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

/* A formatted volume, a session on it, and the directory /w. */
static inline UFS *
start_work(unsigned blksize, unsigned nblk, int chain, double inode_pct)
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

/* Writes nbytes of the pattern of file `id`, in calls of 4096.  Returns the
** bytes written. */
static inline unsigned
put_file(UFS *ufs, const char *path, unsigned nbytes, int id)
{
    unsigned char buf[CHUNK];
    UFSFILE      *fp = ufs_fopen(ufs, path, "w");
    unsigned      off = 0;
    unsigned      n;
    unsigned      w;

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

/* Reads the file and counts the calls that differ from what is expected: the
** pattern of file `id` for the first `keep` bytes, zeros up to `size`, and
** nothing after `size`.  A short read counts and stops. */
static inline unsigned
check_file_keep(UFS *ufs, const char *path, unsigned size, unsigned keep,
                int id)
{
    unsigned char buf[CHUNK];
    unsigned char want[CHUNK];
    UFSFILE      *fp = ufs_fopen(ufs, path, "r");
    unsigned      off = 0;
    unsigned      n;
    unsigned      got;
    unsigned      bad = 0;
    unsigned      k;

    if (!fp) return 1;
    while (off < size) {
        n = size - off < CHUNK ? size - off : CHUNK;
        got = ufs_fread(buf, 1, n, fp);
        fill(want, n, id, (int)(off / CHUNK));
        for (k = 0; k < n; k++)
            if (off + k >= keep) want[k] = 0;
        if (got != n || memcmp(buf, want, n) != 0) {
            bad++;
            if (got != n) break;
        }
        off += n;
    }
    if (bad == 0 && ufs_fread(buf, 1, 1, fp) != 0) bad++;   /* nothing past */
    ufs_fclose(&fp);
    return bad;
}

#endif /* UFSVOL_H */
