/* TSTUFSPR.C - permission checks against a running server (plan-2.0 C.5, #289)
**
** The MVS counterpart of TSTUFSPM: the same scenarios (test/common/prmbat.h),
** each rule once where the request is let through and once where it is
** refused (EACCES, EPERM), as five users.  The task is authorized (SVC 244, as
** every test that is not about the identity does it), so it may take the
** identity of a user with ufs_setids(): root, alice 1000/100, bob 1001/100 and
** 200, carol 1002/300, nobody.  TSTUFSPU is the program that is not authorized
** and gets the refusals as the user of its own ACEE.
**
** The tree is made in /u/ibmuser/c3perm and removed again, at the start of each
** scenario and at the end.  Needs a running UFSD with a build of this source
** and a writable /u/ibmuser (OWNER(IBMUSER), as the standard parmlib has it).  What is not there is
** skipped with a message.
*/

#include <mbtcheck.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <mvs/apf.h>
#include "libufs.h"

#define BASE  "/u/ibmuser/c3perm"

/* The session becomes that user.  The name is the one the OWNER() of the mount
** names, so that limit lets all five through; the permission bits decide. */
static void
pmb_who(UFS *ufs, unsigned uid, unsigned gid, unsigned g1, unsigned g2)
{
    unsigned groups[2];
    unsigned n = 0;
    int      rc;

    if (g1 != 0U) groups[n++] = g1;
    if (g2 != 0U) groups[n++] = g2;
    rc = ufs_setids(ufs, "IBMUSER", "PMBGRP", uid, gid, groups, n);
    CHECK_EQ(rc, UFSD_RC_OK, "the session takes the identity");
}

/* libufs shows nine bits; the setuid, setgid and sticky bits are the host
** test's (TSTUFSPM reads the inode). */
static unsigned
pmb_mode12(UFS *ufs, const char *path)
{
    (void)ufs;
    (void)path;
    return 0xFFFFFFFFU;
}

#include "../common/prmbat.h"

int
main(int argc, char **argv)
{
    UFS     *ufs;
    UFS_USER u;
    int      rc;

    (void)argc;

    rc = clib_apf_setup(argv[0]);
    if (rc) {
        printf("TSTUFSPR: APF setup failed, RC=%d\n", rc);
        return 8;
    }
    ufs = ufsnew();
    if (!ufs) {
        printf("TSTUFSPR: ufsnew() failed -- UFSD running?\n");
        return 8;
    }
    if (ufs_getuser(ufs, &u) != UFSD_RC_OK) {
        printf("TSTUFSPR: GETUSER failed (rc %d): is this UFSD 2.0.0?\n", ufs_last_rc(ufs));
        ufsfree(&ufs);
        return 8;
    }

    strcpy(pmb_base, BASE);
    pmb_who(ufs, 0, 0, 0, 0);
    if (stat_rc(ufs, "/u/ibmuser") != UFSD_RC_OK) {
        printf("TSTUFSPR: /u/ibmuser is not mounted, tests skipped\n");
        ufsfree(&ufs);
        return mbt_test_summary("TSTUFSPR");
    }

    printf("TSTUFSPR: permission checks, as five users\n");
    pmb_open_and_search(ufs);
    pmb_directory_changes(ufs);
    pmb_utime(ufs);
    pmb_chmod_chown(ufs);
    pmb_new_objects(ufs);
    pmb_every_request(ufs);

    pmb_set(ufs, 0, 0, 0, 0);
    (void)ufs_chgdir(ufs, "/");
    pmb_rmtree(ufs, BASE);
    CHECK_EQ(ufs_rmdir(ufs, BASE), UFSD_RC_OK, "the tree is removed");

    ufsfree(&ufs);
    return mbt_test_summary("TSTUFSPR");
}
