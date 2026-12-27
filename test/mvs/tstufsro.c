/* TSTUFSRO.C - a removed file that stays open while the server goes (#589)
**
** MVS-only, driven by test/stc/openrm.sh, which mounts a filesystem of its own
** on /OPENRM and then stops the server or unmounts it.  The program writes a
** file there that needs indirect blocks, opens it, removes its name and holds
** the handle.  Every two seconds it asks for "." until that fails: the server
** is gone or the filesystem is.  Then it reads once through the handle, which
** must fail too, closes it and ends.  What the disk holds afterwards is
** UFSFSCK's to say, in the script.
**
** Without /OPENRM it says so and ends with 0: there is no such name, or it is
** the empty directory of the root, which clients cannot write.  The TSO step
** ("skip") does nothing: the file is held once.
*/

#include <mbtcheck.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <mvs/apf.h>
#include <mvs/wto.h>
#include "libufs.h"
#include "../common/nmutil.h"

#define MNT     "/OPENRM"
#define FNAME   MNT "/open"
#define SIZE    (20U * 4096U)       /* past the 12 direct blocks */
#define HOLDSEC 180

static void
show_free(UFS *ufs, const char *when)
{
    UFSSTATFS s;

    if (ufs_statfs(ufs, MNT, &s) != UFSD_RC_OK) return;
    printf("RO FREE %s: blocks %u inodes %u\n", when, s.bfree, s.ffree);
}

int
main(int argc, char **argv)
{
    UFS          *ufs;
    UFSFILE      *fp;
    unsigned char byte;
    time_t        t0;
    UFSSTATFS     s;
    unsigned      n;
    int           rc;

    if (argc > 1 && strcmp(argv[1], "skip") == 0) return 0;
    rc = clib_apf_setup(argv[0]);
    if (rc) {
        printf("TSTUFSRO: APF setup failed, RC=%d\n", rc);
        return 8;
    }
    ufs = ufsnew();
    if (ufs != NULL) (void)ufs_setuser(ufs, "IBMUSER", "SYS1");
    if (ufs == NULL || ufs_statfs(ufs, MNT, &s) != UFSD_RC_OK
        || (s.flags & UFS_STFS_RDONLY)
        || ufs_chgdir(ufs, MNT) != UFSD_RC_OK) {
        printf("TSTUFSRO: no " MNT ", run test/stc/openrm.sh\n");
        if (ufs) ufsfree(&ufs);
        return 0;
    }

    show_free(ufs, "before the file");
    CHECK(nm_put_file(ufs, FNAME, SIZE, 589), "the file is written");
    fp = ufs_fopen(ufs, FNAME, "r");
    CHECK(fp != NULL, "the file is open");
    CHECK_EQ(ufs_remove(ufs, FNAME), UFSD_RC_OK, "and removed");
    CHECK(!nm_exists(ufs, FNAME), "the name is gone");
    show_free(ufs, "with the removed file open");

    if (fp != NULL) {
        wtof("TSTUFSRO HOLDING");
        fflush(stdout);
        t0 = time(NULL);
        while (time(NULL) - t0 < HOLDSEC && ufs_statfs(ufs, ".", &s) == UFSD_RC_OK)
            sleep(2);
        CHECK(time(NULL) - t0 < HOLDSEC, "stopped or unmounted while held");
        n = ufs_fread(&byte, 1, 1, fp);
        printf("TSTUFSRO: read through the old handle: %u byte(s)\n", n);
        CHECK_EQ(n, 0U, "the old handle reads nothing");
        ufs_fclose(&fp);
    }
    ufsfree(&ufs);
    return mbt_test_summary("TSTUFSRO");
}
