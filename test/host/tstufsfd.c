/* TSTUFSFD.C - which format a data set holds (plan-2.0 B.3, ufsd#232)
**
** Host-only.  ufsd_fs_detect() reads the boot block, then the word where a
** UFS1 superblock keeps its magic number, byte 9564 of the data set whatever
** the block size.  The block device is a RAM image; nothing else is below it.
**
** The properties under test:
**
**   - the boot block of format 1 is format 1, also with a UFS1 magic behind
**     it; the first halfword is reported either way;
**   - a zero boot area with 0x00011954 at byte 9564 is UFS1, at every block
**     size UFSD takes (512 to 32768);
**   - the copy of the magic in the first backup superblock (byte 17756) is
**     not taken for it, nor is a magic anywhere else;
**   - neither is NONE, with the first halfword for the refusal message;
**   - a read that fails (the data set is too short) is NONE, says nothing and
**     leaves io_error as it was.
**
** The image is a file static: this is a test, not an AC(1) module.
*/

#include <mbtcheck.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ufsd.h"

#define IMG_BYTES   (64U * 1024U)

static unsigned char g_img[IMG_BYTES];
static unsigned      g_blksize;
static unsigned      g_limit;        /* bytes the data set has */
static unsigned      g_reads;
static unsigned      g_warn;

/* The layers fs.c reaches that detect does not: never called here. */
int  ufsd_sb_alloc_block(UFSD_DISK *d, unsigned *b) { (void)d; (void)b; return UFSD_RC_IO; }
void ufsd_sb_free_block(UFSD_DISK *d, unsigned b) { (void)d; (void)b; }
int  ufsd_blk_write(UFSD_DISK *d, unsigned s, void *b) { (void)d; (void)s; (void)b; return UFSD_RC_IO; }
int  ufsd_ino_read(UFSD_DISK *d, unsigned i, UFSD_DINODE *o) { (void)d; (void)i; (void)o; return UFSD_RC_IO; }
void ufsd_bmap_init(UFSD_BMWALK *w, UFSD_DISK *d, const UFSD_DINODE *n) { (void)w; (void)d; (void)n; }
int  ufsd_bmap_get(UFSD_BMWALK *w, unsigned l, unsigned *p) { (void)w; (void)l; (void)p; return UFSD_RC_IO; }
void ufsd_bmap_end(UFSD_BMWALK *w) { (void)w; }
void ufsd_bmap_reset(UFSD_BMWALK *w) { (void)w; }
int  ufsd_bmap_alloc_at(UFSD_DISK *d, UFSD_DINODE *i, unsigned l, unsigned *b, int *s) { (void)d; (void)i; (void)l; (void)b; (void)s; return UFSD_RC_IO; }
int  ufsd_ino_write(UFSD_DISK *d, unsigned i, const UFSD_DINODE *n) { (void)d; (void)i; (void)n; return UFSD_RC_IO; }

/* The block device.  Like ufsd_blk_read() on MVS, it warns once unless
** io_error is already set, and sets it. */
int
ufsd_blk_read(UFSD_DISK *disk, unsigned sector, void *buf)
{
    g_reads++;
    if ((sector + 1U) * g_blksize > g_limit) {
        if (!disk->io_error) {
            disk->io_error = 1;
            g_warn++;
        }
        return UFSD_RC_IO;
    }
    memcpy(buf, g_img + (size_t)sector * g_blksize, g_blksize);
    return UFSD_RC_OK;
}

static void
setup(unsigned blksize)
{
    memset(g_img, 0, sizeof g_img);
    g_blksize = blksize;
    g_limit   = IMG_BYTES;
    g_reads   = 0;
    g_warn    = 0;
}

static void
put_magic(unsigned at)
{
    g_img[at] = 0x00; g_img[at + 1U] = 0x01;
    g_img[at + 2U] = 0x19; g_img[at + 3U] = 0x54;
}

static void
put_boot1(void)
{
    g_img[0] = 0x00; g_img[1] = 0x02; g_img[2] = 0xFF; g_img[3] = 0xFD;
}

static int
detect(UFSD_FMT_FOUND *f)
{
    UFSD_DISK d;

    memset(&d, 0, sizeof d);
    d.blksize = (unsigned short)g_blksize;
    return ufsd_fs_detect(&d, f);
}

static void
check_format_1(void)
{
    UFSD_FMT_FOUND f;

    setup(4096U);
    put_boot1();
    CHECK_EQ(detect(&f), (int)UFSD_FMT_1, "a format 1 boot block is format 1");
    CHECK_EQ(f.boot_type, 2U, "its type is reported");
    CHECK_EQ(f.boot_check, 0xFFFDU, "and its check word");
    CHECK_EQ(f.boot_read, 1U, "the boot block was read");
    CHECK_EQ(f.magic_read, 0U, "the word at 9564 was not looked at");
    CHECK_EQ(g_reads, 1U, "one read");

    put_magic(9564U);
    CHECK_EQ(detect(&f), (int)UFSD_FMT_1,
             "format 1 wins over a magic behind it");
    CHECK_EQ(g_reads, 2U, "and needs no second read");
}

static void
check_ufs1_at_every_block_size(void)
{
    static const unsigned sizes[] = { 512U, 1024U, 2048U, 4096U, 8192U,
                                      16384U, 32768U };
    unsigned i;
    UFSD_FMT_FOUND f;

    for (i = 0; i < sizeof sizes / sizeof sizes[0]; i++) {
        memset(&f, 0x55, sizeof f);
        setup(sizes[i]);
        put_magic(9564U);
        CHECK_EQ(detect(&f), (int)UFSD_FMT_2, "magic at 9564 is UFS1");
        CHECK_EQ(f.boot_type, 0U, "the boot area is zero");
        CHECK_EQ(f.magic_read, 1U, "the word at 9564 was read");
        CHECK_EQ(f.magic_word, 0x00011954U, "and is the magic");
        CHECK_EQ(g_warn, 0U, "without a warning");
    }
}

static void
check_not_ufs1(void)
{
    UFSD_FMT_FOUND f;

    setup(4096U);
    CHECK_EQ(detect(&f), (int)UFSD_FMT_NONE, "a zero image is neither");
    CHECK_EQ(f.boot_type, 0U, "type 0");
    CHECK_EQ(f.boot_check, 0U, "check 0");
    CHECK_EQ(f.magic_read, 1U, "the word at 9564 was read");
    CHECK_EQ(f.magic_word, 0U, "and is zero");

    setup(4096U);
    put_magic(17756U);
    CHECK_EQ(detect(&f), (int)UFSD_FMT_NONE,
             "the magic of the backup superblock alone is not UFS1");

    setup(4096U);
    put_magic(9568U);
    CHECK_EQ(detect(&f), (int)UFSD_FMT_NONE, "nor is a magic 4 bytes late");
    CHECK_EQ(f.magic_word, 0U, "the word at 9564 is what is there");

    setup(4096U);
    g_img[9564] = 0xC1; g_img[9565] = 0xC2; g_img[9566] = 0xC3; g_img[9567] = 0xC4;
    g_img[0] = 0x12; g_img[1] = 0x34; g_img[2] = 0x56; g_img[3] = 0x78;
    CHECK_EQ(detect(&f), (int)UFSD_FMT_NONE, "text there is neither");
    CHECK_EQ(f.boot_type, 0x1234U, "the type is reported");
    CHECK_EQ(f.boot_check, 0x5678U, "and the check word");
    CHECK_EQ(f.magic_word, 0xC1C2C3C4U, "and the word at 9564");

    setup(4096U);
    put_magic(9563U);
    CHECK_EQ(detect(&f), (int)UFSD_FMT_NONE, "nor one byte early");

    setup(4096U);
    g_img[0] = 0x00; g_img[1] = 0x07; g_img[2] = 0x12; g_img[3] = 0x34;
    CHECK_EQ(detect(&f), (int)UFSD_FMT_NONE, "another first word is neither");
    CHECK_EQ(f.boot_type, 7U, "and is reported");

    setup(4096U);
    g_img[0] = 0x00; g_img[1] = 0x02; g_img[2] = 0xFF; g_img[3] = 0xFE;
    CHECK_EQ(detect(&f), (int)UFSD_FMT_NONE,
             "type 2 without its complement is neither");
    CHECK_EQ(f.boot_type, 2U, "and is reported");
}

static void
check_short_data_set(void)
{
    UFSD_DISK d;
    UFSD_FMT_FOUND f;

    /* A data set of two 4096-byte records has no record 2: the read fails,
    ** and the probe says nothing about it (the refusal says it). */
    setup(4096U);
    put_magic(9564U);
    g_limit = 2U * 4096U;
    memset(&d, 0, sizeof d);
    d.blksize = 4096U;
    CHECK_EQ(ufsd_fs_detect(&d, &f), (int)UFSD_FMT_NONE,
             "a data set too short for the magic is neither");
    CHECK_EQ(f.boot_read, 1U, "the boot block was read");
    CHECK_EQ(f.magic_read, 0U, "the word at 9564 was not");
    CHECK_EQ(g_warn, 0U, "without a warning");
    CHECK_EQ(d.io_error, 0U, "io_error is as it was");

    /* One record: not even a boot block to read when the read fails. */
    setup(4096U);
    g_limit = 0;
    memset(&d, 0, sizeof d);
    d.blksize = 4096U;
    CHECK_EQ(ufsd_fs_detect(&d, &f), (int)UFSD_FMT_NONE,
             "an unreadable boot block is neither");
    CHECK_EQ(f.boot_type, 0U, "type 0, as before");
    CHECK_EQ(f.boot_read, 0U, "nothing was read");
    CHECK_EQ(f.magic_read, 0U, "the word at 9564 neither");
    CHECK_EQ(g_warn, 0U, "without a warning");
    CHECK_EQ(d.io_error, 0U, "io_error is as it was");

    /* An error that was there before stays. */
    setup(4096U);
    memset(&d, 0, sizeof d);
    d.blksize  = 4096U;
    d.io_error = 1;
    CHECK_EQ(ufsd_fs_detect(&d, &f), (int)UFSD_FMT_NONE, "a zero image");
    CHECK_EQ(d.io_error, 1U, "io_error stays set");
}

int
main(void)
{
    printf("=== UFSD format detection tests ===\n");

    check_format_1();
    check_ufs1_at_every_block_size();
    check_not_ufs1();
    check_short_data_set();

    return mbt_test_summary("TSTUFSFD");
}
