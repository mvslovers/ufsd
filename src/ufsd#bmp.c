/* UFSD#BMP.C - the walk state of a block map: init, reset, end (format 2
** keeps its indirect blocks in it, ufsd#u1w.c).
** No writable static: this is part of the AC(1) module UFSD.
*/

#include "ufsd.h"
#include <stdlib.h>

/* ============================================================
** ufsd_bmap_init / ufsd_bmap_end / ufsd_bmap_reset
** ============================================================ */
void
ufsd_bmap_init(UFSD_BMWALK *w, UFSD_DISK *disk, const UFSD_DINODE *dino)
{
    w->disk = disk;
    w->dino = dino;
    w->sbuf = NULL;
    w->dbuf = NULL;
    w->tbuf = NULL;
    w->sblk = 0;
    w->dblk = 0;
    w->tblk = 0;
    w->check = 0;
}

void
ufsd_bmap_end(UFSD_BMWALK *w)
{
    free(w->sbuf);
    free(w->dbuf);
    free(w->tbuf);
    w->sbuf = NULL;
    w->dbuf = NULL;
    w->tbuf = NULL;
    w->sblk = 0;
    w->dblk = 0;
    w->tblk = 0;
}

/* Forget what was read: the caller changed an indirect block. */
void
ufsd_bmap_reset(UFSD_BMWALK *w)
{
    w->sblk = 0;
    w->dblk = 0;
    w->tblk = 0;
}
