/* TSTUFSNB - a mount for writing that gets no storage for its buffers
**
** Without the block buffer a write of an inode that fails can leave a file
** inconsistent, so a format 2 disk that cannot get the buffer is not written
** (ufsd#381); the same holds for the group cache.  ufsd_fs_attach refuses the
** mount before anything on the disk changes, and the server mounts it
** read-only (ufsd#ini.c).  The reason must tell storage apart from a volume
** the caches cannot take.
**
** Runs on the host only, over the RAM volume of ufsvol.h.
*/

#include <stdlib.h>

static unsigned g_no_bc_storage;        /* non-zero: the buffer gets none */

/* Only the allocation of the buffer fails: it is larger than a record. */
static void *
bc_malloc(size_t n)
{
    return (g_no_bc_storage && n > 8192U) ? NULL : malloc(n);
}

#define malloc(n) bc_malloc(n)
#include "../../src/ufsd#bbf.c"
#undef malloc

#include "ufsvol.h"

extern unsigned g_no_cg_storage;        /* nbcgc.c */

#define NREC      16384U                /* 64 MB, more than one group        */
#define FSIZE     5000U

/* What ufsd_disk_mount_dyn does with a disk the attach refuses. */
static void
mount_read_only(void)
{
    g_disk.mount_mode  = UFSD_MOUNT_RO;
    g_disk.flags      |= UFSD_DISK_RDONLY;
    rig_session();
}

static int
no_caches(void)
{
    return g_disk.bc == NULL && g_disk.cg == NULL && g_stc.bcache == NULL
           && g_stc.cgcache == NULL;
}

/* Reads work, every change is refused. */
static void
use_read_only(void)
{
    UFS     *ufs = ufsnew();
    UFSFILE *fp;
    char     buf[16];

    CHECK(ufs != NULL, "session");
    if (!ufs) return;
    fp = ufs_fopen(ufs, "/a", "r");
    CHECK(fp != NULL && ufs_fread(buf, 1, sizeof buf, fp) == sizeof buf,
          "read-only: the file is read");
    if (fp) ufs_fclose(&fp);
    CHECK(ufs_fopen(ufs, "/a", "w") == NULL, "read-only: no write over a file");
    CHECK(ufs_fopen(ufs, "/b", "w") == NULL, "read-only: no new file");
    CHECK(ufs_mkdir(ufs, "/d") != 0, "read-only: no new directory");
    CHECK(ufs_remove(ufs, "/a") != 0, "read-only: nothing is removed");
    ufsfree(&ufs);
}

static void
test_no_storage(unsigned *fail, const char *what)
{
    unsigned char *before;
    UFS           *ufs;

    printf("  %s\n", what);
    format(NREC);
    ufs = ufsnew();
    CHECK(ufs != NULL && put_file(ufs, "/a", FSIZE, 1) == FSIZE,
          "a file is written");
    ufsfree(&ufs);
    unmount_vol();
    before = (unsigned char *)malloc((size_t)NREC * BSZ);
    CHECK(before != NULL, "copy of the image");
    if (!before) return;
    memcpy(before, g_img, (size_t)NREC * BSZ);

    *fail = 1U;
    CHECK(!mount_vol(), "no storage: the mount for writing is refused");
    *fail = 0U;
    CHECK_EQ(g_attach_rc, UFSD_RC_NOSTOR, "no storage: that is the reason");
    CHECK(no_caches(), "no storage: no cache is left");
    CHECK(g_disk.f2->clean == 1U, "no storage: the disk stays clean");

    mount_read_only();
    use_read_only();
    unmount_vol();
    CHECK(memcmp(before, g_img, (size_t)NREC * BSZ) == 0,
          "no storage: nothing on the disk changed");
    free(before);

    CHECK(mount_vol(), "with storage: mounted for writing");
    CHECK(g_disk.bc != NULL && g_disk.cg != NULL, "with storage: both caches");
    ufs = ufsnew();
    CHECK(ufs != NULL && put_file(ufs, "/b", FSIZE, 2) == FSIZE,
          "with storage: a file is written");
    ufsfree(&ufs);
    audit_image("with storage");
    unmount_vol();
}

/* A volume the caches cannot take is not a matter of storage: the second disk
** of another block size, and such a disk as the first one. */
static void
test_other_block_size(void)
{
    UFSD_DISK other;

    printf("  another block size\n");
    format(NREC);                       /* holds a buffer of 4096 */
    other         = g_disk;
    other.blksize = 8192U;
    other.bc      = NULL;
    other.cg      = NULL;
    CHECK_EQ(ufsd_fs_attach(&g_stc, &other), UFSD_RC_NOSPACE,
             "8192 after 4096: refused, not for storage");
    CHECK(other.bc == NULL && other.cg == NULL, "8192: no cache for it");
    CHECK(g_disk.bc != NULL && g_disk.cg != NULL,
          "8192: the other mount keeps its caches");

    (void)ufsd_fs_close(&g_disk);
    (void)ufsd_bc_detach(&g_stc, &g_disk);
    (void)ufsd_cg_detach(&g_stc, &g_disk);

    g_no_bc_storage = g_no_cg_storage = 1U;
    CHECK_EQ(ufsd_fs_attach(&g_stc, &other), UFSD_RC_NOSPACE,
             "8192 first, no storage either: the block size is the reason");
    g_no_bc_storage = g_no_cg_storage = 0U;
    CHECK(no_caches(), "8192 first: nothing allocated");
    ufsd_f2_umount(&g_disk);
}

int
main(void)
{
    test_no_storage(&g_no_bc_storage, "no storage for the block buffer");
    test_no_storage(&g_no_cg_storage, "no storage for the group cache");
    test_other_block_size();

    free(g_img);
    return mbt_test_summary("TSTUFSNB");
}
