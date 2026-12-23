/* UFSLS - list /F2R/lost+found. */
#include <stdio.h>
#include <string.h>
#include <mvs/apf.h>
#include "libufs.h"

#define DIR_NAME "/F2R/lost+found"

int main(int argc, char **argv)
{
    UFS       *ufs;
    UFSDDESC  *dd;
    UFSDLIST  *e;

    (void)argc;
    if (clib_apf_setup(argv[0]) != 0) return 12;
    ufs = ufsnew();
    if (!ufs) return 12;

    dd = ufs_diropen(ufs, DIR_NAME, NULL);
    if (!dd) {
        printf("diropen rc=%d\n", ufs_last_rc(ufs));
        ufsfree(&ufs);
        return 8;
    }
    while ((e = ufs_dirread(dd)) != NULL)
        printf("entry   %s %-3s %-3s %7u %s\n", e->attr, e->owner, e->group,
               e->filesize, e->name);
    ufs_dirclose(&dd);

    ufsfree(&ufs);
    return 0;
}
