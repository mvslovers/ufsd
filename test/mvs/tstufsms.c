/* TSTUFSMS.C - what 64 mounts cost in the private area (#291)
**
** MVS-only, a batch step.  It calls ufsd_disk_mount_dyn() of the server (the
** same DYNALLOC, OPEN, superblock read and allocator storage a mount of the
** started task takes) for a root and 63 data sets, and measures the free
** private area of the step before, after the root and after 1, 8, 16, 32, 48
** and 63 mounts, and after the unmount of all of them.  The free area is what
** malloc() of 4,088 bytes can still take, one page each, until it says no: it
** counts what UFSD's own GETMAIN, the DCBs and the system's storage for
** DYNALLOC and OPEN (the TIOT entries, the DEBs in the LSQA) have taken
** from the one area between the lowest and the highest address of the region.
** Run it with REGION=0K, so that the step ends where the private area ends and not at
** a region limit.
**
** test/stc/mount64.sh formats the data sets (IBMUSER.UFS64.ROOT and
** IBMUSER.UFS64.D01 to D63, the odd ones format 2), stops UFSD (the data sets
** are allocated DISP=OLD for a read/write mount) and runs this.  Without the
** data sets it says so and ends with 0.  The lines for the script:
**
**   MS FREE n bytes     free private area with n file systems mounted (0 = before
**                       the root, 65535 = after the unmount of all)
**   MS TIOT n bytes     bytes of the task I/O table in use with n file systems mounted
**   MS DEB bytes        length of the DEB of one mounted disk (it is in the LSQA)
*/

#include <mbtcheck.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <mvs/osio.h>
#include <ibm/mvs/ieftiot1.h>

#include "ufsd.h"

#define NMOUNT   63U
#define CHUNK    4088U

/* A chain of blocks, each holding the pointer to the one before. */
static unsigned
free_private(void)
{
    void    *last = NULL;
    void    *p;
    unsigned n = 0;

    while ((p = malloc(CHUNK)) != NULL) {
        memcpy(p, &last, sizeof last);
        last = p;
        n++;
    }
    while (last != NULL) {
        void *prev;

        memcpy(&prev, last, sizeof prev);
        free(last);
        last = prev;
    }
    return n * 4096U;
}

/* The bytes of the task I/O table that hold DD entries: the system's storage
** for DYNALLOC, below the 24 bytes of its header. */
static unsigned
tiot_used(void)
{
    const unsigned char *p = (const unsigned char *)get_tiot() + 24U;
    unsigned             n = 24U;

    while (*p != 0U) {
        n += *p;
        p += *p;
    }
    return n;
}

static void
report(unsigned n)
{
    printf("MS FREE %u %u\n", n, free_private());
    printf("MS TIOT %u %u\n", n, tiot_used());
}

/* The DEB the system built when the DCB was opened lies in the LSQA; the byte
** before it (its prefix) holds its length in doublewords. */
static unsigned
deb_bytes(const DCB *dcb)
{
    const unsigned char *deb = (const unsigned char *)((unsigned)dcb->dcbdebad & 0x00FFFFFFU);

    return deb ? (unsigned)deb[-4] * 8U : 0U;
}

int
main(void)
{
    static UFSD_STC stc;
    char            dsn[45];
    char            path[8];
    unsigned        i;
    unsigned        before;

    printf("TSTUFSMS: the private area under 64 mounts\n");

    memset(&stc, 0, sizeof stc);
    stc.cg_max = 4U;

    before = free_private();
    printf("MS FREE 0 %u\n", before);
    CHECK(before > 0U, "the private area can be measured");

    if (ufsd_disk_mount_dyn(&stc, "IBMUSER.UFS64.ROOT", "/", UFSD_MOUNT_RW, "") != 0) {
        printf("TSTUFSMS: IBMUSER.UFS64.ROOT does not mount: run test/stc/mount64.sh\n");
        return 0;
    }
    stc.disks[0]->flags |= UFSD_DISK_ROOT;
    printf("MS DEB %u\n", deb_bytes((const DCB *)stc.disks[0]->dcb));
    report(1);

    for (i = 1; i <= NMOUNT; i++) {
        snprintf(dsn, sizeof dsn, "IBMUSER.UFS64.D%02u", i);
        snprintf(path, sizeof path, "/m%02u", i);
        CHECK(ufsd_disk_mount_dyn(&stc, dsn, path, UFSD_MOUNT_RW, "") == 0, "a mount");
        if (i == 1U || i == 8U || i == 16U || i == 32U || i == 48U || i == NMOUNT)
            report(i + 1U);
    }
    CHECK_EQ(stc.ndisks, NMOUNT + 1U, "64 file systems are mounted");
    CHECK(stc.cgcache != NULL, "the group cache is there (format 2 mounts)");

    ufsd_ufs_term(&stc, 0);
    CHECK_EQ(stc.ndisks, 0U, "all are unmounted");
    printf("MS FREE %u %u\n", 0xFFFFU, free_private());

    return mbt_test_summary("TSTUFSMS");
}
