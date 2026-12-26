/* TSTUFSSZ.C - the mount reads the last record of the file system (ufsd#553)
**
** Host-only.  The disks are the images `makefs` wrote (test/host/data), in
** RAM records of 4096 bytes: one BDAM record is one block.  The format 2
** reader mounts them and ufsd_fs_size_check() runs as ufsd_disk_mount_dyn()
** calls it: after the mount, before the attach, which is what writes first.
** A data set that is too short is an image with its last record left out.
**
**   undamaged    read/write, read-only and root: accepted, one record read
**   too short    read/write refused; read-only and the root disk accepted with
**                a warning, and the next read error is still reported
**   no storage   refused, whatever was asked for
**   the limit    a file system of X'1000000' records, the most the mount
**                takes: record X'FFFFFF' is asked for, three bytes
**
** and in every case the image and the flags of the disk stay as they were.
**
** ufsd#fs.c is compiled here, so that its malloc() can be made to fail.
**
** The counters are file statics: this is a test, not an AC(1) module.
*/

#include <mbtcheck.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ufsd.h"
#include "ufsdf2.h"

static unsigned g_nomalloc;             /* malloc in ufsd#fs.c fails */

static void *
t_malloc(size_t n)
{
    return g_nomalloc ? NULL : malloc(n);
}

#define malloc(n) t_malloc(n)
#include "../../src/ufsd#fs.c"
#undef malloc

#define BSZ       4096U
#define DATA_DIR  "test/host/data/"
#define MAXMSG    16

static unsigned char *g_img;            /* the file system as makefs wrote it */
static unsigned       g_nrec;           /* records of the data set            */
static unsigned       g_reads;
static unsigned       g_writes;
static unsigned       g_last_read;
static unsigned       g_bad_rec;        /* this record cannot be read (0: -)  */
static char           g_msg[MAXMSG][128];
static unsigned       g_nmsg;
static UFSD_DISK      g_disk;

/* ============================================================
** The stand-ins
** ============================================================ */

/* A failed read sets io_error and is reported once, as src/ufsd#blk.c
** does it; only three bytes of a block number reach the access method. */
int
ufsd_blk_read(UFSD_DISK *disk, unsigned sector, void *buf)
{
    sector &= 0x00FFFFFFU;
    g_reads++;
    g_last_read = sector;
    if (sector >= g_nrec || (g_bad_rec != 0U && sector == g_bad_rec)) {
        if (!disk->io_error) {
            disk->io_error = 1;
            wtof("UFSD063E I/O ERROR ON DSN=%s BLOCK=%u (READ)",
                 disk->dsn, sector);
        }
        return UFSD_RC_IO;
    }
    memcpy(buf, g_img + (size_t)sector * BSZ, BSZ);
    return UFSD_RC_OK;
}

int
ufsd_blk_write(UFSD_DISK *disk, unsigned sector, void *buf)
{
    (void)disk; (void)sector; (void)buf;
    g_writes++;
    return UFSD_RC_IO;
}

void
wtof(const char *text, ...)
{
    va_list ap;

    if (g_nmsg >= MAXMSG) return;
    va_start(ap, text);
    vsnprintf(g_msg[g_nmsg++], sizeof g_msg[0], text, ap);
    va_end(ap);
}

void mtime64(mtime64_t *t) { memset(t, 0, sizeof *t); }

static unsigned
msgs(const char *id)
{
    unsigned i, n = 0;

    for (i = 0; i < g_nmsg; i++)
        if (strncmp(g_msg[i], id, strlen(id)) == 0) n++;
    return n;
}

/* ============================================================
** The image
** ============================================================ */
static int
load_gz(const char *name)
{
    char           cmd[256];
    FILE          *fp;
    unsigned char *buf = NULL;
    size_t         cap = 0, len = 0, n;

    free(g_img);
    g_img = NULL;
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
    g_img  = buf;
    g_nrec = (unsigned)(len / BSZ);
    return 1;
}

/* ============================================================
** The mount
** ============================================================ */

/* The disk as ufsd_disk_mount_dyn() hands it to the check: mounted, the
** read-only flag only from DISP=SHR, the mount path not stored yet. */
static int
size_check(const char *path, unsigned mode)
{
    int rc;

    memset(&g_disk, 0, sizeof g_disk);
    g_disk.blksize = BSZ;
    g_disk.flags   = UFSD_DISK_OPEN;
    if (mode == UFSD_MOUNT_RO) g_disk.flags |= UFSD_DISK_RDONLY;
    g_disk.format  = (unsigned char)UFSD_FMT_2;
    strcpy(g_disk.dsn, "TEST.DISK");
    if (ufsd_fs_mount(&g_disk) != UFSD_RC_OK) return -1;

    g_reads  = 0;
    g_writes = 0;
    g_nmsg   = 0;
    rc = ufsd_fs_size_check(&g_disk, path, mode);
    CHECK_EQ(g_writes, 0U, "nothing written");
    CHECK_EQ(g_disk.flags, UFSD_DISK_OPEN
             | (mode == UFSD_MOUNT_RO ? UFSD_DISK_RDONLY : 0U),
             "the flags of the disk are not changed");
    return rc;
}

static unsigned
records(void)
{
    return g_disk.f2->size >> g_disk.f2->fragshift;
}

static void
check_undamaged(const char *gz)
{
    static const struct { const char *path; unsigned mode; } m[3] = {
        { "/data", UFSD_MOUNT_RW }, { "/data", UFSD_MOUNT_RO },
        { "/",     UFSD_MOUNT_RW }
    };
    unsigned i;

    printf("-- undamaged: %s\n", gz);
    CHECK(load_gz(gz), "image loaded");
    for (i = 0; i < 3U; i++) {
        CHECK_EQ(size_check(m[i].path, m[i].mode), UFSD_RC_OK, "accepted");
        CHECK_EQ(g_reads, 1U, "one record read");
        CHECK_EQ(g_last_read, records() - 1U,
                 "the last one of the file system");
        CHECK_EQ(g_last_read, g_nrec - 1U, "the last one of the data set");
        CHECK_EQ(g_nmsg, 0U, "no message");
        ufsd_f2_umount(&g_disk);
    }
}

static void
check_too_short(void)
{
    UFSD_DINODE    d;
    unsigned char *before;
    char           want[96];
    unsigned       full;

    CHECK(load_gz("ufs1-wtest.img.gz"), "image loaded");
    full   = g_nrec;
    g_nrec = full - 1U;                 /* one record short */
    before = (unsigned char *)malloc((size_t)full * BSZ);
    memcpy(before, g_img, (size_t)full * BSZ);

    printf("-- one record short, read/write: refused\n");
    CHECK(size_check("/data", UFSD_MOUNT_RW) != UFSD_RC_OK, "refused");
    CHECK_EQ(g_last_read, full - 1U, "the last record was tried");
    CHECK_EQ(msgs("UFSD186E"), 1U, "one UFSD186E");
    CHECK_EQ(msgs("UFSD187W"), 0U, "no UFSD187W");
    CHECK_EQ(msgs("UFSD188E"), 0U, "no UFSD188E");
    snprintf(want, sizeof want, "UFSD186E MOUNT: TEST.DISK NOT MOUNTED, "
             "LAST BLOCK %u CANNOT BE READ", full - 1U);
    CHECK(g_nmsg > 0U && strcmp(g_msg[g_nmsg - 1U], want) == 0, "its text");
    ufsd_f2_umount(&g_disk);

    printf("-- the same, read-only: accepted with a warning\n");
    CHECK_EQ(size_check("/data", UFSD_MOUNT_RO), UFSD_RC_OK, "accepted");
    CHECK_EQ(msgs("UFSD187W"), 1U, "one UFSD187W");
    CHECK_EQ(msgs("UFSD186E"), 0U, "no UFSD186E");
    snprintf(want, sizeof want, "UFSD187W MOUNT: TEST.DISK "
             "LAST BLOCK %u CANNOT BE READ", full - 1U);
    CHECK(g_nmsg > 0U && strcmp(g_msg[g_nmsg - 1U], want) == 0, "its text");
    CHECK_EQ(g_disk.io_error, 0U, "the I/O error flag is clear again");

    g_nmsg    = 0;
    g_bad_rec = g_disk.f2->iblkno >> g_disk.f2->fragshift;
    CHECK(ufsd_fs_ino_read(&g_disk, UFSD_ROOT_INO, &d) != UFSD_RC_OK,
          "a later read fails");
    CHECK_EQ(msgs("UFSD063E"), 1U, "and is reported");
    g_bad_rec = 0;
    ufsd_f2_umount(&g_disk);

    printf("-- the same, root disk: accepted with a warning\n");
    CHECK_EQ(size_check("/", UFSD_MOUNT_RW), UFSD_RC_OK, "accepted");
    CHECK_EQ(msgs("UFSD187W"), 1U, "one UFSD187W");
    CHECK_EQ(msgs("UFSD186E"), 0U, "no UFSD186E");
    CHECK_EQ(g_disk.io_error, 0U, "the I/O error flag is clear again");
    ufsd_f2_umount(&g_disk);

    CHECK(memcmp(before, g_img, (size_t)full * BSZ) == 0,
          "the disk is byte for byte as it was");
    free(before);
    g_nrec = full;
}

static void
check_no_storage(void)
{
    static const struct { const char *path; unsigned mode; } m[3] = {
        { "/data", UFSD_MOUNT_RW }, { "/data", UFSD_MOUNT_RO },
        { "/",     UFSD_MOUNT_RW }
    };
    unsigned i;

    printf("-- no storage for the record: refused\n");
    CHECK(load_gz("ufs1-wtest.img.gz"), "image loaded");
    for (i = 0; i < 3U; i++) {
        g_nomalloc = 1;
        CHECK(size_check(m[i].path, m[i].mode) != UFSD_RC_OK, "refused");
        g_nomalloc = 0;
        CHECK_EQ(g_reads, 0U, "nothing read");
        CHECK_EQ(msgs("UFSD188E"), 1U, "one UFSD188E");
        CHECK_EQ(g_nmsg, 1U, "and no other message");
        ufsd_f2_umount(&g_disk);
    }
}

/* The superblock of a file system of 16777216 records, the case of TSTUFSW2.
** One record more and the mount itself refuses it, so the number of the last
** record never needs a fourth byte. */
static void
check_limit(void)
{
    unsigned char *sb;

    printf("-- 16777216 records: record X'FFFFFF' is asked for\n");
    CHECK(load_gz("ufs1-wmulti.img.gz"), "image loaded");
    sb = g_img + F2_SB_AT;
    f2_put32(sb + SB_FPG, 1U << 19);
    f2_put32(sb + SB_OLD_SIZE, 128U << 19);
    f2_put32(sb + SB_NCG, 128U);
    f2_put32(sb + SB_SPC, 1U << 20);
    f2_put32(sb + SB_CSSIZE, BSZ);
    CHECK(size_check("/data", UFSD_MOUNT_RW) != UFSD_RC_OK, "refused");
    CHECK_EQ(g_reads, 1U, "one record read");
    CHECK_EQ(g_last_read, 0x00FFFFFFU, "record X'FFFFFF'");
    CHECK_EQ(msgs("UFSD186E"), 1U, "one UFSD186E");
    ufsd_f2_umount(&g_disk);
}

int
main(void)
{
    check_undamaged("ufs1-test.img.gz");
    check_undamaged("ufs1-wtest.img.gz");
    check_undamaged("ufs1-wmulti.img.gz");
    check_too_short();
    check_no_storage();
    check_limit();
    return mbt_test_summary("TSTUFSSZ");
}
