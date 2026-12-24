/* UFSMODE - permission bits and owners: ufs_set_create_perm, ufs_chmod,
** ufs_chown, and what the permission check does with them.
** No parameter: the program is the user of its job.
** PARM=AUTH: the program is authorized and plays three other users. */
#include <stdio.h>
#include <string.h>
#include <mvs/apf.h>
#include "libufs.h"

#define DIR  "/tmp/ufsmode"
#define NOTE "/tmp/ufsmode/note.txt"

static void who(UFS *ufs)
{
    UFS_USER u;

    ufs_getuser(ufs, &u);
    printf("who     uid=%u gid=%u owner=%s\n",
           u.uid, u.gid, u.owner[0] ? u.owner : "-");
}

static void show(UFS *ufs)
{
    UFSDLIST st;

    if (ufs_stat(ufs, NOTE, &st) == 0)
        printf("stat    %s %-5s %-5s note.txt\n", st.attr, st.owner, st.group);
    else
        printf("stat    rc=%d\n", ufs_last_rc(ufs));
}

static void try_open(UFS *ufs, const char *how)
{
    UFSFILE *fp = ufs_fopen(ufs, NOTE, how);

    printf("fopen   \"%s\" rc=%d\n", how, fp ? 0 : ufs_last_rc(ufs));
    if (fp) ufs_fclose(&fp);
}

int main(int argc, char **argv)
{
    UFS     *ufs;
    UFSFILE *fp;
    unsigned grp[1] = { 100 };
    int      play = argc > 1 && strcmp(argv[1], "AUTH") == 0;

    if (play && clib_apf_setup(argv[0]) != 0) return 12;
    ufs = ufsnew();
    if (!ufs) return 12;
    if (play) ufs_setuser(ufs, "IBMUSER", NULL);
    who(ufs);

    ufs_mkdir(ufs, DIR);
    ufs_set_create_perm(ufs, 0640);
    fp = ufs_fopen(ufs, NOTE, "w");
    if (!fp) {
        printf("fopen   \"w\" rc=%d\n", ufs_last_rc(ufs));
        return 8;
    }
    ufs_fputs("hello\n", fp);
    ufs_fclose(&fp);
    show(ufs);

    printf("chmod   0000 rc=%d\n", ufs_chmod(ufs, NOTE, 0));
    show(ufs);
    try_open(ufs, "r");
    printf("chmod   0644 rc=%d\n", ufs_chmod(ufs, NOTE, 0644));
    try_open(ufs, "r");
    printf("chown   uid 2000 rc=%d\n", ufs_chown(ufs, NOTE, 2000, UFS_NOID));
    printf("chown   gid 999  rc=%d\n", ufs_chown(ufs, NOTE, UFS_NOID, 999));
    printf("chown   gid 100  rc=%d\n", ufs_chown(ufs, NOTE, UFS_NOID, 100));

    if (play) {
        printf("chmod   0640 rc=%d\n", ufs_chmod(ufs, NOTE, 0640));

        ufs_setids(ufs, "ALICE", NULL, 2000, 200, NULL, 0);
        who(ufs);
        try_open(ufs, "r");
        printf("chmod   0600 rc=%d\n", ufs_chmod(ufs, NOTE, 0600));

        ufs_setids(ufs, "BOB", NULL, 2001, 200, grp, 1);
        who(ufs);
        try_open(ufs, "r");
        try_open(ufs, "w");

        ufs_setids(ufs, "ROOT", NULL, 0, 0, NULL, 0);
        who(ufs);
        ufs_chmod(ufs, NOTE, 0);
        try_open(ufs, "r");

        ufs_setuser(ufs, "IBMUSER", NULL);
    }

    ufs_chmod(ufs, NOTE, 0644);
    ufs_remove(ufs, NOTE);
    ufs_rmdir(ufs, DIR);
    ufsfree(&ufs);
    return 0;
}
