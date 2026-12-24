/* UFSWHO - who UFSD takes the program for, and what that lets it do.
** Run it with no parameter (not authorized) and with PARM=AUTH (authorized). */
#include <stdio.h>
#include <string.h>
#include <mvs/apf.h>
#include "libufs.h"

static void who(UFS *ufs, const char *when)
{
    UFS_USER u;
    unsigned i;
    int      rc = ufs_getuser(ufs, &u);

    printf("%-8s getuser rc=%d uid=%u gid=%u source=%u owner=%s",
           when, rc, u.uid, u.gid, u.source, u.owner[0] ? u.owner : "-");
    printf(" groups=");
    for (i = 0; i < u.ngroups; i++)
        printf("%s%u", i ? "," : "", u.groups[i]);
    printf("%s\n", u.ngroups ? "" : "-");
}

static void try_mkdir(UFS *ufs, const char *path)
{
    printf("mkdir %-20s rc=%d\n", path, ufs_mkdir(ufs, path));
}

int main(int argc, char **argv)
{
    UFS     *ufs;
    unsigned extra[2] = { 50, 60 };

    if (argc > 1 && strcmp(argv[1], "AUTH") == 0 &&
        clib_apf_setup(argv[0]) != 0) return 12;
    ufs = ufsnew();
    if (!ufs) return 12;

    who(ufs, "open");
    try_mkdir(ufs, "/u/ibmuser/ufswho");
    try_mkdir(ufs, "/u/mvsce01/ufswho");

    printf("setuser IBMUSER rc=%d\n", ufs_setuser(ufs, "IBMUSER", NULL));
    who(ufs, "setuser");
    try_mkdir(ufs, "/u/ibmuser/ufswho2");

    printf("setids IBMUSER rc=%d\n",
           ufs_setids(ufs, "IBMUSER", NULL, 2000, 200, extra, 2));
    who(ufs, "setids");

    ufs_rmdir(ufs, "/u/ibmuser/ufswho");
    ufs_rmdir(ufs, "/u/ibmuser/ufswho2");
    ufsfree(&ufs);
    return 0;
}
