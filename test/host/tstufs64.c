/* TSTUFS64.C - 64 mounted filesystems (#291)
**
** Host-only.  A client works through libufs; the request goes to the real
** file layer, the directory layer, the mount table and the real allocator
** over the one group cache of all mounts.  Only iefssreq() and the block
** device are stand-ins: every volume is a RAM image of format 2, formatted
** the way UFSFMT does it (ufsfmt_f2_geometry() and ufsfmt_f2_write()).
**
** Volume 0 is the root.  Volumes 1 to 63 are mounted on /m01 to /m63.  The 64
** disks share a group cache of CGBUF(4) buffers, so a group is evicted for
** another mount's group all the time.
**
** What is checked:
**
**   the table holds 64 mounts, the root included, and the configuration
**   accepts one MOUNT statement less (the root is the 64th)
**   every mount takes a file of 5,000 bytes (more than one block, so a
**   disk allocates in its group) and a directory; every file reads
**   back as its own pattern, so no request went to another mount's disk
**   a group cache of 4 buffers serves 64 mounts (it evicts, and
**   nothing written is lost); the table of the cache has an entry for each
**   the mounts are closed (the cache is flushed disk by disk), mounted again
**   from the same images, and every file is still there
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
#include "ufsdf2.h"
#include "ufsdtst.h"
#include "ufsfmt.h"
#include "ufsfmtf.h"
#include <ibm/mvs/iefssobh.h>
#include <mvs/subsys.h>

#define TOKEN     1U
#define NVOL      UFSD_MAX_DISKS
#define F2_BLK    4096U
#define F2_NREC   512U              /* 2 MB: two groups of 1 MB             */
#define CGBUFS    4U
#define BLKBUFS   4U
#define FSIZE     5000U

#include "ufsrig.h"
#include "../patutil.h"

typedef struct vol {
    unsigned char *img;
    unsigned       bsz;
    unsigned       nrec;
    UFSD_DISK      disk;
} VOL;

static VOL      g_vol[NVOL];
static unsigned g_vols;             /* volumes in use, at most NVOL         */

/* ============================================================
** The block device
** ============================================================ */
static VOL *
vol_of(UFSD_DISK *disk)
{
    return (VOL *)((char *)disk - offsetof(VOL, disk));
}

int
ufsd_blk_read(UFSD_DISK *disk, unsigned sector, void *buf)
{
    const VOL *v = vol_of(disk);

    if (sector >= v->nrec) return UFSD_RC_IO;
    memcpy(buf, v->img + (size_t)sector * v->bsz, v->bsz);
    return UFSD_RC_OK;
}

int
ufsd_blk_write(UFSD_DISK *disk, unsigned sector, void *buf)
{
    VOL *v = vol_of(disk);

    if (sector >= v->nrec) return UFSD_RC_IO;
    memcpy(v->img + (size_t)sector * v->bsz, buf, v->bsz);
    return UFSD_RC_OK;
}

void wtof(const char *text, ...) { (void)text; }

/* ============================================================
** The volumes
** ============================================================ */
/* Format 2, as UFSFMT does it: 2 MB, 1 MB groups. */
static void
format2(VOL *v)
{
    v->bsz  = F2_BLK;
    v->nrec = F2_NREC;
    v->img  = (unsigned char *)calloc(v->nrec, v->bsz);

    CHECK_EQ(rig_format2(v->img, F2_NREC, F2_BLK, 8192U), 0,
             "a format 2 volume is formatted");
}

static void
mount_path(unsigned i, char *out)
{
    snprintf(out, 8U, i == 0U ? "/" : "/m%02u", i);
}

/* The mount path without its trailing slash: "" for the root. */
static void
base_path(unsigned i, char *out)
{
    if (i == 0U) out[0] = '\0';
    else mount_path(i, out);
}

/* Mounts volume i the way ufsd_disk_mount_dyn does: the superblock, then the
** allocator storage. */
static int
mount_vol(unsigned i)
{
    VOL *v = &g_vol[i];
    int  rc;

    memset(&v->disk, 0, sizeof v->disk);
    v->disk.blksize    = (unsigned short)v->bsz;
    v->disk.flags      = UFSD_DISK_OPEN;
    v->disk.mount_mode = UFSD_MOUNT_RW;
    v->disk.format     = (unsigned char)UFSD_FMT_2;
    mount_path(i, v->disk.mountpath);
    if (i == 0U) v->disk.flags |= UFSD_DISK_ROOT;

    rc = ufsd_fs_mount(&v->disk);
    if (rc != UFSD_RC_OK) return rc;
    rc = ufsd_fs_attach(&g_stc, &v->disk);
    if (rc != UFSD_RC_OK) return rc;
    return UFSD_RC_OK;
}

/* The disk joins the table, its mount point recorded (ufsd#ini.c does this
** before ndisks is raised). */
static void
join(unsigned i, unsigned ino)
{
    g_stc.disks[i]         = &g_vol[i].disk;
    g_stc.mountpt[i].pdisk = (i == 0U) ? UFSD_MNT_NOPARENT : 0;
    g_stc.mountpt[i].ino   = ino;
    g_stc.mountpt[i].pino  = (i == 0U) ? 0U : UFSD_ROOT_INO;
    g_stc.ndisks           = i + 1U;
}

static void
unmount_all(void)
{
    unsigned i;

    for (i = 0; i < g_stc.ndisks; i++) {
        UFSD_DISK *d = g_stc.disks[i];

        if (!d) continue;
        CHECK(ufsd_fs_close(d) == UFSD_RC_OK, "a mount is written at close");
        CHECK(ufsd_bc_detach(&g_stc, d) == UFSD_RC_OK, "its block buffer is written");
        CHECK(ufsd_cg_detach(&g_stc, d) == UFSD_RC_OK, "its groups are written");
        ufsd_f2_umount(d);
        g_stc.disks[i] = NULL;
    }
    g_stc.ndisks = 0;
}

static unsigned
verify_all(UFS *ufs, const char *what)
{
    unsigned i;
    unsigned good = 0;
    char     base[8];
    char     path[16];
    UFSDLIST st;

    for (i = 0; i < g_vols; i++) {
        base_path(i, base);
        snprintf(path, sizeof path, "%s/data", base);
        if (!pat_verify(ufs, path, i, FSIZE)) continue;
        snprintf(path, sizeof path, "%s/sub", base);
        if (ufs_stat(ufs, path, &st) == UFSD_RC_OK && st.attr[0] == 'd') good++;
    }
    printf("  %s: %u of %u mounts read back\n", what, good, g_vols);
    return good;
}

/* ============================================================
** The cases
** ============================================================ */
static void
test_limits(void)
{
    printf("=== the limits\n");
    CHECK(UFSD_MAX_DISKS == 64, "the table of mounted filesystems has 64 entries");
    CHECK(UFSD_CFG_MAX_MOUNTS + 1 == UFSD_MAX_DISKS,
          "the root and the MOUNT statements fill the table exactly");
    CHECK(UFSD_CG_MAXDISK >= UFSD_MAX_DISKS,
          "the group cache has an entry for every mount");
    CHECK(sizeof g_stc.disks / sizeof g_stc.disks[0] == UFSD_MAX_DISKS
          && sizeof g_stc.mountpt / sizeof g_stc.mountpt[0] == UFSD_MAX_DISKS,
          "disks[] and mountpt[] have the same bound");
}

/* The server of a test run: the root mounted, a session at its root.  The caches
** are those of the start parameters BLKBUF and CGBUF. */
static UFS *
start_server(void)
{
    UFS *ufs;

    memset(&g_stc, 0, sizeof g_stc);
    g_stc.bc_max = BLKBUFS;
    g_stc.cg_max = CGBUFS;
    CHECK(mount_vol(0) == UFSD_RC_OK, "the root is mounted");
    join(0, 0U);

    rig_session();
    strcpy(g_sess.owner, "TESTER");
    strcpy(g_sess.group, "TESTGRP");
    ufs = ufsnew();
    CHECK(ufs != NULL, "a session");
    return ufs;
}

/* Volumes 1 to 63 on /m01 to /m63 of the root.  create = 1 makes the mount
** point directories (the first start), 0 finds them again. */
static void
mount_rest(UFS *ufs, int create)
{
    unsigned i;
    char     dir[8];
    UFSDLIST st;

    for (i = 1; i < NVOL; i++) {
        mount_path(i, dir);
        if (create && ufs_mkdir(ufs, dir) != UFSD_RC_OK) {
            CHECK(0, "the mount point is made");
            return;
        }
        if (ufs_stat(ufs, dir, &st) != UFSD_RC_OK || mount_vol(i) != UFSD_RC_OK) {
            CHECK(0, "a volume is mounted");
            return;
        }
        join(i, st.inode_number);
    }
}

static void
test_mounts(void)
{
    UFS         *ufs;
    UFSD_CGSTAT  cs;
    unsigned     i;
    unsigned     attached = 0;
    char         base[8];
    char         path[16];

    printf("=== 64 mounts\n");
    if (UFSD_MAX_DISKS < NVOL) return;          /* the case above said so */

    for (i = 0; i < NVOL; i++) format2(&g_vol[i]);
    g_vols = NVOL;

    ufs = start_server();
    if (!ufs) return;
    mount_rest(ufs, 1);
    CHECK_EQ(g_stc.ndisks, NVOL, "64 filesystems are mounted");

    for (i = 0; i < g_stc.ndisks; i++)
        if (g_stc.disks[i]->cg != NULL) attached++;
    CHECK_EQ(attached, NVOL, "every disk uses the group cache");
    ufsd_cg_stat(&g_stc, &cs);
    CHECK(g_stc.cgcache != NULL && cs.nbuf == CGBUFS && cs.nbuf < NVOL,
          "the cache has fewer group buffers than there are mounts");

    /* a file and a directory on every mount, through the mount table */
    for (i = 0; i < NVOL; i++) {
        base_path(i, base);
        snprintf(path, sizeof path, "%s/data", base);
        CHECK(pat_put(ufs, path, i, FSIZE), "a file is written");
        snprintf(path, sizeof path, "%s/sub", base);
        CHECK_EQ(ufs_mkdir(ufs, path), UFSD_RC_OK, "a directory is made");
    }
    CHECK_EQ(verify_all(ufs, "after the writes"), NVOL,
             "every file is its own, on its own mount");

    ufsd_cg_stat(&g_stc, &cs);
    CHECK(cs.evictions > 0U, "the 4 group buffers were reused for other mounts' groups");
    printf("  group cache: %u buffers, %u hits, %u misses, %u evictions, %u reads, %u writes\n",
           cs.nbuf, cs.hits, cs.misses, cs.evictions, cs.reads, cs.writes);
    CHECK_EQ(cs.lost, 0U, "no group was lost");

    ufsfree(&ufs);
    unmount_all();
    CHECK(g_stc.cgcache == NULL, "the cache is given back with the last mount");

    /* the same images, mounted again: nothing written was lost */
    ufs = start_server();
    if (!ufs) return;
    mount_rest(ufs, 0);
    CHECK_EQ(verify_all(ufs, "after the close and mount"), NVOL,
             "every file is still there");

    ufsfree(&ufs);
    unmount_all();
}

int
main(void)
{
    test_limits();
    test_mounts();
    return mbt_test_summary("TSTUFS64");
}
