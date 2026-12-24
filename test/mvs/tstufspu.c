/* TSTUFSPU.C - an unauthorized program is held to the permission bits
** (plan-2.0 C.5 and C.10, #289)
**
** MVS-only.  The program is not authorized (no clib_apf_setup): UFSD takes
** its identity from the ACEE of the job, as the user /etc/passwd maps it to
** (IBMUSER on a container whose root was formatted by UFSFMT with OWNER IBMUSER
** and UID 1000), and the program can not say who it is (SETUSER is refused,
** TSTUFSIU).  What it can do is make files it owns and take permission away
** from itself; UFSD then refuses it what its own bits do not give:
**
**   a file it may read is read; one it has made unreadable is refused (EACCES);
**   write is refused by the same bit; a directory without search hides its
**   names, one without write takes no new name; a file of root's
**   (/etc/passwd) is read, but not written, and its mode is not the program's
**   to change (EPERM); it can give nothing away: CHOWN to another user or to a
**   group it is not in is refused (EPERM); what it creates is its own, with
**   the permission bits it asked for (ufs_set_create_perm).
**
** It skips with a message when the user of the job has no entry in
** /etc/passwd (it would be nobody and may create nothing).  The tree is
** /u/ibmuser/c3unauth; it is removed at the end.
**
** With a parameter it is one of the jobs test/stc/perm.sh submits, which add
** what the program can not make itself, files of another user:
**
**   SEED    authorized: becomes root and makes /u/ibmuser/c3share (readable,
**           secret, a directory that is shut, a sticky directory)
**   SHARE   not authorized: reads what the others' bits allow, is refused the
**           rest (EACCES, EPERM)
**   CLEAN   authorized, as root: removes /u/ibmuser/c3share
*/

#include <mbtcheck.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <mvs/apf.h>
#include "libufs.h"

#define BASE  "/u/ibmuser/c3unauth"

#define OK    UFSD_RC_OK
#define EACC  UFSD_RC_EACCES
#define EPRM  UFSD_RC_PERM

static int
open_rc(UFS *ufs, const char *path, const char *mode)
{
    UFSFILE *fp = ufs_fopen(ufs, path, mode);

    if (fp == NULL) return ufs_last_rc(ufs);
    ufs_fclose(&fp);
    return OK;
}

static int
put(UFS *ufs, const char *path, const char *text)
{
    char     copy[64];
    UINT32   n = (UINT32)strlen(text);
    UFSFILE *fp;
    int      ok;

    if (n >= sizeof copy) return 0;
    memcpy(copy, text, n + 1U);
    fp = ufs_fopen(ufs, path, "w");
    if (!fp) return 0;
    ok = ufs_fwrite(copy, 1, n, fp) == n;
    ufs_fclose(&fp);
    return ok;
}

static const char *
get(UFS *ufs, const char *path)
{
    static char buf[64];
    UFSFILE    *fp = ufs_fopen(ufs, path, "r");
    UINT32      n;

    if (!fp) return "<none>";
    n = ufs_fread(buf, 1, sizeof buf - 1U, fp);
    buf[n] = '\0';
    ufs_fclose(&fp);
    return buf;
}

static int
listing_rc(UFS *ufs, const char *path)
{
    UFSDDESC *d = ufs_diropen(ufs, path, NULL);

    if (d == NULL) return ufs_last_rc(ufs);
    ufs_dirclose(&d);
    return OK;
}

/* Everything under dir goes; a directory is made searchable and listable first
** (an earlier run may have left one shut). */
static void
rmtree(UFS *ufs, const char *dir)
{
    UFSDDESC *d;
    UFSDLIST *e;
    char      path[160];

    (void)ufs_chmod(ufs, dir, 0700);
    d = ufs_diropen(ufs, dir, NULL);
    if (d == NULL) return;
    while ((e = ufs_dirread(d)) != NULL) {
        if (strcmp(e->name, ".") == 0 || strcmp(e->name, "..") == 0) continue;
        if (strlen(dir) + strlen(e->name) + 2U > sizeof path) continue;
        strcpy(path, dir);
        strcat(path, "/");
        strcat(path, e->name);
        if (e->attr[0] == 'd') {
            rmtree(ufs, path);
            (void)ufs_rmdir(ufs, path);
        } else {
            (void)ufs_remove(ufs, path);
        }
    }
    ufs_dirclose(&d);
}

static int
attr_is(UFS *ufs, const char *path, const char *want)
{
    UFSDLIST st;

    return ufs_stat(ufs, path, &st) == OK && strcmp(st.attr, want) == 0;
}

#define SHARE "/u/ibmuser/c3share"

static unsigned
u_uid(UFS *ufs)
{
    UFS_USER u;

    return ufs_getuser(ufs, &u) == OK ? u.uid : 1U;
}

/* the task is authorized: the session is root */
static int
as_root(UFS *ufs)
{
    int rc = ufs_setids(ufs, "IBMUSER", "ROOT", 0U, 0U, NULL, 0U);   /* OWNER() of /u/ibmuser */

    if (rc != OK) printf("TSTUFSPU: SETIDS to root rc=%d\n", rc);
    return rc;
}

static int
seed(UFS *ufs)
{
    int bad = 0;

    if (as_root(ufs) != OK) return 8;
    rmtree(ufs, SHARE);
    (void)ufs_rmdir(ufs, SHARE);
    bad |= ufs_mkdir(ufs, SHARE) != OK;
    bad |= !put(ufs, SHARE "/readable", "READABLE") || ufs_chmod(ufs, SHARE "/readable", 0644) != OK;
    bad |= !put(ufs, SHARE "/secret", "SECRET") || ufs_chmod(ufs, SHARE "/secret", 0600) != OK;
    bad |= ufs_mkdir(ufs, SHARE "/closed") != OK;
    bad |= !put(ufs, SHARE "/closed/file", "CLOSED") || ufs_chmod(ufs, SHARE "/closed", 0700) != OK;
    bad |= ufs_mkdir(ufs, SHARE "/sticky") != OK || ufs_chmod(ufs, SHARE "/sticky", 01777) != OK;
    bad |= !put(ufs, SHARE "/sticky/rootfile", "ROOTS");
    printf("TSTUFSPU SEEDED %s\n", bad ? "BAD" : "OK");
    return bad ? 8 : 0;
}

/* not authorized: the user of the ACEE meets files of root's */
static int
share(UFS *ufs)
{
    UFSDLIST st;

    printf("-- files of root's\n");
    CHECK_EQ(ufs_stat(ufs, SHARE "/readable", &st), OK, "the files are there (run SEED first)");
    CHECK(strcmp(st.owner, "0") == 0, "and they are root's");
    CHECK_EQ(open_rc(ufs, SHARE "/readable", "r"), OK, "read a file it may read (other r)");
    CHECK(strcmp(get(ufs, SHARE "/readable"), "READABLE") == 0, "and see what is in it");
    CHECK_EQ(open_rc(ufs, SHARE "/secret", "r"), EACC, "read a file it may not (rw-------): refused");
    CHECK_EQ(open_rc(ufs, SHARE "/readable", "w"), EACC, "write the readable one: refused");
    CHECK_EQ(open_rc(ufs, SHARE "/secret", "w"), EACC, "write the secret one: refused");
    CHECK(strcmp(get(ufs, SHARE "/readable"), "READABLE") == 0, "the refused write truncated nothing");
    CHECK_EQ(ufs_stat(ufs, SHARE "/secret", &st), OK, "a file it may not read can still be named (stat)");
    CHECK_EQ(open_rc(ufs, SHARE "/closed/file", "r"), EACC, "a file in a directory without search for it: refused");
    CHECK_EQ(ufs_stat(ufs, SHARE "/closed/file", &st), EACC, "stat through it: refused");
    CHECK_EQ(ufs_chgdir(ufs, SHARE "/closed"), EACC, "CHGDIR into it: refused");
    CHECK_EQ(ufs_mkdir(ufs, SHARE "/mine"), EACC, "MKDIR in a directory it may not write: refused");
    CHECK_EQ(open_rc(ufs, SHARE "/new", "w"), EACC, "create in it: refused");
    CHECK_EQ(ufs_remove(ufs, SHARE "/readable"), EACC, "remove from it: refused");
    CHECK_EQ(ufs_rename(ufs, SHARE "/readable", SHARE "/r2"), EACC, "rename in it: refused");
    CHECK_EQ(ufs_chmod(ufs, SHARE "/readable", 0666), EPRM, "CHMOD of root's file: refused (EPERM)");
    CHECK_EQ(ufs_chown(ufs, SHARE "/readable", u_uid(ufs), UFS_NOID), EPRM, "CHOWN of root's file to itself: refused (EPERM)");
    CHECK_EQ(ufs_utime(ufs, SHARE "/readable", NULL, NULL), EACC, "UTIME of it: refused");

    printf("-- the sticky directory\n");
    CHECK_EQ(open_rc(ufs, SHARE "/sticky/mine", "w"), OK, "create a file in a directory 1777");
    CHECK_EQ(ufs_remove(ufs, SHARE "/sticky/rootfile"), EPRM, "remove root's file there: refused (EPERM)");
    CHECK_EQ(ufs_rename(ufs, SHARE "/sticky/rootfile", SHARE "/sticky/x"), EPRM, "rename it: refused (EPERM)");
    CHECK_EQ(ufs_remove(ufs, SHARE "/sticky/mine"), OK, "remove its own file there");
    return 0;
}

static int
clean(UFS *ufs)
{
    if (as_root(ufs) != OK) return 8;
    rmtree(ufs, SHARE);
    printf("TSTUFSPU CLEANED %s\n", ufs_rmdir(ufs, SHARE) == OK ? "OK" : "BAD");
    return 0;
}

int
main(int argc, char **argv)
{
    UFS      *ufs;
    UFS_USER  u;
    UFSDLIST  st;
    char      want[12];
    unsigned  other;
    unsigned  foreign;
    unsigned  i;
    int       rc;

    if (argc > 1 && (strcmp(argv[1], "SEED") == 0 || strcmp(argv[1], "CLEAN") == 0)) {
        rc = clib_apf_setup(argv[0]);
        if (rc) {
            printf("TSTUFSPU: APF setup failed, RC=%d\n", rc);
            return 8;
        }
        ufs = ufsnew();
        if (!ufs) {
            printf("TSTUFSPU: ufsnew() failed -- UFSD running?\n");
            return 8;
        }
        rc = strcmp(argv[1], "SEED") == 0 ? seed(ufs) : clean(ufs);
        ufsfree(&ufs);
        return rc;
    }

    if (__isauth()) {
        printf("TSTUFSPU: the task is authorized -- it must not be\n");
        return 8;
    }
    ufs = ufsnew();
    if (!ufs) {
        printf("TSTUFSPU: ufsnew() failed -- UFSD running?\n");
        return 8;
    }
    if (ufs_getuser(ufs, &u) != UFSD_RC_OK) {
        printf("TSTUFSPU: GETUSER failed (rc %d): is this UFSD 2.0.0?\n", ufs_last_rc(ufs));
        ufsfree(&ufs);
        return 8;
    }
    printf("TSTUFSPU: uid=%u gid=%u source=%u owner=%s\n", u.uid, u.gid, u.source, u.owner);
    if (u.source != 1U) {
        printf("TSTUFSPU: the user of the job has no entry in /etc/passwd, tests skipped\n");
        ufsfree(&ufs);
        return mbt_test_summary("TSTUFSPU");
    }

    if (argc > 1 && strcmp(argv[1], "SHARE") == 0) {
        (void)share(ufs);
        ufsfree(&ufs);
        return mbt_test_summary("TSTUFSPU");
    }

    /* A uid and a gid that are not the program's */
    other   = u.uid + 1U;
    foreign = 31337U;
    for (i = 0; i < u.ngroups; i++)
        if (u.groups[i] == foreign) foreign++;
    if (u.gid == foreign) foreign++;

    printf("-- a file it may read, and the same file made unreadable\n");
    rmtree(ufs, BASE);
    (void)ufs_rmdir(ufs, BASE);
    CHECK_EQ(ufs_mkdir(ufs, BASE), OK, "make the directory of the test");
    CHECK(put(ufs, BASE "/file", "hello"), "create a file");
    CHECK(attr_is(ufs, BASE "/file", "-rw-r--r--"), "a new file is rw-r--r--");
    CHECK_EQ(ufs_stat(ufs, BASE "/file", &st), OK, "stat it");
    snprintf(want, sizeof want, "%u", u.uid);
    CHECK(strcmp(st.owner, want) == 0, "it is the program's own: the uid of the session is the owner");
    CHECK_EQ(open_rc(ufs, BASE "/file", "r"), OK, "read a file it may read");
    CHECK(strcmp(get(ufs, BASE "/file"), "hello") == 0, "and see what is in it");
    CHECK_EQ(ufs_chmod(ufs, BASE "/file", 0200), OK, "take the read bit away from itself");
    CHECK_EQ(open_rc(ufs, BASE "/file", "r"), EACC, "read it: refused");
    CHECK_EQ(open_rc(ufs, BASE "/file", "w"), OK, "write it: the owner may");
    CHECK_EQ(ufs_chmod(ufs, BASE "/file", 0400), OK, "take the write bit away too");
    CHECK_EQ(open_rc(ufs, BASE "/file", "w"), EACC, "write it: refused");
    CHECK_EQ(open_rc(ufs, BASE "/file", "r"), OK, "read it: allowed again");
    CHECK_EQ(ufs_chmod(ufs, BASE "/file", 0), OK, "and no bit at all");
    CHECK_EQ(open_rc(ufs, BASE "/file", "r"), EACC, "no bit: not even the owner reads");

    printf("-- a directory without search, without read, without write\n");
    CHECK_EQ(ufs_chmod(ufs, BASE "/file", 0644), OK, "the file is readable again");
    CHECK_EQ(ufs_mkdir(ufs, BASE "/d"), OK, "make a directory");
    CHECK(put(ufs, BASE "/d/f", "inside"), "and a file in it");
    CHECK_EQ(ufs_chmod(ufs, BASE "/d", 0600), OK, "take its search bit away");
    CHECK_EQ(open_rc(ufs, BASE "/d/f", "r"), EACC, "a name in it: refused (no search)");
    CHECK_EQ(listing_rc(ufs, BASE "/d"), OK, "listing it: allowed (read)");
    CHECK_EQ(ufs_chmod(ufs, BASE "/d", 0300), OK, "read taken away too, write and search left");
    CHECK_EQ(listing_rc(ufs, BASE "/d"), EACC, "listing it: refused");
    CHECK_EQ(open_rc(ufs, BASE "/d/f", "r"), OK, "a name it knows: reached");
    CHECK_EQ(open_rc(ufs, BASE "/d/g", "w"), OK, "a new name: made");
    CHECK_EQ(ufs_chmod(ufs, BASE "/d", 0500), OK, "write taken away");
    CHECK_EQ(open_rc(ufs, BASE "/d/h", "w"), EACC, "a new name: refused");
    CHECK_EQ(ufs_remove(ufs, BASE "/d/g"), EACC, "a name removed: refused");
    CHECK_EQ(ufs_rename(ufs, BASE "/d/f", BASE "/d/f2"), EACC, "a name changed: refused");
    CHECK_EQ(ufs_chmod(ufs, BASE "/d", 0700), OK, "the directory is the program's again");
    CHECK_EQ(ufs_remove(ufs, BASE "/d/g"), OK, "a name removed: allowed");

    printf("-- what it can not give away\n");
    CHECK_EQ(ufs_chown(ufs, BASE "/file", other, UFS_NOID), EPRM, "CHOWN to another user: refused");
    CHECK_EQ(ufs_chown(ufs, BASE "/file", UFS_NOID, foreign), EPRM, "CHOWN to a group it is not in: refused");
    CHECK_EQ(ufs_chown(ufs, BASE "/file", UFS_NOID, u.gid), OK, "CHOWN to its own group: allowed");
    CHECK_EQ(ufs_chown(ufs, BASE "/file", 0, UFS_NOID), EPRM, "CHOWN to uid 0: refused");

    printf("-- a file of root's\n");
    if (ufs_stat(ufs, "/etc/passwd", &st) == OK && strcmp(st.owner, u.uid == 0U ? "x" : "0") == 0) {
        CHECK_EQ(open_rc(ufs, "/etc/passwd", "r"), OK, "read /etc/passwd (rw-r--r-- of root)");
        CHECK_EQ(open_rc(ufs, "/etc/passwd", "w"), EACC, "write it: refused");
        CHECK_EQ(ufs_chmod(ufs, "/etc/passwd", 0666), EPRM, "CHMOD it: refused, it is not the program's");
        CHECK_EQ(ufs_remove(ufs, "/etc/passwd"), EACC, "remove it: refused, /etc is root's");
        CHECK(attr_is(ufs, "/etc/passwd", st.attr), "nothing changed");
    } else {
        printf("TSTUFSPU: /etc/passwd is not a file of uid 0 here, those checks skipped\n");
    }

    printf("-- the permission bits it asks for\n");
    CHECK_EQ(ufs_set_create_perm(ufs, 0600), 0755U, "ufs_set_create_perm returns the old value");
    CHECK(put(ufs, BASE "/p", "x"), "create a file");
    CHECK(attr_is(ufs, BASE "/p", "-rw-------"), "it has the permission asked for");
    CHECK_EQ(ufs_mkdir(ufs, BASE "/pd"), OK, "make a directory");
    CHECK(attr_is(ufs, BASE "/pd", "drw-------"), "it has them too");
    (void)ufs_set_create_perm(ufs, 0755);

    printf("-- SETUSER is not for it\n");
    CHECK_EQ(ufs_setuser(ufs, "ROOT", NULL), EPRM, "SETUSER: refused");

    rmtree(ufs, BASE);
    CHECK_EQ(ufs_rmdir(ufs, BASE), OK, "the tree is removed");
    ufsfree(&ufs);
    return mbt_test_summary("TSTUFSPU");
}
