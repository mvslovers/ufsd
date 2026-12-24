/* UFSASMA - a C main program calls an assembler routine that calls libufs. */
#include <stdio.h>
#include "libufs.h"

int asmput(UFS *ufs, const char *path, const char *text) asm("ASMPUT");

int main(void)
{
    UFS     *ufs;
    UFSFILE *fp;
    char     line[80];
    int      rc;

    ufs = ufsnew();
    if (!ufs) return 12;

    rc = asmput(ufs, "/tmp/asm.txt", "written by assembler\n");
    printf("asmput rc=%d\n", rc);

    fp = ufs_fopen(ufs, "/tmp/asm.txt", "r");
    if (fp) {
        while (ufs_fgets(line, sizeof(line), fp))
            printf("read    %s", line);
        ufs_fclose(&fp);
    }
    ufs_remove(ufs, "/tmp/asm.txt");
    ufsfree(&ufs);
    return rc;
}
