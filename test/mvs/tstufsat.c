/* TSTUFSAT.C - directory-relative calls against a running server (#645)
**
** MVS-only: ufs_ldiropen, ufs_diropenat, ufs_removeat and ufs_rmdirat through
** the SVC, on the filesystems a standard UFSD has mounted (the MVS/CE image's
** UFSDPRM0):
**
**   /u/ibmuser   read/write, one owner   (the working area, HOME/ATTEST)
**
** and on the mount points themselves.  The host test (test/host/tstufsnm.c)
** has the same rules against RAM volumes, with read-only mounts, the sticky
** bit and UNMOUNT, which need another identity or an operator command here.
**
** The test leaves the working filesystem as it found it: every name it makes
** it removes, and the free blocks are counted before and after.
**
** A server before 2.1.0 does not know the requests: the test then checks that
** all four answer UFSD_RC_NOTIMPL and that nothing is changed, and fails.
*/

#include <mbtcheck.h>
#include <stdio.h>
#include <string.h>
#include "libufs.h"
#include "../common/nmutil.h"

#define HOME  "/u/ibmuser"
#define WORK  HOME "/ATTEST"

static unsigned
free_blocks(UFS *ufs, const char *path)
{
    UFSSTATFS s;

    if (ufs_statfs(ufs, path, &s) != UFSD_RC_OK) return 0xFFFFFFFFU;
    return s.bfree;
}

static int
exists(UFS *ufs, const char *path)
{
    UFSDLIST st;

    return ufs_lstat(ufs, path, &st) == UFSD_RC_OK;
}

static int
lists(UFSDDESC *d, const char *name)
{
    const UFSDLIST *e;

    if (d == NULL) return 0;
    d->cur = 0;
    while ((e = ufs_dirread(d)) != NULL)
        if (strcmp(e->name, name) == 0) return 1;
    return 0;
}

/* Remove what a failed run may have left. */
static void
clean(UFS *ufs)
{
    static const char *const names[] = {
        WORK "/p/q/d", WORK "/p/q/d/x", WORK "/p/q/old/x", WORK "/p/old/d/x",
        WORK "/p/q", WORK "/v/x", WORK "/v/d/x", WORK "/gone/x", WORK "/e/x"
    };
    static const char *const dirs[] = {
        WORK "/p/q/d/s", WORK "/p/q/old/s", WORK "/p/old/d/s", WORK "/p/q/d",
        WORK "/p/q/old", WORK "/p/old/d", WORK "/p/q", WORK "/p/old",
        WORK "/p", WORK "/v/d/s", WORK "/v/d", WORK "/v/s", WORK "/v",
        WORK "/gone", WORK "/e", WORK
    };
    char     name[UFS_FNAME_MAX + 1];
    unsigned i;

    (void)ufs_chmod(ufs, WORK "/p/q/d", 0755);
    memset(name, 'n', UFS_FNAME_MAX);
    name[UFS_FNAME_MAX] = '\0';
    if (ufs_chgdir(ufs, WORK) == UFSD_RC_OK) {
        (void)ufs_remove(ufs, name);
        (void)ufs_rmdir(ufs, name);
    }
    (void)ufs_chgdir(ufs, "/");
    for (i = 0; i < sizeof names / sizeof names[0]; i++)
        (void)ufs_remove(ufs, names[i]);
    for (i = 0; i < sizeof dirs / sizeof dirs[0]; i++)
        (void)ufs_rmdir(ufs, dirs[i]);
}

static int
build(UFS *ufs)
{
    static const char *const dirs[] = {
        WORK, WORK "/p", WORK "/p/q", WORK "/p/q/d", WORK "/p/q/d/s",
        WORK "/v", WORK "/v/s", WORK "/v/d", WORK "/v/d/s"
    };

    for (unsigned i = 0; i < sizeof dirs / sizeof dirs[0]; i++)
        if (ufs_mkdir(ufs, dirs[i]) != UFSD_RC_OK) return 0;
    return nm_put_file(ufs, WORK "/p/q/d/x", 100U, 1)
           && nm_put_file(ufs, WORK "/v/x", 100U, 2)
           && nm_put_file(ufs, WORK "/v/d/x", 100U, 3);
}

/* The four requests against a server that does not know them. */
static void
test_old_server(UFS *ufs)
{
    UFSDDESC *d = ufs_diropen(ufs, WORK "/p/q/d", NULL);

    CHECK(ufs_ldiropen(ufs, WORK "/p/q/d") == NULL, "old server: ldiropen");
    CHECK_EQ(ufs_last_rc(ufs), UFSD_RC_NOTIMPL, "old server: ldiropen rc");
    CHECK(d != NULL, "old server: diropen works");
    CHECK(ufs_diropenat(ufs, d, "s") == NULL, "old server: diropenat");
    CHECK_EQ(ufs_last_rc(ufs), UFSD_RC_NOTIMPL, "old server: diropenat rc");
    CHECK_EQ(ufs_removeat(ufs, d, "x"), UFSD_RC_NOTIMPL, "old server: removeat");
    CHECK_EQ(ufs_rmdirat(ufs, d, "s"), UFSD_RC_NOTIMPL, "old server: rmdirat");
    CHECK(exists(ufs, WORK "/p/q/d/x") && exists(ufs, WORK "/p/q/d/s"),
          "old server: nothing was removed");
    ufs_dirclose(&d);
}

static void
test_names(UFS *ufs)
{
    UFSDDESC *d, *s;
    char      name[UFS_FNAME_MAX + 2];

    printf("--- names and kinds ---\n");
    d = ufs_ldiropen(ufs, WORK "/p/q/d");
    CHECK(d != NULL, "names: ldiropen");
    CHECK(lists(d, "x"), "names: it lists the directory");

    CHECK_EQ(ufs_removeat(ufs, d, "."), UFSD_RC_INVALID, "names: dot");
    CHECK_EQ(ufs_rmdirat(ufs, d, ".."), UFSD_RC_INVALID, "names: dot dot");
    CHECK_EQ(ufs_removeat(ufs, d, "s/x"), UFSD_RC_INVALID, "names: slash");
    CHECK_EQ(ufs_removeat(ufs, d, ""), UFSD_RC_INVALID, "names: empty");
    CHECK_EQ(ufs_removeat(ufs, d, "none"), UFSD_RC_NOFILE, "names: no entry");
    CHECK_EQ(ufs_removeat(ufs, d, "s"), UFSD_RC_ISDIR, "kind: removeat a dir");
    CHECK_EQ(ufs_rmdirat(ufs, d, "x"), UFSD_RC_NOTDIR, "kind: rmdirat a file");
    CHECK(ufs_diropenat(ufs, d, "x") == NULL, "kind: diropenat a file");
    CHECK_EQ(ufs_last_rc(ufs), UFSD_RC_NOTDIR, "kind: diropenat a file, rc");

    memset(name, 'n', UFS_FNAME_MAX);
    name[UFS_FNAME_MAX] = '\0';
    CHECK_EQ(ufs_chgdir(ufs, WORK "/p/q/d"), UFSD_RC_OK, "255: chgdir");
    CHECK(nm_put_file(ufs, name, 10U, 7), "255: a file");
    CHECK_EQ(ufs_removeat(ufs, d, name), UFSD_RC_OK, "255: removeat");
    CHECK(!exists(ufs, name), "255: the file is gone");
    CHECK_EQ(ufs_mkdir(ufs, name), UFSD_RC_OK, "255: a directory");
    s = ufs_diropenat(ufs, d, name);
    CHECK(lists(s, ".."), "255: diropenat");
    ufs_dirclose(&s);
    CHECK_EQ(ufs_rmdirat(ufs, d, name), UFSD_RC_OK, "255: rmdirat");
    CHECK(!exists(ufs, name), "255: the directory is gone");
    CHECK_EQ(ufs_chgdir(ufs, "/"), UFSD_RC_OK, "255: back");

    /* the rights are checked at the call, not at the open */
    CHECK_EQ(ufs_chmod(ufs, WORK "/p/q/d", 0500), UFSD_RC_OK, "rights: r-x");
    CHECK_EQ(ufs_removeat(ufs, d, "x"), UFSD_RC_EACCES, "rights: removeat, no w");
    CHECK_EQ(ufs_rmdirat(ufs, d, "s"), UFSD_RC_EACCES, "rights: rmdirat, no w");
    CHECK_EQ(ufs_chmod(ufs, WORK "/p/q/d", 0600), UFSD_RC_OK, "rights: rw-");
    CHECK(ufs_diropenat(ufs, d, "s") == NULL, "rights: no search");
    CHECK_EQ(ufs_last_rc(ufs), UFSD_RC_EACCES, "rights: diropenat, no x");
    CHECK_EQ(ufs_chmod(ufs, WORK "/p/q/d", 0755), UFSD_RC_OK, "rights: back");
    CHECK(exists(ufs, WORK "/p/q/d/x"), "rights: nothing was removed");
    ufs_dirclose(&d);
}

/* The opened directory is renamed and a link takes its name, then the same
** with the directory above it. */
static void
test_renamed(UFS *ufs)
{
    UFSDDESC *q, *d;

    printf("--- renamed ---\n");
    q = ufs_diropen(ufs, WORK "/p/q", NULL);
    d = ufs_ldiropen(ufs, WORK "/p/q/d");
    CHECK(q != NULL && d != NULL, "renamed: handles");
    CHECK_EQ(ufs_rename(ufs, WORK "/p/q/d", WORK "/p/q/old"), UFSD_RC_OK,
             "renamed: d");
    CHECK_EQ(ufs_symlink(ufs, WORK "/v", WORK "/p/q/d"), UFSD_RC_OK,
             "renamed: link");

    CHECK(ufs_diropenat(ufs, q, "d") == NULL, "renamed: diropenat on the link");
    CHECK_EQ(ufs_last_rc(ufs), UFSD_RC_NOTDIR, "renamed: NOTDIR");
    CHECK_EQ(ufs_rmdirat(ufs, q, "d"), UFSD_RC_NOTDIR, "renamed: rmdirat on it");
    CHECK(ufs_ldiropen(ufs, WORK "/p/q/d") == NULL, "renamed: ldiropen on it");
    CHECK_EQ(ufs_last_rc(ufs), UFSD_RC_NOTDIR, "renamed: ldiropen NOTDIR");

    CHECK_EQ(ufs_removeat(ufs, d, "x"), UFSD_RC_OK, "renamed: removeat");
    CHECK(!exists(ufs, WORK "/p/q/old/x"), "renamed: x went from the opened one");
    CHECK(nm_file_is(ufs, WORK "/v/x", 100U, 2), "renamed: /v/x is as it was");
    CHECK_EQ(ufs_removeat(ufs, q, "d"), UFSD_RC_OK, "renamed: removeat the link");
    CHECK(nm_file_is(ufs, WORK "/v/x", 100U, 2), "renamed: its target stays");

    /* further up: /p/q becomes a link to /v, which holds d/s and d/x */
    CHECK_EQ(ufs_rename(ufs, WORK "/p/q", WORK "/p/old"), UFSD_RC_OK, "above: q");
    CHECK_EQ(ufs_symlink(ufs, WORK "/v", WORK "/p/q"), UFSD_RC_OK, "above: link");
    CHECK_EQ(ufs_rename(ufs, WORK "/p/old/old", WORK "/p/old/d"), UFSD_RC_OK,
             "above: d under its old name");
    CHECK(nm_put_file(ufs, WORK "/p/old/d/x", 100U, 4), "above: x again");
    CHECK_EQ(ufs_removeat(ufs, d, "x"), UFSD_RC_OK, "above: removeat");
    CHECK_EQ(ufs_rmdirat(ufs, d, "s"), UFSD_RC_OK, "above: rmdirat");
    CHECK(!exists(ufs, WORK "/p/old/d/x") && !exists(ufs, WORK "/p/old/d/s"),
          "above: both went from the opened directory");
    CHECK(nm_file_is(ufs, WORK "/v/d/x", 100U, 3), "above: /v/d/x is as it was");
    CHECK(exists(ufs, WORK "/v/d/s"), "above: /v/d/s is as it was");

    ufs_dirclose(&d);
    ufs_dirclose(&q);
}

static void
test_gone_and_mounts(UFS *ufs)
{
    UFSDDESC *w, *d, *u;

    printf("--- removed directory, mount points ---\n");
    w = ufs_diropen(ufs, WORK, NULL);
    CHECK_EQ(ufs_mkdir(ufs, WORK "/gone"), UFSD_RC_OK, "removed: a directory");
    d = ufs_diropenat(ufs, w, "gone");
    CHECK(d != NULL, "removed: handle");
    CHECK_EQ(ufs_rmdirat(ufs, w, "gone"), UFSD_RC_OK, "removed: rmdirat of it");
    CHECK_EQ(ufs_mkdir(ufs, WORK "/e"), UFSD_RC_OK, "removed: another one");
    CHECK(nm_put_file(ufs, WORK "/e/x", 100U, 5), "removed: with a file");
    CHECK_EQ(ufs_removeat(ufs, d, "x"), UFSD_RC_NOFILE, "removed: removeat");
    CHECK_EQ(ufs_rmdirat(ufs, d, "x"), UFSD_RC_NOFILE, "removed: rmdirat");
    CHECK(ufs_diropenat(ufs, d, "x") == NULL, "removed: diropenat");
    CHECK_EQ(ufs_last_rc(ufs), UFSD_RC_NOFILE, "removed: diropenat rc");
    CHECK(nm_file_is(ufs, WORK "/e/x", 100U, 5), "removed: the new one is untouched");
    ufs_dirclose(&d);
    ufs_dirclose(&w);

    u = ufs_diropen(ufs, "/u", NULL);
    CHECK(u != NULL, "mount: handle on /u");
    CHECK(ufs_diropenat(ufs, u, "ibmuser") == NULL, "mount: diropenat");
    CHECK_EQ(ufs_last_rc(ufs), UFSD_RC_XDEV, "mount: XDEV");
    CHECK_EQ(ufs_rmdirat(ufs, u, "ibmuser"), UFSD_RC_INVALID, "mount: rmdirat");
    CHECK_EQ(ufs_removeat(ufs, u, "ibmuser"), UFSD_RC_ISDIR, "mount: removeat");
    CHECK(exists(ufs, WORK), "mount: what is mounted is there");
    ufs_dirclose(&u);
}

int
main(void)
{
    UFS      *ufs;
    unsigned  before;

    printf("TSTUFSAT: directory-relative calls (#645)\n");
    ufs = ufsnew();
    CHECK(ufs != NULL, "session: UFSD is running");
    if (ufs == NULL) return mbt_test_summary("TSTUFSAT");

    clean(ufs);
    before = free_blocks(ufs, HOME);
    CHECK(build(ufs), "the tree is built");

    if (ufs_ldiropen(ufs, WORK) == NULL
        && ufs_last_rc(ufs) == UFSD_RC_NOTIMPL) {
        test_old_server(ufs);
        CHECK(0, "the server knows the requests (UFSD 2.1.0)");
    }
    else {
        test_names(ufs);
        test_renamed(ufs);
        test_gone_and_mounts(ufs);
    }

    clean(ufs);
    CHECK(!exists(ufs, WORK), "the working directory is removed");
    CHECK_EQ(free_blocks(ufs, HOME), before, "every block is free again");
    ufsfree(&ufs);

    return mbt_test_summary("TSTUFSAT");
}
