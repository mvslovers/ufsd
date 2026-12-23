/* UFSMKLF - make /lost+found on a mounted disk. */
#include <stdio.h>
#include <mvs/apf.h>
#include "libufs.h"

#define MOUNT_DIR "/F2W"

int main(int argc, char **argv)
{
    UFS *ufs;
    int  rc;

    (void)argc;
    if (clib_apf_setup(argv[0]) != 0) return 12;
    ufs = ufsnew();
    if (!ufs) return 12;

    rc = ufs_mkdir(ufs, MOUNT_DIR "/lost+found");
    printf("mkdir   %s rc=%d\n", MOUNT_DIR "/lost+found", rc);

    ufsfree(&ufs);
    return rc == 0 ? 0 : 8;
}
