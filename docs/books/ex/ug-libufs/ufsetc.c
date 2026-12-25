/* UFSETC - write the files passwd and group into one directory.  Without a
** parameter the directory is /etc. */
#include <stdio.h>
#include <string.h>
#include "libufs.h"

static const char passwd[] =
    "root:x:0:0:root:/:\n"
    "nobody:x:65534:65534:nobody:/:\n"
    "IBMUSER:x:1000:100:IBMUSER:/u/ibmuser:\n"
    "MVSCE01:x:1001:100:MVSCE01:/u/mvsce01:\n";

static const char group[] =
    "root:x:0:root\n"
    "nobody:x:65534:\n"
    "users:x:100:IBMUSER,MVSCE01\n"
    "staff:x:50:IBMUSER\n";

static int put(UFS *ufs, const char *dir, const char *name, const char *text)
{
    char     path[64];
    UFSFILE *fp;
    INT32    n = (INT32)strlen(text);

    snprintf(path, sizeof path, "%s/%s", dir, name);
    fp = ufs_fopen(ufs, path, "w");
    if (!fp) {
        printf("%s: open rc=%d\n", path, ufs_last_rc(ufs));
        return 8;
    }
    if (ufs_fputs(text, fp) == n) ufs_fsync(fp);
    else                          n = -1;
    if (n < 0 || ufs_ferror(fp)) {
        printf("%s: write failed\n", path);
        ufs_fclose(&fp);
        return 8;
    }
    ufs_fclose(&fp);
    printf("%s: %d bytes\n", path, (int)n);
    return 0;
}

int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : "/etc";
    UFS *ufs = ufsnew();
    int  rc;

    if (!ufs) return 12;
    rc  = put(ufs, dir, "passwd", passwd);
    rc |= put(ufs, dir, "group", group);
    ufsfree(&ufs);
    return rc;
}
