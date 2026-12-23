/* TSTUFSLK.C - whole-file advisory locks against a running server (#290)
**
** MVS-only: drives UFSD through libufs and the SSI router.
**
** Without a parameter (what `mbt test --mvs` runs) it tests what one job can
** do alone, with two sessions of its own: a conflict between two handles, a
** lock that goes with the close of the file and with the close of the
** session, and shared locks that stay together.  A request that has to wait
** needs a second job, so the jobs that test/stc/flock.sh submits, one
** parameter each, test the rest:
**
**   LOCKEND  takes an exclusive lock and ends normally -- without unlock,
**            ufs_fclose() or ufsfree().  The job is gone, its session stays
**            in the server with the file open and locked.
**   HOLD     the same, then waits (up to 15 minutes) so that the job can be
**            cancelled.
**   FOR      takes the lock, keeps it for 20 seconds, unlocks and ends
**            properly.
**   LATE     the same, but keeps it for 40 seconds: long enough to cancel a
**            job that waits for it and to be sure the server has not looked
**            at the owners when the lock is given up.
**   TRY      asks for the lock without waiting; prints "TSTUFSLK TRY=rc".
**   WAIT     asks for the lock and waits for it; prints "TSTUFSLK WAIT=rc
**            SECONDS=n", n the seconds it took.
**
** The file is /u/ibmuser/FLOCKJOB, the working area of a standard UFSD.  Every
** job prints "TSTUFSLK LOCKED" once it holds the lock.
*/

#include <mbtcheck.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <mvs/apf.h>
#include "libufs.h"

#define HOME    "/u/ibmuser"
#define FILEJOB HOME "/FLOCKJOB"
#define FILE1   HOME "/FLOCKT1"
#define OWNER   "IBMUSER"
#define HOLDSEC 20U
#define LATESEC 40U

static UFS *
session(void)
{
    UFS *ufs = ufsnew();

    if (ufs) (void)ufs_setuser(ufs, OWNER, "SYS1");
    return ufs;
}

/* The tests of one job, two sessions. */
static void
test_one_job(void)
{
    UFS     *a;
    UFS     *b;
    UFSFILE *fa;
    UFSFILE *fb;

    a = session();
    b = session();
    CHECK(a != NULL && b != NULL, "two sessions");
    if (!a || !b) {
        if (a) ufsfree(&a);
        if (b) ufsfree(&b);
        return;
    }
    (void)ufs_remove(a, FILE1);

    fa = ufs_fopen(a, FILE1, "w");
    fb = ufs_fopen(b, FILE1, "r");
    CHECK(fa != NULL, "A: file created");
    CHECK(fb != NULL, "B: the same file opened");
    if (!fa || !fb) goto out;

    /* conflict */
    CHECK_EQ(ufs_flock(fa, UFS_LOCK_EX | UFS_LOCK_NB), UFSD_RC_OK,
             "A: exclusive");
    CHECK_EQ(ufs_flock(fb, UFS_LOCK_SH | UFS_LOCK_NB), UFSD_RC_WOULDBLOCK,
             "B: shared against A's exclusive: WOULDBLOCK");
    CHECK_EQ(ufs_flock(fb, UFS_LOCK_EX | UFS_LOCK_NB), UFSD_RC_WOULDBLOCK,
             "B: exclusive against A's exclusive: WOULDBLOCK");

    /* unlock, and shared locks stay together */
    CHECK_EQ(ufs_flock(fa, UFS_LOCK_UN), UFSD_RC_OK, "A: unlock");
    CHECK_EQ(ufs_flock(fb, UFS_LOCK_SH | UFS_LOCK_NB), UFSD_RC_OK, "B: shared");
    CHECK_EQ(ufs_flock(fa, UFS_LOCK_SH | UFS_LOCK_NB), UFSD_RC_OK,
             "A: shared beside B's");
    CHECK_EQ(ufs_flock(fa, UFS_LOCK_EX | UFS_LOCK_NB), UFSD_RC_WOULDBLOCK,
             "A: an upgrade against B's shared lock: WOULDBLOCK");
    CHECK_EQ(ufs_flock(fb, UFS_LOCK_UN), UFSD_RC_OK, "B: unlock");
    CHECK_EQ(ufs_flock(fa, UFS_LOCK_EX | UFS_LOCK_NB), UFSD_RC_OK,
             "A: the upgrade now");

    /* the close of the file that holds the lock ends it */
    ufs_fclose(&fa);
    CHECK_EQ(ufs_flock(fb, UFS_LOCK_EX | UFS_LOCK_NB), UFSD_RC_OK,
             "B: exclusive after A's file is closed");
    ufs_fclose(&fb);

    /* the close of the session ends it too, with the file still open */
    fa = ufs_fopen(a, FILE1, "r");
    fb = ufs_fopen(b, FILE1, "r");
    CHECK(fa != NULL && fb != NULL, "both handles again");
    if (!fa || !fb) goto out;
    CHECK_EQ(ufs_flock(fb, UFS_LOCK_EX | UFS_LOCK_NB), UFSD_RC_OK,
             "B: exclusive");
    CHECK_EQ(ufs_flock(fa, UFS_LOCK_SH | UFS_LOCK_NB), UFSD_RC_WOULDBLOCK,
             "A: refused while B holds");
    ufsfree(&b);                         /* B's file is still open */
    fb = NULL;
    CHECK_EQ(ufs_flock(fa, UFS_LOCK_SH | UFS_LOCK_NB), UFSD_RC_OK,
             "A: shared once B's session is closed");

    /* a request the server does not understand */
    CHECK_EQ(ufs_flock(fa, 0U), UFSD_RC_INVALID, "op 0 is INVALID");
    CHECK_EQ(ufs_flock(fa, UFS_LOCK_SH | UFS_LOCK_EX), UFSD_RC_INVALID,
             "SH and EX together are INVALID");

    ufs_fclose(&fa);
out:
    if (fa) ufs_fclose(&fa);
    if (fb) ufs_fclose(&fb);
    CHECK_EQ(ufs_remove(a, FILE1), UFSD_RC_OK, "the test file removed");
    ufsfree(&a);
    if (b) ufsfree(&b);
}

/* A job of test/stc/flock.sh.  Returns the job's CC. */
static int
job(UFS *ufs, const char *mode)
{
    UFSFILE *fp;
    time_t   t0;
    time_t   t1;
    int      rc;

    fp = ufs_fopen(ufs, FILEJOB, "a");
    if (!fp) {
        printf("TSTUFSLK: cannot open %s\n", FILEJOB);
        return 8;
    }

    if (strcmp(mode, "TRY") == 0) {
        rc = ufs_flock(fp, UFS_LOCK_EX | UFS_LOCK_NB);
        printf("TSTUFSLK TRY=%d\n", rc);
        if (rc == UFSD_RC_OK) printf("TSTUFSLK LOCKED\n");
        ufs_fclose(&fp);
        return 0;
    }
    if (strcmp(mode, "WAIT") == 0) {
        printf("TSTUFSLK WAITING\n");
        fflush(stdout);
        t0 = time(NULL);
        rc = ufs_flock(fp, UFS_LOCK_EX);
        t1 = time(NULL);
        printf("TSTUFSLK WAIT=%d SECONDS=%d\n", rc, (int)(t1 - t0));
        if (rc == UFSD_RC_OK) printf("TSTUFSLK LOCKED\n");
        ufs_fclose(&fp);
        return 0;
    }

    /* LOCKEND, HOLD, FOR, LATE: take the lock */
    rc = ufs_flock(fp, UFS_LOCK_EX | UFS_LOCK_NB);
    if (rc != UFSD_RC_OK) {
        printf("TSTUFSLK: lock refused, rc %d\n", rc);
        return 8;
    }
    printf("TSTUFSLK LOCKED\n");
    fflush(stdout);
    if (strcmp(mode, "FOR") == 0 || strcmp(mode, "LATE") == 0) {
        sleep(strcmp(mode, "FOR") == 0 ? HOLDSEC : LATESEC);
        rc = ufs_flock(fp, UFS_LOCK_UN);
        printf("TSTUFSLK UNLOCK=%d\n", rc);
        ufs_fclose(&fp);
        return rc == UFSD_RC_OK ? 0 : 8;
    }
    if (strcmp(mode, "HOLD") == 0) {
        printf("TSTUFSLK: waiting\n");
        fflush(stdout);
        sleep(900);
    }
    printf("TSTUFSLK: ends without unlock or close\n");
    return 0;                /* no ufs_flock(UN), ufs_fclose() or ufsfree() */
}

int
main(int argc, char **argv)
{
    UFS        *ufs;
    int         rc;
    const char *mode = (argc > 1) ? argv[1] : "RUN";

    rc = clib_apf_setup(argv[0]);
    if (rc) {
        printf("TSTUFSLK: APF setup failed, RC=%d\n", rc);
        return 8;
    }

    if (strcmp(mode, "RUN") == 0) {
        test_one_job();
        return mbt_test_summary("TSTUFSLK");
    }

    if (strcmp(mode, "TRY") != 0 && strcmp(mode, "WAIT") != 0
        && strcmp(mode, "LOCKEND") != 0 && strcmp(mode, "HOLD") != 0
        && strcmp(mode, "FOR") != 0 && strcmp(mode, "LATE") != 0) {
        printf("TSTUFSLK: unknown parameter %s\n", mode);
        return 8;
    }
    ufs = session();
    if (!ufs) {
        printf("TSTUFSLK: ufsnew() failed -- UFSD running?\n");
        return 8;
    }
    rc = job(ufs, mode);
    if (strcmp(mode, "LOCKEND") != 0 && strcmp(mode, "HOLD") != 0)
        ufsfree(&ufs);
    return rc;
}
