/* TSTUFSNV.C - names and links against a running server (#213)
**
** MVS-only: drives UFSD through libufs.  RENAME, LINK, UTIME and STATFS with
** their error codes, and an open file that outlives its last name, on the
** filesystems a standard UFSD has mounted (the MVS/CE image's UFSDPRM0):
**
**   /u/ibmuser   read/write, one owner     (the working area, HOME/NMTEST)
**   /www         read-only                 (the other filesystem, for EXDEV,
**                                           and for the read-only refusal)
**
** A system without one of them skips what needs it, with a message.  The
** host test (test/host/tstufsnm.c) has the same cases against RAM volumes and
** also audits the volumes after a stop at every block write; this test is
** the check that the server on MVS answers the same way.
**
** The test leaves the working filesystem as it found it: every name it makes
** it removes, and the free blocks are counted before and after.
*/

#include <mbtcheck.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <mvs/apf.h>
#include "libufs.h"
#include "../common/nmutil.h"

#define HOME  "/u/ibmuser"
#define WORK  HOME "/NMTEST"
#define OTHER "/www"
#define OWNER "IBMUSER"

/* ============================================================
** Helpers
** ============================================================ */

/* A time every format keeps as given: milliseconds since 1970 (2023-11-14 and
** tag days later, 456 ms into the second), most significant word first as on
** MVS.  nv_stamp() makes eight arbitrary bytes, which format 1 stores as they
** are; format 2 keeps seconds and nanoseconds, so only a real time comes back
** the same. */
static mtime64_t
nv_stamp(unsigned tag)
{
    static const unsigned lo[] =
        { 0xCFE569C8U, 0xD50BC5C8U, 0xDA3221C8U, 0xDF587DC8U };
    unsigned w[2];
    mtime64_t t;

    w[0] = 0x18BU;
    w[1] = lo[tag];
    memcpy(&t, w, sizeof t);
    return t;
}

static unsigned
free_blocks(UFS *ufs, const char *path)
{
    UFSSTATFS s;

    if (ufs_statfs(ufs, path, &s) != UFSD_RC_OK) return 0xFFFFFFFFU;
    return s.bfree;
}

/* Remove what a failed run may have left. */
static void
clean(UFS *ufs)
{
    static const char *names[] = {
        WORK "/f", WORK "/g", WORK "/h", WORK "/e", WORK "/open",
        WORK "/d/h", WORK "/d/i", WORK "/a/s/x", WORK "/b/t/x",
        WORK "/b/t/y", WORK "/c/x", WORK "/more", WORK "/l", WORK "/k",
        WORK "/l2", WORK "/ld", WORK "/dang", WORK "/lo", WORK "/p1", WORK "/p2",
        WORK "/s/x"
    };
    static const char *dirs[] = {
        WORK "/a/s", WORK "/a/u", WORK "/b/t", WORK "/a", WORK "/b",
        WORK "/c", WORK "/d", WORK "/s", WORK "/p/q/r", WORK "/p/q", WORK "/p", WORK
    };
    unsigned i;

    for (i = 0; i < sizeof names / sizeof names[0]; i++)
        (void)ufs_remove(ufs, names[i]);
    for (i = 0; i < sizeof dirs / sizeof dirs[0]; i++)
        (void)ufs_rmdir(ufs, dirs[i]);
}

/* ============================================================
** STATFS
** ============================================================ */

static void
test_statfs(UFS *ufs, int have_other)
{
    UFSSTATFS s;
    unsigned  b;

    printf("--- STATFS ---\n");
    CHECK_EQ(ufs_statfs(ufs, HOME, &s), UFSD_RC_OK, "statfs of the home filesystem");
    for (b = 512U; b < s.bsize; b <<= 1) ;
    CHECK(s.bsize >= 512U && b == s.bsize, "statfs: block size is a power of two");
    CHECK(s.blocks > 0U && s.bfree <= s.blocks, "statfs: free blocks within the total");
    CHECK(s.files > 0U && s.ffree <= s.files, "statfs: free inodes within the total");
    CHECK(s.namemax == 59U || s.namemax == 255U, "statfs: longest name (59 in format 1, 255 in format 2)");
    CHECK(s.flags & UFS_STFS_OWNER, "statfs: the home filesystem has an owner");
    CHECK_EQ(s.flags & UFS_STFS_RDONLY, 0U, "statfs: and is read/write");

    CHECK_EQ(ufs_statfs(ufs, WORK, &s), UFSD_RC_OK, "statfs: a directory of it");
    CHECK_EQ(ufs_statfs(ufs, WORK "/nofile", &s), UFSD_RC_NOFILE, "statfs: ENOENT");
    CHECK_EQ(ufs_statfs(ufs, "", &s), UFSD_RC_INVALID, "statfs: empty path");

    if (have_other) {
        CHECK_EQ(ufs_statfs(ufs, OTHER, &s), UFSD_RC_OK, "statfs of the other filesystem");
        CHECK(s.flags & UFS_STFS_RDONLY, "statfs: it is read-only");
    }
}

/* ============================================================
** UTIME
** ============================================================ */

static void
test_utime(UFS *ufs, int have_other)
{
    mtime64_t a1 = nv_stamp(1), m1 = nv_stamp(2), m2 = nv_stamp(3);
    UFSDLIST  st, st2;

    printf("--- UTIME ---\n");
    CHECK(nm_put_file(ufs, WORK "/f", 100U, 1), "utime: file written");
    CHECK_EQ(ufs_utime(ufs, WORK "/f", &a1, &m1), UFSD_RC_OK, "utime: both times");
    CHECK_EQ(ufs_stat(ufs, WORK "/f", &st), UFSD_RC_OK, "utime: stat");
    CHECK(nm_same8(&st.mtime, &m1), "utime: modification time is the one given");
    CHECK_EQ(st.filesize, 100U, "utime: size untouched");
    CHECK_EQ(ufs_utime(ufs, WORK "/f", NULL, &m2), UFSD_RC_OK, "utime: no access time");
    ufs_stat(ufs, WORK "/f", &st);
    CHECK(nm_same8(&st.mtime, &m2), "utime: modification time as given");
    CHECK_EQ(ufs_utime(ufs, WORK "/f", &a1, NULL), UFSD_RC_OK, "utime: no modification time");
    ufs_stat(ufs, WORK "/f", &st2);
    CHECK(!nm_same8(&st2.mtime, &m2) && !nm_same8(&st2.mtime, &m1),
          "utime: the modification time became the current time");
    CHECK_EQ(ufs_utime(ufs, WORK "/f", NULL, NULL), UFSD_RC_OK, "utime: neither");
    CHECK_EQ(ufs_utime(ufs, WORK, &a1, &m1), UFSD_RC_OK, "utime: a directory");
    CHECK_EQ(ufs_utime(ufs, WORK "/nofile", &a1, &m1), UFSD_RC_NOFILE, "utime: ENOENT");
    CHECK_EQ(ufs_utime(ufs, "", &a1, &m1), UFSD_RC_INVALID, "utime: empty path");
    if (have_other)
        CHECK_EQ(ufs_utime(ufs, OTHER, &a1, &m1), UFSD_RC_ROFS, "utime: read-only filesystem");
    ufs_remove(ufs, WORK "/f");
}

/* ============================================================
** LINK
** ============================================================ */

static void
test_link(UFS *ufs, int have_other)
{
    unsigned ino, free0, free1;

    printf("--- LINK ---\n");
    CHECK_EQ(ufs_mkdir(ufs, WORK "/d"), UFSD_RC_OK, "link: directory");
    free0 = free_blocks(ufs, HOME);
    CHECK(nm_put_file(ufs, WORK "/f", 5000U, 7), "link: file written");
    free1 = free_blocks(ufs, HOME);
    ino = nm_ino_of(ufs, WORK "/f");

    CHECK_EQ(ufs_link(ufs, WORK "/f", WORK "/g"), UFSD_RC_OK, "link: second name");
    CHECK_EQ(nm_ino_of(ufs, WORK "/g"), ino, "link: same inode");
    CHECK_EQ(nm_nlink_of(ufs, WORK "/f"), 2, "link: two links");
    CHECK(nm_file_is(ufs, WORK "/g", 5000U, 7), "link: content through the new name");
    CHECK_EQ(free_blocks(ufs, HOME), free1, "link: no block used");
    CHECK_EQ(ufs_link(ufs, WORK "/f", WORK "/d/h"), UFSD_RC_OK, "link: into another directory");
    CHECK_EQ(nm_nlink_of(ufs, WORK "/d/h"), 3, "link: three links");

    CHECK_EQ(ufs_remove(ufs, WORK "/f"), UFSD_RC_OK, "link: first name removed");
    CHECK_EQ(ufs_remove(ufs, WORK "/g"), UFSD_RC_OK, "link: second name removed");
    CHECK_EQ(free_blocks(ufs, HOME), free1, "link: blocks kept while a name is left");
    CHECK(nm_file_is(ufs, WORK "/d/h", 5000U, 7), "link: content still there");
    CHECK_EQ(ufs_remove(ufs, WORK "/d/h"), UFSD_RC_OK, "link: last name removed");
    CHECK_EQ(free_blocks(ufs, HOME), free0, "link: the last name frees the blocks");

    CHECK(nm_put_file(ufs, WORK "/f", 10U, 1), "link: file for the errors");
    CHECK(nm_put_file(ufs, WORK "/e", 10U, 2), "link: second file");
    CHECK_EQ(ufs_link(ufs, WORK "/nofile", WORK "/x"), UFSD_RC_NOFILE, "link: ENOENT, old name");
    CHECK_EQ(ufs_link(ufs, WORK "/f", WORK "/e"), UFSD_RC_EXIST, "link: EEXIST");
    CHECK_EQ(ufs_link(ufs, WORK "/f", WORK "/nodir/x"), UFSD_RC_NOFILE, "link: ENOENT, new directory");
    CHECK_EQ(ufs_link(ufs, WORK "/f", WORK "/e/x"), UFSD_RC_NOTDIR, "link: ENOTDIR");
    CHECK_EQ(ufs_link(ufs, WORK "/d", WORK "/dd"), UFSD_RC_PERM, "link: EPERM, a directory");
    CHECK_EQ(ufs_link(ufs, WORK "/d", WORK "/d"), UFSD_RC_EXIST, "link: EEXIST before EPERM");
    CHECK_EQ(ufs_link(ufs, "", WORK "/x"), UFSD_RC_INVALID, "link: empty path");
    if (have_other) {
        CHECK_EQ(ufs_link(ufs, WORK "/f", OTHER "/NMLINK"), UFSD_RC_XDEV, "link: EXDEV");
        CHECK(!nm_exists(ufs, OTHER "/NMLINK"), "link: and no name made");
    }
    CHECK_EQ(nm_nlink_of(ufs, WORK "/f"), 1, "link: the refused requests changed nothing");
    ufs_remove(ufs, WORK "/f");
    ufs_remove(ufs, WORK "/e");
    ufs_rmdir(ufs, WORK "/d");
}

/* ============================================================
** RENAME
** ============================================================ */

static void
test_rename(UFS *ufs, int have_other)
{
    unsigned ino, a_ino, b_ino, free0, free1;
    UFSFILE *r;

    printf("--- RENAME ---\n");
    free0 = free_blocks(ufs, HOME);
    CHECK(nm_put_file(ufs, WORK "/f", 5000U, 7), "rename: file written");
    CHECK_EQ(ufs_mkdir(ufs, WORK "/d"), UFSD_RC_OK, "rename: directory");
    ino = nm_ino_of(ufs, WORK "/f");

    CHECK_EQ(ufs_rename(ufs, WORK "/f", WORK "/g"), UFSD_RC_OK, "rename: same directory");
    CHECK(!nm_exists(ufs, WORK "/f"), "rename: old name gone");
    CHECK_EQ(nm_ino_of(ufs, WORK "/g"), ino, "rename: same inode");
    CHECK(nm_file_is(ufs, WORK "/g", 5000U, 7), "rename: content kept");
    CHECK_EQ(ufs_rename(ufs, WORK "/g", WORK "/d/h"), UFSD_RC_OK, "rename: other directory");
    CHECK_EQ(nm_ino_of(ufs, WORK "/d/h"), ino, "rename: same inode, other directory");
    CHECK_EQ(ufs_rename(ufs, WORK "/d/h", WORK "/d/h"), UFSD_RC_OK, "rename: onto itself");
    CHECK_EQ(nm_nlink_of(ufs, WORK "/d/h"), 1, "rename: one link");

    /* over a file, and over a file that is open */
    CHECK(nm_put_file(ufs, WORK "/f", 100U, 1), "rename: file to move");
    CHECK(nm_put_file(ufs, WORK "/g", 20000U, 2), "rename: file to be replaced");
    free1 = free_blocks(ufs, HOME);
    CHECK_EQ(ufs_rename(ufs, WORK "/f", WORK "/g"), UFSD_RC_OK, "rename: over a file");
    CHECK(free_blocks(ufs, HOME) > free1, "rename: the replaced file's blocks are free");
    CHECK(nm_file_is(ufs, WORK "/g", 100U, 1), "rename: the name holds the moved file");
    ufs_remove(ufs, WORK "/g");

    CHECK(nm_put_file(ufs, WORK "/f", 100U, 1), "rename: file to move again");
    CHECK(nm_put_file(ufs, WORK "/g", 20000U, 3), "rename: file to be replaced, open");
    free1 = free_blocks(ufs, HOME);
    r = ufs_fopen(ufs, WORK "/g", "r");
    CHECK(r != NULL, "rename: opened");
    CHECK_EQ(ufs_rename(ufs, WORK "/f", WORK "/g"), UFSD_RC_OK, "rename: over an open file");
    CHECK_EQ(free_blocks(ufs, HOME), free1, "rename: the open file keeps its blocks");
    CHECK(r != NULL && nm_read_matches(r, 20000U, 3), "rename: and reads on");
    ufs_fclose(&r);
    CHECK(free_blocks(ufs, HOME) > free1, "rename: the close frees them");
    ufs_remove(ufs, WORK "/g");
    ufs_remove(ufs, WORK "/d/h");

    /* directories */
    CHECK_EQ(ufs_mkdir(ufs, WORK "/a"), UFSD_RC_OK, "rename: /a");
    CHECK_EQ(ufs_mkdir(ufs, WORK "/b"), UFSD_RC_OK, "rename: /b");
    CHECK_EQ(ufs_mkdir(ufs, WORK "/a/s"), UFSD_RC_OK, "rename: /a/s");
    CHECK(nm_put_file(ufs, WORK "/a/s/x", 100U, 1), "rename: /a/s/x");
    a_ino = nm_ino_of(ufs, WORK "/a");
    b_ino = nm_ino_of(ufs, WORK "/b");
    ino   = nm_ino_of(ufs, WORK "/a/s");
    CHECK_EQ(nm_nlink_of(ufs, WORK "/a"), 3, "rename: /a counts its subdirectory");
    CHECK_EQ(ufs_rename(ufs, WORK "/a/s", WORK "/a/u"), UFSD_RC_OK, "rename: directory, same parent");
    CHECK_EQ(nm_dotdot_of(ufs, WORK "/a/u"), a_ino, "rename: .. still names /a");
    CHECK_EQ(ufs_rename(ufs, WORK "/a/u", WORK "/b/t"), UFSD_RC_OK, "rename: directory to another parent");
    CHECK_EQ(nm_ino_of(ufs, WORK "/b/t"), ino, "rename: same inode");
    CHECK_EQ(nm_dotdot_of(ufs, WORK "/b/t"), b_ino, "rename: .. now names /b");
    CHECK_EQ(nm_nlink_of(ufs, WORK "/a"), 2, "rename: /a lost a subdirectory");
    CHECK_EQ(nm_nlink_of(ufs, WORK "/b"), 3, "rename: /b gained one");
    CHECK(nm_file_is(ufs, WORK "/b/t/x", 100U, 1), "rename: contents reachable at the new place");

    CHECK_EQ(ufs_mkdir(ufs, WORK "/c"), UFSD_RC_OK, "rename: /c, empty");
    CHECK_EQ(ufs_mkdir(ufs, WORK "/e"), UFSD_RC_OK, "rename: /e");
    CHECK(nm_put_file(ufs, WORK "/e/y", 10U, 1), "rename: /e/y");
    CHECK_EQ(ufs_rename(ufs, WORK "/c", WORK "/e"), UFSD_RC_NOTEMPTY, "rename: ENOTEMPTY");
    ufs_remove(ufs, WORK "/e/y");
    ufs_rmdir(ufs, WORK "/e");
    ufs_remove(ufs, WORK "/b/t/x");
    CHECK_EQ(ufs_rename(ufs, WORK "/b/t", WORK "/c"), UFSD_RC_OK, "rename: directory over an empty directory");
    CHECK_EQ(nm_nlink_of(ufs, WORK "/b"), 2, "rename: /b lost its subdirectory");
    CHECK_EQ(nm_dotdot_of(ufs, WORK "/c"), nm_ino_of(ufs, WORK), "rename: .. names the work directory");

    CHECK(nm_put_file(ufs, WORK "/f", 10U, 1), "rename: /f");
    CHECK_EQ(ufs_rename(ufs, WORK "/f", WORK "/c"), UFSD_RC_ISDIR, "rename: EISDIR");
    CHECK_EQ(ufs_rename(ufs, WORK "/c", WORK "/f"), UFSD_RC_NOTDIR, "rename: ENOTDIR");
    CHECK_EQ(ufs_rename(ufs, WORK "/f", WORK "/f/x"), UFSD_RC_NOTDIR, "rename: ENOTDIR, parent is a file");

    CHECK_EQ(ufs_mkdir(ufs, WORK "/p"), UFSD_RC_OK, "rename: /p");
    CHECK_EQ(ufs_mkdir(ufs, WORK "/p/q"), UFSD_RC_OK, "rename: /p/q");
    CHECK_EQ(ufs_mkdir(ufs, WORK "/p/q/r"), UFSD_RC_OK, "rename: /p/q/r");
    CHECK_EQ(ufs_rename(ufs, WORK "/p", WORK "/p/q/r/z"), UFSD_RC_INVALID, "rename: EINVAL, below itself");
    CHECK_EQ(ufs_rename(ufs, WORK "/p", WORK "/p/z"), UFSD_RC_INVALID, "rename: EINVAL, directly below itself");
    CHECK_EQ(ufs_rename(ufs, WORK "/p/q/r", WORK "/p/z"), UFSD_RC_OK, "rename: up one level");
    ufs_rmdir(ufs, WORK "/p/z");
    ufs_rmdir(ufs, WORK "/p/q");
    ufs_rmdir(ufs, WORK "/p");

    CHECK_EQ(ufs_rename(ufs, WORK "/nofile", WORK "/x"), UFSD_RC_NOFILE, "rename: ENOENT, old name");
    CHECK_EQ(ufs_rename(ufs, WORK "/f", WORK "/nodir/x"), UFSD_RC_NOFILE, "rename: ENOENT, new directory");
    CHECK_EQ(ufs_rename(ufs, "/", WORK "/x"), UFSD_RC_INVALID, "rename: EINVAL, the root");
    CHECK_EQ(ufs_rename(ufs, WORK "/c/.", WORK "/x"), UFSD_RC_INVALID, "rename: EINVAL, .");
    CHECK_EQ(ufs_rename(ufs, "", WORK "/x"), UFSD_RC_INVALID, "rename: empty path");
    if (have_other) {
        CHECK_EQ(ufs_rename(ufs, WORK "/f", OTHER "/NMMOVE"), UFSD_RC_XDEV, "rename: EXDEV");
        CHECK(nm_exists(ufs, WORK "/f") && !nm_exists(ufs, OTHER "/NMMOVE"),
              "rename: and nothing moved");
        CHECK_EQ(ufs_rename(ufs, WORK "/c", OTHER "/NMMOVE"), UFSD_RC_XDEV, "rename: EXDEV, a directory");
        CHECK_EQ(ufs_rename(ufs, OTHER "/NMMOVE", WORK "/x"), UFSD_RC_NOFILE, "rename: ENOENT on the other filesystem");
    }
    ufs_remove(ufs, WORK "/f");
    ufs_rmdir(ufs, WORK "/a");
    ufs_rmdir(ufs, WORK "/b");
    ufs_rmdir(ufs, WORK "/c");
    ufs_rmdir(ufs, WORK "/d");
    CHECK_EQ(free_blocks(ufs, HOME), free0, "rename: every block is back");
}

/* ============================================================
** An open file outlives its last name
** ============================================================ */

#define BIG 40000U

static void
test_open(UFS *ufs)
{
    UFSFILE *r, *r2, *w;
    unsigned free0, free_with, used;
    UFS     *other;

    printf("--- an open file outlives its last name ---\n");
    free0 = free_blocks(ufs, HOME);
    CHECK(nm_put_file(ufs, WORK "/open", BIG, 11), "open: file written");
    free_with = free_blocks(ufs, HOME);
    used = free0 - free_with;
    CHECK(used > 0U, "open: the file takes blocks");

    r = ufs_fopen(ufs, WORK "/open", "r");
    CHECK(r != NULL, "open: opened for reading");
    CHECK_EQ(ufs_remove(ufs, WORK "/open"), UFSD_RC_OK, "open: removed while open");
    CHECK(!nm_exists(ufs, WORK "/open"), "open: the name is gone");
    CHECK_EQ(free_blocks(ufs, HOME), free_with, "open: the blocks are still the file's");
    CHECK(nm_put_file(ufs, WORK "/open", 3000U, 12), "open: the name is used again");
    CHECK(r != NULL && nm_read_matches(r, BIG, 11), "open: the open file reads all it had");
    ufs_fclose(&r);
    ufs_remove(ufs, WORK "/open");
    CHECK_EQ(free_blocks(ufs, HOME), free0, "open: the close freed every block");

    /* two readers */
    CHECK(nm_put_file(ufs, WORK "/open", BIG, 13), "open: file for two readers");
    free_with = free_blocks(ufs, HOME);
    r  = ufs_fopen(ufs, WORK "/open", "r");
    r2 = ufs_fopen(ufs, WORK "/open", "r");
    ufs_remove(ufs, WORK "/open");
    ufs_fclose(&r);
    CHECK_EQ(free_blocks(ufs, HOME), free_with, "open: the first close frees nothing");
    CHECK(r2 != NULL && nm_read_matches(r2, BIG, 13), "open: the other reader reads on");
    ufs_fclose(&r2);
    CHECK_EQ(free_blocks(ufs, HOME), free0, "open: the last close frees everything");

    /* a writer keeps writing */
    w = ufs_fopen(ufs, WORK "/open", "w");
    CHECK(w != NULL, "open: a writer");
    if (w != NULL) {
        unsigned char *buf = (unsigned char *)malloc(BIG);

        nm_fill(buf, BIG, 14);
        CHECK_EQ(ufs_fwrite(buf, 1, BIG / 2U, w), BIG / 2U, "open: first half");
        ufs_fsync(w);
        CHECK_EQ(ufs_remove(ufs, WORK "/open"), UFSD_RC_OK, "open: removed under the writer");
        CHECK_EQ(ufs_fwrite(buf + BIG / 2U, 1, BIG / 2U, w), BIG / 2U, "open: second half");
        ufs_fclose(&w);
        free(buf);
    }
    CHECK_EQ(free_blocks(ufs, HOME), free0, "open: the writer's close frees what it took");

    /* the session of the last reader ends without a close */
    CHECK(nm_put_file(ufs, WORK "/open", BIG, 15), "open: file for the session case");
    other = ufsnew();
    CHECK(other != NULL, "open: second session");
    if (other != NULL) {
        r = ufs_fopen(other, WORK "/open", "r");
        CHECK(r != NULL, "open: opened in the second session");
        CHECK_EQ(ufs_remove(ufs, WORK "/open"), UFSD_RC_OK, "open: removed in the first");
        CHECK(free_blocks(ufs, HOME) < free0, "open: still held by the second session");
        ufsfree(&other);                  /* closes the session, not the file */
    }
    CHECK_EQ(free_blocks(ufs, HOME), free0, "open: the end of the session freed it");
}

/* ============================================================
** Symbolic links: the name RENAME and LINK work on is the link itself, UTIME
** and STATFS look through it
** ============================================================ */

static int
is_link(UFS *ufs, const char *path)
{
    UFSDLIST st;

    return ufs_lstat(ufs, path, &st) == UFSD_RC_OK && st.attr[0] == 'l';
}

static unsigned
link_ino(UFS *ufs, const char *path)
{
    UFSDLIST st;

    return ufs_lstat(ufs, path, &st) == UFSD_RC_OK ? st.inode_number : 0U;
}

static void
test_symlinks(UFS *ufs, int have_other)
{
    UFSDLIST  st;
    UFSSTATFS sf;
    mtime64_t a1 = nv_stamp(1), m1 = nv_stamp(2);
    unsigned  fino, lino;

    printf("--- symbolic links ---\n");
    CHECK(nm_put_file(ufs, WORK "/f", 100U, 1), "symlinks: file written");
    CHECK_EQ(ufs_mkdir(ufs, WORK "/s"), UFSD_RC_OK, "symlinks: directory");
    CHECK(nm_put_file(ufs, WORK "/s/x", 50U, 2), "symlinks: file in it");
    fino = nm_ino_of(ufs, WORK "/f");
    CHECK_EQ(ufs_symlink(ufs, WORK "/f", WORK "/l"), UFSD_RC_OK, "symlinks: link to a file");
    CHECK_EQ(ufs_symlink(ufs, WORK "/s", WORK "/ld"), UFSD_RC_OK, "symlinks: link to a directory");
    CHECK_EQ(ufs_symlink(ufs, WORK "/nowhere", WORK "/dang"), UFSD_RC_OK, "symlinks: dangling link");
    lino = link_ino(ufs, WORK "/l");

    CHECK_EQ(ufs_link(ufs, WORK "/l", WORK "/l2"), UFSD_RC_OK, "link: a name for the link");
    CHECK_EQ(link_ino(ufs, WORK "/l2"), lino, "link: the link's inode, not the file's");
    CHECK(is_link(ufs, WORK "/l2"), "link: a symbolic link");
    CHECK_EQ(ufs_lstat(ufs, WORK "/l", &st), UFSD_RC_OK, "link: lstat");
    CHECK_EQ(st.nlink, 2U, "link: two names");
    CHECK_EQ(nm_nlink_of(ufs, WORK "/f"), 1, "link: the file keeps one name");
    CHECK_EQ(ufs_remove(ufs, WORK "/l2"), UFSD_RC_OK, "link: remove the second name");
    CHECK_EQ(ufs_link(ufs, WORK "/f", WORK "/l"), UFSD_RC_EXIST, "link: onto a link, EEXIST");
    CHECK_EQ(ufs_link(ufs, WORK "/f", WORK "/dang"), UFSD_RC_EXIST, "link: onto a dangling link, EEXIST");
    CHECK_EQ(ufs_link(ufs, WORK "/ld", WORK "/lo"), UFSD_RC_OK, "link: a link to a directory is not a directory");
    CHECK_EQ(ufs_remove(ufs, WORK "/lo"), UFSD_RC_OK, "link: remove it");

    CHECK_EQ(ufs_rename(ufs, WORK "/l", WORK "/k"), UFSD_RC_OK, "rename: a symbolic link");
    CHECK(is_link(ufs, WORK "/k"), "rename: still a link");
    CHECK_EQ(link_ino(ufs, WORK "/k"), lino, "rename: same inode");
    CHECK_EQ(nm_ino_of(ufs, WORK "/f"), fino, "rename: the file stays");
    CHECK_EQ(ufs_rename(ufs, WORK "/k", WORK "/l"), UFSD_RC_OK, "rename: and back");
    CHECK_EQ(ufs_rename(ufs, WORK "/ld/x", WORK "/ld/y"), UFSD_RC_OK, "rename: through a link in the directory part");
    CHECK(nm_file_is(ufs, WORK "/s/y", 50U, 2), "rename: renamed in the directory behind the link");
    CHECK_EQ(ufs_rename(ufs, WORK "/s/y", WORK "/s/x"), UFSD_RC_OK, "rename: back");
    CHECK_EQ(ufs_rename(ufs, WORK "/f", WORK "/ld"), UFSD_RC_OK,
             "rename: a file over a link to a directory replaces the link");
    CHECK(nm_file_is(ufs, WORK "/ld", 100U, 1), "rename: the name holds the file");
    CHECK(nm_exists(ufs, WORK "/s/x"), "rename: the directory is untouched");
    CHECK_EQ(ufs_rename(ufs, WORK "/ld", WORK "/f"), UFSD_RC_OK, "rename: the file back under its name");
    CHECK_EQ(ufs_symlink(ufs, WORK "/s", WORK "/ld"), UFSD_RC_OK, "rename: link to a directory again");
    CHECK_EQ(ufs_rename(ufs, WORK "/s", WORK "/ld"), UFSD_RC_NOTDIR,
             "rename: a directory over a link to a directory, ENOTDIR");

    CHECK_EQ(ufs_symlink(ufs, WORK "/p2", WORK "/p1"), UFSD_RC_OK, "loop: first link");
    CHECK_EQ(ufs_symlink(ufs, WORK "/p1", WORK "/p2"), UFSD_RC_OK, "loop: second link");
    CHECK_EQ(ufs_rename(ufs, WORK "/p1/x", WORK "/q"), UFSD_RC_LOOP, "loop: RENAME, ELOOP");
    CHECK_EQ(ufs_link(ufs, WORK "/p1/x", WORK "/q"), UFSD_RC_LOOP, "loop: LINK, ELOOP");
    CHECK_EQ(ufs_utime(ufs, WORK "/p1", &a1, &m1), UFSD_RC_LOOP, "loop: UTIME, ELOOP");
    CHECK_EQ(ufs_statfs(ufs, WORK "/p1", &sf), UFSD_RC_LOOP, "loop: STATFS, ELOOP");

    CHECK_EQ(ufs_utime(ufs, WORK "/l", &a1, &m1), UFSD_RC_OK, "utime: through a link");
    CHECK_EQ(ufs_stat(ufs, WORK "/f", &st), UFSD_RC_OK, "utime: stat the file");
    CHECK(nm_same8(&st.mtime, &m1), "utime: the file's time is set");
    CHECK_EQ(ufs_utime(ufs, WORK "/dang", &a1, &m1), UFSD_RC_NOFILE, "utime: a dangling link, ENOENT");
    CHECK_EQ(ufs_statfs(ufs, WORK "/dang", &sf), UFSD_RC_NOFILE, "statfs: a dangling link, ENOENT");
    CHECK_EQ(ufs_statfs(ufs, WORK "/ld", &sf), UFSD_RC_OK, "statfs: through a link");
    if (have_other) {
        CHECK_EQ(ufs_symlink(ufs, OTHER, WORK "/lo"), UFSD_RC_OK, "symlinks: link to the other filesystem");
        CHECK_EQ(ufs_statfs(ufs, WORK "/lo", &sf), UFSD_RC_OK, "statfs: link to another filesystem");
        CHECK(sf.flags & UFS_STFS_RDONLY, "statfs: it describes the other filesystem");
        CHECK_EQ(ufs_rename(ufs, WORK "/f", WORK "/lo/f"), UFSD_RC_XDEV, "rename: through a link, EXDEV");
        CHECK_EQ(ufs_link(ufs, WORK "/f", WORK "/lo/f"), UFSD_RC_XDEV, "link: through a link, EXDEV");
        CHECK_EQ(ufs_remove(ufs, WORK "/lo"), UFSD_RC_OK, "symlinks: remove it");
    }

    clean(ufs);
}

int
main(int argc, char **argv)
{
    UFS     *ufs;
    int      rc;
    int      have_other;
    unsigned free0;

    (void)argc;

    rc = clib_apf_setup(argv[0]);
    if (rc) {
        printf("TSTUFSNV: APF setup failed, RC=%d\n", rc);
        return 8;
    }
    ufs = ufsnew();
    if (!ufs) {
        printf("TSTUFSNV: ufsnew() failed -- UFSD running?\n");
        return 8;
    }
    (void)ufs_setuser(ufs, OWNER, "SYS1");

    if (!nm_exists(ufs, HOME)) {
        printf("TSTUFSNV: %s is not mounted, tests skipped\n", HOME);
        ufsfree(&ufs);
        return mbt_test_summary("TSTUFSNV");
    }
    have_other = nm_exists(ufs, OTHER);
    if (!have_other)
        printf("TSTUFSNV: %s is not mounted, EXDEV and read-only checks skipped\n",
               OTHER);

    clean(ufs);
    free0 = free_blocks(ufs, HOME);
    CHECK_EQ(ufs_mkdir(ufs, WORK), UFSD_RC_OK, "work directory");

    test_statfs(ufs, have_other);
    test_utime(ufs, have_other);
    test_link(ufs, have_other);
    test_rename(ufs, have_other);
    test_open(ufs);
    test_symlinks(ufs, have_other);

    clean(ufs);
    CHECK_EQ(free_blocks(ufs, HOME), free0, "the filesystem is as it was found");
    ufsfree(&ufs);
    return mbt_test_summary("TSTUFSNV");
}
