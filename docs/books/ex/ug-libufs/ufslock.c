/* UFSLOCK - a lock on the whole of a file.
** PARM=HOLD n   create /tmp/ufslock.txt, lock it and keep the lock n seconds
** PARM=TRY      ask for the lock and do not wait
** PARM=WAIT     ask for the lock and wait for it */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "libufs.h"

#define NAME "/tmp/ufslock.txt"

int main(int argc, char **argv)
{
    UFS     *ufs;
    UFSFILE *fp;
    time_t   t0;
    int      rc;
    const char *how = argc > 1 ? argv[1] : "TRY";

    ufs = ufsnew();
    if (!ufs) return 12;
    fp = ufs_fopen(ufs, NAME, strcmp(how, "HOLD") == 0 ? "w" : "r");
    if (!fp) {
        printf("fopen   rc=%d\n", ufs_last_rc(ufs));
        return 8;
    }

    t0 = time(NULL);
    if (strcmp(how, "TRY") == 0)
        rc = ufs_flock(fp, UFS_LOCK_EX | UFS_LOCK_NB);
    else
        rc = ufs_flock(fp, UFS_LOCK_EX);
    printf("%-5s   flock rc=%d after %d seconds\n",
           how, rc, (int)(time(NULL) - t0));

    if (rc == 0 && strcmp(how, "HOLD") == 0) {
        sleep(argc > 2 ? atoi(argv[2]) : 20);
        printf("HOLD    unlock rc=%d\n", ufs_flock(fp, UFS_LOCK_UN));
    }
    ufs_fclose(&fp);
    ufsfree(&ufs);
    return rc == 0 ? 0 : 4;
}
