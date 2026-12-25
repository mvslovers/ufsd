/* UFSLS - list a directory tree of UFSD. */
#include <stdio.h>
#include <string.h>
#include <mvs/apf.h>
#include "libufs.h"

static void list(UFS *ufs, const char *dir)
{
    UFSDDESC  *dd;
    UFSDLIST  *e;
    char       path[256];

    dd = ufs_diropen(ufs, dir, NULL);
    if (!dd) {
        printf("diropen %s rc=%d\n", dir, ufs_last_rc(ufs));
        return;
    }
    while ((e = ufs_dirread(dd)) != NULL) {
        if (strcmp(e->name, ".") == 0 || strcmp(e->name, "..") == 0)
            continue;
        printf("%s %-8s %-8s %8u %s/%s\n", e->attr, e->owner, e->group,
               e->filesize, dir, e->name);
        if (e->attr[0] == 'd' && strlen(dir) + strlen(e->name) < sizeof path - 2) {
            sprintf(path, "%s/%s", dir, e->name);
            list(ufs, path);
        }
    }
    ufs_dirclose(&dd);
}

int main(int argc, char **argv)
{
    UFS *ufs;

    if (argc > 2 || clib_apf_setup(argv[0]) != 0) return 12;
    ufs = ufsnew();
    if (!ufs) {
        printf("ufsnew failed: is UFSD running?\n");
        return 12;
    }
    list(ufs, argc == 2 ? argv[1] : "/");
    ufsfree(&ufs);
    return 0;
}
