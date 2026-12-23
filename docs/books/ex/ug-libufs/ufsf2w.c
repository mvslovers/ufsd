/* UFSF2W - write a disk of format 2: files, directories, names, space. */
#include <stdio.h>
#include <string.h>
#include <mvs/apf.h>
#include "libufs.h"

#define MOUNT_DIR "/F2W"

static void totals(UFS *ufs, const char *what)
{
    UFSSTATFS fs;
    int       rc = ufs_statfs(ufs, MOUNT_DIR, &fs);

    printf("statfs  %-7s rc=%d blocks=%u bfree=%u files=%u ffree=%u rdonly=%u\n",
           what, rc, fs.blocks, fs.bfree, fs.files, fs.ffree,
           (fs.flags & UFS_STFS_RDONLY) != 0);
}

static void show(UFS *ufs, const char *path)
{
    UFSDLIST st;

    if (ufs_lstat(ufs, path, &st) == 0)
        printf("stat    %s %-3s %-3s %7u %s\n",
               st.attr, st.owner, st.group, st.filesize, path);
    else
        printf("stat    %s rc=%d\n", path, ufs_last_rc(ufs));
}

int main(int argc, char **argv)
{
    UFS      *ufs;
    UFSFILE  *fp;
    UFSDDESC *dd;
    UFSDLIST *e;
    unsigned char block[4096];
    char      longname[101];
    char      path[160];
    unsigned  total;
    unsigned  n;
    int       rc;

    (void)argc;
    if (clib_apf_setup(argv[0]) != 0) return 12;
    ufs = ufsnew();
    if (!ufs) return 12;

    totals(ufs, "start");

    /* A directory and a file in it. */
    printf("mkdir   rc=%d\n", ufs_mkdir(ufs, MOUNT_DIR "/docs"));
    fp = ufs_fopen(ufs, MOUNT_DIR "/docs/hello.txt", "w");
    if (!fp) {
        printf("fopen w rc=%d\n", ufs_last_rc(ufs));
        ufsfree(&ufs);
        return 8;
    }
    ufs_fputs("Hello from libufs\n", fp);
    ufs_fputs("second line\n", fp);
    ufs_fclose(&fp);
    show(ufs, MOUNT_DIR "/docs");
    show(ufs, MOUNT_DIR "/docs/hello.txt");

    /* A name of 100 characters, a rename, a symbolic link. */
    memset(longname, 'n', 100);
    longname[100] = '\0';
    strcpy(path, MOUNT_DIR "/docs/");
    strcat(path, longname);
    fp = ufs_fopen(ufs, path, "w");
    printf("fopen w long name rc=%d\n", fp ? 0 : ufs_last_rc(ufs));
    if (fp) ufs_fclose(&fp);
    printf("rename  rc=%d\n", ufs_rename(ufs, MOUNT_DIR "/docs/hello.txt",
                                         MOUNT_DIR "/docs/greeting.txt"));
    printf("symlink rc=%d\n", ufs_symlink(ufs, "greeting.txt",
                                          MOUNT_DIR "/docs/latest"));

    dd = ufs_diropen(ufs, MOUNT_DIR "/docs", NULL);
    if (dd) {
        while ((e = ufs_dirread(dd)) != NULL) {
            if (strcmp(e->name, ".") == 0 || strcmp(e->name, "..") == 0)
                continue;
            printf("entry   %s %-3s %-3s %7u %.20s%s\n", e->attr, e->owner,
                   e->group, e->filesize, e->name,
                   strlen(e->name) > 20 ? "..." : "");
        }
        ufs_dirclose(&dd);
    }

    /* A file made shorter: the handle that wrote it sets its length. */
    fp = ufs_fopen(ufs, MOUNT_DIR "/docs/notes.txt", "w");
    if (fp) {
        ufs_fputs("0123456789012345678901234567\n", fp);
        printf("ftrunc  rc=%d\n", ufs_ftruncate(fp, 5));
        ufs_fclose(&fp);
    }
    show(ufs, MOUNT_DIR "/docs/notes.txt");

    /* Fill the disk until it says no. */
    memset(block, 'x', sizeof block);
    fp = ufs_fopen(ufs, MOUNT_DIR "/fill.bin", "w");
    total = 0;
    while (fp) {
        n = ufs_fwrite(block, 1, sizeof block, fp);
        total += n;
        if (n < sizeof block) break;
    }
    if (fp) {
        rc = ufs_ferror(fp);
        printf("fill    %u bytes written, then error %d\n", total, rc);
        ufs_fclose(&fp);
    }
    totals(ufs, "full");
    printf("remove  rc=%d\n", ufs_remove(ufs, MOUNT_DIR "/fill.bin"));
    totals(ufs, "removed");

    ufsfree(&ufs);
    return 0;
}
