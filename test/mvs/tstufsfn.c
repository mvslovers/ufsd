/* TSTUFSFN.C - a disk UFSFMT formatted, mounted in a running UFSD (plan-2.0 B.5, #237)
**
** MVS-only: the calls go through libufs and the SSI into the server, so what
** is read is what UFSFMT wrote to a real BDAM data set, through the real block
** device, the real mount and the real session.  The host counterpart over RAM
** volumes is test/host/tstufsfm.c.
**
** test/stc/f2fmt.sh formats a data set, mounts it on /F2N and runs this; without
** the mount it says so and ends with 0.  It prints, for the script to compare
** with what UFSFMT reported:
**
**   FN STATFS  bsize blocks bfree files ffree namemax flags
**   FN ROOT    attr owner group
**   FN ENTRY   name              (every entry of the root, in listing order)
**
** and checks what must hold of a new format 2 disk: read-only (this server mounts
** format 2 read-only), names of 255, and a root directory that holds "." and ".."
** and nothing else.
*/

#include <mbtcheck.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <mvs/apf.h>

#include "libufs.h"

#define OK  UFSD_RC_OK

int
main(int argc, char **argv)
{
    UFS            *ufs;
    UFSSTATFS       fs;
    UFSDLIST        st;
    UFSDDESC       *dd;
    const UFSDLIST *e;
    unsigned        dots = 0;
    unsigned        others = 0;

    (void)argc;
    printf("TSTUFSFN: a disk UFSFMT formatted, read through libufs\n");
    if (clib_apf_setup(argv[0]) != 0) {
        printf("TSTUFSFN: APF setup failed\n");
        return 8;
    }
    ufs = ufsnew();
    CHECK(ufs != NULL, "a session opens");
    if (!ufs) return mbt_test_summary("TSTUFSFN");

    if (ufs_statfs(ufs, "/F2N", &fs) != OK || fs.namemax == 59U) {
        printf("TSTUFSFN: /F2N is not a mounted format 2 disk: run test/stc/f2fmt.sh\n");
        ufsfree(&ufs);
        return 0;
    }

    printf("FN STATFS %u %u %u %u %u %u %u\n", fs.bsize, fs.blocks, fs.bfree,
           fs.files, fs.ffree, fs.namemax, fs.flags);
    CHECK((fs.flags & UFS_STFS_RDONLY) && fs.namemax == 255U && fs.blocks > 0
          && fs.bfree > 0 && fs.bfree <= fs.blocks,
          "STATFS: read-only, names of 255, free blocks");

    CHECK(ufs_stat(ufs, "/F2N", &st) == OK && st.attr[0] == 'd',
          "the root of the disk is a directory");
    printf("FN ROOT %s %s %s\n", st.attr, st.owner, st.group);

    dd = ufs_diropen(ufs, "/F2N", NULL);
    CHECK(dd != NULL, "the root opens");
    if (dd) {
        while ((e = ufs_dirread(dd)) != NULL) {
            printf("FN ENTRY %s\n", e->name);
            if (strcmp(e->name, ".") == 0 || strcmp(e->name, "..") == 0) dots++;
            else others++;
        }
        ufs_dirclose(&dd);
    }
    CHECK(dots == 2U && others == 0U, "the root holds \".\" and \"..\" and nothing else");
    CHECK(ufs_mkdir(ufs, "/F2N/newdir") == UFSD_RC_ROFS, "mkdir is refused: read-only");

    ufsfree(&ufs);
    return mbt_test_summary("TSTUFSFN");
}
