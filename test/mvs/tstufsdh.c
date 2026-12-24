/* TSTUFSDH.C - a 100 MB file on a running server (#211)
**
** MVS-only: drives UFSD through libufs.  The server needs a filesystem the
** test does not make itself:
**
**   /DIND100  4096-byte blocks, 26000 blocks or more, freshly formatted
**
** A system without it skips the test with a message and passes.  A 100 MB file
** has 25600 blocks of 4096 bytes: 16 direct, 1024 through the single indirect
** block and the rest through the double indirect block.  The run takes about
** ten minutes for the write and as long for the read.
*/

#include <mbtcheck.h>
#include "ufsbig.h"

/* 100 MB with 4096-byte blocks: written, read back, compared, removed. */
static void
test_100mb(UFS *ufs)
{
    enum { MB100 = 100 * 1024 * 1024 };
    unsigned char *buf  = (unsigned char *)malloc(CHUNK);
    unsigned char *want = (unsigned char *)malloc(CHUNK);
    UFSDLIST       st;

    CHECK(buf != NULL && want != NULL, "100 MB: buffers");
    if (!buf || !want) goto out;

    CHECK_EQ(put_file(ufs, "/DIND100/big", MB100, 11, buf), (unsigned)MB100,
             "100 MB: written");
    CHECK_EQ(ufs_stat(ufs, "/DIND100/big", &st), UFSD_RC_OK, "100 MB: stat");
    CHECK_EQ(st.filesize, (unsigned)MB100, "100 MB: size");
    CHECK_EQ(check_file(ufs, "/DIND100/big", MB100, 11, buf, want), 0,
             "100 MB: read back as written");
    CHECK_EQ(ufs_remove(ufs, "/DIND100/big"), UFSD_RC_OK, "100 MB: removed");
out:
    free(buf);
    free(want);
}

int
main(int argc, char **argv)
{
    UFS *ufs;
    int  rc;

    (void)argc;

    rc = clib_apf_setup(argv[0]);
    if (rc) {
        printf("TSTUFSDH: APF setup failed, RC=%d\n", rc);
        return 8;
    }
    ufs = ufsnew();
    if (!ufs) {
        printf("TSTUFSDH: ufsnew() failed -- UFSD running?\n");
        return 8;
    }

    /* These tests are about the disk, not about permissions: take the identity of
    ** uid 0 (an authorized caller is nobody until it says who it is, #288, and the
    ** mounts of the scripts that prepare them belong to whoever formatted them, #289). */
    (void)ufs_setids(ufs, "IBMUSER", "SYS1", 0U, 0U, NULL, 0U);

    if (mounted(ufs, "/DIND100"))
        test_100mb(ufs);
    else
        printf("TSTUFSDH: /DIND100 is not mounted, test skipped\n");

    ufsfree(&ufs);
    return mbt_test_summary("TSTUFSDH");
}
