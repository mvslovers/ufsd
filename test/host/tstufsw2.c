/* TSTUFSW2.C - writing a format 2 (4.4BSD UFS1) disk (plan-2.0 step B, #235)
**
** Host-only.  The disk is an image `makefs` wrote (test/host/data: 4096-byte
** blocks, 1024-byte fragments), loaded into RAM records of 4096 bytes: one
** BDAM record is one block.  The real file layer, the real format 2 allocator
** (ufsd#u1*.c), the real block buffer and group cache run over it; only
** libufs_transport() and the RAM block device are stand-ins.  The block buffer has 4
** slots and the group cache 2, so that the 40 MB image (two groups) and the
** scenarios below make both of them evict.
**
**   create    files of every size that matters: empty, one byte, around a
**             fragment, around a block, the end of the direct range, single
**             and double indirect; written in chunks that do not line up
**   grow      six files grown in turns by a few hundred bytes, so a run of
**             fragments cannot extend in place and must move
**   tree      mkdir, a directory that outgrows its first chunk and its first
**             block, long names, rmdir, remove
**   names     rename (file, directory to another parent, onto an existing
**             file), link, symlink (kept in the inode, kept in a block),
**             utime, the answers of the error cases
**   truncate  fopen "w" on a file, the layer's truncate to many lengths, then
**             growing again
**   holes     a write past the end
**   fill      files until "no space", a write that fails half way, the disk
**             is still consistent and what was written reads back; give half
**             back and fill again
**   check     after every scenario the counters of every group, the summary
**             and the superblock against what the bitmaps and the inodes say
**             (the checker below does what fsck_ffs does for the blocks)
**
** With the environment variable UFSD_F2_DUMP set to a directory, the image
** after each scenario is written there for fsck_ffs (test/host/f2fsck.sh).
**
** The counters are file statics: this is a test, not an AC(1) module.
*/

#include <mbtcheck.h>
#include <setjmp.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "libufs.h"
#include "ufsd.h"
#include "ufsdf2.h"
#include "ufsdtst.h"
#include "ufsfmt.h"
#include <ibm/mvs/iefssobh.h>
#include <mvs/subsys.h>

#define TOKEN     1U
#define BSZ       4096U

#include "ufsrig.h"

#define DATA_DIR  "test/host/data/"

static unsigned char *g_img;
static unsigned       g_nrec;
static unsigned       g_writes;
static unsigned       g_reads;
static UFSD_DISK      g_disk;
static unsigned       g_fail_after;     /* writes until the device fails, 0 = never */
static unsigned       g_stop_at;        /* the I/O that is an abend, 0 = never */
static unsigned       g_io_count;
static unsigned char *g_snap;           /* the image at the moment of the abend */
static jmp_buf        g_abend_jmp;
/* Records far behind the image: a disk larger than the test holds in full. */
#define FAR_RECS 2U
static unsigned       g_far_rec;        /* the first of them, 0: none */
static unsigned char  g_far[FAR_RECS * BSZ];

/* An abend in the middle of a request: the call that is the g_stop_at-th I/O
** never returns, as the stack of an ESTAE does not.  The image is kept as it
** is at that moment: what the abend path writes shows against it. */
static void
io_hook(void)
{
    if (g_stop_at != 0U && ++g_io_count == g_stop_at) {
        g_stop_at = 0U;
        memcpy(g_snap, g_img, (size_t)g_nrec * BSZ);
        longjmp(g_abend_jmp, 1);
    }
}

/* ============================================================
** The block device
** ============================================================ */
int
ufsd_blk_read(UFSD_DISK *disk, unsigned sector, void *buf)
{
    (void)disk;
    io_hook();
    g_reads++;
    if (g_far_rec != 0U && sector - g_far_rec < FAR_RECS) {
        memcpy(buf, g_far + (size_t)(sector - g_far_rec) * BSZ, BSZ);
        return UFSD_RC_OK;
    }
    if (sector >= g_nrec) return UFSD_RC_IO;
    memcpy(buf, g_img + (size_t)sector * BSZ, BSZ);
    return UFSD_RC_OK;
}

int
ufsd_blk_write(UFSD_DISK *disk, unsigned sector, void *buf)
{
    (void)disk;
    io_hook();
    if (g_far_rec != 0U && sector - g_far_rec < FAR_RECS) {
        g_writes++;
        memcpy(g_far + (size_t)(sector - g_far_rec) * BSZ, buf, BSZ);
        return UFSD_RC_OK;
    }
    if (sector >= g_nrec) return UFSD_RC_IO;
    if (g_fail_after != 0U && --g_fail_after == 0U) return UFSD_RC_IO;
    g_writes++;
    memcpy(g_img + (size_t)sector * BSZ, buf, BSZ);
    return UFSD_RC_OK;
}

void wtof(const char *text, ...) { (void)text; }

/* ============================================================
** The image
** ============================================================ */
static int
load_gz(const char *name, unsigned char **out, unsigned *nrec)
{
    char           cmd[256];
    FILE          *fp;
    unsigned char *buf = NULL;
    size_t         cap = 0, len = 0, n;

    snprintf(cmd, sizeof cmd, "gzip -dc %s%s", DATA_DIR, name);
    fp = popen(cmd, "r");
    if (!fp) return 0;
    for (;;) {
        if (len + 65536U > cap) {
            cap = cap ? cap * 2U : 1U << 20;
            buf = (unsigned char *)realloc(buf, cap);
        }
        n = fread(buf + len, 1, 65536U, fp);
        if (n == 0) break;
        len += n;
    }
    pclose(fp);
    if (len == 0 || len % BSZ != 0) { free(buf); return 0; }
    *out  = buf;
    *nrec = (unsigned)(len / BSZ);
    return 1;
}

static UFS     *g_ufsh;
static unsigned g_big;          /* the 40 MB image: room for the big cases */

/* Mounts the image as a writable format 2 disk, with a session at its root. */
static int mount_image(unsigned bufs, unsigned cgbufs);

static int
mount_rw(const char *gz, unsigned bufs, unsigned cgbufs)
{
    free(g_img);
    g_img = NULL;
    if (!load_gz(gz, &g_img, &g_nrec)) return 0;
    return mount_image(bufs, cgbufs);
}

/* The same, over the image that is in storage. */
static int
mount_image(unsigned bufs, unsigned cgbufs)
{
    int rc;

    memset(&g_disk, 0, sizeof g_disk);
    g_disk.blksize    = BSZ;
    g_disk.flags      = UFSD_DISK_OPEN;
    g_disk.format     = (unsigned char)UFSD_FMT_2;
    g_disk.mount_mode = UFSD_MOUNT_RW;
    strcpy(g_disk.mountpath, "/");
    rc = ufsd_fs_mount(&g_disk);
    if (rc != UFSD_RC_OK) return 0;

    memset(&g_stc, 0, sizeof g_stc);
    g_stc.ndisks   = 1;
    g_stc.disks[0] = &g_disk;
    g_stc.bc_max   = bufs;
    g_stc.cg_max   = cgbufs;
    g_stc.mountpt[0].pdisk = UFSD_MNT_NOPARENT;
    if (ufsd_fs_attach(&g_stc, &g_disk) != UFSD_RC_OK) return 0;

    rig_session();
    strcpy(g_sess.owner, "1000");
    strcpy(g_sess.group, "100");
    g_ufsh = ufsnew();
    return g_ufsh != NULL;
}

static void
unmount_rw(void)
{
    if (g_ufsh) ufsfree(&g_ufsh);
    (void)ufsd_fs_close(&g_disk);
    (void)ufsd_bc_detach(&g_stc, &g_disk);
    (void)ufsd_cg_detach(&g_stc, &g_disk);
    ufsd_f2_umount(&g_disk);
}

#include "ufsf2chk.h"

/* Everything the mount holds goes to the image; the image is checked, and
** written out for fsck_ffs when asked for. */
static const char *g_tag = "x";            /* the image under test, for the dump */

/* The image as it is now, for fsck_ffs. */
static void
dump_image(const char *name)
{
    const char *dir = getenv("UFSD_F2_DUMP");
    char        path[300];
    FILE       *fp;

    if (!dir || !dir[0]) return;
    snprintf(path, sizeof path, "%s/%s-%s.img", dir, g_tag, name);
    fp = fopen(path, "wb");
    if (fp) {
        fwrite(g_img, 1, (size_t)g_nrec * BSZ, fp);
        fclose(fp);
    }
}

static void
settle(const char *name)
{
    unsigned errs;

    CHECK(ufsd_fs_sync(&g_disk) == UFSD_RC_OK, "sync");
    errs = check_image(name);
    CHECK(errs == 0, "the groups, summaries and totals agree with the bitmaps and the inodes");
    dump_image(name);
}

/* ============================================================
** The content of the files: a pattern of the seed and the offset
** ============================================================ */
static unsigned char
pat(unsigned seed, unsigned long off)
{
    return (unsigned char)((off * 7UL + (off >> 9) * 31UL + seed * 13UL) & 0xFF);
}

static int
put_file(UFS *ufs, const char *path, unsigned seed, unsigned size, unsigned chunk)
{
    UFSFILE      *fp = ufs_fopen(ufs, path, "w");
    unsigned char *b = (unsigned char *)malloc(chunk);
    unsigned      off = 0, n, i;
    int           ok = (fp != NULL && b != NULL);

    while (ok && off < size) {
        n = size - off;
        if (n > chunk) n = chunk;
        for (i = 0; i < n; i++) b[i] = pat(seed, off + i);
        if (ufs_fwrite(b, 1, n, fp) != n) {
            ok = 0;
            printf("  write of %s failed at %u of %u: rc %d\n", path, off, size,
                   ufs_last_rc(ufs));
        }
        off += n;
    }
    free(b);
    if (fp) ufs_fclose(&fp);
    return ok;
}

/* The file reads back as the pattern (zeros where holes[] says: from..to). */
static int
verify_file(UFS *ufs, const char *path, unsigned seed, unsigned size,
            unsigned hole_from, unsigned hole_to)
{
    UFSFILE       *fp = ufs_fopen(ufs, path, "r");
    UFSDLIST       st;
    unsigned char *b = (unsigned char *)malloc(3001);
    unsigned       off = 0, n, i;
    int            ok = (fp != NULL && b != NULL);

    if (ok && (ufs_stat(ufs, path, &st) != UFSD_RC_OK || st.filesize != size)) ok = 0;
    while (ok && off < size) {
        n = size - off;
        if (n > 3001U) n = 3001U;
        if (ufs_fread(b, 1, n, fp) != n) { ok = 0; break; }
        for (i = 0; i < n; i++) {
            unsigned char want = (off + i >= hole_from && off + i < hole_to)
                                 ? 0 : pat(seed, off + i);
            if (b[i] != want) { ok = 0; break; }
        }
        off += n;
    }
    if (ok && ufs_fread(b, 1, 1, fp) != 0) ok = 0;          /* nothing past the end */
    free(b);
    if (fp) ufs_fclose(&fp);
    return ok;
}

/* ============================================================
** create: every size that matters
** ============================================================ */
static const unsigned g_sizes[] = {
    0, 1, 511, 512, 1023, 1024, 1025, 3071, 3072, 3073, 4095, 4096, 4097,
    8191, 8192, 8193, 12288, 49152, 49153, 49152 + 4096, 70000, 200000,
    1048576 + 1000, 4400000
};
#define NSIZES (sizeof g_sizes / sizeof g_sizes[0])

static void
test_create(UFS *ufs)
{
    unsigned i;
    char     path[64];
    unsigned bad = 0, badw = 0;
    static const unsigned chunks[] = { 100, 1000, 4096, 5000, 17 };

    printf("--- create\n");
    CHECK(ufs_mkdir(ufs, "/c") == UFSD_RC_OK, "mkdir /c");
    for (i = 0; i < NSIZES; i++) {
        if (!g_big && g_sizes[i] > 1100000U) continue;
        snprintf(path, sizeof path, "/c/f%u", g_sizes[i]);
        if (!put_file(ufs, path, i + 1U, g_sizes[i], chunks[i % 5U])) badw++;
    }
    CHECK(badw == 0, "every file is written");
    for (i = 0; i < NSIZES; i++) {
        if (!g_big && g_sizes[i] > 1100000U) continue;
        snprintf(path, sizeof path, "/c/f%u", g_sizes[i]);
        if (!verify_file(ufs, path, i + 1U, g_sizes[i], 0, 0)) {
            bad++;
            printf("  bad: %s\n", path);
        }
    }
    CHECK(bad == 0, "every file reads back as it was written");
    settle("create");
}

/* ============================================================
** grow: six files in turns
** ============================================================ */
static void
test_grow(UFS *ufs)
{
    unsigned step, f, i, bad = 0, badw = 0;
    unsigned size[6] = {0};
    char     path[64];
    UFSFILE *fp[6];
    unsigned char b[512];

    printf("--- grow\n");
    CHECK(ufs_mkdir(ufs, "/g") == UFSD_RC_OK, "mkdir /g");
    for (f = 0; f < 6; f++) {
        snprintf(path, sizeof path, "/g/f%u", f);
        fp[f] = ufs_fopen(ufs, path, "w");
    }
    for (step = 0; step < 90; step++) {
        for (f = 0; f < 6; f++) {
            unsigned n = 150U + 37U * f + 11U * (step % 7U);

            for (i = 0; i < n; i++) b[i] = pat(100U + f, size[f] + i);
            if (!fp[f] || ufs_fwrite(b, 1, n, fp[f]) != n) {
                if (badw++ < 3U) printf("  append failed: step %u file %u fp %p rc %d\n", step, f, (void *)fp[f], ufs_last_rc(ufs));
            }
            ufs_fsync(fp[f]);                   /* every append is a request */
            size[f] += n;
        }
        if (step == 30) settle("grow-mid");
    }
    for (f = 0; f < 6; f++) if (fp[f]) ufs_fclose(&fp[f]);
    CHECK(badw == 0, "every append succeeds");
    for (f = 0; f < 6; f++) {
        snprintf(path, sizeof path, "/g/f%u", f);
        if (!verify_file(ufs, path, 100U + f, size[f], 0, 0)) bad++;
    }
    CHECK(bad == 0, "the six files read back");
    settle("grow");
}

/* ============================================================
** tree: directories, many entries, long names, remove
** ============================================================ */
static void
test_tree(UFS *ufs)
{
    unsigned i, bad = 0;
    char     path[400];
    char     longn[256];
    UFSDLIST st;
    UFSDDESC *dd;
    UFSDLIST *e;
    unsigned seen;
    unsigned nfile = g_big ? 250U : 220U;

    printf("--- tree\n");
    CHECK(ufs_mkdir(ufs, "/t") == UFSD_RC_OK, "mkdir /t");
    CHECK(ufs_mkdir(ufs, "/t") == UFSD_RC_EXIST, "mkdir of an existing directory");
    CHECK(ufs_mkdir(ufs, "/t/a") == UFSD_RC_OK && ufs_mkdir(ufs, "/t/a/b") == UFSD_RC_OK
          && ufs_mkdir(ufs, "/t/a/b/c") == UFSD_RC_OK, "nested directories");
    CHECK(ufs_stat(ufs, "/t/a/b/c", &st) == UFSD_RC_OK && st.attr[0] == 'd', "stat of the deepest");
    for (i = 0; i < nfile; i++) {
        snprintf(path, sizeof path, "/t/many/e%04u-xxxxxxxxxxxx", i);
        if (i == 0) CHECK(ufs_mkdir(ufs, "/t/many") == UFSD_RC_OK, "mkdir /t/many");
        if (!put_file(ufs, path, i, i % 13U, 100)) bad++;
    }
    CHECK(bad == 0, "files in one directory (it grows past a chunk and a block)");
    dd = ufs_diropen(ufs, "/t/many", NULL);
    seen = 0;
    while (dd && (e = ufs_dirread(dd)) != NULL) seen++;
    if (dd) ufs_dirclose(&dd);
    CHECK(seen == nfile + 2U, "the listing has every entry, and . and ..");
    memset(longn, 'q', 255);
    longn[255] = '\0';
    CHECK(ufs_chgdir(ufs, "/t") == UFSD_RC_OK && put_file(ufs, longn, 5, 3000, 1000)
          && verify_file(ufs, longn, 5, 3000, 0, 0) && ufs_chgdir(ufs, "/") == UFSD_RC_OK,
          "a file with a name of 255 characters");
    bad = 0;
    for (i = 0; i < nfile; i += 2) {
        snprintf(path, sizeof path, "/t/many/e%04u-xxxxxxxxxxxx", i);
        if (ufs_remove(ufs, path) != UFSD_RC_OK) bad++;
    }
    CHECK(bad == 0, "every other file is removed");
    bad = 0;
    for (i = 0; i < nfile; i++) {
        snprintf(path, sizeof path, "/t/many/e%04u-xxxxxxxxxxxx", i);
        if ((ufs_stat(ufs, path, &st) == UFSD_RC_OK) != (i % 2U == 1U)) bad++;
        else if (i % 2U == 1U && !verify_file(ufs, path, i, i % 13U, 0, 0)) bad++;
    }
    CHECK(bad == 0, "the others are still there with their data");
    for (i = 0; i < nfile; i++) {
        snprintf(path, sizeof path, "/t/many/e%04u-xxxxxxxxxxxx", i);
        (void)ufs_remove(ufs, path);
    }
    CHECK(ufs_rmdir(ufs, "/t/many") == UFSD_RC_OK, "rmdir of a directory that was emptied");
    CHECK(ufs_rmdir(ufs, "/t/a") == UFSD_RC_NOTEMPTY, "rmdir of a directory that is not empty");
    CHECK(ufs_rmdir(ufs, "/t/a/b/c") == UFSD_RC_OK && ufs_rmdir(ufs, "/t/a/b") == UFSD_RC_OK
          && ufs_rmdir(ufs, "/t/a") == UFSD_RC_OK, "rmdir of the nested ones");
    CHECK(ufs_remove(ufs, "/t/nothing") == UFSD_RC_NOFILE, "remove of nothing");
    settle("tree");
}

/* ============================================================
** names: rename, link, symlink, utime
** ============================================================ */
static void
test_names(UFS *ufs)
{
    UFSDLIST st;
    char     buf[200];
    mtime64_t tm;

    printf("--- names\n");
    CHECK(ufs_mkdir(ufs, "/n") == UFSD_RC_OK && ufs_mkdir(ufs, "/n/d1") == UFSD_RC_OK
          && ufs_mkdir(ufs, "/n/d2") == UFSD_RC_OK, "directories");
    CHECK(put_file(ufs, "/n/d1/a", 1, 9000, 700), "a file");
    CHECK(ufs_rename(ufs, "/n/d1/a", "/n/d1/b") == UFSD_RC_OK
          && verify_file(ufs, "/n/d1/b", 1, 9000, 0, 0)
          && ufs_stat(ufs, "/n/d1/a", &st) == UFSD_RC_NOFILE, "rename in a directory");
    CHECK(ufs_rename(ufs, "/n/d1/b", "/n/d2/c") == UFSD_RC_OK
          && verify_file(ufs, "/n/d2/c", 1, 9000, 0, 0), "rename to another directory");
    CHECK(put_file(ufs, "/n/d2/x", 2, 100, 100)
          && ufs_rename(ufs, "/n/d2/c", "/n/d2/x") == UFSD_RC_OK
          && verify_file(ufs, "/n/d2/x", 1, 9000, 0, 0), "rename onto an existing file replaces it");
    CHECK(ufs_mkdir(ufs, "/n/d1/sub") == UFSD_RC_OK && put_file(ufs, "/n/d1/sub/f", 3, 5000, 900)
          && ufs_rename(ufs, "/n/d1/sub", "/n/d2/sub") == UFSD_RC_OK
          && verify_file(ufs, "/n/d2/sub/f", 3, 5000, 0, 0), "rename of a directory to another parent");
    CHECK(ufs_rename(ufs, "/n/d2", "/n/d2/sub/z") != UFSD_RC_OK, "a directory below itself is refused");
    CHECK(ufs_link(ufs, "/n/d2/x", "/n/d1/hard") == UFSD_RC_OK
          && verify_file(ufs, "/n/d1/hard", 1, 9000, 0, 0), "hard link");
    CHECK(ufs_remove(ufs, "/n/d2/x") == UFSD_RC_OK && verify_file(ufs, "/n/d1/hard", 1, 9000, 0, 0),
          "the data stays while one name is left");
    CHECK(ufs_symlink(ufs, "d1/hard", "/n/fast") == UFSD_RC_OK
          && ufs_readlink(ufs, "/n/fast", buf, sizeof buf) == UFSD_RC_OK && strcmp(buf, "d1/hard") == 0
          && verify_file(ufs, "/n/fast", 1, 9000, 0, 0), "a symbolic link kept in the inode");
    {
        char target[120];
        unsigned i;

        for (i = 0; i < 100U; i++) target[i] = (i % 9U == 8U) ? '/' : (char)('a' + i % 20U);
        target[100] = '\0';
        CHECK(ufs_symlink(ufs, target, "/n/slow") == UFSD_RC_OK
              && ufs_readlink(ufs, "/n/slow", buf, sizeof buf) == UFSD_RC_OK && strcmp(buf, target) == 0,
              "a symbolic link kept in a block");
    }
    CHECK(ufs_remove(ufs, "/n/slow") == UFSD_RC_OK && ufs_remove(ufs, "/n/fast") == UFSD_RC_OK,
          "both links removed");
    memset(&tm, 0, sizeof tm);
    CHECK(ufs_utime(ufs, "/n/d1/hard", &tm, &tm) == UFSD_RC_OK, "utime");
    CHECK(ufs_mkdir(ufs, "/n/d1/hard") == UFSD_RC_EXIST, "mkdir over a file");
    CHECK(ufs_rmdir(ufs, "/n/d1/hard") != UFSD_RC_OK, "rmdir of a file");
    {
        UFSFILE      *fp;
        unsigned char b[300];
        unsigned      i;

        /* a file that loses its last name while it is open keeps its blocks to the close */
        fp = ufs_fopen(ufs, "/n/open", "w");
        for (i = 0; i < sizeof b; i++) b[i] = pat(5, i);
        CHECK(fp && ufs_fwrite(b, 1, sizeof b, fp) == sizeof b, "an open file");
        ufs_fsync(fp);
        CHECK(ufs_remove(ufs, "/n/open") == UFSD_RC_OK && ufs_stat(ufs, "/n/open", &st) == UFSD_RC_NOFILE,
              "its name is removed");
        CHECK(ufsd_fs_sync(&g_disk) == UFSD_RC_OK && check_image("names-open") == 0,
              "consistent while the unlinked file is open (no dump: fsck_ffs would reclaim it)");
        for (i = 0; i < sizeof b; i++) b[i] = pat(5, 300U + i);
        CHECK(fp && ufs_fwrite(b, 1, sizeof b, fp) == sizeof b, "it can still be written");
        if (fp) ufs_fclose(&fp);
    }
    settle("names");
}

/* ============================================================
** truncate: open for writing, then the layer's truncate to a length
** ============================================================ */
static int
layer_trunc(const char *path_ino_name, unsigned ino, unsigned length)
{
    UFSD_DINODE d;
    int         rc;

    (void)path_ino_name;
    rc = ufsd_fs_ino_read(&g_disk, ino, &d);
    if (rc != UFSD_RC_OK) return rc;
    rc = ufsd_f2_trunc(&g_disk, ino, &d, length);
    if (rc == UFSD_RC_OK) rc = ufsd_fs_ino_write(&g_disk, ino, &d);
    if (rc == UFSD_RC_OK) rc = ufsd_fs_sync(&g_disk);
    return rc;
}

static void
test_truncate(UFS *ufs)
{
    static const unsigned lens[] = {
        4400000, 2000000, 1048576, 1048575, 200000, 70000, 60000, 49153, 49152, 49151,
        20000, 12289, 12288, 12287, 9000, 5000, 4096, 4095, 3073, 3072, 1025, 1024,
        1023, 513, 512, 1, 0
    };
    UFSDLIST st;
    unsigned i, ino, bad = 0;
    unsigned fsize = g_big ? 4400000U : 1700000U;

    printf("--- truncate\n");
    memset(&st, 0, sizeof st);
    CHECK(ufs_mkdir(ufs, "/x") == UFSD_RC_OK, "mkdir /x");
    CHECK(put_file(ufs, "/x/f", 9, fsize, 4096) && ufs_stat(ufs, "/x/f", &st) == UFSD_RC_OK,
          "a big file (4.4 MB: it needs the double indirect block)");
    ino = st.inode_number;
    for (i = 0; i < sizeof lens / sizeof lens[0]; i++) {
        if (lens[i] > fsize) continue;
        if (layer_trunc("/x/f", ino, lens[i]) != UFSD_RC_OK
            || !verify_file(ufs, "/x/f", 9, lens[i], 0, 0)) {
            bad++;
            printf("  bad truncate to %u\n", lens[i]);
        }
        if (i % 6U == 5U) settle("truncate-mid");
    }
    CHECK(bad == 0, "every cut leaves the prefix, and settles");
    settle("truncate-shrink");

    /* growing: the new part reads as zeros, and what was cut off does not come back */
    CHECK(put_file(ufs, "/x/g", 4, 5000, 5000) && ufs_stat(ufs, "/x/g", &st) == UFSD_RC_OK, "a file of 5000");
    ino = st.inode_number;
    CHECK(layer_trunc("/x/g", ino, 3000) == UFSD_RC_OK && layer_trunc("/x/g", ino, 9000) == UFSD_RC_OK
          && verify_file(ufs, "/x/g", 4, 9000, 3000, 9000), "5000 -> 3000 -> 9000: the middle is zeros");
    CHECK(layer_trunc("/x/g", ino, 100000) == UFSD_RC_OK
          && verify_file(ufs, "/x/g", 4, 100000, 3000, 100000), "-> 100000");
    CHECK(layer_trunc("/x/g", ino, 0) == UFSD_RC_OK && layer_trunc("/x/g", ino, 4096) == UFSD_RC_OK
          && verify_file(ufs, "/x/g", 4, 4096, 0, 4096), "-> 0 -> 4096");
    settle("truncate-grow");

    /* the FTRUNCATE request: shorter, longer (a hole), and back */
    {
        UFSFILE *fp = ufs_fopen(ufs, "/x/r", "w");
        static const unsigned cuts[] = { 100000, 9000, 4096, 1500, 1024, 300, 0, 70000, 5000 };
        unsigned char b[1000];
        unsigned k, n, written = 0, from = 0;
        int ok = (fp != NULL);

        for (i = 0; ok && i < 120000U; i += n) {
            n = 1000U;
            for (k = 0; k < n; k++) b[k] = pat(11, i + k);
            if (ufs_fwrite(b, 1, n, fp) != n) ok = 0;
            written = i + n;
        }
        if (fp) ufs_fsync(fp);
        CHECK(ok && written == 120000U, "a file of 120000 for ftruncate");
        bad = 0;
        for (k = 0; k < sizeof cuts / sizeof cuts[0]; k++) {
            if (ufs_ftruncate(fp, cuts[k]) != UFSD_RC_OK) { bad++; continue; }
            /* what is kept is the pattern up to the shortest length so far; what
            ** a cut and a growth made is zeros */
            if (cuts[k] < from || k == 0) from = cuts[k];
            if (!verify_file(ufs, "/x/r", 11, cuts[k], from, cuts[k])) {
                bad++;
                printf("  bad ftruncate to %u\n", cuts[k]);
            }
        }
        CHECK(bad == 0, "ftruncate to nine lengths, shorter and longer");
        if (fp) ufs_fclose(&fp);
        settle("truncate-ftruncate");
    }

    /* fopen for writing truncates */
    CHECK(put_file(ufs, "/x/h", 5, 60000, 3000) && put_file(ufs, "/x/h", 6, 700, 700)
          && verify_file(ufs, "/x/h", 6, 700, 0, 0), "fopen \"w\" on a file of 60000 leaves 700");
    settle("truncate-open");
}

/* A file with two single indirect blocks under the double indirect block
** (over 8,437,760 bytes at 4096 bytes a block): the cut and the remove free
** the second level, which the 4.4 MB file (one child) does not reach. */
static void
test_two_children(UFS *ufs)
{
    UFSDLIST st;
    unsigned ino;

    if (!g_big) return;
    printf("--- two single indirect blocks under the double indirect block\n");
    memset(&st, 0, sizeof st);
    CHECK(put_file(ufs, "/x/d", 13, 9500000, 8192) && ufs_stat(ufs, "/x/d", &st) == UFSD_RC_OK,
          "a file of 9500000");
    ino = st.inode_number;
    CHECK(layer_trunc("/x/d", ino, 2000000) == UFSD_RC_OK && verify_file(ufs, "/x/d", 13, 2000000, 0, 0),
          "cut to 2000000: the prefix stays");
    settle("two-children-cut");
    CHECK(put_file(ufs, "/x/e", 14, 9500000, 8192), "another file of 9500000");
    settle("two-children-made");
    CHECK(ufs_remove(ufs, "/x/e") == UFSD_RC_OK && ufs_remove(ufs, "/x/d") == UFSD_RC_OK,
          "remove of both");
    settle("two-children-removed");
}

/* ============================================================
** holes
** ============================================================ */
static void
test_holes(UFS *ufs)
{
    UFSDLIST st;
    UFSD_DINODE d;
    unsigned char b[1000];
    unsigned i, ino, pos, written;
    int      sbd = 0;

    printf("--- holes\n");
    memset(&st, 0, sizeof st);
    CHECK(ufs_mkdir(ufs, "/h") == UFSD_RC_OK, "mkdir /h");
    CHECK(put_file(ufs, "/h/s", 8, 700, 700) && ufs_stat(ufs, "/h/s", &st) == UFSD_RC_OK, "700 bytes");
    ino = st.inode_number;
    /* ufs_fseek of libufs does not go past the end; the layer does */
    CHECK(ufsd_fs_ino_read(&g_disk, ino, &d) == UFSD_RC_OK, "inode");
    for (i = 0; i < sizeof b; i++) b[i] = pat(8, 300000U + i);
    pos = 300000U;
    CHECK(ufsd_fs_file_write(&g_disk, ino, &d, &pos, (const char *)b, sizeof b, &written, &sbd)
          == UFSD_RC_OK && written == sizeof b, "1000 bytes at 300000");
    CHECK(ufsd_fs_ino_write(&g_disk, ino, &d) == UFSD_RC_OK && ufsd_fs_sync(&g_disk) == UFSD_RC_OK,
          "the inode");
    CHECK(verify_file(ufs, "/h/s", 8, 301000, 700, 300000), "the gap reads as zeros");
    settle("holes");
}

/* ============================================================
** fill
** ============================================================ */
static void
test_fill(UFS *ufs)
{
    UFSFILE *fp;
    unsigned char *b = (unsigned char *)malloc(5000);
    unsigned i, n = 0, rc_nospace = 0, files = 0, bad = 0;
    unsigned sizes[400];
    char     path[64];
    UFSSTATFS fs;

    printf("--- fill\n");
    CHECK(ufs_mkdir(ufs, "/fill") == UFSD_RC_OK, "mkdir /fill");
    for (i = 0; i < 5000; i++) b[i] = (unsigned char)i;
    for (files = 0; files < 400U && !rc_nospace; files++) {
        snprintf(path, sizeof path, "/fill/f%u", files);
        fp = ufs_fopen(ufs, path, "w");
        if (!fp) { rc_nospace = 1; break; }
        n = 0;
        for (i = 0; i < 40U + files; i++) {
            if (ufs_fwrite(b, 1, 5000, fp) != 5000) { rc_nospace = 1; break; }
            n += 5000;
        }
        ufs_fclose(&fp);
        sizes[files] = n;
        if (rc_nospace) { files++; break; }
    }
    CHECK(rc_nospace, "the disk fills up");
    CHECK(ufs_statfs(ufs, "/", &fs) == UFSD_RC_OK, "statfs");
    settle("fill-full");
    /* what was written before it ran out reads back, up to the size the disk says */
    for (i = 0; i + 1 < files; i++) {
        UFSDLIST st;
        snprintf(path, sizeof path, "/fill/f%u", i);
        if (ufs_stat(ufs, path, &st) != UFSD_RC_OK || st.filesize != sizes[i]) bad++;
    }
    CHECK(bad == 0, "the sizes of the files that fit");
    for (i = 0; i < files; i += 2U) {
        snprintf(path, sizeof path, "/fill/f%u", i);
        (void)ufs_remove(ufs, path);
    }
    settle("fill-half");
    CHECK(put_file(ufs, "/fill/again", 3, 300000, 4096), "a file fits again after half was given back");
    settle("fill-again");
    free(b);
}

/* ============================================================
** The scenarios, on one image and on the other
** ============================================================ */
static void
run_all(const char *what, const char *gz, const char *tag)
{
    printf("=== %s\n", what);
    g_tag = tag;
    CHECK(mount_rw(gz, 4U, 2U), "mounted read/write with 4 block buffers and 2 groups");
    g_big = (g_disk.f2->ncg > 1U);
    CHECK(check_image("image as made") == 0, "the image as makefs wrote it passes the checker");
    {
        SBI s;

        read_sb(&s);
        printf("  %u groups, %u inodes a group, %u free blocks, %u free fragments, %u free inodes\n",
               s.ncg, s.ipg, s.nbfree, s.nffree, s.nifree);
    }
    CHECK(ufs_remove(g_ufsh, "/huge.bin") == UFSD_RC_OK,
          "remove of a file that needs the double indirect block (4.4 MB, makes room)");
    settle("removed");
    {
        char         path[80];
        unsigned     i, bad = 0;

        for (i = 0; i < 300; i++) {
            snprintf(path, sizeof path, "/many/entry-%03u-xxxxxxxxxx", i);
            if (ufs_remove(g_ufsh, path) != UFSD_RC_OK) bad++;
        }
        CHECK(bad == 0 && ufs_rmdir(g_ufsh, "/many") == UFSD_RC_OK,
              "remove of the 300 files of a directory of two blocks, then rmdir");
        settle("removed-many");
    }
    test_create(g_ufsh);
    test_grow(g_ufsh);
    test_tree(g_ufsh);
    test_names(g_ufsh);
    test_truncate(g_ufsh);
    test_two_children(g_ufsh);
    test_holes(g_ufsh);
    test_fill(g_ufsh);
    unmount_rw();
    CHECK(check_image("after unmount") == 0, "after the unmount");
    dump_image("final");
}


/* ============================================================
** abend: a request that does not finish must leave the disk "not clean" and
** the cache it had changed unwritten (#272)
**
** The image is mounted, a file is written and the mount is closed: the image
** says clean.  Then, for every I/O n of a request, the image is mounted
** again, the request is run and stopped at its n-th I/O (a longjmp: the
** stack of the request is gone, as it is after an abend), and what the ESTAE
** path does follows: ufsd_fs_abort, the buffers detached.  The image must be
** what it was at the moment of the abend, and must not say "clean".
** ============================================================ */
static unsigned
clean_byte(void)
{
    return g_img[F2_SB_AT + SB_CLEAN];
}

static void
abend_teardown(void)
{
    (void)ufsd_fs_abort(&g_disk, (int)g_stc.busy);
    (void)ufsd_bc_detach(&g_stc, &g_disk);
    (void)ufsd_cg_detach(&g_stc, &g_disk);
    ufsd_f2_umount(&g_disk);
}

/* The requests that are stopped: each does a change that is first in the
** group cache and the block buffer, and reaches the disk at the end. */
static void
abend_victim(unsigned v)
{
    switch (v) {
    case 0: (void)put_file(g_ufsh, "/ab/new", 5, 100000, 4096); break;
    case 1: (void)ufs_mkdir(g_ufsh, "/ab/dir"); break;
    case 2: (void)ufs_remove(g_ufsh, "/ab/old"); break;
    default: (void)ufs_rename(g_ufsh, "/ab/old", "/ab/moved"); break;
    }
}

static void
test_abend(const char *gz)
{
    unsigned char *pristine;
    unsigned       v, n, runs = 0, dirty_runs = 0, bad_clean = 0, bad_image = 0;
    unsigned       idle_ok = 0;
    UFSD_BCSTAT    bs;
    UFSD_CGSTAT    cs;

    printf("--- abend\n");
    CHECK(mount_rw(gz, 4U, 2U), "mounted");
    CHECK(clean_byte() == 0U, "the mount marked the disk not clean");
    CHECK(ufs_mkdir(g_ufsh, "/ab") == UFSD_RC_OK, "mkdir /ab");
    CHECK(put_file(g_ufsh, "/ab/old", 3, 60000, 4096), "a file that exists before the request");
    unmount_rw();
    CHECK(clean_byte() == 1U, "a normal close marks the disk clean");
    pristine = (unsigned char *)malloc((size_t)g_nrec * BSZ);
    g_snap   = (unsigned char *)malloc((size_t)g_nrec * BSZ);
    memcpy(pristine, g_img, (size_t)g_nrec * BSZ);

    for (v = 0; v < 4U; v++) {
        for (n = 1; n < 400U; n++) {
            memcpy(g_img, pristine, (size_t)g_nrec * BSZ);
            if (!mount_image(4U, 2U)) { CHECK(0, "mounted again"); break; }
            g_io_count = 0U;
            g_stop_at  = n;
            if (setjmp(g_abend_jmp) == 0) {
                abend_victim(v);
                g_stop_at = 0U;
                if (g_stc.busy == 0U) {         /* the request ended before I/O n */
                    unmount_rw();
                    break;
                }
            }
            /* here: the abend.  What is in the buffers right now: */
            g_stop_at = 0U;
            ufsd_bc_stat(&g_disk, &bs);
            ufsd_cg_stat(&g_stc, &cs);
            if (bs.dirty != 0U || cs.dirty != 0U) dirty_runs++;
            runs++;
            abend_teardown();
            if (clean_byte() != 0U) bad_clean++;
            if (memcmp(g_img, g_snap, (size_t)g_nrec * BSZ) != 0) bad_image++;
            g_stc.busy = 0U;
        }
    }
    CHECK(runs > 40U, "the requests were stopped at many different I/Os");
    CHECK(dirty_runs > 10U, "many of them with changes in the group cache or the block buffer");
    CHECK(bad_clean == 0U, "after an abend the disk is never marked clean");
    CHECK(bad_image == 0U, "the abend path writes nothing the request had only in storage");
    printf("  %u abends, %u with changes waiting in the caches\n", runs, dirty_runs);

    /* an abend with no request in flight: the work of the finished requests
    ** is on the disk, and the disk is still not clean */
    memcpy(g_img, pristine, (size_t)g_nrec * BSZ);
    CHECK(mount_image(4U, 2U), "mounted again");
    CHECK(ufs_mkdir(g_ufsh, "/ab/idle") == UFSD_RC_OK, "mkdir /ab/idle");
    abend_teardown();
    CHECK(clean_byte() == 0U, "an abend between requests leaves the disk not clean");
    memcpy(g_snap, g_img, (size_t)g_nrec * BSZ);
    CHECK(mount_image(4U, 2U), "mounted after the abend (as the next start does)");
    {
        UFSDLIST st;

        idle_ok = (ufs_stat(g_ufsh, "/ab/idle", &st) == UFSD_RC_OK);
    }
    CHECK(idle_ok, "the finished request is on the disk");
    unmount_rw();
    free(pristine);
    free(g_snap);
    g_snap = NULL;
}

/* ============================================================
** a damaged disk: group headers and block pointers that do not fit
** ============================================================ */

/* The group block of group 0 of the image in storage. */
static unsigned char *
img_cg0(void)
{
    return g_img + (size_t)f2_get32(g_img + F2_SB_AT + SB_CBLKNO)
                   * f2_get32(g_img + F2_SB_AT + SB_FSIZE);
}

/* The inode ino of the image in storage, for the mounted geometry. */
static unsigned char *
img_inode(unsigned ino)
{
    const UFSD_F2 *f = g_disk.f2;

    return g_img + (size_t)(f->fpg * (ino / f->ipg) + f->iblkno) * f->fsize
           + (size_t)(ino % f->ipg) * DI_INODE_SIZE;
}

/* One volume with the header word at off of group 0 set to val (off 0: the
** superblock word sb instead).  The request that is run does not use the
** table in question, so that a header let through shows as success. */
static int
damaged_group(const unsigned char *pristine, unsigned off, unsigned sb,
              unsigned val, int block)
{
    unsigned n = 0U;
    int      rc;

    memcpy(g_img, pristine, (size_t)g_nrec * BSZ);
    if (off != 0U) f2_put32(img_cg0() + off, val);
    else f2_put32(g_img + F2_SB_AT + sb, val);
    if (!mount_image(4U, 2U)) return -100;
    rc = block ? ufsd_f2a_alloc(&g_disk, 0U, BSZ, &n)
               : ufsd_f2a_ialloc(&g_disk, F2_ROOT, 0, &n);
    unmount_rw();
    return rc;
}

static void
test_damaged_groups(const char *gz)
{
    static const struct {
        unsigned    off;
        int         block;      /* ask for a block, else for an inode */
        const char *name;
    } t[] = {
        { CG_IUSEDOFF, 1, "cg_iusedoff" },
        { CG_FREEOFF,  0, "cg_freeoff" },
        { CG_BTOTOFF,  0, "cg_btotoff" },
        { CG_BOFF,     0, "cg_boff" },
    };
    unsigned char *pristine;
    unsigned       i, cgsize, frag;

    printf("--- damaged group headers\n");
    CHECK(mount_rw(gz, 4U, 2U), "mounted");
    CHECK(g_disk.f2->ncg == 1U, "one group: no other can answer instead");
    cgsize = g_disk.f2->cgsize;
    frag   = g_disk.f2->frag;
    unmount_rw();
    pristine = (unsigned char *)malloc((size_t)g_nrec * BSZ);
    memcpy(pristine, g_img, (size_t)g_nrec * BSZ);

    for (i = 0U; i < sizeof t / sizeof t[0]; i++) {
        printf("  %s\n", t[i].name);
        CHECK(damaged_group(pristine, t[i].off, 0U, cgsize, t[i].block)
              == UFSD_RC_CORRUPT, "an offset behind the block is refused");
        CHECK(damaged_group(pristine, t[i].off, 0U, 0xFFFFFFFFU, t[i].block)
              == UFSD_RC_CORRUPT, "an offset whose end wraps is refused");
        CHECK(damaged_group(pristine, t[i].off, 0U, 0U, t[i].block)
              == UFSD_RC_CORRUPT, "offset 0 is refused");
        CHECK(damaged_group(pristine, t[i].off, 0U, CG_HDR_END - 1U, t[i].block)
              == UFSD_RC_CORRUPT, "an offset in the header is refused");
    }
    printf("  table lengths that wrap\n");
    CHECK(damaged_group(pristine, 0U, SB_CPG, 0x80000000U, 0)
          == -100, "cylinders per group: refused at the mount");
    CHECK(damaged_group(pristine, 0U, SB_IPG, 0xFFFFFFFFU, 1)
          == -100, "inodes per group: refused at the mount");
    CHECK(frag < 8U && damaged_group(pristine, 0U, SB_FPG, 0U - frag, 0)
          == -100, "fragments per group: refused at the mount");
    CHECK(damaged_group(pristine, 0U, SB_CPG, f2_get32(pristine + F2_SB_AT + SB_CPG), 0)
          == UFSD_RC_OK, "the undamaged volume answers");
    free(pristine);
}

/* A volume of one group whose fs_size and data set reach further than the
** group: a pointer there is inside the disk and behind fs_ncg.  The tail of a
** file and of a directory point there, with their content. */
static void
test_damaged_pointer(const char *gz)
{
    static const char more[64] = { 'm' };
    char           path[80];
    UFSDLIST       st;
    UFSFILE       *fp;
    unsigned char *finop, *dinop;
    size_t         finoff, dinoff;
    unsigned       fino, dino, at, nb, i, fsize, fpg, frag, size;
    int            moved, rc;

    printf("--- a block pointer behind the last group\n");
    CHECK(mount_rw(gz, 4U, 2U), "mounted");
    CHECK(g_disk.f2->ncg == 1U, "one group");
    fsize = g_disk.f2->fsize;
    fpg   = g_disk.f2->fpg;
    frag  = g_disk.f2->frag;
    CHECK(put_file(g_ufsh, "/tail", 9, fsize - 24U, 512), "a file of one fragment");
    CHECK(ufs_mkdir(g_ufsh, "/tdir") == UFSD_RC_OK, "a directory of one fragment");
    memset(&st, 0, sizeof st);
    CHECK(ufs_stat(g_ufsh, "/tail", &st) == UFSD_RC_OK, "stat of the file");
    fino = st.inode_number;
    CHECK(ufs_stat(g_ufsh, "/tdir", &st) == UFSD_RC_OK, "stat of the directory");
    dino = st.inode_number;
    finop = img_inode(fino);
    dinop = img_inode(dino);
    unmount_rw();

    at   = fpg + frag;              /* in what would be the second group */
    size = fpg + 16U * frag;
    nb   = (size * fsize + BSZ - 1U) / BSZ;
    CHECK(nb > g_nrec, "the data set is made longer");
    finoff = (size_t)(finop - g_img);
    dinoff = (size_t)(dinop - g_img);
    g_img = (unsigned char *)realloc(g_img, (size_t)nb * BSZ);
    memset(g_img + (size_t)g_nrec * BSZ, 0, (size_t)(nb - g_nrec) * BSZ);
    g_nrec = nb;
    finop = g_img + finoff;
    dinop = g_img + dinoff;
    memcpy(g_img + (size_t)at * fsize,
           g_img + (size_t)f2_get32(finop + DI_DB) * fsize, fsize);
    memcpy(g_img + (size_t)(at + frag) * fsize,
           g_img + (size_t)f2_get32(dinop + DI_DB) * fsize, fsize);
    f2_put32(finop + DI_DB, at);
    f2_put32(dinop + DI_DB, at + frag);

    /* The mount refuses such a size (one group too few), so it is put into
    ** the mounted geometry: the allocator keeps its own check. */
    CHECK(mount_image(4U, 2U), "mounted");
    CHECK(g_disk.f2->ncg == 1U, "one group");
    g_disk.f2->size = size;
    rc = ufsd_f2a_realloc(&g_disk, at, 0U, fsize, 2U * fsize, &nb, &moved);
    CHECK(rc == UFSD_RC_CORRUPT, "growing the run is refused");

    {
        UFSD_DINODE d;
        unsigned    pos, written = 0U;
        int         sbd = 0;

        CHECK(ufsd_fs_ino_read(&g_disk, fino, &d) == UFSD_RC_OK, "inode of the file");
        pos = d.filesize;
        CHECK(ufsd_fs_file_write(&g_disk, fino, &d, &pos, more, sizeof more, &written, &sbd)
              == UFSD_RC_CORRUPT && written == 0U, "the write that grows the file is refused");
    }
    rc = UFSD_RC_OK;
    for (i = 0U; i < 40U && rc == UFSD_RC_OK; i++) {
        snprintf(path, sizeof path, "/tdir/%050u", i);
        fp = ufs_fopen(g_ufsh, path, "w");
        if (fp) ufs_fclose(&fp);
        else rc = ufs_last_rc(g_ufsh);
    }
    CHECK(rc == UFSD_RC_CORRUPT, "the create that grows the directory is refused");
    unmount_rw();
}

/* The last pointer of a directory starts at the last fragment of a block and
** its size says two fragments: the run does not lie inside one block. */
static void
test_crossing_run(const char *gz)
{
    char           path[80];
    UFSDLIST       st;
    UFSD_DINODE    d;
    UFSFILE       *fp;
    unsigned char *dinop;
    size_t         dinoff;
    unsigned       dino, blk, at, nb, i, fsize, frag, nbfree, nffree;
    int            moved, rc;

    printf("--- a run that crosses its block\n");
    CHECK(mount_rw(gz, 4U, 2U), "mounted");
    fsize = g_disk.f2->fsize;
    frag  = g_disk.f2->frag;
    CHECK(ufs_mkdir(g_ufsh, "/cdir") == UFSD_RC_OK, "a directory of one fragment");
    memset(&st, 0, sizeof st);
    CHECK(ufs_stat(g_ufsh, "/cdir", &st) == UFSD_RC_OK, "stat of the directory");
    dino = st.inode_number;
    CHECK(ufsd_f2a_alloc(&g_disk, 0U, BSZ, &blk) == UFSD_RC_OK, "a block for the run");
    dinoff = (size_t)(img_inode(dino) - g_img);
    unmount_rw();

    at    = blk + frag - 1U;        /* the last fragment of the block */
    dinop = g_img + dinoff;
    memcpy(g_img + (size_t)at * fsize,
           g_img + (size_t)f2_get32(dinop + DI_DB) * fsize, fsize);
    f2_put32(dinop + DI_DB, at);
    f2_put32(dinop + DI_SIZE_LO, 2U * fsize);
    f2_put32(dinop + DI_BLOCKS, 2U * fsize / 512U);

    CHECK(mount_image(4U, 2U), "mounted");
    rc = ufsd_f2a_realloc(&g_disk, at, 0U, 2U * fsize, 3U * fsize, &nb, &moved);
    CHECK(rc == UFSD_RC_CORRUPT, "growing the run is refused");

    nbfree = g_disk.f2->nbfree;
    nffree = g_disk.f2->nffree;
    rc = UFSD_RC_OK;
    for (i = 0U; i < 40U && rc == UFSD_RC_OK; i++) {
        snprintf(path, sizeof path, "/cdir/%050u", i);
        fp = ufs_fopen(g_ufsh, path, "w");
        if (fp) ufs_fclose(&fp);
        else rc = ufs_last_rc(g_ufsh);
    }
    CHECK(rc == UFSD_RC_CORRUPT, "the create that grows the directory is refused");
    CHECK(ufsd_fs_ino_read(&g_disk, dino, &d) == UFSD_RC_OK && d.addr[0] == at
          && d.filesize == 2U * fsize, "the directory keeps its run and size");
    CHECK(g_disk.f2->nbfree == nbfree && g_disk.f2->nffree == nffree,
          "no run is allocated for it");
    unmount_rw();
}

/* ============================================================
** a damaged disk: a group layout that does not add up (#524)
** ============================================================ */

/* The mount as the server does it (ufsd#ini.c): mount, then the storage of a
** read/write disk. */
#define M_REFUSED   0
#define M_RDONLY    1
#define M_RW        2

static int
try_mount(void)
{
    int got;

    memset(&g_disk, 0, sizeof g_disk);
    g_disk.blksize    = BSZ;
    g_disk.flags      = UFSD_DISK_OPEN;
    g_disk.format     = (unsigned char)UFSD_FMT_2;
    g_disk.mount_mode = UFSD_MOUNT_RW;
    strcpy(g_disk.mountpath, "/");
    if (ufsd_fs_mount(&g_disk) != UFSD_RC_OK) return M_REFUSED;

    memset(&g_stc, 0, sizeof g_stc);
    g_stc.ndisks   = 1;
    g_stc.disks[0] = &g_disk;
    g_stc.bc_max   = 4U;
    g_stc.cg_max   = 2U;
    g_stc.mountpt[0].pdisk = UFSD_MNT_NOPARENT;
    got = (ufsd_fs_attach(&g_stc, &g_disk) == UFSD_RC_OK) ? M_RW : M_RDONLY;
    if (got == M_RW) {
        (void)ufsd_fs_close(&g_disk);
        (void)ufsd_bc_detach(&g_stc, &g_disk);
        (void)ufsd_cg_detach(&g_stc, &g_disk);
    }
    ufsd_f2_umount(&g_disk);
    return got;
}

#define SBVALS  5U              /* words a case changes, at most */

typedef struct sbval SBVAL;
struct sbval {
    unsigned off;               /* superblock word, 0: none */
    unsigned val;
};

/* The pristine image with the words of v, mounted; *same says whether the
** mount left every byte as it was. */
static int
mount_with(const unsigned char *pristine, const SBVAL *v, int *same)
{
    unsigned char *before;
    unsigned       i;
    int            got;

    memcpy(g_img, pristine, (size_t)g_nrec * BSZ);
    for (i = 0U; i < SBVALS && v[i].off != 0U; i++)
        f2_put32(g_img + F2_SB_AT + v[i].off, v[i].val);
    before = (unsigned char *)malloc((size_t)g_nrec * BSZ);
    memcpy(before, g_img, (size_t)g_nrec * BSZ);
    got   = try_mount();
    *same = (memcmp(before, g_img, (size_t)g_nrec * BSZ) == 0);
    free(before);
    return got;
}

static void
test_damaged_layout(const char *gz)
{
    struct layout {
        const char *name;
        int         want;
        SBVAL       v[SBVALS];
    };
    unsigned char *pristine;
    unsigned       i, sbl, cbl, ibl, dbl, fpg, frag, size, ipg, ncg, spc, room;
    int            got, same;

    printf("--- damaged group layout\n");
    free(g_img);
    g_img = NULL;
    CHECK(load_gz(gz, &g_img, &g_nrec), "image loaded");
    pristine = (unsigned char *)malloc((size_t)g_nrec * BSZ);
    memcpy(pristine, g_img, (size_t)g_nrec * BSZ);
    sbl  = f2_get32(pristine + F2_SB_AT + SB_SBLKNO);
    cbl  = f2_get32(pristine + F2_SB_AT + SB_CBLKNO);
    ibl  = f2_get32(pristine + F2_SB_AT + SB_IBLKNO);
    dbl  = f2_get32(pristine + F2_SB_AT + SB_DBLKNO);
    fpg  = f2_get32(pristine + F2_SB_AT + SB_FPG);
    frag = f2_get32(pristine + F2_SB_AT + SB_FRAG);
    ipg  = f2_get32(pristine + F2_SB_AT + SB_IPG);
    ncg  = f2_get32(pristine + F2_SB_AT + SB_NCG);
    spc  = f2_get32(pristine + F2_SB_AT + SB_SPC);
    size = f2_get32(pristine + F2_SB_AT + SB_OLD_SIZE);
    CHECK(ncg == 2U, "two groups: the second one can be shifted");
    /* how far the tables of the last group can move and stay inside it */
    room = size - fpg - dbl;
    CHECK(room % frag == 0U, "a whole number of blocks");

    {
        const struct layout t[] = {
            { "the image as made",            M_RW,      { { 0, 0 } } },
            /* parts in order, inside every group */
            { "superblock copy behind the group block", M_REFUSED,
              { { SB_SBLKNO, cbl + frag } } },
            { "superblock copy into the group block", M_REFUSED,
              { { SB_SBLKNO, cbl - 1U } } },
            { "group block in the superblock", M_REFUSED,
              { { SB_SBLKNO, 0 }, { SB_CBLKNO, 2U * frag } } },
            { "group block not on a block",   M_REFUSED, { { SB_CBLKNO, cbl + 1U } } },
            { "group block behind the inodes", M_REFUSED, { { SB_CBLKNO, ibl + frag } } },
            { "no room for the group block",  M_REFUSED, { { SB_IBLKNO, cbl } } },
            { "inode table behind the data",  M_REFUSED, { { SB_IBLKNO, dbl + frag } } },
            { "inode table into the data",    M_REFUSED, { { SB_DBLKNO, dbl - frag } } },
            { "more inodes than the table",   M_REFUSED, { { SB_IPG, ipg + 32U } } },
            { "data outside the group",       M_REFUSED, { { SB_DBLKNO, fpg } } },
            /* shifted groups */
            { "a shifted group that stays inside", M_RW,
              { { SB_CGOFFSET, room }, { SB_CGMASK, 0 } } },
            { "a shifted group that leaves it", M_REFUSED,
              { { SB_CGOFFSET, room + frag }, { SB_CGMASK, 0 } } },
            { "a shift that wraps",           M_REFUSED,
              { { SB_CGOFFSET, 0xFFFFFFFCU }, { SB_CGMASK, 0 } } },
            { "a shift that is not a block",  M_REFUSED, { { SB_CGOFFSET, 2U } } },
            /* the summary area */
            { "summaries in the superblock",  M_REFUSED, { { SB_OLD_CSADDR, 8U } } },
            { "summaries in the group block", M_REFUSED, { { SB_OLD_CSADDR, cbl } } },
            { "summaries in the inode table", M_REFUSED, { { SB_OLD_CSADDR, ibl } } },
            { "summaries end in the tables of group 0", M_REFUSED,
              { { SB_OLD_CSADDR, dbl - 1U } } },
            { "summaries in the tables of group 1", M_REFUSED,
              { { SB_OLD_CSADDR, fpg + ibl } } },
            { "summaries run into group 1",   M_REFUSED,
              { { SB_OLD_CSADDR, fpg + sbl - 1U }, { SB_CSSIZE, 2048U } } },
            { "summaries in the shifted tables", M_REFUSED,
              { { SB_CGOFFSET, 1024U }, { SB_CGMASK, 0 },
                { SB_OLD_CSADDR, fpg + 1024U + ibl } } },
            /* other values no layout can have */
            { "one group too few for the size", M_REFUSED, { { SB_NCG, 1U } } },
            { "groups smaller than the size", M_REFUSED, { { SB_FPG, fpg / 2U } } },
            { "cylinders per group",          M_REFUSED, { { SB_CPG, BSZ } } },
            { "inodes not whole blocks",      M_REFUSED, { { SB_IPG, ipg - 1U } } },
            { "group block too small",        M_REFUSED, { { SB_CGSIZE, 100U } } },
            { "indirect pointers per block",  M_REFUSED, { { SB_NINDIR, 512U } } },
            { "sectors per fragment",         M_REFUSED, { { SB_NSPF, 4U } } },
            { "a summary size that wraps",    M_REFUSED,
              { { SB_CSSIZE, 0xFFFFFFFFU } } },
            /* values the superblock holds twice that do not agree: the groups
            ** may be somewhere else, so the disk is not written */
            { "fragments per group",          M_RDONLY,  { { SB_FPG, fpg - frag } } },
            { "sectors per cylinder",         M_RDONLY,  { { SB_SPC, spc + 8U } } },
            { "fewer inodes than the table",  M_RDONLY,  { { SB_IPG, ipg - 32U } } },
            { "size not a whole block",       M_RDONLY,  { { SB_OLD_SIZE, size - 1U } } },
            /* a BDAM block number has three bytes; groups this large have no
            ** fragment map, so the disk at the limit is not written either */
            { "16777216 records",             M_RDONLY,
              { { SB_FPG, 1U << 19 }, { SB_OLD_SIZE, 128U << 19 },
                { SB_NCG, 128U }, { SB_SPC, 1U << 20 }, { SB_CSSIZE, 4096U } } },
            { "more than 16777216 records",   M_REFUSED,
              { { SB_FPG, 1U << 19 }, { SB_OLD_SIZE, 129U << 19 },
                { SB_NCG, 129U }, { SB_SPC, 1U << 20 }, { SB_CSSIZE, 4096U } } },
        };

        for (i = 0U; i < sizeof t / sizeof t[0]; i++) {
            got = mount_with(pristine, t[i].v, &same);
            if (got != t[i].want)
                printf("  %s: %d, wanted %d\n", t[i].name, got, t[i].want);
            CHECK(got == t[i].want, t[i].name);
            if (t[i].want != M_RW) {
                if (!same) printf("  %s: the image changed\n", t[i].name);
                CHECK(same, "a disk not mounted read/write stays as it was");
            }
        }
    }
    free(pristine);
}

/* Two tables of a group block share a byte: the group is not used, and its
** block stays as it was. */
static void
test_overlapping_tables(const char *gz)
{
    static const unsigned fld[4] = { CG_IUSEDOFF, CG_FREEOFF, CG_BTOTOFF, CG_BOFF };
    unsigned char *pristine, *cg;
    unsigned char  was[BSZ];
    unsigned       off[4], len[4];
    unsigned       i, j, n;
    int            k;

    printf("--- overlapping tables of a group block\n");
    CHECK(mount_rw(gz, 4U, 2U), "mounted");
    len[0] = (g_disk.f2->ipg + 7U) / 8U;
    len[1] = (g_disk.f2->fpg + 7U) / 8U;
    len[2] = 4U * g_disk.f2->cpg;
    len[3] = 2U * g_disk.f2->cpg;
    unmount_rw();
    pristine = (unsigned char *)malloc((size_t)g_nrec * BSZ);
    memcpy(pristine, g_img, (size_t)g_nrec * BSZ);
    for (i = 0U; i < 4U; i++) off[i] = f2_get32(img_cg0() + fld[i]);

    for (i = 0U; i < 4U; i++) {
        for (j = 0U; j < 4U; j++) {
            if (i == j) continue;
            /* table i starts at table j, and at the last byte of it */
            for (k = 0; k < 2; k++) {
                unsigned val = off[j] + (k ? len[j] - 1U : 0U);

                memcpy(g_img, pristine, (size_t)g_nrec * BSZ);
                cg = img_cg0();
                f2_put32(cg + fld[i], val);
                memcpy(was, cg, BSZ);
                CHECK(mount_image(4U, 2U), "mounted");
                CHECK(ufsd_f2a_alloc(&g_disk, 0U, BSZ, &n) == UFSD_RC_CORRUPT,
                      "no block from a group with overlapping tables");
                CHECK(ufsd_f2a_ialloc(&g_disk, F2_ROOT, 0, &n) == UFSD_RC_CORRUPT,
                      "no inode from a group with overlapping tables");
                unmount_rw();
                CHECK(memcmp(img_cg0(), was, BSZ) == 0, "the group block stays as it was");
            }
        }
    }

    /* a table inside the header of the group block (struct cg: 168 bytes) */
    for (i = 0U; i < 4U; i++) {
        CHECK(damaged_group(pristine, fld[i], 0U, 164U, 1) == UFSD_RC_CORRUPT,
              "a table that starts in the header is refused");
    }
    CHECK(damaged_group(pristine, 0U, SB_CPG,
                        f2_get32(pristine + F2_SB_AT + SB_CPG), 1) == UFSD_RC_OK,
          "the undamaged volume answers");
    free(pristine);
}

/* A disk with cluster maps (what makefs writes) is not written. */
/* The summary area lies 4 GiB or more into the disk: its byte address does
** not fit 32 bits, so it is found by its record (ufsd#524). */
static void
test_far_summaries(const char *gz)
{
    /* a fragment address each; the last area crosses into a second record */
    static const unsigned at[3] = { 4194312U, 4194332U, 4194315U };
    const unsigned ncg = 240U;
    unsigned char *pristine;
    unsigned char  cs[2U * 16U];
    unsigned       i, n, off, csaddr, cblkno;

    printf("--- a summary area 4 GiB into the disk\n");
    free(g_img);
    g_img = NULL;
    CHECK(load_gz(gz, &g_img, &g_nrec), "image loaded");
    pristine = (unsigned char *)malloc((size_t)g_nrec * BSZ);
    memcpy(pristine, g_img, (size_t)g_nrec * BSZ);
    csaddr = f2_get32(pristine + F2_SB_AT + SB_OLD_CSADDR);
    cblkno = f2_get32(pristine + F2_SB_AT + SB_CBLKNO);
    memcpy(cs, pristine + (size_t)csaddr * f2_get32(pristine + F2_SB_AT + SB_FSIZE),
           sizeof cs);

    for (i = 0U; i < 3U; i++) {
        memcpy(g_img, pristine, (size_t)g_nrec * BSZ);
        f2_put32(g_img + F2_SB_AT + SB_NCG, ncg);
        f2_put32(g_img + F2_SB_AT + SB_OLD_SIZE,
                 ncg * f2_get32(pristine + F2_SB_AT + SB_FPG));
        f2_put32(g_img + F2_SB_AT + SB_CSSIZE, BSZ);
        f2_put32(g_img + F2_SB_AT + SB_OLD_CSADDR, at[i]);
        /* the area where the superblock says: the two groups the image has */
        g_far_rec = at[i] >> 2;                 /* 4 fragments a record */
        off = (at[i] & 3U) * 1024U;
        memset(g_far, 0, sizeof g_far);
        memcpy(g_far + off, cs, sizeof cs);

        CHECK(mount_image(4U, 2U), "mounted");
        CHECK(g_disk.f2 != NULL && g_disk.f2->cs[0].nbfree == (int)f2_get32(cs + 4U)
              && g_disk.f2->cs[1].nffree == (int)f2_get32(cs + 28U),
              "the summaries are read from where they are");
        CHECK(ufsd_f2a_alloc(&g_disk, 0U, 1024U, &n) == UFSD_RC_OK,
              "a fragment is allocated");
        CHECK(ufsd_fs_sync(&g_disk) == UFSD_RC_OK, "sync");
        CHECK(memcmp(g_far + off, cs, 16U) != 0,
              "the summaries are written to where they are");
        CHECK(f2_get32(g_img + F2_SB_AT + SB_CBLKNO) == cblkno,
              "the superblock is not overwritten");
        CHECK(memcmp(g_img + 7U * BSZ, pristine + 7U * BSZ, BSZ) == 0,
              "the inode table is not overwritten");
        unmount_rw();
        g_far_rec = 0U;
    }
    free(pristine);
}

static void
test_clusters(void)
{
    printf("=== a disk with cluster maps\n");
    CHECK(!mount_rw("ufs1-test.img.gz", 4U, 2U),
          "it is not mounted read/write: the group cache is refused, the mount stays read-only");
    CHECK(g_disk.f2 != NULL && g_disk.f2->contig != 0U && g_disk.cg == NULL,
          "it has cluster maps and no group cache was attached");
    ufsd_f2_umount(&g_disk);
}

int
main(void)
{
    test_clusters();
    test_abend("ufs1-wtest.img.gz");
    test_damaged_groups("ufs1-wtest.img.gz");
    test_damaged_pointer("ufs1-wtest.img.gz");
    test_crossing_run("ufs1-wtest.img.gz");
    test_overlapping_tables("ufs1-wtest.img.gz");
    test_damaged_layout("ufs1-wmulti.img.gz");
    test_far_summaries("ufs1-wmulti.img.gz");
    run_all("one cylinder group", "ufs1-wtest.img.gz", "one");
    run_all("two cylinder groups", "ufs1-wmulti.img.gz", "two");
    return mbt_test_summary("TSTUFSW2");
}
