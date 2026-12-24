/* UFSDTST.H - what only the host tests look at
**
** The counters of the block buffer and of the cylinder group cache, and the
** cache's indirect buffer, are read by the tests and by no code of the
** product.  They live here, not in UFSD, so that they cost the load module
** nothing.  ufsd_cg_ibuf finds the buffer the way src/ufsd#cgc.c lays it
** out; TSTUFSCG checks that it is the buffer ufsd_cg_dibuf returns.
**
** Include after "ufsd.h".
*/

#ifndef UFSDTST_H
#define UFSDTST_H

#include <string.h>

static inline void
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

static inline void *
ufsd_cg_ibuf(const UFSD_STC *stc)
{
    UFSD_CGCACHE  *cg = stc ? stc->cgcache : NULL;
    size_t         off;

    if (!cg) return NULL;
    off = (sizeof(UFSD_CGCACHE)
           + (size_t)(cg->nbuf - 1U) * sizeof(UFSD_CGSLOT) + 7U)
          & ~(size_t)7U;
    return (unsigned char *)cg + off + (size_t)cg->nbuf * UFSD_CG_SLOT;
}

static inline void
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

#endif /* UFSDTST_H */
