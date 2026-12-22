/* TSTUFSSY.C - symbolic links against a running UFSD (#212)
**
** MVS-only: the client calls go through libufs and the SSI into the server,
** so the server's own mount table, session owner and read-write checks are
** the ones under test.  The host counterpart over RAM volumes is
** test/host/tstufssl.c; this one answers what a RAM volume cannot: does the
** same come out on the real mounts.
**
** It needs two writable mounts, which the standard UFSDPRM0 of the
** throwaway container has: /tmp (UFSD.SCRATCH, any user) and /u/ibmuser
** (owner IBMUSER).  Everything it makes is under SYMT on each, and the
** names are removed at the start (a run that was cut short) and at the end.
**
** Per request, with the error cases: SYMLINK (EEXIST, ENOENT, ENOTDIR,
** EINVAL, a read-only mount), READLINK (EINVAL on a file, ENOENT, ENOTDIR),
** LSTAT (a link, a dangling link, a file); path resolution (a link in the
** middle and at the end of a path, relative and absolute targets, ELOOP for a
** link to itself and a chain of 9, REMOVE removing the link and not the
** target, a link across two mounts, and a relative target that climbs out
** of one mount and into the other).
*/

#include <mbtcheck.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <mvs/apf.h>

#include "libufs.h"

#define T   "/tmp/SYMT"
#define H   "/u/ibmuser/SYMT"
#define OK  UFSD_RC_OK

static int
put(UFS *ufs, const char *path, const char *text)
{
    UFSFILE *fp = ufs_fopen(ufs, path, "w");
    UINT32   n  = (UINT32)strlen(text);
    int      ok;

    if (!fp) return 0;
    ok = ufs_fwrite((void *)text, 1, n, fp) == n;
    ufs_fclose(&fp);
    return ok;
}

static const char *
get(UFS *ufs, const char *path)
{
    static char buf[128];
    UFSFILE    *fp = ufs_fopen(ufs, path, "r");
    UINT32      n;

    if (!fp) return "<none>";
    n = ufs_fread(buf, 1, sizeof buf - 1U, fp);
    buf[n] = '\0';
    ufs_fclose(&fp);
    return buf;
}

static unsigned
ino_of(UFS *ufs, const char *path)
{
    UFSDLIST st;

    return ufs_stat(ufs, path, &st) == OK ? st.inode_number : 0U;
}

static unsigned
lino_of(UFS *ufs, const char *path)
{
    UFSDLIST st;

    return ufs_lstat(ufs, path, &st) == OK ? st.inode_number : 0U;
}

/* Every name this test makes, links first, so nothing is left dangling. */
static void
clean(UFS *ufs)
{
    static const char *const names[] = {
        T "/lf", T "/ld", T "/dang", T "/dang2", T "/d/rel", T "/self", T "/a", T "/b", T "/tomnt",
        T "/up", T "/dd", T "/d/f", T "/d/sub/f", T "/d/later", T "/d/g",
        T "/d/sub", T "/d", T "/e",
        T "/c0", T "/c1", T "/c2", T "/c3", T "/c4", T "/c5", T "/c6",
        T "/c7", T "/c8",
        H "/back", H "/f", H
    };
    unsigned i;

    for (i = 0; i < sizeof names / sizeof names[0]; i++) {
        if (ufs_remove(ufs, names[i]) != OK)
            (void)ufs_rmdir(ufs, names[i]);
    }
    (void)ufs_rmdir(ufs, T);
}

int
main(int argc, char **argv)
{
    UFS     *ufs;
    UFSDLIST st;
    char     buf[64];
    char     tiny[3];
    char     target[24];
    char     name[24];
    int      i;

    (void)argc;

    if (clib_apf_setup(argv[0]) != 0) {
        printf("TSTUFSSY: APF setup failed\n");
        return 8;
    }
    ufs = ufsnew();
    if (!ufs) {
        printf("TSTUFSSY: no session -- is UFSD running?\n");
        return 8;
    }

    /* /u/ibmuser is writable for IBMUSER only: say who this session is. */
    CHECK_EQ(ufs_setuser(ufs, "IBMUSER", "SYS1"), OK, "fixture: session user");

    ufs_mkdir(ufs, T);          /* a run that was cut short may have left it */
    clean(ufs);
    CHECK_EQ(ufs_mkdir(ufs, T), OK, "fixture: " T);
    CHECK_EQ(ufs_mkdir(ufs, H), OK, "fixture: " H);
    CHECK_EQ(ufs_mkdir(ufs, T "/d"), OK, "fixture: d");
    CHECK_EQ(ufs_mkdir(ufs, T "/d/sub"), OK, "fixture: d/sub");
    CHECK_EQ(ufs_mkdir(ufs, T "/e"), OK, "fixture: e");
    CHECK(put(ufs, T "/d/f", "DATA-F"), "fixture: d/f");
    CHECK(put(ufs, T "/d/sub/f", "DATA-SUB-F"), "fixture: d/sub/f");
    CHECK(put(ufs, H "/f", "DATA-H"), "fixture: the file on the other mount");

    /* ---- SYMLINK ---- */
    CHECK_EQ(ufs_symlink(ufs, T "/d/f", T "/lf"), OK, "SYMLINK: absolute target");
    CHECK_EQ(ufs_symlink(ufs, T "/d", T "/ld"), OK, "SYMLINK: a link to a directory");
    CHECK_EQ(ufs_symlink(ufs, "gone", T "/dang"), OK, "SYMLINK: a target that is not there");
    CHECK_EQ(ufs_symlink(ufs, "x", T "/lf"), UFSD_RC_EXIST, "SYMLINK: EEXIST on a link");
    CHECK_EQ(ufs_symlink(ufs, "x", T "/d/f"), UFSD_RC_EXIST, "SYMLINK: EEXIST on a file");
    CHECK_EQ(ufs_symlink(ufs, "x", T "/d"), UFSD_RC_EXIST, "SYMLINK: EEXIST on a directory");
    CHECK_EQ(ufs_symlink(ufs, "x", T "/nodir/l"), UFSD_RC_NOFILE, "SYMLINK: ENOENT");
    CHECK_EQ(ufs_symlink(ufs, "x", T "/d/f/l"), UFSD_RC_NOTDIR, "SYMLINK: ENOTDIR");
    CHECK_EQ(ufs_symlink(ufs, "", T "/l"), UFSD_RC_INVALID, "SYMLINK: empty target");
    CHECK_EQ(ufs_symlink(ufs, "x", "/www/l"), UFSD_RC_ROFS, "SYMLINK: a read-only mount");
    CHECK_EQ(ufs_symlink(ufs, "x", "/l"), UFSD_RC_ROFS, "SYMLINK: the read-only root");

    /* ---- READLINK ---- */
    CHECK_EQ(ufs_readlink(ufs, T "/lf", buf, sizeof buf), OK, "READLINK: ok");
    CHECK(strcmp(buf, T "/d/f") == 0, "READLINK: the target as given");
    CHECK_EQ(ufs_readlink(ufs, T "/dang", buf, sizeof buf), OK, "READLINK: dangling link");
    CHECK(strcmp(buf, "gone") == 0, "READLINK: dangling target");
    CHECK_EQ(ufs_readlink(ufs, T "/ld/f", buf, sizeof buf), UFSD_RC_INVALID,
             "READLINK: a file is EINVAL, also through a directory link");
    CHECK_EQ(ufs_readlink(ufs, T "/d", buf, sizeof buf), UFSD_RC_INVALID, "READLINK: a directory is EINVAL");
    CHECK_EQ(ufs_readlink(ufs, T "/nolink", buf, sizeof buf), UFSD_RC_NOFILE, "READLINK: ENOENT");
    CHECK_EQ(ufs_readlink(ufs, T "/d/f/x", buf, sizeof buf), UFSD_RC_NOTDIR, "READLINK: ENOTDIR");
    CHECK_EQ(ufs_readlink(ufs, T "/lf", tiny, sizeof tiny), UFSD_RC_NAMETOOLONG, "READLINK: buffer too small");

    /* ---- LSTAT and STAT ---- */
    CHECK_EQ(ufs_lstat(ufs, T "/lf", &st), OK, "LSTAT: a link");
    CHECK_EQ(st.attr[0], 'l', "LSTAT: type l");
    CHECK_EQ(st.filesize, (unsigned)strlen(T "/d/f"), "LSTAT: size is the target length");
    CHECK_EQ(ufs_stat(ufs, T "/lf", &st), OK, "STAT: through the link");
    CHECK_EQ(st.attr[0], '-', "STAT: the file");
    CHECK_EQ(st.filesize, 6U, "STAT: size of the file");
    CHECK_EQ(ufs_stat(ufs, T "/ld", &st), OK, "STAT: link to a directory");
    CHECK_EQ(st.attr[0], 'd', "STAT: a directory");
    CHECK_EQ(ufs_stat(ufs, T "/dang", &st), UFSD_RC_NOFILE, "STAT: a dangling link fails");
    CHECK_EQ(ufs_lstat(ufs, T "/dang", &st), OK, "LSTAT: a dangling link works");
    CHECK_EQ(ufs_lstat(ufs, T "/nofile", &st), UFSD_RC_NOFILE, "LSTAT: ENOENT");
    CHECK_EQ(ufs_lstat(ufs, T "/d/f/x", &st), UFSD_RC_NOTDIR, "LSTAT: ENOTDIR");
    CHECK_EQ(lino_of(ufs, T "/ld/f"), ino_of(ufs, T "/d/f"), "LSTAT: a link in the middle is followed");

    /* ---- following ---- */
    CHECK(strcmp(get(ufs, T "/lf"), "DATA-F") == 0, "FOPEN: through a link");
    CHECK(strcmp(get(ufs, T "/ld/sub/f"), "DATA-SUB-F") == 0, "FOPEN: a directory link in the middle");
    CHECK_EQ(ufs_symlink(ufs, "sub/f", T "/d/rel"), OK, "SYMLINK: relative target");
    CHECK(strcmp(get(ufs, T "/d/rel"), "DATA-SUB-F") == 0, "FOPEN: relative to the directory of the link");
    CHECK_EQ(ufs_chgdir(ufs, T "/e"), OK, "CHGDIR: /tmp/SYMT/e");
    CHECK(strcmp(get(ufs, "../d/rel"), "DATA-SUB-F") == 0, "FOPEN: the link's directory, not the working directory");
    CHECK_EQ(ufs_chgdir(ufs, T "/ld"), OK, "CHGDIR: through a link");
    CHECK(strcmp(get(ufs, "f"), "DATA-F") == 0, "CHGDIR: it is the directory the link leads to");
    CHECK_EQ(ufs_chgdir(ufs, "/"), OK, "CHGDIR: back to /");
    CHECK(put(ufs, T "/lf", "NEW-F"), "FOPEN w: through a link");
    CHECK(strcmp(get(ufs, T "/d/f"), "NEW-F") == 0, "FOPEN w: the target changed");
    CHECK(ufs_fopen(ufs, T "/ld", "r") == NULL, "FOPEN: a link to a directory");
    CHECK_EQ(ufs_last_rc(ufs), UFSD_RC_ISDIR, "FOPEN: EISDIR");
    CHECK_EQ(ufs_mkdir(ufs, T "/ld"), UFSD_RC_EXIST, "MKDIR: on a link is EEXIST");
    CHECK_EQ(ufs_rmdir(ufs, T "/ld"), UFSD_RC_NOTDIR, "RMDIR: on a link is ENOTDIR");

    /* a dangling link: writing creates the target, REMOVE takes the link only */
    CHECK_EQ(ufs_symlink(ufs, T "/d/later", T "/dang2"), OK, "SYMLINK: second dangling link");
    CHECK(put(ufs, T "/dang2", "MADE"), "FOPEN w: through a dangling link creates the target");
    CHECK(strcmp(get(ufs, T "/d/later"), "MADE") == 0, "FOPEN w: the target is there");
    CHECK_EQ(ufs_remove(ufs, T "/dang2"), OK, "REMOVE: the link");
    CHECK_EQ(lino_of(ufs, T "/dang2"), 0U, "REMOVE: the link is gone");
    CHECK(strcmp(get(ufs, T "/d/later"), "MADE") == 0, "REMOVE: the target is untouched");
    CHECK_EQ(ufs_remove(ufs, T "/lf"), OK, "REMOVE: a link to a file");
    CHECK(strcmp(get(ufs, T "/d/f"), "NEW-F") == 0, "REMOVE: its target is untouched");
    CHECK_EQ(ufs_remove(ufs, T "/dang"), OK, "REMOVE: a dangling link");

    /* ---- ELOOP ---- */
    CHECK_EQ(ufs_symlink(ufs, T "/self", T "/self"), OK, "SYMLINK: a link to itself");
    CHECK_EQ(ufs_stat(ufs, T "/self", &st), UFSD_RC_LOOP, "STAT: ELOOP on a link to itself");
    CHECK_EQ(ufs_stat(ufs, T "/self/x", &st), UFSD_RC_LOOP, "STAT: ELOOP in the middle of a path");
    CHECK_EQ(ufs_symlink(ufs, T "/b", T "/a"), OK, "SYMLINK: a -> b");
    CHECK_EQ(ufs_symlink(ufs, T "/a", T "/b"), OK, "SYMLINK: b -> a");
    CHECK(ufs_fopen(ufs, T "/a", "r") == NULL, "FOPEN: a and b");
    CHECK_EQ(ufs_last_rc(ufs), UFSD_RC_LOOP, "FOPEN: ELOOP");
    CHECK_EQ(ufs_lstat(ufs, T "/self", &st), OK, "LSTAT: the link to itself can be looked at");

    CHECK_EQ(ufs_symlink(ufs, T "/d/f", T "/c8"), OK, "chain: c8");
    for (i = 7; i >= 1; i--) {
        sprintf(target, T "/c%d", i + 1);
        sprintf(name, T "/c%d", i);
        CHECK_EQ(ufs_symlink(ufs, target, name), OK, "chain: link");
    }
    CHECK_EQ(ufs_stat(ufs, T "/c1", &st), OK, "chain of 8 links resolves");
    CHECK_EQ(ufs_symlink(ufs, T "/c1", T "/c0"), OK, "chain: the 9th link");
    CHECK_EQ(ufs_stat(ufs, T "/c0", &st), UFSD_RC_LOOP, "chain of 9 links: ELOOP");

    /* ---- across two mounts ---- */
    CHECK_EQ(ufs_symlink(ufs, H "/f", T "/tomnt"), OK, "SYMLINK: target on another mount");
    CHECK(strcmp(get(ufs, T "/tomnt"), "DATA-H") == 0, "FOPEN: into the other mount");
    CHECK_EQ(ufs_symlink(ufs, T "/d/f", H "/back"), OK, "SYMLINK: on the other mount, back");
    CHECK(strcmp(get(ufs, H "/back"), "NEW-F") == 0, "FOPEN: out of the other mount");
    CHECK_EQ(ufs_symlink(ufs, "../../u/ibmuser/SYMT/f", T "/up"), OK,
             "SYMLINK: relative, out of /tmp and into /u/ibmuser");
    CHECK(strcmp(get(ufs, T "/up"), "DATA-H") == 0, "FOPEN: .. out of a mount and into another");
    CHECK_EQ(ufs_symlink(ufs, "/u/ibmuser/SYMT", T "/dd"), OK, "SYMLINK: a directory on the other mount");
    CHECK(strcmp(get(ufs, T "/dd/f"), "DATA-H") == 0, "FOPEN: a directory link into the other mount");

    clean(ufs);
    CHECK_EQ(lino_of(ufs, T), 0U, "cleanup: " T " is gone");
    CHECK_EQ(lino_of(ufs, H), 0U, "cleanup: " H " is gone");

    ufsfree(&ufs);
    return mbt_test_summary("TSTUFSSY");
}
