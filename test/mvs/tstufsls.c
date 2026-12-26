/* TSTUFSLS.C - ls -lR of format 2 disks against a running UFSD (plan-2.0 step B, #233)
**
** MVS-only: the client calls go through libufs and the SVC into the server, so
** what is read is what the real BDAM data set holds, through the real block
** device, the real mount and the real session.  The host counterpart over RAM
** images is test/host/tstufsf2.c; this one answers what a RAM image cannot.
**
** Three format 2 disks are mounted before it runs (test/stc/f2read.sh does it;
** without them it says so and ends with 0).  The first two hold the tree of
** test/host/data/mkufs1img.sh with its names and link targets in EBCDIC, as UFSD
** stores them; the third is a format 1 disk that ufsd-utils converted, with the
** smaller tree of test/host/data/mkconvimg.sh (#316):
**
**   /F2A   ufs1-test.ebcdic.img    8 MB, one cylinder group
**   /F2B   ufs1-multi.ebcdic.img   40 MB, two cylinder groups
**   /F2C   ufs1-conv.img           20 MB, two cylinder groups, by ufsd-utils convert
**
** It walks both trees and prints one line for each object, the same fields the
** host manifest has:
**
**   LS  type  mode(octal)  owner  group  size  crc32(hex)  path
**
** with "path -> target" for a link, the crc32 left out there: the target is
** text, and the script that reads this output compares its text.  Every file is
** read whole; the crc32 is over its bytes.  Names longer than 59 characters are
** reached through the working directory, as a request carries a path of 255
** characters at most.  The listing is printed in the order libufs gives it.
**
** Besides the listing it checks, with CHECK, what must hold on a mounted format
** 2 disk: STATFS says read-only with names of 255 characters, nothing can be
** made, removed or renamed (UFSD_RC_ROFS), a path can go up through "..", and
** the root file system, a format 2 disk like every other since 2.0.0, says
** names of 255 as well.
*/

#include <mbtcheck.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <mvs/apf.h>

#include "libufs.h"

#define OK  UFSD_RC_OK

static unsigned g_crctab[256];

static void
crc_init(void)
{
    unsigned i, k, c;

    for (i = 0; i < 256U; i++) {
        c = i;
        for (k = 0; k < 8U; k++)
            c = (c & 1U) ? (0xEDB88320U ^ (c >> 1)) : (c >> 1);
        g_crctab[i] = c;
    }
}

static unsigned
crc_update(unsigned crc, const unsigned char *p, unsigned n)
{
    crc = ~crc;
    while (n--) crc = g_crctab[(crc ^ *p++) & 255U] ^ (crc >> 8);
    return ~crc;
}

/* "drwxrwxr-x" back to the permission bits. */
static unsigned
attr_mode(const char *attr)
{
    unsigned m = 0;
    int      k;

    for (k = 0; k < 9; k++)
        if (attr[1 + k] != '-') m |= 1U << (8 - k);
    return m;
}

static unsigned g_bad;
static unsigned g_files;
static unsigned g_dirs;
static unsigned g_links;
static unsigned long g_bytes;

static void
bad(const char *what, const char *path)
{
    g_bad++;
    printf("  %s: %s\n", what, path);
}

/* Every entry of dirpath (an absolute path of 255 characters or fewer),
** recursively.  Names are used relative to the directory. */
static void
walk(UFS *ufs, const char *dirpath, unsigned depth)
{
    UFSDDESC       *dd;
    const UFSDLIST *e;
    UFSDLIST        st;
    char            name[UFS_FNAME_MAX + 1];
    char            path[600];
    char            target[300];
    unsigned char  *buf;
    UFSFILE        *fp;
    unsigned        crc, n;
    char            type;

    dd = ufs_diropen(ufs, dirpath, NULL);
    if (!dd) { bad("diropen", dirpath); return; }
    if (ufs_chgdir(ufs, dirpath) != OK) {
        bad("chgdir", dirpath);
        ufs_dirclose(&dd);
        return;
    }
    buf = (unsigned char *)malloc(4096U);

    while ((e = ufs_dirread(dd)) != NULL) {
        if (strcmp(e->name, ".") == 0 || strcmp(e->name, "..") == 0) continue;
        strcpy(name, e->name);
        if (strlen(dirpath) + strlen(name) + 2U > sizeof path) {
            bad("path too long", name);
            continue;
        }
        snprintf(path, sizeof path, "%s/%s", dirpath, name);

        if (ufs_lstat(ufs, name, &st) != OK) { bad("lstat", path); continue; }
        if (st.inode_number != e->inode_number || strcmp(st.name, name) != 0)
            bad("lstat differs from the listing", path);

        type = (e->attr[0] == 'd') ? 'd' : (e->attr[0] == 'l') ? 'l' : 'f';

        if (type == 'f') {
            crc = 0;
            n   = 0;
            fp  = ufs_fopen(ufs, name, "r");
            if (!fp) {
                bad("fopen", path);
                continue;
            }
            for (;;) {
                unsigned got = (unsigned)ufs_fread(buf, 1, 4096U, fp);
                if (got == 0) break;
                crc = crc_update(crc, buf, got);
                n  += got;
            }
            ufs_fclose(&fp);
            if (n != e->filesize) bad("bytes read differ from the size", path);
            g_bytes += n;
            g_files++;
            printf("LS f %o %s %s %u %08x %s\n", attr_mode(e->attr), e->owner,
                   e->group, e->filesize, crc, path);
        } else if (type == 'l') {
            memset(target, 0, sizeof target);
            if (ufs_readlink(ufs, name, target, sizeof target) != OK) {
                bad("readlink", path);
                continue;
            }
            g_links++;
            printf("LS l %o %s %s %u - %s -> %s\n", attr_mode(e->attr), e->owner,
                   e->group, (unsigned)strlen(target), path, target);
        } else {
            g_dirs++;
            printf("LS d %o %s %s 0 00000000 %s\n", attr_mode(e->attr), e->owner,
                   e->group, path);
            if (depth < 5U) {
                walk(ufs, path, depth + 1U);
                ufs_chgdir(ufs, dirpath);
            }
        }
    }
    free(buf);
    ufs_dirclose(&dd);
}

/* What the root directory shows for the mount point named name: after a mount at
** start-up (UFSDPRM) the mount point is a directory of the root file system,
** and a listing describes it by the root of what is mounted on it; after an
** operator mount there is none.  The script reads the line. */
static void
show_mountpoint(UFS *ufs, const char *name)
{
    UFSDDESC       *dd;
    const UFSDLIST *e;
    int             found = 0;

    dd = ufs_diropen(ufs, "/", NULL);
    if (!dd) { bad("diropen /", name); return; }
    while ((e = ufs_dirread(dd)) != NULL) {
        if (strcmp(e->name, name) != 0) continue;
        printf("MP %s %s %s %s %u\n", name, e->attr, e->owner, e->group,
               e->inode_number);
        found = 1;
    }
    ufs_dirclose(&dd);
    if (!found) printf("MP %s absent\n", name);
}

static void
check_disk(UFS *ufs, const char *root, unsigned want_files, unsigned want_hello)
{
    char      counts[80];
    UFSSTATFS fs;
    UFSDLIST  st;
    char      path[300];

    printf("--- %s\n", root);
    g_bad = g_files = g_dirs = g_links = 0;
    g_bytes = 0;
    walk(ufs, root, 0);
    CHECK(g_bad == 0, "every object listed, stat'ed and read");
    snprintf(counts, sizeof counts, "%u files, 5 directories and 2 links, as the tree has them",
             want_files);
    CHECK(g_files == want_files && g_dirs == 5U && g_links == 2U, counts);
    printf("  %u files, %u directories, %u links, %lu bytes read\n",
           g_files, g_dirs, g_links, g_bytes);

    CHECK(ufs_statfs(ufs, root, &fs) == OK && (fs.flags & UFS_STFS_RDONLY)
          && fs.namemax == 255U && fs.bsize == 4096U && fs.blocks > 0 && fs.bfree > 0,
          "STATFS: read-only, names of 255, 4096-byte blocks");

    /* The two dot entries are real entries of every directory, stored in the
    ** code page of the names: a path through ".." finds the way up (#275). */
    snprintf(path, sizeof path, "%s/dir1/../hello.txt", root);
    CHECK(ufs_stat(ufs, path, &st) == OK && st.filesize > 0U,
          "a path through .. is found");
    snprintf(path, sizeof path, "%s/dir1/..", root);
    CHECK(ufs_stat(ufs, path, &st) == OK && st.attr[0] == 'd',
          "the parent of a directory is a directory");

    snprintf(path, sizeof path, "%s/newdir", root);
    CHECK(ufs_mkdir(ufs, path) == UFSD_RC_ROFS, "mkdir is refused: read-only");
    snprintf(path, sizeof path, "%s/hello.txt", root);
    CHECK(ufs_remove(ufs, path) == UFSD_RC_ROFS, "remove is refused");
    {
        UFSFILE *fp = ufs_fopen(ufs, path, "w");

        CHECK(fp == NULL && ufs_last_rc(ufs) == UFSD_RC_ROFS,
              "fopen for writing is refused");
        if (fp) ufs_fclose(&fp);
    }
    snprintf(path, sizeof path, "%s/hello.txt", root);
    CHECK(ufs_stat(ufs, path, &st) == OK && st.filesize == want_hello,
          "hello.txt is still the size it had");
}

int
main(int argc, char **argv)
{
    UFS      *ufs;
    UFSSTATFS fs;

    (void)argc;
    crc_init();
    printf("TSTUFSLS: format 2 disks, read through libufs\n");
    if (clib_apf_setup(argv[0]) != 0) {
        printf("TSTUFSLS: APF setup failed\n");
        return 8;
    }
    ufs = ufsnew();
    CHECK(ufs != NULL, "a session opens");
    if (!ufs) return mbt_test_summary("TSTUFSLS");

    /* These tests are about the disk, not about permissions: take the identity of
    ** uid 0 (an authorized caller is nobody until it says who it is, #288, and the
    ** mounts of the scripts that prepare them belong to whoever formatted them, #289). */
    (void)ufs_setids(ufs, "IBMUSER", "SYS1", 0U, 0U, NULL, 0U);

    CHECK(ufs_statfs(ufs, "/", &fs) == OK && fs.namemax == 255U,
          "the root file system is format 2: names of 255");

    /* The mounts are made by test/stc/f2read.sh; without them (a plain
    ** `mbt test --mvs`) there is nothing to read, and that is no failure. */
    if (ufs_statfs(ufs, "/F2A", &fs) != OK || fs.namemax != 255U) {
        printf("TSTUFSLS: /F2A is not a mounted format 2 disk: run test/stc/f2read.sh\n");
        ufsfree(&ufs);
        return mbt_test_summary("TSTUFSLS");
    }

    show_mountpoint(ufs, "F2A");
    show_mountpoint(ufs, "F2B");
    check_disk(ufs, "/F2A", 311U, 28U);
    check_disk(ufs, "/F2B", 311U, 28U);

    CHECK(ufs_statfs(ufs, "/F2C", &fs) == OK && fs.namemax == 255U,
          "/F2C, the converted disk, is mounted: run test/stc/f2read.sh");
    show_mountpoint(ufs, "F2C");
    check_disk(ufs, "/F2C", 161U, 32U);

    ufsfree(&ufs);
    return mbt_test_summary("TSTUFSLS");
}
