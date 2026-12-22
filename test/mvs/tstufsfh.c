/* TSTUFSFH.C - FTRUNCATE on a 100 MB file against a running server (#214)
**
** MVS-only: drives UFSD through libufs.  The server needs a filesystem the
** test does not make itself:
**
**   /DIND100  4096-byte blocks, 26000 blocks or more, freshly formatted
**
** A system without it skips the test with a message and passes.  A 100 MB file
** has 25600 blocks of 4096 bytes: 16 direct, 1024 through the single indirect
** block and the rest through the double indirect block.  The file is written,
** read back and compared, cut to 40 MB, grown to 100 MB again (a hole of 60 MB
** that takes no block), cut to zero and removed; the free blocks of the
** filesystem are counted before and after every step.  The run takes about
** twenty minutes.
*/

#include <mbtcheck.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <mvs/apf.h>
#include "libufs.h"
#include "../common/ftutil.h"

#define VOL   "/DIND100"
#define BIG   VOL "/big"
#define BSIZE 4096U

enum { MB100 = 100 * 1024 * 1024, MB40 = 40 * 1024 * 1024 };

static void
test_100mb(UFS *ufs)
{
    UFSFILE  *fp;
    unsigned  free0;

    free0 = ft_free_blocks(ufs, VOL);
    fp = ufs_fopen(ufs, BIG, "w");
    CHECK(fp != NULL, "100 MB: opened");
    if (!fp) return;

    CHECK_EQ(ft_put_handle(fp, MB100, 11), (unsigned)MB100, "100 MB: written");
    CHECK_EQ(ft_size_of(ufs, BIG), (unsigned)MB100, "100 MB: size");
    CHECK_EQ(free0 - ft_free_blocks(ufs, VOL), ft_blocks_for(BSIZE, MB100),
             "100 MB: data and indirect blocks taken");
    CHECK_EQ(ft_check_file(ufs, BIG, MB100, MB100, 11), 0,
             "100 MB: read back as written");

    /* Cut to 40 MB: through the double indirect block. */
    CHECK_EQ(ufs_ftruncate(fp, MB40), UFSD_RC_OK, "100 MB: cut to 40 MB");
    CHECK_EQ(ft_size_of(ufs, BIG), (unsigned)MB40, "100 MB: size 40 MB");
    CHECK_EQ(free0 - ft_free_blocks(ufs, VOL), ft_blocks_for(BSIZE, MB40),
             "100 MB: the rest is free");
    CHECK_EQ(ft_check_file(ufs, BIG, MB40, MB40, 11), 0,
             "100 MB: 40 MB read back as written");

    /* Back to 100 MB: a hole of 60 MB that takes no block. */
    CHECK_EQ(ufs_ftruncate(fp, MB100), UFSD_RC_OK, "100 MB: grown to 100 MB");
    CHECK_EQ(free0 - ft_free_blocks(ufs, VOL), ft_blocks_for(BSIZE, MB40),
             "100 MB: the hole takes no block");
    CHECK_EQ(ft_check_file(ufs, BIG, MB100, MB40, 11), 0,
             "100 MB: 40 MB as written, then zeros");

    CHECK_EQ(ufs_ftruncate(fp, 0), UFSD_RC_OK, "100 MB: cut to zero");
    ufs_fclose(&fp);
    CHECK_EQ(ft_free_blocks(ufs, VOL), free0, "100 MB: every block given back");
    CHECK_EQ(ufs_remove(ufs, BIG), UFSD_RC_OK, "100 MB: removed");
    CHECK_EQ(ft_free_blocks(ufs, VOL), free0, "100 MB: and still");
}

int
main(int argc, char **argv)
{
    UFS       *ufs;
    UFSSTATFS  s;
    int        rc;

    (void)argc;

    rc = clib_apf_setup(argv[0]);
    if (rc) {
        printf("TSTUFSFH: APF setup failed, RC=%d\n", rc);
        return 8;
    }
    ufs = ufsnew();
    if (!ufs) {
        printf("TSTUFSFH: ufsnew() failed -- UFSD running?\n");
        return 8;
    }

    if (ufs_statfs(ufs, VOL, &s) == UFSD_RC_OK && s.bsize == BSIZE)
        test_100mb(ufs);
    else
        printf("TSTUFSFH: %s is not mounted (4096-byte blocks), test skipped\n", VOL);

    ufsfree(&ufs);
    return mbt_test_summary("TSTUFSFH");
}
