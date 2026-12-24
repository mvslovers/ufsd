/* TSTUFSSL.C - symbolic links: SYMLINK, READLINK, LSTAT and path resolution
**
** Host-only.  A client works through libufs; the request goes to the real
** file layer (src/ufsd#fil.c), the symbolic link layer (src/ufsd#sym.c), the
** directory layer (src/ufsd#dir.c), the format 2 modules (src/ufsd#u1*.c: inode,
** allocator, directories, links), the block buffer and group cache and the
** mount table (src/ufsd#mnt.c).  Only the two ends are stand-ins:
** libufs_transport() plays the SVC routine and ufsd_dispatch's response
** copying, and ufsd_blk_read/write keep the two volumes in RAM images.  The
** volumes are formatted the way UFSFMT does it (ufsfmt_f2_write()).
**
** Volume 0 is the root, volume 1 is mounted on /mnt.  Both are format 2 disks
** of 4096-byte blocks; a link target of 60 bytes or more lives in a block of
** its own, a shorter one in the inode, and both are run.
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
#include "ufsdf2.h"
#include "ufsfmt.h"
#include <ibm/mvs/iefssobh.h>
#include <mvs/subsys.h>

#define TOKEN     1U
#define BSZ       4096U
#define NBLK      512U          /* 2 MB: two groups of 1 MB            */

#include "ufsrig.h"
#include "../lnkutil.h"

static unsigned char *g_img;            /* ufsf2chk.h checks the image of the moment */
#include "ufsf2chk.h"

typedef struct vol {
    unsigned char *img;
    UFSD_DISK      disk;
} VOL;

static VOL g_vol[2];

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
    memcpy(buf, v->img + (size_t)sector * BSZ, BSZ);
    return UFSD_RC_OK;
}

int
ufsd_blk_write(UFSD_DISK *disk, unsigned sector, void *buf)
{
    VOL *v = vol_of(disk);

    if (sector >= NBLK) return UFSD_RC_IO;
    memcpy(v->img + (size_t)sector * BSZ, buf, BSZ);
    return UFSD_RC_OK;
}

void wtof(const char *text, ...) { (void)text; }

/* ============================================================
** Fixture: two volumes formatted like UFSFMT does it
** ============================================================ */

static void
format(VOL *v, const char *mountpath, unsigned mode)
{
    free(v->img);
    v->img = (unsigned char *)calloc(NBLK, BSZ);

    CHECK_EQ(rig_format2(v->img, NBLK, BSZ, 8192U), 0,
             "the test volume is formatted");

    memset(&v->disk, 0, sizeof v->disk);
    v->disk.blksize    = BSZ;
    v->disk.flags      = UFSD_DISK_OPEN;
    v->disk.format     = (unsigned char)UFSD_FMT_2;
    v->disk.mount_mode = mode;
    strcpy(v->disk.mountpath, mountpath);
    CHECK_EQ(ufsd_fs_mount(&v->disk), UFSD_RC_OK, "the test volume is mounted");
}

static UFS *
start(void)
{
    UFS     *ufs;
    UFSDLIST st;

    format(&g_vol[0], "/", UFSD_MOUNT_RW);
    format(&g_vol[1], "/mnt", UFSD_MOUNT_RW);
    g_vol[0].disk.flags |= UFSD_DISK_ROOT;

    memset(&g_stc, 0, sizeof g_stc);
    g_stc.ndisks   = 1;             /* the mount comes after its directory */
    g_stc.disks[0] = &g_vol[0].disk;
    g_stc.bc_max   = 8U;
    g_stc.cg_max   = 4U;
    CHECK_EQ(ufsd_fs_attach(&g_stc, &g_vol[0].disk), UFSD_RC_OK, "root: allocator storage");
    CHECK_EQ(ufsd_fs_attach(&g_stc, &g_vol[1].disk), UFSD_RC_OK, "mount: allocator storage");
    g_stc.mountpt[0].pdisk = UFSD_MNT_NOPARENT;
    g_stc.mountpt[1].pdisk = UFSD_MNT_NOPARENT;

    rig_session();
    strcpy(g_sess.owner, "TESTER");
    strcpy(g_sess.group, "TESTGRP");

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

/* The end of a case: both mounts are written and checked, and given back. */
static void
finish(UFS **ufs)
{
    unsigned v;

    ufsfree(ufs);
    for (v = 0; v < 2; v++) {
        UFSD_DISK *d = &g_vol[v].disk;

        CHECK(ufsd_fs_close(d) == UFSD_RC_OK, "the mount is written at close");
        g_img = g_vol[v].img;
        CHECK_EQ(check_image(v == 0U ? "root" : "mount"), 0U,
                 "the image agrees with its bitmaps, inodes and counters");
        (void)ufsd_bc_detach(&g_stc, d);
        (void)ufsd_cg_detach(&g_stc, d);
        ufsd_f2_umount(d);
    }
}

/* ============================================================
** Helpers
** ============================================================ */

#define OK  UFSD_RC_OK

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
    UFSD_FSSTAT before, after;

    CHECK(ufs != NULL, "symlink: session");
    if (!ufs) return;
    build(ufs);

    ufsd_fs_stat(&g_vol[0].disk, &before);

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
    /* Names: format 1 allowed 59 characters, format 2 allows 255.  The
    ** request carries target, NUL, path and NUL in 256 bytes, so the longest
    ** name a link of target "x" can have is 253; the 255 of the format needs
    ** a request with a path alone (MKDIR). */
    {
        char name[300];

        memset(name, 'n', 60);
        name[60] = '\0';
        CHECK_EQ(ufs_symlink(ufs, "x", name), OK, "symlink: name of 60");
        CHECK_EQ(ufs_remove(ufs, name), OK, "symlink: remove the name of 60");
        memset(name, 'n', 253);
        name[253] = '\0';
        CHECK_EQ(ufs_symlink(ufs, "x", name), OK, "symlink: name of 253");
        CHECK_EQ(ufs_remove(ufs, name), OK, "symlink: remove the name of 253");
        memset(name, 'n', 254);
        name[254] = '\0';
        CHECK_EQ(ufs_symlink(ufs, "x", name), UFSD_RC_INVALID,
                 "symlink: target and name of 254 do not fit one request");
        memset(name, 'n', 255);
        name[255] = '\0';
        CHECK_EQ(ufs_mkdir(ufs, name), OK, "mkdir: name of 255");
        CHECK_EQ(ufs_rmdir(ufs, name), OK, "mkdir: remove the name of 255");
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
    ufsd_fs_stat(&g_vol[0].disk, &after);
    CHECK_EQ(after.bfree, before.bfree, "symlink: every block came back");
    CHECK_EQ(after.ifree, before.ifree, "symlink: every inode came back");

    finish(&ufs);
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

    finish(&ufs);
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
    CHECK(name_is(&ls, "/"), "lstat: the root is named \"/\", the rest of the name field is zero");
    CHECK_EQ(ufs_stat(ufs, "/", &st), OK, "stat: root");
    CHECK(name_is(&st, "/"), "stat: the root is named \"/\", the rest of the name field is zero");
    CHECK_EQ(ufs_stat(ufs, "/mnt", &st), OK, "stat: mount point");
    CHECK(name_is(&st, "/"), "stat: a mount point is the root of its volume, named \"/\"");
    CHECK_EQ(ufs_lstat(ufs, "/mnt", &ls), OK, "lstat: mount point");
    CHECK(name_is(&ls, "/"), "lstat: a mount point is named \"/\"");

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

    finish(&ufs);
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

    finish(&ufs);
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

    finish(&ufs);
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
        numbered(target, sizeof target, "/c", i + 1);
        numbered(name, sizeof name, "/c", i);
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
        numbered(target, sizeof target, "/p", i + 1);
        numbered(name, sizeof name, "/p", i);
        CHECK_EQ(ufs_symlink(ufs, target, name), OK, "dirchain: link");
    }
    CHECK(same(get(ufs, "/p1/f"), "DATA-F"), "dirchain of 8: in the middle");
    CHECK_EQ(ufs_symlink(ufs, "/p1", "/p0"), OK, "dirchain: the 9th");
    CHECK_EQ(ufs_stat(ufs, "/p0/f", &st), UFSD_RC_LOOP, "dirchain of 9: in the middle");

    /* Two links on one path add up: 5 + 5. */
    CHECK_EQ(ufs_symlink(ufs, "/d", "/q5"), OK, "sum: q5");
    for (i = 4; i >= 1; i--) {
        numbered(target, sizeof target, "/q", i + 1);
        numbered(name, sizeof name, "/q", i);
        CHECK_EQ(ufs_symlink(ufs, target, name), OK, "sum: q link");
    }
    CHECK_EQ(ufs_symlink(ufs, "/d/f", "/q1/r5"), OK, "sum: r5");
    for (i = 4; i >= 1; i--) {
        numbered(target, sizeof target, "r", i + 1);        /* relative: next to the link */
        numbered(name, sizeof name, "/q1/r", i);          /* in the directory q1 leads to */
        CHECK_EQ(ufs_symlink(ufs, target, name), OK, "sum: r link");
    }
    CHECK_EQ(ufs_stat(ufs, "/q1/r5", &st), OK, "sum: 5 directory links and 1 file link are fine");
    CHECK_EQ(ufs_stat(ufs, "/q1/r1", &st), UFSD_RC_LOOP,
             "5 directory links and 5 file links are 10 in one resolution");

    finish(&ufs);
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

    finish(&ufs);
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
