/* UFSETC - write /etc/passwd and /etc/group of the file system mounted at /etc. */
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

static int put(UFS *ufs, const char *path, const char *text)
{
    UFSFILE *fp = ufs_fopen(ufs, path, "w");
    INT32    n  = (INT32)strlen(text);

    if (!fp) {
        printf("%s: open rc=%d\n", path, ufs_last_rc(ufs));
        return 8;
    }
    if (ufs_fputs(text, fp) != n) {
        printf("%s: write failed\n", path);
        ufs_fclose(&fp);
        return 8;
    }
    ufs_fclose(&fp);
    printf("%s: %d bytes\n", path, (int)n);
    return 0;
}

int main(void)
{
    UFS *ufs = ufsnew();
    int  rc;

    if (!ufs) return 12;
    rc  = put(ufs, "/etc/passwd", passwd);
    rc |= put(ufs, "/etc/group", group);
    ufsfree(&ufs);
    return rc;
}
