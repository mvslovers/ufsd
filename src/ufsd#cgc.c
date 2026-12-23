/* UFSD#CGC.C - the cylinder group cache and the indirect block buffer
**
** See include/ufsdcg.h for what it is for, what it costs and the rules.
** Portable C (host-tested, TSTUFSCG): the only calls below it are
** ufsd_blk_read / ufsd_blk_write and the mount's group locator.
**
** One allocation holds the header, the table of mounts, nbuf slots, nbuf
** group buffers and the indirect buffer.  A request looks the group up in the
** slots (nbuf is at most 64, a linear scan is cheaper than anything that has
** to be kept in step), and a miss takes the free slot or the one used longest
** ago.  A group that was not changed is pushed out without a write.
**
** One group is held at a time (UFSD_CGCACHE.held).  The dispatcher is
** single-threaded, so there is no lock: the hold is what makes a pointer
** handed out stay valid until ufsd_cg_put.
**
** A dirty group whose owner cannot be written is passed over for the next
** least recently used one, so a failing volume does not stop the others.  If
** every slot is of that kind, the oldest is dropped unwritten and its owner
** is marked: it answers UFSD_RC_IO to flush, detach and get until it is
** unmounted, because the state of its groups on disk is no longer known.
**
** No writable static: the cache is reached through UFSD_STC.cgcache and
** UFSD_DISK.cg (constraint 7 of CLAUDE.md).
**
** ufsd_cg_size     bytes of one cache
** ufsd_cg_create   ufsd_cg_destroy   the allocation
** ufsd_cg_attach   ufsd_cg_detach    a disk starts / stops using it
** ufsd_cg_get      ufsd_cg_put       one group, held
** ufsd_cg_release  the end-of-request guard
** ufsd_cg_flush    write what changed
** ufsd_cg_discard  drop what changed, unwritten (the abend path)
** ufsd_cg_ibuf     the indirect buffer
** ufsd_cg_stat     the counters
*/

#include "ufsd.h"
#include <stdlib.h>
#include <string.h>

#define CG_EYE  "UFSDCGCA"

/* ============================================================
** ufsd_cg_size
** ============================================================ */
unsigned
ufsd_cg_size(unsigned nbuf)
{
    if (nbuf < 1U) nbuf = 1U;
    if (nbuf > UFSD_CG_MAXBUF) nbuf = UFSD_CG_MAXBUF;
    /* sizeof(UFSD_CGCACHE) holds the first slot; + 8: the data is aligned
    ** to a doubleword inside the allocation; the + 1 is the indirect buffer */
    return (unsigned)sizeof(UFSD_CGCACHE)
         + (nbuf - 1U) * (unsigned)sizeof(UFSD_CGSLOT)
         + 8U + (nbuf + 1U) * UFSD_CG_SLOT;
}

/* ============================================================
** ufsd_cg_create / ufsd_cg_destroy
** ============================================================ */
UFSD_CGCACHE *
ufsd_cg_create(unsigned nbuf)
{
    UFSD_CGCACHE *cg;

    if (nbuf < 1U) nbuf = 1U;
    if (nbuf > UFSD_CG_MAXBUF) nbuf = UFSD_CG_MAXBUF;

    cg = (UFSD_CGCACHE *)malloc(ufsd_cg_size(nbuf));
    if (!cg) return NULL;

    memset(cg, 0, sizeof(*cg) + (nbuf - 1U) * sizeof(UFSD_CGSLOT));
    memcpy(cg->eye, CG_EYE, 8);
    cg->nbuf = nbuf;
    cg->held = -1;
    return cg;
}

void
ufsd_cg_destroy(UFSD_CGCACHE *cg)
{
    if (!cg) return;
    memset(cg->eye, 0, 8);
    free(cg);
}

/* ============================================================
** The slots
** ============================================================ */

/* The group buffers start behind the last slot, doubleword aligned; the
** indirect buffer is the one after the last group buffer. */
static unsigned char *
slot_data(UFSD_CGCACHE *cg, unsigned i)
{
    size_t         off  = (sizeof(UFSD_CGCACHE)
                          + (size_t)(cg->nbuf - 1U) * sizeof(UFSD_CGSLOT)
                          + 7U) & ~(size_t)7U;
    unsigned char *base = (unsigned char *)cg + off;

    return base + (size_t)i * UFSD_CG_SLOT;
}

static UFSD_CGDISK *
disk_find(UFSD_CGCACHE *cg, const UFSD_DISK *disk)
{
    unsigned i;

    for (i = 0; i < UFSD_CG_MAXDISK; i++)
        if (cg->disk[i].disk == disk) return &cg->disk[i];
    return NULL;
}

static int
slot_find(const UFSD_CGCACHE *cg, const UFSD_DISK *disk, unsigned cgx)
{
    unsigned i;

    for (i = 0; i < cg->nbuf; i++)
        if (cg->slot[i].disk == disk && cg->slot[i].cgx == cgx)
            return (int)i;
    return -1;
}

static int
slot_free_one(const UFSD_CGCACHE *cg)
{
    unsigned i;

    for (i = 0; i < cg->nbuf; i++)
        if (!cg->slot[i].disk) return (int)i;
    return -1;
}

/* Write a slot to its owner's disk.  UFSD_RC_IO if that fails or the owner
** has no way to say where the group lies; the slot stays dirty then. */
static int
slot_write(UFSD_CGCACHE *cg, unsigned i)
{
    UFSD_CGSLOT       *s = &cg->slot[i];
    const UFSD_CGDISK *d = disk_find(cg, s->disk);
    unsigned           rec;

    if (!d) return UFSD_RC_IO;
    rec = d->rec(s->disk, s->cgx);
    if (rec == UFSD_CG_NOREC) return UFSD_RC_IO;
    if (ufsd_blk_write(s->disk, rec, slot_data(cg, i)) != UFSD_RC_OK)
        return UFSD_RC_IO;
    cg->writes++;
    s->dirty = 0;
    return UFSD_RC_OK;
}

/* Free a slot for a group that is not there: an empty one, else the one used
** longest ago whose owner takes the write, else (every candidate is dirty
** and cannot be written) the oldest of those, dropped, with its owner
** marked.  Returns the slot, -1 when there is none to give. */
static int
slot_make_room(UFSD_CGCACHE *cg)
{
    unsigned tried[2];          /* bit per slot already passed over    */
    unsigned oldest_failed = 0;
    unsigned oldest_age    = 0;
    int      have_failed   = 0;
    int      i;

    i = slot_free_one(cg);
    if (i >= 0) return i;

    tried[0] = 0U;
    tried[1] = 0U;
    for (;;) {
        unsigned best = 0;
        unsigned best_age = 0;
        int      found = 0;
        unsigned k;

        for (k = 0; k < cg->nbuf; k++) {
            unsigned age;

            if ((tried[k >> 5] >> (k & 31U)) & 1U) continue;
            age = cg->tick - cg->slot[k].tick;
            if (!found || age > best_age) {
                best = k;
                best_age = age;
                found = 1;
            }
        }
        if (!found) break;

        if (cg->slot[best].dirty && slot_write(cg, best) != UFSD_RC_OK) {
            tried[best >> 5] |= 1U << (best & 31U);
            if (!have_failed || best_age > oldest_age) {
                oldest_failed = best;
                oldest_age    = best_age;
                have_failed   = 1;
            }
            continue;
        }
        cg->evictions++;
        cg->slot[best].disk = NULL;
        return (int)best;
    }

    if (!have_failed) return -1;

    /* Nothing else can give way.  The owner's group is lost; the owner says
    ** so from now on, and the other mounts go on. */
    {
        UFSD_CGDISK *d = disk_find(cg, cg->slot[oldest_failed].disk);

        if (d) d->lost++;
    }
    cg->lost++;
    cg->evictions++;
    cg->slot[oldest_failed].disk  = NULL;
    cg->slot[oldest_failed].dirty = 0;
    return (int)oldest_failed;
}

/* ============================================================
** ufsd_cg_attach / ufsd_cg_detach
** ============================================================ */
int
ufsd_cg_attach(UFSD_STC *stc, UFSD_DISK *disk, const UFSD_CGGEO *geo)
{
    UFSD_CGCACHE *cg;
    UFSD_CGDISK  *d;
    unsigned      i;
    int           created = 0;

    if (!stc || !disk || !geo) return UFSD_RC_INVALID;
    if (disk->cg) return UFSD_RC_INVALID;
    if (geo->ncg == 0U || geo->cgsize == 0U || !geo->rec)
        return UFSD_RC_INVALID;
    if (disk->blksize != UFSD_CG_SLOT || geo->cgsize > UFSD_CG_SLOT)
        return UFSD_RC_NOSPACE;

    if (!stc->cgcache) {
        stc->cgcache = ufsd_cg_create(stc->cg_max ? stc->cg_max
                                                  : UFSD_CG_DEFBUF);
        if (!stc->cgcache) return UFSD_RC_NOSPACE;
        created = 1;
    }
    cg = stc->cgcache;

    d = NULL;
    for (i = 0; i < UFSD_CG_MAXDISK; i++)
        if (!cg->disk[i].disk) { d = &cg->disk[i]; break; }
    if (!d) {
        if (created) { ufsd_cg_destroy(cg); stc->cgcache = NULL; }
        return UFSD_RC_NOSPACE;
    }

    d->disk = disk;
    d->ncg  = geo->ncg;
    d->rec  = geo->rec;
    d->lost = 0;
    cg->nattach++;
    disk->cg = cg;
    return UFSD_RC_OK;
}

int
ufsd_cg_detach(UFSD_STC *stc, UFSD_DISK *disk)
{
    UFSD_CGCACHE *cg;
    UFSD_CGDISK  *d;
    unsigned      i;
    int           rc;

    if (!stc || !disk || !disk->cg) return UFSD_RC_OK;
    cg = disk->cg;

    rc = ufsd_cg_flush(disk);
    for (i = 0; i < cg->nbuf; i++)
        if (cg->slot[i].disk == disk) {
            if (cg->held == (int)i) cg->held = -1;
            cg->slot[i].disk  = NULL;
            cg->slot[i].dirty = 0;
        }
    d = disk_find(cg, disk);
    if (d) memset(d, 0, sizeof(*d));
    disk->cg = NULL;

    if (cg->nattach > 0U) cg->nattach--;
    if (cg->nattach == 0U && stc->cgcache == cg) {
        ufsd_cg_destroy(cg);
        stc->cgcache = NULL;
    }
    return rc;
}

/* ============================================================
** ufsd_cg_get / ufsd_cg_put / ufsd_cg_release
** ============================================================ */
void *
ufsd_cg_get(UFSD_DISK *disk, unsigned cgx, int *err)
{
    UFSD_CGCACHE      *cg;
    const UFSD_CGDISK *d;
    unsigned           rec;
    int                e;
    int                i;

    if (!err) err = &e;
    *err = UFSD_RC_OK;

    cg = disk ? disk->cg : NULL;
    if (!cg) { *err = UFSD_RC_INVALID; return NULL; }
    if (cg->held >= 0) { *err = UFSD_RC_BUSY; return NULL; }
    d = disk_find(cg, disk);
    if (!d || cgx >= d->ncg) { *err = UFSD_RC_INVALID; return NULL; }
    if (d->lost) { *err = UFSD_RC_IO; return NULL; }

    i = slot_find(cg, disk, cgx);
    if (i >= 0) {
        cg->hits++;
        cg->slot[i].tick = ++cg->tick;
        cg->held = i;
        return slot_data(cg, (unsigned)i);
    }

    cg->misses++;
    rec = d->rec(disk, cgx);
    if (rec == UFSD_CG_NOREC) { *err = UFSD_RC_IO; return NULL; }

    i = slot_make_room(cg);
    if (i < 0) { *err = UFSD_RC_IO; return NULL; }

    if (ufsd_blk_read(disk, rec, slot_data(cg, (unsigned)i)) != UFSD_RC_OK) {
        *err = UFSD_RC_IO;
        return NULL;                    /* the slot is free (disk == NULL) */
    }
    cg->reads++;
    cg->slot[i].disk  = disk;
    cg->slot[i].cgx   = cgx;
    cg->slot[i].dirty = 0;
    cg->slot[i].tick  = ++cg->tick;
    cg->held = i;
    return slot_data(cg, (unsigned)i);
}

int
ufsd_cg_put(UFSD_DISK *disk, void *cgp, int modified)
{
    UFSD_CGCACHE *cg;
    int           i;

    cg = disk ? disk->cg : NULL;
    if (!cg || cg->held < 0) return UFSD_RC_INVALID;
    i = cg->held;
    if (cg->slot[i].disk != disk || cgp != (void *)slot_data(cg, (unsigned)i))
        return UFSD_RC_INVALID;

    cg->held = -1;
    if (modified) {
        if (disk->flags & UFSD_DISK_RDONLY) return UFSD_RC_IO;
        cg->slot[i].dirty = 1;
    }
    return UFSD_RC_OK;
}

int
ufsd_cg_release(UFSD_STC *stc)
{
    UFSD_CGCACHE *cg;

    cg = stc ? stc->cgcache : NULL;
    if (!cg || cg->held < 0) return 0;
    if (!(cg->slot[cg->held].disk->flags & UFSD_DISK_RDONLY))
        cg->slot[cg->held].dirty = 1;
    cg->held = -1;
    return 1;
}

/* ============================================================
** ufsd_cg_flush
** ============================================================ */
int
ufsd_cg_flush(UFSD_DISK *disk)
{
    UFSD_CGCACHE      *cg;
    const UFSD_CGDISK *d;
    unsigned           i;
    int                rc = UFSD_RC_OK;

    if (!disk || !disk->cg) return UFSD_RC_OK;
    cg = disk->cg;

    for (i = 0; i < cg->nbuf; i++)
        if (cg->slot[i].disk == disk && cg->slot[i].dirty &&
            slot_write(cg, i) != UFSD_RC_OK)
            rc = UFSD_RC_IO;
    d = disk_find(cg, disk);
    if (d && d->lost) rc = UFSD_RC_IO;
    return rc;
}

/* ============================================================
** ufsd_cg_discard
**
** The groups of disk are dropped, the changed ones without a write, and the
** group in hand with them.  A request that did not finish left them half
** changed (a bitmap taken, the directory entry not yet written), and the disk
** must not get that.
** ============================================================ */
void
ufsd_cg_discard(UFSD_DISK *disk)
{
    UFSD_CGCACHE *cg;
    unsigned      i;

    if (!disk || !disk->cg) return;
    cg = disk->cg;

    for (i = 0; i < cg->nbuf; i++)
        if (cg->slot[i].disk == disk) {
            if (cg->held == (int)i) cg->held = -1;
            cg->slot[i].disk  = NULL;
            cg->slot[i].dirty = 0;
        }
}

/* ============================================================
** ufsd_cg_ibuf / ufsd_cg_stat
** ============================================================ */
void *
ufsd_cg_ibuf(const UFSD_STC *stc)
{
    UFSD_CGCACHE *cg;

    cg = stc ? stc->cgcache : NULL;
    if (!cg) return NULL;
    return slot_data(cg, cg->nbuf);
}

/* The same buffer, found through the mount that uses the cache. */
void *
ufsd_cg_dibuf(const UFSD_DISK *disk)
{
    UFSD_CGCACHE *cg;

    cg = disk ? disk->cg : NULL;
    if (!cg) return NULL;
    return slot_data(cg, cg->nbuf);
}

void
ufsd_cg_stat(const UFSD_STC *stc, UFSD_CGSTAT *out)
{
    const UFSD_CGCACHE *cg;
    unsigned            i;

    memset(out, 0, sizeof(*out));
    cg = stc ? stc->cgcache : NULL;
    if (!cg) return;

    out->nbuf      = cg->nbuf;
    out->hits      = cg->hits;
    out->misses    = cg->misses;
    out->reads     = cg->reads;
    out->writes    = cg->writes;
    out->evictions = cg->evictions;
    out->lost      = cg->lost;
    out->held      = cg->held >= 0 ? 1U : 0U;
    for (i = 0; i < cg->nbuf; i++)
        if (cg->slot[i].disk && cg->slot[i].dirty) out->dirty++;
}
