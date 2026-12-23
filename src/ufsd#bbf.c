/* UFSD#BBF.C - block buffer for partial-block updates
**
** See include/ufsdbc.h for what it is for, what it costs and the rules.
** Portable C (host-tested, TSTUFSBC): the only calls below it are
** ufsd_blk_read / ufsd_blk_write.
**
** One allocation holds the header, nbuf slots and nbuf records.  A request
** looks the record up in the slots (nbuf is at most 64, a linear scan is
** cheaper than anything that has to be kept in step), and a miss takes the
** free slot or the one used longest ago.  A record that was not changed is
** pushed out without a write.
**
** No writable static: the buffer is reached through UFSD_STC.bcache and
** UFSD_DISK.bc (constraint 7 of CLAUDE.md).
**
** ufsd_bc_size     bytes of one buffer
** ufsd_bc_create   ufsd_bc_destroy   the allocation
** ufsd_bc_attach   ufsd_bc_detach    a disk starts / stops using it
** ufsd_bc_read     ufsd_bc_write     whole records
** ufsd_bc_update   part of a record
** ufsd_bc_flush    ufsd_bc_forget    write what changed / drop a freed block
** ufsd_bc_discard  drop what changed, unwritten (the abend path)
** ufsd_bc_stat     the counters
*/

#include "ufsd.h"
#include <stdlib.h>
#include <string.h>

#define BC_EYE  "UFSDBCAC"

/* ============================================================
** ufsd_bc_size
** ============================================================ */
unsigned
ufsd_bc_size(unsigned nbuf, unsigned blksize)
{
    if (nbuf < 1U) nbuf = 1U;
    if (nbuf > UFSD_BC_MAXBUF) nbuf = UFSD_BC_MAXBUF;
    /* + 8: the data is aligned to a doubleword inside the allocation */
    return (unsigned)sizeof(UFSD_BCACHE)
         + (nbuf - 1U) * (unsigned)sizeof(UFSD_BCSLOT)
         + 8U + nbuf * blksize;
}

/* ============================================================
** ufsd_bc_create / ufsd_bc_destroy
** ============================================================ */
UFSD_BCACHE *
ufsd_bc_create(unsigned nbuf, unsigned blksize)
{
    UFSD_BCACHE *bc;
    unsigned     slots_end;

    if (blksize == 0U || blksize > 8192U) return NULL;
    if (nbuf < 1U) nbuf = 1U;
    if (nbuf > UFSD_BC_MAXBUF) nbuf = UFSD_BC_MAXBUF;

    bc = (UFSD_BCACHE *)malloc(ufsd_bc_size(nbuf, blksize));
    if (!bc) return NULL;

    memset(bc, 0, sizeof(*bc) + (nbuf - 1U) * sizeof(UFSD_BCSLOT));
    memcpy(bc->eye, BC_EYE, 8);
    bc->nbuf    = nbuf;
    bc->blksize = blksize;

    slots_end = (unsigned)sizeof(UFSD_BCACHE)
              + (nbuf - 1U) * (unsigned)sizeof(UFSD_BCSLOT);
    slots_end = (slots_end + 7U) & ~7U;
    bc->data  = (unsigned char *)bc + slots_end;
    return bc;
}

void
ufsd_bc_destroy(UFSD_BCACHE *bc)
{
    if (!bc) return;
    memset(bc->eye, 0, 8);
    free(bc);
}

/* ============================================================
** The slots
** ============================================================ */
static unsigned char *
slot_data(const UFSD_BCACHE *bc, unsigned i)
{
    return bc->data + (size_t)i * bc->blksize;
}

static int
slot_find(const UFSD_BCACHE *bc, const UFSD_DISK *disk, unsigned sector)
{
    unsigned i;

    for (i = 0; i < bc->nbuf; i++)
        if (bc->slot[i].disk == disk && bc->slot[i].sector == sector)
            return (int)i;
    return -1;
}

/* The slot to use for a record that is not there: a free one, else the one
** used longest ago.  The age is a difference, so it survives the wrap of
** the counter. */
static unsigned
slot_victim(const UFSD_BCACHE *bc)
{
    unsigned i;
    unsigned best = 0;
    unsigned best_age = 0;

    for (i = 0; i < bc->nbuf; i++) {
        unsigned age;

        if (!bc->slot[i].disk) return i;
        age = bc->tick - bc->slot[i].tick;
        if (i == 0U || age > best_age) { best = i; best_age = age; }
    }
    return best;
}

static int
slot_write(UFSD_BCACHE *bc, unsigned i)
{
    UFSD_BCSLOT *s = &bc->slot[i];
    int          rc;

    rc = ufsd_blk_write(s->disk, s->sector, slot_data(bc, i));
    if (rc != UFSD_RC_OK) return UFSD_RC_IO;
    bc->disk_writes++;
    s->dirty = 0;
    return UFSD_RC_OK;
}

/* Bring the record into a slot (its contents are the slot's data on
** return).  fresh: do not read, the record starts as zeros and is marked,
** also when it was there already (the block was freed and given out again). */
static int
slot_get(UFSD_BCACHE *bc, UFSD_DISK *disk, unsigned sector, int fresh,
         unsigned *out)
{
    int      f;
    unsigned i;

    f = slot_find(bc, disk, sector);
    if (f >= 0) {
        i = (unsigned)f;
        bc->hits++;
        if (fresh) {
            memset(slot_data(bc, i), 0, bc->blksize);
            bc->slot[i].dirty = 1;
        }
        bc->slot[i].tick = ++bc->tick;
        *out = i;
        return UFSD_RC_OK;
    }

    bc->misses++;
    i = slot_victim(bc);
    if (bc->slot[i].disk) {
        if (bc->slot[i].dirty && slot_write(bc, i) != UFSD_RC_OK)
            return UFSD_RC_IO;
        bc->evictions++;
        bc->slot[i].disk = NULL;
    }

    if (fresh) {
        memset(slot_data(bc, i), 0, bc->blksize);
    } else {
        if (ufsd_blk_read(disk, sector, slot_data(bc, i)) != UFSD_RC_OK)
            return UFSD_RC_IO;
        bc->disk_reads++;
    }
    bc->slot[i].disk   = disk;
    bc->slot[i].sector = sector;
    bc->slot[i].dirty  = fresh ? 1U : 0U;
    bc->slot[i].tick   = ++bc->tick;
    *out = i;
    return UFSD_RC_OK;
}

/* ============================================================
** ufsd_bc_attach / ufsd_bc_detach
** ============================================================ */
int
ufsd_bc_attach(UFSD_STC *stc, UFSD_DISK *disk)
{
    unsigned nbuf;

    if (!stc || !disk) return UFSD_RC_IO;
    disk->bc = NULL;

    if (!stc->bcache) {
        nbuf = stc->bc_max ? stc->bc_max : UFSD_BC_DEFBUF;
        stc->bcache = ufsd_bc_create(nbuf, disk->blksize);
        if (!stc->bcache) return UFSD_RC_NOSPACE;
    }
    if (stc->bcache->blksize != disk->blksize) return UFSD_RC_NOSPACE;

    stc->bcache->nattach++;
    disk->bc = stc->bcache;
    return UFSD_RC_OK;
}

int
ufsd_bc_detach(UFSD_STC *stc, UFSD_DISK *disk)
{
    UFSD_BCACHE *bc;
    unsigned     i;
    int          rc;

    if (!stc || !disk || !disk->bc) return UFSD_RC_OK;
    bc = disk->bc;

    rc = ufsd_bc_flush(disk);
    for (i = 0; i < bc->nbuf; i++)
        if (bc->slot[i].disk == disk) {
            bc->slot[i].disk  = NULL;
            bc->slot[i].dirty = 0;
        }
    disk->bc = NULL;

    if (bc->nattach > 0U) bc->nattach--;
    if (bc->nattach == 0U && stc->bcache == bc) {
        ufsd_bc_destroy(bc);
        stc->bcache = NULL;
    }
    return rc;
}

/* ============================================================
** ufsd_bc_read
** ============================================================ */
int
ufsd_bc_read(UFSD_DISK *disk, unsigned sector, void *buf)
{
    unsigned i;

    if (!disk || !buf) return UFSD_RC_IO;
    if (!disk->bc) return ufsd_blk_read(disk, sector, buf);

    if (slot_get(disk->bc, disk, sector, 0, &i) != UFSD_RC_OK)
        return UFSD_RC_IO;
    memcpy(buf, slot_data(disk->bc, i), disk->bc->blksize);
    return UFSD_RC_OK;
}

/* ============================================================
** ufsd_bc_update
** ============================================================ */
int
ufsd_bc_update(UFSD_DISK *disk, unsigned sector, unsigned off,
               const void *data, unsigned len, int fresh)
{
    UFSD_BCACHE   *bc;
    unsigned char *rec;
    unsigned       i;
    int            rc;

    if (!disk || !data) return UFSD_RC_IO;
    if (disk->flags & UFSD_DISK_RDONLY) return UFSD_RC_IO;
    if (off > disk->blksize || len > (unsigned)disk->blksize - off)
        return UFSD_RC_IO;

    bc = disk->bc;
    if (!bc) {
        /* Unbuffered: the record is read (a fresh one is zeros), changed
        ** and written, one block taken and given back inside the call. */
        rec = (unsigned char *)malloc(disk->blksize);
        if (!rec) return UFSD_RC_IO;
        if (fresh) {
            memset(rec, 0, disk->blksize);
            rc = UFSD_RC_OK;
        } else {
            rc = ufsd_blk_read(disk, sector, rec);
        }
        if (rc == UFSD_RC_OK) {
            memcpy(rec + off, data, len);
            rc = ufsd_blk_write(disk, sector, rec);
        }
        free(rec);
        return rc;
    }

    if (slot_get(bc, disk, sector, fresh, &i) != UFSD_RC_OK)
        return UFSD_RC_IO;
    rec = slot_data(bc, i);
    if (memcmp(rec + off, data, len) != 0) {
        memcpy(rec + off, data, len);
        bc->slot[i].dirty = 1;
    }
    return UFSD_RC_OK;
}

/* ============================================================
** ufsd_bc_write
** ============================================================ */
int
ufsd_bc_write(UFSD_DISK *disk, unsigned sector, void *buf)
{
    UFSD_BCACHE *bc;
    int          f;

    if (!disk || !buf) return UFSD_RC_IO;
    bc = disk->bc;
    if (!bc) return ufsd_blk_write(disk, sector, buf);

    f = slot_find(bc, disk, sector);
    if (ufsd_blk_write(disk, sector, buf) != UFSD_RC_OK) {
        /* what is on disk is unknown now; do not keep a copy of it */
        if (f >= 0) { bc->slot[f].disk = NULL; bc->slot[f].dirty = 0; }
        return UFSD_RC_IO;
    }
    bc->disk_writes++;
    if (f >= 0) {
        memcpy(slot_data(bc, (unsigned)f), buf, bc->blksize);
        bc->slot[f].dirty = 0;
        bc->slot[f].tick  = ++bc->tick;
    }
    return UFSD_RC_OK;
}

/* ============================================================
** ufsd_bc_flush / ufsd_bc_forget / ufsd_bc_stat
** ============================================================ */
int
ufsd_bc_flush(UFSD_DISK *disk)
{
    UFSD_BCACHE *bc;
    unsigned     i;
    int          rc = UFSD_RC_OK;

    if (!disk || !disk->bc) return UFSD_RC_OK;
    bc = disk->bc;

    for (i = 0; i < bc->nbuf; i++)
        if (bc->slot[i].disk == disk && bc->slot[i].dirty &&
            slot_write(bc, i) != UFSD_RC_OK)
            rc = UFSD_RC_IO;
    return rc;
}

void
ufsd_bc_forget(UFSD_DISK *disk, unsigned sector)
{
    int f;

    if (!disk || !disk->bc) return;
    f = slot_find(disk->bc, disk, sector);
    if (f >= 0) {
        disk->bc->slot[f].disk  = NULL;
        disk->bc->slot[f].dirty = 0;
    }
}

/* The records of disk are dropped, the changed ones without a write (see
** ufsd_cg_discard). */
void
ufsd_bc_discard(UFSD_DISK *disk)
{
    UFSD_BCACHE *bc;
    unsigned     i;

    if (!disk || !disk->bc) return;
    bc = disk->bc;

    for (i = 0; i < bc->nbuf; i++)
        if (bc->slot[i].disk == disk) {
            bc->slot[i].disk  = NULL;
            bc->slot[i].dirty = 0;
        }
}

void
ufsd_bc_stat(const UFSD_DISK *disk, UFSD_BCSTAT *out)
{
    const UFSD_BCACHE *bc;
    unsigned           i;

    memset(out, 0, sizeof(*out));
    if (!disk || !disk->bc) return;
    bc = disk->bc;

    out->nbuf        = bc->nbuf;
    out->blksize     = bc->blksize;
    out->hits        = bc->hits;
    out->misses      = bc->misses;
    out->disk_reads  = bc->disk_reads;
    out->disk_writes = bc->disk_writes;
    out->evictions   = bc->evictions;
    for (i = 0; i < bc->nbuf; i++)
        if (bc->slot[i].disk && bc->slot[i].dirty) out->dirty++;
}
