/* UFSDIRAT - work on the entries of a directory that is open. */
#include <stdio.h>
#include "libufs.h"

#define TOP   "/tmp/ufsdirat"
#define INBOX TOP "/inbox"
#define OLD   TOP "/inbox.old"

static void put(UFS *ufs, const char *path)
{
    UFSFILE *fp = ufs_fopen(ufs, path, "w");

    if (fp) {
        ufs_fputs("data\n", fp);
        ufs_fclose(&fp);
    }
}

/* Is the name there?  0 yes, 28 no. */
static int look(UFS *ufs, const char *path)
{
    UFSDLIST st;

    return ufs_lstat(ufs, path, &st);
}

/* The result of a call that returns a directory handle.  ufs_last_rc
** is read after a NULL only. */
static void opened(UFS *ufs, const char *what, UFSDDESC **d)
{
    UFSDLIST *e;

    if (!*d) {
        printf("%-24s rc=%d\n", what, ufs_last_rc(ufs));
        return;
    }
    printf("%-24s open:", what);
    while ((e = ufs_dirread(*d)) != NULL)
        printf(" %s", e->name);
    printf("\n");
    ufs_dirclose(d);
}

static void tidy(UFS *ufs)
{
    ufs_remove(ufs, OLD "/a.txt");
    ufs_remove(ufs, OLD "/b.txt");
    ufs_remove(ufs, OLD "/link");
    ufs_rmdir(ufs, OLD "/empty");
    ufs_rmdir(ufs, OLD);
    ufs_remove(ufs, INBOX "/a.txt");
    ufs_remove(ufs, INBOX "/b.txt");
    ufs_remove(ufs, INBOX "/link");
    ufs_rmdir(ufs, INBOX "/empty");
    ufs_rmdir(ufs, INBOX);
    ufs_remove(ufs, TOP "/to-inbox");
    ufs_rmdir(ufs, TOP);
}

int main(void)
{
    UFS      *ufs;
    UFS      *other;
    UFSDDESC *dir;
    UFSDDESC *root;
    UFSDDESC *d;
    int       rc;

    ufs = ufsnew();
    if (!ufs) {
        printf("ufsnew failed: is UFSD running?\n");
        return 12;
    }

    tidy(ufs);
    ufs_mkdir(ufs, TOP);
    ufs_mkdir(ufs, INBOX);
    ufs_mkdir(ufs, INBOX "/empty");
    put(ufs, INBOX "/a.txt");
    put(ufs, INBOX "/b.txt");
    ufs_symlink(ufs, "empty", INBOX "/link");
    ufs_symlink(ufs, "inbox", TOP "/to-inbox");

    /* A link in the last name: ufs_ldiropen does not follow it. */
    d = ufs_ldiropen(ufs, TOP "/to-inbox");
    opened(ufs, "ldiropen to-inbox", &d);
    d = ufs_diropen(ufs, TOP "/to-inbox", NULL);
    opened(ufs, "diropen  to-inbox", &d);

    /* Open the directory once.  The calls below name it by this handle. */
    dir = ufs_ldiropen(ufs, INBOX);
    if (!dir) {
        printf("%-24s rc=%d\n", "ldiropen inbox", ufs_last_rc(ufs));
        tidy(ufs);
        ufsfree(&ufs);
        return 8;
    }

    /* The directory gets another name and a new one takes the old name. */
    ufs_rename(ufs, INBOX, OLD);
    ufs_mkdir(ufs, INBOX);
    put(ufs, INBOX "/a.txt");

    rc = ufs_removeat(ufs, dir, "a.txt");
    printf("%-24s rc=%d\n", "removeat a.txt", rc);
    printf("%-24s rc=%d\n", "  lstat inbox.old/a.txt",
           look(ufs, OLD "/a.txt"));
    printf("%-24s rc=%d\n", "  lstat inbox/a.txt",
           look(ufs, INBOX "/a.txt"));

    d = ufs_diropenat(ufs, dir, "empty");
    opened(ufs, "diropenat empty", &d);
    d = ufs_diropenat(ufs, dir, "link");
    opened(ufs, "diropenat link", &d);

    printf("%-24s rc=%d\n", "rmdirat link",
           ufs_rmdirat(ufs, dir, "link"));
    printf("%-24s rc=%d\n", "removeat link",
           ufs_removeat(ufs, dir, "link"));
    printf("%-24s rc=%d\n", "  lstat inbox.old/empty",
           look(ufs, OLD "/empty"));
    printf("%-24s rc=%d\n", "removeat empty",
           ufs_removeat(ufs, dir, "empty"));
    printf("%-24s rc=%d\n", "rmdirat empty",
           ufs_rmdirat(ufs, dir, "empty"));

    /* A name is one entry, not a path. */
    printf("%-24s rc=%d\n", "removeat ../inbox/a.txt",
           ufs_removeat(ufs, dir, "../inbox/a.txt"));

    /* A mount point: /tmp is one. */
    root = ufs_ldiropen(ufs, "/");
    if (root) {
        d = ufs_diropenat(ufs, root, "tmp");
        opened(ufs, "diropenat / tmp", &d);
        printf("%-24s rc=%d\n", "rmdirat / tmp",
               ufs_rmdirat(ufs, root, "tmp"));
        ufs_dirclose(&root);
    }

    /* A handle belongs to the session that opened it. */
    other = ufsnew();
    if (other) {
        printf("%-24s rc=%d\n", "removeat, other session",
               ufs_removeat(other, dir, "b.txt"));
        ufsfree(&other);
    }

    ufs_dirclose(&dir);
    printf("%-24s rc=%d\n", "removeat, closed handle",
           ufs_removeat(ufs, dir, "b.txt"));

    tidy(ufs);
    ufsfree(&ufs);
    return 0;
}
