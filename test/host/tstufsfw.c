/* TSTUFSFW.C - request lengths are checked against what the request carries (#150)
**
** Host-only.  do_fwrite and the path functions are static in src/ufsd#fil.c,
** so this test includes the file whole and drives them through
** ufsd_fil_dispatch().  What it replaces is everything below the file layer:
** the inode, the block device and the path lookup are scripted, and they
** count what reaches them.
**
** The property under test: a count or a path taken from the request is
** compared with what the request really carries before anything is read from
** it or written to the file.  A rejected request writes nothing, answers
** UFSD_RC_INVALID and, for FWRITE, a byte count of 0.
**
** And the answer of an FWRITE whose inode or end-of-request sync could not be
** written (#376): UFSD_RC_IO, a byte count of 0 and the position of before.
**
** The counters are file statics: this is a test, not an AC(1) module.
*/

#include <mbtcheck.h>
#include <stdlib.h>
#include <string.h>

#include "../../src/ufsd#fil.c"
#include "namstub.h"

#define F2STUB_OWN_ufsd_f2_ino_read
#define F2STUB_OWN_ufsd_f2_ino_write
#define F2STUB_OWN_ufsd_f2_file_write
#define F2STUB_OWN_ufsd_f2_dir_lookup
#define F2STUB_OWN_ufsd_f2_sync
#include "f2stub.h"

#define BLKSIZE   512U
#define NSECT     160U
#define DATA_BASE 100U          /* the file's blocks are 100, 101, ... */

static unsigned char g_img[NSECT][BLKSIZE];
static unsigned g_nblkwrite;            /* blocks written                      */
static unsigned g_ninowrite;            /* ufsd_f2_ino_write calls             */
static unsigned g_nlookup;              /* ufsd_f2_dir_lookup calls            */
static unsigned g_maxblkwrite;          /* the write fails after this many blocks */
static unsigned g_nalloc;               /* blocks handed out                   */
static unsigned g_filesize_written;     /* filesize of the last ino_write      */
static unsigned g_nsync;                /* ufsd_f2_sync calls                  */
static int      g_blkfail_rc;           /* what a failing block write answers  */
static int      g_inowrite_rc;          /* what ufsd_f2_ino_write answers      */
static int      g_sync_rc;              /* what ufsd_f2_sync answers           */

int
ufsd_f2_ino_read(UFSD_DISK *disk, unsigned ino, UFSD_DINODE *out)
{
    (void)disk;
    memset(out, 0, sizeof *out);
    /* The root is the directory every path starts in (and is searched, #289) */
    out->mode  = ino == UFSD_ROOT_INO ? (UFSD_IFDIR | 0755U) : UFSD_IFREG;
    out->nlink = 1;
    return UFSD_RC_OK;
}

int
ufsd_f2_ino_write(UFSD_DISK *d, unsigned i, const UFSD_DINODE *n)
{
    (void)d; (void)i;
    g_ninowrite++;
    g_filesize_written = n->filesize;
    return g_inowrite_rc;
}

int
ufsd_f2_sync(UFSD_DISK *d)
{
    (void)d;
    g_nsync++;
    return g_sync_rc;
}

/* The write of the file's bytes, block by block as the real one does it: each
** block of BLKSIZE bytes lands in g_img[DATA_BASE + n]. */
int
ufsd_f2_file_write(UFSD_DISK *d, unsigned ino, UFSD_DINODE *dino,
                   unsigned *pos, const char *src, unsigned count,
                   unsigned *written)
{
    unsigned n;

    (void)d; (void)ino;
    *written = 0U;
    while (*written < count) {
        g_nblkwrite++;
        /* fails a write part way, and stops a runaway */
        if (g_nblkwrite > g_maxblkwrite) return g_blkfail_rc;
        n = count - *written;
        if (n > BLKSIZE) n = BLKSIZE;
        memcpy(g_img[DATA_BASE + g_nalloc++], src + *written, n);
        *written += n;
        *pos     += n;
        if (*pos > dino->filesize) dino->filesize = *pos;
    }
    return UFSD_RC_OK;
}

int
ufsd_f2_dir_lookup(UFSD_DISK *d, unsigned dir, const char *name, unsigned *ino)
{
    (void)d; (void)dir; (void)name;
    g_nlookup++;
    *ino = 0;                   /* every name is absent */
    return UFSD_RC_OK;
}

int  ufsd_gft_alloc(UFSD_ANCHOR *a, unsigned *i)
{ (void)a; (void)i; return UFSD_RC_IO; }
void ufsd_gft_release(UFSD_ANCHOR *a, unsigned i)
{ (void)a; (void)i; }
int  ufsd_mount_child(const UFSD_MOUNTPT *t, unsigned n, int p, unsigned i)
{ (void)t; (void)n; (void)p; (void)i; return -1; }
void mtime64(mtime64_t *t) { memset(t, 0, sizeof *t); }
void wtof(const char *text, ...) { (void)text; }
void __64_from_u32(__64 *r, unsigned v) { (void)v; memset(r, 0, sizeof *r); }
void __64_mul_u32(__64 *a, unsigned v, __64 *r) { (void)a; (void)v; (void)r; }
void __64_add_u32(__64 *a, unsigned v, __64 *r) { (void)a; (void)v; (void)r; }

/* ============================================================
** Fixture
** ============================================================ */

static UFSD_DISK    g_disk;
static UFSD_STC     g_stc;
static UFSD_GFILE   g_gfile;
static UFSD_ANCHOR  g_anchor;
static UFSD_SESSION g_sess;
static UFSD_UFS     g_ufs;
static UFSBUF       g_pool_buf;

static void
setup(void)
{
    unsigned i;

    memset(g_img, 0, sizeof g_img);
    memset(&g_disk, 0, sizeof g_disk);
    memset(&g_stc, 0, sizeof g_stc);
    memset(&g_gfile, 0, sizeof g_gfile);
    memset(&g_anchor, 0, sizeof g_anchor);
    memset(&g_sess, 0, sizeof g_sess);
    memset(&g_ufs, 0, sizeof g_ufs);
    memset(&g_pool_buf, 'P', sizeof g_pool_buf);

    g_disk.blksize     = BLKSIZE;
    g_disk.mount_mode  = UFSD_MOUNT_RW;
    g_stc.disks[0]     = &g_disk;
    g_stc.ndisks       = 1;
    g_gfile.flags      = UFSD_GF_USED;
    g_gfile.open_mode  = UFSD_OPEN_WRITE;
    g_gfile.disk_idx   = 0;
    g_gfile.ino        = 7U;
    g_anchor.gfiles    = &g_gfile;
    g_anchor.server_stc = &g_stc;
    g_ufs.disk_idx     = 0;
    g_ufs.cwd_ino      = UFSD_ROOT_INO;
    g_sess.ufs         = &g_ufs;
    for (i = 0; i < UFSD_MAX_FD; i++) g_sess.fd_table[i].gfile_idx = UFSD_FD_UNUSED;
    g_sess.fd_table[0].gfile_idx = 0;

    g_nblkwrite = g_ninowrite = g_nlookup = g_nalloc = 0;
    g_filesize_written = 0;
    g_nsync = 0;
    g_maxblkwrite = 8U;
    g_blkfail_rc  = UFSD_RC_IO;
    g_inowrite_rc = UFSD_RC_OK;
    g_sync_rc     = UFSD_RC_OK;
}

typedef struct result {
    int      rc;
    unsigned len;                       /* resp_data_len                       */
    unsigned written;                   /* resp_data[0..3]                     */
    char     resp[UFSREQ_MAX_INLINE + 16];
} RESULT;

/* One FWRITE.  'count' is the field on the wire, 'data_len' what the request
** carries; with_buf plays the SVC routine that copied the client's buffer to
** the pool (data_len is then 8, the data sits in g_pool_buf). */
static void
do_write(unsigned count, unsigned data_len, int with_buf, RESULT *r)
{
    UFSREQ req;
    int    fd = 0;

    memset(&req, 'x', sizeof req);      /* what a recycled block holds        */
    memset(r, 0, sizeof *r);
    req.func     = UFSREQ_FWRITE;
    req.data_len = data_len;
    req.buf      = with_buf ? &g_pool_buf : NULL;
    memcpy(req.data, &fd, 4);
    memcpy(req.data + 4, &count, 4);
    memset(r->resp, 0x7f, sizeof r->resp);

    r->rc = ufsd_fil_dispatch(&g_anchor, &g_sess, &req, r->resp, &r->len);
    memcpy(&r->written, r->resp, 4);
}

static void
check_rejected(const char *what, unsigned count, unsigned data_len, int with_buf)
{
    RESULT r;

    printf("-- FWRITE %s: count=%08X data_len=%u buf=%d\n", what, count,
           data_len, with_buf);
    setup();
    do_write(count, data_len, with_buf, &r);

    CHECK_EQ(r.rc, UFSD_RC_INVALID, "rejected");
    CHECK_EQ(r.len, 4U, "answers with a byte count");
    CHECK_EQ(r.written, 0U, "0 bytes written");
    CHECK_EQ(g_nblkwrite, 0U, "no block written");
    CHECK_EQ(g_ninowrite, 0U, "inode untouched");
    CHECK_EQ(g_gfile.position, 0U, "position unchanged");
}

/* ============================================================
** FWRITE cases
** ============================================================ */

static void
check_large_inline(void)
{
    /* counts at the top of the unsigned range */
    check_rejected("large count", 0xFFFFFFF8U, 8U, 0);
    check_rejected("large count", 0xFFFFFFF8U, 16U, 0);
    check_rejected("large count", 0xFFFFFFF9U, 16U, 0);
    check_rejected("large count", 0xFFFFFFFFU, 8U, 0);
    check_rejected("large count", 0xFFFFFFFFU, UFSREQ_MAX_INLINE, 0);
    check_rejected("huge count", 0x80000000U, UFSREQ_MAX_INLINE, 0);
}

static void
check_large_buffer(void)
{
    check_rejected("large count", 0xFFFFFFF8U, 8U, 1);
    check_rejected("large count", 0xFFFFFFFFU, 8U, 1);
    check_rejected("one past the buffer", 4097U, 8U, 1);
}

static void
check_inline_boundary(void)
{
    RESULT r;

    printf("-- FWRITE inline, data_len - 8 bytes exactly\n");
    setup();
    do_write(10U, 18U, 0, &r);
    CHECK_EQ(r.rc, UFSD_RC_OK, "rc OK");
    CHECK_EQ(r.written, 10U, "10 bytes written");
    CHECK_EQ(g_gfile.position, 10U, "position advanced");
    CHECK_EQ(g_nblkwrite, 1U, "one block written");
    CHECK(g_img[DATA_BASE][0] == 'x' && g_img[DATA_BASE][9] == 'x'
          && g_img[DATA_BASE][10] == 0, "exactly the inline bytes landed");

    check_rejected("one more than the request carries", 11U, 18U, 0);

    printf("-- FWRITE inline, largest request\n");
    setup();
    do_write(UFSREQ_MAX_INLINE - 8U, UFSREQ_MAX_INLINE, 0, &r);
    CHECK_EQ(r.rc, UFSD_RC_OK, "rc OK");
    CHECK_EQ(r.written, UFSREQ_MAX_INLINE - 8U, "all inline bytes written");

    check_rejected("one past the largest request", UFSREQ_MAX_INLINE - 7U,
                   UFSREQ_MAX_INLINE, 0);
    check_rejected("data_len beyond the block", UFSREQ_MAX_INLINE - 7U,
                   UFSREQ_MAX_INLINE + 64U, 0);
}

static void
check_buffer_boundary(void)
{
    RESULT r;

    printf("-- FWRITE from the pool buffer, 4096 bytes\n");
    setup();
    do_write(4096U, 8U, 1, &r);
    CHECK_EQ(r.rc, UFSD_RC_OK, "rc OK");
    CHECK_EQ(r.written, 4096U, "4096 bytes written");
    CHECK_EQ(g_nblkwrite, 8U, "eight blocks written");
    CHECK_EQ(g_img[DATA_BASE + 7U][BLKSIZE - 1U], (unsigned char)'P',
             "the pool buffer's last byte landed");
    CHECK_EQ(g_filesize_written, 4096U, "filesize follows");
}

static void
check_zero_and_short(void)
{
    RESULT r;

    printf("-- FWRITE count 0\n");
    setup();
    do_write(0U, 8U, 0, &r);
    CHECK_EQ(r.rc, UFSD_RC_OK, "rc OK");
    CHECK_EQ(r.written, 0U, "nothing written");

    printf("-- FWRITE request shorter than fd + count\n");
    setup();
    do_write(1U, 7U, 0, &r);
    CHECK_EQ(r.rc, UFSD_RC_INVALID, "rejected");
    CHECK_EQ(r.written, 0U, "0 bytes written");
}

/* ============================================================
** FWRITE whose data is written but not its inode or sync (#376)
** ============================================================ */

#define START 100U              /* the position the request begins at */

/* One FWRITE of 'count' bytes at START, after which the data blocks allow
** 'maxblk' writes and the two writes that close the request answer as given.
** Above the inline limit the bytes come from the pool buffer. */
static void
failing_write(unsigned count, unsigned maxblk, int blkfail_rc,
              int inowrite_rc, int sync_rc, RESULT *r)
{
    setup();
    g_gfile.position = START;
    g_maxblkwrite    = maxblk;
    g_blkfail_rc     = blkfail_rc;
    g_inowrite_rc    = inowrite_rc;
    g_sync_rc        = sync_rc;
    if (count > UFSREQ_MAX_INLINE - 8U)
        do_write(count, 8U, 1, r);
    else
        do_write(count, 8U + count, 0, r);
}

static void
check_not_counted(const char *what, const RESULT *r)
{
    printf("-- FWRITE %s\n", what);
    CHECK_EQ(r->rc, UFSD_RC_IO, "rc IO");
    CHECK_EQ(r->len, 4U, "answers with a byte count");
    CHECK_EQ(r->written, 0U, "0 bytes written");
    CHECK_EQ(g_gfile.position, START, "position of before the request");
    CHECK_EQ(g_ninowrite, 1U, "the inode write was tried");
    CHECK_EQ(g_nsync, 1U, "the sync was tried");
}

static void
check_inode_and_sync(void)
{
    RESULT r;

    printf("-- FWRITE at a position, everything written\n");
    failing_write(10U, 8U, UFSD_RC_IO, UFSD_RC_OK, UFSD_RC_OK, &r);
    CHECK_EQ(r.rc, UFSD_RC_OK, "rc OK");
    CHECK_EQ(r.written, 10U, "10 bytes written");
    CHECK_EQ(g_gfile.position, START + 10U, "position advanced");
    CHECK_EQ(g_ninowrite, 1U, "inode written");
    CHECK_EQ(g_nsync, 1U, "synced");

    failing_write(10U, 8U, UFSD_RC_IO, UFSD_RC_IO, UFSD_RC_OK, &r);
    check_not_counted("inline, the inode write fails", &r);
    failing_write(10U, 8U, UFSD_RC_IO, UFSD_RC_OK, UFSD_RC_IO, &r);
    check_not_counted("inline, the sync fails", &r);
    failing_write(4096U, 8U, UFSD_RC_IO, UFSD_RC_IO, UFSD_RC_OK, &r);
    check_not_counted("4096 bytes, the inode write fails", &r);
    failing_write(4096U, 8U, UFSD_RC_IO, UFSD_RC_OK, UFSD_RC_IO, &r);
    check_not_counted("4096 bytes, the sync fails", &r);

    /* The disk fills after two blocks: that alone is a short count (#72) */
    printf("-- FWRITE 4096 bytes, no space after two blocks\n");
    failing_write(4096U, 2U, UFSD_RC_NOSPACE, UFSD_RC_OK, UFSD_RC_OK, &r);
    CHECK_EQ(r.rc, UFSD_RC_NOSPACE, "rc NOSPACE");
    CHECK_EQ(r.written, 2U * BLKSIZE, "the two blocks are counted");
    CHECK_EQ(g_gfile.position, START + 2U * BLKSIZE, "position after them");
    CHECK_EQ(g_filesize_written, START + 2U * BLKSIZE, "filesize follows");

    printf("-- FWRITE 4096 bytes, a data write fails after two blocks\n");
    failing_write(4096U, 2U, UFSD_RC_IO, UFSD_RC_OK, UFSD_RC_OK, &r);
    CHECK_EQ(r.rc, UFSD_RC_IO, "rc IO");
    CHECK_EQ(r.written, 2U * BLKSIZE, "the two blocks are counted");
    CHECK_EQ(g_gfile.position, START + 2U * BLKSIZE, "position after them");

    failing_write(4096U, 2U, UFSD_RC_NOSPACE, UFSD_RC_IO, UFSD_RC_OK, &r);
    check_not_counted("no space, then the inode write fails", &r);
    failing_write(4096U, 2U, UFSD_RC_NOSPACE, UFSD_RC_OK, UFSD_RC_IO, &r);
    check_not_counted("no space, then the sync fails", &r);
}

/* ============================================================
** Path functions: the string must end inside the request
** ============================================================ */

static int
do_path(unsigned func, unsigned off, unsigned data_len, int terminated)
{
    UFSREQ   req;
    RESULT   r;
    unsigned mode = UFSD_OPEN_READ;
    unsigned i;

    memset(&req, 'a', sizeof req);
    req.func     = func;
    req.buf      = NULL;
    req.data_len = data_len;
    if (off == 4U) memcpy(req.data, &mode, 4);
    /* "/a/a/a/...": absolute, so no cwd is involved, and made of short
    ** components, so the walk reaches its first lookup (one name over 59
    ** characters is refused before any). */
    for (i = off; i < sizeof req.data; i++)
        req.data[i] = ((i - off) & 1U) ? 'a' : '/';
    if (terminated)
        req.data[data_len - 1U] = '\0';
    else if (data_len < UFSREQ_MAX_INLINE)
        req.data[data_len] = '\0';      /* stale byte just past the request    */

    memset(&r, 0, sizeof r);
    return ufsd_fil_dispatch(&g_anchor, &g_sess, &req, r.resp, &r.len);
}

static void
check_path_func(const char *name, unsigned func, unsigned off)
{
    int rc;

    printf("-- %s: path without a NUL inside the request\n", name);
    setup();
    rc = do_path(func, off, UFSREQ_MAX_INLINE, 0);
    CHECK_EQ(rc, UFSD_RC_INVALID, "rejected");
    CHECK_EQ(g_nlookup, 0U, "the path is never walked");

    setup();
    rc = do_path(func, off, 40U, 0);
    CHECK_EQ(rc, UFSD_RC_INVALID, "rejected (short request, no NUL)");
    CHECK_EQ(g_nlookup, 0U, "the path is never walked");

    printf("-- %s: terminated path\n", name);
    setup();
    rc = do_path(func, off, UFSREQ_MAX_INLINE, 1);
    CHECK(rc != UFSD_RC_INVALID, "a NUL in the last byte is accepted");
    CHECK_EQ(g_nlookup, 1U, "the path is looked up");

    setup();
    rc = do_path(func, off, off + 3U, 1);
    CHECK(rc != UFSD_RC_INVALID, "a short terminated path is accepted");
    CHECK_EQ(g_nlookup, 1U, "the path is looked up");
}

static void
check_paths(void)
{
    check_path_func("MKDIR", UFSREQ_MKDIR, 0U);
    check_path_func("RMDIR", UFSREQ_RMDIR, 0U);
    check_path_func("CHGDIR", UFSREQ_CHGDIR, 0U);
    check_path_func("REMOVE", UFSREQ_REMOVE, 0U);
    check_path_func("DIROPEN", UFSREQ_DIROPEN, 0U);
    check_path_func("STAT", UFSREQ_STAT, 0U);
    check_path_func("FOPEN", UFSREQ_FOPEN, 4U);
}

int
main(void)
{
    printf("=== UFSD request length and FWRITE answer checks ===\n");

    check_large_inline();
    check_large_buffer();
    check_inline_boundary();
    check_buffer_boundary();
    check_zero_and_short();
    check_inode_and_sync();
    check_paths();

    return mbt_test_summary("TSTUFSFW");
}
