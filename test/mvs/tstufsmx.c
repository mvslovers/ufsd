/* TSTUFSMX.C - 64 mounts, all of format 2, in a running UFSD (#291)
**
** MVS-only: the calls go through libufs and the SVC into the server.
** test/stc/mount64.sh formats 63 data sets as format 2, starts UFSD with a
** parmlib that mounts them on /m01 to /m63 read/write and a group cache smaller
** than the number of mounts (CGBUF), and runs
** this.  Without the mounts it says so and ends with 0.  The host counterpart over
** RAM volumes is test/host/tstufs64.c.
**
** On every mount it writes a file of 5,000 bytes (more than one block) and makes
** a directory, then reads every file back and compares it with
** the pattern of its own mount: a request that went to another mount's disk shows.
** When /m01/data exists already (the server was stopped and started again with the
** same disks) it writes nothing and only reads back: what the 4 group buffers wrote
** at the stop is on the disks.
** Prints, for the script:
**
**   MX FORMAT1 n   mounts that answer with names of 59 (none: the server mounts
**                  no format 1 disk)
**   MX FORMAT2 n   mounts that answer with names of 255
**   MX READBACK n  files that read back as their own
*/

#include <mbtcheck.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <mvs/apf.h>

#include "libufs.h"
#include "../patutil.h"

#define OK       UFSD_RC_OK
#define NMOUNT   63U
#define FSIZE    5000U

int
main(int argc, char **argv)
{
    UFS      *ufs;
    UFSSTATFS fs;
    UFSDLIST  st;
    unsigned  i;
    unsigned  n1 = 0;
    unsigned  n2 = 0;
    unsigned  good = 0;
    int       again;
    char      path[24];

    (void)argc;
    printf("TSTUFSMX: 64 mounts of format 2, through libufs\n");
    if (clib_apf_setup(argv[0]) != 0) {
        printf("TSTUFSMX: APF setup failed\n");
        return 8;
    }
    ufs = ufsnew();
    CHECK(ufs != NULL, "a session opens");
    if (!ufs) return mbt_test_summary("TSTUFSMX");

    /* These tests are about the disk, not about permissions: take the identity of
    ** uid 0 (an authorized caller is nobody until it says who it is, #288, and the
    ** mounts of the scripts that prepare them belong to whoever formatted them, #289). */
    (void)ufs_setids(ufs, "IBMUSER", "SYS1", 0U, 0U, NULL, 0U);

    if (ufs_statfs(ufs, "/m63", &fs) != OK || fs.blocks == 0U) {
        printf("TSTUFSMX: /m63 is not mounted: run test/stc/mount64.sh\n");
        ufsfree(&ufs);
        return 0;
    }

    again = (ufs_stat(ufs, "/m01/data", &st) == OK);
    printf("MX MODE %s\n", again ? "VERIFY" : "WRITE");

    for (i = 1; i <= NMOUNT; i++) {
        snprintf(path, sizeof path, "/m%02u", i);
        CHECK(ufs_statfs(ufs, path, &fs) == OK, "a mount answers STATFS");
        if (fs.namemax == 255U) n2++;
        else if (fs.namemax == 59U) n1++;
        CHECK(fs.namemax == 255U, "every mount is format 2");
        if (again) continue;
        snprintf(path, sizeof path, "/m%02u/data", i);
        CHECK(pat_put(ufs, path, i, FSIZE), "a file is written");
        snprintf(path, sizeof path, "/m%02u/sub", i);
        CHECK(ufs_mkdir(ufs, path) == OK, "a directory is made");
    }
    printf("MX FORMAT1 %u\n", n1);
    printf("MX FORMAT2 %u\n", n2);

    for (i = 1; i <= NMOUNT; i++) {
        snprintf(path, sizeof path, "/m%02u/data", i);
        if (pat_verify(ufs, path, i, FSIZE)) good++;
        snprintf(path, sizeof path, "/m%02u/sub", i);
        CHECK(ufs_stat(ufs, path, &st) == OK && st.attr[0] == 'd', "the directory is there");
    }
    printf("MX READBACK %u\n", good);
    CHECK(good == NMOUNT, "every file reads back as its own");

    ufsfree(&ufs);
    return mbt_test_summary("TSTUFSMX");
}
