/* TSTUFSSO.C - the session of a job that is gone, against a running server (#228)
**
** MVS-only, and not a test that decides anything by itself: test/stc/sesprune.sh
** submits it as several jobs, one parameter each, and judges what the server's
** console and the free block count say between them.  `mbt test --mvs` runs it
** with the parameter SKIP, which does nothing; that run only puts the load
** module into the test library.
**
**   LEAK   opens a session, makes a file of about 40 KB, takes its name away
**          and ends normally -- without ufs_fclose() and without ufsfree().
**          The job ends, the initiator keeps its address space, and the
**          session stays in the server with the file open.
**   HOLD   the same, then waits (up to 15 minutes) so that the job can be
**          cancelled.  A job that returns from the wait ends like LEAK.
**   FREE   opens a session, prints the free block count of /u/ibmuser as
**          "TSTUFSSO FREE=n", and closes the session properly.
**
** The file is made in /u/ibmuser, the working area of a standard UFSD.  The
** one block count that matters is printed as "TSTUFSSO BFREE=n" at the start
** and "TSTUFSSO USED=n" after the file is written: the blocks the file holds.
*/

#include <mbtcheck.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <mvs/apf.h>
#include "libufs.h"

#define HOME   "/u/ibmuser"
#define FILE_  HOME "/SESPRUNE"
#define OWNER  "IBMUSER"
#define SIZE   40000U

static unsigned
free_blocks(UFS *ufs)
{
    UFSSTATFS s;

    if (ufs_statfs(ufs, HOME, &s) != UFSD_RC_OK) return 0xFFFFFFFFU;
    return s.bfree;
}

/* Make the file, write SIZE bytes, take the name away.  The handle is left
** open on purpose: it is what this program exists to leave behind. */
static int
leave_file(UFS *ufs)
{
    UFSFILE *fp;
    char     buf[1000];
    unsigned off, before, after;

    (void)ufs_remove(ufs, FILE_);
    before = free_blocks(ufs);
    printf("TSTUFSSO BFREE=%u\n", before);

    fp = ufs_fopen(ufs, FILE_, "w");
    if (!fp) {
        printf("TSTUFSSO: cannot create %s\n", FILE_);
        return 8;
    }
    memset(buf, 'S', sizeof buf);
    for (off = 0; off < SIZE; off += (unsigned)sizeof buf) {
        if (ufs_fwrite(buf, 1, sizeof buf, fp) != sizeof buf) {
            printf("TSTUFSSO: write failed at %u\n", off);
            return 8;
        }
    }
    if (ufs_remove(ufs, FILE_) != UFSD_RC_OK) {
        printf("TSTUFSSO: cannot remove the name\n");
        return 8;
    }
    after = free_blocks(ufs);
    printf("TSTUFSSO USED=%u\n", before - after);
    return 0;
}

int
main(int argc, char **argv)
{
    UFS        *ufs;
    int         rc;
    const char *mode = (argc > 1) ? argv[1] : "SKIP";

    if (strcmp(mode, "SKIP") == 0) {
        printf("TSTUFSSO: skipped, run by test/stc/sesprune.sh\n");
        CHECK(1, "loaded");
        return mbt_test_summary("TSTUFSSO");
    }

    rc = clib_apf_setup(argv[0]);
    if (rc) {
        printf("TSTUFSSO: APF setup failed, RC=%d\n", rc);
        return 8;
    }
    ufs = ufsnew();
    if (!ufs) {
        printf("TSTUFSSO: ufsnew() failed -- UFSD running?\n");
        return 8;
    }
    (void)ufs_setuser(ufs, OWNER, "SYS1");

    if (strcmp(mode, "FREE") == 0) {
        printf("TSTUFSSO FREE=%u\n", free_blocks(ufs));
        ufsfree(&ufs);
        return 0;
    }

    if (strcmp(mode, "LEAK") != 0 && strcmp(mode, "HOLD") != 0) {
        printf("TSTUFSSO: unknown parameter %s\n", mode);
        ufsfree(&ufs);
        return 8;
    }

    rc = leave_file(ufs);
    if (rc) return rc;
    if (strcmp(mode, "HOLD") == 0) {
        printf("TSTUFSSO: waiting\n");
        fflush(stdout);
        sleep(900);
    }
    printf("TSTUFSSO: ends without closing\n");
    return 0;                /* no ufs_fclose(), no ufsfree() */
}
