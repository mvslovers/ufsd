/* UFSNAMES - links, renames, times, totals, and a file that outlives its name. */
#include <stdio.h>
#include <string.h>
#include <mvs/apf.h>
#include <ext/time64.h>
#include "libufs.h"

#define DIR_NAME "/tmp/ufsnames"
#define FILE_A   DIR_NAME "/a.txt"
#define FILE_B   DIR_NAME "/b.txt"
#define FILE_C   DIR_NAME "/c.txt"

#define FILE_SIZE 16384U             /* four blocks of 4096 */

static char fill[FILE_SIZE];

static unsigned bfree(UFS *ufs)
{
    UFSSTATFS fs;

    return ufs_statfs(ufs, DIR_NAME, &fs) == 0 ? fs.bfree : 0;
}

static void links(UFS *ufs, const char *path)
{
    UFSDLIST st;
    int      rc = ufs_stat(ufs, path, &st);

    if (rc == 0)
        printf("stat    %-18s nlink=%u\n", path, (unsigned)st.nlink);
    else
        printf("stat    %-18s rc=%d\n", path, rc);
}

int main(int argc, char **argv)
{
    UFS      *ufs;
    UFSFILE  *fp;
    UFSDLIST  st;
    UFSSTATFS fs;
    mtime64_t t;
    char      line[80];
    unsigned  held;
    int       rc, i;

    (void)argc;
    if (clib_apf_setup(argv[0]) != 0) return 12;
    ufs = ufsnew();
    if (!ufs) return 12;

    ufs_mkdir(ufs, DIR_NAME);
    fp = ufs_fopen(ufs, FILE_A, "w");
    if (!fp) return 8;
    ufs_fputs("first line\n", fp);
    ufs_fputs("second line\n", fp);
    ufs_fsync(fp);
    memset(fill, 'x', sizeof(fill));
    ufs_fwrite(fill, 1, FILE_SIZE - 23U, fp);
    ufs_fclose(&fp);

    rc = ufs_statfs(ufs, DIR_NAME, &fs);
    printf("statfs  rc=%d bsize=%u blocks=%u bfree=%u files=%u ffree=%u\n",
           rc, fs.bsize, fs.blocks, fs.bfree, fs.files, fs.ffree);
    printf("statfs  namemax=%u rdonly=%u owner=%u\n", fs.namemax,
           (fs.flags & UFS_STFS_RDONLY) != 0, (fs.flags & UFS_STFS_OWNER) != 0);
    held = fs.bfree;

    /* A second name for the file, then a new name for that name. */
    printf("link    rc=%d\n", ufs_link(ufs, FILE_A, FILE_B));
    links(ufs, FILE_A);
    printf("rename  rc=%d\n", ufs_rename(ufs, FILE_B, FILE_C));
    links(ufs, FILE_B);
    links(ufs, FILE_C);

    /* A fixed modification time (milliseconds); the access time is now. */
    t.u64 = 1700000000000ULL;
    printf("utime   rc=%d\n", ufs_utime(ufs, FILE_A, NULL, &t));
    ufs_stat(ufs, FILE_C, &st);
    printf("mtime   %s", mctime64(&st.mtime));

    /* What a name cannot do. */
    printf("rename  to another filesystem rc=%d\n",
           ufs_rename(ufs, FILE_C, "/u/herc01/c.txt"));
    printf("link    to a directory rc=%d\n", ufs_link(ufs, DIR_NAME, "/tmp/d2"));
    printf("rename  over itself rc=%d\n", ufs_rename(ufs, FILE_C, FILE_A));

    /* A directory counts its subdirectories. */
    links(ufs, DIR_NAME);
    ufs_mkdir(ufs, DIR_NAME "/sub");
    links(ufs, DIR_NAME);
    ufs_rmdir(ufs, DIR_NAME "/sub");
    links(ufs, DIR_NAME);

    /* Open the file, remove both names, read on. */
    fp = ufs_fopen(ufs, FILE_A, "r");
    if (!fp) return 8;
    printf("remove  rc=%d\n", ufs_remove(ufs, FILE_A));
    printf("remove  rc=%d\n", ufs_remove(ufs, FILE_C));
    links(ufs, FILE_A);
    printf("blocks  free while open %u, before the remove %u\n",
           bfree(ufs), held);
    for (i = 0; i < 2 && ufs_fgets(line, sizeof(line), fp); i++)
        printf("read    %s", line);
    ufs_fclose(&fp);
    printf("blocks  free after the close %u\n", bfree(ufs));

    ufs_rmdir(ufs, DIR_NAME);
    ufsfree(&ufs);
    return 0;
}
