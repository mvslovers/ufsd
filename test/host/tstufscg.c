/* TSTUFSCG.C - the cylinder group cache and the indirect buffer (#254)
**
** Host-only.  Links the real src/ufsd#cgc.c.  ufsd_blk_read / ufsd_blk_write
** are stand-ins over one RAM volume per mounted disk (UFSD_DISK.dcb points at
** it) that count the records they move and can be told to fail; the group
** locator of a volume is the test's own (group g is record 1 + g).
**
** What it checks is the contract of internals/plan-2.0.md, "The group cache":
** the figures of the storage table; attach and detach; one group held at a
** time (BUSY); a hit, a miss and the least recently used order; a dirty
** victim goes to its owner, not to the caller's volume; a failing owner does
** not stop another mount's request, also with one buffer; detach of one mount
** leaves the groups of the others alone; the indirect buffer is one buffer,
** inside the allocation, untouched by group traffic; and, the case the shared
** cache is for, 64 mounts on 1 and on 8 buffers, each reading, changing and
** writing back groups, with every volume correct afterwards (a seeded random
** run against a model).
**
** The fixtures are file statics: this is a test, not an AC(1) module.
*/

#include <mbtcheck.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ufsd.h"
#include "ufsdtst.h"

#define NGRP      4U                /* groups per volume                    */
#define VOLREC    (1U + NGRP)       /* record 0 is not a group              */
#define MAXVOL    80U               /* a few more than UFSD_CG_MAXDISK      */

typedef struct vol {
    unsigned char *img;             /* VOLREC records                       */
    unsigned       reads;
    unsigned       writes;
    int            fail_read;
    int            fail_write;
    unsigned       id;
} VOL;

static VOL g_vol[MAXVOL];

int
ufsd_blk_read(UFSD_DISK *disk, unsigned sector, void *buf)
{
    VOL *v = (VOL *)disk->dcb;

    if (sector >= VOLREC || v->fail_read) return UFSD_RC_IO;
    memcpy(buf, v->img + (size_t)sector * UFSD_CG_SLOT, UFSD_CG_SLOT);
    v->reads++;
    return UFSD_RC_OK;
}

int
ufsd_blk_write(UFSD_DISK *disk, unsigned sector, void *buf)
{
    VOL *v = (VOL *)disk->dcb;

    if (sector >= VOLREC || v->fail_write) return UFSD_RC_IO;
    memcpy(v->img + (size_t)sector * UFSD_CG_SLOT, buf, UFSD_CG_SLOT);
    v->writes++;
    return UFSD_RC_OK;
}

/* The mount's group locator: group g is record 1 + g; group 3 of every
** volume is "not on a record of its own" when g_norec is set. */
static int g_norec;

static unsigned
vol_rec(UFSD_DISK *disk, unsigned cgx)
{
    (void)disk;
    if (g_norec && cgx == 3U) return UFSD_CG_NOREC;
    return 1U + cgx;
}

/* ---- the content of a group: a counter and a pattern that follows it ---- */

static void
grp_fill(unsigned char *p, unsigned vol, unsigned cgx, unsigned counter)
{
    unsigned i;

    p[0] = 'C'; p[1] = 'G';
    p[2] = (unsigned char)vol;
    p[3] = (unsigned char)cgx;
    p[4] = (unsigned char)(counter >> 24); p[5] = (unsigned char)(counter >> 16);
    p[6] = (unsigned char)(counter >> 8);  p[7] = (unsigned char)counter;
    for (i = 8; i < UFSD_CG_SLOT; i++)
        p[i] = (unsigned char)(vol * 31U + cgx * 17U + counter * 7U + i);
}

static unsigned
grp_counter(const unsigned char *p)
{
    return ((unsigned)p[4] << 24) | ((unsigned)p[5] << 16)
         | ((unsigned)p[6] << 8) | (unsigned)p[7];
}

static int
grp_ok(const unsigned char *p, unsigned vol, unsigned cgx, unsigned counter)
{
    unsigned char want[UFSD_CG_SLOT];

    if (!p) return 0;
    grp_fill(want, vol, cgx, counter);
    return memcmp(p, want, UFSD_CG_SLOT) == 0;
}

static unsigned char *
vol_group(unsigned vol, unsigned cgx)
{
    return g_vol[vol].img + (size_t)(1U + cgx) * UFSD_CG_SLOT;
}

static void
vols_fresh(unsigned nvol)
{
    unsigned v, g;

    for (v = 0; v < nvol; v++) {
        g_vol[v].reads      = 0;
        g_vol[v].writes     = 0;
        g_vol[v].fail_read  = 0;
        g_vol[v].fail_write = 0;
        g_vol[v].id = v;
        memset(g_vol[v].img, 0, (size_t)VOLREC * UFSD_CG_SLOT);
        for (g = 0; g < NGRP; g++) grp_fill(vol_group(v, g), v, g, 0U);
    }
    g_norec = 0;
}

static unsigned
all_reads(unsigned nvol)
{
    unsigned v, n = 0;

    for (v = 0; v < nvol; v++) n += g_vol[v].reads;
    return n;
}

/* ---- disks and the STC the cache hangs from ---- */

static UFSD_STC  g_stc;
static UFSD_DISK g_disk[MAXVOL];

static void
stc_init(unsigned cgbuf)
{
    memset(&g_stc, 0, sizeof(g_stc));
    g_stc.cg_max = cgbuf;
}

static void
disk_init(unsigned v)
{
    memset(&g_disk[v], 0, sizeof(g_disk[v]));
    g_disk[v].blksize = (unsigned short)UFSD_CG_SLOT;
    g_disk[v].dcb     = &g_vol[v];
}

static UFSD_CGGEO
geo(void)
{
    UFSD_CGGEO g;

    g.ncg    = NGRP;
    g.cgsize = 3072U;
    g.rec    = vol_rec;
    return g;
}

static int
attach(unsigned v)
{
    UFSD_CGGEO g = geo();

    disk_init(v);
    return ufsd_cg_attach(&g_stc, &g_disk[v], &g);
}

static void
detach_all(unsigned nvol)
{
    unsigned v;

    for (v = 0; v < nvol; v++) ufsd_cg_detach(&g_stc, &g_disk[v]);
}

/* Read group cgx of volume v, check it holds counter, release it. */
static int
touch(unsigned v, unsigned cgx, unsigned counter, int modify)
{
    int            err;
    unsigned char *p = (unsigned char *)ufsd_cg_get(&g_disk[v], cgx, &err);
    int            ok;

    if (!p) return 0;
    ok = grp_ok(p, v, cgx, counter);
    if (modify) grp_fill(p, v, cgx, counter + 1U);
    return ufsd_cg_put(&g_disk[v], p, modify) == UFSD_RC_OK && ok;
}

/* ============================================================
** Storage: the figures of the plan
** ============================================================ */
static unsigned
pages(unsigned asked)                /* libc370 malloc: (n + 8) in pages     */
{
    return ((asked + 8U + 4095U) / 4096U) * 4096U;
}

static void
test_storage(void)
{
    UFSD_STC       stc;
    UFSD_DISK      d;
    UFSD_CGGEO     g = geo();
    unsigned char *ib, *grp[UFSD_CG_MAXBUF];
    unsigned       n, i;

    /* The byte figures of the plan are cc370's (4-byte pointers): tools/
    ** mem-budget.py measures them there.  Here they are checked where the
    ** pointers are that size, and the shape of the formula everywhere. */
    CHECK(ufsd_cg_size(8U) - ufsd_cg_size(1U)
          == 7U * ((unsigned)sizeof(UFSD_CGSLOT) + UFSD_CG_SLOT),
          "each buffer adds its slot and 4,096 bytes");
    if (sizeof(void *) == 4U) {
        CHECK(sizeof(UFSD_CGSLOT) == 16U, "slot is 16 bytes");
        CHECK(sizeof(UFSD_CGDISK) == 16U, "mount entry is 16 bytes");
        CHECK(sizeof(UFSD_CGCACHE) - sizeof(UFSD_CGSLOT)
              - UFSD_CG_MAXDISK * sizeof(UFSD_CGDISK) == 48U,
              "header is 48 bytes");
        CHECK(ufsd_cg_size(8U) == 38072U, "n = 8 asks for 38,072");
        CHECK(pages(ufsd_cg_size(8U)) == 40960U, "n = 8 takes 40,960 (10 pages)");
        CHECK(ufsd_cg_size(1U) == 9288U && pages(ufsd_cg_size(1U)) == 12288U,
              "n = 1 asks for 9,288, takes 12,288");
        CHECK(ufsd_cg_size(64U) == 268344U && pages(ufsd_cg_size(64U)) == 270336U,
              "n = 64 asks for 268,344, takes 270,336");
    }
    CHECK(ufsd_cg_size(0U) == ufsd_cg_size(1U), "n = 0 is taken as 1");
    CHECK(ufsd_cg_size(200U) == ufsd_cg_size(64U), "n above 64 is cut to 64");

    /* Every buffer and the indirect buffer lie inside what the allocation
    ** asks for, one after the other, doubleword aligned. */
    for (n = 1; n <= UFSD_CG_MAXBUF; n = (n < 8U) ? n + 1U : n * 2U) {
        memset(&stc, 0, sizeof(stc));
        stc.cg_max = n;
        memset(&d, 0, sizeof(d));
        d.blksize = (unsigned short)UFSD_CG_SLOT;
        d.dcb = &g_vol[0];
        vols_fresh(1);
        CHECK(ufsd_cg_attach(&stc, &d, &g) == UFSD_RC_OK, "storage: attach");
        ib = (unsigned char *)ufsd_cg_ibuf(&stc);
        CHECK(ib != NULL, "storage: ibuf is there");
        CHECK(ib == (unsigned char *)ufsd_cg_dibuf(&d),
              "storage: the test's ibuf is the product's dibuf");
        CHECK(((size_t)ib & 7U) == 0U, "storage: ibuf is doubleword aligned");
        CHECK(ib + UFSD_CG_SLOT <= (unsigned char *)stc.cgcache + ufsd_cg_size(n),
              "storage: ibuf ends inside the allocation");
        for (i = 0; i < NGRP && i < n; i++) {
            int err;

            grp[i] = (unsigned char *)ufsd_cg_get(&d, i, &err);
            CHECK(grp[i] != NULL, "storage: get");
            CHECK(((size_t)grp[i] & 7U) == 0U, "storage: group doubleword aligned");
            CHECK(grp[i] == grp[0] + (size_t)i * UFSD_CG_SLOT,
                  "storage: groups follow one another");
            ufsd_cg_put(&d, grp[i], 0);
        }
        CHECK(grp[0] + (size_t)n * UFSD_CG_SLOT == ib,
              "storage: the indirect buffer follows the last group buffer");
        ufsd_cg_detach(&stc, &d);
        CHECK(stc.cgcache == NULL, "storage: the last detach frees the cache");
    }
}

/* ============================================================
** Attach, detach, and what a format 1 site pays
** ============================================================ */
static void
test_attach_detach(void)
{
    UFSD_CGGEO g = geo();
    UFSD_CGSTAT st;
    unsigned    v;

    stc_init(0U);
    vols_fresh(UFSD_CG_MAXDISK + 2U);

    /* nothing attached: nothing allocated, every call is harmless */
    disk_init(0);
    CHECK(g_stc.cgcache == NULL && g_disk[0].cg == NULL, "no cache before a mount");
    CHECK(ufsd_cg_ibuf(&g_stc) == NULL, "no ibuf without a cache");
    ufsd_cg_stat(&g_stc, &st);
    CHECK(st.nbuf == 0 && st.hits == 0 && st.dirty == 0, "stat of nothing is zero");
    CHECK(ufsd_cg_flush(&g_disk[0]) == UFSD_RC_OK, "flush of a format 1 disk is ok");
    CHECK(ufsd_cg_detach(&g_stc, &g_disk[0]) == UFSD_RC_OK, "detach of a format 1 disk is ok");
    CHECK(ufsd_cg_release(&g_stc) == 0, "release of nothing is 0");
    {
        int err = 0;

        CHECK(ufsd_cg_get(&g_disk[0], 0U, &err) == NULL && err == UFSD_RC_INVALID,
              "get on a disk without the cache is INVALID");
        CHECK(ufsd_cg_put(&g_disk[0], NULL, 0) == UFSD_RC_INVALID, "put without a hold is INVALID");
    }

    /* the default */
    CHECK(attach(0) == UFSD_RC_OK, "attach creates the cache");
    ufsd_cg_stat(&g_stc, &st);
    CHECK(st.nbuf == UFSD_CG_DEFBUF, "no CGBUF: 8 buffers");
    {
        UFSD_CGGEO g2 = geo();

        CHECK(ufsd_cg_attach(&g_stc, &g_disk[0], &g2) == UFSD_RC_INVALID,
              "a disk attached twice is INVALID");
    }
    CHECK(ufsd_cg_detach(&g_stc, &g_disk[0]) == UFSD_RC_OK, "detach ok");
    CHECK(g_stc.cgcache == NULL && g_disk[0].cg == NULL, "the last detach gives the storage back");

    /* the bound */
    stc_init(200U);
    CHECK(attach(0) == UFSD_RC_OK, "attach with CGBUF 200");
    ufsd_cg_stat(&g_stc, &st);
    CHECK(st.nbuf == UFSD_CG_MAXBUF, "CGBUF above 64 is cut to 64");
    ufsd_cg_detach(&g_stc, &g_disk[0]);
    stc_init(1U);
    CHECK(attach(0) == UFSD_RC_OK, "attach with CGBUF 1");
    ufsd_cg_stat(&g_stc, &st);
    CHECK(st.nbuf == 1U, "CGBUF 1: one buffer");

    /* what does not fit */
    disk_init(1);
    g_disk[1].blksize = 2048U;
    CHECK(ufsd_cg_attach(&g_stc, &g_disk[1], &g) == UFSD_RC_NOSPACE
          && g_disk[1].cg == NULL, "a block size other than 4096 is refused");
    disk_init(1);
    g.cgsize = UFSD_CG_SLOT + 1U;
    CHECK(ufsd_cg_attach(&g_stc, &g_disk[1], &g) == UFSD_RC_NOSPACE
          && g_disk[1].cg == NULL, "a group block above 4096 is refused");
    g.cgsize = UFSD_CG_SLOT;
    CHECK(ufsd_cg_attach(&g_stc, &g_disk[1], &g) == UFSD_RC_OK, "a group block of exactly 4096 fits");
    ufsd_cg_detach(&g_stc, &g_disk[1]);
    g = geo();
    g.ncg = 0;
    disk_init(1);
    CHECK(ufsd_cg_attach(&g_stc, &g_disk[1], &g) == UFSD_RC_INVALID, "no groups is INVALID");
    g = geo(); g.rec = NULL;
    CHECK(ufsd_cg_attach(&g_stc, &g_disk[1], &g) == UFSD_RC_INVALID, "no locator is INVALID");
    g = geo(); g.cgsize = 0;
    CHECK(ufsd_cg_attach(&g_stc, &g_disk[1], &g) == UFSD_RC_INVALID, "no group size is INVALID");
    CHECK(g_stc.cgcache != NULL, "a refused attach does not touch the cache of the others");
    detach_all(2);
    CHECK(g_stc.cgcache == NULL, "everything detached: no cache");

    /* a refused first attach leaves nothing allocated */
    stc_init(0U);
    disk_init(1);
    g_disk[1].blksize = 1024U;
    g = geo();
    CHECK(ufsd_cg_attach(&g_stc, &g_disk[1], &g) == UFSD_RC_NOSPACE, "refused");
    CHECK(g_stc.cgcache == NULL, "a refused first attach allocates nothing");

    /* the table of mounts: 64, then NOSPACE, and the cache survives */
    stc_init(2U);
    for (v = 0; v < UFSD_CG_MAXDISK; v++)
        CHECK(attach(v) == UFSD_RC_OK, "mount up to the table size");
    CHECK(attach(UFSD_CG_MAXDISK) == UFSD_RC_NOSPACE, "the 65th mount is NOSPACE");
    CHECK(g_disk[UFSD_CG_MAXDISK].cg == NULL && g_stc.cgcache != NULL,
          "a full table leaves the others alone");
    CHECK(ufsd_cg_detach(&g_stc, &g_disk[5]) == UFSD_RC_OK, "detach one");
    CHECK(attach(UFSD_CG_MAXDISK) == UFSD_RC_OK, "its entry is free again");
    detach_all(UFSD_CG_MAXDISK + 1U);
    CHECK(g_stc.cgcache == NULL, "all of them gone: no cache");
}

/* ============================================================
** get, put, hold
** ============================================================ */
static void
test_get_put(void)
{
    unsigned char *p, *q;
    int            err;
    UFSD_CGSTAT    st;

    stc_init(4U);
    vols_fresh(2);
    attach(0);
    attach(1);

    p = (unsigned char *)ufsd_cg_get(&g_disk[0], 2U, &err);
    CHECK(p && err == UFSD_RC_OK, "get reads a group");
    CHECK(grp_ok(p, 0U, 2U, 0U), "it holds what the volume holds");
    CHECK(g_vol[0].reads == 1, "one record read");
    CHECK(ufsd_cg_get(&g_disk[0], 1U, &err) == NULL && err == UFSD_RC_BUSY,
          "a second get while one is held: BUSY");
    CHECK(ufsd_cg_get(&g_disk[1], 1U, &err) == NULL && err == UFSD_RC_BUSY,
          "BUSY also for another mount");
    CHECK(ufsd_cg_get(&g_disk[0], 2U, &err) == NULL && err == UFSD_RC_BUSY,
          "BUSY also for the group in hand");
    CHECK(g_vol[0].reads == 1 && g_vol[1].reads == 0, "BUSY reads nothing");
    CHECK(ufsd_cg_put(&g_disk[1], p, 0) == UFSD_RC_INVALID,
          "put by another mount is INVALID");
    CHECK(ufsd_cg_put(&g_disk[0], p + 8, 0) == UFSD_RC_INVALID,
          "put of a pointer that is not the group is INVALID");
    ufsd_cg_stat(&g_stc, &st);
    CHECK(st.held == 1, "stat: held");
    CHECK(ufsd_cg_put(&g_disk[0], p, 0) == UFSD_RC_OK, "put ok");
    CHECK(ufsd_cg_put(&g_disk[0], p, 0) == UFSD_RC_INVALID, "a second put is INVALID");
    ufsd_cg_stat(&g_stc, &st);
    CHECK(st.held == 0 && st.dirty == 0, "stat: released, clean");

    /* a hit is not read again and is the same buffer */
    q = (unsigned char *)ufsd_cg_get(&g_disk[0], 2U, &err);
    CHECK(q == p && g_vol[0].reads == 1, "a hit: same buffer, no read");
    ufsd_cg_put(&g_disk[0], q, 0);
    ufsd_cg_stat(&g_stc, &st);
    CHECK(st.hits == 1 && st.misses == 1 && st.reads == 1, "stat: 1 hit, 1 miss, 1 read");

    /* the same group number on another volume is another group */
    q = (unsigned char *)ufsd_cg_get(&g_disk[1], 2U, &err);
    CHECK(q && q != p && grp_ok(q, 1U, 2U, 0U), "group 2 of mount 1 is not group 2 of mount 0");
    ufsd_cg_put(&g_disk[1], q, 0);

    /* checks on the request */
    CHECK(ufsd_cg_get(&g_disk[0], NGRP, &err) == NULL && err == UFSD_RC_INVALID,
          "a group number beyond the volume is INVALID");
    CHECK(ufsd_cg_get(&g_disk[0], 0xFFFFFFFFU, NULL) == NULL, "err may be NULL");
    g_norec = 1;
    CHECK(ufsd_cg_get(&g_disk[0], 3U, &err) == NULL && err == UFSD_RC_IO,
          "a group with no record of its own is IO");
    g_norec = 0;
    g_vol[0].fail_read = 1;
    CHECK(ufsd_cg_get(&g_disk[0], 3U, &err) == NULL && err == UFSD_RC_IO,
          "a failed read is IO");
    g_vol[0].fail_read = 0;
    CHECK(ufsd_cg_get(&g_disk[0], 3U, &err) != NULL && err == UFSD_RC_OK,
          "and holds nothing: the next get works");
    CHECK(ufsd_cg_release(&g_stc) == 1, "release frees what is still held");
    ufsd_cg_flush(&g_disk[0]);          /* released groups are marked dirty */
    g_vol[0].writes = 0;

    /* modified marks the slot, a read-only disk refuses */
    p = (unsigned char *)ufsd_cg_get(&g_disk[0], 0U, &err);
    grp_fill(p, 0U, 0U, 5U);
    CHECK(ufsd_cg_put(&g_disk[0], p, 1) == UFSD_RC_OK, "put modified");
    ufsd_cg_stat(&g_stc, &st);
    CHECK(st.dirty == 1, "stat: one dirty");
    CHECK(g_vol[0].writes == 0, "nothing is written by put");
    CHECK(ufsd_cg_flush(&g_disk[0]) == UFSD_RC_OK && g_vol[0].writes == 1, "flush writes it");
    CHECK(grp_ok(vol_group(0, 0), 0U, 0U, 5U), "the volume has the new group");
    CHECK(ufsd_cg_flush(&g_disk[0]) == UFSD_RC_OK && g_vol[0].writes == 1,
          "a second flush writes nothing");

    g_disk[1].flags |= UFSD_DISK_RDONLY;
    p = (unsigned char *)ufsd_cg_get(&g_disk[1], 0U, &err);
    CHECK(p != NULL, "a read-only disk can read");
    CHECK(ufsd_cg_put(&g_disk[1], p, 1) == UFSD_RC_IO, "modified on a read-only disk: IO");
    ufsd_cg_stat(&g_stc, &st);
    CHECK(st.dirty == 0 && st.held == 0, "the slot stays clean and the hold is gone");
    detach_all(2);
}

/* ============================================================
** The least recently used group goes first
** ============================================================ */
static void
test_lru(void)
{
    UFSD_CGSTAT st;
    unsigned    r;

    stc_init(3U);
    vols_fresh(1);
    attach(0);

    /* 0 1 2 fill the cache; 0 is used again, so 1 is the oldest */
    touch(0, 0, 0, 0); touch(0, 1, 0, 0); touch(0, 2, 0, 0); touch(0, 0, 0, 0);
    CHECK(g_vol[0].reads == 3, "three misses");
    touch(0, 3, 0, 0);                          /* evicts 1 */
    CHECK(g_vol[0].reads == 4, "group 3: a miss");
    touch(0, 0, 0, 0); touch(0, 2, 0, 0); touch(0, 3, 0, 0);
    CHECK(g_vol[0].reads == 4, "0, 2 and 3 are still there");
    r = g_vol[0].reads;
    touch(0, 1, 0, 0);                          /* evicts 0, the oldest now */
    CHECK(g_vol[0].reads == r + 1, "1 was pushed out and is read again");
    r = g_vol[0].reads;
    touch(0, 2, 0, 0); touch(0, 3, 0, 0); touch(0, 1, 0, 0);
    CHECK(g_vol[0].reads == r, "2, 3 and 1 are there");
    touch(0, 0, 0, 0);
    CHECK(g_vol[0].reads == r + 1, "0 was the one pushed out");
    ufsd_cg_stat(&g_stc, &st);
    CHECK(st.evictions == 3 && st.writes == 0, "3 evictions, no write: nothing was dirty");

    detach_all(1);

    /* a counter that wraps does not turn the order around: 0, 1, 2 are used
    ** at ticks 0xFFFFFFFE, 0xFFFFFFFF and 0, so 0 is the oldest */
    stc_init(3U);
    vols_fresh(1);
    attach(0);
    g_stc.cgcache->tick = 0xFFFFFFFDU;
    touch(0, 0, 0, 0); touch(0, 1, 0, 0); touch(0, 2, 0, 0);
    r = g_vol[0].reads;
    touch(0, 3, 0, 0);                          /* evicts 0 */
    touch(0, 1, 0, 0); touch(0, 2, 0, 0);
    CHECK(g_vol[0].reads == r + 1, "after the wrap 1 and 2 were kept");
    touch(0, 0, 0, 0);
    CHECK(g_vol[0].reads == r + 2, "and 0, the oldest, was the one that went");
    detach_all(1);
}

/* ============================================================
** A dirty victim goes to its owner
** ============================================================ */
static void
test_dirty_victim(void)
{
    UFSD_CGSTAT st;

    stc_init(1U);
    vols_fresh(2);
    attach(0);
    attach(1);

    CHECK(touch(0, 1, 0, 1), "mount 0 changes its group 1");
    CHECK(g_vol[0].writes == 0, "kept in storage, not written yet");
    CHECK(touch(1, 2, 0, 0), "mount 1 asks for a group; the one buffer is mount 0's, dirty");
    CHECK(g_vol[0].writes == 1 && g_vol[1].writes == 0,
          "mount 0's group went to mount 0's volume, nothing to mount 1's");
    CHECK(grp_ok(vol_group(0, 1), 0U, 1U, 1U), "and it is the changed one");
    CHECK(grp_ok(vol_group(1, 1), 1U, 1U, 0U) && grp_ok(vol_group(1, 2), 1U, 2U, 0U),
          "mount 1's volume is as it was");
    CHECK(touch(0, 1, 1, 0), "mount 0 reads its group back: it has the change");
    ufsd_cg_stat(&g_stc, &st);
    CHECK(st.evictions == 2 && st.writes == 1 && st.dirty == 0, "stat: 2 evictions, 1 write");
    detach_all(2);
}

/* ============================================================
** A failing owner does not stop another mount
** ============================================================ */
static void
test_failing_owner(void)
{
    UFSD_CGSTAT st;
    int         err;

    /* two buffers: the failing dirty group is passed over for a clean one */
    stc_init(2U);
    vols_fresh(2);
    attach(0);
    attach(1);
    CHECK(touch(0, 0, 0, 1), "A changes group 0");
    CHECK(touch(1, 0, 0, 0), "B reads group 0");
    g_vol[0].fail_write = 1;
    CHECK(touch(1, 1, 0, 0), "B asks for a second group: the clean slot of B goes, not A's");
    CHECK(touch(1, 2, 0, 0), "B asks again and goes on");
    CHECK(touch(1, 3, 0, 0), "and again");
    ufsd_cg_stat(&g_stc, &st);
    CHECK(st.dirty == 1 && st.lost == 0, "A's group is still waiting, nothing lost");
    CHECK(ufsd_cg_flush(&g_disk[0]) == UFSD_RC_IO, "A is told by its flush");
    CHECK(ufsd_cg_flush(&g_disk[1]) == UFSD_RC_OK, "B is not");
    g_vol[0].fail_write = 0;
    CHECK(ufsd_cg_flush(&g_disk[0]) == UFSD_RC_OK && grp_ok(vol_group(0, 0), 0U, 0U, 1U),
          "A's volume is back: the group is written");
    detach_all(2);

    /* one buffer: nothing else can give way; the group is lost, A is marked,
    ** B goes on */
    stc_init(1U);
    vols_fresh(2);
    attach(0);
    attach(1);
    CHECK(touch(0, 0, 0, 1), "A changes group 0 (one buffer)");
    g_vol[0].fail_write = 1;
    CHECK(touch(1, 1, 0, 0), "B's request works although A's group cannot be written");
    CHECK(touch(1, 2, 0, 1) && touch(1, 3, 0, 0) && touch(1, 2, 1, 0),
          "and B goes on, also changing groups");
    ufsd_cg_flush(&g_disk[1]);
    CHECK(grp_ok(vol_group(1, 2), 1U, 2U, 1U), "B's volume has B's changes");
    ufsd_cg_stat(&g_stc, &st);
    CHECK(st.lost == 1, "stat: one group lost");
    CHECK(ufsd_cg_get(&g_disk[0], 1U, &err) == NULL && err == UFSD_RC_IO,
          "A gets IO from now on");
    g_vol[0].fail_write = 0;
    CHECK(ufsd_cg_get(&g_disk[0], 1U, &err) == NULL && err == UFSD_RC_IO,
          "also when its volume is back");
    CHECK(ufsd_cg_flush(&g_disk[0]) == UFSD_RC_IO, "A's flush says IO until it is unmounted");
    CHECK(grp_ok(vol_group(0, 0), 0U, 0U, 0U), "A's volume was not changed by the lost group");
    CHECK(ufsd_cg_detach(&g_stc, &g_disk[0]) == UFSD_RC_IO, "A's detach says IO");
    CHECK(g_disk[0].cg == NULL, "and A is detached all the same");
    CHECK(touch(1, 0, 0, 0), "B still works");
    CHECK(attach(0) == UFSD_RC_OK, "A can be mounted again");
    CHECK(touch(0, 0, 0, 1), "and works");
    CHECK(ufsd_cg_flush(&g_disk[0]) == UFSD_RC_OK, "with a clean slate");
    detach_all(2);

    /* a failed read in the middle leaves the slot free */
    stc_init(1U);
    vols_fresh(2);
    attach(0);
    attach(1);
    touch(0, 0, 0, 1);
    g_vol[1].fail_read = 1;
    CHECK(ufsd_cg_get(&g_disk[1], 0U, &err) == NULL && err == UFSD_RC_IO,
          "a failed read of B is IO for B");
    ufsd_cg_stat(&g_stc, &st);
    CHECK(st.held == 0 && st.dirty == 0 && g_vol[0].writes == 1,
          "A's dirty group went to A's volume first, nothing is held");
    g_vol[1].fail_read = 0;
    CHECK(touch(1, 0, 0, 0) && touch(0, 0, 1, 0), "and both go on");
    detach_all(2);
}

/* ============================================================
** Detach of one mount leaves the others alone
** ============================================================ */
static void
test_detach_one(void)
{
    UFSD_CGSTAT st;
    unsigned    r;
    int         err;

    stc_init(4U);
    vols_fresh(3);
    attach(0); attach(1); attach(2);
    CHECK(touch(0, 0, 0, 1), "A dirty");
    CHECK(touch(1, 0, 0, 1), "B dirty");
    CHECK(touch(2, 0, 0, 1), "C dirty");
    CHECK(touch(1, 1, 0, 0), "B reads a clean one");
    ufsd_cg_stat(&g_stc, &st);
    CHECK(st.dirty == 3, "three dirty");

    CHECK(ufsd_cg_detach(&g_stc, &g_disk[1]) == UFSD_RC_OK, "B is unmounted");
    CHECK(g_vol[1].writes == 1 && grp_ok(vol_group(1, 0), 1U, 0U, 1U),
          "B's group is on B's volume");
    CHECK(g_vol[0].writes == 0 && g_vol[2].writes == 0, "A and C were not written");
    ufsd_cg_stat(&g_stc, &st);
    CHECK(st.dirty == 2 && g_stc.cgcache != NULL, "their groups are still in storage, dirty");
    r = all_reads(3);
    CHECK(touch(0, 0, 1, 0) && touch(2, 0, 1, 0), "A and C read their groups: hits, with the changes");
    CHECK(all_reads(3) == r, "no read for them");
    CHECK(ufsd_cg_get(&g_disk[1], 0U, &err) == NULL && err == UFSD_RC_INVALID,
          "B is no longer a user of the cache");
    CHECK(attach(1) == UFSD_RC_OK && touch(1, 0, 1, 0), "B mounted again reads its own changed group");
    CHECK(ufsd_cg_detach(&g_stc, &g_disk[0]) == UFSD_RC_OK
          && ufsd_cg_detach(&g_stc, &g_disk[1]) == UFSD_RC_OK, "A and B go");
    CHECK(g_stc.cgcache != NULL, "C is still there: the cache is");
    CHECK(ufsd_cg_detach(&g_stc, &g_disk[2]) == UFSD_RC_OK && g_stc.cgcache == NULL,
          "the last one frees it");
    CHECK(grp_ok(vol_group(0, 0), 0U, 0U, 1U) && grp_ok(vol_group(2, 0), 2U, 0U, 1U),
          "A's and C's changes are on their volumes");

    /* a mount that goes while it holds the group */
    stc_init(2U);
    vols_fresh(2);
    attach(0); attach(1);
    ufsd_cg_get(&g_disk[0], 0U, &err);
    ufsd_cg_detach(&g_stc, &g_disk[0]);
    CHECK(touch(1, 0, 0, 0), "the hold of a detached mount is gone");
    detach_all(2);
}

/* ============================================================
** The indirect buffer: one, for all mounts, not touched by groups
** ============================================================ */
static void
test_ibuf(void)
{
    unsigned char *ib, *p;
    unsigned       i;
    int            err;

    stc_init(3U);
    vols_fresh(5);
    attach(0); attach(1);
    ib = (unsigned char *)ufsd_cg_ibuf(&g_stc);
    CHECK(ib != NULL && ufsd_cg_ibuf(&g_stc) == ib, "one buffer, the same every time");
    CHECK(ib == (unsigned char *)ufsd_cg_dibuf(&g_disk[0])
          && ib == (unsigned char *)ufsd_cg_dibuf(&g_disk[1]),
          "the test's ibuf is the product's dibuf, for every mount");
    if (!ib) { detach_all(2); return; }
    memset(ib, 0xAB, UFSD_CG_SLOT);
    for (i = 0; i < 40; i++) {
        touch(i & 1U, i & 3U, 0, (int)(i & 1U));
        /* more groups than buffers: evictions, reads and writes */
    }
    for (i = 0; i < UFSD_CG_SLOT; i++)
        if (ib[i] != 0xABU) break;
    CHECK(i == UFSD_CG_SLOT, "group traffic never touches the indirect buffer");

    /* the allocator may hold the buffer across a group fetch */
    p = (unsigned char *)ufsd_cg_get(&g_disk[0], 3U, &err);
    CHECK(p != NULL, "get while the buffer is in use");
    memset(ib, 0x5A, UFSD_CG_SLOT);
    ufsd_cg_put(&g_disk[0], p, 0);
    CHECK(ufsd_cg_ibuf(&g_stc) == ib && ib[0] == 0x5A && ib[UFSD_CG_SLOT - 1] == 0x5A,
          "and it is as it was");

    /* writing all of the indirect buffer harms no group */
    memset(ib, 0xFF, UFSD_CG_SLOT);
    ufsd_cg_flush(&g_disk[0]); ufsd_cg_flush(&g_disk[1]);
    detach_all(2);
    CHECK(ufsd_cg_ibuf(&g_stc) == NULL, "gone with the cache");
    {
        unsigned v, g, bad = 0;

        for (v = 0; v < 2; v++)
            for (g = 0; g < NGRP; g++) {
                unsigned c = grp_counter(vol_group(v, g));

                if (!grp_ok(vol_group(v, g), v, g, c)) bad++;
            }
        CHECK(bad == 0, "every group on both volumes is intact");
    }
}

/* ============================================================
** The end-of-request guard
** ============================================================ */
static void
test_release(void)
{
    UFSD_CGSTAT st;
    unsigned char *p;
    int err;

    stc_init(2U);
    vols_fresh(1);
    attach(0);
    CHECK(ufsd_cg_release(&g_stc) == 0, "nothing held: 0");
    p = (unsigned char *)ufsd_cg_get(&g_disk[0], 1U, &err);
    grp_fill(p, 0U, 1U, 9U);                /* changed, never put */
    CHECK(ufsd_cg_release(&g_stc) == 1, "a group still held: 1");
    ufsd_cg_stat(&g_stc, &st);
    CHECK(st.held == 0 && st.dirty == 1, "released, and marked dirty: what was done to it is not known");
    CHECK(ufsd_cg_put(&g_disk[0], p, 0) == UFSD_RC_INVALID, "put after release is INVALID");
    CHECK(ufsd_cg_release(&g_stc) == 0, "a second call: 0");
    CHECK(ufsd_cg_flush(&g_disk[0]) == UFSD_RC_OK && grp_ok(vol_group(0, 1), 0U, 1U, 9U),
          "the change is not lost");
    CHECK(touch(0, 2, 0, 0), "the next get works");
    detach_all(1);
}

/* ============================================================
** Many mounts on few buffers, against a model
** ============================================================ */
static unsigned g_seed = 20261222U;

static unsigned
rnd(void)
{
    g_seed = g_seed * 1103515245U + 12345U;
    return (g_seed >> 8) & 0xFFFFFFU;
}

static unsigned g_model[MAXVOL][NGRP];

/* One request: get a group of mount v, check it against the model, change it
** (three times in four), put it, now and then sync the mount.  Returns the
** number of mismatches. */
static unsigned
one_request(unsigned v)
{
    unsigned       bad = 0;
    unsigned       g = rnd() % NGRP;
    unsigned char *p;
    int            err;

    p = (unsigned char *)ufsd_cg_get(&g_disk[v], g, &err);
    if (!p) return 1;
    if (!grp_ok(p, v, g, g_model[v][g])) bad++;
    if (rnd() % 4U != 0U) {                         /* the allocator changes it */
        g_model[v][g]++;
        grp_fill(p, v, g, g_model[v][g]);
        if (ufsd_cg_put(&g_disk[v], p, 1) != UFSD_RC_OK) bad++;
    } else if (ufsd_cg_put(&g_disk[v], p, 0) != UFSD_RC_OK) {
        bad++;
    }
    if (rnd() % 8U == 0U && ufsd_cg_flush(&g_disk[v]) != UFSD_RC_OK) bad++;
    return bad;
}

/* The volumes hold exactly what the model says. */
static unsigned
volumes_match_model(unsigned nmounts)
{
    unsigned bad = 0;
    unsigned v;
    unsigned g;

    for (v = 0; v < nmounts; v++)
        for (g = 0; g < NGRP; g++)
            if (!grp_ok(vol_group(v, g), v, g, g_model[v][g])) bad++;
    return bad;
}

/* nmounts mounts share nbuf buffers; nops requests, then every mount is
** synced and unmounted.  Returns the number of mismatches, and reports the
** work. */
static unsigned
run_many(unsigned nmounts, unsigned nbuf, unsigned nops)
{
    UFSD_CGSTAT st;
    unsigned    bad = 0;
    unsigned    v;
    unsigned    op;

    if (nmounts == 0U || nmounts > MAXVOL) return 1;
    stc_init(nbuf);
    vols_fresh(nmounts);
    memset(g_model, 0, sizeof(g_model));
    for (v = 0; v < nmounts; v++)
        if (attach(v) != UFSD_RC_OK) bad++;

    for (op = 0; op < nops; op++)
        bad += one_request(rnd() % nmounts);

    ufsd_cg_stat(&g_stc, &st);
    if (st.held != 0) bad++;
    for (v = 0; v < nmounts; v++)
        if (ufsd_cg_flush(&g_disk[v]) != UFSD_RC_OK) bad++;
    bad += volumes_match_model(nmounts);
    for (v = 0; v < nmounts; v++)
        if (ufsd_cg_detach(&g_stc, &g_disk[v]) != UFSD_RC_OK) bad++;
    if (g_stc.cgcache != NULL) bad++;
    printf("  %2u mounts, %2u buffers, %u requests: %u hits, %u misses, "
           "%u reads, %u writes, %u evictions\n",
           nmounts, nbuf, nops, st.hits, st.misses, st.reads, st.writes,
           st.evictions);
    return bad;
}

static void
test_many_mounts(void)
{
    printf("TSTUFSCG: many mounts on few buffers\n");
    CHECK(run_many(64U, 1U, 20000U) == 0, "64 mounts on 1 buffer: every volume is right");
    CHECK(run_many(64U, 8U, 20000U) == 0, "64 mounts on 8 buffers: every volume is right");
    CHECK(run_many(64U, 64U, 20000U) == 0, "64 mounts on 64 buffers");
    CHECK(run_many(3U, 2U, 5000U) == 0, "3 mounts on 2 buffers");
    CHECK(run_many(1U, 1U, 5000U) == 0, "1 mount on 1 buffer");
}

/* ============================================================
** 64 mounts on one buffer, each allocating and freeing: the case of the
** plan, in order, with a flush after every request as the storage layer does
** ============================================================ */
/* How often group g of mount v is used in three rounds, times two changes. */
static unsigned
expected_counter(unsigned v, unsigned g)
{
    unsigned round;
    unsigned want = 0;

    for (round = 0; round < 3U; round++)
        if ((v + round) % NGRP == g) want += 2U;
    return want;
}

/* One request of the storage layer: allocate (take, change, release), the
** request ends and syncs, free (the same), sync. */
static unsigned
alloc_and_free(unsigned v, unsigned round)
{
    unsigned g = (v + round) % NGRP;
    unsigned cur = grp_counter(vol_group(v, g));
    unsigned bad = 0;

    if (!touch(v, g, cur, 1)) bad++;
    if (ufsd_cg_flush(&g_disk[v]) != UFSD_RC_OK) bad++;
    if (!touch(v, g, cur + 1U, 1)) bad++;
    if (ufsd_cg_flush(&g_disk[v]) != UFSD_RC_OK) bad++;
    return bad;
}

static unsigned
sixty_four_volumes_wrong(void)
{
    unsigned bad = 0;
    unsigned v;
    unsigned g;

    for (v = 0; v < 64U; v++)
        for (g = 0; g < NGRP; g++) {
            unsigned want = expected_counter(v, g);

            if (grp_counter(vol_group(v, g)) != want ||
                !grp_ok(vol_group(v, g), v, g, want)) bad++;
        }
    return bad;
}

static void
test_sixty_four_mounts_one_buffer(void)
{
    unsigned    v;
    unsigned    round;
    unsigned    bad = 0;
    UFSD_CGSTAT st;

    stc_init(1U);
    vols_fresh(64);
    for (v = 0; v < 64U; v++)
        if (attach(v) != UFSD_RC_OK) bad++;
    CHECK(bad == 0, "64 mounts attach to a cache of one buffer");
    ufsd_cg_stat(&g_stc, &st);
    CHECK(st.nbuf == 1U, "one buffer");

    for (round = 0; round < 3U; round++)
        for (v = 0; v < 64U; v++)
            bad += alloc_and_free(v, round);
    CHECK(bad == 0, "every request of 64 mounts worked");
    CHECK(sixty_four_volumes_wrong() == 0, "every volume holds what its mount did");
    detach_all(64);
    CHECK(g_stc.cgcache == NULL, "all gone");
}

int
main(void)
{
    unsigned v;

    for (v = 0; v < MAXVOL; v++) {
        g_vol[v].img = (unsigned char *)malloc((size_t)VOLREC * UFSD_CG_SLOT);
        if (!g_vol[v].img) return 12;
    }

    test_storage();
    test_attach_detach();
    test_get_put();
    test_lru();
    test_dirty_victim();
    test_failing_owner();
    test_detach_one();
    test_ibuf();
    test_release();
    test_sixty_four_mounts_one_buffer();
    test_many_mounts();

    for (v = 0; v < MAXVOL; v++) free(g_vol[v].img);
    return mbt_test_summary("TSTUFSCG");
}
