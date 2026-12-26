/* TSTUFSBC.C - the block buffer for partial-block updates (#234)
**
** Host-only.  Links the real src/ufsd#bbf.c; ufsd_blk_read / ufsd_blk_write
** are stand-ins over a RAM volume that count every record they move, and
** that count is the result: the same work is run without the buffer
** (UFSD_DISK.bc == NULL, which is what ufsd_bc_update does for format 1) and
** with it, and the two are printed side by side.
**
** Part 1 is behaviour: a record not changed is never written, a fresh record
** is never read, the bound holds, flush / detach, and a seeded
** random run against a model of the disk; and write ahead (#491): a changed
** record waits for the cylinder groups of its disk, over the real
** src/ufsd#cgc.c.
** Part 2 is the measurement the issue asks for: 10,000 appends of a 1 KB
** fragment, and 10,000 updates in place of one.
**
** The fixtures are file statics: this is a test, not an AC(1) module.
*/

#include <mbtcheck.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ufsd.h"
#include "ufsdtst.h"

#define BLK     4096U
#define FRAG    1024U
#define NSECT   4096U               /* 16 MB of volume                     */

static unsigned char *g_img;
static unsigned       g_reads;
static unsigned       g_writes;
static unsigned       g_ioerr;       /* requests of the measurement that failed */
static int            g_fail_write;  /* make the next writes fail           */
static unsigned       g_bad_sect;    /* writes of this record fail, 0 none  */
static unsigned       g_wlog[16];    /* the records written, in order       */

int
ufsd_blk_read(UFSD_DISK *disk, unsigned sector, void *buf)
{
    (void)disk;
    if (sector >= NSECT) return UFSD_RC_IO;
    memcpy(buf, g_img + (size_t)sector * BLK, BLK);
    g_reads++;
    return UFSD_RC_OK;
}

int
ufsd_blk_write(UFSD_DISK *disk, unsigned sector, void *buf)
{
    (void)disk;
    if (sector >= NSECT || g_fail_write) return UFSD_RC_IO;
    if (g_bad_sect != 0U && sector == g_bad_sect) return UFSD_RC_IO;
    g_wlog[g_writes % 16U] = sector;
    memcpy(g_img + (size_t)sector * BLK, buf, BLK);
    g_writes++;
    return UFSD_RC_OK;
}

static unsigned g_seed = 12345U;

static unsigned
rnd(void)
{
    g_seed = g_seed * 1103515245U + 12345U;
    return (g_seed >> 8) & 0xFFFFFFU;
}

static void
fresh_volume(void)
{
    memset(g_img, 0, (size_t)NSECT * BLK);
    g_reads = 0;
    g_writes = 0;
    g_fail_write = 0;
}

static void
disk_init(UFSD_DISK *d)
{
    memset(d, 0, sizeof(*d));
    d->blksize = (unsigned short)BLK;
}

/* A disk with a buffer of nbuf records, outside any UFSD_STC. */
static void
disk_buffered(UFSD_DISK *d, unsigned nbuf)
{
    disk_init(d);
    d->bc = ufsd_bc_create(nbuf, BLK);
}

static void
disk_done(UFSD_DISK *d)
{
    ufsd_bc_destroy(d->bc);
    d->bc = NULL;
}

static unsigned char
sect_byte(unsigned sector, unsigned off)
{
    return g_img[(size_t)sector * BLK + off];
}

/* ============================================================
** Part 1: behaviour
** ============================================================ */

static void
test_fresh_update_is_not_read(void)
{
    UFSD_DISK d;
    UFSD_BCSTAT st;
    unsigned char frag[FRAG];

    fresh_volume();
    disk_buffered(&d, 4);
    memset(frag, 0xA5, sizeof(frag));
    CHECK(ufsd_bc_update(&d, 10, 0, frag, FRAG, 1) == UFSD_RC_OK,
          "fresh: update ok");
    ufsd_bc_stat(&d, &st);
    CHECK(g_reads == 0 && g_writes == 0, "fresh: nothing read, nothing written yet");
    CHECK(st.dirty == 1, "fresh: the record waits to be written");
    CHECK(ufsd_bc_flush(&d) == UFSD_RC_OK, "fresh: flush ok");
    CHECK(g_writes == 1 && sect_byte(10, 0) == 0xA5 && sect_byte(10, FRAG) == 0,
          "fresh: one write, the rest of the record is zeros");
    CHECK(ufsd_bc_flush(&d) == UFSD_RC_OK && g_writes == 1,
          "fresh: a second flush writes nothing");
    disk_done(&d);
}

static void
test_unchanged_record_is_not_written(void)
{
    UFSD_DISK d;
    UFSD_BCSTAT st;
    unsigned char rec[BLK];
    unsigned char same[16];
    unsigned i;

    fresh_volume();
    for (i = 0; i < BLK; i++) rec[i] = (unsigned char)(i * 7U);
    memcpy(g_img + (size_t)20 * BLK, rec, BLK);
    disk_buffered(&d, 2);

    memcpy(same, rec + 100, sizeof(same));
    CHECK(ufsd_bc_update(&d, 20, 100, same, sizeof(same), 0) == UFSD_RC_OK,
          "same: update ok");
    ufsd_bc_stat(&d, &st);
    CHECK(st.dirty == 0, "same: a change to the same bytes does not mark the record");
    /* push it out with two others: clean, so no write */
    CHECK(ufsd_bc_read(&d, 21, rec) == UFSD_RC_OK, "same: read 21");
    CHECK(ufsd_bc_read(&d, 22, rec) == UFSD_RC_OK, "same: read 22");
    CHECK(g_reads == 3, "same: three records read");
    CHECK(g_writes == 0, "same: the record was evicted without a write");
    ufsd_bc_stat(&d, &st);
    CHECK(st.evictions == 1, "same: one eviction");
    disk_done(&d);
}

static void
test_dirty_record_is_written_once_on_eviction(void)
{
    UFSD_DISK d;
    unsigned char x = 0x42;
    unsigned char rec[BLK];

    fresh_volume();
    disk_buffered(&d, 2);
    CHECK(ufsd_bc_update(&d, 30, 5, &x, 1, 0) == UFSD_RC_OK, "evict: update 30");
    CHECK(ufsd_bc_update(&d, 30, 6, &x, 1, 0) == UFSD_RC_OK, "evict: update 30 again");
    CHECK(g_reads == 1 && g_writes == 0, "evict: one read, no write yet");
    CHECK(ufsd_bc_read(&d, 31, rec) == UFSD_RC_OK, "evict: read 31");
    CHECK(ufsd_bc_read(&d, 32, rec) == UFSD_RC_OK, "evict: read 32 pushes 30 out");
    CHECK(g_writes == 1, "evict: record 30 written once for two changes");
    CHECK(sect_byte(30, 5) == 0x42 && sect_byte(30, 6) == 0x42,
          "evict: both changes are on disk");
    disk_done(&d);
}

static void
test_least_recently_used_goes_first(void)
{
    UFSD_DISK d;
    unsigned char rec[BLK];

    fresh_volume();
    disk_buffered(&d, 3);
    ufsd_bc_read(&d, 1, rec);
    ufsd_bc_read(&d, 2, rec);
    ufsd_bc_read(&d, 3, rec);
    ufsd_bc_read(&d, 1, rec);           /* 1 is the newest, 2 the oldest */
    CHECK(g_reads == 3, "lru: the second read of 1 is a hit");
    ufsd_bc_read(&d, 4, rec);           /* pushes 2 out */
    ufsd_bc_read(&d, 1, rec);
    ufsd_bc_read(&d, 3, rec);
    CHECK(g_reads == 4, "lru: 1 and 3 stayed");
    ufsd_bc_read(&d, 2, rec);
    CHECK(g_reads == 5, "lru: 2 was the one pushed out");
    disk_done(&d);
}

static void
test_bound_holds(void)
{
    UFSD_DISK d;
    UFSD_BCSTAT st;
    unsigned char rec[BLK];
    unsigned i;

    fresh_volume();
    disk_buffered(&d, 1000U);           /* more than the hard bound */
    ufsd_bc_stat(&d, &st);
    CHECK(st.nbuf == UFSD_BC_MAXBUF, "bound: 1000 is cut to UFSD_BC_MAXBUF");
    disk_done(&d);

    disk_buffered(&d, 0);
    ufsd_bc_stat(&d, &st);
    CHECK(st.nbuf == 1U, "bound: 0 is raised to 1");
    disk_done(&d);

    disk_buffered(&d, 4);
    for (i = 0; i < 100; i++) ufsd_bc_read(&d, i, rec);
    ufsd_bc_stat(&d, &st);
    CHECK(st.misses == 100 && st.evictions == 96,
          "bound: 100 distinct records through 4 buffers: 96 evictions");
    CHECK(ufsd_bc_size(9, BLK) - ufsd_bc_size(8, BLK)
              == (unsigned)sizeof(UFSD_BCSLOT) + BLK,
          "bound: one more buffer costs its record and its slot, nothing else");
    CHECK(ufsd_bc_size(1000, BLK) == ufsd_bc_size(UFSD_BC_MAXBUF, BLK),
          "bound: the size is cut at the bound too");
    disk_done(&d);
}

static void
test_whole_write_is_through_and_refreshes(void)
{
    UFSD_DISK d;
    unsigned char rec[BLK];
    unsigned char out[BLK];
    unsigned char x = 9;

    fresh_volume();
    disk_buffered(&d, 2);
    ufsd_bc_update(&d, 40, 0, &x, 1, 0);          /* record 40 dirty in storage */
    memset(rec, 0x77, BLK);
    CHECK(ufsd_bc_write(&d, 40, rec) == UFSD_RC_OK, "write: ok");
    CHECK(sect_byte(40, 0) == 0x77, "write: on disk at once");
    CHECK(ufsd_bc_read(&d, 40, out) == UFSD_RC_OK && out[0] == 0x77 && out[BLK - 1] == 0x77,
          "write: the copy in storage shows the new record");
    g_writes = 0;
    ufsd_bc_flush(&d);
    CHECK(g_writes == 0, "write: nothing left to flush");

    memset(rec, 0x11, BLK);
    CHECK(ufsd_bc_write(&d, 41, rec) == UFSD_RC_OK, "write: record not in storage");
    {
        UFSD_BCSTAT st;
        unsigned r0 = g_reads;
        ufsd_bc_stat(&d, &st);
        CHECK(st.misses == 1U, "write: a whole record does not take a buffer");
        (void)r0;
    }
    disk_done(&d);
}

static void
test_failed_write_keeps_the_record_marked(void)
{
    UFSD_DISK d;
    unsigned char x = 1;
    UFSD_BCSTAT st;

    fresh_volume();
    disk_buffered(&d, 2);
    ufsd_bc_update(&d, 50, 0, &x, 1, 0);
    g_fail_write = 1;
    CHECK(ufsd_bc_flush(&d) == UFSD_RC_IO, "failed: flush reports the error");
    ufsd_bc_stat(&d, &st);
    CHECK(st.dirty == 1, "failed: the record is still marked");
    g_fail_write = 0;
    CHECK(ufsd_bc_flush(&d) == UFSD_RC_OK && sect_byte(50, 0) == 1,
          "failed: the next flush writes it");
    disk_done(&d);
}

static void
test_update_checks(void)
{
    UFSD_DISK d;
    unsigned char b[8] = {0};

    fresh_volume();
    disk_buffered(&d, 2);
    CHECK(ufsd_bc_update(&d, 1, BLK - 4U, b, 8, 0) == UFSD_RC_IO,
          "checks: past the end of the record");
    CHECK(ufsd_bc_update(&d, NSECT, 0, b, 1, 0) == UFSD_RC_IO,
          "checks: a record that is not on the volume");
    CHECK(ufsd_bc_update(&d, 1, BLK, b, 0, 0) == UFSD_RC_OK,
          "checks: zero bytes at the end of the record are fine");
    d.flags |= UFSD_DISK_RDONLY;
    CHECK(ufsd_bc_update(&d, 1, 0, b, 1, 0) == UFSD_RC_IO,
          "checks: a read-only disk refuses");
    disk_done(&d);
}

static void
test_attach_detach(void)
{
    UFSD_STC  stc;
    UFSD_DISK a;
    UFSD_DISK b;
    UFSD_DISK c;
    unsigned char x = 3;

    fresh_volume();
    memset(&stc, 0, sizeof(stc));
    disk_init(&a);
    disk_init(&b);
    disk_init(&c);
    c.blksize = 2048;

    CHECK(ufsd_bc_attach(&stc, &a) == UFSD_RC_OK && a.bc != NULL && stc.bcache == a.bc,
          "attach: the first disk creates the buffer");
    CHECK(a.bc != NULL && a.bc->nbuf == UFSD_BC_DEFBUF,
          "attach: default bound when bc_max is 0");
    CHECK(ufsd_bc_attach(&stc, &b) == UFSD_RC_OK && b.bc == a.bc,
          "attach: the second disk shares it");
    CHECK(ufsd_bc_attach(&stc, &c) == UFSD_RC_NOSPACE && c.bc == NULL,
          "attach: a disk with another block size gets no buffer");

    ufsd_bc_update(&a, 70, 0, &x, 1, 0);
    ufsd_bc_update(&b, 70, 0, &x, 1, 0);        /* same sector, other disk */
    CHECK(a.bc != NULL && a.bc->nbuf >= 2U,
          "attach: two records of the same number can coexist");
    g_writes = 0;
    CHECK(ufsd_bc_detach(&stc, &a) == UFSD_RC_OK && g_writes == 1 && a.bc == NULL,
          "detach: writes what the disk had waiting, and only that");
    CHECK(stc.bcache != NULL, "detach: the buffer stays for the other disk");
    CHECK(ufsd_bc_detach(&stc, &b) == UFSD_RC_OK && g_writes == 2,
          "detach: the last disk writes its records");
    CHECK(stc.bcache == NULL, "detach: the last disk releases the buffer");
    CHECK(ufsd_bc_detach(&stc, &b) == UFSD_RC_OK, "detach: a disk without buffer is fine");

    stc.bc_max = 3;
    ufsd_bc_attach(&stc, &a);
    CHECK(a.bc != NULL && a.bc->nbuf == 3U, "attach: bc_max is the bound");
    ufsd_bc_detach(&stc, &a);
}

/* The group of disk a lies in record 100, that of disk b in record 200. */
static UFSD_DISK g_wa;
static UFSD_DISK g_wb;

static unsigned
wa_cgrec(UFSD_DISK *disk, unsigned cgx)
{
    return (disk == &g_wa ? 100U : 200U) + cgx;
}

/* Group 0 of d is changed and waits to be written. */
static void
dirty_group(UFSD_DISK *d)
{
    int   err = 0;
    void *cg = ufsd_cg_get(d, 0U, &err);

    CHECK(cg != NULL && ufsd_cg_put(d, cg, 1) == UFSD_RC_OK,
          "ahead: the group is changed");
}

static void
test_write_ahead(void)
{
    UFSD_STC      stc;
    UFSD_CGGEO    geo;
    unsigned char rec[BLK];
    unsigned char x = 7;

    fresh_volume();
    memset(&stc, 0, sizeof(stc));
    memset(&geo, 0, sizeof(geo));
    geo.ncg    = 1U;
    geo.cgsize = BLK;
    geo.rec    = wa_cgrec;
    disk_init(&g_wa);
    disk_init(&g_wb);
    stc.bc_max = 2;
    CHECK(ufsd_bc_attach(&stc, &g_wa) == UFSD_RC_OK
          && ufsd_bc_attach(&stc, &g_wb) == UFSD_RC_OK
          && ufsd_cg_attach(&stc, &g_wa, &geo) == UFSD_RC_OK
          && ufsd_cg_attach(&stc, &g_wb, &geo) == UFSD_RC_OK,
          "ahead: two disks, two buffers, a group cache");

    /* the group goes out before the record that is pushed out */
    dirty_group(&g_wa);
    ufsd_bc_update(&g_wa, 10, 0, &x, 1, 0);
    ufsd_bc_update(&g_wa, 11, 0, &x, 1, 0);
    CHECK(g_writes == 0, "ahead: nothing written yet");
    CHECK(ufsd_bc_read(&g_wa, 12, rec) == UFSD_RC_OK && g_writes == 2
          && g_wlog[0] == 100U && g_wlog[1] == 10U,
          "ahead: a push-out writes the group, then the record");
    CHECK(ufsd_bc_flush(&g_wa) == UFSD_RC_OK, "ahead: flush");

    /* a group that cannot be written holds the records of its disk: the
    ** other disk's record gives way, though it is the younger one */
    g_bad_sect = 100U;
    dirty_group(&g_wa);
    ufsd_bc_update(&g_wa, 20, 0, &x, 1, 0);
    ufsd_bc_update(&g_wb, 30, 0, &x, 1, 0);
    CHECK(ufsd_bc_read(&g_wb, 31, rec) == UFSD_RC_OK && sect_byte(30, 0) == 7
          && sect_byte(20, 0) == 0,
          "ahead: a held record is passed over");

    /* both slots held: past the buffer */
    ufsd_bc_update(&g_wa, 21, 0, &x, 1, 0);
    g_img[(size_t)40 * BLK] = 9;
    g_writes = 0;
    CHECK(ufsd_bc_read(&g_wa, 40, rec) == UFSD_RC_OK && rec[0] == 9
          && g_writes == 0, "ahead: every slot held, a read goes past");
    CHECK(ufsd_bc_update(&g_wa, 22, 0, &x, 1, 0) == UFSD_RC_IO
          && g_writes == 0 && g_wa.no_clean_mark == 1U,
          "ahead: a change on the held disk fails");
    CHECK(ufsd_bc_update(&g_wb, 32, 0, &x, 1, 0) == UFSD_RC_OK
          && sect_byte(32, 0) == 7 && g_wb.no_clean_mark == 0U,
          "ahead: a change on the other disk is written past the buffer");
    CHECK(ufsd_bc_update(&g_wa, 20, 1, &x, 1, 0) == UFSD_RC_OK
          && sect_byte(20, 1) == 0,
          "ahead: a held record can still be changed in the buffer");

    /* detach: the held records are dropped, not written */
    g_writes = 0;
    CHECK(ufsd_bc_detach(&stc, &g_wa) == UFSD_RC_IO && g_writes == 0
          && sect_byte(20, 0) == 0 && sect_byte(21, 0) == 0,
          "ahead: detach drops what waits for the group");
    CHECK(ufsd_bc_detach(&stc, &g_wb) == UFSD_RC_OK, "ahead: the other detaches");
    g_bad_sect = 0U;
    (void)ufsd_cg_detach(&stc, &g_wa);
    (void)ufsd_cg_detach(&stc, &g_wb);
}

/* A seeded random run against a model: records are read, changed in parts,
** written whole, flushed.  Read back through the buffer, a record must
** always show what the model says; after a flush the volume must equal the
** model. */
#define RN  24U                         /* records in play, bound is 5     */
static unsigned char g_model[RN][BLK];

static void
test_random_against_model(void)
{
    UFSD_DISK d;
    unsigned char rec[BLK];
    unsigned char val[FRAG];
    unsigned i;
    unsigned r;
    unsigned off;
    unsigned len;
    unsigned bad = 0;

    fresh_volume();
    memset(g_model, 0, sizeof(g_model));
    disk_buffered(&d, 5);

    for (i = 0; i < 30000U; i++) {
        unsigned op = rnd() % 10U;

        r = rnd() % RN;
        if (op < 5) {
            off = rnd() % BLK;
            len = 1U + rnd() % FRAG;
            if (len > BLK - off) len = BLK - off;
            memset(val, (int)(rnd() & 0xFFU), len);
            if (ufsd_bc_update(&d, 100 + r, off, val, len, 0) != UFSD_RC_OK) bad++;
            memcpy(g_model[r] + off, val, len);
        } else if (op < 8) {
            if (ufsd_bc_read(&d, 100 + r, rec) != UFSD_RC_OK) bad++;
            else if (memcmp(rec, g_model[r], BLK) != 0) bad++;
        } else if (op == 8) {
            memset(rec, (int)(rnd() & 0xFFU), BLK);
            if (ufsd_bc_write(&d, 100 + r, rec) != UFSD_RC_OK) bad++;
            memcpy(g_model[r], rec, BLK);
        } else {
            if (ufsd_bc_flush(&d) != UFSD_RC_OK) bad++;
        }
    }
    CHECK(bad == 0, "random: 30000 operations, every read showed the model");
    CHECK(ufsd_bc_flush(&d) == UFSD_RC_OK, "random: final flush ok");
    bad = 0;
    for (r = 0; r < RN; r++)
        if (memcmp(g_img + (size_t)(100 + r) * BLK, g_model[r], BLK) != 0) bad++;
    CHECK(bad == 0, "random: after the flush the volume equals the model");
    disk_done(&d);
}

/* ============================================================
** Part 2: the measurement
** ============================================================ */

#define N_OPS     10000U

typedef struct {
    unsigned reads;
    unsigned writes;
} COUNT;

static void
upd(UFSD_DISK *d, unsigned sector, unsigned off, const void *p, unsigned len,
    int fresh)
{
    if (ufsd_bc_update(d, sector, off, p, len, fresh) != UFSD_RC_OK) g_ioerr++;
}

static COUNT
count_since(unsigned r0, unsigned w0)
{
    COUNT c;
    c.reads = g_reads - r0;
    c.writes = g_writes - w0;
    return c;
}

/* policy: flush after every request (what the storage layer's sync does
** today on format 1), after every 16, or only at the end. */
static COUNT
run_append(UFSD_DISK *d, unsigned flush_every)
{
    unsigned char frag[FRAG];
    unsigned i;
    unsigned r0 = g_reads;
    unsigned w0 = g_writes;

    for (i = 0; i < N_OPS; i++) {
        memset(frag, (int)(i & 0xFFU), FRAG);
        upd(d, 1000U + i / 4U, (i % 4U) * FRAG, frag, FRAG,
                       (i % 4U) == 0U);
        if (flush_every && ((i + 1U) % flush_every) == 0U) ufsd_bc_flush(d);
    }
    ufsd_bc_flush(d);
    return count_since(r0, w0);
}

/* 10,000 updates of one fragment in a file of ws records, at random places. */
static COUNT
run_inplace(UFSD_DISK *d, unsigned ws, unsigned flush_every)
{
    unsigned char frag[FRAG];
    unsigned i;
    unsigned r0 = g_reads;
    unsigned w0 = g_writes;

    if (ws == 0U) return count_since(r0, w0);
    /* the file exists on disk first */
    for (i = 0; i < ws; i++)
        memset(g_img + (size_t)(2000U + i) * BLK, (int)(i + 1U), BLK);
    r0 = g_reads;
    w0 = g_writes;
    for (i = 0; i < N_OPS; i++) {
        unsigned rec = rnd() % ws;
        unsigned fr  = rnd() % 4U;

        memset(frag, (int)(i & 0xFFU) ^ 0x5A, FRAG);
        frag[0] = (unsigned char)(i >> 8);
        frag[1] = (unsigned char)i;
        upd(d, 2000U + rec, fr * FRAG, frag, FRAG, 0);
        if (flush_every && ((i + 1U) % flush_every) == 0U) ufsd_bc_flush(d);
    }
    ufsd_bc_flush(d);
    return count_since(r0, w0);
}

/* nfiles files appended in turn, one 1 KB fragment each time, 10,000 in all. */
static COUNT
run_interleaved(UFSD_DISK *d, unsigned nfiles, unsigned flush_every)
{
    unsigned char frag[FRAG];
    unsigned pos[64];
    unsigned i;
    unsigned r0 = g_reads;
    unsigned w0 = g_writes;

    if (nfiles == 0U || nfiles > 64U) return count_since(r0, w0);
    memset(pos, 0, sizeof(pos));
    for (i = 0; i < N_OPS; i++) {
        unsigned f = i % nfiles;
        unsigned n = pos[f]++;

        memset(frag, (int)(i & 0xFFU), FRAG);
        upd(d, 1000U + f * (N_OPS / 4U / nfiles + 1U) + n / 4U, (n % 4U) * FRAG,
            frag, FRAG, (n % 4U) == 0U);
        if (flush_every && ((i + 1U) % flush_every) == 0U) ufsd_bc_flush(d);
    }
    ufsd_bc_flush(d);
    return count_since(r0, w0);
}

static void
row(const char *what, COUNT off, COUNT on)
{
    printf("  %-44s %6u %6u   %6u %6u\n", what, off.reads, off.writes,
           on.reads, on.writes);
}

static void
test_measurement(void)
{
    UFSD_DISK d0;
    UFSD_DISK d1;
    COUNT off;
    COUNT on;
    g_ioerr = 0;

    printf("\nrecords moved per %u requests, 4096-byte records, 1024-byte fragments\n",
           N_OPS);
    printf("  %-44s %13s   %13s\n", "", "no buffer", "8 buffers");
    printf("  %-44s %6s %6s   %6s %6s\n", "", "reads", "writes", "reads", "writes");

    /* Appends */
    fresh_volume(); disk_init(&d0); off = run_append(&d0, 1);
    fresh_volume(); disk_buffered(&d1, 8); on = run_append(&d1, 1);
    row("append, flush after every request", off, on);
    CHECK(off.reads == 7500U && off.writes == 10000U, "append: without buffer 7500 reads, 10000 writes");
    CHECK(on.reads == 0U && on.writes == 10000U, "append: with buffer, flushed each time: no reads, 10000 writes");
    disk_done(&d1);

    fresh_volume(); disk_buffered(&d1, 8); on = run_append(&d1, 16);
    row("append, flush every 16 requests", off, on);
    CHECK(on.reads == 0U && on.writes <= 10000U / 4U + 10000U / 16U,
          "append: flushed every 16: far fewer writes");
    disk_done(&d1);

    fresh_volume(); disk_buffered(&d1, 8); on = run_append(&d1, 0);
    row("append, flush at the end", off, on);
    CHECK(on.reads == 0U && on.writes == 2500U, "append: flushed at the end: 2500 writes, one per record");
    disk_done(&d1);

    /* In place */
    fresh_volume(); disk_init(&d0); off = run_inplace(&d0, 4, 1);
    fresh_volume(); disk_buffered(&d1, 8); on = run_inplace(&d1, 4, 1);
    row("in place, 4 records, flush every request", off, on);
    CHECK(off.reads == N_OPS && off.writes == N_OPS, "in place: without buffer one read and one write each");
    CHECK(on.reads == 4U && on.writes == N_OPS, "in place: with buffer 4 reads (cold), one write each");
    disk_done(&d1);

    fresh_volume(); disk_buffered(&d1, 8); on = run_inplace(&d1, 4, 0);
    row("in place, 4 records, flush at the end", off, on);
    CHECK(on.reads == 4U && on.writes == 4U, "in place: flushed at the end: 4 reads, 4 writes");
    disk_done(&d1);

    fresh_volume(); disk_init(&d0); off = run_inplace(&d0, 64, 1);
    fresh_volume(); disk_buffered(&d1, 8); on = run_inplace(&d1, 64, 1);
    row("in place, 64 records at random, flush each", off, on);
    disk_done(&d1);

    fresh_volume(); disk_buffered(&d1, 8); on = run_inplace(&d1, 64, 0);
    row("in place, 64 records at random, flush end", off, on);
    CHECK(on.reads > N_OPS / 2U, "in place: a working set of 8 times the buffer mostly misses");
    disk_done(&d1);

    fresh_volume(); disk_buffered(&d1, 64); on = run_inplace(&d1, 64, 0);
    row("in place, 64 records, 64 buffers, end", off, on);
    CHECK(on.reads == 64U, "in place: when the working set fits, one read per record");
    disk_done(&d1);

    /* How many buffers does a number of files writing at once need? */
    printf("\nrecords moved by %u appends by n files in turn, flush at the end (2500 writes at best)\n",
           N_OPS);
    printf("  %-8s %11s %11s %11s %11s %11s   reads/writes, buffers across\n",
           "files", "1", "2", "4", "8", "16");
    {
        static const unsigned nf[] = { 1, 2, 4, 8, 16, 32 };
        static const unsigned nb[] = { 1, 2, 4, 8, 16 };
        unsigned a;
        unsigned b;

        for (a = 0; a < 6; a++) {
            printf("  %-8u", nf[a]);
            for (b = 0; b < 5; b++) {
                fresh_volume(); disk_buffered(&d1, nb[b]);
                on = run_interleaved(&d1, nf[a], 0);
                printf(" %5u/%-5u", on.reads, on.writes);
                disk_done(&d1);
            }
            printf("\n");
        }
    }
    printf("\n");
    CHECK(g_ioerr == 0, "measurement: no request failed");
}

int
main(void)
{
    g_img = (unsigned char *)malloc((size_t)NSECT * BLK);
    if (!g_img) return 12;

    test_fresh_update_is_not_read();
    test_unchanged_record_is_not_written();
    test_dirty_record_is_written_once_on_eviction();
    test_least_recently_used_goes_first();
    test_bound_holds();
    test_whole_write_is_through_and_refreshes();
    test_failed_write_keeps_the_record_marked();
    test_update_checks();
    test_attach_detach();
    test_write_ahead();
    test_random_against_model();
    test_measurement();

    free(g_img);
    return mbt_test_summary("TSTUFSBC");
}
