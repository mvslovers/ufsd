/* TSTUFSG.C - UFSFMT geometry tests
**
** Covers the arithmetic UFSFMT derives a filesystem layout from
** (src/ufsfmtg.c).  Dual-target: `mbt test` runs it natively,
** `mbt test --mvs` runs it as a load module.
**
** The three defects issue #50 lists are all counter defects, so this
** is where they are pinned down:
**
**   1. total_freeinode was one too low.  The original counted the free
**      slots and then let the allocator decrement once more for the
**      root, arriving at slots-3 for two physically occupied slots.
**      Every case below asserts slots-2.
**
**   2. total_freeblock was written as 0 on small disks.  The original
**      only accumulated the counter on the branch that fills a whole
**      chain block, so a disk whose entire free list fits in the
**      superblock never reached it.  The "small" case is deliberately
**      below 51 data blocks and asserts a nonzero count.
**
**   3. The default group was STGADMIN, not ADMIN.  That one lives in
**      the parameter defaults (src/ufsfmt.c), not here.
**
** Expected values are cross-checked against ufsd-utils
** (pkg/ufs/image.go, func Create), the reference implementation, and
** against the SPACE planning table in samplib/ufsfmt.
**
** Timestamps are not covered: they are __64 values, and __64 is
** big-endian by construction and therefore target-verified only (see
** libc370 ext/int64.h).  UFSFMT keeps them out of the geometry for that
** reason, and the byte-comparison test masks them anyway.
*/

#include <mbtcheck.h>
#include <string.h>
#include "ufsfmt.h"

/* ============================================================
** check_geom
**
** Assert the whole shape of one disk in one place, so a case reads
** as a row of the test matrix rather than a wall of assertions.
** ============================================================ */
static void
check_geom(const char *name, unsigned total_blocks, unsigned blksize,
           double pct, unsigned want_inode_blocks, unsigned want_slots,
           unsigned want_dstart, unsigned want_shift,
           unsigned want_freeblock, unsigned want_freeinode,
           unsigned want_nfreeblock, unsigned want_root_block,
           unsigned want_nfreeinode)
{
    UFSFMT_GEOM g;
    char        msg[96];
    int         rc;

    rc = ufsfmt_geometry(&g, total_blocks, blksize, pct);

    sprintf(msg, "%s: geometry accepted", name);
    CHECK_EQ(rc, UFSFMT_GEOM_OK, msg);
    if (rc != UFSFMT_GEOM_OK) return;

    sprintf(msg, "%s: inodes_per_block", name);
    CHECK_EQ(g.inodes_per_block, blksize / 128U, msg);

    sprintf(msg, "%s: inode_blocks", name);
    CHECK_EQ(g.inode_blocks, want_inode_blocks, msg);

    sprintf(msg, "%s: inode_slots", name);
    CHECK_EQ(g.inode_slots, want_slots, msg);

    sprintf(msg, "%s: datablock_start", name);
    CHECK_EQ(g.datablock_start, want_dstart, msg);

    sprintf(msg, "%s: blksize_shift", name);
    CHECK_EQ(g.blksize_shift, want_shift, msg);

    /* Defect 2 */
    sprintf(msg, "%s: total_freeblock", name);
    CHECK_EQ(g.total_freeblock, want_freeblock, msg);

    /* Defect 1 */
    sprintf(msg, "%s: total_freeinode", name);
    CHECK_EQ(g.total_freeinode, want_freeinode, msg);

    sprintf(msg, "%s: nfreeblock", name);
    CHECK_EQ(g.nfreeblock, want_nfreeblock, msg);

    sprintf(msg, "%s: root_block", name);
    CHECK_EQ(g.root_block, want_root_block, msg);

    sprintf(msg, "%s: nfreeinode", name);
    CHECK_EQ(g.nfreeinode, want_nfreeinode, msg);

    /* total_freeinode must always be the physically occupied slots
    ** subtracted from the total -- inode 1 (BALBLK) and inode 2
    ** (root), never a third. */
    sprintf(msg, "%s: free inodes are slots minus two", name);
    CHECK_EQ(g.total_freeinode, g.inode_slots - 2U, msg);

    /* total_freeblock must always account for every data block except
    ** the one the root directory occupies. */
    sprintf(msg, "%s: free blocks are data blocks minus root", name);
    CHECK_EQ(g.total_freeblock,
             g.total_blocks - g.datablock_start - 1U, msg);
}

/* ============================================================
** check_caches
**
** The superblock caches must describe exactly what is on disk: the
** free block cache holds the first data blocks ascending with the
** root block popped off the top, and the free inode cache starts at
** inode 3 because 1 and 2 are taken.
** ============================================================ */
static void
check_caches(void)
{
    UFSFMT_GEOM g;
    unsigned    i;
    int         ok;

    CHECK_EQ(ufsfmt_geometry(&g, 256U, 4096U, 10.0), UFSFMT_GEOM_OK,
             "caches: 256 block disk accepted");

    ok = 1;
    for (i = 0; i < g.nfreeblock; i++)
        if (g.freeblock[i] != g.datablock_start + i) ok = 0;
    CHECK(ok, "free block cache is ascending from datablock_start");

    /* LIFO pop: the root took the highest cached block, and the
    ** popped entry is deliberately left in the array (ufsd-utils does
    ** the same, and a byte comparison would otherwise diverge). */
    CHECK_EQ(g.root_block, g.datablock_start + g.nfreeblock,
             "root block came off the top of the cache");
    CHECK_EQ(g.freeblock[g.nfreeblock], g.root_block,
             "popped cache entry is left in place");

    ok = 1;
    for (i = 0; i < g.nfreeinode; i++)
        if (g.freeinode[i] != i + 3U) ok = 0;
    CHECK(ok, "free inode cache starts at inode 3");

    /* Where the free list stops fitting in the superblock is where
    ** the first chain block has to pick it up. */
    CHECK_EQ(g.chain_start, g.datablock_start + g.sb_cache_blocks,
             "chain starts after the superblock cache");
}

/* ============================================================
** check_rejects
**
** Bad input must be refused, not silently corrected: a disk formatted
** with a block size UFSD cannot address is worse than no disk.
** ============================================================ */
static void
check_rejects(void)
{
    UFSFMT_GEOM g;

    CHECK_EQ(ufsfmt_geometry(&g, 256U, 4000U, 10.0), UFSFMT_GEOM_BLKSIZE,
             "reject: block size not a multiple of 512");
    CHECK_EQ(ufsfmt_geometry(&g, 256U, 3072U, 10.0), UFSFMT_GEOM_BLKSIZE,
             "reject: 3072, a multiple of 512 but not a power of two");
    CHECK_EQ(ufsfmt_geometry(&g, 256U, 1536U, 10.0), UFSFMT_GEOM_BLKSIZE,
             "reject: 1536, a multiple of 512 but not a power of two");
    CHECK_EQ(ufsfmt_geometry(&g, 256U, 256U, 10.0), UFSFMT_GEOM_BLKSIZE,
             "reject: block size below 512");
    CHECK_EQ(ufsfmt_geometry(&g, 256U, 16384U, 10.0), UFSFMT_GEOM_BLKSIZE,
             "reject: block size above 8192");
    CHECK_EQ(ufsfmt_geometry(&g, 256U, 4096U, 0.5), UFSFMT_GEOM_PCT,
             "reject: inode percentage below 1.0");
    CHECK_EQ(ufsfmt_geometry(&g, 256U, 4096U, 75.0), UFSFMT_GEOM_PCT,
             "reject: inode percentage above 50.0");
    CHECK_EQ(ufsfmt_geometry(&g, 4U, 4096U, 10.0), UFSFMT_GEOM_TOOSMALL,
             "reject: fewer than 8 blocks");
    CHECK_EQ(ufsfmt_geometry(&g, 0U, 4096U, 10.0), UFSFMT_GEOM_TOOSMALL,
             "reject: empty dataset");
    CHECK_EQ(ufsfmt_geometry(NULL, 256U, 4096U, 10.0), UFSFMT_GEOM_ARG,
             "reject: NULL geometry");

    /* Every multiple of 512 up to 8192 that is not a power of two is
    ** refused; the five powers of two are accepted with the matching
    ** shift (the superblock stores only log2 of the block size). */
    {
        unsigned bs;
        int      refused = 1;
        int      accepted = 1;
        int      shifted = 1;

        for (bs = 512U; bs <= 8192U; bs += 512U) {
            int pow2 = (bs & (bs - 1U)) == 0U;
            int rc   = ufsfmt_geometry(&g, 4096U, bs, 10.0);

            if (pow2) {
                unsigned want = 0U;
                unsigned n;

                for (n = bs; n > 1U; n >>= 1)
                    want++;
                if (rc != UFSFMT_GEOM_OK) accepted = 0;
                if (g.blksize_shift != want) shifted = 0;
            } else if (rc != UFSFMT_GEOM_BLKSIZE) {
                refused = 0;
            }
        }
        CHECK(refused, "reject: every non-power-of-two multiple of 512");
        CHECK(accepted, "accept: 512 1024 2048 4096 8192");
        CHECK(shifted, "accept: blksize_shift is log2 of the block size");
    }

    /* A rejected call must leave nothing behind that looks usable: a
    ** caller that ignores the return code has to fail loudly, not
    ** format a disk from a half-filled geometry. */
    memset(&g, 0xFF, sizeof(g));
    (void)ufsfmt_geometry(&g, 256U, 4000U, 10.0);
    CHECK_EQ(g.total_blocks, 0U, "reject: geometry is zeroed on failure");
    CHECK_EQ(g.datablock_start, 0U,
             "reject: datablock_start is zeroed on failure");
}

/* ============================================================
** check_planning_table
**
** The SPACE planning table in samplib/ufsfmt promises a maximum file
** count per allocation size.  Those numbers are total_freeinode, so
** they are checked here rather than trusted.
** ============================================================ */
static void
check_planning_table(void)
{
    static const struct {
        unsigned blocks;
        unsigned inode_blocks;
        unsigned max_files;
    } row[] = {
        {    64U,  2U,   62U },
        {   128U,  2U,   62U },
        {   256U,  2U,   62U },
        {   512U,  2U,   62U },
        {  1280U,  4U,  126U },
        {  2560U,  8U,  254U },
        {  5120U, 16U,  510U },
        { 12800U, 40U, 1278U }
    };
    UFSFMT_GEOM g;
    char        msg[96];
    unsigned    i;

    for (i = 0; i < sizeof(row) / sizeof(row[0]); i++) {
        CHECK_EQ(ufsfmt_geometry(&g, row[i].blocks, 4096U, 10.0),
                 UFSFMT_GEOM_OK, "planning table: geometry accepted");

        sprintf(msg, "planning table: %u blocks -> %u inode blocks",
                row[i].blocks, row[i].inode_blocks);
        CHECK_EQ(g.inode_blocks, row[i].inode_blocks, msg);

        sprintf(msg, "planning table: %u blocks -> %u files",
                row[i].blocks, row[i].max_files);
        CHECK_EQ(g.total_freeinode, row[i].max_files, msg);
    }
}

/* ============================================================
** check_owner_text
**
** How an absent owner is shown to the operator (#62).  Since the
** format defaults leave owner and group empty, every report line that
** prints them would otherwise print nothing at all -- a summary
** reading "Root owner . . . /" tells the operator neither that the
** field is empty nor that empty is a legitimate value.
** ============================================================ */
static void
check_owner_text(void)
{
    CHECK(strcmp(ufsfmt_owner_text("HERC01"), "HERC01") == 0,
          "owner text: a name is shown as it is");
    CHECK(strcmp(ufsfmt_owner_text(""), UFSFMT_UNOWNED) == 0,
          "owner text: an empty owner is named, not blank");
    CHECK(strcmp(ufsfmt_owner_text(NULL), UFSFMT_UNOWNED) == 0,
          "owner text: a null owner is named, not a fault");
}

/* ============================================================
** check_mount_stmt
**
** The parmlib line the report suggests (#62).  With no owner the
** OWNER keyword has to be left out entirely: `OWNER()` is a syntax
** error to the parmlib parser, and an operator copying the suggested
** line has no reason to doubt it.  A mount without OWNER is also the
** honest translation of an unowned filesystem -- any authenticated
** user may write to it.
** ============================================================ */
static void
check_mount_stmt(void)
{
    char buf[128];
    char small[24];

    ufsfmt_mount_stmt(buf, sizeof(buf), "MIKEG1.UFSHOME", "MIKEG1");
    CHECK(strstr(buf, "DSN(MIKEG1.UFSHOME)") != NULL,
          "mount stmt: carries the dataset");
    CHECK(strstr(buf, "OWNER(MIKEG1)") != NULL,
          "mount stmt: carries the owner when there is one");

    ufsfmt_mount_stmt(buf, sizeof(buf), "MIKEG1.UFSHOME", "");
    CHECK(strstr(buf, "OWNER") == NULL,
          "mount stmt: no OWNER keyword when unowned");
    CHECK(strstr(buf, "MODE(RW)") != NULL,
          "mount stmt: still a complete statement when unowned");

    ufsfmt_mount_stmt(buf, sizeof(buf), "", "MIKEG1");
    CHECK(strstr(buf, "DSN(") != NULL,
          "mount stmt: a missing dataset leaves a placeholder");

    /* The report builds this into a fixed buffer, so a long dataset
    ** name must truncate rather than run past its end. */
    memset(small, '#', sizeof(small));
    ufsfmt_mount_stmt(small, sizeof(small) - 1U,
                      "VERY.LONG.DATASET.NAME.INDEED", "MIKEG1");
    CHECK(strlen(small) < sizeof(small) - 1U,
          "mount stmt: truncates inside the buffer");
    CHECK(small[sizeof(small) - 1U] == '#',
          "mount stmt: writes no byte past the size given");
}

/* ============================================================
** ufsfmt_extent_end -- telling "the extent is full" from "the write
** failed".
**
** UFSFMT writes until the primary extent is full and counts the blocks
** it managed; running out of space is the loop's *terminating
** condition*, not an error.  It learns about it through oscheck(),
** which runs the BSAM CHECK under try() and therefore answers with an
** abend code in the 0x00sssuuu form -- sss the system code, uuu the
** user code.
**
** Before #72 the loop broke on any nonzero answer, so an uncorrectable
** I/O error half way through produced a short container and a success
** report.  Only the x37 family means "no more space"; anything else is
** a failure the user has to hear about.
** ============================================================ */
static void
check_extent_end(void)
{
    /* The x37 family, as try() formats it: system code in bits 12-23. */
    CHECK_EQ(ufsfmt_extent_end(0x00D37000), 1, "D37 is end of extent");
    CHECK_EQ(ufsfmt_extent_end(0x00B37000), 1, "B37 is end of extent");
    CHECK_EQ(ufsfmt_extent_end(0x00E37000), 1, "E37 is end of extent");

    /* A user abend code alongside it must not change the verdict. */
    CHECK_EQ(ufsfmt_extent_end(0x00D37004), 1, "D37 with user code");

    /* Real failures.  001 is an I/O error -- the one that used to be
    ** read as "done" and turned into a half-written filesystem. */
    CHECK_EQ(ufsfmt_extent_end(0x00001000), 0, "001 is a failure");
    CHECK_EQ(ufsfmt_extent_end(0x000C4000), 0, "0C4 is a failure");
    CHECK_EQ(ufsfmt_extent_end(0x00213000), 0, "213 is a failure");

    /* 137 and 237 are not x37s -- only B37, D37 and E37 are. */
    CHECK_EQ(ufsfmt_extent_end(0x00137000), 0, "137 is a failure");
    CHECK_EQ(ufsfmt_extent_end(0x00237000), 0, "237 is a failure");

    /* No abend, and an ESTAE that could not be created (negative rc):
    ** neither is an end of extent. */
    CHECK_EQ(ufsfmt_extent_end(0), 0, "zero is not an end");
    CHECK_EQ(ufsfmt_extent_end(-1), 0, "negative is not an end");
}

int
main(void)
{
    printf("=== UFSD UFSFMT geometry tests ===\n");

    /* Small -- below 51 data blocks, where the original wrote
    ** total_freeblock = 0.  40 blocks of 4096 is ~160 KB. */
    check_geom("small", 40U, 4096U, 10.0,
               /* inode_blocks */ 2U, /* slots */ 64U, /* dstart */ 4U,
               /* shift */ 12U, /* freeblock */ 35U, /* freeinode */ 62U,
               /* nfreeblock */ 35U, /* root_block */ 39U,
               /* nfreeinode */ 62U);

    /* Standard -- the 1 MB root disk from the documentation. */
    check_geom("standard", 256U, 4096U, 10.0,
               2U, 64U, 4U, 12U, 251U, 62U, 50U, 54U, 62U);

    /* Large -- 10 MB, enough data blocks to need 49 chain blocks. */
    check_geom("large", 2560U, 4096U, 10.0,
               8U, 256U, 10U, 12U, 2549U, 254U, 50U, 60U, 64U);

    /* Legacy block size -- 1 MB at 1024, exercising blksize_shift and
    ** inodes_per_block, and an inode block count that rounds up. */
    check_geom("legacy", 1024U, 1024U, 10.0,
               13U, 104U, 15U, 10U, 1008U, 102U, 50U, 65U, 64U);

    /* Inode share -- 25 percent of a 1 MB disk still lands on the
    ** 2-block minimum, which is worth stating rather than assuming. */
    check_geom("inodes25", 256U, 4096U, 25.0,
               2U, 64U, 4U, 12U, 251U, 62U, 50U, 54U, 62U);

    /* Inode share on a disk large enough for it to matter: 25 percent
    ** of 2560 blocks is 20 inode blocks, not 8. */
    check_geom("inodes25big", 2560U, 4096U, 25.0,
               20U, 640U, 22U, 12U, 2537U, 638U, 50U, 72U, 64U);

    /* Minimum viable disk: 8 blocks of 512. */
    check_geom("minimum", 8U, 512U, 10.0,
               2U, 8U, 4U, 9U, 3U, 6U, 3U, 7U, 6U);

    check_caches();
    check_rejects();
    check_planning_table();
    check_owner_text();
    check_mount_stmt();
    check_extent_end();

    return mbt_test_summary("TSTUFSG");
}
