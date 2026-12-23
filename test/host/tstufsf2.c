/* TSTUFSF2.C - reading a format 2 (4.4BSD UFS1) disk (plan-2.0 step B, ufsd#233)
**
** Host-only.  The disk is an image `makefs` wrote, big-endian, 4096-byte blocks
** and 1024-byte fragments, loaded unchanged into RAM records of 4096 bytes: one
** BDAM record is one block.  test/host/data/mkufs1img.sh makes the tree and the
** images; ufs1-test.manifest lists what the tree holds, one object a line.
** Two images are read, one cylinder group (8 MB) and two (40 MB; the inodes of
** the tree spill into the second).  Nothing is below the file layer but the RAM
** block device, which counts a write as a failure of the test: format 2 is read
** only.
**
**   layer     the storage layer (ufsdfs.h) on its own: mount, inode, directory
**             listing and lookup, block map and data, symbolic links, totals;
**             the tree of the manifest and no more, every file's CRC-32, mode,
**             size, owner and time as the manifest and makefs say
**   libufs    the same through libufs and the request code: the listing of
**             every directory, stat, the read of every file and link
**   refusal   a superblock UFSD must not take; a damaged directory chunk;
**             every write
**   block map the double and the triple indirect block, which the images do
**             not need (the image holds no file that large), on records the
**             test writes
**
** The counters are file statics: this is a test, not an AC(1) module.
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
#define BSZ       4096U

#include "ufsrig.h"

#define DATA_DIR  "test/host/data/"
#define MAXOBJ    400U

static unsigned char *g_img;
static unsigned       g_nrec;
static unsigned       g_writes;
static unsigned       g_reads;
static UFSD_DISK      g_disk;

/* ============================================================
** The block device
** ============================================================ */
int
ufsd_blk_read(UFSD_DISK *disk, unsigned sector, void *buf)
{
    (void)disk;
    g_reads++;
    if (sector >= g_nrec) return UFSD_RC_IO;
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

void wtof(const char *text, ...) { (void)text; }

/* ============================================================
** The images and the manifest
** ============================================================ */
typedef struct obj {
    char     type;              /* 'd', 'f', 'l'                  */
    unsigned mode;
    unsigned size;              /* a link: the length of its target */
    unsigned crc;
    unsigned seen;
    char     path[300];
} OBJ;

static OBJ      g_obj[MAXOBJ];
static unsigned g_nobj;

/* Reads the whole of a gzip file through gzip(1); 0 when it cannot. */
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

static int
load_manifest(void)
{
    char  line[400];
    FILE *fp = fopen(DATA_DIR "ufs1-test.manifest", "r");
    char  ty;
    unsigned mode, uid, gid, size, crc;
    char  path[300];

    if (!fp) return 0;
    g_nobj = 0;
    while (fgets(line, sizeof line, fp) && g_nobj < MAXOBJ) {
        if (sscanf(line, "%c %o %u %u %u %x %299s",
                   &ty, &mode, &uid, &gid, &size, &crc, path) != 7)
            continue;
        g_obj[g_nobj].type = ty;
        g_obj[g_nobj].mode = mode;
        g_obj[g_nobj].size = size;
        g_obj[g_nobj].crc  = crc;
        g_obj[g_nobj].seen = 0;
        strcpy(g_obj[g_nobj].path, path);
        g_nobj++;
    }
    fclose(fp);
    return g_nobj > 0;
}

static unsigned
count_type(char type)
{
    unsigned i, n = 0;

    for (i = 0; i < g_nobj; i++)
        if (g_obj[i].type == type) n++;
    return n;
}

static OBJ *
find_obj(const char *path)
{
    unsigned i;

    for (i = 0; i < g_nobj; i++)
        if (strcmp(g_obj[i].path, path) == 0) return &g_obj[i];
    return NULL;
}

static unsigned
crc_update(unsigned crc, const unsigned char *p, size_t n)
{
    size_t   i;
    unsigned k;

    crc = ~crc;
    for (i = 0; i < n; i++) {
        crc ^= p[i];
        for (k = 0; k < 8U; k++)
            crc = (crc >> 1) ^ (0xEDB88320U & (0U - (crc & 1U)));
    }
    return ~crc;
}

/* Mounts the image in g_img as a format 2 disk. */
static int
mount_image(void)
{
    memset(&g_disk, 0, sizeof g_disk);
    g_disk.blksize    = BSZ;
    g_disk.flags      = UFSD_DISK_OPEN | UFSD_DISK_RDONLY;
    g_disk.format     = (unsigned char)UFSD_FMT_2;
    g_disk.mount_mode = UFSD_MOUNT_RO;
    strcpy(g_disk.mountpath, "/");
    return ufsd_fs_mount(&g_disk);
}

static void
unmount_image(void)
{
    ufsd_f2_umount(&g_disk);
}

/* ============================================================
** layer: the tree
** ============================================================ */
static unsigned g_bad;          /* what went wrong, in this walk */
static unsigned g_files;
static unsigned g_dirs;
static unsigned g_links;
static unsigned g_maxino;

static void
bad(const char *what, const char *path)
{
    g_bad++;
    printf("  %s: %s\n", what, path);
}

/* The CRC-32 of the file by the block map and the data blocks, and the
** number of bytes found. */
static int
file_crc(UFSD_DISK *d, const UFSD_DINODE *dino, unsigned *crc, unsigned *got)
{
    UFSD_BMWALK    w;
    unsigned char *blk = (unsigned char *)malloc(BSZ);
    unsigned       pos = 0, lbn = 0, phys, n;
    int            rc = UFSD_RC_OK;

    *crc = 0;
    ufsd_fs_bmap_init(&w, d, dino);
    while (pos < dino->filesize) {
        rc = ufsd_fs_bmap_get(&w, lbn, &phys);
        if (rc != UFSD_RC_OK || phys == 0) { rc = UFSD_RC_IO; break; }
        rc = ufsd_fs_data_read(d, phys, blk);
        if (rc != UFSD_RC_OK) break;
        n = dino->filesize - pos;
        if (n > BSZ) n = BSZ;
        *crc = crc_update(*crc, blk, n);
        pos += n;
        lbn++;
    }
    ufsd_fs_bmap_end(&w);
    free(blk);
    *got = pos;
    return rc;
}

static void
check_inode(UFSD_DISK *d, unsigned ino, const OBJ *o, const char *path)
{
    UFSD_DINODE dino;
    unsigned    crc, got;
    char        tgt[300];
    unsigned    len;
    int         rc;

    rc = ufsd_fs_ino_read(d, ino, &dino);
    if (rc != UFSD_RC_OK) { bad("inode unreadable", path); return; }

    if (ino > g_maxino) g_maxino = ino;

    if ((dino.mode & 07777U) != o->mode) bad("mode", path);
    if (strcmp(dino.owner, "1000") != 0 || strcmp(dino.group, "100") != 0)
        bad("owner or group", path);
    if (dino.mtime.v1.seconds != 1700000000U
        || dino.mtime.v1.useconds >= 1000000U) bad("mtime", path);
    if (o->type == 'd') {
        if ((dino.mode & UFSD_IFMT) != UFSD_IFDIR) bad("not a directory", path);
        g_dirs++;
    } else if (o->type == 'l') {
        if ((dino.mode & UFSD_IFMT) != UFSD_IFLNK) bad("not a link", path);
        if (dino.filesize != o->size) bad("link size", path);
        rc = ufsd_fs_link_read(d, &dino, tgt, sizeof tgt, &len);
        if (rc != UFSD_RC_OK || len != o->size
            || crc_update(0, (unsigned char *)tgt, len) != o->crc)
            bad("link target", path);
        g_links++;
    } else {
        if ((dino.mode & UFSD_IFMT) != UFSD_IFREG) bad("not a file", path);
        if (dino.filesize != o->size) bad("size", path);
        if (dino.nlink != 1) bad("nlink", path);
        rc = file_crc(d, &dino, &crc, &got);
        if (rc != UFSD_RC_OK || got != o->size || crc != o->crc)
            bad("data", path);
        g_files++;
    }
}

/* Every entry of the directory ino, recursively, against the manifest. */
static void
walk(UFSD_DISK *d, unsigned ino, const char *prefix, unsigned depth)
{
    UFSD_DINODE  dino;
    UFSD_DIRITEM item;
    unsigned     pos = 0;
    unsigned     found;
    char         path[600];
    OBJ         *o;
    int          rc;

    if (ufsd_fs_ino_read(d, ino, &dino) != UFSD_RC_OK) {
        bad("directory unreadable", prefix);
        return;
    }
    while ((rc = ufsd_fs_dir_next(d, &dino, &pos, &item)) == UFSD_RC_OK) {
        if (strcmp(item.name, ".") == 0 || strcmp(item.name, "..") == 0)
            continue;
        if (strlen(prefix) + strlen(item.name) + 2U > sizeof path) {
            bad("path too long", item.name);
            continue;
        }
        strcpy(path, prefix);
        if (prefix[0]) strcat(path, "/");
        strcat(path, item.name);

        o = find_obj(path);
        if (!o) { bad("not in the manifest", path); continue; }
        o->seen++;

        found = ufsd_fs_dir_lookup(d, ino, item.name);
        if (found != item.ino) bad("lookup disagrees with the listing", path);

        check_inode(d, item.ino, o, path);
        if (o->type == 'd' && depth < 6U) walk(d, item.ino, path, depth + 1U);
    }
    if (rc != UFSD_FS_END) bad("listing ended with an error", prefix);
}

static void
test_tree(const char *what, const char *gz)
{
    unsigned i, missing = 0, dup = 0;
    UFSD_FSSTAT st;
    UFSD_DINODE root;

    printf("--- layer: the tree of %s\n", what);
    CHECK(load_gz(gz, &g_img, &g_nrec), "the image loads");
    CHECK(mount_image() == UFSD_RC_OK, "the superblock mounts");
    CHECK(g_disk.f2 != NULL && g_disk.f2->frag == 4U && g_disk.f2->fsize == 1024U,
          "4096-byte blocks of four 1024-byte fragments");

    g_bad = g_files = g_dirs = g_links = g_maxino = 0;
    for (i = 0; i < g_nobj; i++) g_obj[i].seen = 0;
    CHECK(ufsd_fs_ino_read(&g_disk, UFSD_ROOT_INO, &root) == UFSD_RC_OK
          && (root.mode & UFSD_IFMT) == UFSD_IFDIR, "inode 2 is a directory");
    walk(&g_disk, UFSD_ROOT_INO, "", 0);
    for (i = 0; i < g_nobj; i++) {
        if (g_obj[i].seen == 0) { missing++; printf("  missing: %s\n", g_obj[i].path); }
        if (g_obj[i].seen > 1) dup++;
    }
    CHECK(g_bad == 0, "every object has the mode, owner, time, size and bytes the host sees");
    CHECK(missing == 0 && dup == 0, "the listing is the manifest, each object once");
    CHECK(g_files == count_type('f') && g_dirs == count_type('d')
          && g_links == count_type('l') && g_links == 2U,
          "as many files, directories and links as the manifest has: two links, one in the inode and one in a block");
    printf("  %u files, %u directories, %u links, highest inode %u\n",
           g_files, g_dirs, g_links, g_maxino);

    ufsd_fs_stat(&g_disk, &st);
    CHECK(st.bsize == BSZ && st.blocks > 0 && st.bfree > 0 && st.bfree < st.blocks
          && st.inodes > g_maxino && st.ifree > 0 && st.ifree < st.inodes,
          "STATFS numbers are those of a part-used disk");

    CHECK(g_writes == 0, "nothing was written");
    unmount_image();
    free(g_img);
    g_img = NULL;
}

/* ============================================================
** layer: names of 255 characters, absent names, wrong types
** ============================================================ */
static void
test_names(void)
{
    UFSD_DISK  *d = &g_disk;
    UFSD_DINODE dino;
    unsigned    longdir, ino, sub;
    char        a255[256], b200[201], over[257];

    printf("--- layer: names\n");
    CHECK(load_gz("ufs1-test.img.gz", &g_img, &g_nrec) && mount_image() == UFSD_RC_OK,
          "mounted again");
    memset(a255, 'a', 255); a255[255] = '\0';
    memset(b200, 'b', 200); b200[200] = '\0';
    memset(over, 'a', 256); over[256] = '\0';

    longdir = ufsd_fs_dir_lookup(d, UFSD_ROOT_INO, "long");
    CHECK(longdir != 0, "long is found");
    ino = ufsd_fs_dir_lookup(d, longdir, a255);
    CHECK(ino != 0 && ufsd_fs_ino_read(d, ino, &dino) == UFSD_RC_OK
          && dino.filesize == 23U, "a name of 255 characters is found, with its data");
    sub = ufsd_fs_dir_lookup(d, longdir, b200);
    CHECK(sub != 0, "a name of 200 characters is found");
    CHECK(ufsd_fs_dir_lookup(d, sub, "x") != 0, "and what is in it");
    CHECK(ufsd_fs_dir_lookup(d, longdir, over) == 0, "a name of 256 characters is not");
    a255[254] = 'b';
    CHECK(ufsd_fs_dir_lookup(d, longdir, a255) == 0, "one character different is not");
    CHECK(ufsd_fs_dir_lookup(d, UFSD_ROOT_INO, "hello.tx") == 0
          && ufsd_fs_dir_lookup(d, UFSD_ROOT_INO, "hello.txtx") == 0
          && ufsd_fs_dir_lookup(d, UFSD_ROOT_INO, "") == 0,
          "a prefix, an extension and an empty name are not found");
    CHECK(ufsd_fs_dir_lookup(d, ufsd_fs_dir_lookup(d, UFSD_ROOT_INO, "hello.txt"),
                             "x") == 0, "nothing is found in a file");
    CHECK(ufsd_fs_name_max(d) == 255U, "the longest name of this disk is 255");
    CHECK(ufsd_fs_dir_isempty(d, ufsd_fs_dir_lookup(d, UFSD_ROOT_INO, "empty")) == 1
          && ufsd_fs_dir_isempty(d, UFSD_ROOT_INO) == 0, "empty and not empty");
    CHECK(ufsd_fs_dir_lookup(d, ufsd_fs_dir_lookup(d, UFSD_ROOT_INO, "many"),
                             "entry-299-xxxxxxxxxx") != 0, "the last of 300 entries, in the second block");

    CHECK(ufsd_fs_ino_read(d, 0, &dino) != UFSD_RC_OK
          && ufsd_fs_ino_read(d, 1000000, &dino) != UFSD_RC_OK,
          "inode 0 and an inode past the end are errors");
    unmount_image();
    free(g_img);
    g_img = NULL;
}

/* ============================================================
** layer: a disk that is mounted read-only refuses every write
**
** A format 2 disk is writable (TSTUFSF2W); one mounted read-only, with no
** block buffer and no group cache, answers an error to each write of the
** layer and nothing reaches the block device.
** ============================================================ */
static void
test_readonly(void)
{
    UFSD_DISK  *d = &g_disk;
    UFSD_DINODE dino;
    unsigned    ino = 0, blk = 0, cursor = 0, n = 0, cand[4];
    int         sync = 0;

    printf("--- layer: no write on a read-only mount\n");
    CHECK(load_gz("ufs1-test.img.gz", &g_img, &g_nrec) && mount_image() == UFSD_RC_OK,
          "mounted");
    d->flags |= UFSD_DISK_RDONLY;
    memset(&dino, 0, sizeof dino);
    dino.mode = 0100644U;
    CHECK(ufsd_fs_ino_write(d, UFSD_ROOT_INO, &dino) != UFSD_RC_OK, "ino_write");
    CHECK(ufsd_fs_ino_alloc(d, UFSD_ROOT_INO, 0, &ino) != UFSD_RC_OK, "ino_alloc");
    CHECK(ufsd_fs_blk_alloc(d, &blk) != UFSD_RC_OK, "blk_alloc");
    CHECK(ufsd_fs_data_write(d, 0, g_img) != UFSD_RC_OK, "data_write");
    CHECK(ufsd_fs_dir_add(d, UFSD_ROOT_INO, "n", 3) != UFSD_RC_OK, "dir_add");
    CHECK(ufsd_fs_dir_remove(d, UFSD_ROOT_INO, "hello.txt") != UFSD_RC_OK, "dir_remove");
    CHECK(ufsd_fs_dir_make(d, 3, 2, &dino) != UFSD_RC_OK, "dir_make");
    CHECK(ufsd_fs_dir_reparent(d, UFSD_ROOT_INO, 2) != UFSD_RC_OK, "dir_reparent");
    {
        char target[80];

        memset(target, 'x', sizeof target);
        CHECK(ufsd_fs_link_make(d, target, sizeof target, &dino) != UFSD_RC_OK,
              "link_make, a target of 80 bytes (one of 59 or less is in the inode)");
    }
    CHECK(ufsd_fs_bmap_alloc_at(d, &dino, 0, &blk, &sync) != UFSD_RC_OK, "bmap_alloc_at");
    CHECK(ufsd_fs_rebuild(d) == UFSD_RC_ROFS, "rebuild");
    CHECK(ufsd_fs_sync(d) == UFSD_RC_OK && ufsd_fs_mount_check(d) == UFSD_RC_OK,
          "sync and mount check have nothing to do");
    CHECK(ufsd_fs_orphans(d, &cursor, cand, 4, &n) == UFSD_RC_OK
          && n == 0 && cursor == UFSD_FS_SCAN_END, "no orphans");
    CHECK(g_writes == 0, "and nothing reached the block device");
    unmount_image();
    free(g_img);
    g_img = NULL;
}

/* ============================================================
** layer: what a mount refuses
** ============================================================ */
static void
put32(unsigned char *p, unsigned v)
{
    p[0] = (unsigned char)(v >> 24); p[1] = (unsigned char)(v >> 16);
    p[2] = (unsigned char)(v >> 8);  p[3] = (unsigned char)v;
}

static void
test_refusals(void)
{
    unsigned char *sb;
    unsigned       i;
    static const struct { unsigned off; unsigned val; const char *what; } cases[] = {
        { 1372, 0x00011955U, "a wrong magic number" },
        { 1324, 1U,          "inodes of the old form (16-bit owner ids)" },
        { 48,   8192U,       "a block size that is not the record size" },
        { 52,   0U,          "a fragment size of 0" },
        { 56,   8U,          "fragments per block that do not add up" },
        { 44,   0U,          "no cylinder group" },
        { 184,  0U,          "no inode per group" },
        { 188,  0U,          "no fragment per group" },
        { 16,   0U,          "no inode area" },
        { 120,  16U,         "a wrong number of inodes per block" },
        { 16,   3U,          "an inode area that does not start on a block" },
        { 188,  1001U,       "a group that does not hold whole blocks" },
    };

    printf("--- layer: a mount refuses\n");
    CHECK(load_gz("ufs1-test.img.gz", &g_img, &g_nrec), "the image loads");
    sb = g_img + 8192U;
    for (i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        unsigned char save[4];
        int           rc;

        memcpy(save, sb + cases[i].off, 4);
        put32(sb + cases[i].off, cases[i].val);
        rc = mount_image();
        CHECK(rc == UFSD_RC_INVALID && g_disk.f2 == NULL, cases[i].what);
        memcpy(sb + cases[i].off, save, 4);
    }
    CHECK(mount_image() == UFSD_RC_OK, "restored, it mounts");
    unmount_image();

    /* A fragment size times the fragment count that wraps in 32 bits to the
    ** block size, and more fragments per block than UFS1 has. */
    {
        unsigned char save[8];
        int           rc;

        memcpy(save, sb + 52, 8);
        put32(sb + 52, 0x80000800U);
        put32(sb + 56, 2U);
        rc = mount_image();
        CHECK(rc == UFSD_RC_INVALID && g_disk.f2 == NULL,
              "a fragment size that makes the product wrap");
        put32(sb + 52, 256U);
        put32(sb + 56, 16U);
        rc = mount_image();
        CHECK(rc == UFSD_RC_INVALID && g_disk.f2 == NULL,
              "16 fragments per block");
        put32(sb + 52, 1365U);
        put32(sb + 56, 3U);
        rc = mount_image();
        CHECK(rc == UFSD_RC_INVALID && g_disk.f2 == NULL,
              "3 fragments per block");
        memcpy(sb + 52, save, 8);
    }
    CHECK(mount_image() == UFSD_RC_OK, "restored again, it mounts");
    unmount_image();

    /* A group offset that is not a whole block moves the inode table by a
    ** fragment; the last inode of a block then lies past the block, and it
    ** is an error, not a read of what follows the buffer. */
    {
        unsigned char save[8];
        UFSD_DINODE   dino;
        unsigned      ipg;

        memcpy(save, sb + 24, 8);
        ipg = ((unsigned)sb[184] << 24) | ((unsigned)sb[185] << 16)
              | ((unsigned)sb[186] << 8) | sb[187];
        put32(sb + 24, 1U);
        put32(sb + 28, 0U);
        CHECK(mount_image() == UFSD_RC_OK, "a group offset of 1 fragment mounts");
        CHECK(ufsd_fs_ino_read(&g_disk, ipg + 31U, &dino) == UFSD_RC_IO,
              "the last inode of a block that is moved past it is an I/O error");
        unmount_image();
        memcpy(sb + 24, save, 8);
    }

    g_nrec = 2;                        /* the superblock is not there */
    CHECK(mount_image() != UFSD_RC_OK && g_disk.f2 == NULL,
          "a data set too short for the superblock");
    g_nrec = 2048;
    memset(&g_disk, 0, sizeof g_disk);
    g_disk.blksize = 2048;             /* the least UFS1 allows is 4096 */
    g_disk.format  = (unsigned char)UFSD_FMT_2;
    CHECK(ufsd_fs_mount(&g_disk) == UFSD_RC_INVALID, "a record size of 2048");
    g_disk.blksize = 6000;
    CHECK(ufsd_fs_mount(&g_disk) == UFSD_RC_INVALID, "a record size that is not a power of 2");
    free(g_img);
    g_img = NULL;
}

/* ============================================================
** layer: a damaged directory
** ============================================================ */
static void
test_damage(void)
{
    UFSD_DISK   *d = &g_disk;
    UFSD_DINODE  dino;
    UFSD_DIRITEM item;
    unsigned     pos, n, many, phys;
    unsigned char *blk;
    unsigned     nrec;
    int          rc;

    printf("--- layer: a damaged directory\n");
    CHECK(load_gz("ufs1-test.img.gz", &g_img, &g_nrec) && mount_image() == UFSD_RC_OK,
          "mounted");
    many = ufsd_fs_dir_lookup(d, UFSD_ROOT_INO, "many");
    CHECK(ufsd_fs_ino_read(d, many, &dino) == UFSD_RC_OK, "many is readable");
    {
        UFSD_BMWALK w;

        ufsd_fs_bmap_init(&w, d, &dino);
        CHECK(ufsd_fs_bmap_get(&w, 0, &phys) == UFSD_RC_OK && phys != 0, "its first block");
        ufsd_fs_bmap_end(&w);
    }
    pos = 0; n = 0;
    while (ufsd_fs_dir_next(d, &dino, &pos, &item) == UFSD_RC_OK) n++;
    CHECK(n == 302U, "302 entries: 300 files, . and ..");

    /* An entry is returned with its name NUL-padded to the end of the field:
    ** what the item held before is not in the answer. */
    {
        unsigned k, stale = 0, seen = 0;

        pos = 0;
        for (;;) {
            memset(&item, 0xAA, sizeof item);
            if (ufsd_fs_dir_next(d, &dino, &pos, &item) != UFSD_RC_OK) break;
            seen++;
            for (k = (unsigned)strlen(item.name); k < sizeof item.name; k++)
                if (item.name[k] != '\0') stale++;
        }
        CHECK(seen == 302U && stale == 0U,
              "the bytes of a name field after the NUL are zero");
    }

    /* A name with a '/' or a NUL in it is skipped like a damaged entry: the
    ** first entry of the third chunk is "entry-..." of the same length. */
    blk = g_img + (size_t)(phys / 4U) * BSZ + (phys % 4U) * 1024U;
    {
        unsigned char *e = blk + 2 * 512;
        unsigned       want = 0, lost;
        unsigned char  keep = e[8 + 1];

        pos = 0; n = 0;
        while (ufsd_fs_dir_next(d, &dino, &pos, &item) == UFSD_RC_OK) n++;
        want = n;
        e[8 + 1] = '/';
        pos = 0; n = 0;
        while (ufsd_fs_dir_next(d, &dino, &pos, &item) == UFSD_RC_OK) {
            n++;
            if (strchr(item.name, '/') != NULL) n += 1000U;
        }
        lost = want - n;
        CHECK(n < want && n < 1000U && lost == 1U, "a name with a '/' is not listed");
        e[8 + 1] = '\0';
        pos = 0; n = 0;
        while (ufsd_fs_dir_next(d, &dino, &pos, &item) == UFSD_RC_OK) n++;
        CHECK(n == want - 1U, "nor is a name with a NUL");
        e[8 + 1] = keep;
    }

    /* A record length of 0 in the third chunk of the first block: that chunk
    ** is lost, the others are not, and the walk ends. */
    blk = g_img + (size_t)(phys / 4U) * BSZ + (phys % 4U) * 1024U;
    blk[2 * 512 + 4] = 0; blk[2 * 512 + 5] = 0;
    pos = 0; n = 0;
    while (ufsd_fs_dir_next(d, &dino, &pos, &item) == UFSD_RC_OK) n++;
    CHECK(n > 200U && n < 302U, "a record length of 0 loses its chunk, not the directory");

    /* A record length that runs over the end of the chunk. */
    blk[2 * 512 + 4] = 0x10; blk[2 * 512 + 5] = 0x00;
    pos = 0; n = 0;
    while (ufsd_fs_dir_next(d, &dino, &pos, &item) == UFSD_RC_OK) n++;
    CHECK(n > 200U && n < 302U, "so does a record length past the chunk");

    /* A name length past the record. */
    blk[2 * 512 + 4] = 0x00; blk[2 * 512 + 5] = 0x10; blk[2 * 512 + 7] = 0xFF;
    pos = 0; n = 0;
    while (ufsd_fs_dir_next(d, &dino, &pos, &item) == UFSD_RC_OK) n++;
    CHECK(n > 200U && n < 302U, "and a name length past the record");

    /* The first block is not readable: that is an error, not a short list. */
    nrec = g_nrec;
    g_nrec = phys / 4U;
    pos = 0; n = 0;
    while ((rc = ufsd_fs_dir_next(d, &dino, &pos, &item)) == UFSD_RC_OK) n++;
    CHECK(rc == UFSD_RC_IO && n == 0U, "a block that cannot be read is an I/O error");
    CHECK(ufsd_fs_dir_lookup(d, many, "no-such-name") == 0U,
          "and a lookup in it finds nothing");
    g_nrec = nrec;

    /* A directory of the largest size, with no block at all: it is all hole,
    ** and the walk must end. */
    memset(&dino, 0, sizeof dino);
    dino.mode     = UFSD_IFDIR | 0755U;
    dino.filesize = 0xFFFFFFFFU;
    pos = 0;
    CHECK(ufsd_fs_dir_next(d, &dino, &pos, &item) == UFSD_RC_IO,
          "a directory of 4 GiB is refused, not walked");
    dino.filesize = 16U * 1024U * 1024U;
    pos = 0;
    CHECK(ufsd_fs_dir_next(d, &dino, &pos, &item) == UFSD_FS_END,
          "a directory of 16 MiB that is all hole ends the walk");
    dino.filesize = 16U * 1024U * 1024U + 1U;
    pos = 0;
    CHECK(ufsd_fs_dir_next(d, &dino, &pos, &item) == UFSD_RC_IO,
          "one byte more is refused");
    unmount_image();
    free(g_img);
    g_img = NULL;
}

/* ============================================================
** layer: the block map past what the images need
**
** Records are written after the image: a double indirect block that points to
** single indirect blocks, and a triple indirect block over those.  The
** block numbers are made up; bmap_get must follow them and read nothing else.
** ============================================================ */
static void
test_bmap(void)
{
    enum { N = BSZ / 4U };
    UFSD_DINODE dino;
    UFSD_BMWALK w;
    unsigned    r_ind, r_dbl, r_tri, r_s1, r_d1, r_s2, phys;
    unsigned char *base;

    printf("--- layer: block map\n");
    CHECK(load_gz("ufs1-test.img.gz", &g_img, &g_nrec), "the image loads");
    g_img = (unsigned char *)realloc(g_img, (size_t)(g_nrec + 16U) * BSZ);
    memset(g_img + (size_t)g_nrec * BSZ, 0, 16U * BSZ);
    CHECK(mount_image() == UFSD_RC_OK, "mounted");

    r_ind = g_nrec;     r_dbl = g_nrec + 1; r_tri = g_nrec + 2;
    r_s1  = g_nrec + 3; r_d1  = g_nrec + 4; r_s2  = g_nrec + 5;
    g_nrec += 16;
    base = g_img;

    memset(&dino, 0, sizeof dino);
    dino.filesize = 0x7FFFFFFFU;
    dino.addr[0]  = 100U;  dino.addr[11] = 4444U;
    dino.addr[12] = r_ind * 4U;  dino.addr[13] = r_dbl * 4U;  dino.addr[14] = r_tri * 4U;
    /* single indirect block: entry 0 = 5000, entry 1023 = 6000 */
    put32(base + (size_t)r_ind * BSZ + 0, 5000U);
    put32(base + (size_t)r_ind * BSZ + 4U * (N - 1U), 6000U);
    /* double indirect block: entry 0 = single block r_s1 (entry 7 = 7000),
    ** entry 2 is a hole */
    put32(base + (size_t)r_dbl * BSZ + 0, r_s1 * 4U);
    put32(base + (size_t)r_s1 * BSZ + 4U * 7U, 7000U);
    /* triple: entry 1 = double block r_d1, its entry 3 = single block r_s2,
    ** whose entry 9 = 9000 */
    put32(base + (size_t)r_tri * BSZ + 4U, r_d1 * 4U);
    put32(base + (size_t)r_d1 * BSZ + 4U * 3U, r_s2 * 4U);
    put32(base + (size_t)r_s2 * BSZ + 4U * 9U, 9000U);

    ufsd_fs_bmap_init(&w, &g_disk, &dino);
    CHECK(ufsd_fs_bmap_get(&w, 0, &phys) == UFSD_RC_OK && phys == 100U, "direct 0");
    CHECK(ufsd_fs_bmap_get(&w, 11, &phys) == UFSD_RC_OK && phys == 4444U, "direct 11");
    CHECK(ufsd_fs_bmap_get(&w, 12, &phys) == UFSD_RC_OK && phys == 5000U, "single, first");
    CHECK(ufsd_fs_bmap_get(&w, 12 + N - 1, &phys) == UFSD_RC_OK && phys == 6000U,
          "single, last");
    CHECK(ufsd_fs_bmap_get(&w, 12 + N + 7, &phys) == UFSD_RC_OK && phys == 7000U,
          "double, entry 0/7");
    CHECK(ufsd_fs_bmap_get(&w, 12 + N + 1, &phys) == UFSD_RC_OK && phys == 0U,
          "double, a hole in the single block");
    CHECK(ufsd_fs_bmap_get(&w, 12 + N + 2U * N + 5U, &phys) == UFSD_RC_OK && phys == 0U,
          "double, a hole in the double block");
    CHECK(ufsd_fs_bmap_get(&w, 12U + N + (unsigned)N * N + 1U * N * N + 3U * N + 9U,
                           &phys) == UFSD_RC_OK && phys == 9000U,
          "triple, entry 1/3/9");
    CHECK(ufsd_fs_bmap_get(&w, 12U + N + (unsigned)N * N + 5U, &phys) == UFSD_RC_OK
          && phys == 0U, "triple, a hole in the triple block");
    ufsd_fs_bmap_end(&w);

    /* One lookup without a walk (FTRUNCATE reads the end block with it): the
    ** same answers through the format 2 walk. */
    CHECK(ufsd_fs_bmap_resolve(&g_disk, &dino, 11, &phys) == UFSD_RC_OK && phys == 4444U,
          "resolve: direct 11");
    CHECK(ufsd_fs_bmap_resolve(&g_disk, &dino, 12 + N - 1, &phys) == UFSD_RC_OK
          && phys == 6000U, "resolve: single, last");
    CHECK(ufsd_fs_bmap_resolve(&g_disk, &dino, 12 + N + 7, &phys) == UFSD_RC_OK
          && phys == 7000U, "resolve: double");
    CHECK(ufsd_fs_bmap_resolve(&g_disk, &dino,
                               12U + N + (unsigned)N * N + 1U * N * N + 3U * N + 9U,
                               &phys) == UFSD_RC_OK && phys == 9000U,
          "resolve: triple");
    CHECK(ufsd_fs_bmap_resolve(&g_disk, &dino, 12 + N + 1, &phys) == UFSD_RC_OK
          && phys == 0U, "resolve: a hole");
    CHECK(ufsd_fs_bmap_max_blocks(&g_disk) == 12U + N + (unsigned)N * N + (unsigned)N * N * N,
          "max_blocks: direct, single, double and triple");

    /* An unreadable indirect block is an error, not a hole. */
    dino.addr[12] = (g_nrec + 100U) * 4U;
    ufsd_fs_bmap_init(&w, &g_disk, &dino);
    CHECK(ufsd_fs_bmap_get(&w, 13, &phys) == UFSD_RC_IO && phys == 0U,
          "an indirect block that cannot be read");
    ufsd_fs_bmap_end(&w);

    /* The data at a fragment address inside a block: moved to the front. */
    memset(g_img + (size_t)r_s2 * BSZ, 0xAB, BSZ);
    memset(g_img + (size_t)r_s2 * BSZ + 2048U, 0xCD, 1024U);
    {
        unsigned char buf[BSZ];

        CHECK(ufsd_fs_data_read(&g_disk, r_s2 * 4U + 2U, buf) == UFSD_RC_OK
              && buf[0] == 0xCD && buf[1023] == 0xCD && buf[1024] == 0xAB
              && buf[2047] == 0xAB && buf[BSZ - 1U] == 0x00 && buf[BSZ - 2048U] == 0x00,
              "the data of fragment 2 of a block starts the buffer; the rest is zero");
        CHECK(ufsd_fs_data_read(&g_disk, 0, buf) != UFSD_RC_OK, "fragment 0 is not data");
    }
    unmount_image();
    free(g_img);
    g_img = NULL;
}

/* ============================================================
** libufs: the same through the request code
** ============================================================ */
static unsigned g_lbad;
static unsigned g_lfiles;
static unsigned g_ldirs;
static unsigned g_llinks;

static void
lbad(const char *what, const char *path)
{
    g_lbad++;
    printf("  %s: %s\n", what, path);
}

static void
attr_of(unsigned mode, char type, char *attr)
{
    const char *perms = "rwxrwxrwx";
    int         k;

    attr[0] = (type == 'd') ? 'd' : (type == 'l') ? 'l' : '-';
    for (k = 0; k < 9; k++)
        attr[1 + k] = (mode & (1U << (8 - k))) ? perms[k] : '-';
    attr[10] = '\0';
}

/* Every directory entry through libufs.  Names are used relative to the
** directory: a path of 255 characters is the most a request carries, and
** "/long/" and a name of 255 characters is more. */
static void
lwalk(UFS *ufs, const char *dirpath, unsigned depth)
{
    UFSDDESC  *dd;
    UFSDLIST  *e;
    UFSDLIST   st;
    char       path[600];
    char       name[UFS_FNAME_MAX + 1];
    char       attr[11];
    char       buf[300];
    OBJ       *o;
    UFSFILE   *fp;
    unsigned char *data;
    unsigned   crc, got;

    dd = ufs_diropen(ufs, dirpath[0] ? dirpath : "/", NULL);
    if (!dd) { lbad("diropen", dirpath); return; }
    if (ufs_chgdir(ufs, dirpath[0] ? dirpath : "/") != UFSD_RC_OK) {
        lbad("chgdir", dirpath);
        ufs_dirclose(&dd);
        return;
    }
    while ((e = ufs_dirread(dd)) != NULL) {
        if (strcmp(e->name, ".") == 0 || strcmp(e->name, "..") == 0) continue;
        strcpy(name, e->name);
        if (strlen(dirpath) + strlen(name) + 2U > sizeof path) {
            lbad("path too long", name);
            continue;
        }
        snprintf(path, sizeof path, "%s/%s", dirpath, name);
        o = find_obj(path + 1);
        if (!o) { lbad("not in the manifest", path); continue; }
        o->seen++;
        attr_of(o->mode, o->type, attr);
        if (strcmp(e->attr, attr) != 0) lbad("attr in the listing", path);
        if (strcmp(e->owner, "1000") != 0 || strcmp(e->group, "100") != 0)
            lbad("owner in the listing", path);
        if (o->type != 'd' && e->filesize != o->size) lbad("size in the listing", path);

        if (ufs_lstat(ufs, name, &st) != UFSD_RC_OK) { lbad("lstat", path); continue; }
        if (st.inode_number != e->inode_number || strcmp(st.attr, attr) != 0
            || strcmp(st.name, name) != 0
            || (o->type != 'd' && st.filesize != o->size))
            lbad("lstat differs from the listing", path);

        if (o->type == 'f') {
            fp = ufs_fopen(ufs, name, "r");
            if (!fp) { lbad("fopen", path); continue; }
            data = (unsigned char *)malloc(o->size + 1U);
            got = (o->size > 0) ? (unsigned)ufs_fread(data, 1, o->size, fp) : 0;
            crc = crc_update(0, data, got);
            if (got != o->size || crc != o->crc) lbad("data", path);
            if (ufs_fread(data, 1, 1, fp) != 0) lbad("data past the end", path);
            free(data);
            ufs_fclose(&fp);
            g_lfiles++;
        } else if (o->type == 'l') {
            memset(buf, 0, sizeof buf);
            if (ufs_readlink(ufs, name, buf, sizeof buf) != UFSD_RC_OK
                || strlen(buf) != o->size
                || crc_update(0, (unsigned char *)buf, o->size) != o->crc)
                lbad("readlink", path);
            g_llinks++;
        } else {
            g_ldirs++;
            if (depth < 5U) {
                lwalk(ufs, path, depth + 1U);
                ufs_chgdir(ufs, dirpath[0] ? dirpath : "/");
            }
        }
    }
    ufs_dirclose(&dd);
}

static void
test_libufs(const char *what, const char *gz)
{
    UFS     *ufs;
    UFSDLIST st;
    UFSSTATFS fs;
    unsigned i, missing = 0;

    printf("--- libufs: the tree of %s\n", what);
    CHECK(load_gz(gz, &g_img, &g_nrec) && mount_image() == UFSD_RC_OK, "mounted");

    memset(&g_stc, 0, sizeof g_stc);
    g_stc.ndisks   = 1;
    g_stc.disks[0] = &g_disk;
    g_stc.mountpt[0].pdisk = UFSD_MNT_NOPARENT;
    rig_session();
    strcpy(g_sess.owner, "TESTER");
    strcpy(g_sess.group, "TESTGRP");
    ufs = ufsnew();
    CHECK(ufs != NULL, "a session opens");

    g_lbad = g_lfiles = g_ldirs = g_llinks = 0;
    for (i = 0; i < g_nobj; i++) g_obj[i].seen = 0;
    lwalk(ufs, "", 0);
    for (i = 0; i < g_nobj; i++) {
        if (g_obj[i].seen == 0) {
            missing++;
            printf("  missing: %s\n", g_obj[i].path);
        }
    }
    CHECK(g_lbad == 0, "listing, stat, read and readlink of every object agree with the host");
    CHECK(missing == 0, "ls -lR shows every object of the manifest");
    printf("  %u files, %u directories, %u links\n", g_lfiles, g_ldirs, g_llinks);

    CHECK(ufs_stat(ufs, "/dir1/pattern.bin", &st) == UFSD_RC_OK && st.filesize == 20000U
          && st.inode_number > 2U, "stat of a file with a fragment tail");
    CHECK(ufs_stat(ufs, "/link-slow", &st) == UFSD_RC_OK && st.filesize == 12U,
          "stat follows a link kept in a block to what it names");
    CHECK(ufs_stat(ufs, "/link-fast", &st) == UFSD_RC_OK && st.filesize == 28U,
          "and one kept in the inode");
    CHECK(ufs_stat(ufs, "/nonexistent", &st) == UFSD_RC_NOFILE, "stat of nothing");
    {
        char longname[UFS_FNAME_MAX + 1];
        char longpath[300];

        memset(longname, 'a', UFS_FNAME_MAX);
        longname[UFS_FNAME_MAX] = '\0';
        CHECK(ufs_chgdir(ufs, "/long") == UFSD_RC_OK, "chdir /long");
        CHECK(ufs_stat(ufs, longname, &st) == UFSD_RC_OK && st.filesize == 23U
              && strcmp(st.name, longname) == 0 && st.name[UFS_FNAME_MAX] == '\0',
              "stat of a file with a name of 255 characters returns the name");
        longname[UFS_FNAME_MAX - 1] = 'b';
        CHECK(ufs_stat(ufs, longname, &st) == UFSD_RC_NOFILE, "one character different: nothing");
        memset(longpath, 'a', 256);
        longpath[256] = '\0';
        CHECK(ufs_stat(ufs, longpath, &st) == UFSD_RC_INVALID
              || ufs_stat(ufs, longpath, &st) == UFSD_RC_NAMETOOLONG,
              "a name of 256 characters is refused");
        ufs_chgdir(ufs, "/");
        memset(longname, 'b', 200);
        longname[200] = '\0';
        snprintf(longpath, sizeof longpath, "/long/%s/x", longname);
        CHECK(ufs_stat(ufs, longpath, &st) == UFSD_RC_OK && st.filesize == 33U
              && strcmp(st.name, "x") == 0,
              "a path through a directory with a name of 200 characters");
        snprintf(longpath, sizeof longpath, "/long/%s", longname);
        CHECK(ufs_stat(ufs, longpath, &st) == UFSD_RC_OK && strcmp(st.name, longname) == 0
              && (st.attr[0] == 'd'), "the directory itself, with its name of 200 characters");
    }
    CHECK(ufs_statfs(ufs, "/", &fs) == UFSD_RC_OK
          && fs.bsize == BSZ && (fs.flags & UFS_STFS_RDONLY) && fs.namemax == 255U,
          "STATFS: read-only, names up to 255");

    CHECK(ufs_mkdir(ufs, "/newdir") == UFSD_RC_ROFS, "mkdir is refused: read-only");
    {
        UFSFILE *fp = ufs_fopen(ufs, "/newfile", "w");
        CHECK(fp == NULL, "fopen for writing is refused");
        if (fp) ufs_fclose(&fp);
    }
    CHECK(ufs_remove(ufs, "/hello.txt") == UFSD_RC_ROFS, "remove is refused");
    CHECK(ufs_rename(ufs, "/hello.txt", "/h2") == UFSD_RC_ROFS, "rename is refused");
    CHECK(ufs_symlink(ufs, "x", "/sl") == UFSD_RC_ROFS, "symlink is refused");
    {
        UFSFILE *fp = ufs_fopen(ufs, "/dir1/pattern.bin", "r");
        unsigned i;

        CHECK(fp != NULL, "a file opens for reading");
        if (fp) {
            CHECK(ufs_ftruncate(fp, 0) == UFSD_RC_INVALID,
                  "ftruncate of a read-only open is refused");
            /* Make the server think the open was for writing: the disk is
            ** what refuses, before anything changes. */
            for (i = 0; i < UFSD_MAX_GFILES; i++) {
                if (g_gfiles[i].flags & UFSD_GF_USED)
                    g_gfiles[i].open_mode |= UFSD_OPEN_WRITE;
            }
            CHECK(ufs_ftruncate(fp, 0) == UFSD_RC_ROFS, "ftruncate to 0 is refused: read-only");
            CHECK(ufs_ftruncate(fp, 100000U) == UFSD_RC_ROFS,
                  "ftruncate to grow is refused: read-only");
            CHECK(ufs_stat(ufs, "/dir1/pattern.bin", &st) == UFSD_RC_OK
                  && st.filesize == 20000U, "and the file is as it was");
            ufs_fclose(&fp);
        }
    }
    CHECK(g_writes == 0, "nothing reached the block device");

    ufsfree(&ufs);
    unmount_image();
    free(g_img);
    g_img = NULL;
}

int
main(void)
{
    (void)rig_superblock;           /* the rig formats format 1 volumes; not used here */
    printf("TSTUFSF2: format 2 (UFS1), read-only\n");
    CHECK(load_manifest(), "the manifest loads");
    test_tree("one cylinder group", "ufs1-test.img.gz");
    test_tree("two cylinder groups", "ufs1-multi.img.gz");
    test_names();
    test_readonly();
    test_refusals();
    test_damage();
    test_bmap();
    test_libufs("one cylinder group", "ufs1-test.img.gz");
    test_libufs("two cylinder groups", "ufs1-multi.img.gz");
    return mbt_test_summary("TSTUFSF2");
}
