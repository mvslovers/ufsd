/* UFSSYM - make, read, follow and remove symbolic links through UFSD. */
#include <stdio.h>
#include <string.h>
#include <mvs/apf.h>
#include "libufs.h"

#define DIR_NAME "/tmp/symdemo"

static void show(const char *label, const UFSDLIST *e)
{
    printf("%-7s %s %-8s %6u %s\n",
           label, e->attr, e->owner, e->filesize, e->name);
}

static void put(UFS *ufs, const char *path, const char *text)
{
    UFSFILE *fp = ufs_fopen(ufs, path, "w");

    if (!fp) {
        printf("fopen w %s failed, rc=%d\n", path, ufs_last_rc(ufs));
        return;
    }
    ufs_fputs(text, fp);
    ufs_fsync(fp);
    ufs_fclose(&fp);
}

static void cat(UFS *ufs, const char *path)
{
    UFSFILE *fp = ufs_fopen(ufs, path, "r");
    char     line[80];

    if (!fp) {
        printf("open    %s: NULL, rc=%d\n", path, ufs_last_rc(ufs));
        return;
    }
    while (ufs_fgets(line, sizeof(line), fp))
        printf("open    %s: %s", path, line);
    ufs_fclose(&fp);
}

int main(int argc, char **argv)
{
    UFS      *ufs;
    UFSDDESC *dd;
    UFSDLIST *e;
    UFSDLIST  st;
    char      target[16];
    int       rc;

    (void)argc;
    if (clib_apf_setup(argv[0]) != 0) {
        printf("not authorized: cannot call UFSD\n");
        return 12;
    }
    ufs = ufsnew();
    if (!ufs) {
        printf("ufsnew failed: is UFSD running?\n");
        return 12;
    }

    ufs_mkdir(ufs, DIR_NAME);
    put(ufs, DIR_NAME "/data.txt", "Hello through a link\n");

    /* A relative target is read from the directory of the link. */
    rc = ufs_symlink(ufs, "data.txt", DIR_NAME "/short");
    printf("symlink short -> data.txt          rc=%d\n", rc);
    /* An absolute target starts at the root of the tree. */
    rc = ufs_symlink(ufs, DIR_NAME, DIR_NAME "/home");
    printf("symlink home  -> %s  rc=%d\n", DIR_NAME, rc);
    /* The target is not looked at: nothing is called "nowhere". */
    rc = ufs_symlink(ufs, "nowhere", DIR_NAME "/dangling");
    printf("symlink dangling -> nowhere        rc=%d\n", rc);
    /* A link to itself. */
    rc = ufs_symlink(ufs, "loop", DIR_NAME "/loop");
    printf("symlink loop -> loop               rc=%d\n", rc);
    /* A name that exists, link or not, is not made again. */
    rc = ufs_symlink(ufs, "other", DIR_NAME "/short");
    printf("symlink short again                rc=%d\n", rc);

    dd = ufs_diropen(ufs, DIR_NAME, NULL);
    if (dd) {
        while ((e = ufs_dirread(dd)) != NULL)
            show("entry", e);
        ufs_dirclose(&dd);
    }

    rc = ufs_readlink(ufs, DIR_NAME "/short", target, sizeof(target));
    printf("readlink short                     rc=%d target=\"%s\"\n",
           rc, rc == 0 ? target : "");
    rc = ufs_readlink(ufs, DIR_NAME "/home", target, 8);
    printf("readlink home, 8 bytes             rc=%d\n", rc);
    rc = ufs_readlink(ufs, DIR_NAME "/data.txt", target, sizeof(target));
    printf("readlink data.txt                  rc=%d\n", rc);

    if (ufs_stat(ufs, DIR_NAME "/short", &st) == 0)  show("stat", &st);
    if (ufs_lstat(ufs, DIR_NAME "/short", &st) == 0) show("lstat", &st);

    cat(ufs, DIR_NAME "/short");
    cat(ufs, DIR_NAME "/home/home/home/data.txt");

    rc = ufs_stat(ufs, DIR_NAME "/dangling", &st);
    printf("stat    dangling                   rc=%d\n", rc);
    rc = ufs_lstat(ufs, DIR_NAME "/dangling", &st);
    printf("lstat   dangling                   rc=%d\n", rc);
    rc = ufs_stat(ufs, DIR_NAME "/loop", &st);
    printf("stat    loop                       rc=%d\n", rc);

    /* ufs_remove removes the link and leaves the file alone. */
    rc = ufs_remove(ufs, DIR_NAME "/short");
    printf("remove  short                      rc=%d\n", rc);
    rc = ufs_stat(ufs, DIR_NAME "/data.txt", &st);
    printf("stat    data.txt                   rc=%d\n", rc);

    ufs_remove(ufs, DIR_NAME "/home");
    ufs_remove(ufs, DIR_NAME "/dangling");
    ufs_remove(ufs, DIR_NAME "/loop");
    ufs_remove(ufs, DIR_NAME "/data.txt");
    rc = ufs_rmdir(ufs, DIR_NAME);
    printf("rmdir   %s               rc=%d\n", DIR_NAME, rc);
    ufsfree(&ufs);
    return 0;
}
