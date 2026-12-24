#include <stdio.h>
#include <errno.h>
#include "libufs.h"
int main(void)
{
    UFS *ufs;
    errno = 0;
    ufs = ufsnew();
    printf("ufsnew %s, errno=%d\n", ufs ? "ok" : "NULL", errno);
    return ufs ? 0 : 12;
}
