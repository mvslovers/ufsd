/* TSTUFSHE - a write into a file that ends in a hole (#605)
**
** FTRUNCATE to a shorter size leaves a file that ends in a hole when the
** block the new end lies in was never written.  A write into that block takes
** fragments for it.  It must take all the fragments the size of the file
** claims, not only those the write reaches: the others are free, the next file
** gets them, and the two then read and overwrite each other.
**
** Each case makes a file that ends in the hole of a direct block, fills every
** free fragment with a mark, writes into that block and then makes further
** files.  What is checked:
**  - no fragment a file names is free or named twice, and the counters agree;
**  - the file reads what was written and zeros, never the mark, and the further
**    files what was written to them;
**  - the same after the whole of the block has been written, and after the
**    file is removed.
**
** Runs on the host only, over the RAM volume of ufsvol.h.
*/

#include "ufsvol.h"

#define NREC      256U
#define FSZ       1024U                 /* fragment size of the volume       */
#define NOTHER    8U                    /* further files of one fragment     */
#define OTHERLEN  1000U
#define MAXLEN    (13U * BSZ)
#define MARK      0xD7                  /* what a free fragment holds        */

typedef struct hcase {
    unsigned lbn;               /* the block the file ends in, a hole       */
    unsigned end;               /* bytes of the file in that block          */
    unsigned off;               /* where in the block the write starts      */
    unsigned len;               /* bytes written                            */
    int      loose;             /* a file of one fragment is made first     */
} HCASE;

static unsigned char g_want[MAXLEN];    /* what /w/a must read               */

static int
set_size(int fd, unsigned length)
{
    UFSCALL u;

    memset(&u, 0, sizeof u);
    u.func = UFSREQ_FTRUNCATE;
    u.token = TOKEN;
    *(unsigned *)u.data       = (unsigned)fd;
    *(unsigned *)(u.data + 4) = length;
    u.data_len = 8U;
    serve(&u);
    return u.rc == UFSD_RC_OK;
}

static int
write_at(int fd, unsigned pos, unsigned len, int id)
{
    unsigned char buf[CHUNK];
    unsigned      w = 0;

    fill(buf, len, id, (int)pos);
    g_gfiles[g_sess.fd_table[fd].gfile_idx].position = pos;
    if (srv_write(fd, buf, len, &w) != UFSD_RC_OK || w != len) return 0;
    memcpy(g_want + pos, buf, len);
    return 1;
}

/* Does /w/a read g_want[0..size), and nothing more? */
static int
reads_want(UFS *ufs, unsigned size)
{
    unsigned char buf[CHUNK];
    UFSFILE      *fp = ufs_fopen(ufs, "/w/a", "r");
    unsigned      off = 0;
    unsigned      n;
    int           ok = fp != NULL;

    while (ok && off < size) {
        n = size - off < CHUNK ? size - off : CHUNK;
        ok = ufs_fread(buf, 1, n, fp) == n
             && memcmp(buf, g_want + off, n) == 0;
        off += n;
    }
    if (ok) ok = ufs_fread(buf, 1, 1, fp) == 0U;
    if (fp) ufs_fclose(&fp);
    return ok;
}

static int
others_unchanged(UFS *ufs)
{
    char     path[16];
    unsigned bad = 0;

    for (unsigned i = 0; i < NOTHER; i++) {
        snprintf(path, sizeof path, "/w/f%u", i);
        bad += check_file_keep(ufs, path, OTHERLEN, OTHERLEN, 10 + (int)i);
    }
    return bad == 0U;
}

/* Every free fragment gets the mark: the last owner of the space the write
** takes left something there.  Nothing of it may wait in the server. */
static int
mark_free(void)
{
    SBI s;

    if (ufsd_fs_sync(&g_disk) != UFSD_RC_OK) return 0;
    ufsd_cg_discard(&g_disk);
    ufsd_bc_discard(&g_disk);
    read_sb(&s);
    for (unsigned c = 0; c < s.ncg; c++) {
        unsigned rec = (cgstart_of(&s, c) + s.cblkno) / s.frag;
        const unsigned char *cg = g_img + (size_t)rec * BSZ;
        const unsigned char *fm = cg + f2_get32(cg + CG_FREEOFF);

        for (unsigned k = 0; k < s.fpg && s.fpg * c + k < s.size; k++)
            if ((fm[k >> 3] >> (k & 7U)) & 1U)
                memset(g_img + (size_t)(s.fpg * c + k) * s.fsize, MARK,
                       s.fsize);
    }
    return 1;
}

static int
image_ok(void)
{
    if (ufsd_fs_sync(&g_disk) != UFSD_RC_OK) return 0;
    g_chk_quiet = 1;
    return check_image("hole at the end") == 0U && g_chk_shared == 0U;
}

/* Returns NULL, or what went wrong. */
static const char *
run_case(const HCASE *c)
{
    const unsigned base = c->lbn * BSZ;
    unsigned       size = base + c->end;
    unsigned       free0;
    char           path[16];
    const char    *bad = NULL;
    UFS           *ufs;
    int            fd;
    int            n;

    ufs = start_work(NREC);
    if (ufs == NULL) return "the directory is not made";
    memset(g_want, 0, sizeof g_want);
    if (c->loose) {
        n = srv_open("/w/n");
        if (n < 0 || !write_at(n, 0U, 100U, 3)) return "/w/n is not made";
        srv_close(n);
        memset(g_want, 0, sizeof g_want);
    }
    free0 = free_frags();
    fd = srv_open("/w/a");
    if (fd < 0) return "/w/a is not made";
    for (unsigned i = 0; i < c->lbn; i++)
        if (!write_at(fd, i * BSZ, BSZ, 1)) return "/w/a is not written";
    if (!set_size(fd, base + 3U * BSZ) || !set_size(fd, size))
        return "/w/a does not get its size";

    if (!mark_free()) return "the volume is not written";
    if (!write_at(fd, base + c->off, c->len, 2)) return "the write fails";
    if (base + c->off + c->len > size) size = base + c->off + c->len;

    for (unsigned i = 0; i < NOTHER; i++) {
        snprintf(path, sizeof path, "/w/f%u", i);
        if (put_file(ufs, path, OTHERLEN, 10 + (int)i) != OTHERLEN)
            return "a further file is not written";
    }
    if (!image_ok()) bad = "a fragment is free and named, or named twice";
    else if (!reads_want(ufs, size)) bad = "/w/a reads something else";
    else if (!others_unchanged(ufs)) bad = "a further file is changed";

    /* the whole block, as far as the file goes and beyond */
    if (!bad) {
        if (!write_at(fd, base, BSZ, 4)) bad = "the second write fails";
        else if (!image_ok()) bad = "the image is wrong after the second write";
        else if (!reads_want(ufs, base + BSZ))
            bad = "/w/a reads something else after the second write";
        else if (!others_unchanged(ufs))
            bad = "the second write changes a further file";
    }

    srv_close(fd);
    for (unsigned i = 0; !bad && i < NOTHER; i++) {
        snprintf(path, sizeof path, "/w/f%u", i);
        if (ufs_remove(ufs, path) != UFSD_RC_OK) bad = "a remove fails";
    }
    if (!bad && ufs_remove(ufs, "/w/a") != UFSD_RC_OK) bad = "a remove fails";
    if (!bad && !image_ok()) bad = "the image is wrong after the remove";
    /* a directory that grew for the names would take from the count */
    if (!bad && free_frags() != free0) bad = "fragments are lost";

    ufsfree(&ufs);
    server_stops();
    return bad;
}

/* The steps of #605 as they are written there. */
static void
test_reported(void)
{
    static const HCASE c = { 1U, 7096U - BSZ, 0U, 100U, 1 };
    const char *bad = run_case(&c);

    if (bad) printf("  the steps of #605: %s\n", bad);
    CHECK(bad == NULL, "the steps of #605 leave every file its own fragments");
}

/* The end of the file in each fragment of the block -- its first byte, a byte
** inside and its last -- and the write at the start, in the middle and at the
** end of the block, before, across and behind the end of the file. */
static void
test_block(unsigned lbn, int loose)
{
    static const unsigned in_frag[] = { 1U, 952U, FSZ };
    static const unsigned offs[] = { 0U, 100U, 1000U, 1500U, 2048U, 3500U,
                                     BSZ - 100U };
    static const unsigned lens[] = { 1U, 100U };
    unsigned    runs = 0;
    unsigned    failed = 0;
    char        msg[160];

    for (unsigned f = 0; f < BSZ / FSZ; f++)
        for (unsigned e = 0; e < 3U; e++)
            for (unsigned o = 0; o < sizeof offs / sizeof offs[0]; o++)
                for (unsigned l = 0; l < 2U; l++) {
                    HCASE       c = { lbn, f * FSZ + in_frag[e], offs[o],
                                      lens[l], loose };
                    const char *bad = run_case(&c);

                    runs++;
                    if (bad == NULL) continue;
                    if (failed++ == 0U)
                        printf("  block %u, end %u, write %u at %u: %s\n",
                               lbn, c.end, c.len, c.off, bad);
                }
    snprintf(msg, sizeof msg, "block %u%s: every case leaves every file its "
             "own fragments (%u of %u failed)", lbn,
             loose ? ", behind a loose fragment" : "", failed, runs);
    CHECK(failed == 0U, msg);
}

int
main(void)
{
    static const unsigned lbns[] = { 0U, 1U, 11U };

    test_reported();
    for (unsigned i = 0; i < sizeof lbns / sizeof lbns[0]; i++) {
        test_block(lbns[i], 0);
        test_block(lbns[i], 1);
    }
    free(g_img);
    return mbt_test_summary("TSTUFSHE");
}
