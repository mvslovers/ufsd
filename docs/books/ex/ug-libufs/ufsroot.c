/* UFSROOT - make a directory writable for everybody, with the sticky bit
** (rwxrwxrwt), and say what it looks like afterwards.
** The program is authorized, so it can act as root (uid 0) for this one call.
** PARM=the path of the directory. */
#include <stdio.h>
#include <mvs/apf.h>
#include "libufs.h"

static void show(UFS *ufs, const char *when, const char *path)
{
    UFSDLIST st;
    int      rc = ufs_stat(ufs, path, &st);

    if (rc == 0)
        printf("%-7s %s %-5s %-5s %s\n", when, st.attr, st.owner, st.group, path);
    else
        printf("%-7s stat rc=%d\n", when, rc);
}

int main(int argc, char **argv)
{
    UFS *ufs;
    int  rc;

    if (argc < 2 || clib_apf_setup(argv[0]) != 0) return 12;
    ufs = ufsnew();
    if (!ufs) return 12;

    show(ufs, "before", argv[1]);

    rc = ufs_chmod(ufs, argv[1], 01777);
    printf("chmod   rc=%d (the caller is nobody)\n", rc);

    rc = ufs_setids(ufs, "root", NULL, 0, 0, NULL, 0);
    if (rc != 0) {
        printf("setids  rc=%d\n", rc);
        ufsfree(&ufs);
        return 8;
    }
    rc = ufs_chmod(ufs, argv[1], 01777);
    printf("chmod   rc=%d (the caller is root)\n", rc);

    show(ufs, "after", argv[1]);
    ufsfree(&ufs);
    return rc == 0 ? 0 : 8;
}
