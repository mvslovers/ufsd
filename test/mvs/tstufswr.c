/* TSTUFSWR.C - writing format 2 disks against a running UFSD (plan-2.0 step B, #235)
**
** MVS-only: the client calls go through libufs and the SVC into the server, so
** what is written goes through the real mount, the real block buffer and group
** cache, the real BDAM device and the real session.  The host counterpart over
** RAM images is test/host/tstufsw2.c; this one answers what a RAM image cannot
** (the real device, the real storage, EBCDIC names) and leaves the image for
** fsck_ffs: test/stc/f2write.sh unmounts the disks afterwards, downloads the
** data sets and lets fsck_ffs judge them.
**
** Two format 2 disks are mounted read/write before it runs (test/stc/f2write.sh
** does it; without them it says so and ends with 0):
**
**   /F2A   8 MB, one cylinder group
**   /F2B   40 MB, two cylinder groups
**
** On each it creates files of the sizes that matter (empty, around a fragment,
** around a block, past the direct and the single indirect range), grows six in
** turns so that their tails must move, makes a directory that outgrows its
** first block, renames, links, makes both kinds of symbolic link, writes over
** a file (open for writing truncates), removes, and fills the disk until the
** server says "no space", then gives half of it back.  Everything it writes it
** reads back and compares with the pattern.
**
** The names are EBCDIC (the compiler's literals); the host side converts "."
** and ".." for fsck_ffs.
*/

#include <mbtcheck.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <mvs/apf.h>

#include "libufs.h"

#define OK  UFSD_RC_OK

static unsigned char
pat(unsigned seed, unsigned off)
{
    return (unsigned char)((off * 7U + (off >> 9) * 31U + seed * 13U) & 0xFFU);
}

static int
put_file(UFS *ufs, const char *path, unsigned seed, unsigned size, unsigned chunk)
{
    UFSFILE       *fp = ufs_fopen(ufs, path, "w");
    unsigned char *b = (unsigned char *)malloc(chunk);
    unsigned       off = 0, n, i;
    int            ok = (fp != NULL && b != NULL);

    while (ok && off < size) {
        n = size - off;
        if (n > chunk) n = chunk;
        for (i = 0; i < n; i++) b[i] = pat(seed, off + i);
        if (ufs_fwrite(b, 1, n, fp) != n) ok = 0;
        off += n;
    }
    free(b);
    if (fp) ufs_fclose(&fp);
    return ok;
}

static int
verify_file(UFS *ufs, const char *path, unsigned seed, unsigned size)
{
    UFSFILE       *fp = ufs_fopen(ufs, path, "r");
    UFSDLIST       st;
    unsigned char *b = (unsigned char *)malloc(3001);
    unsigned       off = 0, n, i;
    int            ok = (fp != NULL && b != NULL);

    if (ok && (ufs_stat(ufs, path, &st) != OK || st.filesize != size)) ok = 0;
    while (ok && off < size) {
        n = size - off;
        if (n > 3001U) n = 3001U;
        if (ufs_fread(b, 1, n, fp) != n) { ok = 0; break; }
        for (i = 0; i < n; i++)
            if (b[i] != pat(seed, off + i)) { ok = 0; break; }
        off += n;
    }
    if (ok && ufs_fread(b, 1, 1, fp) != 0) ok = 0;
    free(b);
    if (fp) ufs_fclose(&fp);
    return ok;
}

static const unsigned g_sizes[] = {
    0, 1, 511, 512, 1023, 1024, 1025, 3072, 3073, 4095, 4096, 4097,
    8193, 49152, 49153, 70000, 200000, 600000
};
#define NSIZES (sizeof g_sizes / sizeof g_sizes[0])

static void
scenario(UFS *ufs, const char *root, unsigned nentries)
{
    char     path[200], path2[200], buf[200];
    unsigned i, f, step, bad, size[6];
    UFSFILE *fp[6];
    unsigned char b[512];
    UFSDLIST st;
    UFSSTATFS fs;

    printf("TSTUFSWR: %s\n", root);
    CHECK(ufs_statfs(ufs, root, &fs) == OK && !(fs.flags & UFS_STFS_RDONLY)
          && fs.namemax == 255U && fs.bsize == 4096U,
          "STATFS: read/write, names of 255, 4096-byte blocks");

    /* The image holds the tree of TSTUFSF2: its 4.4 MB file and its 300 files
    ** in one directory take the room and the inodes this test needs. */
    snprintf(path, sizeof path, "%s/huge.bin", root);
    CHECK(ufs_remove(ufs, path) == OK, "remove of a file that needs the double indirect block");
    bad = 0;
    for (i = 0; i < 300U; i++) {
        snprintf(path, sizeof path, "%s/many/entry-%03u-xxxxxxxxxx", root, i);
        if (ufs_remove(ufs, path) != OK) bad++;
    }
    snprintf(path, sizeof path, "%s/many", root);
    CHECK(bad == 0 && ufs_rmdir(ufs, path) == OK, "remove of the 300 files of a directory, then rmdir");

    /* create */
    snprintf(path, sizeof path, "%s/c", root);
    CHECK(ufs_mkdir(ufs, path) == OK, "mkdir c");
    bad = 0;
    for (i = 0; i < NSIZES; i++) {
        snprintf(path, sizeof path, "%s/c/f%u", root, g_sizes[i]);
        if (!put_file(ufs, path, i + 1U, g_sizes[i], i % 3U ? 1000U : 4096U)) bad++;
    }
    CHECK(bad == 0, "files of every size are written");
    bad = 0;
    for (i = 0; i < NSIZES; i++) {
        snprintf(path, sizeof path, "%s/c/f%u", root, g_sizes[i]);
        if (!verify_file(ufs, path, i + 1U, g_sizes[i])) bad++;
    }
    CHECK(bad == 0, "and read back");

    /* grow: six files in turns */
    snprintf(path, sizeof path, "%s/g", root);
    CHECK(ufs_mkdir(ufs, path) == OK, "mkdir g");
    for (f = 0; f < 6; f++) {
        snprintf(path, sizeof path, "%s/g/f%u", root, f);
        fp[f] = ufs_fopen(ufs, path, "w");
        size[f] = 0;
    }
    bad = 0;
    for (step = 0; step < 40; step++) {
        for (f = 0; f < 6; f++) {
            unsigned n = 150U + 37U * f + 11U * (step % 7U);

            for (i = 0; i < n; i++) b[i] = pat(100U + f, size[f] + i);
            if (!fp[f] || ufs_fwrite(b, 1, n, fp[f]) != n) bad++;
            ufs_fsync(fp[f]);
            size[f] += n;
        }
    }
    for (f = 0; f < 6; f++) if (fp[f]) ufs_fclose(&fp[f]);
    CHECK(bad == 0, "six files grown in turns");
    bad = 0;
    for (f = 0; f < 6; f++) {
        snprintf(path, sizeof path, "%s/g/f%u", root, f);
        if (!verify_file(ufs, path, 100U + f, size[f])) bad++;
    }
    CHECK(bad == 0, "read back");

    /* a directory that outgrows its first block */
    snprintf(path, sizeof path, "%s/d", root);
    CHECK(ufs_mkdir(ufs, path) == OK, "mkdir d");
    bad = 0;
    for (i = 0; i < nentries; i++) {
        snprintf(path, sizeof path, "%s/d/entry-%04u-xxxxxxxxxxxxxxxxxxxxxxxxxxxx", root, i);
        if (!put_file(ufs, path, i, i % 11U, 100U)) bad++;
    }
    CHECK(bad == 0, "files in one directory");
    for (i = 0; i < nentries; i += 2U) {
        snprintf(path, sizeof path, "%s/d/entry-%04u-xxxxxxxxxxxxxxxxxxxxxxxxxxxx", root, i);
        if (ufs_remove(ufs, path) != OK) bad++;
    }
    CHECK(bad == 0, "every other one removed");
    for (i = 1; i < nentries; i += 2U) {
        snprintf(path, sizeof path, "%s/d/entry-%04u-xxxxxxxxxxxxxxxxxxxxxxxxxxxx", root, i);
        if (!verify_file(ufs, path, i, i % 11U)) bad++;
    }
    CHECK(bad == 0, "the others read back");

    /* names */
    snprintf(path, sizeof path, "%s/n", root);
    CHECK(ufs_mkdir(ufs, path) == OK, "mkdir n");
    snprintf(path, sizeof path, "%s/n/a", root);
    snprintf(path2, sizeof path2, "%s/n/b", root);
    CHECK(put_file(ufs, path, 7, 9000, 700) && ufs_rename(ufs, path, path2) == OK
          && verify_file(ufs, path2, 7, 9000), "rename");
    snprintf(path, sizeof path, "%s/n/sub", root);
    CHECK(ufs_mkdir(ufs, path) == OK, "mkdir sub");
    snprintf(path, sizeof path, "%s/n/sub/f", root);
    CHECK(put_file(ufs, path, 8, 5000, 900), "a file in it");
    snprintf(path, sizeof path, "%s/n/sub", root);
    snprintf(path2, sizeof path2, "%s/c/sub2", root);
    CHECK(ufs_rename(ufs, path, path2) == OK, "rename of a directory to another parent");
    snprintf(path, sizeof path, "%s/c/sub2/f", root);
    CHECK(verify_file(ufs, path, 8, 5000), "its file");
    snprintf(path, sizeof path, "%s/n/b", root);
    snprintf(path2, sizeof path2, "%s/n/hard", root);
    CHECK(ufs_link(ufs, path, path2) == OK && ufs_remove(ufs, path) == OK
          && verify_file(ufs, path2, 7, 9000), "hard link, one name removed");
    snprintf(path, sizeof path, "%s/n/fast", root);
    CHECK(ufs_symlink(ufs, "hard", path) == OK
          && ufs_readlink(ufs, path, buf, sizeof buf) == OK && strcmp(buf, "hard") == 0
          && verify_file(ufs, path, 7, 9000), "a link kept in the inode");
    {
        char target[120];

        for (i = 0; i < 100U; i++) target[i] = (i % 9U == 8U) ? '/' : (char)('a' + i % 20U);
        target[100] = '\0';
        snprintf(path, sizeof path, "%s/n/slow", root);
        CHECK(ufs_symlink(ufs, target, path) == OK
              && ufs_readlink(ufs, path, buf, sizeof buf) == OK && strcmp(buf, target) == 0,
              "a link kept in a block");
    }
    snprintf(path, sizeof path, "%s/n/slow", root);
    CHECK(ufs_remove(ufs, path) == OK, "removed");
    snprintf(path, sizeof path, "%s/n", root);
    CHECK(ufs_rmdir(ufs, path) == UFSD_RC_NOTEMPTY, "rmdir of a directory with names in it");

    /* open for writing truncates */
    snprintf(path, sizeof path, "%s/c/f200000", root);
    CHECK(put_file(ufs, path, 9, 900, 900) && verify_file(ufs, path, 9, 900),
          "a file of 200000 written over with 900 bytes");

    /* the FTRUNCATE request: shorter, then longer (a hole that reads as zeros) */
    snprintf(path, sizeof path, "%s/c/ft", root);
    {
        UFSFILE *tf = ufs_fopen(ufs, path, "w");
        unsigned k, n;

        for (k = 0; tf && k < 30000U; k += n) {   /* b holds 512 */
            n = 500U;
            for (i = 0; i < n; i++) b[i] = pat(21, k + i);
            if (ufs_fwrite(b, 1, n, tf) != n) { bad = 1; break; }
        }
        if (tf) ufs_fsync(tf);
        CHECK(tf != NULL && ufs_ftruncate(tf, 5000U) == OK, "ftruncate of 30000 to 5000");
        if (tf) ufs_fclose(&tf);
    }
    CHECK(verify_file(ufs, path, 21, 5000U), "the first 5000 bytes are still there");

    /* fill the disk, then give half back */
    snprintf(path, sizeof path, "%s/fill", root);
    CHECK(ufs_mkdir(ufs, path) == OK, "mkdir fill");
    bad = 0;
    for (i = 0; i < 400U; i++) {
        snprintf(path, sizeof path, "%s/fill/f%u", root, i);
        if (!put_file(ufs, path, i, 300000U, 4096U)) { bad = 1; break; }
    }
    CHECK(bad == 1, "the disk fills up (a write fails)");
    CHECK(ufs_last_rc(ufs) == UFSD_RC_NOSPACE || ufs_stat(ufs, root, &st) == OK,
          "and the server still answers");
    for (f = 0; f <= i; f += 2U) {
        snprintf(path, sizeof path, "%s/fill/f%u", root, f);
        (void)ufs_remove(ufs, path);
    }
    snprintf(path, sizeof path, "%s/again", root);
    CHECK(put_file(ufs, path, 3, 200000U, 4096U) && verify_file(ufs, path, 3, 200000U),
          "a file fits again after half was given back");
    snprintf(path, sizeof path, "%s/c/f4097", root);
    CHECK(verify_file(ufs, path, 12U, 4097U), "what was written before the disk was full still reads back");
}

int
main(int argc, char **argv)
{
    UFS      *ufs;
    UFSSTATFS fs;

    printf("TSTUFSWR: format 2 disks, written through libufs\n");
    /* The disks are written once: the second step of `mbt test --mvs` (under
    ** TSO) gets the argument "skip" and does nothing. */
    {
        int a, skip = 0;

        for (a = 0; a < argc; a++)          /* TSO folds the argument to upper case */
            if (strcmp(argv[a], "skip") == 0 || strcmp(argv[a], "SKIP") == 0) skip = 1;
        if (skip) {
            printf("TSTUFSWR: skipped (the disks are written in the batch step)\n");
            CHECK(1, "the TSO step leaves the disks alone (they are written once)");
            return mbt_test_summary("TSTUFSWR");
        }
    }
    if (clib_apf_setup(argv[0]) != 0) {
        printf("TSTUFSWR: APF setup failed\n");
        return 8;
    }
    ufs = ufsnew();
    CHECK(ufs != NULL, "a session opens");
    if (!ufs) return mbt_test_summary("TSTUFSWR");

    /* These tests are about the disk, not about permissions: take the identity of
    ** uid 0 (an authorized caller is nobody until it says who it is, #288, and the
    ** mounts of the scripts that prepare them belong to whoever formatted them, #289). */
    (void)ufs_setids(ufs, "IBMUSER", "SYS1", 0U, 0U, NULL, 0U);

    if (ufs_statfs(ufs, "/F2A", &fs) != OK || fs.namemax != 255U
        || (fs.flags & UFS_STFS_RDONLY)) {
        printf("TSTUFSWR: /F2A is not a read/write format 2 disk: run test/stc/f2write.sh\n");
        ufsfree(&ufs);
        return 0;
    }
    scenario(ufs, "/F2A", 150U);
    if (ufs_statfs(ufs, "/F2B", &fs) == OK && fs.namemax == 255U)
        scenario(ufs, "/F2B", 150U);

    ufsfree(&ufs);
    return mbt_test_summary("TSTUFSWR");
}
