/* UFSVOL.H - a formatted format 2 RAM volume under the real file layer (host tests)
**
** Shared by the tests that drive libufs through the real file, directory,
** inode and allocator layers (src/ufsd#fil.c, #dir.c, #u1*.c, ...).  Only the
** two ends are stand-ins: libufs_transport() plays the SSI router and
** ufsd_dispatch's response copying, and ufsd_blk_read/write keep the volume in
** a RAM image of 4096-byte records.  The volume is formatted the way UFSFMT
** formats a format 2 disk (ufsfmt_f2_write()), mounted read/write over the
** real block buffer and group cache, and checked against what fsck_ffs would
** check (ufsf2chk.h).
**
** Included once per test program: the image and the counters are file
** statics (this is a test, not an AC(1) module), and the functions are
** static, so a test program uses what it needs.
*/

#ifndef UFSVOL_H
#define UFSVOL_H

#include <mbtcheck.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "libufs.h"
#include "ufsd.h"
#include "ufsdf2.h"
#include "ufsfmt.h"
#include <ibm/mvs/iefssobh.h>
#include <mvs/subsys.h>

#define BSZ       4096U
#ifndef TOKEN
#define TOKEN     1U
#endif

#include "ufsrig.h"

static unsigned char *g_img;
static unsigned       g_nrec;           /* records (blocks) of the volume    */
static unsigned       g_reads;          /* ufsd_blk_read calls               */
static unsigned       g_writes;         /* ufsd_blk_write calls              */
static unsigned       g_fail_rrec;      /* ufsd_blk_read fails here, 0 never */
static unsigned       g_fail_wrec;      /* ufsd_blk_write fails here, 0 never */

#include "ufsf2chk.h"

/* ============================================================
** Stand-ins below the file layer
** ============================================================ */

int
ufsd_blk_read(UFSD_DISK *disk, unsigned sector, void *buf)
{
    (void)disk;
    g_reads++;
    if (sector >= g_nrec || (g_fail_rrec != 0U && sector == g_fail_rrec))
        return UFSD_RC_IO;
    memcpy(buf, g_img + (size_t)sector * BSZ, BSZ);
    return UFSD_RC_OK;
}

int
ufsd_blk_write(UFSD_DISK *disk, unsigned sector, void *buf)
{
    (void)disk;
    g_writes++;
    if (sector >= g_nrec || (g_fail_wrec != 0U && sector == g_fail_wrec))
        return UFSD_RC_IO;
    memcpy(g_img + (size_t)sector * BSZ, buf, BSZ);
    return UFSD_RC_OK;
}

void
wtof(const char *text, ...)
{
    (void)text;
}

int  ufsd_mount_child(const UFSD_MOUNTPT *t, unsigned n, int p, unsigned i)
{ (void)t; (void)n; (void)p; (void)i; return -1; }

/* ============================================================
** Fixture: a volume formatted like UFSFMT does it
** ============================================================ */

static UFSD_DISK    g_disk;

/* Mounts the image that is in storage as the writable root, over a block
** buffer of 8 records and a group cache of 4 groups, and starts the session. */
static inline int
mount_vol(void)
{
    memset(&g_disk, 0, sizeof g_disk);
    g_disk.blksize    = BSZ;
    g_disk.flags      = UFSD_DISK_OPEN | UFSD_DISK_ROOT;
    g_disk.format     = (unsigned char)UFSD_FMT_2;
    g_disk.mount_mode = UFSD_MOUNT_RW;
    strcpy(g_disk.mountpath, "/");
    if (ufsd_fs_mount(&g_disk) != UFSD_RC_OK) return 0;

    memset(&g_stc, 0, sizeof g_stc);
    g_stc.ndisks   = 1;
    g_stc.disks[0] = &g_disk;
    g_stc.bc_max   = 8U;
    g_stc.cg_max   = 4U;
    g_stc.mountpt[0].pdisk = UFSD_MNT_NOPARENT;
    if (ufsd_fs_attach(&g_stc, &g_disk) != UFSD_RC_OK) return 0;

    rig_session();
    return 1;
}

/* Everything the mount holds goes to the image, the mount is given back. */
static inline void
unmount_vol(void)
{
    CHECK(ufsd_fs_close(&g_disk) == UFSD_RC_OK, "the mount is written at close");
    (void)ufsd_bc_detach(&g_stc, &g_disk);
    (void)ufsd_cg_detach(&g_stc, &g_disk);
    ufsd_f2_umount(&g_disk);
}

/* A new volume of nrec records, mounted. */
static inline void
format(unsigned nrec)
{
    int rc;

    free(g_img);
    g_img  = (unsigned char *)calloc(nrec, BSZ);
    g_nrec = nrec;
    g_fail_rrec = g_fail_wrec = 0U;

    rc = rig_format2(g_img, nrec, BSZ, 8192U);
    CHECK_EQ(rc, 0, "the test volume is formatted");
    CHECK(mount_vol(), "the test volume is mounted");
}

/* What is in memory goes to the image, and the image is checked: every inode
** and the blocks it claims, the bitmaps, the counters of the groups, the
** summaries and the totals.  The mount stays. */
static inline unsigned
audit_image(const char *label)
{
    char     msg[160];
    unsigned errs;

    CHECK(ufsd_fs_sync(&g_disk) == UFSD_RC_OK, "sync");
    errs = check_image(label);
    snprintf(msg, sizeof msg, "%s: the groups, summaries and totals agree "
             "with the bitmaps and the inodes", label);
    CHECK_EQ(errs, 0U, msg);
    return errs;
}

/* The free space as STATFS reports it, in blocks. */
static inline unsigned
free_blocks(void)
{
    UFSD_FSSTAT st;

    ufsd_fs_stat(&g_disk, &st);
    return st.bfree;
}

/* ============================================================
** Content
** ============================================================ */

static inline void
fill(unsigned char *p, unsigned len, int file, int salt)
{
    unsigned x = (unsigned)(file * 7919 + salt * 104729 + 1);
    unsigned k;

    for (k = 0; k < len; k++) {
        x = x * 1103515245U + 12345U;
        p[k] = (unsigned char)(x >> 16);
    }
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

/* The inode behind a path. */
static inline int
inode_of(UFS *ufs, const char *path, UFSD_DINODE *d)
{
    UFSDLIST st;

    memset(d, 0, sizeof *d);
    if (ufs_stat(ufs, path, &st) != UFSD_RC_OK) return -1;
    return ufsd_fs_ino_read(&g_disk, st.inode_number, d) == UFSD_RC_OK ? 0 : -1;
}

/* A formatted volume, a session on it, and the directory /w. */
static inline UFS *
start_work(unsigned nrec)
{
    UFS *ufs;

    format(nrec);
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
