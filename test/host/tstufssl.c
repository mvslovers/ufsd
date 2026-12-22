/* TSTUFSSL.C - symbolic links: SYMLINK, READLINK, LSTAT and path resolution
**
** Host-only.  A client works through libufs; the request goes to the real
** file layer (src/ufsd#fil.c), the symbolic link layer (src/ufsd#sym.c), the
** directory layer (src/ufsd#dir.c), the inode layer (src/ufsd#ino.c), the
** superblock/allocator (src/ufsd#sbl.c) and the mount table (src/ufsd#mnt.c).
** Only the two ends are stand-ins: iefssreq() plays the SSI router and
** ufsd_dispatch's response copying, and ufsd_blk_read/write keep the two
** volumes in RAM images.  The volumes are formatted the way UFSFMT does it,
** from ufsfmt_geometry().
**
** Volume 0 is the root, volume 1 is mounted on /mnt.
**
** What is checked, per request, with its error cases:
**
**   SYMLINK   creates a link whose data is the target as given (not checked);
**             EEXIST, ENOENT, ENOTDIR, EINVAL, read-only mount, no leak
**   READLINK  the target; EINVAL on anything that is not a link, ENOENT,
**             ENOTDIR, a buffer too small
**   LSTAT     the link itself; a link in a directory component is followed
**   path resolution, every request that takes a path:
**             links in directory components are followed, links in the last
**             component are followed except by LSTAT, READLINK, REMOVE and
**             SYMLINK (and MKDIR/RMDIR); relative targets resolve against
**             the link's directory, absolute ones against the root and
**             across mounts; ELOOP after 8 links; a dangling link
**
** The counters are file statics: this is a test, not an AC(1) module.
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

#define TOKEN     1U
#define BLKSIZE   1024U
#define NBLK      600U

typedef struct vol {
    unsigned char *img;
    UFSD_DISK      disk;
} VOL;

static VOL g_vol[2];

static UFSD_STC     g_stc;
static UFSD_ANCHOR  g_anchor;
static UFSD_SESSION g_sess;
static UFSD_UFS     g_ufs;
static UFSD_GFILE   g_gfiles[UFSD_MAX_GFILES];

/* ============================================================
** Stand-ins below the file layer
** ============================================================ */

static VOL *
vol_of(UFSD_DISK *disk)
{
    return disk == &g_vol[1].disk ? &g_vol[1] : &g_vol[0];
}

int
ufsd_blk_read(UFSD_DISK *disk, unsigned sector, void *buf)
{
    VOL *v = vol_of(disk);

    if (sector >= NBLK) return UFSD_RC_IO;
    memcpy(buf, v->img + (size_t)sector * BLKSIZE, BLKSIZE);
    return UFSD_RC_OK;
}

int
ufsd_blk_write(UFSD_DISK *disk, unsigned sector, void *buf)
{
    VOL *v = vol_of(disk);

    if (sector >= NBLK) return UFSD_RC_IO;
    memcpy(v->img + (size_t)sector * BLKSIZE, buf, BLKSIZE);
    return UFSD_RC_OK;
}

void wtof(const char *text, ...) { (void)text; }

void mtime64(mtime64_t *t) { memset(t, 0, sizeof *t); }
void __64_from_u32(__64 *r, unsigned v) { (void)v; memset(r, 0, sizeof *r); }
void __64_mul_u32(__64 *a, unsigned v, __64 *r) { (void)a; (void)v; (void)r; }
void __64_add_u32(__64 *a, unsigned v, __64 *r) { (void)a; (void)v; (void)r; }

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
** Fixture: two volumes formatted like UFSFMT does it
** ============================================================ */

static unsigned char *
sector(VOL *v, unsigned s)
{
    return v->img + (size_t)s * BLKSIZE;
}

static void
format(VOL *v, const char *mountpath, unsigned mode)
{
    UFSFMT_GEOM  g;
    UFSD_DINODE *root;
    UFSD_DIRENT *de;
    UFSD_SB     *sb;
    struct { unsigned n; unsigned blk[UFSFMT_MAX_FREEBLOCK]; } ch;
    unsigned     b, cs, i;
    int          rc;

    free(v->img);
    v->img = (unsigned char *)calloc(NBLK, BLKSIZE);

    rc = ufsfmt_geometry(&g, NBLK, BLKSIZE, 50.0);
    CHECK_EQ(rc, UFSFMT_GEOM_OK, "geometry of the test volume");

    memset(sector(v, UFSFMT_ILIST_SECTOR), 0xFF, 2U * UFSFMT_INODE_SIZE);

    cs = g.datablock_start;
    memset(&ch, 0, sizeof ch);
    for (b = g.chain_start; b < g.total_blocks; b++) {
        ch.blk[ch.n++] = b;
        if (ch.n == UFSFMT_MAX_FREEBLOCK || b + 1U == g.total_blocks) {
            memcpy(sector(v, cs), &ch, sizeof ch);
            cs = ch.blk[0];
            memset(&ch, 0, sizeof ch);
        }
    }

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

    memset(&v->disk, 0, sizeof v->disk);
    v->disk.blksize    = BLKSIZE;
    v->disk.flags      = UFSD_DISK_OPEN;
    v->disk.mount_mode = mode;
    strcpy(v->disk.mountpath, mountpath);
    memcpy(&v->disk.sb, sb, sizeof *sb);
}

static UFS *
start(void)
{
    UFS     *ufs;
    UFSDLIST st;
    unsigned i;

    format(&g_vol[0], "/", UFSD_MOUNT_RW);
    format(&g_vol[1], "/mnt", UFSD_MOUNT_RW);
    g_vol[0].disk.flags |= UFSD_DISK_ROOT;

    memset(&g_stc, 0, sizeof g_stc);
    g_stc.ndisks   = 1;             /* the mount comes after its directory */
    g_stc.disks[0] = &g_vol[0].disk;
    g_stc.mountpt[0].pdisk = UFSD_MNT_NOPARENT;
    g_stc.mountpt[1].pdisk = UFSD_MNT_NOPARENT;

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
    strcpy(g_sess.owner, "TESTER");
    strcpy(g_sess.group, "TESTGRP");
    for (i = 0; i < UFSD_MAX_FD; i++)
        g_sess.fd_table[i].gfile_idx = UFSD_FD_UNUSED;

    ufs = ufsnew();
    if (ufs == NULL) return NULL;

    /* The mount point: /mnt on volume 0, covered by volume 1's root. */
    if (ufs_mkdir(ufs, "/mnt") != UFSD_RC_OK
        || ufs_stat(ufs, "/mnt", &st) != UFSD_RC_OK) {
        ufsfree(&ufs);
        return NULL;
    }
    g_stc.ndisks           = 2;
    g_stc.disks[1]         = &g_vol[1].disk;
    g_stc.mountpt[1].pdisk = 0;
    g_stc.mountpt[1].ino   = st.inode_number;
    g_stc.mountpt[1].pino  = UFSD_ROOT_INO;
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
** Helpers
** ============================================================ */

#define OK  UFSD_RC_OK

static int
put(UFS *ufs, const char *path, const char *text)
{
    UFSFILE *fp = ufs_fopen(ufs, path, "w");
    int      ok;

    if (!fp) return 0;
    ok = ufs_fwrite((void *)text, 1, (UINT32)strlen(text), fp)
         == (UINT32)strlen(text);
    ufs_fclose(&fp);
    return ok;
}

/* The content of the file at path, or "<none>" when it cannot be opened. */
static const char *
get(UFS *ufs, const char *path)
{
    static char buf[300];
    UFSFILE    *fp = ufs_fopen(ufs, path, "r");
    UINT32      n;

    if (!fp) return "<none>";
    n = ufs_fread(buf, 1, sizeof buf - 1U, fp);
    buf[n] = '\0';
    ufs_fclose(&fp);
    return buf;
}

static int
same(const char *a, const char *b)
{
    return strcmp(a, b) == 0;
}

static unsigned
inode_of(UFS *ufs, const char *path)
{
    UFSDLIST st;

    if (ufs_stat(ufs, path, &st) != OK) return 0;
    return st.inode_number;
}

static unsigned
linode_of(UFS *ufs, const char *path)
{
    UFSDLIST st;

    if (ufs_lstat(ufs, path, &st) != OK) return 0;
    return st.inode_number;
}

static int
count_entries(UFS *ufs, const char *path)
{
    UFSDDESC *d = ufs_diropen(ufs, path, NULL);
    int       n = -1;

    if (d) {
        n = 0;
        while (ufs_dirread(d) != NULL) n++;
        ufs_dirclose(&d);
    }
    return n;
}

/* The tree the cases below work in:
**
**   /d/f              file "DATA-F"
**   /d/sub/f          file "DATA-SUB-F"
**   /e                directory
**   /mnt/data         file "DATA-MNT" on volume 1
*/
static void
build(UFS *ufs)
{
    CHECK_EQ(ufs_mkdir(ufs, "/d"), OK, "fixture: /d");
    CHECK_EQ(ufs_mkdir(ufs, "/d/sub"), OK, "fixture: /d/sub");
    CHECK_EQ(ufs_mkdir(ufs, "/e"), OK, "fixture: /e");
    CHECK(put(ufs, "/d/f", "DATA-F"), "fixture: /d/f");
    CHECK(put(ufs, "/d/sub/f", "DATA-SUB-F"), "fixture: /d/sub/f");
    CHECK(put(ufs, "/mnt/data", "DATA-MNT"), "fixture: /mnt/data");
}

/* ============================================================
** SYMLINK
** ============================================================ */

static void
test_symlink(void)
{
    UFS     *ufs = start();
    UFSDLIST st;
    char     buf[64];
    unsigned fb, fi;

    CHECK(ufs != NULL, "symlink: session");
    if (!ufs) return;
    build(ufs);

    fb = g_vol[0].disk.sb.total_freeblock;
    fi = g_vol[0].disk.sb.total_freeinode;

    CHECK_EQ(ufs_symlink(ufs, "/d/f", "/l1"), OK, "symlink: create");
    CHECK_EQ(ufs_lstat(ufs, "/l1", &st), OK, "symlink: lstat the link");
    CHECK_EQ(st.attr[0], 'l', "symlink: type is a link");
    CHECK_EQ(st.filesize, 4U, "symlink: size is the target length");
    CHECK_EQ(ufs_readlink(ufs, "/l1", buf, sizeof buf), OK, "symlink: readlink");
    CHECK(same(buf, "/d/f"), "symlink: target as given");

    /* The target is not looked at. */
    CHECK_EQ(ufs_symlink(ufs, "no/such/place", "/dang"), OK,
             "symlink: a dangling target is accepted");
    CHECK_EQ(ufs_readlink(ufs, "/dang", buf, sizeof buf), OK, "symlink: dangling readlink");
    CHECK(same(buf, "no/such/place"), "symlink: dangling target as given");

    /* The longest target the request carries beside a 3-char path: target,
    ** NUL, path and NUL fill the 256 bytes of the request. */
    {
        char longt[260];

        memset(longt, 't', 251);
        longt[251] = '\0';
        CHECK_EQ(ufs_symlink(ufs, longt, "/lg"), OK, "symlink: 251-char target");
        CHECK_EQ(ufs_readlink(ufs, "/lg", buf, sizeof buf), UFSD_RC_NAMETOOLONG,
                 "symlink: readlink into a buffer too small");
        {
            static char big[300];

            CHECK_EQ(ufs_readlink(ufs, "/lg", big, sizeof big), OK, "symlink: long readlink");
            CHECK(same(big, longt), "symlink: long target as given");
        }
        memset(longt, 't', 252);
        longt[252] = '\0';
        CHECK_EQ(ufs_symlink(ufs, longt, "/l2"), UFSD_RC_INVALID,
                 "symlink: target and path do not fit one request");
    }

    /* EEXIST: onto a file, a directory, a link, the root, a mount point. */
    CHECK_EQ(ufs_symlink(ufs, "x", "/d/f"), UFSD_RC_EXIST, "symlink: onto a file");
    CHECK_EQ(ufs_symlink(ufs, "x", "/d"), UFSD_RC_EXIST, "symlink: onto a directory");
    CHECK_EQ(ufs_symlink(ufs, "x", "/l1"), UFSD_RC_EXIST, "symlink: onto a link");
    CHECK_EQ(ufs_symlink(ufs, "x", "/dang"), UFSD_RC_EXIST, "symlink: onto a dangling link");
    CHECK_EQ(ufs_symlink(ufs, "x", "/"), UFSD_RC_EXIST, "symlink: onto the root");
    CHECK_EQ(ufs_symlink(ufs, "x", "/mnt"), UFSD_RC_EXIST, "symlink: onto a mount point");
    CHECK_EQ(ufs_readlink(ufs, "/l1", buf, sizeof buf), OK, "symlink: refused request left it alone");
    CHECK(same(buf, "/d/f"), "symlink: the existing link is unchanged");

    /* ENOENT, ENOTDIR, EINVAL, name length. */
    CHECK_EQ(ufs_symlink(ufs, "x", "/nodir/l"), UFSD_RC_NOFILE, "symlink: parent missing");
    CHECK_EQ(ufs_symlink(ufs, "x", "/d/nodir/l"), UFSD_RC_NOFILE, "symlink: deep parent missing");
    CHECK_EQ(ufs_symlink(ufs, "x", "/d/f/l"), UFSD_RC_NOTDIR, "symlink: parent is a file");
    CHECK_EQ(ufs_symlink(ufs, "", "/l3"), UFSD_RC_INVALID, "symlink: empty target");
    CHECK_EQ(ufs_symlink(ufs, "x", ""), UFSD_RC_INVALID, "symlink: empty path");
    {
        char name[100];

        memset(name, 'n', 60);
        name[60] = '\0';
        CHECK_EQ(ufs_symlink(ufs, "x", name), UFSD_RC_NAMETOOLONG, "symlink: name of 60");
        memset(name, 'n', 59);
        name[59] = '\0';
        CHECK_EQ(ufs_symlink(ufs, "x", name), OK, "symlink: name of 59");
    }

    /* A link in a directory component of the new path is followed: the link
    ** is created in the directory it leads to. */
    CHECK_EQ(ufs_symlink(ufs, "/d", "/ld"), OK, "symlink: link to a directory");
    CHECK_EQ(ufs_symlink(ufs, "t2", "/ld/viadir"), OK, "symlink: created through a link");
    CHECK(linode_of(ufs, "/d/viadir") != 0, "symlink: it is in the directory the link leads to");

    /* A read-only mount. */
    g_vol[1].disk.mount_mode = UFSD_MOUNT_RO;
    CHECK_EQ(ufs_symlink(ufs, "x", "/mnt/l"), UFSD_RC_ROFS, "symlink: read-only mount");
    g_vol[1].disk.mount_mode = UFSD_MOUNT_RW;
    CHECK_EQ(ufs_symlink(ufs, "x", "/mnt/l"), OK, "symlink: read-write mount");

    /* No leak: what was created is given back on remove. */
    CHECK_EQ(ufs_remove(ufs, "/l1"), OK, "symlink: remove l1");
    CHECK_EQ(ufs_remove(ufs, "/dang"), OK, "symlink: remove dang");
    CHECK_EQ(ufs_remove(ufs, "/lg"), OK, "symlink: remove lg");
    CHECK_EQ(ufs_remove(ufs, "/ld"), OK, "symlink: remove ld");
    CHECK_EQ(ufs_remove(ufs, "/d/viadir"), OK, "symlink: remove viadir");
    {
        char name[100];

        memset(name, 'n', 59);
        name[59] = '\0';
        CHECK_EQ(ufs_remove(ufs, name), OK, "symlink: remove the long name");
    }
    CHECK_EQ(g_vol[0].disk.sb.total_freeblock, fb, "symlink: every block came back");
    CHECK_EQ(g_vol[0].disk.sb.total_freeinode, fi, "symlink: every inode came back");

    ufsfree(&ufs);
}

/* ============================================================
** READLINK
** ============================================================ */

static void
test_readlink(void)
{
    UFS *ufs = start();
    char buf[64];
    char tiny[4];

    CHECK(ufs != NULL, "readlink: session");
    if (!ufs) return;
    build(ufs);

    CHECK_EQ(ufs_symlink(ufs, "/d", "/ld"), OK, "readlink: fixture ld");
    CHECK_EQ(ufs_symlink(ufs, "/d/f", "/lf"), OK, "readlink: fixture lf");
    CHECK_EQ(ufs_symlink(ufs, "lf", "/lf2"), OK, "readlink: fixture lf2 -> lf");

    CHECK_EQ(ufs_readlink(ufs, "/lf", buf, sizeof buf), OK, "readlink: ok");
    CHECK(same(buf, "/d/f"), "readlink: target");
    CHECK_EQ(ufs_readlink(ufs, "/lf2", buf, sizeof buf), OK, "readlink: link to a link");
    CHECK(same(buf, "lf"), "readlink: one level only, the next link is not followed");
    CHECK_EQ(ufs_readlink(ufs, "/ld/../lf", buf, sizeof buf), OK, "readlink: through a directory link");
    CHECK(same(buf, "/d/f"), "readlink: target through a directory link");

    CHECK_EQ(ufs_readlink(ufs, "/nolink", buf, sizeof buf), UFSD_RC_NOFILE, "readlink: ENOENT");
    CHECK_EQ(ufs_readlink(ufs, "/nodir/x", buf, sizeof buf), UFSD_RC_NOFILE, "readlink: ENOENT deep");
    CHECK_EQ(ufs_readlink(ufs, "/d/f/x", buf, sizeof buf), UFSD_RC_NOTDIR, "readlink: ENOTDIR");
    CHECK_EQ(ufs_readlink(ufs, "/d/f", buf, sizeof buf), UFSD_RC_INVALID, "readlink: a file is EINVAL");
    CHECK_EQ(ufs_readlink(ufs, "/d", buf, sizeof buf), UFSD_RC_INVALID, "readlink: a directory is EINVAL");
    CHECK_EQ(ufs_readlink(ufs, "/", buf, sizeof buf), UFSD_RC_INVALID, "readlink: the root is EINVAL");
    CHECK_EQ(ufs_readlink(ufs, "/mnt", buf, sizeof buf), UFSD_RC_INVALID, "readlink: a mount point is EINVAL");

    memcpy(tiny, "abc", 4);
    CHECK_EQ(ufs_readlink(ufs, "/lf", tiny, sizeof tiny), UFSD_RC_NAMETOOLONG,
             "readlink: 4 bytes do not hold \"/d/f\" and its NUL");
    CHECK(same(tiny, "abc"), "readlink: a refused read writes nothing");
    CHECK_EQ(ufs_readlink(ufs, "/lf", buf, 5), OK, "readlink: exactly big enough");
    CHECK_EQ(ufs_readlink(ufs, "/lf", NULL, 5), UFSD_RC_INVALID, "readlink: no buffer");
    CHECK_EQ(ufs_readlink(ufs, "/lf", buf, 0), UFSD_RC_INVALID, "readlink: size 0");
    CHECK_EQ(ufs_readlink(ufs, "", buf, sizeof buf), UFSD_RC_INVALID, "readlink: empty path");

    /* Across the mount: a link on volume 1. */
    CHECK_EQ(ufs_symlink(ufs, "data", "/mnt/ld"), OK, "readlink: link on the mounted volume");
    CHECK_EQ(ufs_readlink(ufs, "/mnt/ld", buf, sizeof buf), OK, "readlink: on the mounted volume");
    CHECK(same(buf, "data"), "readlink: target on the mounted volume");

    ufsfree(&ufs);
}

/* ============================================================
** LSTAT
** ============================================================ */

static void
test_lstat(void)
{
    UFS     *ufs = start();
    UFSDLIST st, ls;

    CHECK(ufs != NULL, "lstat: session");
    if (!ufs) return;
    build(ufs);

    CHECK_EQ(ufs_symlink(ufs, "/d/f", "/lf"), OK, "lstat: fixture lf");
    CHECK_EQ(ufs_symlink(ufs, "/d", "/ld"), OK, "lstat: fixture ld");
    CHECK_EQ(ufs_symlink(ufs, "gone", "/dang"), OK, "lstat: fixture dang");

    /* LSTAT describes the link; STAT describes what it leads to. */
    CHECK_EQ(ufs_lstat(ufs, "/lf", &ls), OK, "lstat: link");
    CHECK_EQ(ufs_stat(ufs, "/lf", &st), OK, "stat: through the link");
    CHECK_EQ(ls.attr[0], 'l', "lstat: type l");
    CHECK_EQ(st.attr[0], '-', "stat: type of the file");
    CHECK_EQ(ls.filesize, 4U, "lstat: size is the target length");
    CHECK_EQ(st.filesize, 6U, "stat: size of the file");
    CHECK(ls.inode_number != st.inode_number, "lstat and stat: different inodes");
    CHECK_EQ(st.inode_number, inode_of(ufs, "/d/f"), "stat: the file's own inode");
    CHECK_EQ(ls.nlink, 1, "lstat: link count of the link");

    /* On what is not a link, LSTAT is STAT. */
    CHECK_EQ(ufs_lstat(ufs, "/d/f", &ls), OK, "lstat: file");
    CHECK_EQ(ls.inode_number, inode_of(ufs, "/d/f"), "lstat: file is stat");
    CHECK_EQ(ufs_lstat(ufs, "/d", &ls), OK, "lstat: directory");
    CHECK_EQ(ls.attr[0], 'd', "lstat: directory type");
    CHECK_EQ(ufs_lstat(ufs, "/", &ls), OK, "lstat: root");
    CHECK_EQ(ls.inode_number, UFSD_ROOT_INO, "lstat: root inode");

    /* A link to a directory: STAT says directory, LSTAT says link. */
    CHECK_EQ(ufs_stat(ufs, "/ld", &st), OK, "stat: link to a directory");
    CHECK_EQ(st.attr[0], 'd', "stat: it is a directory");
    CHECK_EQ(st.inode_number, inode_of(ufs, "/d"), "stat: the directory's inode");
    CHECK_EQ(ufs_lstat(ufs, "/ld", &ls), OK, "lstat: link to a directory");
    CHECK_EQ(ls.attr[0], 'l', "lstat: it is a link");

    /* A link in a directory component is followed by LSTAT as well. */
    CHECK_EQ(linode_of(ufs, "/ld/f"), inode_of(ufs, "/d/f"), "lstat: /ld/f is /d/f");
    CHECK_EQ(ufs_symlink(ufs, "f", "/d/lf"), OK, "lstat: fixture /d/lf");
    CHECK_EQ(ufs_lstat(ufs, "/ld/lf", &ls), OK, "lstat: a link behind a link");
    CHECK_EQ(ls.attr[0], 'l', "lstat: the last link is not followed");

    /* Dangling: STAT fails, LSTAT works. */
    CHECK_EQ(ufs_stat(ufs, "/dang", &st), UFSD_RC_NOFILE, "stat: dangling link fails");
    CHECK_EQ(ufs_lstat(ufs, "/dang", &ls), OK, "lstat: dangling link works");
    CHECK_EQ(ls.attr[0], 'l', "lstat: dangling link type");

    /* Errors. */
    CHECK_EQ(ufs_lstat(ufs, "/nofile", &ls), UFSD_RC_NOFILE, "lstat: ENOENT");
    CHECK_EQ(ufs_lstat(ufs, "/nodir/x", &ls), UFSD_RC_NOFILE, "lstat: ENOENT deep");
    CHECK_EQ(ufs_lstat(ufs, "/d/f/x", &ls), UFSD_RC_NOTDIR, "lstat: ENOTDIR");
    CHECK_EQ(ufs_stat(ufs, "/d/f/x", &st), UFSD_RC_NOTDIR, "stat: ENOTDIR");
    CHECK_EQ(ufs_lstat(ufs, "", &ls), UFSD_RC_INVALID, "lstat: empty path");

    ufsfree(&ufs);
}

/* ============================================================
** Path resolution
** ============================================================ */

static void
test_follow(void)
{
    UFS     *ufs = start();
    UFSDLIST st;

    CHECK(ufs != NULL, "follow: session");
    if (!ufs) return;
    build(ufs);

    CHECK_EQ(ufs_symlink(ufs, "/d/f", "/lf"), OK, "fixture: absolute link to a file");
    CHECK_EQ(ufs_symlink(ufs, "/d", "/ld"), OK, "fixture: absolute link to a directory");
    CHECK_EQ(ufs_symlink(ufs, "sub/f", "/d/rel"), OK, "fixture: relative link, below its directory");
    CHECK_EQ(ufs_symlink(ufs, "../d/f", "/e/back"), OK, "fixture: relative link with ..");
    CHECK_EQ(ufs_symlink(ufs, "../d", "/e/dd"), OK, "fixture: relative link to a directory");

    /* Last component. */
    CHECK_EQ(ufs_stat(ufs, "/lf", &st), OK, "stat: absolute target");
    CHECK_EQ(st.inode_number, inode_of(ufs, "/d/f"), "stat: absolute target is /d/f");
    CHECK(same(get(ufs, "/lf"), "DATA-F"), "fopen r: through an absolute link");
    CHECK(same(get(ufs, "/d/rel"), "DATA-SUB-F"),
          "fopen r: relative target is resolved against the link's directory");
    CHECK(same(get(ufs, "/e/back"), "DATA-F"), "fopen r: relative target with ..");

    /* The link's directory, not the working directory, is the base. */
    CHECK_EQ(ufs_chgdir(ufs, "/e"), OK, "chgdir /e");
    CHECK(same(get(ufs, "../d/rel"), "DATA-SUB-F"),
          "fopen r: a relative target ignores the working directory");
    CHECK(same(get(ufs, "back"), "DATA-F"), "fopen r: relative path to a link in the cwd");
    CHECK_EQ(ufs_chgdir(ufs, "/"), OK, "chgdir /");

    /* Directory components. */
    CHECK(same(get(ufs, "/ld/f"), "DATA-F"), "fopen r: link to a directory in the middle");
    CHECK(same(get(ufs, "/ld/sub/f"), "DATA-SUB-F"), "fopen r: link in the middle, more below");
    CHECK(same(get(ufs, "/e/dd/f"), "DATA-F"), "fopen r: relative directory link in the middle");
    CHECK(same(get(ufs, "/e/dd/rel"), "DATA-SUB-F"), "fopen r: link behind a link");
    CHECK_EQ(inode_of(ufs, "/ld/sub"), inode_of(ufs, "/d/sub"), "stat: a directory below a link");
    CHECK_EQ(inode_of(ufs, "/ld/"), inode_of(ufs, "/d"), "stat: trailing slash after a link");

    /* A write goes to the target. */
    CHECK(put(ufs, "/lf", "NEW-F"), "fopen w: through a link");
    CHECK(same(get(ufs, "/d/f"), "NEW-F"), "fopen w: the target changed");
    CHECK_EQ(ufs_lstat(ufs, "/lf", &st), OK, "fopen w: the link is still there");
    CHECK_EQ(st.attr[0], 'l', "fopen w: and still a link");
    CHECK(put(ufs, "/ld/g", "G"), "fopen w: create below a link");
    CHECK(same(get(ufs, "/d/g"), "G"), "fopen w: created in the directory the link leads to");

    /* chgdir and diropen follow. */
    CHECK_EQ(ufs_chgdir(ufs, "/ld"), OK, "chgdir: through a link");
    CHECK(same(get(ufs, "f"), "NEW-F"), "chgdir: the cwd is the directory it led to");
    CHECK_EQ(ufs_chgdir(ufs, "sub"), OK, "chgdir: on from there");
    CHECK(same(get(ufs, "f"), "DATA-SUB-F"), "chgdir: sub");
    CHECK_EQ(ufs_chgdir(ufs, "/"), OK, "chgdir: back");
    CHECK_EQ(count_entries(ufs, "/ld"), count_entries(ufs, "/d"), "diropen: through a link");
    CHECK(count_entries(ufs, "/ld") > 2, "diropen: the entries of the target");
    CHECK_EQ(ufs_chgdir(ufs, "/lf"), UFSD_RC_NOTDIR, "chgdir: link to a file is ENOTDIR");

    /* mkdir below a link; MKDIR and RMDIR do not follow the last component. */
    CHECK_EQ(ufs_mkdir(ufs, "/ld/newd"), OK, "mkdir: below a link");
    CHECK(inode_of(ufs, "/d/newd") != 0, "mkdir: created in the target directory");
    CHECK_EQ(ufs_mkdir(ufs, "/ld"), UFSD_RC_EXIST, "mkdir: onto a link to a directory");
    CHECK_EQ(ufs_mkdir(ufs, "/lf"), UFSD_RC_EXIST, "mkdir: onto a link to a file");
    CHECK_EQ(ufs_symlink(ufs, "nowhere", "/dang"), OK, "fixture: dangling link");
    CHECK_EQ(ufs_mkdir(ufs, "/dang"), UFSD_RC_EXIST, "mkdir: onto a dangling link");
    CHECK_EQ(ufs_rmdir(ufs, "/ld"), UFSD_RC_NOTDIR, "rmdir: a link is not a directory");
    CHECK(inode_of(ufs, "/d") != 0, "rmdir: the directory it leads to is still there");
    CHECK_EQ(ufs_rmdir(ufs, "/ld/newd"), OK, "rmdir: below a link");
    CHECK_EQ(inode_of(ufs, "/d/newd"), 0U, "rmdir: it is gone");

    /* remove does not follow the last component. */
    CHECK_EQ(ufs_remove(ufs, "/lf"), OK, "remove: a link to a file");
    CHECK_EQ(linode_of(ufs, "/lf"), 0U, "remove: the link is gone");
    CHECK(same(get(ufs, "/d/f"), "NEW-F"), "remove: the target is still there");
    CHECK_EQ(ufs_remove(ufs, "/ld"), OK, "remove: a link to a directory");
    CHECK_EQ(linode_of(ufs, "/ld"), 0U, "remove: the directory link is gone");
    CHECK(inode_of(ufs, "/d/sub/f") != 0, "remove: the directory it led to is intact");
    CHECK_EQ(ufs_remove(ufs, "/dang"), OK, "remove: a dangling link");
    CHECK_EQ(linode_of(ufs, "/dang"), 0U, "remove: dangling link gone");

    /* EISDIR: opening what is a directory, also through a link. */
    CHECK_EQ(ufs_symlink(ufs, "/d", "/ld"), OK, "fixture: ld again");
    CHECK(ufs_fopen(ufs, "/ld", "r") == NULL, "fopen r: link to a directory");
    CHECK_EQ(ufs_last_rc(ufs), UFSD_RC_ISDIR, "fopen r: link to a directory is EISDIR");
    CHECK(ufs_fopen(ufs, "/ld", "w") == NULL, "fopen w: link to a directory");
    CHECK_EQ(ufs_last_rc(ufs), UFSD_RC_ISDIR, "fopen w: link to a directory is EISDIR");
    CHECK(ufs_fopen(ufs, "/d", "r") == NULL, "fopen r: directory");
    CHECK_EQ(ufs_last_rc(ufs), UFSD_RC_ISDIR, "fopen r: directory is EISDIR");

    /* ENOTDIR and ENOENT in the middle of a path. */
    CHECK_EQ(ufs_stat(ufs, "/d/f/x", &st), UFSD_RC_NOTDIR, "stat: file in the middle");
    CHECK_EQ(ufs_symlink(ufs, "/d/f", "/lf"), OK, "fixture: lf again");
    CHECK_EQ(ufs_stat(ufs, "/lf/x", &st), UFSD_RC_NOTDIR, "stat: link to a file in the middle");
    CHECK_EQ(ufs_mkdir(ufs, "/lf/x"), UFSD_RC_NOTDIR, "mkdir: link to a file in the middle");
    CHECK_EQ(ufs_stat(ufs, "/ld/nothing/x", &st), UFSD_RC_NOFILE, "stat: missing below a link");
    CHECK_EQ(ufs_mkdir(ufs, "/ld/nothing/x"), UFSD_RC_NOFILE, "mkdir: parent missing below a link");

    ufsfree(&ufs);
}

static void
test_dangling(void)
{
    UFS     *ufs = start();
    UFSDLIST st;
    char     buf[64];

    CHECK(ufs != NULL, "dangling: session");
    if (!ufs) return;
    build(ufs);

    CHECK_EQ(ufs_symlink(ufs, "/d/later", "/dang"), OK, "dangling: fixture");
    CHECK_EQ(ufs_stat(ufs, "/dang", &st), UFSD_RC_NOFILE, "dangling: stat fails");
    CHECK_EQ(ufs_lstat(ufs, "/dang", &st), OK, "dangling: lstat works");
    CHECK(ufs_fopen(ufs, "/dang", "r") == NULL, "dangling: fopen r fails");
    CHECK_EQ(ufs_last_rc(ufs), UFSD_RC_NOFILE, "dangling: fopen r is ENOENT");
    CHECK_EQ(ufs_readlink(ufs, "/dang", buf, sizeof buf), OK, "dangling: readlink works");
    CHECK_EQ(ufs_chgdir(ufs, "/dang"), UFSD_RC_NOFILE, "dangling: chgdir fails");

    /* Writing through it creates the target, as open(2) does. */
    CHECK(put(ufs, "/dang", "MADE"), "dangling: fopen w creates the target");
    CHECK(same(get(ufs, "/d/later"), "MADE"), "dangling: the target exists now");
    CHECK_EQ(ufs_stat(ufs, "/dang", &st), OK, "dangling: stat works now");

    /* REMOVE removes the link, not the target. */
    CHECK_EQ(ufs_remove(ufs, "/dang"), OK, "dangling: remove the link");
    CHECK_EQ(linode_of(ufs, "/dang"), 0U, "dangling: the link is gone");
    CHECK(same(get(ufs, "/d/later"), "MADE"), "dangling: the target is untouched");

    /* A dangling link with a missing directory in its target: no creation. */
    CHECK_EQ(ufs_symlink(ufs, "/nodir/x", "/dang2"), OK, "dangling: fixture 2");
    CHECK(ufs_fopen(ufs, "/dang2", "w") == NULL, "dangling: fopen w, parent of the target missing");
    CHECK_EQ(ufs_last_rc(ufs), UFSD_RC_NOFILE, "dangling: that is ENOENT");

    ufsfree(&ufs);
}

static void
test_loops(void)
{
    UFS     *ufs = start();
    UFSDLIST st;
    char     target[16];
    char     name[16];
    int      i;

    CHECK(ufs != NULL, "loop: session");
    if (!ufs) return;
    build(ufs);

    /* A link to itself, and two links to each other. */
    CHECK_EQ(ufs_symlink(ufs, "/self", "/self"), OK, "loop: self link");
    CHECK_EQ(ufs_symlink(ufs, "/b", "/a"), OK, "loop: a -> b");
    CHECK_EQ(ufs_symlink(ufs, "/a", "/b"), OK, "loop: b -> a");
    CHECK_EQ(ufs_stat(ufs, "/self", &st), UFSD_RC_LOOP, "loop: stat self");
    CHECK_EQ(ufs_stat(ufs, "/a", &st), UFSD_RC_LOOP, "loop: stat a");
    CHECK_EQ(ufs_stat(ufs, "/self/x", &st), UFSD_RC_LOOP, "loop: in the middle of a path");
    CHECK(ufs_fopen(ufs, "/self", "r") == NULL, "loop: fopen r");
    CHECK_EQ(ufs_last_rc(ufs), UFSD_RC_LOOP, "loop: fopen r is ELOOP");
    CHECK(ufs_fopen(ufs, "/a", "w") == NULL, "loop: fopen w");
    CHECK_EQ(ufs_last_rc(ufs), UFSD_RC_LOOP, "loop: fopen w is ELOOP");
    CHECK_EQ(ufs_chgdir(ufs, "/self"), UFSD_RC_LOOP, "loop: chgdir");
    CHECK(ufs_diropen(ufs, "/self", NULL) == NULL, "loop: diropen");
    CHECK_EQ(ufs_mkdir(ufs, "/self/x"), UFSD_RC_LOOP, "loop: mkdir below a loop");
    CHECK_EQ(ufs_symlink(ufs, "x", "/self/x"), UFSD_RC_LOOP, "loop: symlink below a loop");

    /* The links themselves can still be looked at and removed. */
    CHECK_EQ(ufs_lstat(ufs, "/self", &st), OK, "loop: lstat self");
    CHECK_EQ(ufs_lstat(ufs, "/a", &st), OK, "loop: lstat a");
    {
        char buf[32];

        CHECK_EQ(ufs_readlink(ufs, "/self", buf, sizeof buf), OK, "loop: readlink self");
        CHECK(same(buf, "/self"), "loop: readlink self target");
    }
    CHECK_EQ(ufs_remove(ufs, "/self"), OK, "loop: remove self");
    CHECK_EQ(ufs_remove(ufs, "/a"), OK, "loop: remove a");
    CHECK_EQ(ufs_remove(ufs, "/b"), OK, "loop: remove b");

    /* A chain of 8 links resolves; a chain of 9 does not. */
    CHECK_EQ(ufs_symlink(ufs, "/d/f", "/c8"), OK, "chain: last link of 8");
    for (i = 7; i >= 1; i--) {
        sprintf(target, "/c%d", i + 1);
        sprintf(name, "/c%d", i);
        CHECK_EQ(ufs_symlink(ufs, target, name), OK, "chain: link");
    }
    CHECK_EQ(ufs_stat(ufs, "/c1", &st), OK, "chain of 8: stat");
    CHECK_EQ(st.inode_number, inode_of(ufs, "/d/f"), "chain of 8: it is /d/f");
    CHECK(same(get(ufs, "/c1"), "DATA-F"), "chain of 8: fopen");

    CHECK_EQ(ufs_symlink(ufs, "/c1", "/c0"), OK, "chain: the 9th link");
    CHECK_EQ(ufs_stat(ufs, "/c0", &st), UFSD_RC_LOOP, "chain of 9: stat");
    CHECK(ufs_fopen(ufs, "/c0", "r") == NULL, "chain of 9: fopen");
    CHECK_EQ(ufs_last_rc(ufs), UFSD_RC_LOOP, "chain of 9: ELOOP");
    CHECK_EQ(ufs_lstat(ufs, "/c0", &st), OK, "chain of 9: lstat of the first link");

    /* The count is per resolution, not per session: the same chain, again. */
    CHECK_EQ(ufs_stat(ufs, "/c1", &st), OK, "chain of 8: again");

    /* Links in the middle count too: 8 directory links in a row. */
    CHECK_EQ(ufs_symlink(ufs, "/d", "/p8"), OK, "dirchain: last");
    for (i = 7; i >= 1; i--) {
        sprintf(target, "/p%d", i + 1);
        sprintf(name, "/p%d", i);
        CHECK_EQ(ufs_symlink(ufs, target, name), OK, "dirchain: link");
    }
    CHECK(same(get(ufs, "/p1/f"), "DATA-F"), "dirchain of 8: in the middle");
    CHECK_EQ(ufs_symlink(ufs, "/p1", "/p0"), OK, "dirchain: the 9th");
    CHECK_EQ(ufs_stat(ufs, "/p0/f", &st), UFSD_RC_LOOP, "dirchain of 9: in the middle");

    /* Two links on one path add up: 5 + 5. */
    CHECK_EQ(ufs_symlink(ufs, "/d", "/q5"), OK, "sum: q5");
    for (i = 4; i >= 1; i--) {
        sprintf(target, "/q%d", i + 1);
        sprintf(name, "/q%d", i);
        CHECK_EQ(ufs_symlink(ufs, target, name), OK, "sum: q link");
    }
    CHECK_EQ(ufs_symlink(ufs, "/d/f", "/q1/r5"), OK, "sum: r5");
    for (i = 4; i >= 1; i--) {
        sprintf(target, "r%d", i + 1);        /* relative: next to the link */
        sprintf(name, "/q1/r%d", i);          /* in the directory q1 leads to */
        CHECK_EQ(ufs_symlink(ufs, target, name), OK, "sum: r link");
    }
    CHECK_EQ(ufs_stat(ufs, "/q1/r5", &st), OK, "sum: 5 directory links and 1 file link are fine");
    CHECK_EQ(ufs_stat(ufs, "/q1/r1", &st), UFSD_RC_LOOP,
             "5 directory links and 5 file links are 10 in one resolution");

    ufsfree(&ufs);
}

static void
test_mounts(void)
{
    UFS     *ufs = start();
    UFSDLIST st;

    CHECK(ufs != NULL, "mount: session");
    if (!ufs) return;
    build(ufs);

    /* Root volume to the mounted one, by an absolute target. */
    CHECK_EQ(ufs_symlink(ufs, "/mnt/data", "/tomnt"), OK, "mount: fixture tomnt");
    CHECK(same(get(ufs, "/tomnt"), "DATA-MNT"), "mount: into the mounted volume");
    CHECK_EQ(ufs_stat(ufs, "/tomnt", &st), OK, "mount: stat into the mounted volume");
    CHECK_EQ(ufs_symlink(ufs, "/mnt", "/tomntdir"), OK, "mount: fixture tomntdir");
    CHECK(same(get(ufs, "/tomntdir/data"), "DATA-MNT"), "mount: directory link to a mount point");

    /* Mounted volume back to the root volume. */
    CHECK_EQ(ufs_symlink(ufs, "/d/f", "/mnt/back"), OK, "mount: fixture back");
    CHECK(same(get(ufs, "/mnt/back"), "DATA-F"), "mount: out of the mounted volume");
    CHECK_EQ(ufs_symlink(ufs, "/d", "/mnt/backdir"), OK, "mount: fixture backdir");
    CHECK(same(get(ufs, "/mnt/backdir/sub/f"), "DATA-SUB-F"), "mount: out and down");

    /* A relative target that walks into the mount. */
    CHECK_EQ(ufs_symlink(ufs, "mnt/data", "/relmnt"), OK, "mount: fixture relmnt");
    CHECK(same(get(ufs, "/relmnt"), "DATA-MNT"), "mount: a relative target crosses the mount");

    /* ".." at the root of the mounted volume leaves it. */
    CHECK_EQ(ufs_symlink(ufs, "../d/f", "/mnt/up"), OK, "mount: fixture up");
    CHECK(same(get(ufs, "/mnt/up"), "DATA-F"), "mount: .. at the mounted root is the mount point's parent");

    /* A link on the mounted volume is created there, and removed there. */
    CHECK_EQ(linode_of(ufs, "/mnt/back") != 0, 1, "mount: link is on the mounted volume");
    CHECK_EQ(ufs_remove(ufs, "/mnt/back"), OK, "mount: remove on the mounted volume");
    CHECK(same(get(ufs, "/d/f"), "DATA-F"), "mount: its target on the other volume is untouched");

    /* Writing through a link to a read-only volume is refused. */
    g_vol[1].disk.mount_mode = UFSD_MOUNT_RO;
    CHECK(ufs_fopen(ufs, "/tomnt", "w") == NULL, "mount: fopen w through a link to a read-only mount");
    CHECK_EQ(ufs_last_rc(ufs), UFSD_RC_ROFS, "mount: that is EROFS");
    CHECK(same(get(ufs, "/tomnt"), "DATA-MNT"), "mount: reading is fine");
    g_vol[1].disk.mount_mode = UFSD_MOUNT_RW;

    ufsfree(&ufs);
}

int
main(void)
{
    printf("TSTUFSSL: symbolic links\n");
    test_symlink();
    test_readlink();
    test_lstat();
    test_follow();
    test_dangling();
    test_loops();
    test_mounts();
    return mbt_test_summary("TSTUFSSL");
}
