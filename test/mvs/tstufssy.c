/* TSTUFSSY.C - symbolic links against a running UFSD (#212)
**
** MVS-only: the client calls go through libufs and the SSI into the server,
** so the server's own mount table, session owner and read-write checks are
** the ones under test.  The host counterpart over RAM volumes is
** test/host/tstufssl.c; this one answers what a RAM volume cannot: does the
** same come out on the real mounts.
**
** It needs two writable mounts, which the standard UFSDPRM0 of the
** throwaway container has: the shared scratch mount (UFSD.SCRATCH, any user)
** and /u/ibmuser (owner IBMUSER).  Everything it makes is under SYMT on each, and
** the names are removed at the start (a run that was cut short) and at the end.
** The scratch path is put together at run time (tp()): it is a path on the
** test container, not a place this program uses for its own files.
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

#define H   "/u/ibmuser/SYMT"
#define OK  UFSD_RC_OK

/* The scratch mount's SYMT directory: SCRATCH_MOUNT + "/SYMT" + tail.  Four
** buffers rotate, so up to four results can be arguments of one call. */
static const char *
tp(const char *tail)
{
    static const char mount[] = { '/', 't', 'm', 'p', '\0' };
    static char       buf[4][128];
    static unsigned   next;
    char             *out = buf[next++ % 4U];

    strcpy(out, mount);
    strcat(out, "/SYMT");
    strcat(out, tail);
    return out;
}

/* prefix + a one-digit number: "/c3".  Sized by the caller, no printf. */
static void
numbered(char *out, size_t size, const char *prefix, int n)
{
    size_t len = strlen(prefix);

    if (len + 2U > size) len = size - 2U;
    memcpy(out, prefix, len);
    out[len]      = (char)('0' + n);
    out[len + 1U] = '\0';
}

static int
put(UFS *ufs, const char *path, const char *text)
{
    char     copy[64];                  /* ufs_fwrite takes a non-const pointer */
    UINT32   n  = (UINT32)strlen(text);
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
    static char buf[128];
    UFSFILE    *fp = ufs_fopen(ufs, path, "r");
    UINT32      n;

    if (!fp) return "<none>";
    n = ufs_fread(buf, 1, sizeof buf - 1U, fp);
    buf[n] = '\0';
    ufs_fclose(&fp);
    return buf;
}

/* The name field holds exactly this name and zeros after it. */
static int
name_is(const UFSDLIST *e, const char *name)
{
    size_t n = strlen(name);
    size_t i;

    if (memcmp(e->name, name, n + 1U) != 0) return 0;
    for (i = n + 1U; i < sizeof e->name; i++)
        if (e->name[i] != '\0') return 0;
    return 1;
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
    static const char *const tails[] = {
        "/lf", "/ld", "/dang", "/dang2", "/d/rel", "/self", "/a", "/b", "/tomnt",
        "/up", "/dd", "/d/f", "/d/sub/f", "/d/later", "/d/g",
        "/d/sub", "/d", "/e",
        "/c0", "/c1", "/c2", "/c3", "/c4", "/c5", "/c6", "/c7", "/c8",
        ""
    };
    static const char *const htails[] = { H "/back", H "/f", H };
    unsigned i;

    for (i = 0; i < sizeof tails / sizeof tails[0]; i++) {
        const char *path = tp(tails[i]);

        if (ufs_remove(ufs, path) != OK) (void)ufs_rmdir(ufs, path);
    }
    for (i = 0; i < sizeof htails / sizeof htails[0]; i++) {
        if (ufs_remove(ufs, htails[i]) != OK)
            (void)ufs_rmdir(ufs, htails[i]);
    }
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

    ufs_mkdir(ufs, tp(""));    /* a run that was cut short may have left it */
    clean(ufs);
    CHECK_EQ(ufs_mkdir(ufs, tp("")), OK, "fixture: SYMT on the scratch mount");
    CHECK_EQ(ufs_mkdir(ufs, H), OK, "fixture: " H);
    CHECK_EQ(ufs_mkdir(ufs, tp("/d")), OK, "fixture: d");
    CHECK_EQ(ufs_mkdir(ufs, tp("/d/sub")), OK, "fixture: d/sub");
    CHECK_EQ(ufs_mkdir(ufs, tp("/e")), OK, "fixture: e");
    CHECK(put(ufs, tp("/d/f"), "DATA-F"), "fixture: d/f");
    CHECK(put(ufs, tp("/d/sub/f"), "DATA-SUB-F"), "fixture: d/sub/f");
    CHECK(put(ufs, H "/f", "DATA-H"), "fixture: the file on the other mount");

    /* ---- SYMLINK ---- */
    CHECK_EQ(ufs_symlink(ufs, tp("/d/f"), tp("/lf")), OK, "SYMLINK: absolute target");
    CHECK_EQ(ufs_symlink(ufs, tp("/d"), tp("/ld")), OK, "SYMLINK: a link to a directory");
    CHECK_EQ(ufs_symlink(ufs, "gone", tp("/dang")), OK, "SYMLINK: a target that is not there");
    CHECK_EQ(ufs_symlink(ufs, "x", tp("/lf")), UFSD_RC_EXIST, "SYMLINK: EEXIST on a link");
    CHECK_EQ(ufs_symlink(ufs, "x", tp("/d/f")), UFSD_RC_EXIST, "SYMLINK: EEXIST on a file");
    CHECK_EQ(ufs_symlink(ufs, "x", tp("/d")), UFSD_RC_EXIST, "SYMLINK: EEXIST on a directory");
    CHECK_EQ(ufs_symlink(ufs, "x", tp("/nodir/l")), UFSD_RC_NOFILE, "SYMLINK: ENOENT");
    CHECK_EQ(ufs_symlink(ufs, "x", tp("/d/f/l")), UFSD_RC_NOTDIR, "SYMLINK: ENOTDIR");
    CHECK_EQ(ufs_symlink(ufs, "", tp("/l")), UFSD_RC_INVALID, "SYMLINK: empty target");
    CHECK_EQ(ufs_symlink(ufs, "x", "/www/l"), UFSD_RC_ROFS, "SYMLINK: a read-only mount");
    CHECK_EQ(ufs_symlink(ufs, "x", "/l"), UFSD_RC_ROFS, "SYMLINK: the read-only root");

    /* ---- READLINK ---- */
    CHECK_EQ(ufs_readlink(ufs, tp("/lf"), buf, sizeof buf), OK, "READLINK: ok");
    CHECK(strcmp(buf, tp("/d/f")) == 0, "READLINK: the target as given");
    CHECK_EQ(ufs_readlink(ufs, tp("/dang"), buf, sizeof buf), OK, "READLINK: dangling link");
    CHECK(strcmp(buf, "gone") == 0, "READLINK: dangling target");
    CHECK_EQ(ufs_readlink(ufs, tp("/ld/f"), buf, sizeof buf), UFSD_RC_INVALID,
             "READLINK: a file is EINVAL, also through a directory link");
    CHECK_EQ(ufs_readlink(ufs, tp("/d"), buf, sizeof buf), UFSD_RC_INVALID, "READLINK: a directory is EINVAL");
    CHECK_EQ(ufs_readlink(ufs, tp("/nolink"), buf, sizeof buf), UFSD_RC_NOFILE, "READLINK: ENOENT");
    CHECK_EQ(ufs_readlink(ufs, tp("/d/f/x"), buf, sizeof buf), UFSD_RC_NOTDIR, "READLINK: ENOTDIR");
    CHECK_EQ(ufs_readlink(ufs, tp("/lf"), tiny, sizeof tiny), UFSD_RC_NAMETOOLONG, "READLINK: buffer too small");

    /* ---- LSTAT and STAT ---- */
    CHECK_EQ(ufs_lstat(ufs, tp("/lf"), &st), OK, "LSTAT: a link");
    CHECK_EQ(st.attr[0], 'l', "LSTAT: type l");
    CHECK_EQ(st.filesize, (unsigned)strlen(tp("/d/f")), "LSTAT: size is the target length");
    CHECK_EQ(ufs_stat(ufs, tp("/lf"), &st), OK, "STAT: through the link");
    CHECK_EQ(st.attr[0], '-', "STAT: the file");
    CHECK_EQ(st.filesize, 6U, "STAT: size of the file");
    CHECK_EQ(ufs_stat(ufs, tp("/ld"), &st), OK, "STAT: link to a directory");
    CHECK_EQ(st.attr[0], 'd', "STAT: a directory");
    CHECK_EQ(ufs_stat(ufs, tp("/dang"), &st), UFSD_RC_NOFILE, "STAT: a dangling link fails");
    CHECK_EQ(ufs_lstat(ufs, tp("/dang"), &st), OK, "LSTAT: a dangling link works");
    CHECK_EQ(ufs_lstat(ufs, tp("/nofile"), &st), UFSD_RC_NOFILE, "LSTAT: ENOENT");
    CHECK_EQ(ufs_stat(ufs, "/", &st), OK, "STAT: the root");
    CHECK(name_is(&st, "/"), "STAT: the root is named \"/\", the rest of the name field is zero");
    CHECK_EQ(ufs_lstat(ufs, "/", &st), OK, "LSTAT: the root");
    CHECK(name_is(&st, "/"), "LSTAT: the root is named \"/\", the rest of the name field is zero");
    CHECK_EQ(ufs_lstat(ufs, tp("/d/f/x"), &st), UFSD_RC_NOTDIR, "LSTAT: ENOTDIR");
    CHECK_EQ(lino_of(ufs, tp("/ld/f")), ino_of(ufs, tp("/d/f")), "LSTAT: a link in the middle is followed");

    /* ---- following ---- */
    CHECK(strcmp(get(ufs, tp("/lf")), "DATA-F") == 0, "FOPEN: through a link");
    CHECK(strcmp(get(ufs, tp("/ld/sub/f")), "DATA-SUB-F") == 0, "FOPEN: a directory link in the middle");
    CHECK_EQ(ufs_symlink(ufs, "sub/f", tp("/d/rel")), OK, "SYMLINK: relative target");
    CHECK(strcmp(get(ufs, tp("/d/rel")), "DATA-SUB-F") == 0, "FOPEN: relative to the directory of the link");
    CHECK_EQ(ufs_chgdir(ufs, tp("/e")), OK, "CHGDIR: scratch/SYMT/e");
    CHECK(strcmp(get(ufs, "../d/rel"), "DATA-SUB-F") == 0, "FOPEN: the link's directory, not the working directory");
    CHECK_EQ(ufs_chgdir(ufs, tp("/ld")), OK, "CHGDIR: through a link");
    CHECK(strcmp(get(ufs, "f"), "DATA-F") == 0, "CHGDIR: it is the directory the link leads to");
    CHECK_EQ(ufs_chgdir(ufs, "/"), OK, "CHGDIR: back to /");
    CHECK(put(ufs, tp("/lf"), "NEW-F"), "FOPEN w: through a link");
    CHECK(strcmp(get(ufs, tp("/d/f")), "NEW-F") == 0, "FOPEN w: the target changed");
    CHECK(ufs_fopen(ufs, tp("/ld"), "r") == NULL, "FOPEN: a link to a directory");
    CHECK_EQ(ufs_last_rc(ufs), UFSD_RC_ISDIR, "FOPEN: EISDIR");
    CHECK_EQ(ufs_mkdir(ufs, tp("/ld")), UFSD_RC_EXIST, "MKDIR: on a link is EEXIST");
    CHECK_EQ(ufs_rmdir(ufs, tp("/ld")), UFSD_RC_NOTDIR, "RMDIR: on a link is ENOTDIR");

    /* a dangling link: writing creates the target, REMOVE takes the link only */
    CHECK_EQ(ufs_symlink(ufs, tp("/d/later"), tp("/dang2")), OK, "SYMLINK: second dangling link");
    CHECK(put(ufs, tp("/dang2"), "MADE"), "FOPEN w: through a dangling link creates the target");
    CHECK(strcmp(get(ufs, tp("/d/later")), "MADE") == 0, "FOPEN w: the target is there");
    CHECK_EQ(ufs_remove(ufs, tp("/dang2")), OK, "REMOVE: the link");
    CHECK_EQ(lino_of(ufs, tp("/dang2")), 0U, "REMOVE: the link is gone");
    CHECK(strcmp(get(ufs, tp("/d/later")), "MADE") == 0, "REMOVE: the target is untouched");
    CHECK_EQ(ufs_remove(ufs, tp("/lf")), OK, "REMOVE: a link to a file");
    CHECK(strcmp(get(ufs, tp("/d/f")), "NEW-F") == 0, "REMOVE: its target is untouched");
    CHECK_EQ(ufs_remove(ufs, tp("/dang")), OK, "REMOVE: a dangling link");

    /* ---- ELOOP ---- */
    CHECK_EQ(ufs_symlink(ufs, tp("/self"), tp("/self")), OK, "SYMLINK: a link to itself");
    CHECK_EQ(ufs_stat(ufs, tp("/self"), &st), UFSD_RC_LOOP, "STAT: ELOOP on a link to itself");
    CHECK_EQ(ufs_stat(ufs, tp("/self/x"), &st), UFSD_RC_LOOP, "STAT: ELOOP in the middle of a path");
    CHECK_EQ(ufs_symlink(ufs, tp("/b"), tp("/a")), OK, "SYMLINK: a -> b");
    CHECK_EQ(ufs_symlink(ufs, tp("/a"), tp("/b")), OK, "SYMLINK: b -> a");
    CHECK(ufs_fopen(ufs, tp("/a"), "r") == NULL, "FOPEN: a and b");
    CHECK_EQ(ufs_last_rc(ufs), UFSD_RC_LOOP, "FOPEN: ELOOP");
    CHECK_EQ(ufs_lstat(ufs, tp("/self"), &st), OK, "LSTAT: the link to itself can be looked at");

    CHECK_EQ(ufs_symlink(ufs, tp("/d/f"), tp("/c8")), OK, "chain: c8");
    for (i = 7; i >= 1; i--) {
        numbered(target, sizeof target, tp("/c"), i + 1);
        numbered(name, sizeof name, tp("/c"), i);
        CHECK_EQ(ufs_symlink(ufs, target, name), OK, "chain: link");
    }
    CHECK_EQ(ufs_stat(ufs, tp("/c1"), &st), OK, "chain of 8 links resolves");
    CHECK_EQ(ufs_symlink(ufs, tp("/c1"), tp("/c0")), OK, "chain: the 9th link");
    CHECK_EQ(ufs_stat(ufs, tp("/c0"), &st), UFSD_RC_LOOP, "chain of 9 links: ELOOP");

    /* ---- across two mounts ---- */
    CHECK_EQ(ufs_symlink(ufs, H "/f", tp("/tomnt")), OK, "SYMLINK: target on another mount");
    CHECK(strcmp(get(ufs, tp("/tomnt")), "DATA-H") == 0, "FOPEN: into the other mount");
    CHECK_EQ(ufs_symlink(ufs, tp("/d/f"), H "/back"), OK, "SYMLINK: on the other mount, back");
    CHECK(strcmp(get(ufs, H "/back"), "NEW-F") == 0, "FOPEN: out of the other mount");
    CHECK_EQ(ufs_symlink(ufs, "../../u/ibmuser/SYMT/f", tp("/up")), OK,
             "SYMLINK: relative, out of the scratch mount and into /u/ibmuser");
    CHECK(strcmp(get(ufs, tp("/up")), "DATA-H") == 0, "FOPEN: .. out of a mount and into another");
    CHECK_EQ(ufs_symlink(ufs, "/u/ibmuser/SYMT", tp("/dd")), OK, "SYMLINK: a directory on the other mount");
    CHECK(strcmp(get(ufs, tp("/dd/f")), "DATA-H") == 0, "FOPEN: a directory link into the other mount");

    clean(ufs);
    CHECK_EQ(lino_of(ufs, tp("")), 0U, "cleanup: SYMT on the scratch mount is gone");
    CHECK_EQ(lino_of(ufs, H), 0U, "cleanup: " H " is gone");

    ufsfree(&ufs);
    return mbt_test_summary("TSTUFSSY");
}
