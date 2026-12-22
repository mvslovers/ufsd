/* TSTUFSNV.C - names and links against a running server (#213)
**
** MVS-only: drives UFSD through libufs.  RENAME, LINK, UTIME and STATFS with
** their error codes, and an open file that outlives its last name, on the
** filesystems a standard UFSD has mounted (the MVS/CE image's UFSDPRM0):
**
**   /tmp         read/write, any user      (the working area, /tmp/NMTEST)
**   /u/ibmuser   read/write, one owner     (the other filesystem, for EXDEV)
**   /www         read-only                 (for the read-only refusal)
**
** A system without one of them skips what needs it, with a message.  The
** host test (test/host/tstufsnm.c) has the same cases against RAM volumes and
** also audits the volumes after a stop at every block write; this test is
** the check that the server on MVS answers the same way.
**
** The test leaves /tmp as it found it: every name it makes it removes, and
** the free blocks of /tmp are counted before and after.
*/

#include <mbtcheck.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <mvs/apf.h>
#include "libufs.h"

#define WORK  "/tmp/NMTEST"
#define OWNER "IBMUSER"

/* ============================================================
** Helpers
** ============================================================ */

static void
fill(unsigned char *p, unsigned len, int seed)
{
    unsigned x = (unsigned)(seed * 7919 + 1);
    unsigned k;

    for (k = 0; k < len; k++) {
        x = x * 1103515245U + 12345U;
        p[k] = (unsigned char)(x >> 16);
    }
}

static int
put_file(UFS *ufs, const char *path, unsigned nbytes, int seed)
{
    UFSFILE       *fp = ufs_fopen(ufs, path, "w");
    unsigned char *buf = (unsigned char *)malloc(nbytes ? nbytes : 1U);
    int            ok;

    if (fp == NULL) { free(buf); return 0; }
    fill(buf, nbytes, seed);
    ok = ufs_fwrite(buf, 1, nbytes, fp) == nbytes;
    ufs_fclose(&fp);
    free(buf);
    return ok;
}

static int
read_matches(UFSFILE *fp, unsigned nbytes, int seed)
{
    unsigned char *got  = (unsigned char *)malloc(nbytes ? nbytes : 1U);
    unsigned char *want = (unsigned char *)malloc(nbytes ? nbytes : 1U);
    unsigned       n    = ufs_fread(got, 1, nbytes, fp);
    int            same;

    fill(want, nbytes, seed);
    same = n == nbytes && memcmp(got, want, nbytes) == 0;
    free(got);
    free(want);
    return same;
}

static int
file_is(UFS *ufs, const char *path, unsigned nbytes, int seed)
{
    UFSFILE *fp = ufs_fopen(ufs, path, "r");
    int      same;

    if (fp == NULL) return 0;
    same = read_matches(fp, nbytes, seed);
    ufs_fclose(&fp);
    return same;
}

static int
exists(UFS *ufs, const char *path)
{
    UFSDLIST st;

    return ufs_stat(ufs, path, &st) == UFSD_RC_OK;
}

static unsigned
ino_of(UFS *ufs, const char *path)
{
    UFSDLIST st;

    return ufs_stat(ufs, path, &st) == UFSD_RC_OK ? st.inode_number : 0U;
}

static int
nlink_of(UFS *ufs, const char *path)
{
    UFSDLIST st;

    return ufs_stat(ufs, path, &st) == UFSD_RC_OK ? (int)st.nlink : -1;
}

static unsigned
dotdot_of(UFS *ufs, const char *dir)
{
    UFSDDESC *dd = ufs_diropen(ufs, dir, "*");
    UFSDLIST *e;
    unsigned  r = 0;

    if (dd == NULL) return 0;
    while ((e = ufs_dirread(dd)) != NULL)
        if (strcmp(e->name, "..") == 0) r = e->inode_number;
    ufs_dirclose(&dd);
    return r;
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
        WORK "/b/t/y", WORK "/c/x", WORK "/more"
    };
    static const char *dirs[] = {
        WORK "/a/s", WORK "/a/u", WORK "/b/t", WORK "/a", WORK "/b",
        WORK "/c", WORK "/d", WORK "/p/q/r", WORK "/p/q", WORK "/p", WORK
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
test_statfs(UFS *ufs, int have_home, int have_www)
{
    UFSSTATFS s;
    unsigned  b;

    printf("--- STATFS ---\n");
    CHECK_EQ(ufs_statfs(ufs, "/tmp", &s), UFSD_RC_OK, "statfs /tmp");
    for (b = 512U; b < s.bsize; b <<= 1) ;
    CHECK(s.bsize >= 512U && b == s.bsize, "statfs: block size is a power of two");
    CHECK(s.blocks > 0U && s.bfree <= s.blocks, "statfs: free blocks within the total");
    CHECK(s.files > 0U && s.ffree <= s.files, "statfs: free inodes within the total");
    CHECK_EQ(s.namemax, 59U, "statfs: longest name");
    CHECK_EQ(s.flags, 0U, "statfs: /tmp is read/write for everybody");

    CHECK_EQ(ufs_statfs(ufs, WORK, &s), UFSD_RC_OK, "statfs: a directory of /tmp");
    CHECK_EQ(ufs_statfs(ufs, "/tmp/NMTEST/nofile", &s), UFSD_RC_NOFILE, "statfs: ENOENT");
    CHECK_EQ(ufs_statfs(ufs, "", &s), UFSD_RC_INVALID, "statfs: empty path");

    if (have_www) {
        CHECK_EQ(ufs_statfs(ufs, "/www", &s), UFSD_RC_OK, "statfs /www");
        CHECK(s.flags & UFS_STFS_RDONLY, "statfs: /www is read-only");
    }
    if (have_home) {
        CHECK_EQ(ufs_statfs(ufs, "/u/ibmuser", &s), UFSD_RC_OK, "statfs /u/ibmuser");
        CHECK(s.flags & UFS_STFS_OWNER, "statfs: /u/ibmuser has an owner");
        CHECK_EQ(s.flags & UFS_STFS_RDONLY, 0U, "statfs: and is read/write");
    }
}

/* ============================================================
** UTIME
** ============================================================ */

static mtime64_t
stamp(unsigned char tag)
{
    static const unsigned char proto[8] = { 0, 0, 1, 0x23, 0x9A, 0xBC, 0xDE, 0xF0 };
    mtime64_t t;

    memcpy(&t, proto, 8);
    ((unsigned char *)&t)[1] = tag;
    return t;
}

static void
test_utime(UFS *ufs, int have_www)
{
    mtime64_t a1 = stamp(1), m1 = stamp(2), m2 = stamp(3);
    UFSDLIST  st, st2;

    printf("--- UTIME ---\n");
    CHECK(put_file(ufs, WORK "/f", 100U, 1), "utime: file written");
    CHECK_EQ(ufs_utime(ufs, WORK "/f", &a1, &m1), UFSD_RC_OK, "utime: both times");
    CHECK_EQ(ufs_stat(ufs, WORK "/f", &st), UFSD_RC_OK, "utime: stat");
    CHECK(memcmp(&st.mtime, &m1, 8) == 0, "utime: modification time is the one given");
    CHECK_EQ(st.filesize, 100U, "utime: size untouched");
    CHECK_EQ(ufs_utime(ufs, WORK "/f", NULL, &m2), UFSD_RC_OK, "utime: no access time");
    ufs_stat(ufs, WORK "/f", &st);
    CHECK(memcmp(&st.mtime, &m2, 8) == 0, "utime: modification time as given");
    CHECK_EQ(ufs_utime(ufs, WORK "/f", &a1, NULL), UFSD_RC_OK, "utime: no modification time");
    ufs_stat(ufs, WORK "/f", &st2);
    CHECK(memcmp(&st2.mtime, &m2, 8) != 0 && memcmp(&st2.mtime, &m1, 8) != 0,
          "utime: the modification time became the current time");
    CHECK_EQ(ufs_utime(ufs, WORK "/f", NULL, NULL), UFSD_RC_OK, "utime: neither");
    CHECK_EQ(ufs_utime(ufs, WORK, &a1, &m1), UFSD_RC_OK, "utime: a directory");
    CHECK_EQ(ufs_utime(ufs, WORK "/nofile", &a1, &m1), UFSD_RC_NOFILE, "utime: ENOENT");
    CHECK_EQ(ufs_utime(ufs, "", &a1, &m1), UFSD_RC_INVALID, "utime: empty path");
    if (have_www)
        CHECK_EQ(ufs_utime(ufs, "/www", &a1, &m1), UFSD_RC_ROFS, "utime: read-only filesystem");
    ufs_remove(ufs, WORK "/f");
}

/* ============================================================
** LINK
** ============================================================ */

static void
test_link(UFS *ufs, int have_home)
{
    unsigned ino, free0, free1;

    printf("--- LINK ---\n");
    CHECK_EQ(ufs_mkdir(ufs, WORK "/d"), UFSD_RC_OK, "link: directory");
    free0 = free_blocks(ufs, "/tmp");
    CHECK(put_file(ufs, WORK "/f", 5000U, 7), "link: file written");
    free1 = free_blocks(ufs, "/tmp");
    ino = ino_of(ufs, WORK "/f");

    CHECK_EQ(ufs_link(ufs, WORK "/f", WORK "/g"), UFSD_RC_OK, "link: second name");
    CHECK_EQ(ino_of(ufs, WORK "/g"), ino, "link: same inode");
    CHECK_EQ(nlink_of(ufs, WORK "/f"), 2, "link: two links");
    CHECK(file_is(ufs, WORK "/g", 5000U, 7), "link: content through the new name");
    CHECK_EQ(free_blocks(ufs, "/tmp"), free1, "link: no block used");
    CHECK_EQ(ufs_link(ufs, WORK "/f", WORK "/d/h"), UFSD_RC_OK, "link: into another directory");
    CHECK_EQ(nlink_of(ufs, WORK "/d/h"), 3, "link: three links");

    CHECK_EQ(ufs_remove(ufs, WORK "/f"), UFSD_RC_OK, "link: first name removed");
    CHECK_EQ(ufs_remove(ufs, WORK "/g"), UFSD_RC_OK, "link: second name removed");
    CHECK_EQ(free_blocks(ufs, "/tmp"), free1, "link: blocks kept while a name is left");
    CHECK(file_is(ufs, WORK "/d/h", 5000U, 7), "link: content still there");
    CHECK_EQ(ufs_remove(ufs, WORK "/d/h"), UFSD_RC_OK, "link: last name removed");
    CHECK_EQ(free_blocks(ufs, "/tmp"), free0, "link: the last name frees the blocks");

    CHECK(put_file(ufs, WORK "/f", 10U, 1), "link: file for the errors");
    CHECK(put_file(ufs, WORK "/e", 10U, 2), "link: second file");
    CHECK_EQ(ufs_link(ufs, WORK "/nofile", WORK "/x"), UFSD_RC_NOFILE, "link: ENOENT, old name");
    CHECK_EQ(ufs_link(ufs, WORK "/f", WORK "/e"), UFSD_RC_EXIST, "link: EEXIST");
    CHECK_EQ(ufs_link(ufs, WORK "/f", WORK "/nodir/x"), UFSD_RC_NOFILE, "link: ENOENT, new directory");
    CHECK_EQ(ufs_link(ufs, WORK "/f", WORK "/e/x"), UFSD_RC_NOTDIR, "link: ENOTDIR");
    CHECK_EQ(ufs_link(ufs, WORK "/d", WORK "/dd"), UFSD_RC_PERM, "link: EPERM, a directory");
    CHECK_EQ(ufs_link(ufs, WORK "/d", WORK "/d"), UFSD_RC_EXIST, "link: EEXIST before EPERM");
    CHECK_EQ(ufs_link(ufs, "", WORK "/x"), UFSD_RC_INVALID, "link: empty path");
    if (have_home) {
        CHECK_EQ(ufs_link(ufs, WORK "/f", "/u/ibmuser/NMLINK"), UFSD_RC_XDEV, "link: EXDEV");
        CHECK(!exists(ufs, "/u/ibmuser/NMLINK"), "link: and no name made");
    }
    CHECK_EQ(nlink_of(ufs, WORK "/f"), 1, "link: the refused requests changed nothing");
    ufs_remove(ufs, WORK "/f");
    ufs_remove(ufs, WORK "/e");
    ufs_rmdir(ufs, WORK "/d");
}

/* ============================================================
** RENAME
** ============================================================ */

static void
test_rename(UFS *ufs, int have_home)
{
    unsigned ino, a_ino, b_ino, free0, free1;
    UFSFILE *r;

    printf("--- RENAME ---\n");
    free0 = free_blocks(ufs, "/tmp");
    CHECK(put_file(ufs, WORK "/f", 5000U, 7), "rename: file written");
    CHECK_EQ(ufs_mkdir(ufs, WORK "/d"), UFSD_RC_OK, "rename: directory");
    ino = ino_of(ufs, WORK "/f");

    CHECK_EQ(ufs_rename(ufs, WORK "/f", WORK "/g"), UFSD_RC_OK, "rename: same directory");
    CHECK(!exists(ufs, WORK "/f"), "rename: old name gone");
    CHECK_EQ(ino_of(ufs, WORK "/g"), ino, "rename: same inode");
    CHECK(file_is(ufs, WORK "/g", 5000U, 7), "rename: content kept");
    CHECK_EQ(ufs_rename(ufs, WORK "/g", WORK "/d/h"), UFSD_RC_OK, "rename: other directory");
    CHECK_EQ(ino_of(ufs, WORK "/d/h"), ino, "rename: same inode, other directory");
    CHECK_EQ(ufs_rename(ufs, WORK "/d/h", WORK "/d/h"), UFSD_RC_OK, "rename: onto itself");
    CHECK_EQ(nlink_of(ufs, WORK "/d/h"), 1, "rename: one link");

    /* over a file, and over a file that is open */
    CHECK(put_file(ufs, WORK "/f", 100U, 1), "rename: file to move");
    CHECK(put_file(ufs, WORK "/g", 20000U, 2), "rename: file to be replaced");
    free1 = free_blocks(ufs, "/tmp");
    CHECK_EQ(ufs_rename(ufs, WORK "/f", WORK "/g"), UFSD_RC_OK, "rename: over a file");
    CHECK(free_blocks(ufs, "/tmp") > free1, "rename: the replaced file's blocks are free");
    CHECK(file_is(ufs, WORK "/g", 100U, 1), "rename: the name holds the moved file");
    ufs_remove(ufs, WORK "/g");

    CHECK(put_file(ufs, WORK "/f", 100U, 1), "rename: file to move again");
    CHECK(put_file(ufs, WORK "/g", 20000U, 3), "rename: file to be replaced, open");
    free1 = free_blocks(ufs, "/tmp");
    r = ufs_fopen(ufs, WORK "/g", "r");
    CHECK(r != NULL, "rename: opened");
    CHECK_EQ(ufs_rename(ufs, WORK "/f", WORK "/g"), UFSD_RC_OK, "rename: over an open file");
    CHECK_EQ(free_blocks(ufs, "/tmp"), free1, "rename: the open file keeps its blocks");
    CHECK(r != NULL && read_matches(r, 20000U, 3), "rename: and reads on");
    ufs_fclose(&r);
    CHECK(free_blocks(ufs, "/tmp") > free1, "rename: the close frees them");
    ufs_remove(ufs, WORK "/g");
    ufs_remove(ufs, WORK "/d/h");

    /* directories */
    CHECK_EQ(ufs_mkdir(ufs, WORK "/a"), UFSD_RC_OK, "rename: /a");
    CHECK_EQ(ufs_mkdir(ufs, WORK "/b"), UFSD_RC_OK, "rename: /b");
    CHECK_EQ(ufs_mkdir(ufs, WORK "/a/s"), UFSD_RC_OK, "rename: /a/s");
    CHECK(put_file(ufs, WORK "/a/s/x", 100U, 1), "rename: /a/s/x");
    a_ino = ino_of(ufs, WORK "/a");
    b_ino = ino_of(ufs, WORK "/b");
    ino   = ino_of(ufs, WORK "/a/s");
    CHECK_EQ(nlink_of(ufs, WORK "/a"), 3, "rename: /a counts its subdirectory");
    CHECK_EQ(ufs_rename(ufs, WORK "/a/s", WORK "/a/u"), UFSD_RC_OK, "rename: directory, same parent");
    CHECK_EQ(dotdot_of(ufs, WORK "/a/u"), a_ino, "rename: .. still names /a");
    CHECK_EQ(ufs_rename(ufs, WORK "/a/u", WORK "/b/t"), UFSD_RC_OK, "rename: directory to another parent");
    CHECK_EQ(ino_of(ufs, WORK "/b/t"), ino, "rename: same inode");
    CHECK_EQ(dotdot_of(ufs, WORK "/b/t"), b_ino, "rename: .. now names /b");
    CHECK_EQ(nlink_of(ufs, WORK "/a"), 2, "rename: /a lost a subdirectory");
    CHECK_EQ(nlink_of(ufs, WORK "/b"), 3, "rename: /b gained one");
    CHECK(file_is(ufs, WORK "/b/t/x", 100U, 1), "rename: contents reachable at the new place");

    CHECK_EQ(ufs_mkdir(ufs, WORK "/c"), UFSD_RC_OK, "rename: /c, empty");
    CHECK_EQ(ufs_mkdir(ufs, WORK "/e"), UFSD_RC_OK, "rename: /e");
    CHECK(put_file(ufs, WORK "/e/y", 10U, 1), "rename: /e/y");
    CHECK_EQ(ufs_rename(ufs, WORK "/c", WORK "/e"), UFSD_RC_NOTEMPTY, "rename: ENOTEMPTY");
    ufs_remove(ufs, WORK "/e/y");
    ufs_rmdir(ufs, WORK "/e");
    ufs_remove(ufs, WORK "/b/t/x");
    CHECK_EQ(ufs_rename(ufs, WORK "/b/t", WORK "/c"), UFSD_RC_OK, "rename: directory over an empty directory");
    CHECK_EQ(nlink_of(ufs, WORK "/b"), 2, "rename: /b lost its subdirectory");
    CHECK_EQ(dotdot_of(ufs, WORK "/c"), ino_of(ufs, WORK), "rename: .. names the work directory");

    CHECK(put_file(ufs, WORK "/f", 10U, 1), "rename: /f");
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
    if (have_home) {
        CHECK_EQ(ufs_rename(ufs, WORK "/f", "/u/ibmuser/NMMOVE"), UFSD_RC_XDEV, "rename: EXDEV");
        CHECK(exists(ufs, WORK "/f") && !exists(ufs, "/u/ibmuser/NMMOVE"),
              "rename: and nothing moved");
        CHECK_EQ(ufs_rename(ufs, WORK "/c", "/u/ibmuser/NMMOVE"), UFSD_RC_XDEV, "rename: EXDEV, a directory");
    }
    ufs_remove(ufs, WORK "/f");
    ufs_rmdir(ufs, WORK "/a");
    ufs_rmdir(ufs, WORK "/b");
    ufs_rmdir(ufs, WORK "/c");
    ufs_rmdir(ufs, WORK "/d");
    CHECK_EQ(free_blocks(ufs, "/tmp"), free0, "rename: every block is back");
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
    free0 = free_blocks(ufs, "/tmp");
    CHECK(put_file(ufs, WORK "/open", BIG, 11), "open: file written");
    free_with = free_blocks(ufs, "/tmp");
    used = free0 - free_with;
    CHECK(used > 0U, "open: the file takes blocks");

    r = ufs_fopen(ufs, WORK "/open", "r");
    CHECK(r != NULL, "open: opened for reading");
    CHECK_EQ(ufs_remove(ufs, WORK "/open"), UFSD_RC_OK, "open: removed while open");
    CHECK(!exists(ufs, WORK "/open"), "open: the name is gone");
    CHECK_EQ(free_blocks(ufs, "/tmp"), free_with, "open: the blocks are still the file's");
    CHECK(put_file(ufs, WORK "/open", 3000U, 12), "open: the name is used again");
    CHECK(r != NULL && read_matches(r, BIG, 11), "open: the open file reads all it had");
    ufs_fclose(&r);
    ufs_remove(ufs, WORK "/open");
    CHECK_EQ(free_blocks(ufs, "/tmp"), free0, "open: the close freed every block");

    /* two readers */
    CHECK(put_file(ufs, WORK "/open", BIG, 13), "open: file for two readers");
    free_with = free_blocks(ufs, "/tmp");
    r  = ufs_fopen(ufs, WORK "/open", "r");
    r2 = ufs_fopen(ufs, WORK "/open", "r");
    ufs_remove(ufs, WORK "/open");
    ufs_fclose(&r);
    CHECK_EQ(free_blocks(ufs, "/tmp"), free_with, "open: the first close frees nothing");
    CHECK(r2 != NULL && read_matches(r2, BIG, 13), "open: the other reader reads on");
    ufs_fclose(&r2);
    CHECK_EQ(free_blocks(ufs, "/tmp"), free0, "open: the last close frees everything");

    /* a writer keeps writing */
    w = ufs_fopen(ufs, WORK "/open", "w");
    CHECK(w != NULL, "open: a writer");
    if (w != NULL) {
        unsigned char *buf = (unsigned char *)malloc(BIG);

        fill(buf, BIG, 14);
        CHECK_EQ(ufs_fwrite(buf, 1, BIG / 2U, w), BIG / 2U, "open: first half");
        ufs_fsync(w);
        CHECK_EQ(ufs_remove(ufs, WORK "/open"), UFSD_RC_OK, "open: removed under the writer");
        CHECK_EQ(ufs_fwrite(buf + BIG / 2U, 1, BIG / 2U, w), BIG / 2U, "open: second half");
        ufs_fclose(&w);
        free(buf);
    }
    CHECK_EQ(free_blocks(ufs, "/tmp"), free0, "open: the writer's close frees what it took");

    /* the session of the last reader ends without a close */
    CHECK(put_file(ufs, WORK "/open", BIG, 15), "open: file for the session case");
    other = ufsnew();
    CHECK(other != NULL, "open: second session");
    if (other != NULL) {
        r = ufs_fopen(other, WORK "/open", "r");
        CHECK(r != NULL, "open: opened in the second session");
        CHECK_EQ(ufs_remove(ufs, WORK "/open"), UFSD_RC_OK, "open: removed in the first");
        CHECK(free_blocks(ufs, "/tmp") < free0, "open: still held by the second session");
        ufsfree(&other);                  /* closes the session, not the file */
    }
    CHECK_EQ(free_blocks(ufs, "/tmp"), free0, "open: the end of the session freed it");
}

int
main(int argc, char **argv)
{
    UFS *ufs;
    int  rc;
    int  have_home;
    int  have_www;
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

    if (!exists(ufs, "/tmp")) {
        printf("TSTUFSNV: /tmp is not mounted, tests skipped\n");
        ufsfree(&ufs);
        return mbt_test_summary("TSTUFSNV");
    }
    have_home = exists(ufs, "/u/ibmuser");
    have_www  = exists(ufs, "/www");
    if (!have_home) printf("TSTUFSNV: /u/ibmuser is not mounted, EXDEV skipped\n");
    if (!have_www)  printf("TSTUFSNV: /www is not mounted, read-only checks skipped\n");

    clean(ufs);
    free0 = free_blocks(ufs, "/tmp");
    CHECK_EQ(ufs_mkdir(ufs, WORK), UFSD_RC_OK, "work directory");

    test_statfs(ufs, have_home, have_www);
    test_utime(ufs, have_www);
    test_link(ufs, have_home);
    test_rename(ufs, have_home);
    test_open(ufs);

    clean(ufs);
    CHECK_EQ(free_blocks(ufs, "/tmp"), free0, "/tmp is as it was found");
    ufsfree(&ufs);
    return mbt_test_summary("TSTUFSNV");
}
