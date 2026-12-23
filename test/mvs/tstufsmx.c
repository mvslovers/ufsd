/* TSTUFSMX.C - 64 mounts, format 1 and 2 mixed, in a running UFSD (#291)
**
** MVS-only: the calls go through libufs and the SSI into the server.
** test/stc/mount64.sh formats 63 data sets (the odd ones format 2, the even ones
** format 1), starts UFSD with a parmlib that mounts them on /m01 to /m63 read/write
** and a group cache smaller than the number of format 2 mounts (CGBUF), and runs
** this.  Without the mounts it says so and ends with 0.  The host counterpart over
** RAM volumes is test/host/tstufs64.c.
**
** On every mount it writes a file of 5,000 bytes (more than one block of either
** format) and makes a directory, then reads every file back and compares it with
** the pattern of its own mount: a request that went to another mount's disk shows.
** When /m01/data exists already (the server was stopped and started again with the
** same disks) it writes nothing and only reads back: what the 4 group buffers wrote
** at the stop is on the disks.
** Prints, for the script:
**
**   MX FORMAT1 n   mounts that answer with names of 59
**   MX FORMAT2 n   mounts that answer with names of 255
**   MX READBACK n  files that read back as their own
*/

#include <mbtcheck.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <mvs/apf.h>

#include "libufs.h"

#define OK       UFSD_RC_OK
#define NMOUNT   63U
#define FSIZE    5000U

static unsigned char
pat(unsigned seed, unsigned off)
{
    return (unsigned char)((off * 7U + (off >> 9) * 31U + seed * 13U + 1U) & 0xFF);
}

static int
put_file(UFS *ufs, const char *path, unsigned seed)
{
    UFSFILE      *fp = ufs_fopen(ufs, path, "w");
    unsigned char b[1000];
    unsigned      off = 0, n, k;
    int           ok = (fp != NULL);

    while (ok && off < FSIZE) {
        n = FSIZE - off;
        if (n > sizeof b) n = (unsigned)sizeof b;
        for (k = 0; k < n; k++) b[k] = pat(seed, off + k);
        if (ufs_fwrite(b, 1, n, fp) != n) ok = 0;
        off += n;
    }
    if (fp) ufs_fclose(&fp);
    return ok;
}

static int
verify_file(UFS *ufs, const char *path, unsigned seed)
{
    UFSFILE      *fp = ufs_fopen(ufs, path, "r");
    UFSDLIST      st;
    unsigned char b[1000];
    unsigned      off = 0, n, k;
    int           ok = (fp != NULL);

    if (ok && (ufs_stat(ufs, path, &st) != OK || st.filesize != FSIZE)) ok = 0;
    while (ok && off < FSIZE) {
        n = FSIZE - off;
        if (n > sizeof b) n = (unsigned)sizeof b;
        if (ufs_fread(b, 1, n, fp) != n) { ok = 0; break; }
        for (k = 0; k < n; k++)
            if (b[k] != pat(seed, off + k)) { ok = 0; break; }
        off += n;
    }
    if (ok && ufs_fread(b, 1, 1, fp) != 0) ok = 0;
    if (fp) ufs_fclose(&fp);
    return ok;
}

int
main(int argc, char **argv)
{
    UFS      *ufs;
    UFSSTATFS fs;
    UFSDLIST  st;
    unsigned  i, n1 = 0, n2 = 0, good = 0;
    int       again;
    char      path[24];

    (void)argc;
    printf("TSTUFSMX: 64 mounts, format 1 and 2, through libufs\n");
    if (clib_apf_setup(argv[0]) != 0) {
        printf("TSTUFSMX: APF setup failed\n");
        return 8;
    }
    ufs = ufsnew();
    CHECK(ufs != NULL, "a session opens");
    if (!ufs) return mbt_test_summary("TSTUFSMX");

    if (ufs_statfs(ufs, "/m63", &fs) != OK || fs.blocks == 0U) {
        printf("TSTUFSMX: /m63 is not mounted: run test/stc/mount64.sh\n");
        ufsfree(&ufs);
        return 0;
    }

    again = (ufs_stat(ufs, "/m01/data", &st) == OK);
    printf("MX MODE %s\n", again ? "VERIFY" : "WRITE");

    for (i = 1; i <= NMOUNT; i++) {
        sprintf(path, "/m%02u", i);
        CHECK(ufs_statfs(ufs, path, &fs) == OK, "a mount answers STATFS");
        if (fs.namemax == 255U) n2++;
        else if (fs.namemax == 59U) n1++;
        CHECK((fs.namemax == 255U) == ((i & 1U) != 0U),
              "an odd mount is format 2, an even one format 1");
        if (again) continue;
        sprintf(path, "/m%02u/data", i);
        CHECK(put_file(ufs, path, i), "a file is written");
        sprintf(path, "/m%02u/sub", i);
        CHECK(ufs_mkdir(ufs, path) == OK, "a directory is made");
    }
    printf("MX FORMAT1 %u\n", n1);
    printf("MX FORMAT2 %u\n", n2);

    for (i = 1; i <= NMOUNT; i++) {
        sprintf(path, "/m%02u/data", i);
        if (verify_file(ufs, path, i)) good++;
        sprintf(path, "/m%02u/sub", i);
        CHECK(ufs_stat(ufs, path, &st) == OK && st.attr[0] == 'd', "the directory is there");
    }
    printf("MX READBACK %u\n", good);
    CHECK(good == NMOUNT, "every file reads back as its own");

    ufsfree(&ufs);
    return mbt_test_summary("TSTUFSMX");
}
