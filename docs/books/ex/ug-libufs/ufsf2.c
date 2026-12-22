/* UFSF2 - list a disk of format 2, read files on it, and try to change it. */
#include <stdio.h>
#include <string.h>
#include <mvs/apf.h>
#include <ext/time64.h>
#include "libufs.h"

#define MOUNT_DIR "/f2"

int main(int argc, char **argv)
{
    UFS       *ufs;
    UFSFILE   *fp;
    UFSDDESC  *dd;
    UFSDLIST  *e;
    UFSDLIST   st;
    UFSSTATFS  fs;
    unsigned char buf[4096];
    char       longname[UFS_FNAME_MAX + 1];
    char       path[UFS_FNAME_MAX + 32];
    unsigned   n;
    unsigned   total;
    int        rc;

    (void)argc;
    longname[0] = '\0';
    if (clib_apf_setup(argv[0]) != 0) return 12;
    ufs = ufsnew();
    if (!ufs) return 12;

    /* The disk: its size, its longest name, and whether it is read only. */
    rc = ufs_statfs(ufs, MOUNT_DIR, &fs);
    printf("statfs  rc=%d bsize=%u blocks=%u bfree=%u namemax=%u rdonly=%u\n",
           rc, fs.bsize, fs.blocks, fs.bfree, fs.namemax,
           (fs.flags & UFS_STFS_RDONLY) != 0);

    /* The root directory of the disk. */
    dd = ufs_diropen(ufs, MOUNT_DIR, NULL);
    if (!dd) {
        printf("diropen rc=%d\n", ufs_last_rc(ufs));
        ufsfree(&ufs);
        return 8;
    }
    while ((e = ufs_dirread(dd)) != NULL) {
        if (strcmp(e->name, ".") == 0 || strcmp(e->name, "..") == 0)
            continue;
        printf("entry   %s %-4s %-4s %8u %s\n",
               e->attr, e->owner, e->group, e->filesize, e->name);
    }
    ufs_dirclose(&dd);

    /* A small file and a large one. The bytes are what the disk holds. */
    if (ufs_stat(ufs, MOUNT_DIR "/hello.txt", &st) == 0)
        printf("stat    hello.txt %u bytes, mtime %s", st.filesize,
               mctime64(&st.mtime));
    fp = ufs_fopen(ufs, MOUNT_DIR "/hello.txt", "r");
    if (fp) {
        n = ufs_fread(buf, 1, sizeof buf, fp);
        printf("read    hello.txt %u bytes, the first is %02X\n", n, buf[0]);
        ufs_fclose(&fp);
    }
    fp = ufs_fopen(ufs, MOUNT_DIR "/huge.bin", "r");
    if (fp) {
        total = 0;
        while ((n = ufs_fread(buf, 1, sizeof buf, fp)) > 0)
            total += n;
        printf("read    huge.bin %u bytes\n", total);
        ufs_fclose(&fp);
    }

    /* A name of 255 characters: print its length, then ask for its size. */
    dd = ufs_diropen(ufs, MOUNT_DIR "/long", NULL);
    if (dd) {
        while ((e = ufs_dirread(dd)) != NULL)
            if (e->name[0] != '.' && strlen(e->name) > 59) {
                strcpy(longname, e->name);
                printf("long    %s %u characters\n", e->attr,
                       (unsigned)strlen(longname));
                break;
            }
        ufs_dirclose(&dd);
    }
    if (longname[0]) {
        /* The file is reached by its name from the directory it is in ... */
        if (ufs_chgdir(ufs, MOUNT_DIR "/long") == 0
            && ufs_stat(ufs, longname, &st) == 0)
            printf("stat    %u bytes, relative path\n", st.filesize);
        /* ... but not by the whole path: that is over 255 characters. */
        strcpy(path, MOUNT_DIR "/long/");
        strcat(path, longname);
        printf("stat    absolute path of %u characters rc=%d\n",
               (unsigned)strlen(path), ufs_stat(ufs, path, &st));
    }

    /* Nothing can be changed. */
    fp = ufs_fopen(ufs, MOUNT_DIR "/new.txt", "w");
    printf("fopen w rc=%d\n", fp ? 0 : ufs_last_rc(ufs));
    if (fp) ufs_fclose(&fp);
    printf("mkdir   rc=%d\n", ufs_mkdir(ufs, MOUNT_DIR "/newdir"));

    ufsfree(&ufs);
    return 0;
}
